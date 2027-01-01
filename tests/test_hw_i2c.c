/*
 * 检查 hw_i2c.c。驱动源码直接包含进来，寄存器换成一个 GD32 硬件 I2C 主机和从机的模型：
 * 标志位的置位和清除、字节时间、应答、时钟拉低按用户手册和参考驱动的描述模拟，中断可以
 * 任意延迟。模型只能证明驱动符合这些描述，不能代替真机。
 */
#include <stdlib.h>
#include "gd32f10x.h"
#include "stdbool.h"
#include "test.h"

static volatile uint32_t *m_reg(int r);
enum { R_CTL0, R_CTL1, R_DATA, R_STAT0, R_STAT1, R_CKCFG, R_RT, R_BOP, R_BC, R_NUM };
static void m_gpio_init(uint32_t port, uint32_t mode, uint32_t speed, uint32_t pin);
static FlagStatus m_line(uint32_t port, uint32_t pin);
static void m_delay(uint32_t cycles);
static void m_clock(uint32_t p, uint32_t speed, uint32_t duty);
static uint32_t m_cnt(uint32_t t);
static void m_cv(uint32_t t, uint16_t c, uint16_t v);
static void m_ie(uint32_t t, uint32_t i);
static void m_id(uint32_t t, uint32_t i);
static FlagStatus m_fg(uint32_t t, uint32_t i);
static void m_fc(uint32_t t, uint32_t i);
static void m_nop(void) {}

#undef I2C_CTL0
#undef I2C_CTL1
#undef I2C_DATA
#undef I2C_STAT0
#undef I2C_STAT1
#undef I2C_CKCFG
#undef GPIO_BOP
#undef GPIO_BC
#define I2C_CTL0(x) (*m_reg(R_CTL0))
#define I2C_CTL1(x) (*m_reg(R_CTL1))
#define I2C_DATA(x) (*m_reg(R_DATA))
#define I2C_STAT0(x) (*m_reg(R_STAT0))
#define I2C_STAT1(x) (*m_reg(R_STAT1))
#define I2C_CKCFG(x) (*m_reg(R_CKCFG))
#define GPIO_BOP(x) (*m_reg(R_BOP))
#define GPIO_BC(x) (*m_reg(R_BC))
#define gpio_init m_gpio_init
#define gpio_input_bit_get m_line
#define delay_cycles m_delay
#define i2c_clock_config m_clock
#define timer_counter_read m_cnt
#define timer_channel_output_pulse_value_config m_cv
#define timer_interrupt_enable m_ie
#define timer_interrupt_disable m_id
#define timer_interrupt_flag_get m_fg
#define timer_interrupt_flag_clear m_fc
#define IRQ_Lock m_nop
#define IRQ_Unlock m_nop
#define nvic_irq_enable(a, b, c) ((void)0)
#define nvic_irq_disable(a) ((void)0)
#define rcu_periph_clock_enable(a) ((void)0)
#define rcu_periph_clock_disable(a) ((void)0)
#define HwI2C_Init hw_Init
#define HwI2C_Stop hw_Stop
#define HwI2C_Start hw_Start
#define HwI2C_Untouched hw_Untouched
#define HwI2C_EventIRQ hw_EventIRQ
#define HwI2C_ErrorIRQ hw_ErrorIRQ
#define HwI2C_TimerIRQ hw_TimerIRQ
#undef BUS
#include "../User/hardware/hw_i2c.c"

#define BYTE 225 /* 单位 0.1 us：9 个时钟 */
#define MARK 0x10000u /* 用来分辨对 DATA 和 STAT0 的访问是读还是写 */

static uint32_t reg[R_NUM];
static int last = -1;          /* 上一次访问的寄存器，下次访问前处理其后果 */
static uint32_t before, clk;   /* 访问前的值；当前时间 0.1 us */
static uint32_t flags;         /* STAT0 */
static bool saw_stat0, busy_stuck, af;

static enum { B_IDLE, B_START, B_ADDR, B_ADDRWAIT, B_TX, B_RX, B_HALT } bus; /* B_HALT：已 NACK，等待停止 */
static uint32_t shift_end, stop_end, start_at;
static bool shifting, dr_full, held; /* held：接收时两个寄存器都满 */
static uint8_t dr, sh, held_byte;
static bool rx_nacked;

/* 从机 */
static char trace[2048];
static uint8_t slave_tx[200];
static int slave_pos, rx_count, nack_at = -1, sent, stretch_at = -1, sda_stuck, clocks, inject = -1;
static uint32_t inject_flag;
static bool slave_read, absent;

static void note(const char *fmt, int v)
{
	size_t n = strlen(trace);
	snprintf(trace + n, sizeof trace - n, fmt, v);
}

static void set(uint32_t f) { flags |= f; }
static void clr(uint32_t f) { flags &= ~f; }

static void begin_rx(void)
{
	sh = slave_tx[slave_pos++];
	rx_count++;
	shifting = true;
	shift_end = clk + BYTE;
}

/* 停止条件在当前字节结束后，或 SCL 被拉低时立即发出 */
static void try_stop(void)
{
	if (!(reg[R_CTL0] & I2C_CTL0_STOP) || stop_end || shifting || bus == B_IDLE || bus == B_START || bus == B_ADDR)
		return;
	stop_end = clk + 20;
}

static void commit(void)
{
	if (last < 0)
		return;
	int r = last;
	uint32_t v = reg[r];
	last = -1;
	switch (r) {
	case R_CTL0:
		if (v & I2C_CTL0_SRESET || !(v & I2C_CTL0_I2CEN)) {
			reg[R_CTL0] = v & ~(I2C_CTL0_START | I2C_CTL0_STOP);
			flags = 0;
			bus = B_IDLE;
			shifting = dr_full = held = false;
			stop_end = 0;
			break;
		}
		if ((before & (I2C_CTL0_START | I2C_CTL0_STOP)) && v != before)
			CHECK(!"CTL0 written while START or STOP is pending");
		if ((v & I2C_CTL0_START) && !(before & I2C_CTL0_START)) {
			CHECK(af);
			bus = B_START;
			start_at = clk + 20;
		}
		try_stop();
		break;
	case R_DATA:
		if (v != before) { /* 写 */
			if (flags & I2C_STAT0_SBSEND) {
				if (!saw_stat0)
					CHECK(!"address written without reading STAT0");
				clr(I2C_STAT0_SBSEND);
				slave_read = v & 1;
				sh = (uint8_t)v;
				bus = B_ADDR;
				shifting = true;
				shift_end = clk + BYTE;
			} else if (bus == B_TX) {
				clr(I2C_STAT0_BTC);
				if (dr_full)
					CHECK(!"data overwritten");
				if (!shifting) {
					sh = (uint8_t)v;
					shifting = true;
					shift_end = clk + BYTE;
				} else {
					dr = (uint8_t)v;
					dr_full = true;
					clr(I2C_STAT0_TBE);
				}
			} else {
				CHECK(!"unexpected data write");
			}
		} else { /* 读 */
			if (!dr_full)
				CHECK(!"read of empty data register");
			dr_full = false;
			clr(I2C_STAT0_RBNE);
			if (held) {
				held = false;
				clr(I2C_STAT0_BTC);
				dr = held_byte;
				dr_full = true;
				set(I2C_STAT0_RBNE);
				if (rx_nacked)
					bus = bus == B_RX ? B_HALT : bus;
				else if (!stop_end)
					begin_rx();
			}
		}
		saw_stat0 = false;
		break;
	case R_STAT0:
		if (v != before)
			flags &= v | ~(uint32_t)(I2C_STAT0_BERR | I2C_STAT0_LOSTARB | I2C_STAT0_AERR | I2C_STAT0_OUERR);
		else
			saw_stat0 = true;
		break;
	case R_STAT1:
		if (flags & I2C_STAT0_ADDSEND && saw_stat0) {
			clr(I2C_STAT0_ADDSEND);
			if (slave_read) {
				bus = B_RX;
				begin_rx();
			} else {
				bus = B_TX;
				set(I2C_STAT0_TBE);
			}
		}
		saw_stat0 = false;
		break;
	case R_BC:
		if (!af && (v & GPIO_PIN_10)) {
			clocks++;
			if (sda_stuck > 0)
				sda_stuck--;
		}
		reg[R_BC] = 0;
		break;
	default:
		break;
	}
}

static volatile uint32_t *m_reg(int r)
{
	commit();
	if (r == R_STAT0)
		reg[r] = flags | MARK;
	else if (r == R_STAT1)
		reg[r] = (bus != B_IDLE || busy_stuck) ? I2C_STAT1_I2CBSY | I2C_STAT1_MASTER : 0;
	else if (r == R_DATA)
		reg[r] = dr | MARK;
	last = r;
	before = reg[r];
	return &reg[r];
}

static uint16_t cv[3];
static uint32_t tim_flags, tim_ie;

/* 推进 0.1 us */
static void step(void)
{
	clk++;
	if (clk % 10 == 0) {
		uint16_t us = (uint16_t)(clk / 10);
		if (us == cv[1]) tim_flags |= TIMER_INT_FLAG_CH1;
		if (us == cv[2]) tim_flags |= TIMER_INT_FLAG_CH2;
	}
	if (bus == B_START && clk == start_at && !busy_stuck) {
		reg[R_CTL0] &= ~I2C_CTL0_START;
		note("S ", 0);
		set(I2C_STAT0_SBSEND);
	}
	if (stop_end && clk == stop_end) {
		stop_end = 0;
		reg[R_CTL0] &= ~I2C_CTL0_STOP;
		note("P ", 0);
		if (bus == B_RX && !rx_nacked)
			note("LAST-BYTE-ACKED ", 0);
		bus = B_IDLE;
		clr(I2C_STAT0_TBE | I2C_STAT0_BTC);
	}
	if (!shifting || clk != shift_end)
		return;
	if (bus == B_ADDR) {
		shifting = false;
		note(absent ? "%02X! " : "%02X ", sh);
		if (absent) {
			set(I2C_STAT0_AERR);
			bus = B_HALT;
			try_stop();
		} else {
			set(I2C_STAT0_ADDSEND);
			bus = B_ADDRWAIT;
		}
	} else if (bus == B_TX) {
		if (stretch_at == sent) { /* 从机一直拉低 SCL */
			shift_end += 10;
			return;
		}
		if (inject == sent) {
			inject = -1;
			shifting = false;
			set(inject_flag);
			bus = B_HALT;
			return;
		}
		bool nack = nack_at == sent++;
		note(nack ? "%02X! " : "%02X ", sh);
		shifting = false;
		if (nack) {
			set(I2C_STAT0_AERR);
			bus = B_HALT;
			clr(I2C_STAT0_TBE);
			dr_full = false;
		} else if (dr_full) {
			sh = dr;
			dr_full = false;
			set(I2C_STAT0_TBE);
			shifting = true;
			shift_end = clk + BYTE;
		} else {
			set(I2C_STAT0_BTC);
		}
		try_stop();
	} else if (bus == B_RX) {
		/* POAP 为 1 时 ACKEN 决定的是第二个字节 */
		bool ack = (reg[R_CTL0] & I2C_CTL0_POAP) && rx_count == 1 ? true : reg[R_CTL0] & I2C_CTL0_ACKEN;
		note(ack ? "%02Xa " : "%02Xn ", sh);
		rx_nacked = !ack;
		shifting = false;
		if (dr_full) {
			held = true;
			held_byte = sh;
			set(I2C_STAT0_BTC);
		} else {
			dr = sh;
			dr_full = true;
			set(I2C_STAT0_RBNE);
			if (ack && !(reg[R_CTL0] & I2C_CTL0_STOP))
				begin_rx();
		}
		try_stop();
	}
}

static uint32_t m_cnt(uint32_t t) { (void)t; commit(); return (uint16_t)(clk / 10); }
static void m_cv(uint32_t t, uint16_t c, uint16_t v) { (void)t; cv[c] = v; }
static void m_ie(uint32_t t, uint32_t i) { (void)t; tim_ie |= i; }
static void m_id(uint32_t t, uint32_t i) { (void)t; tim_ie &= ~i; }
static FlagStatus m_fg(uint32_t t, uint32_t i) { (void)t; return tim_flags & tim_ie & i ? SET : RESET; }
static void m_fc(uint32_t t, uint32_t i) { (void)t; tim_flags &= ~i; }
static void m_delay(uint32_t cycles) { commit(); for (uint32_t i = 0; i < cycles / 11 + 1; i++) step(); }
static void m_gpio_init(uint32_t port, uint32_t mode, uint32_t speed, uint32_t pin)
{
	(void)port; (void)speed;
	commit();
	CHECK_EQ(pin, GPIO_PIN_10 | GPIO_PIN_11);
	af = mode == GPIO_MODE_AF_OD;
	CHECK(af || mode == GPIO_MODE_OUT_OD);
}
static FlagStatus m_line(uint32_t port, uint32_t pin) { (void)port; commit(); return pin == GPIO_PIN_11 && sda_stuck > 0 ? RESET : SET; }
static void m_clock(uint32_t p, uint32_t speed, uint32_t duty)
{
	(void)p;
	CHECK_EQ(speed, 400000);
	CHECK_EQ(duty, I2C_DTCY_2);
}

/* 中断在条件成立 latency 之后才响应，之后持续检查 */
static int latency_max; /* 0.1 us */
static uint32_t irq_count;
static void run(int limit)
{
	int wait = -1;
	while (limit-- > 0) {
		commit();
		uint32_t ie = reg[R_CTL1];
		bool ev = (ie & I2C_CTL1_EVIE) && ((flags & (I2C_STAT0_SBSEND | I2C_STAT0_ADDSEND | I2C_STAT0_BTC)) ||
		          ((ie & I2C_CTL1_BUFIE) && (flags & (I2C_STAT0_TBE | I2C_STAT0_RBNE))));
		bool er = (ie & I2C_CTL1_ERRIE) && (flags & (I2C_STAT0_BERR | I2C_STAT0_LOSTARB | I2C_STAT0_AERR));
		bool tm = tim_flags & tim_ie;
		if (ev || er || tm) {
			if (wait < 0)
				wait = latency_max ? rand() % latency_max : 0;
			if (wait-- == 0) {
				irq_count++;
				if (tm) hw_TimerIRQ();
				else if (ev) hw_EventIRQ();
				else hw_ErrorIRQ();
				commit();
				wait = -1;
			}
		}
		step();
	}
}

static int done_count;
static HwI2C_Result result;
static void on_done(HwI2C_Result r) { done_count++; result = r; }

static uint8_t rx_data[200];
static const uint8_t tx_data[] = { 0xFA, 0x82, 0x01, 0x00, 0x00, 0x07, 0xFE };

static void transfer(int tx, int rx)
{
	static uint8_t big[200];
	for (int i = 0; i < 200; i++)
		big[i] = (uint8_t)(i * 7 + 1);
	trace[0] = 0;
	done_count = sent = rx_count = slave_pos = 0;
	rx_nacked = false;
	memset(rx_data, 0xEE, sizeof rx_data);
	HwI2C_Transfer t = { 0xC8, (uint8_t)tx, (uint8_t)rx, tx <= 7 ? tx_data : big, rx_data };
	hw_Start(&t, on_done);
	run(100000); /* 10 ms */
	CHECK_EQ(done_count, 1);
	CHECK_EQ(bus, B_IDLE);
	CHECK_EQ(reg[R_CTL1] & INTERRUPTS, 0);
}

static void boot(void)
{
	for (int i = 0; i < 200; i++)
		slave_tx[i] = (uint8_t)(0x11 + i * 5);
	hw_Init();
	commit();
	CHECK(af);
}

static void check_read(int n)
{
	CHECK_EQ(result, HWI2C_OK);
	CHECK_EQ(rx_count, n); /* 没有多收 */
	CHECK(!memcmp(rx_data, slave_tx, (size_t)n));
	CHECK_EQ(rx_data[n], 0xEE);
	CHECK(!strstr(trace, "LAST-BYTE-ACKED"));
}

TEST(hw_i2c_write_then_read)
{
	boot();
	transfer(7, 2);
	CHECK(!strcmp(trace, "S C8 FA 82 01 00 00 07 FE P S C9 11a 16n P "));
	check_read(2);
	printf("    %u interrupts for one memory read\n", irq_count);
}

/* 各种长度，中断响应从立即到 200 us 之间随机 */
TEST(hw_i2c_all_lengths_with_late_interrupts)
{
	static const int late[] = { 0, 50, 300, 2000 };
	boot();
	for (int k = 0; k < 4; k++) {
		latency_max = late[k];
		for (int n = 2; n <= 17; n++) {
			transfer(3, n);
			check_read(n);
			transfer(0, n);
			check_read(n);
			transfer(n, 0);
			CHECK_EQ(result, HWI2C_OK);
			CHECK_EQ(sent, n);
		}
		for (int n = 1; n <= 3; n++) {
			transfer(n, 1);
			CHECK_EQ(result, HWI2C_OK);
			CHECK_EQ(rx_data[0], slave_tx[0]);
			CHECK_EQ(rx_count, 1);
		}
	}
	latency_max = 20;
	transfer(127, 0);
	CHECK_EQ(result, HWI2C_OK);
	CHECK_EQ(sent, 127);
}

TEST(hw_i2c_missing_device)
{
	boot();
	absent = true;
	transfer(9, 0);
	CHECK_EQ(result, HWI2C_NACK);
	CHECK(hw_Untouched());
	CHECK(!strcmp(trace, "S C8! P "));
	absent = false;
	transfer(7, 2);
	check_read(2);
}

TEST(hw_i2c_refused_data)
{
	boot();
	for (int i = 0; i < 9; i++) {
		nack_at = i;
		transfer(9, 0);
		CHECK_EQ(result, HWI2C_NACK);
		CHECK(!hw_Untouched());
		nack_at = -1;
		transfer(7, 2);
		check_read(2);
	}
}

TEST(hw_i2c_times_out_when_clock_is_held)
{
	boot();
	stretch_at = 3;
	transfer(7, 2);
	CHECK_EQ(result, HWI2C_ERROR);
	stretch_at = -1;
	transfer(7, 2);
	check_read(2);
}

TEST(hw_i2c_times_out_when_bus_stays_busy)
{
	boot();
	busy_stuck = true;
	uint32_t from = clk;
	transfer(7, 2);
	CHECK_EQ(result, HWI2C_ERROR);
	CHECK(hw_Untouched());
	CHECK(clk - from >= TIMEOUT * 10);
	busy_stuck = false;
	transfer(7, 10);
	check_read(10);
}

/* 从机停在输出 0 的位置，需要若干个时钟才放开 */
TEST(hw_i2c_frees_stuck_data_line)
{
	sda_stuck = 7;
	boot();
	CHECK_EQ(sda_stuck, 0);
	CHECK(clocks >= 7 && clocks <= 10);
	transfer(7, 2);
	check_read(2);
}

TEST(hw_i2c_bus_errors)
{
	static const uint32_t f[] = { I2C_STAT0_BERR, I2C_STAT0_LOSTARB, I2C_STAT0_BERR | I2C_STAT0_AERR };
	boot();
	for (int i = 0; i < 3; i++) {
		inject = 2;
		inject_flag = f[i];
		transfer(7, 2);
		CHECK_EQ(result, HWI2C_ERROR);
		transfer(7, 4);
		check_read(4);
	}
}

/* 在回调里立即发起下一次传输 */
static int chain;
static void on_chain(HwI2C_Result r)
{
	static const HwI2C_Transfer t = { 0xC8, 7, 2, tx_data, rx_data };
	CHECK_EQ(r, HWI2C_OK);
	done_count++;
	if (--chain > 0) {
		rx_count = slave_pos = sent = 0;
		hw_Start(&t, on_chain);
	}
}

TEST(hw_i2c_back_to_back)
{
	boot();
	chain = 20;
	done_count = 0;
	HwI2C_Transfer t = { 0xC8, 7, 2, tx_data, rx_data };
	uint32_t from = clk;
	hw_Start(&t, on_chain);
	while (chain > 0)
		run(10);
	printf("    %u us for each memory read\n", (clk - from) / 200);
	CHECK_EQ(done_count, 20);
	CHECK(!memcmp(rx_data, slave_tx, 2));
}

TEST(hw_i2c_stop_releases_pins)
{
	boot();
	hw_Stop();
	commit();
	CHECK(!af);
	CHECK_EQ(tim_ie, 0);
}
