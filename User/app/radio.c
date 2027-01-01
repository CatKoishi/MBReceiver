#include "radio.h"
#include "settings.h"
#include "channels.h"
#include "seek.h"
#include "air.h"
#include "demod.h"
#include "text.h"
#include "decoder.h"
#include "input.h"
#include "backlight.h"
#include "power.h"
#include "menu.h"
#include "board.h"
#include "systick.h"
#include "LCD19264.h"
#include "gui.h"
#include "gui_row.h"
#include "rds.h"
#include "stdlib.h"

Radio gRadio =
{
	.band = BAND_FM,
	.freq = { 144, 522, 2300, 10170, AIR_DEFAULT },
	.stepIndex = { 0, 1, 1, 1, 0 },
	.amFilter = 40,
	.airFilter = 80,	//飞机的载波可能偏差几kHz，用较宽的带宽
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

static uint16_t *CurrentFine(void)
{
	return &gRadio.fine[gRadio.band];
}

//按实际频率调谐，而不是按频道名或波段的步进
static bool UsesDirect(void)
{
	TEF_Demod mode = Demod_Current();
	if(gRadio.band == BAND_AIR)
		return *CurrentFreq() > AIR_SPLIT || (mode != TEF_DEMOD_AM && mode != TEF_DEMOD_SAM);
	return Demod_IsSSB(mode);
}

//当前频率，单位10Hz。FM不使用
static uint32_t CurrentDirect(void)
{
	uint16_t freq = *CurrentFreq();
	if(gRadio.band != BAND_AIR)
		return freq * 100UL + (Demod_IsSSB(Demod_Current()) ? *CurrentFine() : 0);
	if(!UsesDirect())
		return Air_Carrier(freq) * 10;
	return Air_Direct(freq) + *CurrentFine();
}

static void SetDirect(uint32_t freq)
{
	if(gRadio.band != BAND_AIR)
	{
		*CurrentFreq() = freq / 100;
		*CurrentFine() = freq % 100;
		return;
	}
	*CurrentFreq() = Air_FromFreq(freq);	//可能越过137MHz，解调方式随之改变
	if(UsesDirect() && (Demod_IsSSB(Demod_Current()) || *CurrentFreq() <= AIR_SPLIT))
		*CurrentFine() = freq - Air_Direct(*CurrentFreq());
	else
	{
		*CurrentFreq() = Air_Nearest(freq);
		*CurrentFine() = 0;
	}
}

typedef struct
{
	uint32_t freq;		//单位10Hz
	const char *name;	//主界面上显示的文字
} DirectStep;

static const DirectStep SSBSteps[] =
{
	{ 100, "1KHz" }, { 10, "100Hz" }, { 1, "10Hz" }, { 10000, "100K" }, { 100000, "1M" },
};
//137MHz以上，以及航空波段的NFM
static const DirectStep ChannelSteps[] =
{
	{ 1250, "12.5K" }, { 500, "5K" }, { 10000, "100K" }, { 100000, "1M" },
};
#define SSB_STEP_NUM	(sizeof(SSBSteps)/sizeof(SSBSteps[0]))

//LW和MW的范围小，不使用太大的步进。步进各波段共用，超出时当作1kHz，回到其他波段后仍是原来的
static uint8_t FineStepNum(void)
{
	return (gRadio.band == BAND_LW) ? 3 : (gRadio.band == BAND_MW) ? 4 : SSB_STEP_NUM;
}

static uint8_t FineStep(void)
{
	return (gRadio.fineStep < FineStepNum()) ? gRadio.fineStep : 0;
}

static const DirectStep *CurrentDirectStep(void)
{
	if(Demod_IsSSB(Demod_Current()))
		return &SSBSteps[FineStep()];
	return &ChannelSteps[gRadio.stepIndex[BAND_AIR]];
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

static void ApplyAMFilter(TEF_Demod mode);

/*
	按指定的解调方式调谐，freq单位10Hz。解调方式变化时，与它有关的参数也要重新设置。
	LW、MW、SW和航空波段在运行中就可以切换，前提是已经加载了需要的补丁，见NeededPatch()
*/
static void TuneAM(TEF_TuneMode tune, TEF_Demod mode, uint32_t freq)
{
	bool changed = TEF_SetDemod(mode);
	bool retuned = true;
	if(changed)
	{
		Radio_ApplyProfile(TEF_AM_SOFTMUTE);
		Radio_ApplyProfile(TEF_AM_HIGHCUT);
		if(tune == Search)	//搜台和扫描按AM判断信号
			TEF_SetAMFilter(gRadio.band == BAND_AIR ? gRadio.airFilter : 40);
		else
			ApplyAMFilter(mode);
		TEF_SetGainHold(gSettings.agcFast);
	}
	if(mode == TEF_DEMOD_SAM || Demod_IsSSB(mode))
		retuned = TEF_TuneFine(freq * 10);
	else if(gRadio.band == BAND_AIR)
		TEF_TuneAir(freq / 10);
	else
		TEF_Tune(true, tune, freq / 100);
	
	if(!retuned)	//只移动了解调的频率，声音没有中断
		return;
	if(changed && Demod_IsText(mode))
		ApplyAMFilter(mode);	//单音滤波的方向在调谐后才确定
	if(gRadio.band == BAND_AIR)
		Air_SquelchReset();
	Demod_Reset(changed);
}

void Radio_Tune(TEF_TuneMode mode, uint16_t freq)
{
	if(gRadio.band == BAND_FM)
	{
		TEF_Tune(false, mode, freq);
		return;
	}
	TuneAM(mode, (mode == Search) ? TEF_DEMOD_AM : Demod_Of(gRadio.band, freq),
		(gRadio.band == BAND_AIR) ? Air_Carrier(freq) * 10 : freq * 100UL);
}

void Radio_Retune(void)
{
	if(gRadio.band == BAND_FM)
		TEF_Tune(false, Preset, *CurrentFreq());
	else
		TuneAM(Preset, Demod_Current(), CurrentDirect());
}

void Radio_SetChannel(uint16_t freq)
{
	*CurrentFreq() = freq;
	*CurrentFine() = 0;
	if(gRadio.band == BAND_AIR && UsesDirect())	//频道名换算为实际频率
		SetDirect(Air_Carrier(freq) * 10);
}

//存台只保存到最接近的频道
static uint16_t ChannelToStore(void)
{
	if(gRadio.band == BAND_FM || !UsesDirect())
		return *CurrentFreq();
	uint32_t freq = CurrentDirect();
	if(gRadio.band == BAND_AIR)
		return Air_Nearest(freq);
	uint16_t khz = (freq + 50) / 100;
	return (khz > Bands[gRadio.band].max) ? Bands[gRadio.band].max : khz;
}

void Radio_ReadQuality(bool afData)
{
	TEF_GetQuality(Radio_IsAM(), afData, &gRadio.quality);
}

void Radio_ReadStereo(void)
{
	gRadio.stereo = !Radio_IsAM() && TEF_IsStereo();
}

static void ApplyAMFilter(TEF_Demod mode)
{
	switch(mode)
	{
		case TEF_DEMOD_SAM:
			TEF_SetAMFilter(gSettings.samFilter);
			break;
		case TEF_DEMOD_USB:
		case TEF_DEMOD_LSB:
			TEF_SetSSBFilter(gSettings.ssbFilter);
			break;
		case TEF_DEMOD_CW:	//最窄的一档由单音滤波完成
		case TEF_DEMOD_RTTY:
		case TEF_DEMOD_PSK:
			TEF_SetSSBFilter(gSettings.cwFilter < 15 ? 15 : gSettings.cwFilter);
			TEF_SetToneFilter(gSettings.cwFilter < 15);
			break;
		case TEF_DEMOD_NFM:
			TEF_SetAMFilter(gSettings.nfmFilter);
			break;
		default:
			TEF_SetAMFilter(gRadio.band == BAND_AIR ? gRadio.airFilter : gRadio.amFilter);
			break;
	}
}

void Radio_ApplyFilter(void)
{
	if(gRadio.band == BAND_FM)
		TEF_SetFMFilter(gRadio.fmFilter);
	else
		ApplyAMFilter(Demod_Current());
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

//航空波段信号弱，软静音和高切会把通话压低，固定用最弱的一档。SSB等没有载波，也是这样
void Radio_ApplyProfile(TEF_Profile profile)
{
	bool weak = (gRadio.band == BAND_AIR || Demod_Current() != TEF_DEMOD_AM)
		&& (profile == TEF_AM_SOFTMUTE || profile == TEF_AM_HIGHCUT);
	TEF_SetProfile(profile, weak ? 0 : gSettings.profile[profile]);
}

/****************************************************************/

void Radio_PauseStatus(bool pause)
{
	statusPaused = pause;
}

static void Show(bool force, bool topOnly)
{
	FilterList filter = Demod_Filters();
	bool direct = gRadio.band != BAND_FM && UsesDirect();
	TEF_Demod mode = Demod_Current();
	GUI_MainState state =
	{
		.freq = *CurrentFreq(),
		.band = gRadio.band,
		.step = CurrentStep(),
		.stepName = direct ? CurrentDirectStep()->name : 0,
		.filter = filter.width[filter.sel],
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
		.topOnly = topOnly,
	};
	if(gRadio.band != BAND_FM)
	{
		uint32_t freq = direct ? CurrentDirect() : 0;
		state.khz = direct ? freq / 100 : (gRadio.band == BAND_AIR) ? *CurrentFreq() * 5UL : *CurrentFreq();
		state.fine = freq % 100;
		state.showFine = Demod_IsSSB(mode) || state.fine != 0;
		if(Demod_Supported())
		{
			state.mode = Demod_Name(mode);
			state.nr = gSettings.nr && mode != TEF_DEMOD_NFM;
			if(Demod_HasAGC())
				state.agc = gSettings.agcFast ? "AGC-F" : "AGC-S";
		}
	}
	static bool textShown = false;
	bool text = Text_Active() && !topOnly;
	if(text != textShown)	//在两种界面之间切换时全部重画
		force = true;
	textShown = text;
	if(text)
		GUI_Text(&state, Text_View(), force);
	else
		GUI_Main(&state, &sRDSData, force);
}

void Radio_ShowMain(bool force)
{
	Show(force, false);
}

void Radio_ShowTop(bool force)
{
	Show(force, true);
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
		Radio_SaveDemod();
	}
	Air_Background();
	Demod_Background();
	Text_Background(CurrentDirect());
}

/****************************************************************/

//当前波段和设置需要哪一份补丁
static TEF_Patch NeededPatch(void)
{
	if(!Demod_Supported())
		return TEF_PATCH_STD;
	if(gRadio.band == BAND_AIR)
		return TEF_PATCH_AIR;
	if(gRadio.band == BAND_FM)
		return gSettings.fmFast ? TEF_PATCH_BASE : TEF_PATCH_STD;
	if(Demod_Current() != TEF_DEMOD_AM)
		return TEF_PATCH_HF;
	
	//BASE和HF都可以收听AM，已经加载时不必更换
	TEF_Patch loaded = TEF_LoadedPatch();
	if(loaded == TEF_PATCH_BASE || loaded == TEF_PATCH_HF)
		return loaded;
	if(gSettings.fmFast)
		return TEF_PATCH_BASE;
	uint8_t width = gRadio.amFilter;	//原厂补丁不能降噪，也只有4档带宽
	bool stock = !gSettings.nr && (width == 30 || width == 40 || width == 60 || width == 80);
	return stock ? TEF_PATCH_STD : TEF_PATCH_HF;
}

//加载当前波段需要的补丁，需要几百毫秒。之后收音芯片处于静音，参数需要用ApplyTuner()重新设置
static void LoadPatch(void)
{
	TEF_LoadPatch(NeededPatch(), gSettings.tunerHw, gSettings.tunerSw);
	TEF_SetCWPitch(gSettings.cwPitch * 10);
	TEF_SetRTTYShift(RttyModes[gSettings.rttyMode].shift);
	Demod_Reset(true);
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
	Demod_ApplyGain();
	Radio_ApplyVolume();
	Air_SquelchInit();	//打开声音
	
	TEF_SetLevelOffset(gSettings.levelOffset);
	if(TEF_LoadedPatch() != TEF_PATCH_STD)	//这些补丁在调谐之后才接受带宽设置
		Radio_ApplyFilter();
}

//更换补丁并恢复所有参数
static void ReloadTuner(void)
{
	Amp_SetVolume(gRadio.volume, gSettings.bass, true);
	LoadPatch();
	ApplyTuner();
	if(gRadio.bias)
		Radio_ApplyBias();
}

void Radio_ApplyMode(void)
{
	if(NeededPatch() != TEF_LoadedPatch())
		ReloadTuner();
	else
		Radio_Retune();
}

void Radio_ChangeMode(int8_t dir)
{
	TEF_Demod last = Demod_Current();
	uint32_t freq = CurrentDirect();
	Demod_Select(dir);
	if(Demod_Current() == last)
		return;
	if(gRadio.band == BAND_AIR)	//频道名和实际频率互相换算
		SetDirect(freq);
	Radio_ApplyMode();
}

void Radio_ChangeFilter(int8_t dir)
{
	if(!Demod_SelectFilter(dir))
		return;
	if(NeededPatch() != TEF_LoadedPatch())
		ReloadTuner();
	else
		Radio_ApplyFilter();
}

void Radio_ApplyFastFM(void)
{
	if(!gSettings.fmFast && gRadio.fmFilter != 0 && gRadio.fmFilter < 56)
		gRadio.fmFilter = 56;
	if(NeededPatch() != TEF_LoadedPatch())
		ReloadTuner();
}

void Radio_ApplyRTTY(void)
{
	TEF_SetRTTYShift(RttyModes[gSettings.rttyMode].shift);
	Radio_Retune();
}

void Radio_SaveDemod(void)
{
	FineState fine =
	{
		.sw = gRadio.fine[BAND_SW], .air = gRadio.fine[BAND_AIR],
		.lw = gRadio.fine[BAND_LW], .mw = gRadio.fine[BAND_MW],
		.step = gRadio.fineStep,
	};
	Settings_SaveDemod(&fine);
}

static void LoadDemod(void)
{
	FineState fine = { .step = 1 };
	Settings_LoadDemod(&fine);
	gRadio.fine[BAND_SW] = (fine.sw < 100) ? fine.sw : 0;
	gRadio.fine[BAND_AIR] = (fine.air < 500) ? fine.air : 0;
	gRadio.fine[BAND_LW] = (fine.lw < 100) ? fine.lw : 0;
	gRadio.fine[BAND_MW] = (fine.mw < 100) ? fine.mw : 0;
	gRadio.fineStep = (fine.step < SSB_STEP_NUM) ? fine.step : 1;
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
	LoadDemod();
	if(gRadio.band == BAND_AIR && !Demod_Supported())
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

static void AdjustSquelch(int8_t dir)
{
	uint8_t *squelch = &gSettings.airSquelch;
	if((dir < 0 && *squelch == 0) || (dir > 0 && *squelch >= AIR_SQUELCH_MAX))
		return;
	*squelch += dir;
}

//10Hz到12.5kHz的步进先对齐到步进的整数倍
static void AdjustDirect(int8_t dir)
{
	const BandInfo *band = &Bands[gRadio.band];
	bool air = (gRadio.band == BAND_AIR);
	int32_t step = CurrentDirectStep()->freq;
	int32_t freq = CurrentDirect();
	int32_t rest = (step <= 1250) ? freq % step : 0;
	int32_t min = air ? Air_Direct(band->min) : band->min * 100UL;
	int32_t max = air ? Air_Direct(band->max) : band->max * 100UL;
	
	freq += (rest == 0) ? dir * step : (dir > 0) ? step - rest : -rest;
	SetDirect(freq < min ? min : freq > max ? max : freq);
}

static void AdjustFreq(int8_t dir)
{
	const BandInfo *band = &Bands[gRadio.band];
	if(gRadio.band != BAND_FM && UsesDirect())
		AdjustDirect(dir);
	else if(gRadio.band == BAND_AIR)
		Radio_SetChannel(Air_Step(*CurrentFreq(), CurrentStep(), dir));
	else
	{
		int32_t step = CurrentStep();
		int32_t freq = *CurrentFreq() + dir * step;
		if(gRadio.band == BAND_SW && *CurrentFreq() == band->min && dir > 0)	//下限1711不是步进的整数倍
			freq -= freq % step;
		Radio_SetChannel(freq > band->max ? band->max : freq < band->min ? band->min : freq);
	}
	Radio_Retune();
}

static void NextStep(void)
{
	uint8_t *index = &gRadio.stepIndex[gRadio.band];
	if(gRadio.band != BAND_FM && Demod_IsSSB(Demod_Current()))
		gRadio.fineStep = (FineStep() + 1) % FineStepNum();
	else
		*index = (*index + 1) % Bands[gRadio.band].stepNum;
}

static void NextBand(void)
{
	uint8_t last = gRadio.band;
	gRadio.band = (last + 1) % NUM_BANDS;
	if(gRadio.band == BAND_AIR && !Demod_Supported())
		gRadio.band = (gRadio.band + 1) % NUM_BANDS;
	if(NeededPatch() == TEF_LoadedPatch())
	{
		Radio_Retune();
		if(TEF_LoadedPatch() != TEF_PATCH_STD)	//加载补丁时只设置了当时波段的带宽
			Radio_ApplyFilter();
		return;
	}
	
	//先切换画面，再加载补丁
	gRadio.squelchSelected = false;
	if(last == BAND_AIR)
		Settings_SaveAir();
	RDS_Init();
	Radio_ShowMain(true);
	ReloadTuner();
}

//左旋钮的功能依次为频率、静噪（只有航空波段）、带宽，最后打开设置面板，返回后回到频率
static void NextTarget(void)
{
	if(Text_Active())	//文字界面上没有静噪和带宽，直接打开面板
	{
		gRadio.squelchSelected = gRadio.filterSelected = false;
		Page_Mode();
	}
	else if(gRadio.squelchSelected)
	{
		gRadio.squelchSelected = false;
		gRadio.filterSelected = true;
		Settings_SaveAir();
	}
	else if(gRadio.filterSelected)
	{
		gRadio.filterSelected = false;
		if(gRadio.band != BAND_FM && Demod_Supported())
			Page_Mode();
	}
	else if(gRadio.band == BAND_AIR)
		gRadio.squelchSelected = true;
	else
		gRadio.filterSelected = true;
}

static void GoChannel(int8_t dir)
{
	ChannelList *list = &gChannels[gRadio.band];
	bool selected = (gRadio.band == BAND_AIR && UsesDirect())
		? Channels_SelectAirCarrier(CurrentDirect(), dir)
		: Channels_Select(gRadio.band, *CurrentFreq(), dir);
	if(!selected)
		return;
	Radio_SetChannel(list->freq[list->sel]);
	if(Radio_IsAM())
		Radio_Retune();
	else
		Radio_Tune(Jump, *CurrentFreq());
}

//把频率移到附近最强的信号上，任意键停止
static void FindSignal(void)
{
	const BandInfo *band = &Bands[gRadio.band];
	bool air = (gRadio.band == BAND_AIR);
	int16_t offset;
	Text_Message("FINDING");
	Radio_ShowMain(false);
	if(!Text_Find(&offset))
		return;
	int32_t freq = CurrentDirect() + (offset + (offset < 0 ? -5 : 5)) / 10;
	int32_t min = air ? Air_Direct(band->min) : band->min * 100UL;
	int32_t max = air ? Air_Direct(band->max) : band->max * 100UL;
	SetDirect(freq < min ? min : freq > max ? max : freq);
	Radio_Retune();
}

//短按切换存台，长按搜台
static void HandleChannelKey(Key key, int8_t dir)
{
	uint8_t press = Input_PeekKey(key);
	if(press == 0)
		return;
	if(Text_Active() && press == KEY_LONG)	//文字界面上长按不搜台，改为清屏和找信号
	{
		Input_TakeKey(key);
		if(dir < 0)
			Text_Clear();
		else
			FindSignal();
		return;
	}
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
			Radio_ChangeFilter(dir);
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
			Channels_Add(gRadio.band, ChannelToStore());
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
	Demod_Tick100ms();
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
