/*
 * 在电脑上运行整套应用代码的模拟环境。
 *
 * 固件的 main() 跑在独立线程里，中断用信号注入，因此能像真机一样打断菜单里的
 * 忙等循环。模拟的边界是 GD32 标准库、两条软件 I2C 总线和 LCD 的 SPI 口。
 * 时间是虚拟的：只有 sim_run() 和固件里的延时函数会推进它。
 */
#ifndef SIM_H
#define SIM_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { KEY_UP, KEY_DOWN, KEY_OK, KEY_STEP, KEY_MENU, KEY_MUTE } sim_key_t;

typedef struct {
	uint16_t freq;      /* 与调谐命令相同的单位：FM 为 10 kHz，AM 为 1 kHz */
	int16_t level;      /* 0.1 dBuV */
	uint16_t noise;     /* 0.1 % */
	uint16_t multipath; /* 0.1 % */
	int16_t offset;     /* 0.1 kHz */
	bool stereo;
} sim_station_t;

/* 上电前配置 */
extern uint8_t sim_eeprom[4][256];
void sim_eeprom_defaults(void);                 /* 写入一份有效的设置，波段为 FM */
void sim_set_stations(bool am, const sim_station_t *list, int count);

/* 上电并等待固件进入主界面 */
void sim_boot(void);

/* 推进虚拟时间 */
void sim_run(int ms);
/* 操作 */
void sim_press(sim_key_t key);                  /* 短按 */
void sim_long_press(sim_key_t key);
void sim_turn_left_knob(int steps);             /* 频率/参数旋钮，正数为增大 */
void sim_turn_right_knob(int steps);            /* 音量旋钮 */
void sim_key_at(int ms, sim_key_t key, bool down); /* 预约按键动作，可在搜台过程中触发 */
void sim_knob_at(int ms, int steps);
void sim_rtc_alarm(void);                       /* 5 分钟定时到 */

/* 观察 */
uint32_t sim_now(void);
bool sim_screen_has(const char *text);          /* Font8 或 Font16 文字，任意位置 */
void sim_screen_dump(void);
uint32_t sim_screen_hash(void);
uint16_t sim_tuned_freq(void);
int sim_tune_count(uint16_t freq);              /* 该频率被调谐过的次数 */
int sim_tuner_param(int module, int cmd, int index); /* 最近一次命令的参数，没有则 -1 */
uint8_t sim_volume_reg(void);
int sim_backlight(void);
bool sim_asleep(void);

/* 故障注入与检测 */
extern volatile bool sim_tick_inside_bus;       /* 每次总线传输中途触发一次 1 ms 中断 */
extern volatile bool sim_rtc_inside_eeprom;     /* 下一次写 EEPROM 中途触发 RTC 中断 */
int sim_bus_collisions(void);                   /* 总线传输被另一次传输打断的次数 */
int sim_stuck_irqs(void);                       /* 中断返回后标志仍未清除的次数 */
int sim_blocking_isr_ms(void);                  /* 在中断里延时的总毫秒数 */

/* 记录：收音芯片命令、EEPROM 写入。读取后清空 */
void sim_log_enable(bool on);
const char *sim_take_log(void);

#endif
