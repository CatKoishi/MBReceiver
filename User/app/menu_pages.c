#include "menu.h"
#include "radio.h"
#include "settings.h"
#include "channels.h"
#include "air.h"
#include "demod.h"
#include "input.h"
#include "power.h"
#include "board.h"
#include "systick.h"
#include "tuner_bus.h"
#include "LCD19264.h"
#include "gui.h"
#include "gui_row.h"
#include "decoder.h"

//按过MENU键时丢弃其余操作并返回true
static bool ExitPressed(void)
{
	if(Input_PeekKey(KEY_M) == 0)
		return false;
	Input_Flush();
	return true;
}

/****************************Memory****************************/

#define MEMORY_PAGE	32	//每页显示的台数

//没有存台时的提示
static void ShowEmptyMemory(void)
{
	DispFill(1,1,192,64,0);
	DispString(1,9,"Empty Memory!",&Font8);
	DispString(3,9,"Searching at Tuning Submenu",&Font8);
	DispString(5,9,"Press Menu Key to Exit...",&Font8);
	while(!ExitPressed())
		Radio_Background();
}

//显示并试听第sel个台。Jump模式只适用于FM
static void ShowMemory(const ChannelList *list, uint16_t sel, bool force)
{
	Radio_Tune(Radio_IsAM() ? Preset : Jump, list->freq[sel]);
	GUI_Menu_Memory(sel + 1, gRadio.band, list->num, list->freq, force);
}

void Page_Memory(void)
{
	const ChannelList *list = &gChannels[gRadio.band];
	uint16_t sel = 0;
	
	if(list->num == 0)
	{
		ShowEmptyMemory();
		return;
	}
	ShowMemory(list, sel, true);
	
	while(!ExitPressed())
	{
		Radio_Background();
		
		int8_t dir = Input_TakeTune();
		if(dir != 0)
		{
			if(dir < 0 && sel > 0)
				sel--;
			else if(dir > 0 && sel < list->num - 1)
				sel++;
			ShowMemory(list, sel, false);
		}
		
		//上下键翻页
		if(Input_TakeKey(KEY_U) != 0 && sel > 0)
		{
			sel = (sel > MEMORY_PAGE) ? sel - MEMORY_PAGE : 0;
			ShowMemory(list, sel, false);
		}
		if(Input_TakeKey(KEY_D) != 0 && sel < list->num - 1)
		{
			sel = (sel + MEMORY_PAGE < list->num) ? sel + MEMORY_PAGE : list->num - 1;
			ShowMemory(list, sel, false);
		}
		
		if(Input_TakeKey(KEY_O) == KEY_LONG)	//删除
		{
			Channels_Delete(gRadio.band, sel);
			Input_TakeKey(KEY_O);	//丢弃写EEPROM期间的按键
			if(list->num == 0)
			{
				Radio_Retune();
				ShowEmptyMemory();
				return;
			}
			if(sel >= list->num)
				sel = list->num - 1;
			ShowMemory(list, sel, true);
		}
	}
	Radio_Retune();
}

/****************************Mode****************************/

static bool RowVisible(GUI_PanelRow row)
{
	TEF_Demod mode = Demod_Current();
	switch(row)
	{
		case PANEL_NR:		return mode != TEF_DEMOD_NFM;
		case PANEL_AGC:		return Demod_HasAGC();
		case PANEL_TONE:
		case PANEL_TEXT:	return mode == TEF_DEMOD_CW;
		case PANEL_RTTY:
		case PANEL_REVERSE:	return mode == TEF_DEMOD_RTTY;
		default:		return true;
	}
}

static void ShowPanel(GUI_PanelRow row, bool force)
{
	FilterList filter = Demod_Filters();
	GUI_Panel panel =
	{
		.row = row,
		.filter = filter.width, .filterNum = filter.num, .filterSel = filter.sel,
		.nr = gSettings.nr,
		.agcFast = gSettings.agcFast,
		.tone = gSettings.cwPitch * 10,
		.text = gSettings.cwText,
		.rttySel = gSettings.rttyMode, .reverse = gSettings.rttyReverse,
	};
	for(uint8_t i = 0; i < RTTY_MODE_NUM; i++)
		panel.rtty[i] = RttyModes[i].name;
	for(uint8_t i = 0; i < PANEL_ROW_NUM; i++)
		panel.visible[i] = RowVisible((GUI_PanelRow)i);
	for(uint8_t i = 0; i < TEF_DEMOD_NUM; i++)
	{
		if(!Demod_Allowed((TEF_Demod)i))
			continue;
		if(i == Demod_Current())
			panel.modeSel = panel.modeNum;
		panel.mode[panel.modeNum++] = Demod_Name((TEF_Demod)i);
	}
	GUI_ShowPanel(&panel, force);
}

static void AdjustRow(GUI_PanelRow row, int8_t dir)
{
	int8_t tone;
	switch(row)
	{
		case PANEL_MODE:
			Radio_ChangeMode(dir);
			Radio_ShowTop(false);	//频率的显示方式可能改变
			break;
		case PANEL_FILTER:
			Radio_ChangeFilter(dir);
			break;
		case PANEL_NR:
			gSettings.nr = (dir > 0);
			if(gSettings.nr && TEF_LoadedPatch() == TEF_PATCH_STD)
				Radio_ApplyMode();
			break;
		case PANEL_AGC:
			gSettings.agcFast = (dir > 0);
			TEF_SetGainHold(gSettings.agcFast);
			break;
		case PANEL_TONE:
			tone = gSettings.cwPitch + dir * 10;
			if(tone < CW_PITCH_MIN || tone > CW_PITCH_MAX)
				break;
			gSettings.cwPitch = tone;
			TEF_SetCWPitch(tone * 10);
			Radio_Retune();
			TEF_UpdateTone();
			break;
		case PANEL_TEXT:
			gSettings.cwText = (dir > 0);
			break;
		case PANEL_RTTY:
			if((dir < 0 && gSettings.rttyMode == 0) || (dir > 0 && gSettings.rttyMode >= RTTY_MODE_NUM - 1))
				break;
			gSettings.rttyMode += dir;
			Radio_ApplyRTTY();
			break;
		case PANEL_REVERSE:
			gSettings.rttyReverse = (dir > 0);
			break;
		default:
			break;
	}
}

//上半屏保留频率，下半屏选择解调方式、带宽、降噪等。上下键选择项目，左旋钮调节，立即生效
void Page_Mode(void)
{
	GUI_PanelRow row = PANEL_MODE;
	Input_TakeKey(KEY_O);	//打开面板的这一次
	Radio_ShowTop(true);
	ShowPanel(row, true);
	
	while(1)
	{
		Radio_Background();
		
		int8_t move = (Input_TakeKey(KEY_D) != 0) - (Input_TakeKey(KEY_U) != 0);
		if(move != 0)
		{
			do
				row = (GUI_PanelRow)((row + PANEL_ROW_NUM + move) % PANEL_ROW_NUM);
			while(!RowVisible(row));
			ShowPanel(row, false);
		}
		
		int8_t dir = Input_TakeTune();
		if(dir != 0)
		{
			AdjustRow(row, dir);
			Input_TakeTune();	//丢弃更换补丁期间的转动
			ShowPanel(row, false);
		}
		
		bool exit = Input_TakeKey(KEY_O) != 0 || Input_TakeKey(KEY_M) != 0;
		if(Input_PeekKey(KEY_L) == KEY_SHORT)
			Input_TakeKey(KEY_L);
		else if(Input_PeekKey(KEY_L) == KEY_LONG)	//返回后切换波段
			exit = true;
		if(exit)
			break;
	}
	Radio_SaveDemod();
	Radio_ShowMain(true);
}

/****************************Device****************************/

void Page_Device(void)
{
	GUI_DeviceInfo info = {0};
	
	TEF_GetVersion(&info.tuner);
	gSettings.tunerId = info.tuner.id;
	gSettings.tunerHw = info.tuner.hwMajor;
	gSettings.tunerSw = info.tuner.swMajor;
	GetMCUInfo(info.uid, &info.flash, &info.sram);
	GetTempVref(&info.temperature, &info.vref, 4);
	info.lsiFreq = gSettings.lsiFreq;
	info.busErrors = TunerBus_Errors();
	GUI_Menu_Device(&info, true);
	
	while(!ExitPressed())
	{
		Radio_Background();
		if(Input_TakeKey(KEY_O) != 0)
		{
			gSettings.lsiFreq = rtc_calibration();
			info.lsiFreq = gSettings.lsiFreq;
			GUI_Menu_Device(&info, false);
		}
	}
}

/****************************Auto Power Off****************************/

#define SLEEP_STEP	(5*60)
#define SLEEP_MIN	(5*60)
#define SLEEP_MAX	(120*60)

void Page_AutoPowerOff(void)
{
	GUI_Menu_APO(gSettings.sleepTime, APO_Enabled(), true);
	
	while(!ExitPressed())
	{
		Radio_Background();
		
		int8_t dir = Input_TakeTune();
		if(dir != 0)
		{
			if((dir < 0 && gSettings.sleepTime > SLEEP_MIN) || (dir > 0 && gSettings.sleepTime < SLEEP_MAX))
				gSettings.sleepTime += dir * SLEEP_STEP;
			APO_Restart();
			GUI_Menu_APO(gSettings.sleepTime, APO_Enabled(), false);
		}
		
		if(Input_TakeKey(KEY_O) != 0)
		{
			APO_Enable(!APO_Enabled());
			GUI_Menu_APO(gSettings.sleepTime, APO_Enabled(), false);
		}
	}
}

/****************************About****************************/

//															 低5 低6 低7	  1	  2	  3	  4	  5	  6	  7  高1 不发音
static const uint16_t Tone[12] = {392,440,494,523,587,659,698,784,880,988,1046,1000};
//																0		1		2		3		4		5		6		7		8		9		10	10

static const uint8_t Song[192] = {
	1, 2, 3, 4, 5,11, 8, 7,			5,11, 1,11, 5, 4, 3, 2,			1, 2, 3, 4, 5,11, 4, 3,			2, 1, 2, 3, 2, 1, 0, 2,
	1, 2, 3, 4, 5,11, 8, 7,			5,11, 1,11, 5, 4, 3, 2,			1, 2, 3, 4, 5,11, 4, 3,			2,11, 3,11, 4,11, 5,11,
	7, 8, 5, 4, 5,11, 4, 5,			7, 8, 5, 4, 5,11, 4, 5,			4, 3, 2, 0, 1,11, 0, 1,			2, 3, 4, 5, 1,11, 5, 7,
	7, 8, 5, 4, 5,11, 4, 5,			7, 8, 5, 4, 5,11, 4, 5,			4, 3, 2, 0, 1,11, 0, 1,			2, 3, 4, 5, 1,11, 5, 7,
	7, 8, 5, 4, 5,11, 4, 5,			7, 8, 5, 4, 5,11, 4, 5,			4, 3, 2, 0, 1,11, 0, 1,			2, 3, 4, 5, 1,11, 5, 7,
	7, 8, 5, 4, 5,11, 4, 5,			7, 8, 5, 4, 5,11, 8, 9,			10,9, 8, 7, 5,11, 4, 5,			4, 3, 2, 0, 1,11, 5, 7
};
#define TONE_REST	11

static void PlaySong(void)
{
	Air_SquelchHold(true);	//静噪会关闭声音
	Demod_Hold(true);
	TEF_SetAudioInput(true);
	for(uint8_t i = 0; i < sizeof(Song) && Input_PeekKey(KEY_M) == 0; i++)
	{
		if(Song[i] != TONE_REST)
			TEF_SetWaveGen(5, Tone[Song[i]], -100, Tone[Song[i]], -100);
		Radio_Background();
		delay_ms(120);
	}
	TEF_SetWaveGen(0, 400, -100, 400, -100);
	TEF_SetAudioInput(false);
	Demod_Hold(false);
	Air_SquelchHold(false);
}

void Page_About(void)
{
	uint8_t stat = 0;	//依次按下 上、下、上、下 时递增，按错则重来
	GUI_Menu_About(stat, true);
	
	while(!ExitPressed())
	{
		Radio_Background();
		
		uint8_t up = Input_TakeKey(KEY_U);
		uint8_t down = Input_TakeKey(KEY_D);
		if(up != 0 || down != 0)
		{
			uint8_t expected = (stat % 2 == 0) ? up : down;
			stat = (expected == KEY_SHORT) ? stat + 1 : 0;
			GUI_Menu_About(stat, false);
		}
		if(stat == 4)
		{
			PlaySong();
			stat = 0;
		}
	}
}

/****************************SinWave Gen****************************/

#define WAVE_MODE_MIN	0
#define WAVE_MODE_MAX	6
#define WAVE_FREQ_MIN	10	//Hz
#define WAVE_FREQ_MAX	20000
#define WAVE_AMP_MIN	-300	//0.1dB
#define WAVE_AMP_MAX	0

//限制在[min,max]内，没有变化时返回false
static bool Adjust(int16_t *value, int16_t change, int16_t min, int16_t max)
{
	int32_t next = *value + change;
	if(next < min)
		next = min;
	else if(next > max)
		next = max;
	if(next == *value)
		return false;
	*value = next;
	return true;
}

void Page_WaveGen(void)
{
	static int16_t freq[2] = { 1000, 1000 };
	static int16_t amp[2] = { -100, -100 };
	uint8_t row = 0;		//0:输出模式 1:通道1 2:通道2
	bool ampSelected = false;	//调节振幅而不是频率
	uint8_t multiple = 1;		//步进倍数 1、10、100
	int16_t mode = 0;
	bool update = false, force = true;
	
	Air_SquelchHold(true);	//静噪会关闭声音
	Demod_Hold(true);
	TEF_SetAudioInput(true);
	while(1)
	{
		if(update || force)
			GUI_WaveGen(row + 1, ampSelected, multiple, mode, freq[0], amp[0], freq[1], amp[1], force);
		update = false, force = false;
		
		Radio_Background();
		if(Input_TakeKey(KEY_U) != 0)
		{
			row = (row == 0) ? 2 : row - 1;
			update = true;
		}
		if(Input_TakeKey(KEY_D) != 0)
		{
			row = (row == 2) ? 0 : row + 1;
			update = true;
		}
		if(Input_TakeKey(KEY_O) != 0)
		{
			ampSelected = !ampSelected;
			force = true;
		}
		if(Input_TakeKey(KEY_L) != 0)
		{
			multiple = (multiple == 100) ? 1 : multiple * 10;
			force = true;
		}
		
		int8_t dir = Input_TakeTune();
		if(dir != 0)
		{
			if(row == 0)
			{
				update = Adjust(&mode, dir, WAVE_MODE_MIN, WAVE_MODE_MAX);
				force = force || update;	//输出模式只在重画时更新
			}
			else if(ampSelected)
				update = Adjust(&amp[row-1], dir * multiple, WAVE_AMP_MIN, WAVE_AMP_MAX);
			else
				update = Adjust(&freq[row-1], dir * multiple, WAVE_FREQ_MIN, WAVE_FREQ_MAX);
			if(update)
				TEF_SetWaveGen(mode, freq[0], amp[0], freq[1], amp[1]);
		}
		
		if(ExitPressed())
			break;
	}
	TEF_SetAudioInput(false);
	Demod_Hold(false);
	Air_SquelchHold(false);
}
