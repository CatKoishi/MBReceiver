#define _GNU_SOURCE
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "gd32f10x.h"
#include "font.h"
#include "soft_i2c.h"
#include "sim.h"

/* 固件入口和中断服务函数 */
int firmware_main(void);
void EXTI4_IRQHandler(void);
void EXTI10_15_IRQHandler(void);
void TIMER1_IRQHandler(void);
void TIMER2_IRQHandler(void);
void TIMER4_IRQHandler(void);
void RTC_IRQHandler(void);
void ADC0_1_IRQHandler(void);

#define THREAD_PRIO 255

static pthread_t fw_thread;
static clockid_t fw_clock;
static sem_t isr_done;
static void (*volatile pending_isr)(void);
static volatile int cur_prio = THREAD_PRIO;
static volatile uint32_t activity; /* 固件每产生一次可见动作就加一，用来判断是否空闲 */
static volatile uint32_t now_ms;
static volatile bool asleep;
static volatile int collisions, stuck_irqs, isr_delay_ms;

volatile bool sim_tick_inside_bus;
volatile bool sim_lockstep;
static volatile uint32_t sleep_until; /* 固件延时的结束时间，仅用于 sim_lockstep */
volatile bool sim_rtc_inside_eeprom;

static void die(const char *msg)
{
	fprintf(stderr, "    sim: %s\n", msg);
	if (getenv("SIM_DUMP"))
		sim_screen_dump();
	abort();
}

/* ------------------------------------------------------------------ 日志 */

static char log_buf[1 << 20];
static size_t log_len;
static volatile bool log_on;

/* 连续的初始化数据块和搜台调谐各合并成一行，避免基准文件过长 */
static int raw_n, scan_n, scan_first, scan_last, scan_mdl;
static uint32_t raw_hash;

static void log_flush(void)
{
	if (raw_n)
		log_len += (size_t)sprintf(log_buf + log_len, "RAW x%d %08X\n", raw_n, raw_hash);
	if (scan_n)
		log_len += (size_t)sprintf(log_buf + log_len, "SEARCH %d: %d..%d x%d\n", scan_mdl, scan_first, scan_last, scan_n);
	raw_n = scan_n = 0;
}

static void log_raw(const uint8_t *d, int n)
{
	if (!log_on)
		return;
	if (!raw_n)
		log_flush();
	if (!raw_n++)
		raw_hash = 2166136261u;
	for (int i = 0; i < n; i++)
		raw_hash = (raw_hash ^ d[i]) * 16777619u;
	raw_hash = (raw_hash ^ (uint32_t)n) * 16777619u;
}

static void log_search(int mdl, int freq)
{
	if (!log_on)
		return;
	if (raw_n || (scan_n && scan_mdl != mdl))
		log_flush();
	if (!scan_n++)
		scan_first = freq;
	scan_mdl = mdl;
	scan_last = freq;
}

static void logf_(const char *fmt, ...)
{
	if (!log_on || log_len > sizeof log_buf - 1024)
		return;
	log_flush();
	va_list ap;
	va_start(ap, fmt);
	log_len += (size_t)vsnprintf(log_buf + log_len, 512, fmt, ap);
	va_end(ap);
}

void sim_log_enable(bool on) { log_on = on; }

const char *sim_take_log(void)
{
	static char out[sizeof log_buf];
	log_flush();
	memcpy(out, log_buf, log_len);
	out[log_len] = 0;
	log_len = 0;
	return out;
}

/* ------------------------------------------------------------------ 中断 */

static void run_isr(void (*isr)(void), int prio)
{
	int saved = cur_prio;
	cur_prio = prio;
	isr();
	cur_prio = saved;
}

static uint32_t timer_flags[2]; /* TIMER1, TIMER2 */
static uint32_t *timer_flag(uint32_t t) { return t == TIMER1 ? &timer_flags[0] : t == TIMER2 ? &timer_flags[1] : NULL; }
static volatile bool timers_on;

static struct { uint32_t at; int kind, a, b; } sched[256];
static int sched_n;
static void apply_event(int kind, int a, int b);

static void timer_irq(uint32_t *flag, void (*isr)(void), int prio)
{
	*flag |= TIMER_INT_FLAG_UP;
	if (cur_prio <= prio)
		return; /* 被更高优先级挡住，合并到下一次 */
	run_isr(isr, prio);
	if (*flag & TIMER_INT_FLAG_UP)
		stuck_irqs++;
}

/* 一个虚拟毫秒。始终在固件线程里执行。 */
static void tick(void)
{
	now_ms++;
	for (int i = 0; i < sched_n;) {
		if (sched[i].at > now_ms) {
			i++;
			continue;
		}
		int kind = sched[i].kind, a = sched[i].a, b = sched[i].b;
		sched_n--;
		for (int j = i; j < sched_n; j++)
			sched[j] = sched[j + 1];
		apply_event(kind, a, b);
	}
	if (!timers_on)
		return;
	timer_irq(&timer_flags[0], TIMER1_IRQHandler, 2);
	if (now_ms % 100 == 0)
		timer_irq(&timer_flags[1], TIMER2_IRQHandler, 4);
}

static volatile bool rtc_flag;
static void rtc_fire(void)
{
	rtc_flag = true;
	run_isr(RTC_IRQHandler, 8);
}

static void on_signal(int sig)
{
	(void)sig;
	pending_isr();
	sem_post(&isr_done);
}

static uint64_t fw_cpu_ns(void)
{
	struct timespec ts;
	clock_gettime(fw_clock, &ts);
	return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* 固件线程占用了一段 CPU 时间却没有任何动作，即认为它在空转等待输入 */
static void wait_idle(void)
{
	struct timespec nap = { 0, 20000 };
	uint32_t seen = activity;
	uint64_t start = fw_cpu_ns();
	time_t deadline = time(NULL) + 60;
	while (!asleep) {
		if (now_ms < sleep_until)
			return;
		if (activity != seen) {
			seen = activity;
			start = fw_cpu_ns();
		} else if (fw_cpu_ns() - start > 60000) {
			return;
		}
		if (time(NULL) > deadline)
			die("firmware never became idle");
		nanosleep(&nap, NULL);
	}
}

static void inject(void (*fn)(void))
{
	if (asleep)
		return;
	pending_isr = fn;
	pthread_kill(fw_thread, SIGUSR1);
	while (sem_wait(&isr_done) != 0) {}
	wait_idle();
}

void sim_run(int ms)
{
	while (ms-- > 0 && !asleep)
		inject(tick);
}

void sim_rtc_alarm(void) { inject(rtc_fire); }
uint32_t sim_now(void) { return now_ms; }
int sim_bus_collisions(void) { return collisions; }
int sim_stuck_irqs(void) { return stuck_irqs; }
int sim_blocking_isr_ms(void) { return isr_delay_ms; }
bool sim_asleep(void) { return asleep; }

/* ------------------------------------------------------------ GPIO 与按键 */

static volatile uint16_t pins[4] = { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };
static int port_index(uint32_t port) { return (int)((port - GPIOA) / (GPIOB - GPIOA)); }
static volatile uint32_t exti_enabled, exti_pending;
static volatile bool lcd_cs = true, lcd_dc;

static void set_pin(uint32_t port, uint32_t pin, bool high)
{
	int p = port_index(port);
	bool was = pins[p] & pin;
	pins[p] = high ? pins[p] | pin : pins[p] & ~pin;
	if (!was || high)
		return;
	/* 下降沿 */
	uint32_t line = (port == GPIOB && pin == GPIO_PIN_4) ? EXTI_4
	              : (port == GPIOC && pin == GPIO_PIN_10) ? EXTI_10 : 0;
	if (!(line & exti_enabled))
		return;
	exti_pending |= line;
	if (line == EXTI_4)
		run_isr(EXTI4_IRQHandler, 1);
	else
		run_isr(EXTI10_15_IRQHandler, 0);
	if (exti_pending & line)
		stuck_irqs++;
}

static const struct { uint32_t port, pin; } key_pins[] = {
	[KEY_UP] = { GPIOB, GPIO_PIN_3 },   [KEY_DOWN] = { GPIOD, GPIO_PIN_2 },
	[KEY_OK] = { GPIOC, GPIO_PIN_12 },  [KEY_STEP] = { GPIOB, GPIO_PIN_6 },
	[KEY_MENU] = { GPIOB, GPIO_PIN_4 }, [KEY_MUTE] = { GPIOC, GPIO_PIN_10 },
};

enum { EV_KEY, EV_LKNOB, EV_RKNOB };

static void apply_event(int kind, int a, int b)
{
	if (kind == EV_KEY) {
		set_pin(key_pins[a].port, key_pins[a].pin, !b);
		return;
	}
	uint32_t ap = kind == EV_LKNOB ? GPIOB : GPIOC, apin = kind == EV_LKNOB ? GPIO_PIN_7 : GPIO_PIN_11;
	uint32_t bp = kind == EV_LKNOB ? GPIOB : GPIOA, bpin = kind == EV_LKNOB ? GPIO_PIN_5 : GPIO_PIN_15;
	bool level = !(pins[port_index(ap)] & apin);
	set_pin(bp, bpin, a > 0 ? !level : level);
	set_pin(ap, apin, level);
}

static void sched_add(int ms, int kind, int a, int b)
{
	if (sched_n == 256)
		die("too many scheduled events");
	sched[sched_n].at = now_ms + (uint32_t)ms;
	sched[sched_n].kind = kind;
	sched[sched_n].a = a;
	sched[sched_n++].b = b;
}

void sim_key_at(int ms, sim_key_t key, bool down) { sched_add(ms, EV_KEY, key, down); }
void sim_knob_at(int ms, int steps) { sched_add(ms, EV_LKNOB, steps, 0); }

static void hold(sim_key_t key, int ms)
{
	sim_key_at(1, key, true);
	sim_key_at(1 + ms, key, false);
	sim_run(ms + 60);
}
void sim_press(sim_key_t key) { hold(key, 60); }
void sim_long_press(sim_key_t key) { hold(key, 1100); }

static void knob(int kind, int steps)
{
	int dir = steps > 0 ? 1 : -1;
	for (; steps; steps -= dir) {
		sched_add(1, kind, dir, 0);
		sim_run(3);
	}
}
void sim_turn_left_knob(int steps) { knob(EV_LKNOB, steps); }
void sim_turn_right_knob(int steps) { knob(EV_RKNOB, steps); }

FlagStatus gpio_input_bit_get(uint32_t port, uint32_t pin) { return pins[port_index(port)] & pin ? SET : RESET; }
void gpio_bit_set(uint32_t port, uint32_t pin)
{
	if (port == GPIOC && (pin & GPIO_PIN_8)) lcd_cs = true;
	if (port == GPIOC && (pin & GPIO_PIN_7)) lcd_dc = true;
	if (port == GPIOA && (pin & GPIO_PIN_3)) logf_("BIAS 1\n");
}
void gpio_bit_reset(uint32_t port, uint32_t pin)
{
	if (port == GPIOC && (pin & GPIO_PIN_8)) lcd_cs = false;
	if (port == GPIOC && (pin & GPIO_PIN_7)) lcd_dc = false;
	if (port == GPIOA && (pin & GPIO_PIN_3)) logf_("BIAS 0\n");
}
void gpio_pin_remap_config(uint32_t remap, ControlStatus v) { (void)remap; (void)v; }

void exti_interrupt_enable(exti_line_enum l) { exti_enabled |= l; }
void exti_interrupt_disable(exti_line_enum l) { exti_enabled &= ~(uint32_t)l; }
FlagStatus exti_interrupt_flag_get(exti_line_enum l) { return exti_pending & l ? SET : RESET; }
void exti_interrupt_flag_clear(exti_line_enum l) { exti_pending &= ~(uint32_t)l; }
void exti_flag_clear(exti_line_enum l) { exti_pending &= ~(uint32_t)l; }

/* ------------------------------------------------------------------ 延时 */

void delay_ms(uint32_t count)
{
	activity++;
	if (cur_prio != THREAD_PRIO)
		isr_delay_ms += (int)count;
	if (cur_prio <= 2) {
		now_ms += count;
		return;
	}
	if (sim_lockstep && cur_prio == THREAD_PRIO) {
		struct timespec nap = { 0, 20000 };
		sleep_until = now_ms + count;
		while (now_ms < sleep_until)
			nanosleep(&nap, NULL);
		return;
	}
	while (count--)
		tick();
}
void delay_us(uint32_t count) { (void)count; }
void delay_cycles(uint32_t count) { (void)count; }
void systick_config(void) {}

/* --------------------------------------------------------------- LCD 显示 */

static uint8_t fb[8][256];
static int lcd_page, lcd_col, lcd_param;
static uint8_t lcd_contrast, lcd_mode, lcd_bias, lcd_fps;

void spi_enable(uint32_t spi) { (void)spi; }
FlagStatus spi_i2s_flag_get(uint32_t spi, uint32_t flag) { (void)spi; return flag == SPI_FLAG_TBE ? SET : RESET; }
void spi_i2s_data_transmit(uint32_t spi, uint16_t data)
{
	(void)spi;
	activity++;
	if (lcd_cs)
		die("SPI write without chip select");
	if (lcd_dc) {
		if (lcd_col >= 192)
			die("LCD column out of range");
		fb[lcd_page][lcd_col++] = (uint8_t)data;
		return;
	}
	uint8_t c = (uint8_t)data;
	if (lcd_param) { lcd_contrast = c; lcd_param = 0; }
	else if (c == 0x81) lcd_param = 1;
	else if (c >= 0xB0 && c <= 0xB7) lcd_page = c - 0xB0;
	else if ((c & 0xF0) == 0xB0) die("LCD page out of range");
	else if ((c & 0xF0) == 0x10) lcd_col = (lcd_col & 0x0F) | ((c & 0x0F) << 4);
	else if ((c & 0xF0) == 0x00) lcd_col = (lcd_col & 0xF0) | c;
	else if (c == 0xA6 || c == 0xA7) lcd_mode = c;
	else if (c >= 0xE8 && c <= 0xEB) lcd_bias = c;
	else if (c >= 0xA0 && c <= 0xA3) lcd_fps = c;
}

uint32_t sim_screen_hash(void)
{
	uint32_t h = 2166136261u;
	for (int p = 0; p < 8; p++)
		for (int c = 0; c < 192; c++)
			h = (h ^ fb[p][c]) * 16777619u;
	const uint8_t regs[4] = { lcd_contrast, lcd_mode, lcd_bias, lcd_fps };
	for (int i = 0; i < 4; i++)
		h = (h ^ regs[i]) * 16777619u;
	return h;
}

void sim_screen_dump(void)
{
	for (int y = 0; y < 64; y++) {
		for (int x = 0; x < 192; x++)
			fputc(fb[y / 8][x] >> (y % 8) & 1 ? '#' : '.', stderr);
		fputc('\n', stderr);
	}
}

static bool text_at(const char *t, const sFONT *f, int page, int col)
{
	int rows = f->Height / 8;
	for (; *t; t++, col += f->Width) {
		if (col + f->Width > 192 || page + rows > 8)
			return false;
		const uint8_t *g = f->table + (*t - ' ') * f->Height * f->Width / 8;
		for (int r = 0; r < rows; r++)
			if (memcmp(&fb[page + r][col], g + r * f->Width, f->Width))
				return false;
	}
	return true;
}

bool sim_screen_has(const char *text)
{
	for (int p = 0; p < 8; p++)
		for (int c = 0; c < 192; c++)
			if (text_at(text, &Font8, p, c) || text_at(text, &Font16, p, c))
				return true;
	return false;
}

/* ------------------------------------------------------------ 收音芯片 */

static const sim_station_t *stations[3]; /* FM、AM、航空波段 */
static int station_n[3];
bool sim_chip_v205;
static uint16_t tuned;
static int tuned_am;
static uint8_t last_get[2];
static int params[256][256][8];
static bool params_init;
static uint16_t tune_hist[2][30000];
static volatile int bus_depth;
static uint8_t vol_reg;
static bool vol_seen;

void sim_set_stations(bool am, const sim_station_t *l, int n) { stations[am] = l; station_n[am] = n; }
void sim_set_air_stations(const sim_station_t *l, int n) { stations[2] = l; station_n[2] = n; }
uint16_t sim_tuned_freq(void) { return tuned; }

bool sim_no_air;
bool __real_TEF_AirSupported(uint8_t hw, uint8_t sw);
bool __wrap_TEF_AirSupported(uint8_t hw, uint8_t sw) { return !sim_no_air && __real_TEF_AirSupported(hw, sw); }

/* 补丁、查找表和内存写入，按芯片的规则处理 */
static uint8_t patch[2][8192];
static int patch_len[2], patch_sel = -1;
static bool running, unlocked;
static int memory[65536];

bool sim_air_mode(void)
{
	/* 航空波段补丁替换了第 62 项，见 TEF6686_ESP32 的 airPatch102 和 airPatch205 */
	static const uint8_t v102[6] = { 0x40, 0x00, 0x01, 0x63, 0xD2, 0x80 }, v205[6] = { 0x40, 0x00, 0x01, 0x76, 0xD2, 0x80 };
	return !memcmp(patch[0] + 62 * 6, sim_chip_v205 ? v205 : v102, 6);
}
int sim_tuner_memory(uint16_t addr) { return memory[addr] - 1; }
uint32_t sim_air_carrier(void) { return tuned * 100u + (uint32_t)sim_tuner_memory(sim_chip_v205 ? 0x17BA : 0x07FA); }
uint32_t sim_patch_hash(bool lut, int *size)
{
	uint32_t h = 2166136261u;
	for (int i = 0; i < patch_len[lut]; i++)
		h = (h ^ patch[lut][i]) * 16777619u;
	*size = patch_len[lut];
	return h;
}

static void tuner_raw(const uint8_t *d, uint16_t n)
{
	if (n == 5 && d[0] == 0x1E) { /* 复位 */
		memset(memory, 0, sizeof memory);
		running = unlocked = false;
		patch_sel = -1;
	} else if (n == 3 && d[0] == 0x1C) {
		patch_sel = d[2] == 0x74 ? 0 : d[2] == 0x75 ? 1 : -1;
		if (patch_sel >= 0)
			patch_len[patch_sel] = 0;
	} else if (d[0] == 0x1B) {
		if (patch_sel < 0 || patch_len[patch_sel] + n > 8192)
			die("unexpected patch data");
		memcpy(patch[patch_sel] + patch_len[patch_sel], d + 1, n - 1u);
		patch_len[patch_sel] += n - 1;
	} else if (n == 3 && d[0] == 0x14) {
		running = true;
	} else if (n == 7 && d[0] == 64 && d[1] == 2) {
		static const uint8_t v102[4] = { 0x78, 0xE7, 0x88, 0x73 }, v205[4] = { 0x57, 0xB2, 0x2B, 0xD9 };
		if (!running)
			die("unlock before the patch is started");
		if (!memcmp(d + 3, sim_chip_v205 ? v205 : v102, 4))
			unlocked = true;
	} else if (n == 9 && d[0] == 0xFA && d[1] == 0x02) {
		if (!unlocked)
			die("memory write while locked");
		memory[d[5] << 8 | d[6]] = (d[7] << 8 | d[8]) + 1;
	}
}
int sim_tune_count(uint16_t f) { return tune_hist[tuned_am][f]; }
uint8_t sim_volume_reg(void) { return vol_reg; }
int sim_tuner_param(int m, int c, int i) { return params_init ? params[m][c][i] : -1; }

static void bus_enter(void)
{
	if (++bus_depth > 1)
		collisions++;
	if (sim_tick_inside_bus && bus_depth == 1 && cur_prio > 2)
		tick();
}

static void tuner_bus_write(uint8_t addr, const uint8_t *d, uint16_t n)
{
	bus_enter();
	if (addr == 0xC8)
		tuner_raw(d, n);
	if (addr == 0x9A) {
		if (!vol_seen || d[0] != vol_reg) {
			activity++;
			logf_("VOL %02X\n", d[0]);
		}
		vol_seen = true;
		vol_reg = d[0];
	} else if (addr == 0xC8 && n == 3) {
		last_get[0] = d[0];
		last_get[1] = d[1];
		activity++;
	} else if (addr == 0xC8) {
		activity++;
		if (!params_init) {
			memset(params, 0xFF, sizeof params);
			params_init = true;
		}
		if (n >= 3 && n <= 17 && (n & 1) && d[2] == 1 && (d[0] == 32 || d[0] == 33 || d[0] == 48 || d[0] == 64)) {
			int np = (n - 3) / 2, len = 0;
			char text[80] = "";
			for (int i = 0; i < np; i++) {
				int16_t v = (int16_t)(d[3 + 2 * i] << 8 | d[4 + 2 * i]);
				params[d[0]][d[1]][i] = v;
				len += sprintf(text + len, " %d", v);
			}
			if (d[0] < 48 && d[1] == 1 && np == 2 && params[d[0]][1][0] == 2)
				log_search(d[0], (uint16_t)params[d[0]][1][1]);
			else
				logf_("CMD %d %d:%s\n", d[0], d[1], text);
			if ((d[0] == 32 || d[0] == 33) && d[1] == 1) {
				tuned_am = d[0] - 32;
				tuned = (uint16_t)params[d[0]][1][1];
				if (tuned < 30000)
					tune_hist[tuned_am][tuned]++;
			}
		} else {
			log_raw(d, n);
		}
	} else {
		die("I2C write to unknown address");
	}
	bus_depth--;
}

static const sim_station_t *station(void)
{
	if (tuned_am && sim_air_mode()) {
		for (int i = 0; i < station_n[2]; i++)
			if (stations[2][i].freq * 100u + stations[2][i].fine == sim_air_carrier())
				return &stations[2][i];
		return NULL;
	}
	for (int i = 0; i < station_n[tuned_am]; i++)
		if (stations[tuned_am][i].freq == tuned)
			return &stations[tuned_am][i];
	return NULL;
}

static void tuner_bus_read(uint8_t addr, uint8_t *d, uint16_t n)
{
	uint16_t r[8] = { 0 };
	const sim_station_t *s = station();
	if (addr != 0xC9)
		die("I2C read from unknown address");
	bus_enter();
	activity++;
	if (last_get[0] == 64 && last_get[1] == 130) {
		r[0] = 0x0900 | 14; /* TEF6686 */
		r[1] = sim_chip_v205 ? 0x0200 : 0x0102; /* 硬件 1.2 */
		r[2] = sim_chip_v205 ? 0x050C : 0x0218; /* 软件 2.24 */
	} else if (last_get[1] == 128 || last_get[1] == 129) {
		r[0] = 0x8000 | 400;
		r[1] = (uint16_t)(s ? s->level : 50);
		r[2] = s ? s->noise : 900;
		r[3] = s ? s->multipath : 900;
		r[4] = (uint16_t)(s ? s->offset : 500);
	} else if (last_get[1] == 133) {
		r[0] = s && s->stereo ? 0x8000 : 0;
	} else if (last_get[1] == 130 || last_get[1] == 131) {
		r[0] = 0; /* 没有 RDS 数据 */
	} else {
		die("unknown tuner read");
	}
	for (int i = 0; i < n / 2; i++) {
		d[2 * i] = (uint8_t)(r[i] >> 8);
		d[2 * i + 1] = (uint8_t)r[i];
	}
	bus_depth--;
}

/* --------------------------------------------------------------- EEPROM */

uint8_t sim_eeprom[4][256];
static uint32_t ee_busy_until;
static volatile int ee_depth;

void sim_eeprom_defaults(void)
{
	static const uint8_t settings[39] = {
		0x56, 50, 0, 15, 0, 0, 0x7F, 3, 0, 0, 0, 1, 1, 1, 1, 0, 0xFF, 0, 25,
		0x21, 0xFC, 0x2A, 0x30, 0, 0x9C, 0x40, 3, 2, 2, 1, 2, 2, 2, 2, 14, 1, 2, 0x0E, 0x10,
	};
	/* 波段 FM；LW 144，MW 522，SW 2300，FM 101.70；音量 18 */
	static const uint8_t nv[10] = { 3, 0, 144, 2, 10, 8, 0xFC, 0x27, 0xBA, 18 };
	memset(sim_eeprom, 0xFF, sizeof sim_eeprom);
	memcpy(sim_eeprom[0], settings, sizeof settings);
	memcpy(sim_eeprom[0] + 64, nv, sizeof nv);
}

/* 写入周期内芯片不应答 */
static bool ee_ready(int block, int addr)
{
	if (now_ms >= ee_busy_until)
		return true;
	logf_("EEPROM BUSY %d:%d\n", block, addr);
	return false;
}

static bool ee_write(int block, const uint8_t *d, int n)
{
	bool ok;
	if (++ee_depth > 1)
		collisions++;
	if (sim_rtc_inside_eeprom) {
		sim_rtc_inside_eeprom = false;
		rtc_fire();
	}
	activity++;
	ok = ee_ready(block, d[0]);
	if (ok) {
		logf_("EEPROM %d:%d", block, d[0]);
		for (int i = 1; i < n; i++) {
			sim_eeprom[block][(d[0] & 0xF0) | ((d[0] + i - 1) & 0x0F)] = d[i];
			logf_(" %02X", d[i]);
		}
		logf_("\n");
		ee_busy_until = now_ms + 5;
	}
	ee_depth--;
	return ok;
}

/* --------------------------------------------------------------- I2C 总线 */

static bool is_eeprom(const SoftI2C *bus, uint8_t addr)
{
	if (bus->port == GPIOB && bus->scl == GPIO_PIN_8 && bus->sda == GPIO_PIN_9 && (addr & 0xF8) == 0xA0)
		return true;
	if (bus->port != GPIOB || bus->scl != GPIO_PIN_10 || bus->sda != GPIO_PIN_11)
		die("I2C access on unknown pins");
	return false;
}

bool SoftI2C_Write(const SoftI2C *bus, uint8_t addr, const uint8_t *data, uint16_t size)
{
	if (is_eeprom(bus, addr))
		return ee_write((addr >> 1) & 3, data, size);
	tuner_bus_write(addr, data, size);
	return true;
}

bool SoftI2C_Read(const SoftI2C *bus, uint8_t addr, uint8_t *data, uint16_t size)
{
	if (is_eeprom(bus, addr))
		die("EEPROM read without address");
	tuner_bus_read(addr | 1, data, size);
	return true;
}

bool SoftI2C_ReadReg(const SoftI2C *bus, uint8_t addr, uint8_t reg, uint8_t *data, uint16_t size)
{
	int block = (addr >> 1) & 3;
	if (!is_eeprom(bus, addr))
		die("register read from tuner bus");
	activity++;
	if (!ee_ready(block, reg)) {
		memset(data, 0xFF, size);
		return false;
	}
	for (int i = 0; i < size; i++)
		data[i] = sim_eeprom[block][(uint8_t)(reg + i)];
	return true;
}

/* ------------------------------------------------------------ 其余外设 */

static uint16_t dac_val[2];
void dac_enable(uint32_t d) { (void)d; }
void dac_disable(uint32_t d) { (void)d; }
void dac_data_set(uint32_t d, uint32_t align, uint16_t v) { (void)align; dac_val[d == DAC1] = v; }
void dac_software_trigger_enable(uint32_t d) { (void)d; }
uint16_t dac_output_value_get(uint32_t d) { return dac_val[d == DAC1]; }
int sim_backlight(void) { return dac_val[1]; }

static bool adc_eoc;
void adc_interrupt_flag_clear(uint32_t a, uint32_t f) { (void)a; (void)f; adc_eoc = false; }
FlagStatus adc_interrupt_flag_get(uint32_t a, uint32_t f) { (void)a; (void)f; return adc_eoc ? SET : RESET; }
void adc_interrupt_disable(uint32_t a, uint32_t f) { (void)a; (void)f; }
void adc_interrupt_enable(uint32_t a, uint32_t f) { (void)a; (void)f; }
FlagStatus adc_flag_get(uint32_t a, uint32_t f) { (void)a; (void)f; return SET; }
void adc_flag_clear(uint32_t a, uint32_t f) { (void)a; (void)f; }
void adc_tempsensor_vrefint_enable(void) {}
void adc_tempsensor_vrefint_disable(void) {}
uint16_t adc_inserted_data_read(uint32_t a, uint8_t ch) { (void)a; return ch == ADC_INSERTED_CHANNEL_0 ? 1750 : 1490; }
void adc_software_trigger_enable(uint32_t a, uint8_t group)
{
	(void)a;
	if (group != ADC_REGULAR_CHANNEL)
		return;
	adc_eoc = true;
	run_isr(ADC0_1_IRQHandler, 3);
}

static int capture_n;
void timer_enable(uint32_t t)
{
	if (t == TIMER4) { /* LSI 校准：两次捕获相差 8 个 40 kHz 周期 */
		capture_n = 0;
		run_isr(TIMER4_IRQHandler, 0);
		run_isr(TIMER4_IRQHandler, 0);
	}
	if (t == TIMER2)
		timers_on = true;
}
void timer_disable(uint32_t t) { (void)t; }
void timer_deinit(uint32_t t) { (void)t; }
void timer_init(uint32_t t, timer_parameter_struct *p) { (void)t; (void)p; }
void timer_input_capture_config(uint32_t t, uint16_t c, timer_ic_parameter_struct *p) { (void)t; (void)c; (void)p; }
void timer_auto_reload_shadow_enable(uint32_t t) { (void)t; }
void timer_interrupt_enable(uint32_t t, uint32_t i) { (void)t; (void)i; }
void timer_interrupt_disable(uint32_t t, uint32_t i) { (void)t; (void)i; }
FlagStatus timer_interrupt_flag_get(uint32_t t, uint32_t i)
{
	uint32_t *f = timer_flag(t);
	return !f || (*f & i) ? SET : RESET;
}
void timer_interrupt_flag_clear(uint32_t t, uint32_t i)
{
	uint32_t *f = timer_flag(t);
	if (f)
		*f &= ~i;
}
uint32_t timer_channel_capture_value_register_read(uint32_t t, uint16_t c) { (void)t; (void)c; return capture_n++ ? 22600 : 1000; }

void rtc_flag_clear(uint32_t f) { (void)f; rtc_flag = false; }
FlagStatus rtc_flag_get(uint32_t f) { (void)f; return rtc_flag ? SET : RESET; }
void rtc_lwoff_wait(void) {}
void rtc_register_sync_wait(void) {}
void rtc_prescaler_set(uint32_t v) { logf_("RTC PSC %u\n", v); }
void rtc_counter_set(uint32_t v) { (void)v; }
void rtc_alarm_config(uint32_t v) { (void)v; }
void rtc_interrupt_flag_clear(uint32_t f) { (void)f; }
void rtc_interrupt_enable(uint32_t f) { (void)f; }
void pmu_backup_write_enable(void) {}
void pmu_backup_write_disable(void) {}
void rcu_periph_clock_enable(rcu_periph_enum p) { (void)p; }
void rcu_periph_clock_disable(rcu_periph_enum p) { (void)p; }
void nvic_irq_enable(uint8_t irq, uint8_t p, uint8_t s) { (void)irq; (void)p; (void)s; }
void nvic_irq_disable(uint8_t irq) { (void)irq; }

static void mask_isr(int how)
{
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	pthread_sigmask(how, &set, NULL);
}
void IRQ_Lock(void) { mask_isr(SIG_BLOCK); }
void IRQ_Unlock(void) { mask_isr(SIG_UNBLOCK); }

void SYS_Init(void) {}
void GPIO_Init(void) {}
void Timer_Init(void) {}
void ADC_Init(void) {}
void DAC_Init(void) {}
void SPI_Init(void) {}
void I2C_Init(void) {}
void RTC_Init(void) {}

void LP_EnterDeepsleep(void)
{
	logf_("SLEEP\n");
	asleep = true;
	sem_post(&isr_done); /* 休眠可能发生在中断里，不会再返回 */
	for (;;)
		pause();
}

/* ------------------------------------------------------------------ 启动 */

static void map_fixed(uintptr_t addr, size_t len)
{
	void *p = mmap((void *)addr, len, PROT_READ | PROT_WRITE,
	               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	if (p != (void *)addr)
		die("cannot map peripheral address space");
}

static void *fw_run(void *arg)
{
	(void)arg;
	firmware_main();
	return NULL;
}

void sim_boot(void)
{
	map_fixed(0x40000000, 0x30000); /* 直接访问的寄存器 */
	map_fixed(0x1FFFF000, 0x1000);  /* 芯片容量和唯一 ID */
	*(volatile uint32_t *)0x1FFFF7E0 = 48u << 16 | 256;
	*(volatile uint32_t *)0x1FFFF7E8 = 0x01234567;
	*(volatile uint32_t *)0x1FFFF7EC = 0x89ABCDEF;
	*(volatile uint32_t *)0x1FFFF7F0 = 0x0F1E2D3C;
	ADC_RDATA(ADC0) = 2300; /* 电池约 3.7 V */

	struct sigaction sa = { .sa_handler = on_signal };
	sigaction(SIGUSR1, &sa, NULL);
	sem_init(&isr_done, 0, 0);
	if (pthread_create(&fw_thread, NULL, fw_run, NULL) || pthread_getcpuclockid(fw_thread, &fw_clock))
		die("cannot start firmware thread");
	while (!timers_on)
		usleep(100);
	wait_idle();
}
