#ifndef __POWER_H
#define __POWER_H

//电池电压检测和定时关机

#include "gd32f10x.h"
#include "stdbool.h"

void Battery_Tick100ms(void);
void Battery_ConversionDone(uint16_t value);
uint8_t Battery_Voltage(void);		//单位0.1V

#define APO_TICK	(5*60)		//APO_Tick()的调用周期 s

bool APO_Enabled(void);
void APO_Enable(bool on);		//重新开始计时
void APO_Restart(void);
void APO_Tick(void);			//时间到则关机，不再返回

#endif
