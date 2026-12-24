#ifndef __TUNERADAPT_H
#define __TUNERADAPT_H

#include "gd32f10x.h"

//=========【配置I2C总线的信号读写】========
/* 设置SCL和SDA输出，读取电平 */
#define IIC_SCL(n) ( n ? (GPIO_BOP(GPIOB) = GPIO_PIN_10) : (GPIO_BC(GPIOB) = GPIO_PIN_10))
#define IIC_SDA(n) ( n ? (GPIO_BOP(GPIOB) = GPIO_PIN_11) : (GPIO_BC(GPIOB) = GPIO_PIN_11))
#define READ_SCL	gpio_input_bit_get(GPIOB,GPIO_PIN_10)
#define READ_SDA	gpio_input_bit_get(GPIOB,GPIO_PIN_11)
//==========================================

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

bool I2C_Check(uint8_t addr);
void I2C_Transmit(uint8_t addr, uint8_t *data, uint16_t size);
void I2C_Receive(uint8_t addr, uint8_t *data, uint16_t size);

void EEPROM_WriteCH(uint8_t band,uint16_t len,uint16_t * data);
uint8_t EEPROM_ReadCH(uint8_t band, uint16_t *data);


#endif
