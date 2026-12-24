#ifndef __TUNER_H
#define __TUNER_H

#include "stdint.h"
#include "gd32f10x.h"

#define DSP_I2C_WRITE      0xC8	//Write:C8 Read:C9
#define DSP_I2C_READ			 0xC9


// RF Modes
#define RFMODE_FM       0	//FM
#define RFMODE_AM       1	//AM

// Volume
#define MIN_VOL         0
#define MAX_VOL        29

// Bands
#define NUM_BANDS       4
#define BAND_LW         0
#define BAND_MW         1
#define BAND_SW         2
#define BAND_FM         3

// Step
#define NUM_STEPS       4

// Filters
#define NUM_FM_FILTERS  17  // Auto + 16 fixed bandwidth filters
#define NUM_AM_FILTERS   4  // 4 fixed bandwidth filters

// Channels in band
#define CHS_LW       20
#define CHS_MW       50
#define CHS_SW      100
#define CHS_FM      100

// DAC_Channel
#define RFSIG_CH		1
#define BLSIG_CH		2

// Tuning Mode
#define Preset        1
#define Search        2
#define AF_Update     3
#define Jump          4
#define Check         5
#define End           7

// Read Mode
#define Status        0
#define Data          1


void Set_Cmd(uint8_t mdl, uint8_t cmd, int len, ...);
void Get_Cmd(uint8_t mdl, uint8_t cmd, uint16_t *receive, uint8_t len);
void DSP_WRITE_DATA(const uint8_t*);

void SetVolume(uint8_t);
void SetFilter(int8_t f);
void TuneFreq(uint16_t freq, uint8_t mode);
void GetRFStatReg(uint8_t way);

void TunerInit(void);

void Tuner(void);

void EXTI_Callback(uint8_t exti_line);
void TIM_Callback(uint8_t tim);
void ADC_Callback(uint8_t adc);
void RTC_Callback(uint8_t line);

#endif
