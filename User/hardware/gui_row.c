#include "gui_row.h"
#include "LCD19264.h"
#include "band.h"
#include "string.h"
#include "stdio.h"

extern const unsigned char NUM16[160], DOT16[2], SPEAKER[32], MUTE[32], BAT_WARN[32];

#define WIDTH	192

static uint8_t shown[8][WIDTH];		//屏幕上现有的内容
static bool valid[8];			//为false时整行重发

/****************************一行的内容****************************/

static uint8_t row[WIDTH];		//正在拼的一行，列从0开始

static void Clear(void)
{
	memset(row, 0, sizeof(row));
}

//发送到屏幕，page从1开始
static void Flush(uint8_t page)
{
	uint8_t *old = shown[page - 1];
	uint16_t from = 0, to = WIDTH;
	if(valid[page - 1])
	{
		while(from < WIDTH && row[from] == old[from])
			from++;
		if(from == WIDTH)
			return;
		while(row[to - 1] == old[to - 1])
			to--;
	}
	DispPic(page, from + 1, to - from, 8, &row[from]);
	memcpy(old, row, sizeof(row));
	valid[page - 1] = true;
}

static uint8_t Text(uint8_t column, const char *text)
{
	for(; *text != 0 && column + 6 <= WIDTH; text++, column += 6)
	{
		char c = (*text < 32 || *text > 126) ? '?' : *text;
		memcpy(&row[column], Font8.table + (c - ' ') * 6, 6);
	}
	return column;
}

//反白的一个字。字形占7行，去掉1行使上下各留出1行。top为字形上方留出的行数
static void White(uint8_t column, char c, uint8_t top)
{
	const uint8_t *glyph = Font8.table + (c - ' ') * 6;
	uint8_t keep = (c == '4' || c == 'W') ? 0x01 : 0x1F;	//选不影响字形的一行去掉
	for(uint8_t i = 0; i < 6; i++)
		row[column + i] &= (uint8_t)~(((glyph[i] & keep) | ((glyph[i] >> 1) & ~keep)) << top);
}

static uint8_t Tag(uint8_t column, const char *text)	//左侧多1列
{
	memset(&row[column], 0xFF, 1 + 6 * strlen(text));
	column++;
	for(; *text != 0 && column + 6 <= WIDTH; text++, column += 6)
		White(column, *text, 1);
	return column;
}

/****************************文字解码****************************/

#define BIG_HALF(glyph, half)	((glyph) + (half) * 8)

//高16行的标题：解调方式、频率、步进、音量。half为0是上半部分
static void DrawHeader(const GUI_MainState *now, uint8_t half)
{
	uint8_t column = 0;
	char text[16];
	
	Clear();
	for(const char *c = now->mode; *c != 0; c++, column += 8)
		memcpy(&row[column], Font16.table + (*c - ' ') * 16 + half * 8, 8);
	column += 4;
	
	if(now->band == BAND_AIR)
		sprintf(text, "%3u.%03u.%02u", (unsigned)(now->khz / 1000), (unsigned)(now->khz % 1000), (unsigned)now->fine);
	else
		sprintf(text, "%5u.%02u", (unsigned)now->khz, (unsigned)now->fine);
	for(const char *c = text; *c != 0; c++)
	{
		if(*c == '.')
		{
			if(half == 1)
				memcpy(&row[column], DOT16, 2);
			column += 3;
			continue;
		}
		if(*c != ' ')
			memcpy(&row[column], NUM16 + (*c - '0') * 16 + half * 8, 8);
		column += 8;
	}
	column += 2;
	if(half == 0)
		Text(column, now->band == BAND_AIR ? "MHz" : "kHz");
	else
		Text(column, now->stepName);
	
	if(now->battery <= 34)
		memcpy(&row[135], BAT_WARN + half * 16, 16);
	memcpy(&row[152], (now->muted ? MUTE : SPEAKER) + half * 16, 16);
	if(now->volume >= 10)
		memcpy(&row[171], NUM16 + now->volume / 10 * 16 + half * 8, 8);
	memcpy(&row[182], NUM16 + now->volume % 10 * 16 + half * 8, 8);
	if(half == 1)	//状态栏的上边
	{
		for(uint8_t i = 0; i < WIDTH; i++)
			row[i] |= 0x80;
	}
}

/*
	中间的状态栏整条反白，把标题和文字分开。最上面的1行在标题里，最下面空出1行，不与文字相连。
	右侧是调谐指示：方块在右边时应向上调，移到中间的刻度上就是对准
*/
#define BAR	0x7F

static uint8_t BarText(uint8_t column, const char *text)
{
	for(; *text != 0; text++, column += 6)
		White(column, *text, 0);
	return column;
}

static void BarDots(uint8_t column, uint8_t dots)
{
	row[column] = BAR & ~dots;
}

#define SCALE_LEFT	123
#define SCALE_HALF	33	//每列3Hz，共100Hz
static void DrawScale(const GUI_TextView *view)
{
	for(uint8_t i = 0; i <= 2 * SCALE_HALF; i++)
		BarDots(SCALE_LEFT + i, i == SCALE_HALF ? 0x3F : i % 11 == 0 ? 0x0E : 0x04);
	if(!view->offsetValid)
		return;
	int16_t at = (view->offset + (view->offset < 0 ? -1 : 1)) / 3;
	at = (at < -SCALE_HALF) ? -SCALE_HALF : (at > SCALE_HALF) ? SCALE_HALF : at;
	for(int8_t i = -2; i <= 2; i++)
		BarDots(SCALE_LEFT + SCALE_HALF + at + i, 0x3F);
}

static void DrawStatus(const GUI_MainState *now, const GUI_TextView *view)
{
	static const uint8_t lamp[2][6] =	//空心和实心的圆
	{
		{ 0x1E, 0x21, 0x21, 0x21, 0x21, 0x1E },
		{ 0x1E, 0x3F, 0x3F, 0x3F, 0x3F, 0x1E },
	};
	char text[12];
	uint8_t column = 2;
	memset(row, BAR, sizeof(row));
	for(uint8_t i = 0; i < 6; i++)
		BarDots(column++, lamp[view->locked][i]);
	column = BarText(column + 2, view->locked ? "LOCK" : "WAIT") + 7;
	DrawScale(view);
	if(view->message != 0)
	{
		BarText(column, view->message);
		return;
	}
	if(view->param != 0)
	{
		column = BarText(column, view->param);
		if(view->reverse)
			BarText(column, "R");
	}
	else if(now->mode[0] == 'C')
	{
		if(view->speed != 0)
			sprintf(text, "%uWPM", (unsigned)view->speed);
		else
			strcpy(text, "--WPM");
		BarText(column, text);
	}
	else
		BarText(column, "31Bd");
	if(view->offsetValid)
	{
		sprintf(text, "%udB", (unsigned)view->snr);
		BarText(SCALE_LEFT - 5 - 6 * strlen(text), text);
	}
}

static void DrawLine(const GUI_TextView *view, uint8_t i)
{
	static const char *const hint[TEXT_ROWS] = { "", "  OK         settings", "  hold DOWN  find signal", "  hold UP    clear text", "" };
	Clear();
	if(view->row == 0 && view->line[0][0] == 0 && i > 0)	//还没有文字时说明按键
	{
		Text(0, hint[i]);
		return;
	}
	uint8_t column = Text(0, view->line[i]);
	if(i == view->row && column + 5 <= WIDTH)	//光标
		memset(&row[column + 1], 0x40, 4);
}

void GUI_Text(const GUI_MainState *now, const GUI_TextView *view, bool force)
{
	if(force)
		memset(valid, 0, sizeof(valid));
	for(uint8_t half = 0; half < 2; half++)
	{
		DrawHeader(now, half);
		Flush(1 + half);
	}
	DrawStatus(now, view);
	Flush(3);
	for(uint8_t i = 0; i < TEXT_ROWS; i++)
	{
		DrawLine(view, i);
		Flush(4 + i);
	}
}

/****************************设置面板****************************/

#define PANEL_LEFT	8	//左右两栏的标题
#define PANEL_RIGHT	104
#define PANEL_MORE	32	//左侧还有内容的箭头
#define PANEL_OPTION	39	//左栏的选项
#define PANEL_VALUE	128	//右栏的选项

static void Label(const GUI_Panel *panel, GUI_PanelRow item, uint8_t column, const char *text)
{
	if(panel->row == item)
		Text(column - 7, "*");
	Text(column, text);
}

//一个选项。光标所在的一行用反白，其余的行在左侧加三角形，这样上下两行不会连成一片。返回下一项的位置
static uint8_t Option(const GUI_Panel *panel, GUI_PanelRow item, uint8_t column, const char *text, bool selected)
{
	if(selected && panel->row == item)
		Tag(column, text);
	else
	{
		Text(column + 1, text);
		if(selected)
			memcpy(&row[column - 3], "\x3E\x1C\x08", 3);
	}
	return column + 7 + 6 * strlen(text);
}

static void Switch(const GUI_Panel *panel, GUI_PanelRow item, uint8_t column, const char *off, const char *on, bool value)
{
	column = Option(panel, item, column, off, !value);
	Option(panel, item, column, on, value);
}

//从first开始的选项能否显示到sel
static bool Fits(const char *const *text, uint8_t first, uint8_t sel, uint8_t width)
{
	uint16_t used = 0;
	for(uint8_t i = first; i <= sel; i++)
		used += 1 + 6 * strlen(text[i]) + (i < sel ? 6 : 0);
	return used <= width;
}

//放不下时只显示当前一项附近的，两端用箭头表示还有
static void List(const GUI_Panel *panel, GUI_PanelRow item, const char *const *text, uint8_t num, uint8_t sel, uint8_t right)
{
	uint8_t first = 0, column = PANEL_OPTION;
	while(!Fits(text, first, sel + 1 < num ? sel + 1 : sel, right - PANEL_OPTION))
		first++;
	if(first > 0)
		Text(PANEL_MORE, "<");
	for(uint8_t i = first; i < num; i++)
	{
		if(column + 1 + 6 * strlen(text[i]) > right)
		{
			Text(right, ">");
			break;
		}
		column = Option(panel, item, column, text[i], i == sel);
	}
}

static void WidthName(uint16_t width, char *text)	//单位100Hz
{
	if(width < 10)
		sprintf(text, "%u00Hz", (unsigned)width);
	else if(width % 10 != 0)
		sprintf(text, "%u.%u", (unsigned)(width / 10), (unsigned)(width % 10));
	else
		sprintf(text, "%u", (unsigned)(width / 10));
}

#define FILTER_SHOW	6	//带宽较多时，只显示当前一档附近的
static void DrawFilters(const GUI_Panel *panel)
{
	char name[FILTER_SHOW][8];
	uint8_t first = 0, column = PANEL_OPTION;
	if(panel->filterNum > FILTER_SHOW)
	{
		first = (panel->filterSel < FILTER_SHOW/2) ? 0 : panel->filterSel - FILTER_SHOW/2;
		if(first > panel->filterNum - FILTER_SHOW)
			first = panel->filterNum - FILTER_SHOW;
	}
	Label(panel, PANEL_FILTER, PANEL_LEFT, "BAND");
	for(uint8_t i = 0; i < FILTER_SHOW && first + i < panel->filterNum; i++)
	{
		WidthName(panel->filter[first + i], name[i]);
		column = Option(panel, PANEL_FILTER, column, name[i], first + i == panel->filterSel);
	}
	if(first > 0)
		Text(PANEL_MORE, "<");
	if(first + FILTER_SHOW < panel->filterNum)
		Text(column - 3, ">");
	Text(column + 5, "kHz");
}

//各项的位置。RTTY多出两项，带宽改为只显示当前的一档
void GUI_ShowPanel(const GUI_Panel *panel, bool force)
{
	bool rtty = panel->visible[PANEL_RTTY];
	char text[12];
	if(force)
		memset(&valid[4], 0, 4 * sizeof(valid[0]));
	
	Clear();
	Label(panel, PANEL_MODE, PANEL_LEFT, "MODE");
	List(panel, PANEL_MODE, panel->mode, panel->modeNum, panel->modeSel, 186);
	Flush(5);
	
	Clear();
	if(rtty)
	{
		Label(panel, PANEL_RTTY, PANEL_LEFT, "TYPE");
		List(panel, PANEL_RTTY, panel->rtty, 3, panel->rttySel, 186);
	}
	else
		DrawFilters(panel);
	Flush(6);
	
	Clear();
	if(rtty)
	{
		Label(panel, PANEL_REVERSE, PANEL_LEFT, "REV");
		Switch(panel, PANEL_REVERSE, PANEL_OPTION, "OFF", "ON", panel->reverse);
		Label(panel, PANEL_FILTER, PANEL_RIGHT, "BAND");
		WidthName(panel->filter[panel->filterSel], text);
		if(panel->filter[panel->filterSel] >= 10)
			strcat(text, "kHz");
		Option(panel, PANEL_FILTER, PANEL_VALUE + 4, text, true);
	}
	else
	{
		if(panel->visible[PANEL_NR])
		{
			Label(panel, PANEL_NR, PANEL_LEFT, "NR");
			Switch(panel, PANEL_NR, PANEL_OPTION, "OFF", "ON", panel->nr);
		}
		if(panel->visible[PANEL_AGC])
		{
			Label(panel, PANEL_AGC, PANEL_RIGHT, "AGC");
			Switch(panel, PANEL_AGC, PANEL_VALUE, "SLOW", "FAST", panel->agcFast);
		}
	}
	Flush(7);
	
	Clear();
	if(rtty)
	{
		Label(panel, PANEL_NR, PANEL_LEFT, "NR");
		Switch(panel, PANEL_NR, PANEL_OPTION, "OFF", "ON", panel->nr);
		if(panel->visible[PANEL_AGC])
		{
			Label(panel, PANEL_AGC, PANEL_RIGHT - 9, "AGC");
			Option(panel, PANEL_AGC, PANEL_RIGHT + 12, panel->agcFast ? "FAST" : "SLOW", true);
		}
	}
	if(panel->visible[PANEL_TONE])
	{
		Label(panel, PANEL_TONE, PANEL_LEFT, "TONE");
		sprintf(text, "%uHz", (unsigned)panel->tone);
		Option(panel, PANEL_TONE, PANEL_OPTION, text, true);
	}
	if(panel->visible[PANEL_TEXT])
	{
		Label(panel, PANEL_TEXT, PANEL_RIGHT - 15, "TEXT");
		Option(panel, PANEL_TEXT, PANEL_RIGHT + 12, panel->text ? "ON" : "OFF", true);
	}
	Text(150, "OK:EXIT");
	Flush(8);
}
