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

//切换补丁需要几百毫秒，之后所有参数恢复默认，芯片处于静音
typedef enum
{
	TEF_PATCH_STD,		//原厂补丁
	TEF_PATCH_BASE,		//FM和普通AM，可以读写芯片内存。以下三种见tef668x_ext.h
	TEF_PATCH_HF,		//LW、MW、SW的各种解调方式，不能收FM
	TEF_PATCH_AIR,		//VHF的各种解调方式，不能收FM
	TEF_PATCH_NUM
} TEF_Patch;

bool TEF_ExtSupported(uint8_t hwMajor, uint8_t swMajor);	//是否支持原厂补丁以外的补丁
void TEF_LoadPatch(TEF_Patch patch, uint8_t hwMajor, uint8_t swMajor);	//包括默认参数
TEF_Patch TEF_LoadedPatch(void);

//解调方式，只用于HF和AIR补丁。顺序与EEPROM中的取值一致，不要改动
typedef enum
{
	TEF_DEMOD_AM,
	TEF_DEMOD_SAM,		//同步检波
	TEF_DEMOD_USB,
	TEF_DEMOD_LSB,
	TEF_DEMOD_CW,
	TEF_DEMOD_NFM,
	TEF_DEMOD_RTTY,		//以下两种用于文字解码，声音与USB相同
	TEF_DEMOD_PSK,
	TEF_DEMOD_NUM
} TEF_Demod;

bool TEF_SetDemod(TEF_Demod mode);		//没有变化时返回false，否则需要重新调谐
void TEF_TuneAir(uint32_t freq);		//AIR补丁的AM和NFM，单位100Hz。信号质量和带宽等按AM操作
bool TEF_TuneFine(int32_t station);		//SAM、SSB和CW，单位Hz。只需要移频时返回false，声音不中断
void TEF_SetCWPitch(uint16_t hz);		//之后需要重新调谐
void TEF_SetToneFilter(bool on);		//CW的窄带滤波，约200Hz
void TEF_UpdateTone(void);			//CW、RTTY和PSK时定期调用，芯片更换采样率后重新计算
void TEF_SetGainHold(bool fast);		//SSB增益控制的快慢，只对V205有效
bool TEF_HasGainHold(uint8_t hwMajor);

/*
	判断有没有信号用的测量，需要能读写内存的补丁。读取在后台进行，CPU不用等待。
	SAM时还会顺便跟随载波的频率，所以需要定期调用
*/
#define TEF_PHASE_READS	8
typedef struct
{
	uint16_t phase[TEF_PHASE_READS];	//解调器的相位，65536为一周
	uint32_t time[TEF_PHASE_READS];		//每次读取的时间 us
	float level;				//平均电平，没有读取或无效时为负数
} TEF_Monitor;
void TEF_RequestMonitor(void);
bool TEF_TakeMonitor(TEF_Monitor *monitor);	//没有完成时返回false
void TEF_CancelMonitor(void);			//换台后，以前的测量不再有用
void TEF_SetNoiseFloor(float level);		//SSB增益控制的最低电平，避免把噪声放大

/*
	单音滤波始终在工作，它的输出是以音调为中心、约200Hz宽的复数信号，用于文字解码。
	CW的中心是SetCWPitch()的音调，RTTY是两个音的中间，PSK是载波。采样用TunerBus_TakeSample()读取
*/
void TEF_SetRTTYShift(uint16_t hz);		//两个音的间隔，显示的频率是较高的一个。之后需要重新调谐
bool TEF_HasTone(void);				//正在使用以上三种解调方式
uint16_t TEF_SignalTone(void);			//对准时信号应有的音调 Hz，RTTY为较高的音
uint16_t TEF_ToneCenter(void);			//滤波的中心 Hz
bool TEF_ToneMirrored(void);			//输出的频谱是反的
void TEF_StartTone(uint16_t center, uint16_t period);	//开始采样，间隔单位us。center可以与上面的不同，用于找信号

void TEF_Shutdown(void);
void TEF_GetVersion(TEF_Version *ver);

void TEF_Tune(bool am, TEF_TuneMode mode, uint16_t freq);	//FM单位10kHz，AM单位1kHz
void TEF_SetFMFilter(uint16_t width);		//kHz，0为自动带宽。小于56的只能用于BASE补丁
void TEF_SetAMFilter(uint8_t width);		//单位100Hz。原厂补丁只有30、40、60、80
void TEF_SetSSBFilter(uint8_t width);		//单位100Hz，15、21、27或40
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
