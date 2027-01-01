#include "air.h"
#include "radio.h"
#include "settings.h"
#include "channels.h"
#include "demod.h"
#include "input.h"
#include "systick.h"
#include "LCD19264.h"
#include "gui.h"

#define PART(freq)	((freq) % 5)	//25kHz内的第几个频道名
#define SPLIT_FREQ	13700000	//单位10Hz

uint32_t Air_Direct(uint16_t freq)
{
	if(freq > AIR_SPLIT)
		return SPLIT_FREQ + (uint32_t)(freq - AIR_SPLIT) * 250;
	return (uint32_t)freq * 500;
}

uint32_t Air_Carrier(uint16_t freq)
{
	static const uint8_t offset[5] = { 0, 0, 83, 167, 200 };	//.020不是频道，按实际频率处理
	if(freq > AIR_SPLIT)
		return Air_Direct(freq) / 10;
	return (uint32_t)(freq - PART(freq)) * 50 + offset[PART(freq)];
}

uint16_t Air_FromFreq(uint32_t freq)
{
	if(freq > SPLIT_FREQ)
		return AIR_SPLIT + (freq - SPLIT_FREQ) / 250;
	return freq / 500;
}

uint16_t Air_Nearest(uint32_t freq)
{
	if(freq > SPLIT_FREQ)
		return AIR_SPLIT + (freq - SPLIT_FREQ + 125) / 250;
	uint16_t base = freq / 2500 * 5;
	uint16_t rest = freq % 2500;
	return base + (rest < 417 ? 0 : rest < 1250 ? 2 : rest < 2083 ? 3 : 5);
}

uint16_t Air_Step(uint16_t freq, uint16_t step, int8_t dir)
{
	const BandInfo *band = &Bands[BAND_AIR];
	int32_t next;
	
	if(step == AIR_STEP_833)
	{
		next = freq + dir;
		if(PART(next) == 4)	//.020不是频道
			next += dir;
	}
	else if(step == AIR_STEP_25K && PART(freq) != 0)	//回到25kHz间隔的频道上
		next = freq - PART(freq) + (dir > 0 ? AIR_STEP_25K : 0);
	else
		next = freq + dir * (int32_t)step;
	
	if(next > AIR_SPLIT)	//进入137MHz以上，从12.5kHz间隔的第一个频道开始
		next = (step <= AIR_STEP_25K) ? AIR_SPLIT + 5 : Air_Nearest((uint32_t)next * 500);
	else if(next < band->min)
		next = band->min;
	return next;
}

/****************************Squelch****************************/

#define SQUELCH_HYSTERESIS	3	//低于门限3dB才关闭
#define SQUELCH_TAIL		3	//持续0.3s才关闭，避免信号起伏时断续
#define SETTLE_TIME		32	//调谐后电平稳定所需的时间 ms

static volatile bool flagTick = false;
static bool open = true;	//收音芯片的声音是否打开
static bool held = false;
static uint8_t tail = 0;

static void SetOpen(bool on)
{
	if(on != open)
		TEF_SetMute(!on);
	open = on;
}

bool Air_SquelchOpen(void)
{
	return open;
}

void Air_SquelchReset(void)
{
	flagTick = false;
	tail = 0;
	//其余波段没有静噪，离开航空波段时恢复声音
	SetOpen(gRadio.band != BAND_AIR || gSettings.airSquelch == 0 || held);
}

void Air_SquelchInit(void)
{
	open = false;
	Air_SquelchReset();
}

void Air_SquelchHold(bool hold)
{
	held = hold;
	Air_SquelchReset();
}

static void UpdateSquelch(void)
{
	const TEF_Quality *q = &gRadio.quality;
	int16_t level = q->level;
	
	if(q->time < SETTLE_TIME)
		return;
	if(gSettings.airSquelch == 0 || level >= gSettings.airSquelch)
	{
		tail = 0;
		SetOpen(true);
	}
	else if(level >= gSettings.airSquelch - SQUELCH_HYSTERESIS)
		tail = 0;
	else if(open && ++tail >= SQUELCH_TAIL)
	{
		tail = 0;
		SetOpen(false);
	}
}

void Air_Background(void)
{
	if(!flagTick)
		return;
	flagTick = false;
	if(gRadio.band != BAND_AIR || held)
		return;
	Radio_ReadQuality(false);
	UpdateSquelch();
}

void Air_Tick100ms(void)
{
	if(gRadio.band == BAND_AIR)
		flagTick = true;
}

/****************************Scan****************************/

#define SCAN_LEVEL	15	//静噪关闭时使用的停台门限 dBuV
#define SCAN_MARGIN	6	//快速模式下，初步读数低于门限这么多时直接跳过

static uint8_t ScanLevel(void)
{
	return gSettings.airSquelch ? gSettings.airSquelch : SCAN_LEVEL;
}

//通话的边带像噪声，飞机的载波也可能偏差几kHz，所以只看电平
static bool ChannelActive(void)
{
	const TEF_Quality *q = &gRadio.quality;
	int16_t level = ScanLevel();
	
	if(gSettings.seekMode != SEEK_SLOW)
	{
		delay_ms(10);
		Radio_ReadQuality(false);
		if(q->level < level - SCAN_MARGIN)
			return false;
		delay_ms(25);
	}
	else
		delay_ms(35);
	Radio_ReadQuality(false);
	if(q->time < SETTLE_TIME)
	{
		delay_ms(SETTLE_TIME + 1 - q->time);
		Radio_ReadQuality(false);
	}
	if(q->level < level)
		return false;
	delay_ms(15);	//再读一次，排除瞬间的干扰
	Radio_ReadQuality(false);
	return q->level >= level;
}

//扫描时的步进。.005与.000的载波相同，不重复搜索
static uint16_t NextScanFreq(uint16_t freq, int8_t dir)
{
	if(freq > AIR_SPLIT || (freq == AIR_SPLIT && dir > 0))	//12.5kHz间隔
	{
		uint16_t rest = (freq - AIR_SPLIT) % 5;
		if(rest != 0)
			return freq - rest + (dir > 0 ? 5 : 0);
		return freq + dir * 5;
	}
	TEF_Demod mode = Demod_Of(BAND_AIR, freq);
	bool narrow = (mode == TEF_DEMOD_AM || mode == TEF_DEMOD_SAM) && Bands[BAND_AIR].step[gRadio.stepIndex[BAND_AIR]] == AIR_STEP_833;
	do
		freq = Air_Step(freq, narrow ? AIR_STEP_833 : AIR_STEP_25K, dir);
	while(PART(freq) == 1);
	return freq;
}

//137MHz以上不在设定的范围内时，扫描当前频率所在的一段
static void ScanRange(uint16_t freq, uint16_t *min, uint16_t *max)
{
	#define HIGH(mhz)	(AIR_SPLIT + ((mhz) - 137) * 400)
	static const uint16_t part[] = { AIR_SPLIT, HIGH(144), HIGH(148), HIGH(174), HIGH(210) };
	*min = gSettings.airScanMin;
	*max = gSettings.airScanMax;
	if(freq <= AIR_SPLIT || (freq >= *min && freq <= *max))
		return;
	uint8_t i = 1;
	while(i < sizeof(part)/sizeof(part[0]) - 1 && freq > part[i])
		i++;
	*min = part[i - 1];
	*max = part[i];
}

//下一个要扫描的频道，到头后循环
static uint16_t NextChannel(uint16_t freq, int8_t dir, uint16_t min, uint16_t max)
{
	if(gSettings.airScanMemory)
	{
		Channels_Select(BAND_AIR, freq, dir);
		return gChannels[BAND_AIR].freq[gChannels[BAND_AIR].sel];
	}
	if(dir > 0)
		return (freq < min || freq >= max) ? min : NextScanFreq(freq, dir);
	return (freq <= min || freq > max) ? max : NextScanFreq(freq, dir);
}

//短按和左旋钮只停止扫描。长按除了停止之外照常执行，例如存台或继续扫描
static bool ScanStopped(void)
{
	bool stop = (Input_TakeTune() != 0);
	for(uint8_t key = 0; key < KEY_NUM; key++)
	{
		uint8_t press = Input_PeekKey((Key)key);
		if(press == 0)
			continue;
		stop = true;
		if(press == KEY_SHORT)
			Input_TakeKey((Key)key);
	}
	return stop;
}

//停在有信号的频道上收听，期间可以用静音键。信号消失达到设定的时间后返回false，继续扫描
static bool StayOnChannel(bool muted)
{
	uint16_t quiet = 0;	//ms
	
	DispString(7, 77, "HOLD", &Font16);
	Air_SquelchHold(false);
	Radio_SetMute(muted);
	while(!ScanStopped())
	{
		if(gSettings.airResume == 0)
			return true;
		delay_ms(10);
		Radio_Background();
		Radio_ShowMain(false);
		quiet = (gRadio.quality.level >= ScanLevel() - SQUELCH_HYSTERESIS) ? 0 : quiet + 10;
		if(quiet >= gSettings.airResume * 1000)
			return false;
	}
	return true;
}

void Air_Scan(int8_t dir)
{
	uint16_t *freq = &gRadio.freq[BAND_AIR];
	bool muted = gRadio.muted;
	
	if(gSettings.airScanMemory && gChannels[BAND_AIR].num == 0)
	{
		DispString(6, 57, "NO CHANNEL  ", &Font8);
		delay_ms(1000);
		Radio_ShowMain(true);
		return;
	}
	
	// 相邻频段共用端点，整次扫描都按开始时的范围回绕。
	uint16_t min, max;
	ScanRange(*freq, &min, &max);
	Radio_PauseStatus(true);
	Air_SquelchHold(true);
	Radio_SetMute(true);
	while(!ScanStopped())
	{
		if(Input_TakeMute())	//扫描途中没有声音，记下来等停台后生效
			muted = !muted;
		Radio_Background();
		*freq = NextChannel(*freq, dir, min, max);
		gRadio.fine[BAND_AIR] = 0;
		Radio_Tune(Search, *freq);
		GUI_SeekDIR(dir);
		Radio_ShowMain(false);
		if(!ChannelActive())
			continue;
		if(Demod_Current() != TEF_DEMOD_AM)	//扫描时按AM判断电平，停台后再切换
			Radio_Retune();
		bool stay = StayOnChannel(muted);
		muted = gRadio.muted;
		if(stay)
			break;
		Radio_SetMute(true);
		Air_SquelchHold(true);
	}
	Radio_SetChannel(*freq);
	if(Demod_Current() != TEF_DEMOD_AM)
		Radio_Retune();
	Air_SquelchHold(false);
	Radio_SetMute(muted);
	Radio_ShowMain(true);
	Radio_PauseStatus(false);
}

void Air_SeekAll(void)
{
	const ChannelList *list = &gChannels[BAND_AIR];
	uint16_t min = gSettings.airScanMin, max = gSettings.airScanMax;
	uint16_t freq = min;
	bool stop = false;
	bool muted = gRadio.muted;
	
	Air_SquelchHold(true);
	Radio_SetMute(true);
	GUI_SeekALL(min, max, min, list->num, true);
	while(!stop)
	{
		Radio_Tune(Search, freq);
		if(ChannelActive())
			Channels_Insert(BAND_AIR, freq);
		GUI_SeekALL(min, max, freq, list->num, false);
		Radio_Background();
		stop = Input_PeekKey(KEY_M) != 0 || list->num >= Bands[BAND_AIR].channelMax;
		if(freq >= max)
			break;
		freq = NextScanFreq(freq, 1);
	}
	Air_SquelchHold(false);
	Radio_Retune();
	Radio_SetMute(muted);
	DispString(8, 92, stop ? "STOP" : "DONE", &Font8);
	Input_Flush();
}
