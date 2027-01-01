/*
	降噪和SSB噪声电平的算法来自 TEF6686_ESP32 的 TEF6686::updateLevel()，
	https://github.com/PE5PVB/TEF6686_ESP32 ，版本 c732048，Copyright (C) PE5PVB 及其贡献者，
	按 GNU General Public License 第3版或更新版本授权，全文见 LICENSES/GPL-3.0.txt。
*/
#include "demod.h"
#include "radio.h"
#include "settings.h"
#include "air.h"
#include "math.h"

#define COUNT(table)	(sizeof(table)/sizeof(table[0]))

/****************************解调方式****************************/

uint8_t Demod_Slot(uint8_t band, uint16_t freq)
{
	if(band == BAND_AIR)
		return (freq > AIR_SPLIT) ? 4 : 3;
	return band;	//LW、MW、SW
}

bool Demod_Supported(void)
{
	return TEF_ExtSupported(gSettings.tunerHw, gSettings.tunerSw);
}

bool Demod_Allowed(TEF_Demod mode)
{
	if(mode == TEF_DEMOD_AM)
		return true;
	if(gRadio.band == BAND_FM || !Demod_Supported())
		return false;
	if(gRadio.band == BAND_LW || gRadio.band == BAND_MW)	//从AM到CW，没有NFM、RTTY和PSK
		return mode <= TEF_DEMOD_CW;
	return gRadio.band == BAND_SW || mode != TEF_DEMOD_PSK;	//PSK31只在短波使用
}

TEF_Demod Demod_Of(uint8_t band, uint16_t freq)
{
	if(band == BAND_FM || !Demod_Supported())
		return TEF_DEMOD_AM;
	uint8_t mode = gSettings.demod[Demod_Slot(band, freq)];
	return (mode < TEF_DEMOD_NUM) ? (TEF_Demod)mode : TEF_DEMOD_AM;
}

TEF_Demod Demod_Current(void)
{
	return Demod_Of(gRadio.band, gRadio.freq[gRadio.band]);
}

const char *Demod_Name(TEF_Demod mode)
{
	static const char *const name[TEF_DEMOD_NUM] = { "AM", "SAM", "USB", "LSB", "CW", "NFM", "RTTY", "PSK" };
	return name[mode];
}

bool Demod_HasAGC(void)
{
	TEF_Demod mode = Demod_Current();
	return TEF_HasGainHold(gSettings.tunerHw) && (mode == TEF_DEMOD_SAM || Demod_IsSSB(mode));
}

void Demod_Select(int8_t dir)
{
	int8_t mode = Demod_Current() + dir;
	if(mode < 0 || mode >= TEF_DEMOD_NUM || !Demod_Allowed((TEF_Demod)mode))
		return;
	gSettings.demod[Demod_Slot(gRadio.band, gRadio.freq[gRadio.band])] = mode;
}

/****************************带宽****************************/

static const uint16_t WidthFM[] =
{ 0,28,32,36,42,48,56,64,72,84,97,114,133,151,168,184,200,217,236,254,287,311 };
static const uint16_t WidthFMStock[] =
{ 0,56,64,72,84,97,114,133,151,168,184,200,217,236,254,287,311 };
static const uint16_t WidthAM[] = { 18,20,24,30,35,40,47,51,60,70,80,100,120,170 };
static const uint16_t WidthStock[] = { 30,40,60,80 };	//芯片自带的
static const uint16_t WidthSSB[] = { 15,21,27,40 };
static const uint16_t WidthCW[] = { 2,15,21,27 };

#define LIST(table)	(FilterList){ table, COUNT(table), 0 }

static uint8_t *FilterValue(void)
{
	switch(Demod_Current())
	{
		case TEF_DEMOD_SAM:	return &gSettings.samFilter;
		case TEF_DEMOD_USB:
		case TEF_DEMOD_LSB:	return &gSettings.ssbFilter;
		case TEF_DEMOD_CW:
		case TEF_DEMOD_RTTY:
		case TEF_DEMOD_PSK:	return &gSettings.cwFilter;
		case TEF_DEMOD_NFM:	return &gSettings.nfmFilter;
		default:		return (gRadio.band == BAND_AIR) ? &gRadio.airFilter : &gRadio.amFilter;
	}
}

FilterList Demod_Filters(void)
{
	FilterList list;
	uint16_t value;
	if(gRadio.band == BAND_FM)
	{
		list = (Demod_Supported() && gSettings.fmFast) ? LIST(WidthFM) : LIST(WidthFMStock);
		value = gRadio.fmFilter;
	}
	else
	{
		TEF_Demod mode = Demod_Current();
		value = *FilterValue();
		if(Demod_IsText(mode))
			list = LIST(WidthCW);
		else if(Demod_IsSSB(mode))
			list = LIST(WidthSSB);
		else if(mode == TEF_DEMOD_AM && Demod_Supported())
			list = LIST(WidthAM);
		else
			list = LIST(WidthStock);
	}
	while(list.sel < list.num - 1 && list.width[list.sel] < value)
		list.sel++;
	return list;
}

bool Demod_SelectFilter(int8_t dir)
{
	FilterList list = Demod_Filters();
	if((dir < 0 && list.sel == 0) || (dir > 0 && list.sel >= list.num - 1))
		return false;
	if(gRadio.band == BAND_FM)
		gRadio.fmFilter = list.width[list.sel + dir];
	else
		*FilterValue() = list.width[list.sel + dir];
	return true;
}

/****************************降噪****************************/

#define NR_CUT		20.0f	//dB
#define PHASE_UNIT	(3.14159265f / 32768)
#define GAIN_MIN	(-59)	//芯片允许的范围，dB

static volatile bool flagTick = false;
static bool held = false;
static float cut = 0;		//当前把音量降低多少 dB

//以下在换台后重新开始
static float real, imaginary;	//相位变化的平均方向，长度表示有没有载波
static float average;		//SSB的平均电平
static float lowest, lowestBefore;	//最近两段时间的最低电平，当作噪声
static float floorSet;		//写入芯片的最低电平，换台时保留
static uint8_t count, hold, open;

void Demod_ApplyGain(void)
{
	int8_t gain = gSettings.audioGain - (int8_t)cut;
	TEF_SetAudioGain(gain < GAIN_MIN ? GAIN_MIN : gain);
}

static void SetCut(float value)
{
	bool changed = (int8_t)value != (int8_t)cut;
	cut = value;
	if(changed)
		Demod_ApplyGain();
}

void Demod_Reset(bool restarted)
{
	TEF_CancelMonitor();
	real = imaginary = average = 0;
	lowest = lowestBefore = 0;
	count = hold = open = 0;
	if(restarted)
		floorSet = 0;
}

void Demod_Hold(bool on)
{
	held = on;
	if(on)
		SetCut(0);
}

static float Limit(float value, float max)
{
	return (value < 0) ? 0 : (value > max) ? max : value;
}

//有载波时，相隔时间相同的两次读数之间相位的变化也相同；只有噪声时是随机的。
//返回0到1，噪声为0到0.3，有台为0.6到1
static float MeasureCarrier(const TEF_Monitor *m)
{
	float c = 0, s = 0;
	uint8_t num = 0;
	uint32_t shortest = m->time[1] - m->time[0];
	for(uint8_t i = 2; i < TEF_PHASE_READS; i++)
	{
		uint32_t gap = m->time[i] - m->time[i - 1];
		if(gap < shortest)
			shortest = gap;
	}
	for(uint8_t i = 1; i < TEF_PHASE_READS; i++)
	{
		if(m->time[i] - m->time[i - 1] > shortest + shortest / 8)	//中间插入了别的传输，间隔不同
			continue;
		float turn = (int16_t)(m->phase[i] - m->phase[i - 1]) * PHASE_UNIT;
		c += cosf(turn);
		s += sinf(turn);
		num++;
	}
	real += (c / num - real) * 0.3f;
	imaginary += (s / num - imaginary) * 0.3f;
	return sqrtf(real*real + imaginary*imaginary);
}

static void UpdateAM(float carrier)
{
	if(carrier > 0.5f)	//弱台保持打开2s
		hold = 20;
	else if(hold > 0)
		hold--;
	float target = (hold > 0) ? 0 : Limit((0.5f - carrier) / 0.25f, 1) * NR_CUT;
	if(target > cut)	//慢慢降低，很快恢复
		SetCut((target < cut + 1.5f) ? target : cut + 1.5f);
	else
		SetCut((target > cut - 4) ? target : cut - 4);
}

static void UpdateSSB(float carrier, float now)
{
	if(now < 0)
		return;
	average += (now - average) * (average == 0 ? 1 : 0.3f);
	float noise = (lowestBefore == 0 || lowest < lowestBefore) ? lowest : lowestBefore;
	
	if(gSettings.nr)
	{
		float ratio = (noise > 0) ? average / noise : 10;	//还不知道噪声的大小时保持打开
		if(ratio > 1.6f || carrier > 0.5f)	//保持打开0.5s
			open = 5;
		else if(open > 0)
			open--;
		float target = (open > 0) ? 0 : Limit((1.6f - ratio) / 0.4f, 1) * NR_CUT;
		SetCut((target > cut + 2) ? cut + 2 : target);
	}
	else
		SetCut(0);
	
	if(count < 5)	//换台后等待稳定
	{
		count++;
		return;
	}
	if(carrier > 0.5f)
		return;
	if(lowest == 0 || average < lowest)
		lowest = average;
	if(++count >= 35)	//每3s一段
	{
		count = 5;
		lowestBefore = lowest;
		lowest = average;
	}
	noise = (lowestBefore == 0 || lowest < lowestBefore) ? lowest : lowestBefore;
	float level = noise * 5;
	if(lowestBefore == 0 && level >= floorSet)	//时间太短，还不能确定是噪声还是信号
		return;
	if(floorSet == 0 || level > floorSet * 1.12f || level < floorSet * 0.89f)
	{
		TEF_SetNoiseFloor(level);
		floorSet = level;
	}
}

static bool Needed(void)
{
	TEF_Demod mode = Demod_Current();
	return gRadio.band != BAND_FM && TEF_LoadedPatch() != TEF_PATCH_STD
		&& mode != TEF_DEMOD_NFM && (mode != TEF_DEMOD_AM || gSettings.nr);
}

//每100ms在后台读取一次，读完后再计算
void Demod_Background(void)
{
	static uint8_t toneTimer = 0;
	TEF_Monitor monitor;
	if(TEF_TakeMonitor(&monitor) && Needed() && !held && !gRadio.muted)
	{
		float carrier = MeasureCarrier(&monitor);
		if(Demod_Current() == TEF_DEMOD_AM)
			UpdateAM(carrier);
		else
			UpdateSSB(carrier, monitor.level);
	}
	if(!flagTick)
		return;
	flagTick = false;
	
	if(!Needed())
	{
		if(cut != 0)
			SetCut(0);
		return;
	}
	if(held || gRadio.muted)	//搜台和扫描期间也是静音
		return;
	TEF_RequestMonitor();
	if(TEF_HasTone() && ++toneTimer >= 3)
	{
		toneTimer = 0;
		TEF_UpdateTone();
	}
}

void Demod_Tick100ms(void)
{
	flagTick = true;
}
