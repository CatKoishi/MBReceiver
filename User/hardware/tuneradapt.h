#ifndef __TUNERADAPT_H
#define __TUNERADAPT_H

#include "gd32f10x.h"

uint32_t myabs(int32_t number);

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

void I2C_Transmit(uint8_t addr, const uint8_t *data, uint16_t size);
void I2C_Receive(uint8_t addr, uint8_t *data, uint16_t size);

void EEPROM_WriteCH(uint8_t band,uint16_t len,uint16_t * data);
uint8_t EEPROM_ReadCH(uint8_t band, uint16_t *data);


#endif
