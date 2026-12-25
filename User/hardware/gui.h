#ifndef __GUI_H
#define __GUI_H

#include "gd32f10x.h"
#include "stdbool.h"
#include "rds.h"
#include "tef668x.h"

/******************************************************************************/

//主界面显示的内容
typedef struct
{
	uint16_t freq;
	uint8_t band;
	uint16_t step;
	uint8_t fmFilter;
	uint8_t amFilter;
	bool filterSelected;
	bool squelchSelected;	//以下三项只用于航空波段
	uint8_t squelch;
	bool squelchOpen;
	int8_t rssi;
	bool stereo;
	bool bias;
	uint8_t battery;	//单位0.1V
	uint8_t volume;
	bool muted;
	uint16_t channel;
} GUI_MainState;

//菜单“设备”显示的内容
typedef struct
{
	TEF_Version tuner;
	uint32_t uid[3];
	uint16_t flash;		//kbyte
	uint16_t sram;		//kbyte
	uint16_t temperature;	//ADC读数
	uint16_t vref;		//ADC读数
	uint16_t lsiFreq;	//Hz
} GUI_DeviceInfo;

uint8_t num2str(uint16_t num, uint8_t * str);	//5位数字，返回有效位数
void stroffset(uint8_t * str);			//数字转为ASCII
uint8_t myround(uint16_t number);

//以下force为true时重画整个页面，否则只更新内容
void GUI_Main(const GUI_MainState *now, struct RDSData *rds, bool force);
void GUI_Menu_Memory(uint16_t sel, uint8_t band, uint16_t ch_num, const uint16_t *ch_freq, bool force);
void GUI_Menu_Device(const GUI_DeviceInfo *info, bool force);
void GUI_Menu_APO(uint16_t time, bool state, bool force);
void GUI_Menu_About(uint8_t sel, bool force);
void GUI_Startup(void);
void GUI_SeekALL(uint16_t fmin, uint16_t fmax, uint16_t fnow, uint16_t number, bool force);
void GUI_SeekDIR(int8_t dir);
void GUI_WaveGen(uint8_t wsel, uint8_t asel, uint8_t multi, uint8_t mode, uint16_t ch1f, int16_t ch1a, uint16_t ch2f, int16_t ch2a, bool force);

#endif
