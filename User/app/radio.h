#ifndef __RADIO_H
#define __RADIO_H

//收音机的当前状态，以及主界面和后台任务

#include "gd32f10x.h"
#include "stdbool.h"
#include "band.h"
#include "tef668x.h"

typedef struct
{
	uint8_t band;
	uint16_t freq[NUM_BANDS];
	uint16_t fine[NUM_BANDS];	//频率在freq的基础上增加的部分，单位10Hz。FM不使用
	uint8_t stepIndex[NUM_BANDS];	//各波段当前的步进序号
	uint8_t fineStep;		//SSB的步进序号，各波段共用
	bool mwStep10k;			//MW步进和搜台按10kHz，否则9kHz
	
	uint16_t fmFilter;		//kHz，0为自动带宽
	uint8_t amFilter;		//AM的带宽，单位100Hz。其余解调方式见gSettings
	uint8_t airFilter;		//航空波段单独设置
	bool filterSelected;		//左旋钮调节带宽而不是频率
	bool squelchSelected;		//左旋钮调节静噪门限，仅用于航空波段
	
	uint8_t volume;			//[0,32]
	bool muted;
	bool bias;			//天线偏馈
	
	TEF_Quality quality;		//最近一次读取的信号质量
	bool stereo;
} Radio;

extern Radio gRadio;

void Radio_Init(void);
void Radio_Run(void);			//主循环，不返回

void Radio_Background(void);		//所有等待用户操作的循环都要调用
void Radio_PauseStatus(bool pause);	//菜单和搜台期间不自动刷新信号质量
void Radio_ShowMain(bool force);
void Radio_ShowTop(bool force);		//只画上半屏，下半屏用于设置面板

bool Radio_IsAM(void);
uint8_t Radio_SeekStep(void);
void Radio_Tune(TEF_TuneMode mode, uint16_t freq);	//只调谐，不改变gRadio.freq
void Radio_Retune(void);				//回到当前频率
void Radio_SetChannel(uint16_t freq);			//改变当前频率，不调谐
void Radio_ApplyMode(void);				//解调方式、带宽等改变后调用，需要时更换芯片的补丁
void Radio_ChangeMode(int8_t dir);			//切换解调方式
void Radio_ChangeFilter(int8_t dir);			//切换带宽
void Radio_ApplyFastFM(void);				//打开或关闭FM快速换台后调用
void Radio_ApplyRTTY(void);				//RTTY的参数改变后调用
void Radio_SaveDemod(void);
void Radio_ReadQuality(bool afData);
void Radio_ReadStereo(void);
void Radio_ApplyFilter(void);
void Radio_ApplyVolume(void);
void Radio_SetMute(bool mute);
void Radio_ApplyBias(void);
void Radio_ApplyProfile(TEF_Profile profile);

//在中断里调用
void Radio_Tick1ms(void);
void Radio_Tick100ms(void);
void Radio_TickRTC(void);

#endif
