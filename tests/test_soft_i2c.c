/*
 * 逐位检查 soft_i2c.c 产生的波形。驱动源码直接包含进来，把 GPIO 寄存器换成
 * 一个从机模型，由它解码起始、停止和数据，并检查 400 kHz 模式的时序要求。
 */
#include "gd32f10x.h"
#include "stdbool.h"
#include "test.h"

static volatile uint32_t *reg_bop(void);
static volatile uint32_t *reg_bc(void);
static FlagStatus line_get(uint32_t port, uint32_t pin);
static void wave_delay(uint32_t cycles);
static uint32_t wave_clock = 108000000;

#undef GPIO_BOP
#undef GPIO_BC
#define GPIO_BOP(port) (*reg_bop())
#define GPIO_BC(port) (*reg_bc())
#define gpio_input_bit_get line_get
#define delay_cycles wave_delay
#define SystemCoreClock wave_clock
#define SoftI2C_Write wave_Write
#define SoftI2C_Read wave_Read
#define SoftI2C_ReadReg wave_ReadReg
#include "../User/hardware/soft_i2c.c"

#define SCL GPIO_PIN_10
#define SDA GPIO_PIN_11
static const SoftI2C bus = { GPIOB, SCL, SDA };

static volatile uint32_t bop, bc;
static bool m_scl = true, m_sda = true; /* 主机输出 */
static bool s_sda = true;               /* 从机输出 */
static uint32_t t, t_scl, t_sda;        /* 当前时间和最近一次跳变，单位为周期 */
static char trace[256];
static uint8_t slave_tx[4];
static int nack_after = -1, stretch;
static int bitn, byten, shift, reading, txn;

#define NS(cyc) ((cyc) * 1000 / 108)

static void note(const char *s) { strcat(trace, s); }

static void scl_rise(void)
{
	CHECK(NS(t - t_scl) >= 1300); /* tLOW */
	CHECK(NS(t - t_sda) >= 100);  /* tSU;DAT */
	if (bitn < 8)
		shift = shift << 1 | (m_sda && s_sda);
	else if (reading)
		note(m_sda ? "n " : "a ");
	bitn++;
}

static void scl_fall(void)
{
	CHECK(NS(t - t_scl) >= 600); /* tHIGH */
	if (bitn == 0)
		return;
	if (bitn == 8 && !reading) { /* 收到 1 字节 */
		char h[8];
		bool ack = nack_after < 0 || byten < nack_after;
		snprintf(h, sizeof h, "%02X%s ", shift & 0xFF, ack ? "" : "!");
		note(h);
		s_sda = !ack;
	} else if (bitn == 9) {
		if (byten++ == 0 && (shift & 1))
			reading = 1;
		bitn = 0;
		s_sda = true;
	}
	if (reading && bitn < 8)
		s_sda = slave_tx[txn] >> (7 - bitn) & 1;
	if (reading && bitn == 8) {
		s_sda = true;
		txn++;
	}
}

/* 处理驱动上一次写入的寄存器 */
static void commit(void)
{
	bool scl = m_scl, sda = m_sda;
	if (bop & SCL) scl = true;
	if (bc & SCL) scl = false;
	if (bop & SDA) sda = true;
	if (bc & SDA) sda = false;
	bop = bc = 0;
	if (sda != m_sda) {
		if (m_scl) {
			CHECK(NS(t - t_scl) >= 600 || t_scl == 0); /* tSU;STA、tSU;STO */
			note(sda ? "P" : "S ");
			bitn = byten = 0;
			reading = 0;
			s_sda = true;
		}
		m_sda = sda;
		t_sda = t;
	}
	if (scl != m_scl) {
		m_scl = scl;
		if (scl)
			scl_rise();
		else
			scl_fall();
		t_scl = t;
	}
}

static volatile uint32_t *reg_bop(void) { commit(); return &bop; }
static volatile uint32_t *reg_bc(void) { commit(); return &bc; }
static void wave_delay(uint32_t cycles) { commit(); t += cycles; }
static FlagStatus line_get(uint32_t port, uint32_t pin)
{
	(void)port;
	commit();
	if (pin == SCL && stretch > 0) {
		stretch--;
		return RESET;
	}
	return (pin == SCL ? m_scl : m_sda && s_sda) ? SET : RESET;
}

TEST(soft_i2c_write_waveform)
{
	const uint8_t d[] = { 0x20, 0x01, 0xA5 };
	CHECK(wave_Write(&bus, 0xC8, d, 3));
	commit();
	CHECK(!strcmp(trace, "S C8 20 01 A5 P"));
	CHECK(m_scl && m_sda);
}

TEST(soft_i2c_reports_missing_ack)
{
	const uint8_t d[] = { 0x55 };
	nack_after = 1;
	CHECK(!wave_Write(&bus, 0xA0, d, 1));
	commit();
	CHECK(!strcmp(trace, "S A0 55! P"));
}

TEST(soft_i2c_read_waveform)
{
	uint8_t d[3];
	memcpy(slave_tx, (uint8_t[]){ 0x12, 0x80, 0xFF }, 3);
	stretch = 3;
	CHECK(wave_Read(&bus, 0xC9, d, 3));
	commit();
	CHECK(!strcmp(trace, "S C9 a a n P"));
	CHECK_EQ(d[0], 0x12);
	CHECK_EQ(d[1], 0x80);
	CHECK_EQ(d[2], 0xFF);
}

TEST(soft_i2c_register_read_waveform)
{
	uint8_t d[2];
	memcpy(slave_tx, (uint8_t[]){ 0x56, 0x3C }, 2);
	CHECK(wave_ReadReg(&bus, 0xA2, 0x40, d, 2));
	commit();
	CHECK(!strcmp(trace, "S A2 40 S A3 a n P"));
	CHECK_EQ(d[0], 0x56);
	CHECK_EQ(d[1], 0x3C);
}
