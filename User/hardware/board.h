#ifndef __BOARD_H
#define __BOARD_H

//板上外设：DAC、ADC内部通道、RTC

#include "gd32f10x.h"
#include "stdbool.h"

//DAC通道
#define RFSIG_CH	1	//PA4，信号质量指示
#define BLSIG_CH	2	//PA5，LCD背光

void EXTI_Enable(void);
void EXTI_Disable(void);
void DAC_Start(uint8_t ch);
void DAC_Stop(uint8_t ch);
void DAC_OutVol(uint8_t ch, uint16_t Voltage);
uint16_t DAC_GetValue(uint8_t ch);

void GetTempVref(uint16_t *temperature, uint16_t *int_ref, uint8_t oversample);
void GetMCUInfo(uint32_t *id, uint16_t *flash, uint16_t *sram);

void rtc_set_osc(uint16_t osc);
void rtc_set_time(uint32_t time);
void rtc_set_alarm(uint32_t alarm);
uint16_t rtc_calibration(void);
void rtc_calibration_irq(void);		//TIMER4捕获中断

#endif
