#include "menu.h"
#include "radio.h"
#include "settings.h"
#include "channels.h"
#include "seek.h"
#include "air.h"
#include "demod.h"
#include "input.h"
#include "backlight.h"
#include "LCD19264.h"
#include "gui.h"
#include "string.h"

typedef struct MenuPage MenuPage;

typedef enum
{
	VALUE_NONE,
	VALUE_BOOL,	//向任意方向转动都取反
	VALUE_U8,
	VALUE_S8,
	VALUE_U16,
} ValueType;

typedef struct
{
	const char *name;
	const char *unit;		//显示在最右侧，可为空
	
	ValueType type;
	void *value;
	int16_t min, max;
	uint8_t step;			//为0时按1处理
	const char *const *text;	//各取值对应的文字，为空时显示数字
	uint8_t digits;			//数字的位数
	uint8_t scale;			//显示时除以scale，为0时不除
	uint16_t (*show)(uint16_t value);	//把数值换算为显示的数字，代替scale
	
	void (*adjust)(int8_t dir);	//代替默认的调节方式
	void (*apply)(void);		//值改变后调用
	const MenuPage *page;		//按OK键进入的子菜单
	void (*enter)(void);		//按OK键执行，之后重画页面
	void (*action)(void);		//按OK键执行，之后不重画
} MenuItem;

struct MenuPage
{
	uint8_t num;
	const MenuItem *items;
	void (*apply)(uint8_t row);	//值改变后调用
};

#define PAGE(table)	.num = sizeof(table)/sizeof(table[0]), .items = table

/****************************Display****************************/

static const char *const TextBias[] = { "1/6", "1/7", "1/8", "1/9" };
static const char *const TextFps[] = { " 76", " 95", "132", "168" };

static void ApplyContrast(void)	{ DispContrast(gSettings.contrast); }
static void ApplyBias(void)	{ DispBias(gSettings.lcdBias); }
static void ApplyFps(void)	{ DispFrame(gSettings.lcdFps); }
static void ApplyInvert(void)	{ DispInverse(gSettings.lcdInvert); }

//背光电路不同，基线分为0和540两档
static void ToggleBaseline(void)
{
	gSettings.backlightBase = (gSettings.backlightBase > 500) ? 0 : 540;
	Backlight_Apply();
}

static const MenuItem DisplayItems[] =
{
	{ "Brightness",     "%",   VALUE_U8,   &gSettings.backlight,     0, 100, .digits = 3, .apply = Backlight_Apply },
	{ "DC Baseline",    "",    VALUE_U16,  &gSettings.backlightBase, 0, 999, .digits = 3, .apply = Backlight_Apply, .enter = ToggleBaseline },
	{ "Backlight Time", "S",   VALUE_U16,  &gSettings.backlightTime, 0, 600, .step = 50, .digits = 2, .scale = 10 },
	{ "Contrast",       "",    VALUE_U8,   &gSettings.contrast,      4, 223, .digits = 3, .apply = ApplyContrast },
	{ "LCD Bias",       "",    VALUE_U8,   &gSettings.lcdBias,       0, 3, .text = TextBias, .apply = ApplyBias },
	{ "Frame Rate",     "FPS", VALUE_U8,   &gSettings.lcdFps,        0, 3, .text = TextFps, .apply = ApplyFps },
	{ "Invert Display", "",    VALUE_BOOL, &gSettings.lcdInvert,     .apply = ApplyInvert },
};
static const MenuPage DisplayPage = { PAGE(DisplayItems) };

/****************************Audio****************************/

static const char *const TextDeemphasis[] = { " OFF", "50us", "75us" };
static const char *const TextStereo[] = { " OFF", " O N", "STL0", "STL1", "STL2" };
static const char *const TextSource[] = { "   Radio", "MPX+Mono" };

static void ApplyMph(void)		{ TEF_SetMphSuppression(gSettings.mphSuppression); }
static void ApplyEqualizer(void)	{ TEF_SetChannelEqualizer(gSettings.channelEqualizer); }
static void ApplyDeemphasis(void)	{ TEF_SetDeemphasis(gSettings.deemphasis); }
static void ApplyStereo(void)		{ TEF_SetStereoMode(gSettings.stereoMode); }
static void ApplySource(void)		{ TEF_SetDACOutput(gSettings.audioSource); }

static const MenuItem AudioItems[] =
{
	{ "MphSuppression", "",   VALUE_BOOL, &gSettings.mphSuppression,   .apply = ApplyMph },
	{ "Ch Equalizer",   "",   VALUE_BOOL, &gSettings.channelEqualizer, .apply = ApplyEqualizer },
	{ "Deemphasis",     "",   VALUE_U8,   &gSettings.deemphasis,  0, 2, .text = TextDeemphasis, .apply = ApplyDeemphasis },
	{ "FM Stereo",      "",   VALUE_U8,   &gSettings.stereoMode,  0, 4, .text = TextStereo, .apply = ApplyStereo },
	{ "Audio Output",   "",   VALUE_BOOL, &gSettings.audioSource, .text = TextSource, .apply = ApplySource },
	{ "Audio Gain",     "dB", VALUE_S8,   &gSettings.audioGain, -40, 24, .digits = 2, .apply = Demod_ApplyGain },
	{ "BassMax",        "",   VALUE_BOOL, &gSettings.bass, .apply = Radio_ApplyVolume },
	{ "SinWave Gen",    "",   .enter = Page_WaveGen },
};
static const MenuPage AudioPage = { PAGE(AudioItems) };

/****************************Tuning****************************/

static const char *const TextSeekMode[] = { "SLOW", "FAST", "A  F" };
static const char *const TextMWStep[] = { " 9K", "10K" };

//上下限至少相差1MHz
static void AdjustScanMin(int8_t dir)
{
	if((dir < 0 && gSettings.scanMin <= Bands[BAND_FM].min) || (dir > 0 && gSettings.scanMin >= gSettings.scanMax - 100))
		return;
	gSettings.scanMin += dir * 100;
}

static void AdjustScanMax(int8_t dir)
{
	if((dir < 0 && gSettings.scanMax <= gSettings.scanMin + 100) || (dir > 0 && gSettings.scanMax >= Bands[BAND_FM].max))
		return;
	gSettings.scanMax += dir * 100;
}

static void ApplyLevelOffset(void)	{ TEF_SetLevelOffset(gSettings.levelOffset); }

static void SeekChannels(void)
{
	Seek_All();
	Channels_Save(gRadio.band);
}

static const MenuItem TuneItems[] =
{
	{ "ATS Mode",      "",     VALUE_U8,   &gSettings.seekMode,  0, 2, .text = TextSeekMode },
	{ "ATS Threshold", "dBuV", VALUE_U8,   &gSettings.seekLevel, 5, 40, .digits = 2 },
	{ "FM ATS Min",    "MHz",  VALUE_U16,  &gSettings.scanMin, .digits = 3, .scale = 100, .adjust = AdjustScanMin },
	{ "FM ATS Max",    "MHz",  VALUE_U16,  &gSettings.scanMax, .digits = 3, .scale = 100, .adjust = AdjustScanMax },
	{ "Antenna Bias",  "",     VALUE_BOOL, &gRadio.bias, .apply = Radio_ApplyBias },
	{ "Level Offset",  "dB",   VALUE_S8,   &gSettings.levelOffset, -48, 15, .digits = 2, .apply = ApplyLevelOffset },
	{ "MW Step",       "",     VALUE_BOOL, &gRadio.mwStep10k, .text = TextMWStep },
	{ "Seek CH",       "->",   .action = SeekChannels },	//保留搜台结果的显示
	{ "FM Fast Tune",  "",     VALUE_BOOL, &gSettings.fmFast, .apply = Radio_ApplyFastFM },
};
static const MenuPage TunePage = { PAGE(TuneItems) };
static const MenuPage TunePageStock = { .num = sizeof(TuneItems)/sizeof(TuneItems[0]) - 1, .items = TuneItems };	//芯片不支持快速换台

//航空波段使用单独的一页
static const char *const TextScanList[] = { "BAND", "  CH" };

static uint16_t AirToMHz(uint16_t freq)
{
	return Air_Direct(freq) / 100000;
}

//上下限至少相差1MHz
static void AdjustAirMin(int8_t dir)
{
	uint16_t mhz = AirToMHz(gSettings.airScanMin) + dir;
	if(mhz >= AirToMHz(Bands[BAND_AIR].min) && mhz < AirToMHz(gSettings.airScanMax))
		gSettings.airScanMin = Air_FromFreq(mhz * 100000UL);
}

static void AdjustAirMax(int8_t dir)
{
	uint16_t mhz = AirToMHz(gSettings.airScanMax) + dir;
	if(mhz <= AirToMHz(Bands[BAND_AIR].max) && mhz > AirToMHz(gSettings.airScanMin))
		gSettings.airScanMax = Air_FromFreq(mhz * 100000UL);
}

static const MenuItem AirItems[] =
{
	{ "Squelch  (0:OFF)", "dBuV", VALUE_U8, &gSettings.airSquelch, 0, AIR_SQUELCH_MAX, .digits = 2 },
	{ "Scan List",     "",     VALUE_BOOL, &gSettings.airScanMemory, .text = TextScanList },
	{ "Scan Resume (0:OFF)", "S", VALUE_U8, &gSettings.airResume, 0, AIR_RESUME_MAX, .digits = 2 },
	{ "Scan Min",      "MHz",  VALUE_U16,  &gSettings.airScanMin, .digits = 3, .show = AirToMHz, .adjust = AdjustAirMin },
	{ "Scan Max",      "MHz",  VALUE_U16,  &gSettings.airScanMax, .digits = 3, .show = AirToMHz, .adjust = AdjustAirMax },
	{ "ATS Mode",      "",     VALUE_U8,   &gSettings.seekMode,  0, 2, .text = TextSeekMode },
	{ "Antenna Bias",  "",     VALUE_BOOL, &gRadio.bias, .apply = Radio_ApplyBias },
	{ "Seek CH",       "->",   .action = SeekChannels },
};
static const MenuPage AirPage = { PAGE(AirItems) };

static void RunPage(const MenuPage *page);

static void OpenTunePage(void)
{
	RunPage(gRadio.band == BAND_AIR ? &AirPage : Demod_Supported() ? &TunePage : &TunePageStock);
}

/****************************Advance****************************/

static const char *const TextLevel[] = { "Lv.0", "Lv.1", "Lv.2", "Lv.3", "Lv.4" };

static void ApplyProfile(uint8_t row)
{
	Radio_ApplyProfile((TEF_Profile)row);
}

//顺序与TEF_Profile一致
static const MenuItem AdvanceItems[TEF_PROFILE_NUM] =
{
	{ "AM NoiseBlanker",   "", VALUE_U8, &gSettings.profile[TEF_AM_NOISE_BLANKER],  0, 3, .text = TextLevel },
	{ "FM NoiseBlanker",   "", VALUE_U8, &gSettings.profile[TEF_FM_NOISE_BLANKER],  0, 3, .text = TextLevel },
	{ "AM Softmute",       "", VALUE_U8, &gSettings.profile[TEF_AM_SOFTMUTE],       0, 3, .text = TextLevel },
	{ "FM Softmute",       "", VALUE_U8, &gSettings.profile[TEF_FM_SOFTMUTE],       0, 3, .text = TextLevel },
	{ "AM Highcut",        "", VALUE_U8, &gSettings.profile[TEF_AM_HIGHCUT],        0, 3, .text = TextLevel },
	{ "FM Highcut",        "", VALUE_U8, &gSettings.profile[TEF_FM_HIGHCUT],        0, 3, .text = TextLevel },
	{ "FM Stereo",         "", VALUE_U8, &gSettings.profile[TEF_FM_STEREO],         0, 4, .text = TextLevel },
	{ "FM Stereo HiBlend", "", VALUE_U8, &gSettings.profile[TEF_FM_STEREO_HIBLEND], 0, 4, .text = TextLevel },
};
static const MenuPage AdvancePage = { PAGE(AdvanceItems), .apply = ApplyProfile };

/****************************Main****************************/

static const MenuItem MainItems[] =
{
	{ "Display",        "", .page = &DisplayPage },
	{ "Audio",          "", .page = &AudioPage },
	{ "Tuning",         "", .enter = OpenTunePage },
	{ "Memory",         "", .enter = Page_Memory },
	{ "Device",         "", .enter = Page_Device },
	{ "Advance",        "", .page = &AdvancePage },
	{ "Auto Power Off", "", .enter = Page_AutoPowerOff },
	{ "About",          "", .enter = Page_About },
};
static const MenuPage MainPage = { PAGE(MainItems) };

/****************************************************************/

#define CHAR_WIDTH	6
#define RIGHT_EDGE	185	//数值和单位向右对齐到此列

static int32_t GetValue(const MenuItem *item)
{
	switch(item->type)
	{
		case VALUE_BOOL:return *(const bool *)item->value;
		case VALUE_U8:	return *(const uint8_t *)item->value;
		case VALUE_S8:	return *(const int8_t *)item->value;
		case VALUE_U16:	return *(const uint16_t *)item->value;
		default:	return 0;
	}
}

static void SetValue(const MenuItem *item, int32_t value)
{
	switch(item->type)
	{
		case VALUE_BOOL:*(bool *)item->value = (value != 0);break;
		case VALUE_U8:	*(uint8_t *)item->value = value;break;
		case VALUE_S8:	*(int8_t *)item->value = value;break;
		case VALUE_U16:	*(uint16_t *)item->value = value;break;
		default:	break;
	}
}

static void Adjust(const MenuPage *page, uint8_t row, int8_t dir)
{
	const MenuItem *item = &page->items[row];
	int32_t value = GetValue(item);
	
	if(item->type == VALUE_NONE)
		return;
	if(item->adjust != 0)
		item->adjust(dir);
	else if(item->type == VALUE_BOOL)
		SetValue(item, !value);
	else
	{
		if((dir < 0 && value <= item->min) || (dir > 0 && value >= item->max))
			return;
		SetValue(item, value + dir * (item->step ? item->step : 1));
	}
	if(item->apply != 0)
		item->apply();
	if(page->apply != 0)
		page->apply(row);
}

static void DrawValue(const MenuItem *item, uint8_t line)
{
	static const char *const OnOff[] = { "OFF", "O N" };
	uint8_t right = RIGHT_EDGE - CHAR_WIDTH * strlen(item->unit);
	int32_t value = GetValue(item);
	
	if(item->type == VALUE_NONE)
		return;
	if(item->text != 0 || item->type == VALUE_BOOL)
	{
		const char *text = item->text ? item->text[value] : OnOff[value];
		DispString(line, right - CHAR_WIDTH * strlen(text), text, &Font8);
		return;
	}
	
	uint8_t ch[6] = {0};
	uint8_t column = right - CHAR_WIDTH * item->digits;
	if(item->type == VALUE_S8)
	{
		DispChar(line, column - CHAR_WIDTH, (value < 0) ? '-' : ' ', &Font8);
		if(value < 0)
			value = -value;
	}
	if(item->show != 0)
		value = item->show(value);
	else if(item->scale != 0)
		value /= item->scale;
	num2str(value, ch);
	stroffset(ch);
	DispString(line, column, (const char *)ch + 5 - item->digits, &Font8);
}

#define ROWS	8	//每屏的行数，项目更多时随光标滚动

static void DrawPage(const MenuPage *page, uint8_t row, bool force)
{
	static uint8_t top;	//最上面一行的项目
	uint8_t last = top;
	if(force || row < top)
		top = 0;
	if(row >= top + ROWS)
		top = row - ROWS + 1;
	uint8_t num = (page->num - top < ROWS) ? page->num - top : ROWS;
	const MenuItem *items = &page->items[top];
	
	if(force || top != last)
	{
		DispFill(1,1,192,64,0);
		for(uint8_t i = 0; i < num; i++)
		{
			DispString(i + 1, 9, items[i].name, &Font8);
			DispString(i + 1, RIGHT_EDGE - CHAR_WIDTH * strlen(items[i].unit), items[i].unit, &Font8);
		}
	}
	DispFill(1,1,8,64,0);
	DispString(row - top + 1, 2, "*", &Font8);
	for(uint8_t i = 0; i < num; i++)
		DrawValue(&items[i], i + 1);
}

static void RunPage(const MenuPage *page)
{
	uint8_t row = 0;
	DrawPage(page, row, true);
	
	while(1)
	{
		Radio_Background();
		if(Input_TakeKey(KEY_U) != 0)
		{
			row = (row == 0) ? page->num - 1 : row - 1;
			DrawPage(page, row, false);
		}
		if(Input_TakeKey(KEY_D) != 0)
		{
			row = (row == page->num - 1) ? 0 : row + 1;
			DrawPage(page, row, false);
		}
		
		int8_t dir = Input_TakeTune();
		if(dir != 0)
		{
			Adjust(page, row, dir);
			Input_TakeTune();	//丢弃设置生效期间的转动
			DrawPage(page, row, false);
		}
		
		if(Input_TakeKey(KEY_O) != 0)
		{
			const MenuItem *item = &page->items[row];
			if(item->action != 0)
				item->action();
			if(item->page != 0)
				RunPage(item->page);
			if(item->enter != 0)
				item->enter();
			if(item->page != 0 || item->enter != 0)
				DrawPage(page, row, true);
		}
		
		Input_TakeKey(KEY_L);
		if(Input_PeekKey(KEY_M) != 0)
		{
			Input_Flush();
			return;
		}
	}
}

void Menu_Run(void)
{
	RunPage(&MainPage);
	Settings_Save();
	Radio_SaveDemod();
	Radio_ShowMain(true);
}
