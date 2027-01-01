#ifndef __GUI_ROW_H
#define __GUI_ROW_H

/*
	文字解码界面和设置面板。每8行像素先在内存里拼好，再与屏幕上已有的内容比较，只发送有变化的一段，
	所以滚动和切换选项时不会闪
*/

#include "gd32f10x.h"
#include "stdbool.h"
#include "gui.h"

//192x64的屏幕使用6x8的字，上面3行高度留给状态
#define TEXT_COLUMNS	32
#define TEXT_ROWS	5

typedef struct
{
	char line[TEXT_ROWS][TEXT_COLUMNS + 1];	//未使用的部分都为0
	uint8_t row;		//正在写的一行
	
	bool locked;
	bool offsetValid;
	int16_t offset;		//Hz，正数表示应向上调
	uint8_t snr;		//dB
	uint8_t speed;		//CW每分钟的单词数，不知道时为0
	const char *param;	//RTTY的参数，其余为空
	bool reverse;
	const char *message;	//临时代替状态栏里的参数，可以为空
} GUI_TextView;

void GUI_Text(const GUI_MainState *now, const GUI_TextView *view, bool force);

//主界面下半屏的设置面板
typedef enum
{
	PANEL_MODE,
	PANEL_RTTY,
	PANEL_REVERSE,
	PANEL_FILTER,
	PANEL_NR,
	PANEL_AGC,
	PANEL_TONE,
	PANEL_TEXT,
	PANEL_ROW_NUM
} GUI_PanelRow;

#define PANEL_MODE_MAX	8
typedef struct
{
	GUI_PanelRow row;	//光标所在的项目
	bool visible[PANEL_ROW_NUM];
	const char *mode[PANEL_MODE_MAX];
	uint8_t modeNum, modeSel;
	const uint16_t *filter;	//单位100Hz
	uint8_t filterNum, filterSel;
	const char *rtty[3];
	uint8_t rttySel;
	bool reverse;
	bool nr;
	bool agcFast;
	bool text;
	uint16_t tone;		//Hz
} GUI_Panel;

void GUI_ShowPanel(const GUI_Panel *panel, bool force);

#endif
