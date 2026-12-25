#include "radio.h"
#include "settings.h"
#include "channels.h"
#include "seek.h"
#include "air.h"
#include "input.h"
#include "backlight.h"
#include "power.h"
#include "menu.h"
#include "board.h"
#include "systick.h"
#include "LCD19264.h"
#include "gui.h"
#include "rds.h"
#include "stdlib.h"

Radio gRadio =
{
	.band = BAND_FM,
	.freq = { 144, 522, 2300, 10170, AIR_DEFAULT },
	.stepIndex = { 0, 1, 1, 1, 0 },
	.amFilter = 1,
	.airFilter = 3,	//飞机的载波可能偏差几kHz，用较宽的带宽
	.volume = 18,
};

//中断只设置下面的标志，I2C和EEPROM操作都在主循环里完成
static volatile bool statusPaused = false;
static volatile bool flagQuality = false;
static volatile bool flagStereo = false;
static volatile bool flagRDS = false;
static volatile bool flagRTC = false;	//5分钟定时到

/****************************************************************/

bool Radio_IsAM(void)
{
	return Band_IsAM(gRadio.band);
}

static uint16_t *CurrentFreq(void)
{
	return &gRadio.freq[gRadio.band];
}

static uint16_t CurrentStep(void)
{
	uint16_t step = Bands[gRadio.band].step[gRadio.stepIndex[gRadio.band]];
	if(gRadio.band == BAND_MW && gRadio.mwStep10k && step == 9)
		step = 10;
	return step;
}

uint8_t Radio_SeekStep(void)
{
	if(gRadio.band == BAND_MW && gRadio.mwStep10k)
		return 10;
	return Bands[gRadio.band].seekStep;
}

void Radio_Tune(TEF_TuneMode mode, uint16_t freq)
{
	if(gRadio.band == BAND_AIR)
	{
		TEF_TuneAir(Air_Carrier(freq));
		Air_SquelchReset();
	}
	else
		TEF_Tune(Radio_IsAM(), mode, freq);
}

void Radio_Retune(void)
{
	Radio_Tune(Preset, *CurrentFreq());
}

void Radio_ReadQuality(bool afData)
{
	TEF_GetQuality(Radio_IsAM(), afData, &gRadio.quality);
}

void Radio_ReadStereo(void)
{
	gRadio.stereo = !Radio_IsAM() && TEF_IsStereo();
}

void Radio_ApplyFilter(void)
{
	if(gRadio.band == BAND_AIR)
		TEF_SetAMFilter(gRadio.airFilter);
	else if(Radio_IsAM())
		TEF_SetAMFilter(gRadio.amFilter);
	else
		TEF_SetFMFilter(gRadio.fmFilter);
}

void Radio_ApplyVolume(void)
{
	Amp_SetVolume(gRadio.volume, gSettings.bass, gRadio.muted);
}

void Radio_SetMute(bool mute)
{
	gRadio.muted = mute;
	Radio_ApplyVolume();
}

//衰减只适用于LW、MW和SW的天线输入，航空波段走FM的输入
static void SetAttenuation(uint8_t dB)
{
	if(gRadio.band != BAND_AIR)
		TEF_SetAntennaAttenuation(dB);
}

void Radio_ApplyBias(void)
{
	if(gRadio.bias)
	{
		SetAttenuation(18);
		gpio_bit_set(GPIOA,GPIO_PIN_3);
	}
	else
	{
		gpio_bit_reset(GPIOA,GPIO_PIN_3);
		SetAttenuation(0);
	}
}

//航空波段信号弱，软静音和高切会把通话压低，固定用最弱的一档
void Radio_ApplyProfile(TEF_Profile profile)
{
	bool weak = gRadio.band == BAND_AIR && (profile == TEF_AM_SOFTMUTE || profile == TEF_AM_HIGHCUT);
	TEF_SetProfile(profile, weak ? 0 : gSettings.profile[profile]);
}

/****************************************************************/

void Radio_PauseStatus(bool pause)
{
	statusPaused = pause;
}

void Radio_ShowMain(bool force)
{
	GUI_MainState state =
	{
		.freq = *CurrentFreq(),
		.band = gRadio.band,
		.step = CurrentStep(),
		.fmFilter = gRadio.fmFilter,
		.amFilter = (gRadio.band == BAND_AIR) ? gRadio.airFilter : gRadio.amFilter,
		.filterSelected = gRadio.filterSelected,
		.squelchSelected = gRadio.squelchSelected,
		.squelch = gSettings.airSquelch,
		.squelchOpen = Air_SquelchOpen(),
		.rssi = gRadio.quality.level,
		.stereo = gRadio.stereo,
		.bias = gRadio.bias,
		.battery = Battery_Voltage(),
		.volume = gRadio.volume,
		.muted = gRadio.muted,
		.channel = gChannels[gRadio.band].sel,
	};
	GUI_Main(&state, &sRDSData, force);
}

void Radio_Background(void)
{
	int8_t dir = Input_TakeVolume();
	bool toggleMute = Input_TakeMute();
	
	if(toggleMute)
		gRadio.muted = !gRadio.muted;
	if((dir > 0 && gRadio.volume < VOLUME_MAX) || (dir < 0 && gRadio.volume > 0))
		gRadio.volume += dir;
	if(dir != 0 || toggleMute)
		Radio_ApplyVolume();
	
	if(flagRTC)
	{
		flagRTC = false;
		APO_Tick();
		State_Save(gRadio.band, gRadio.freq, gRadio.volume);
		Settings_SaveAir();
	}
	Air_Background();
}

/****************************************************************/

static bool AirSupported(void)
{
	return TEF_AirSupported(gSettings.tunerHw, gSettings.tunerSw);
}

//加载当前波段需要的补丁，需要几百毫秒。之后收音芯片处于静音，参数需要用ApplyTuner()重新设置
static void LoadPatch(void)
{
	if(gRadio.band == BAND_AIR)
		TEF_LoadAirPatch(gSettings.tunerHw, gSettings.tunerSw);
	else
		TEF_LoadPatch(gSettings.tunerHw, gSettings.tunerSw);
}

static void ApplyTuner(void)
{
	static const TEF_Profile order[TEF_PROFILE_NUM] =
	{
		TEF_AM_NOISE_BLANKER, TEF_AM_SOFTMUTE, TEF_AM_HIGHCUT,
		TEF_FM_NOISE_BLANKER, TEF_FM_SOFTMUTE, TEF_FM_HIGHCUT,
		TEF_FM_STEREO, TEF_FM_STEREO_HIBLEND,
	};
	
	// RF Setting
	Radio_ApplyFilter();
	Radio_Retune();
	TEF_SetStereoMode(gSettings.stereoMode);
	TEF_SetMphSuppression(gSettings.mphSuppression);
	TEF_SetChannelEqualizer(gSettings.channelEqualizer);
	TEF_SetDeemphasis(gSettings.deemphasis);
	
	// Advance Setting
	for(uint8_t i = 0; i < TEF_PROFILE_NUM; i++)
		Radio_ApplyProfile(order[i]);
	
	// Audio Setting
	TEF_SetAudioInput(false);
	TEF_SetAudioOutput(128, 224);
	TEF_SetDACOutput(gSettings.audioSource);
	TEF_SetAudioGain(gSettings.audioGain);
	Radio_ApplyVolume();
	Air_SquelchInit();	//打开声音
	
	TEF_SetLevelOffset(gSettings.levelOffset);
	if(gRadio.band == BAND_AIR)	//这份补丁在调谐之后才接受带宽设置
		Radio_ApplyFilter();
}

void Radio_Init(void)
{
	delay_ms(20);
	Amp_SetVolume(0, false, true);
	
	bool saved = Settings_Load();
	State_Load(&gRadio.band, gRadio.freq, &gRadio.volume);
	if(!saved)	//第一次上电，识别芯片版本
	{
		TEF_Version ver;
		TEF_Boot();
		TEF_GetVersion(&ver);
		gSettings.tunerId = ver.id;
		gSettings.tunerHw = ver.hwMajor;
		gSettings.tunerSw = ver.swMajor;
		Settings_Save();
	}
	if(gRadio.band == BAND_AIR && !AirSupported())
		gRadio.band = BAND_FM;
	LoadPatch();
	Channels_Load();
	
	//rtc set alarm to 5min
	rtc_set_osc(gSettings.lsiFreq);
	rtc_set_time(0);
	rtc_set_alarm(APO_TICK);
	
	ApplyTuner();
	
	// Analog Setting
	DAC_Start(RFSIG_CH);
	
	DispBias(gSettings.lcdBias);
	DispFrame(gSettings.lcdFps);
	DispInverse(gSettings.lcdInvert);
	DispContrast(gSettings.contrast);
	Backlight_Apply();
	Backlight_Wake();
	
	Input_Init();
	Radio_ShowMain(true);
	delay_ms(5);
}

/****************************************************************/

static void AdjustFilter(int8_t dir)
{
	uint8_t *filter = (gRadio.band == BAND_AIR) ? &gRadio.airFilter : Radio_IsAM() ? &gRadio.amFilter : &gRadio.fmFilter;
	uint8_t max = Radio_IsAM() ? TEF_AM_FILTER_MAX : TEF_FM_FILTER_MAX;
	
	if((dir < 0 && *filter == 0) || (dir > 0 && *filter >= max))
		return;
	*filter += dir;
	Radio_ApplyFilter();
}

static void AdjustSquelch(int8_t dir)
{
	uint8_t *squelch = &gSettings.airSquelch;
	if((dir < 0 && *squelch == 0) || (dir > 0 && *squelch >= AIR_SQUELCH_MAX))
		return;
	*squelch += dir;
}

static void AdjustFreq(int8_t dir)
{
	const BandInfo *band = &Bands[gRadio.band];
	int32_t freq = *CurrentFreq() + dir * (int32_t)CurrentStep();
	
	if(gRadio.band == BAND_AIR)
		freq = Air_Step(*CurrentFreq(), CurrentStep(), dir);
	if(freq > band->max)
		freq = band->max;
	else if(freq < band->min)
		freq = band->min;
	*CurrentFreq() = freq;
	Radio_Retune();
}

static void NextStep(void)
{
	uint8_t *index = &gRadio.stepIndex[gRadio.band];
	*index = (*index + 1) % Bands[gRadio.band].stepNum;
}

static void NextBand(void)
{
	uint8_t last = gRadio.band;
	gRadio.band = (last + 1) % NUM_BANDS;
	if(gRadio.band == BAND_AIR && !AirSupported())
		gRadio.band = (gRadio.band + 1) % NUM_BANDS;
	if(gRadio.band != BAND_AIR && last != BAND_AIR)
	{
		Radio_Retune();
		return;
	}
	
	//进入或离开航空波段。先切换画面，再加载补丁
	gRadio.squelchSelected = false;
	if(last == BAND_AIR)
		Settings_SaveAir();
	RDS_Init();
	Amp_SetVolume(gRadio.volume, gSettings.bass, true);
	Radio_ShowMain(true);
	LoadPatch();
	ApplyTuner();
	if(gRadio.bias)
		Radio_ApplyBias();
}

//左旋钮的功能在频率和带宽之间切换，航空波段依次为频率、静噪、带宽
static void NextTarget(void)
{
	if(gRadio.band != BAND_AIR)
		gRadio.filterSelected = !gRadio.filterSelected;
	else if(gRadio.squelchSelected)
	{
		gRadio.squelchSelected = false;
		gRadio.filterSelected = true;
		Settings_SaveAir();
	}
	else if(gRadio.filterSelected)
		gRadio.filterSelected = false;
	else
		gRadio.squelchSelected = true;
}

static void GoChannel(int8_t dir)
{
	ChannelList *list = &gChannels[gRadio.band];
	if(!Channels_Select(gRadio.band, *CurrentFreq(), dir))
		return;
	*CurrentFreq() = list->freq[list->sel];
	Radio_Tune(Radio_IsAM() ? Preset : Jump, *CurrentFreq());
}

//短按切换存台，长按搜台
static void HandleChannelKey(Key key, int8_t dir)
{
	uint8_t press = Input_PeekKey(key);
	if(press == 0)
		return;
	if(gRadio.band == BAND_AIR && press == KEY_LONG)
	{
		Input_TakeKey(key);	//扫描途中再次长按可以跳过当前频道
		Air_Scan(dir);
		return;
	}
	if(press == KEY_SHORT)
		GoChannel(dir);
	else
		Seek_Next(dir);
	RDS_Init();
	Input_TakeKey(key);
}

static void HandleInput(void)
{
	int8_t dir = Input_TakeTune();
	if(dir != 0)
	{
		if(gRadio.squelchSelected)	// 调整静噪门限
			AdjustSquelch(dir);
		else if(gRadio.filterSelected)	// 调整带宽
			AdjustFilter(dir);
		else				// 调整频率
		{
			AdjustFreq(dir);
			RDS_Init();
		}
		Input_TakeTune();	//处理期间的操作不再响应，下同
	}
	
	if(Input_PeekKey(KEY_L) != 0)
	{
		if(Input_PeekKey(KEY_L) == KEY_SHORT)	// 步进切换
			NextStep();
		else					// 波段切换
			NextBand();
		Input_TakeKey(KEY_L);
	}
	
	HandleChannelKey(KEY_U, -1);
	HandleChannelKey(KEY_D, 1);
	
	if(Input_PeekKey(KEY_O) != 0)
	{
		if(Input_PeekKey(KEY_O) == KEY_SHORT)	// 选择左旋钮的功能
			NextTarget();
		else					// 存台
			Channels_Add(gRadio.band, *CurrentFreq());
		Input_TakeKey(KEY_O);
	}
	
	if(Input_TakeKey(KEY_M) != 0)
	{
		RDS_Init();
		Radio_PauseStatus(true);
		Menu_Run();
		Radio_PauseStatus(false);
	}
}

//信号质量输出到表头，信号越差电压越高
static void ShowQuality(void)
{
	const TEF_Quality *q = &gRadio.quality;
	uint16_t value;
	if(Radio_IsAM())
		value = 8*q->noise + 100*q->multipath + 2*abs(q->offset);
	else
		value = 8*q->noise + 4*q->multipath + abs(q->offset);
	DAC_OutVol(RFSIG_CH, value);
}

void Radio_Run(void)
{
	static struct RDSBuffer rds;
	while(1)
	{
		HandleInput();
		
		if(flagQuality)
		{
			flagQuality = false;
			if(gRadio.band != BAND_AIR)	//航空波段由静噪功能读取
				Radio_ReadQuality(false);
			ShowQuality();
		}
		if(flagStereo)
		{
			flagStereo = false;
			Radio_ReadStereo();
		}
		
		Radio_Background();
		
		if(flagRDS)
		{
			flagRDS = false;
			if(gRadio.band == BAND_FM && gRadio.quality.level >= 20 && TEF_ReadRDS(&rds))
				DecodeRDS(&rds);
		}
		Radio_ShowMain(false);
	}
}

/****************************************************************/

void Radio_Tick1ms(void)
{
	static uint8_t timer = 80;
	timer--;
	if(timer == 0)
	{
		timer = 80;
		if(gRadio.band == BAND_FM)
			flagRDS = true;
	}
}

void Radio_Tick100ms(void)
{
	static uint8_t count = 0;
	Air_Tick100ms();
	count++;
	if(count == 10)
		count = 0;
	if(statusPaused)
		return;
	flagQuality = true;
	if(count == 0)
		flagStereo = true;
}

void Radio_TickRTC(void)
{
	flagRTC = true;
}
