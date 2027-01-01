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
	uint8_t fine;       /* 仅航空波段：频率中不足 10 kHz 的部分，单位 100 Hz */
} sim_station_t;

/* 上电前配置 */
extern uint8_t sim_eeprom[4][256];
void sim_eeprom_defaults(void);                 /* 写入一份有效的设置，波段为 FM */
void sim_set_stations(bool am, const sim_station_t *list, int count);
void sim_set_air_stations(const sim_station_t *list, int count); /* freq 单位为 10 kHz，见 fine */
extern bool sim_chip_v205;                      /* 收音芯片为 V205，否则为 V102 */

/* 上电并等待固件进入主界面 */
void sim_boot(void);

/* 为 true 时固件里的延时等待 sim_run() 推进时间，用于不会自行结束的扫描；否则延时自己推进时间 */
extern volatile bool sim_lockstep;
/* 为 true 时固件认为芯片不支持航空波段，用于和加入航空波段之前的基准比较 */
extern bool sim_no_air;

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
bool sim_screen_has(const char *text);          /* Font8 或 Font16 文字，任意位置，可以是反白的 */
bool sim_step_is(const char *value);            /* 主界面上步进的数值 */
void sim_screen_dump(void);
void sim_screen_save(const char *name);         /* 设置了环境变量 SIM_SHOTS 时，把画面存为该目录下的 name.pgm */
uint32_t sim_screen_hash(void);
uint16_t sim_tuned_freq(void);
int sim_tune_count(uint16_t freq);              /* 该频率被调谐过的次数 */
int sim_tuner_param(int module, int cmd, int index); /* 最近一次命令的参数，没有则 -1 */
uint8_t sim_volume_reg(void);
/* 航空波段 */
bool sim_air_mode(void);                        /* 收音芯片当前运行航空波段补丁 */
uint32_t sim_air_carrier(void);                 /* 当前载波，单位 100 Hz */
int sim_tuner_memory(uint16_t addr);            /* 芯片内存，复位后没有写过则为 -1 */
uint32_t sim_patch_hash(bool lut, int *size);   /* 最近一次加载的补丁或查找表 */
void sim_set_tuner_memory(uint16_t addr, uint16_t value);
extern bool sim_noise;                          /* 为 true 时解调器里只有噪声，否则有载波 */
/* 短波上的一个发报台：carrier 单位 Hz，signal 为以它为中心的复数信号，由 t 秒得到。
   固件按当前的调谐、移频和单音滤波设置，从芯片内存里读到滤波后的结果。noise 是每个方向噪声的强度 */
void sim_set_signal(double carrier, double _Complex (*signal)(double t), double noise);
extern uint16_t sim_audio_level;                /* 解调器的平均电平 */
int sim_backlight(void);
bool sim_asleep(void);

/* 故障注入与检测 */
extern volatile bool sim_tick_inside_bus;       /* 每 7 次总线传输，中途触发一次 1 ms 中断 */
extern volatile bool sim_rtc_inside_eeprom;     /* 下一次写 EEPROM 中途触发 RTC 中断 */
extern int sim_bus_fail;                        /* 接下来的这么多次收音芯片传输出错，只用于硬件 I2C */
int sim_bus_collisions(void);                   /* 总线传输被另一次传输打断的次数 */
int sim_stuck_irqs(void);                       /* 中断返回后标志仍未清除的次数 */
int sim_blocking_isr_ms(void);                  /* 在中断里延时的总毫秒数 */

/* 记录：收音芯片命令、EEPROM 写入。读取后清空 */
void sim_log_enable(bool on);
const char *sim_take_log(void);

#endif
