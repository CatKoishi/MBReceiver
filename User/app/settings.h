#ifndef __SETTINGS_H
#define __SETTINGS_H

//用户设置，以及断电前的波段、频率和音量

#include "gd32f10x.h"
#include "stdbool.h"
#include "band.h"
#include "tef668x.h"

#define MODE_SLOTS	5	//分别记住解调方式的波段数，见demod.h

typedef struct
{
	//Display
	uint8_t backlight;		//背光亮度 0-100%
	uint16_t backlightBase;		//背光基线
	uint16_t backlightTime;		//背光时间 0-600，单位0.1s，0为常亮
	uint8_t contrast;		//LCD对比度 0x00-0xFF
	uint8_t lcdBias;		//屏幕偏压 0->1/6, 1->1/7, 2->1/8, 3->1/9
	uint8_t lcdFps;			//屏幕扫描速度 0->76fps, 1->95fps, 2->132fps, 3->168fps
	bool lcdInvert;			//屏幕反显
	
	//Audio
	bool bass;			//低频3dB增益
	uint8_t stereoMode;		//0->单声道 1->立体声 2-4->FMSI
	bool channelEqualizer;		//频道均衡器
	bool mphSuppression;		//增强多径效应抑制器
	uint8_t deemphasis;		//去加重 0->关 1->50us 2->75us
	uint8_t audioSource;		//音频输出 0->Radio, 1->MPX+Mono
	int8_t audioGain;		//音频增益 [-40dB,+24dB]
	
	//Tuning
	uint8_t seekMode;		//搜台模式，见SEEK_xxx
	uint8_t seekLevel;		//搜台信号阈值 dBuV
	uint16_t scanMin;		//FM全频段搜台范围
	uint16_t scanMax;
	int8_t levelOffset;		//线路增益 [-48,+15]dB
	
	//Advance
	uint8_t profile[TEF_PROFILE_NUM];
	
	//Device
	uint16_t lsiFreq;		//IRC40K校准值 Hz
	uint8_t tunerId;
	uint8_t tunerHw;
	uint8_t tunerSw;
	
	uint16_t sleepTime;		//定时关机 s
	
	//Airband
	uint8_t airSquelch;		//静噪门限 dBuV，也是扫描停台的门限。0为关闭
	bool airScanMemory;		//扫描存台，否则扫描频段
	uint8_t airResume;		//信号消失多少秒后继续扫描，0为停台后不再继续
	uint16_t airScanMin;		//频段扫描范围，取值见air.h
	uint16_t airScanMax;
	
	//Demod
	uint8_t demod[MODE_SLOTS];	//各波段的解调方式，见demod.h
	uint8_t samFilter;		//各解调方式的带宽，单位100Hz
	uint8_t ssbFilter;
	uint8_t cwFilter;
	uint8_t nfmFilter;
	bool nr;			//降噪：没有信号时降低噪声的音量
	bool agcFast;			//SSB增益控制，快或慢
	uint8_t cwPitch;		//CW的音调，单位10Hz
	bool cwText;			//CW时解码成文字，否则显示普通的主界面
	uint8_t rttyMode;		//RTTY的参数，见decoder.h中的RttyModes
	bool rttyReverse;		//RTTY的两个音对调
	bool fmFast;			//FM快速换台和窄带宽，关闭时FM使用原厂补丁
} Settings;

#define CW_PITCH_MIN	40
#define CW_PITCH_MAX	100

#define AIR_SQUELCH_MAX	60
#define AIR_RESUME_MAX	10

#define SEEK_SLOW	0
#define SEEK_FAST	1
#define SEEK_AF		2

#define VOLUME_MAX	32	//32在31的基础上再增加6dB

extern Settings gSettings;

bool Settings_Load(void);	//EEPROM中没有有效设置时返回false，并保持默认值
void Settings_Save(void);
void Settings_SaveAir(void);	//只保存航空波段的设置，没有变化时不写入

//保存解调方式的设置，以及频率中不足1kHz的部分和它的步进。没有变化时不写入
typedef struct
{
	uint16_t sw;	//单位10Hz
	uint16_t air;
	uint8_t lw;
	uint8_t mw;
	uint8_t step;
} FineState;
void Settings_SaveDemod(const FineState *fine);
void Settings_LoadDemod(FineState *fine);	//在Settings_Load()之后调用，内容无效时保持默认值

//断电记忆，只写入有变化的部分
void State_Load(uint8_t *band, uint16_t *freq, uint8_t *volume);
void State_Save(uint8_t band, const uint16_t *freq, uint8_t volume);

#endif
