#include "seek.h"
#include "radio.h"
#include "settings.h"
#include "channels.h"
#include "air.h"
#include "input.h"
#include "systick.h"
#include "LCD19264.h"
#include "gui.h"

//SW快速搜台只搜索广播段，单位kHz
static const uint16_t SWRange[][2] =
{
	{2300, 2500},
	{3200, 3400},
	{3900, 4000},
	{4750, 5060},
	{5900, 6200},
	{7100, 7600},
	{9100, 10000},
	{11600, 12100},
	{13500, 13870},
	{15100, 15800},
	{17480, 17900},
	{18900, 19020},
	{21450, 21850},
	{25600, 26100}
};
#define SW_RANGE_NUM	(sizeof(SWRange)/sizeof(SWRange[0]))
#define SW_SEEK_MIN	2300	//再低基本没有广播，全波段搜台不搜索。单次搜台只在已经低于此频率时才搜索

/****************************************************************/

//延时后读取信号质量。调谐后经过的时间不足ready时，再等retry后重读
static void ReadAfter(uint8_t ms, uint8_t ready, uint8_t retry)
{
	delay_ms(ms);
	Radio_ReadQuality(false);
	if(gRadio.quality.time < ready)
	{
		delay_ms(retry);
		Radio_ReadQuality(false);
	}
}

//等到调谐后32ms以上，此时信号质量才稳定
static void ReadStable(uint8_t ms, uint8_t until)
{
	delay_ms(ms);
	Radio_ReadQuality(false);
	if(gRadio.quality.time < 32)
	{
		delay_ms(until - gRadio.quality.time);
		Radio_ReadQuality(false);
	}
}

static bool OffsetWithin(int8_t limit)
{
	return gRadio.quality.offset <= limit && gRadio.quality.offset >= -limit;
}

static bool FMQualityOK(void)
{
	const TEF_Quality *q = &gRadio.quality;
	return q->level >= gSettings.seekLevel && q->noise < 20 && q->multipath < 23 && OffsetWithin(7);
}

static bool AMQualityOK(uint16_t noise, int8_t offset)
{
	const TEF_Quality *q = &gRadio.quality;
	return q->level >= gSettings.seekLevel + 10 && q->noise < noise && OffsetWithin(offset);
}

static bool FMStationFound(void)
{
	const TEF_Quality *q = &gRadio.quality;
	switch(gSettings.seekMode)
	{
		case SEEK_AF:
			delay_ms(10);
			Radio_ReadQuality(true);
			return q->afReady && FMQualityOK();
		
		case SEEK_FAST:
			ReadAfter(5, 4, 2);  // Reliable RSSI, First USN,WAM,Offset
			if(q->level < gSettings.seekLevel || q->noise > 33 || q->multipath > 33)
				return false;
			ReadStable(32, 33);
			break;
		
		case SEEK_SLOW:
			ReadStable(35, 35);
			break;
		
		default:
			return false;
	}
	Radio_ReadStereo();
	return (gRadio.stereo && q->level >= 12) || FMQualityOK();
}

static bool AMStationFound(void)
{
	if(gSettings.seekMode != SEEK_SLOW)
	{
		ReadAfter(9, 8, 2);  // Reliable Offset, First RSSI,USN,WAM
		if(!OffsetWithin(3) || gRadio.quality.noise > 50)
			return false;
		ReadStable(32, 33);
		return AMQualityOK(35, 2);
	}
	
	ReadStable(35, 35);
	if(AMQualityOK(35, 3))
		return true;
	delay_ms(5);
	Radio_ReadQuality(false);
	return AMQualityOK(25, 2);
}

static bool StationFound(void)
{
	return Radio_IsAM() ? AMStationFound() : FMStationFound();
}

//搜台时临时使用的带宽。FM设为自动带宽时保持自动
static void SetSeekFilter(uint16_t fm, uint8_t am)
{
	if(Radio_IsAM())
		TEF_SetAMFilter(am);
	else
		TEF_SetFMFilter(gRadio.fmFilter == 0 ? 0 : fm);
}

/****************************************************************/

void Seek_Next(int8_t dir)
{
	const BandInfo *band = &Bands[gRadio.band];
	uint16_t *current = &gRadio.freq[gRadio.band];
	uint16_t freq = *current;
	uint8_t step = Radio_SeekStep();
	bool low = gRadio.band == BAND_SW && freq < SW_SEEK_MIN;
	uint16_t min = (gRadio.band == BAND_SW && !low) ? SW_SEEK_MIN : band->min;
	bool afMode = gSettings.seekMode == SEEK_AF && gRadio.band == BAND_FM;	//不中断当前台的声音
	bool found = false;
	
	Radio_PauseStatus(true);
	if(!afMode)
	{
		Radio_SetMute(true);
		SetSeekFilter(168, 40);
	}
	
	while(1)
	{
		GUI_SeekDIR(dir);
		if(Input_TakeTune() != 0)	//中止，停在当前位置
		{
			Radio_SetChannel(freq);
			break;
		}
		freq += dir * step;
		if(low)		//从1711等频率开始时，先对齐到步进的整数倍
			freq = ((dir > 0) ? freq : freq + step - 1) / step * step;
		if(freq > band->max || freq < min)
			break;
		if(afMode)
		{
			Radio_Tune(AF_Update, freq);
			delay_ms(100);
		}
		else
			Radio_Tune(Search, freq);
		if(StationFound())
		{
			Radio_SetChannel(freq);
			found = true;
			break;
		}
	}
	
	//搜到电台、中止或到达波段边缘都从这里退出
	Radio_Retune();
	Radio_ShowMain(true);
	if(!afMode)
		Radio_ApplyFilter();
	if(!afMode || !found)	//AF模式搜到台时保持原来的静音状态
	{
		Input_TakeMute();	//搜台期间按下的静音键无效
		Radio_SetMute(false);
	}
	Radio_PauseStatus(false);
}

/****************************************************************/

//按MENU键或存满时停止
static bool ScanStopped(void)
{
	return Input_PeekKey(KEY_M) != 0 || gChannels[gRadio.band].num >= Bands[gRadio.band].channelMax;
}

//搜索[min,max]，showMin和showMax为进度条的范围
static void ScanRange(uint16_t min, uint16_t max, uint16_t showMin, uint16_t showMax)
{
	ChannelList *list = &gChannels[gRadio.band];
	for(uint32_t freq = min; freq <= max; freq += Radio_SeekStep())
	{
		Radio_Tune(Search, freq);
		if(StationFound())
			list->freq[list->num++] = freq;
		GUI_SeekALL(showMin, showMax, freq, list->num, false);
		Radio_Background();
		if(ScanStopped())
			return;
	}
}

void Seek_All(void)
{
	const BandInfo *band = &Bands[gRadio.band];
	ChannelList *list = &gChannels[gRadio.band];
	uint16_t min = (gRadio.band == BAND_SW) ? SW_SEEK_MIN : band->min, max = band->max;
	
	if(gRadio.band == BAND_AIR)
	{
		Air_SeekAll();
		return;
	}
	Radio_SetMute(true);
	SetSeekFilter(56, 40);
	list->num = 0;
	list->sel = 0;
	GUI_SeekALL(min, max, min, 0, true);
	
	if(gRadio.band == BAND_SW && gSettings.seekMode != SEEK_SLOW)
	{
		for(uint8_t i = 0; i < SW_RANGE_NUM && !ScanStopped(); i++)
			ScanRange(SWRange[i][0], SWRange[i][1], SWRange[0][0], SWRange[SW_RANGE_NUM-1][1]);
	}
	else
	{
		if(gRadio.band == BAND_FM)
			min = gSettings.scanMin, max = gSettings.scanMax;
		else if(gRadio.band == BAND_MW && gRadio.mwStep10k)
			min = 530;	//10kHz步进的频点从530开始
		ScanRange(min, max, min, max);
	}
	
	Radio_ApplyFilter();
	Radio_Retune();
	Radio_SetMute(false);
	DispString(8, 92, Input_PeekKey(KEY_M) != 0 ? "STOP" : "DONE", &Font8);
	Input_Flush();
}
