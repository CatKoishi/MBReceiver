#ifndef __TEF668X_H
#define __TEF668X_H

//TEF6686/6687/6688/6689 收音芯片驱动。只负责收发命令，不保存界面或用户设置

#include "gd32f10x.h"
#include "stdbool.h"
#include "rds.h"

//命令模块
#define TEF_FM		32
#define TEF_AM		33
#define TEF_AUDIO	48
#define TEF_APPL	64

//调谐模式。AF_Update、Jump、Check只适用于FM
typedef enum
{
	Preset = 1,
	Search = 2,
	AF_Update = 3,
	Jump = 4,
	Check = 5,
	End = 7
} TEF_TuneMode;

//信号质量
typedef struct
{
	bool afReady;		//AF_Update的测量结果有效
	uint8_t time;		//调谐后经过的时间 [0,100]ms
	int8_t level;		//信号强度 [-20,120]dBuV
	uint16_t noise;		//FM:超声波噪声 0-100%    AM:噪声比例 0-5000%
	uint8_t multipath;	//FM:多径 0-100%          AM:同信道检测 0/1
	int8_t offset;		//频偏 [-120,120]kHz
} TEF_Quality;

/*
	id  [0,14,1,9,3]
	 - 0  :Not TEF668X Lithio series
	 - 14 :TEF6686 Lithio
	 - 1  :TEF6687 Lithio FMSI
	 - 9  :TEF6688 Lithio DR
	 - 3  :TEF6689 Lithio FMSI DR
*/
typedef struct
{
	uint8_t id;
	uint8_t hwMajor, hwMinor;
	uint8_t swMajor, swMinor;
} TEF_Version;

//可分档调节的信号处理。顺序与Advance菜单和EEPROM中的顺序一致，不要改动
typedef enum
{
	TEF_AM_NOISE_BLANKER,
	TEF_FM_NOISE_BLANKER,
	TEF_AM_SOFTMUTE,
	TEF_FM_SOFTMUTE,
	TEF_AM_HIGHCUT,
	TEF_FM_HIGHCUT,
	TEF_FM_STEREO,
	TEF_FM_STEREO_HIBLEND,
	TEF_PROFILE_NUM
} TEF_Profile;

void TEF_Boot(void);				//复位并启动，之后可读取版本
void TEF_LoadPatch(uint8_t hwMajor, uint8_t swMajor);	//加载对应版本的固件补丁和默认参数

//航空波段使用另一份补丁，与其余波段切换时需要重新加载，之后所有参数恢复默认
bool TEF_AirSupported(uint8_t hwMajor, uint8_t swMajor);
void TEF_LoadAirPatch(uint8_t hwMajor, uint8_t swMajor);
void TEF_TuneAir(uint32_t freq);		//单位100Hz，信号质量和带宽等按AM操作

void TEF_Shutdown(void);
void TEF_GetVersion(TEF_Version *ver);

void TEF_Tune(bool am, TEF_TuneMode mode, uint16_t freq);	//FM单位10kHz，AM单位1kHz
#define TEF_FM_FILTER_MAX	16
#define TEF_AM_FILTER_MAX	3
void TEF_SetFMFilter(uint8_t index);		//0为自动带宽
void TEF_SetAMFilter(uint8_t index);
void TEF_GetQuality(bool am, bool afData, TEF_Quality *q);
bool TEF_IsStereo(void);
bool TEF_ReadRDS(struct RDSBuffer *rds);	//有新数据时返回true
void TEF_SetLevelOffset(int8_t dB);
void TEF_SetAntennaAttenuation(uint8_t dB);

void TEF_SetMphSuppression(bool on);		//增强多径效应抑制
void TEF_SetChannelEqualizer(bool on);		//频道均衡器
void TEF_SetDeemphasis(uint8_t mode);		//0:关 1:50us 2:75us
void TEF_SetStereoMode(uint8_t mode);		//0:单声道 1:立体声 2-4:FMSI L0-L2
void TEF_SetProfile(TEF_Profile profile, uint8_t level);

void TEF_SetMute(bool mute);
void TEF_SetAudioGain(int8_t dB);
void TEF_SetAudioInput(bool waveGen);		//false:模拟广播 true:正弦波发生器
void TEF_SetAudioOutput(uint16_t device, uint16_t source);
void TEF_SetDACOutput(uint8_t source);		//0:Radio 1:MPX+Mono
void TEF_SetWaveGen(uint8_t mode, uint16_t ch1f, int16_t ch1a, uint16_t ch2f, int16_t ch2a);

//耳放与收音芯片在同一条I2C总线上
void Amp_SetVolume(uint8_t vol, bool bass, bool mute);	//vol [0,32]

#endif
