#ifndef __DEMOD_H
#define __DEMOD_H

//解调方式、带宽和降噪

#include "gd32f10x.h"
#include "stdbool.h"
#include "tef668x.h"

/*
	每个波段分别记住解调方式，VHF以137MHz为界分为两段。顺序与EEPROM中的一致，不要改动：
		0 LW, 1 MW, 2 SW, 3 VHF不超过137MHz（默认AM）, 4 VHF超过137MHz（默认NFM）
	FM波段不使用
*/
uint8_t Demod_Slot(uint8_t band, uint16_t freq);
TEF_Demod Demod_Of(uint8_t band, uint16_t freq);	//该频率使用的解调方式
TEF_Demod Demod_Current(void);
bool Demod_Supported(void);			//芯片是否支持AM以外的解调方式和附加的带宽
bool Demod_Allowed(TEF_Demod mode);		//当前波段是否可以使用
const char *Demod_Name(TEF_Demod mode);
bool Demod_HasAGC(void);				//当前解调方式是否可以选择增益控制的快慢
void Demod_Select(int8_t dir);			//下一个或上一个可用的解调方式，只改变设置

static inline bool Demod_IsText(TEF_Demod mode)	//可以解码成文字的三种
{
	return mode == TEF_DEMOD_CW || mode == TEF_DEMOD_RTTY || mode == TEF_DEMOD_PSK;
}

static inline bool Demod_IsSSB(TEF_Demod mode)	//USB、LSB和以上三种，可以按10Hz调谐
{
	return mode == TEF_DEMOD_USB || mode == TEF_DEMOD_LSB || Demod_IsText(mode);
}

//当前波段和解调方式可选的带宽，从窄到宽。FM单位kHz，0为自动；其余单位100Hz
typedef struct
{
	const uint16_t *width;
	uint8_t num;
	uint8_t sel;
} FilterList;
FilterList Demod_Filters(void);
bool Demod_SelectFilter(int8_t dir);	//只改变设置，没有变化时返回false

/*
	降噪（NR）：没有信号时把声音降低20dB。没有载波的SSB按平均电平判断，其余按相位判断。
	SSB的增益控制还需要知道噪声的大小，避免把噪声放大，所以不开降噪时也会测量
*/
void Demod_ApplyGain(void);	//按设置的音频增益和当前的降噪输出
void Demod_Reset(bool restarted);	//换台后重新测量。restarted表示解调方式也变了
void Demod_Hold(bool hold);	//暂停降噪，用于信号发生器
void Demod_Background(void);	//在Radio_Background()中调用
void Demod_Tick100ms(void);	//在中断里调用

#endif
