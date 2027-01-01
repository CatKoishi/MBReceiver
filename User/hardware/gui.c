#include "gui.h"
#include "LCD19264.h"
#include "pic.h"
#include "band.h"
#include "air.h"
#include "systick.h"
#include "string.h"



/******************************************************************************/

uint8_t Judge_length(uint16_t v) {
	if (v < 10)
		return 1;
	else if (v < 100) 
		return 2;
	else if (v < 1000) 
		return 3;
	else if (v < 10000) 
		return 4;
	else 
		return 5;
}

uint8_t num2str(uint16_t num, uint8_t * str)
{
	uint16_t temp = num;
	uint8_t len = Judge_length(num);
	
	for(uint8_t i = 0;i<5;i++)
	{
		str[4-i] = temp%10;
		temp = temp/10;
	}
	return len;
}

void stroffset(uint8_t * str)
{
	for(uint8_t i = 0; i<5; i++)
	{
		str[i] += 48;
	}
}

uint8_t myround(uint16_t number)
{
	uint8_t mantissa, temp;
	mantissa = number%10;
	temp = number/10;
	if(mantissa>=5)
		return temp + 1;
	else
		return temp;
}


/****************************小字和反白****************************/

//步进和带宽使用的小字，每个字宽4列，间隔1列
static uint8_t SmallText(uint8_t *buf, uint8_t column, const char *text)
{
	static const uint8_t digit[10][4] =
	{
		{0x7E,0x42,0x42,0x7E}, {0x00,0x00,0x7E,0x00}, {0x7A,0x4A,0x4A,0x4E}, {0x4A,0x4A,0x4A,0x7E}, {0x0E,0x08,0x08,0x7E},
		{0x4E,0x4A,0x4A,0x7A}, {0x7E,0x4A,0x4A,0x7A}, {0x02,0x02,0x02,0x7E}, {0x7E,0x4A,0x4A,0x7E}, {0x4E,0x4A,0x4A,0x7E},
	};
	static const uint8_t K[4] = {0x7E,0x08,0x14,0x62}, H[4] = {0x7E,0x08,0x08,0x7E}, Z[4] = {0x62,0x52,0x4A,0x46}, M[4] = {0x7E,0x04,0x04,0x7E};
	for(; *text != 0; text++)
	{
		const uint8_t *glyph = (*text == 'K') ? K : (*text == 'H') ? H : (*text == 'z') ? Z : M;
		if(*text == '.')
		{
			buf[column] = 0x40;
			column += 2;
			continue;
		}
		if(*text >= '0' && *text <= '9')
			glyph = digit[*text - '0'];
		memcpy(&buf[column], glyph, 4);
		column += 5;
	}
	return column;
}

//冒号、数值和单位，与STEP、BAND两个图标相连，共36列
static void DrawSmall(uint8_t page, const char *value, const char *unit)
{
	uint8_t buf[40] = { 0, 0x24 };
	SmallText(buf, 4, value);
	SmallText(buf, 22, unit);
	DispPic(page, 19, 36, 8, buf);
}

//带宽的文字，width单位100Hz，小于1kHz时以Hz显示。返回是否为Hz
static bool WidthText(uint16_t width, char *text)
{
	uint8_t ch[5];
	uint8_t len = 0;
	bool hz = (width < 10);
	if(hz)
	{
		text[0] = '0' + width, text[1] = '0', text[2] = '0', text[3] = 0;
		return true;
	}
	num2str(width, ch);
	for(uint8_t i = (width >= 100) ? 2 : 3; i < 4; i++)
		text[len++] = '0' + ch[i];
	if(ch[4] != 0)
	{
		text[len++] = '.';
		text[len++] = '0' + ch[4];
	}
	text[len] = 0;
	return false;
}

//带宽。FM单位kHz，0为自动；其余单位100Hz
static void DrawFilter(bool fm, uint16_t filter)
{
	char text[6] = {0};
	bool hz = false;
	if(fm && filter == 0)
	{
		DispPic(6, 19, 32, 8, FILTER_AUTO);
		DispFill(6, 51, 4, 8, 0);	//以前的单位
		return;
	}
	if(fm)
	{
		uint8_t ch[5];
		uint8_t len = num2str(filter, ch);
		for(uint8_t i = 0; i < len; i++)
			text[i] = '0' + ch[5 - len + i];
	}
	else
		hz = WidthText(filter, text);
	DrawSmall(6, text, hz ? "Hz" : "KHz");
}

//反白的标签，左侧多1列，大字体右侧也多1列。小字体的字高7行，反白时去掉1行，使上下各留出1行
static void DrawTag(uint8_t page, uint8_t column, const char *text, const sFONT *font)
{
	uint8_t buf[8];
	DispFill(page, column++, 1, font->Height, 0xFF);
	for(; *text != 0; text++, column += font->Width)
	{
		const uint8_t *glyph = font->table + (*text - ' ') * font->Width * font->Height / 8;
		uint8_t keep = (*text == '4' || *text == 'W') ? 0x01 : 0x1F;	//去掉的一行以上的部分，选不影响字形的一行
		for(uint8_t row = 0; row < font->Height / 8; row++)
		{
			for(uint8_t i = 0; i < font->Width; i++)
			{
				uint8_t dots = *glyph++;
				if(font->Height == 8)
					dots = ((dots & keep) | ((dots >> 1) & ~keep)) << 1;
				buf[i] = ~dots;
			}
			DispPic(page + row, column, font->Width, 8, buf);
		}
	}
	if(font->Height == 16)	//大字体的字形占满整个宽度
		DispFill(page, column, 1, font->Height, 0xFF);
}

/****************************频率和解调方式****************************/

//频率中不足1kHz的部分，接在大字后面
static void DrawFine(uint8_t column, uint8_t fine)
{
	DispPic(4, column, 2, 8, DOT16);
	DispPic(3, column + 3, 8, 16, NUM16 + fine / 10 * 16);
	DispPic(3, column + 11, 8, 16, NUM16 + fine % 10 * 16);
}

//频率为6位数，例如118.005，单位用小字显示
static void DrawAirFreq(const GUI_MainState *now)
{
	static const uint8_t column[6] = { 36, 56, 76, 104, 124, 144 };
	uint8_t mhz[5], khz[5];
	const char *label = "   ";
	
	num2str(now->khz / 1000, mhz);
	num2str(now->khz % 1000, khz);
	for(uint8_t i = 0; i < 6; i++)
		DispPic(1, column[i], 20, 32, NUM32 + 80 * (i < 3 ? mhz[2 + i] : khz[i - 1]));
	
	if(now->khz < 118000)		//导航台
		label = "NAV";
	else if(now->khz == 121500)	//国际航空应急频率
		label = "SOS";
	DispString(1, 170, label, &Font8);
	
	DispFill(2, 164, 29, 24, 0);
	if(now->showFine)
		DrawFine(167, now->fine);
	DispString(now->showFine ? 2 : 4, 170, "MHz", &Font8);
}

//LW、MW、SW的单位。显示不足1kHz的部分时改用小字
static void DrawUnit(const GUI_MainState *now)
{
	if(!now->showFine)
	{
		DispPic(2, 154, 39, 24, FREQ);
		return;
	}
	DispFill(2, 154, 39, 24, 0);
	DrawFine(155, now->fine);
	DispString(4, 175, "kHz", &Font8);
}

//步进的名称，例如100Hz、8.33K、1M，分为数值和单位
static void DrawStep(const GUI_MainState *now)
{
	const char *name = now->stepName;
	char value[5] = {0};
	uint8_t i = 0;
	if(name == 0)
	{
		switch(now->band == BAND_FM ? now->step * 10 : now->band == BAND_AIR ? now->step * 5 : now->step)	//kHz
		{
			case 1		: name = "1K";break;
			case 5		: name = (now->band == BAND_AIR) ? "8.33K" : "5K";break;	//AIR_STEP_833
			case 9		: name = "9K";break;
			case 10		: name = "10K";break;
			case 25		: name = "25K";break;
			case 100	: name = "100K";break;
			default		: name = "1M";break;
		}
	}
	for(; (*name >= '0' && *name <= '9') || *name == '.'; name++)
		value[i++] = *name;
	DrawSmall(5, value, *name == 'H' ? "Hz" : *name == 'K' ? "KHz" : "MHz");
}

//解调方式、降噪和增益控制。航空波段的位置较小
static void DrawMode(const GUI_MainState *now)
{
	if(now->mode == 0)
		return;
	if(now->band == BAND_AIR)
	{
		DispFill(5, 131, 22, 16, 0);
		DrawTag(5, 133, now->mode, &Font8);
		if(now->nr)
			DispString(6, 134, "NR", &Font8);
		return;
	}
	DispFill(5, 56, 97, 16, 0);
	DrawTag(5, 63, now->mode, &Font16);
	if(now->nr)
		DispString(5, 94, "NR", &Font8);
	if(now->agc != 0)
		DispString(6, 94, now->agc, &Font8);
}

/****************************静噪****************************/

//电平条，每列1dB。实心表示静噪已打开，竖线为静噪门限
#define BAR_COLUMN	63
#define BAR_WIDTH	66
#define BAR_MIN		(-5)	//最左侧对应的电平 dBuV

static void DrawAirLevel(const GUI_MainState *now)
{
	uint8_t bar[BAR_WIDTH];
	for(uint8_t i = 0; i < BAR_WIDTH; i++)
	{
		int16_t level = BAR_MIN + i;
		if(now->squelch != 0 && level == now->squelch)
			bar[i] = 0xFF;
		else if(level <= now->rssi)
			bar[i] = now->squelchOpen ? 0x3C : 0x24;
		else
			bar[i] = 0x20;
	}
	DispPic(6, BAR_COLUMN, BAR_WIDTH, 8, bar);
}

static void DrawAirSquelch(const GUI_MainState *now)
{
	uint8_t ch[6] = {0};
	DispChar(5, BAR_COLUMN - 6, now->squelchSelected ? '*' : ' ', &Font8);
	DispString(5, BAR_COLUMN, "SQL", &Font8);
	if(now->squelch == 0)
	{
		DispString(5, BAR_COLUMN + 24, "OFF    ", &Font8);
		return;
	}
	num2str(now->squelch, ch);
	stroffset(ch);
	DispString(5, BAR_COLUMN + 24, (const char *)ch + 3, &Font8);
	DispString(5, BAR_COLUMN + 36, now->squelchOpen ? " OPEN" : "     ", &Font8);
}

/**
 * @brief  主界面，只重画有变化的部分
 * @param  force 全部重画
 */
void GUI_Main(const GUI_MainState *now, struct RDSData *rds, bool force)
{
	static GUI_MainState last;
	static uint8_t count = 0;
	
	uint8_t ch[5] = {0,0,0,0,0};
	uint8_t len, data;
	uint16_t temp;
	
	if(force)
	{
		DispFill(1,1,192,now->topOnly ? 32 : 64,0);
		if(!now->topOnly)
		{
			DispPic(5,2,17,16,STEP_BAND);
			DispPic(7,43,16,16,DB);
			DispPic(7,77,16,16,CHANNEL);
		}
	}
	
	// 刷新频率
	if(now->band == BAND_AIR)
	{
		if(now->khz != last.khz || now->fine != last.fine || now->showFine != last.showFine || force)
			DrawAirFreq(now);
	}
	else if(now->freq != last.freq || force)
	{
		len = num2str(now->freq, ch);
		DispFill(1,46,40,32,0);			// 只需要清除前两位和小数点
		
		if(now->mode == 0)
			DispFill(5,56,97,16,0);	// RDS
		
		// 有些频率不存在第4，5位
		if(len >= 5)
			DispPic(1,46, 20, 32, NUM32+ch[0]*80);
		if(len >= 4)
			DispPic(1,66, 20, 32, NUM32+ch[1]*80);
		// 最后3位数字一定存在
		DispPic(1, 86, 20, 32, NUM32+ch[2]*80);
		DispPic(1,114, 20, 32, NUM32+ch[3]*80);
		DispPic(1,134, 20, 32, NUM32+ch[4]*80);
		
	}
	
	// 刷新波段与频率单位
	if(now->band != last.band || (now->band == BAND_AIR && (now->khz > 137000) != (last.khz > 137000)) || force)
	{
		switch(now->band)
		{
			case 0 :{	//LW
				DispFill(4,106,8,8,0);
				DispPic(1,1, 33, 32, BAND);
			};break;
			case 1 :{	//MW
				
				DispPic(1,1, 33, 32, BAND+132);
			};break;
			case 2 :{	//SW
				
				DispPic(1,1, 33, 32, BAND+264);
			};break;
			case 3 :{	//FM
				DispPic(4, 106, 8, 8, DOT32);	//FM模式的小数点
				DispPic(1,1, 33, 32, BAND+396);
				DispPic(2,154, 39, 24, FREQ+117);
			};break;
			case BAND_AIR :{
				DispPic(4, 96, 8, 8, DOT32);
				DispPic(1,1, 33, 32, now->khz > 137000 ? BAND_VHF_ICON : BAND_AIR_ICON);
			};break;
		}
	}
	
	if(now->band < BAND_FM && (now->fine != last.fine || now->showFine != last.showFine || now->band != last.band || force))
		DrawUnit(now);
	
	if(now->topOnly)
	{
		last = *now;
		return;
	}
	
	// 刷新步进
	if(now->step != last.step || now->stepName != last.stepName || now->band != last.band || force)
		DrawStep(now);
	
	// 刷新带宽
	if(now->filter != last.filter || now->band != last.band || force)
		DrawFilter(now->band == BAND_FM, now->filter);
	
	// 刷新解调方式、降噪和增益控制
	if(now->mode != last.mode || now->nr != last.nr || now->agc != last.agc || now->band != last.band || force)
		DrawMode(now);
	
	// 刷新静噪和电平条
	if(now->band == BAND_AIR)
	{
		bool changed = force || now->squelch != last.squelch || now->squelchOpen != last.squelchOpen;
		if(changed || now->squelchSelected != last.squelchSelected)
			DrawAirSquelch(now);
		if(changed || now->rssi != last.rssi)
			DrawAirLevel(now);
	}
	
	// 刷新RSSI
	if(now->rssi != last.rssi || force)
	{
		static int8_t drawn;
		int16_t change = now->rssi - drawn;
		count++;
		//变化不大时每5次更新一次。刚画出画面、调节静噪和扫描时需要及时更新
		if(count >= 5 || force || change >= 5 || change <= -5 || now->band == BAND_AIR)
		{
			count = 0;
			drawn = now->rssi;
			if(now->rssi<0)
			{
				data = -now->rssi;
				num2str(data,ch);
				DispPic(7, 17, 8 ,16 ,MINUS);
				DispPic(7, 25, 8 ,16 ,NUM16+ch[3]*16);
				DispPic(7, 33, 8 ,16 ,NUM16+ch[4]*16);
			}
			else
			{
				data = now->rssi;
				num2str(data,ch);
				if(ch[2] == 1)
					DispPic(7, 17, 8 ,16 ,NUM16+ch[2]*16);
				else
					DispFill(7 ,17 ,8 ,16 ,0);
				DispPic(7, 25, 8 ,16 ,NUM16+ch[3]*16);
				DispPic(7, 33, 8 ,16 ,NUM16+ch[4]*16);
			}
		}
	}
	
	// 刷新立体声指示
	if(now->stereo != last.stereo || force)
	{
		if(now->stereo)
			DispPic(7, 129, 16 ,16 ,STEREO);
		else
			DispFill(7 ,129 ,16 ,16 ,0);
	}
	
	// 刷新电池电量
	if(now->battery != last.battery || force)
	{
		if(now->battery<=34)
			DispPic(5,153,16,16,BAT_WARN);
		else
			DispPic(5,153,16,16,BAT);
		num2str(now->battery,ch);
		DispPic(5, 171, 8 ,16 ,NUM16+ch[3]*16);
		DispPic(6, 180, 2 ,8  ,DOT16);
		DispPic(5, 183, 8 ,16 ,NUM16+ch[4]*16);
	}
	
	// 刷新音量
	if(now->volume != last.volume || force)
	{
		num2str(now->volume,ch);
		DispPic(7, 171, 8 ,16 ,NUM16+ch[3]*16);
		DispPic(7, 183, 8 ,16 ,NUM16+ch[4]*16);
	}
	
	// 刷新频道序号
	if(now->channel != last.channel || force)
	{
		num2str(now->channel,ch);
		uint8_t *digit = &ch[3];
		if(now->channel >= 100)		// 第3位数字
		{
			digit = &ch[2];
			DispPic(7,109,8,16,NUM16+ch[4]*16);
		}
		else
			DispFill(7,109,8,16,0);
		DispPic(7,93,8,16,NUM16+digit[0]*16);
		DispPic(7,101,8,16,NUM16+digit[1]*16);
	}
	
	// 刷新静音标记
	if(now->muted != last.muted || force)
	{
		if(now->muted)
			DispPic(7,153,16,16,MUTE);
		else
			DispPic(7,153,16,16,SPEAKER);
	}
	
	// 刷新天线馈电标志
	if(now->bias != last.bias || force)
	{
		if(now->bias)
			DispPic(7,1,16,16,BIAS);
		else
			DispPic(7,1,16,16,ANT);
	}
	
	if(now->filterSelected != last.filterSelected || force)
	{
		if(now->filterSelected)
			DispPic(6,2,17,8,BAND_SEL);
		else
			DispPic(5,2,17,16,STEP_BAND);
	}
	
	// RDS
	if((rds->RDSFlag & ReadyBit_PI) != 0)
	{
		rds->RDSFlag &= ~ReadyBit_PI;
		temp = rds->PI;
		for(int8_t i = 3; i >= 0; i--)
		{
			data = temp & 0x000F;
			if (data < 10)
				ch[i] = data + '0';
			else
				ch[i] = data - 10 + 'A';
			temp = temp >> 4;
		}
		ch[4] = 0;
		DispString(6,63,(const char*)ch,&Font8);
	}
	if((rds->RDSFlag & ReadyBit_PS) != 0)
	{
		rds->RDSFlag &= ~ReadyBit_PS;
		DispString(6,99,(const char*)rds->PS,&Font8);
	}
	
	last = *now;
}

//菜单“存储”。sel从1开始
void GUI_Menu_Memory(uint16_t sel, uint8_t band, uint16_t ch_num, const uint16_t *ch_freq, bool force)
{
	uint8_t ch[7] = {0,0,0,0,0,0,0};
	uint8_t i,j,len;
	uint8_t ch_show = 0;
	
	uint16_t nsel = 1; 
	static uint16_t vsel = 1; 
	
	uint8_t page = 0;
	static uint8_t vpage = 0;
	
	if(force == true)
	{
		DispFill(1,1,192,64,0);
		vpage = 0xFF;
	}
	
	page = (sel - 1) / 32;
	
	if(page != vpage)
	{
		DispFill(1,1,192,64,0);
		if(band == BAND_AIR)
		{
			for(; ch_show < 32 && ch_show+(page*32) < ch_num; ch_show++)
			{
				uint16_t freq = ch_freq[ch_show+(page*32)];
				uint32_t khz = (freq > AIR_SPLIT) ? Air_Direct(freq) / 100 : freq * 5UL;
				uint8_t text[8] = {0};
				num2str(khz / 1000, ch);
				text[0] = ch[2], text[1] = ch[3], text[2] = ch[4];
				num2str(khz % 1000, ch);
				text[4] = ch[2], text[5] = ch[3], text[6] = ch[4];
				for(i = 0; i < 7; i++)
					text[i] += '0';
				text[3] = '.';
				DispString(ch_show/4+1,(ch_show%4)*48+1+6,(const char*)text,&Font8);
			}
		}
		else if(band == 3)    // FM
		{
			for(i=0;i<8;i++)
			{
				for(j = 0;j<4;j++)
				{
					if(ch_show+(page*32) >= ch_num)
						break;
					len = num2str(ch_freq[ch_show+(page*32)], ch);
					stroffset(ch);
					ch[5] = ch[4], ch[4] = ch[3], ch[3] = '.', ch[6] = 0;
					DispString(i+1,j*48+1+6,(const char*)ch+(5-len),&Font8);
					ch_show++;
				}
			}
		}
		else    // AM
		{
			for(i=0;i<8;i++)
			{
				for(j = 0;j<4;j++)
				{
					if(ch_show+(page*32) >= ch_num)
						break;
					len = num2str(ch_freq[ch_show+(page*32)], ch);
					stroffset(ch);
					ch[5] = 0, ch[6] = 0;
					DispString(i+1,j*48+1+6,(const char*)ch+(5-len),&Font8);
					ch_show++;
				}
			}
		}
		
		vpage = page;
	}
	
	nsel = sel-page*32;
	// wipe vsel char
	DispFill((vsel-1)/4 + 1, ((vsel-1)%4)*48+1, 6, 8, 0);
	// show nsel char
	DispChar((nsel-1)/4 + 1, ((nsel-1)%4)*48+1, '*', &Font8);
	vsel = nsel;
}

//菜单“设备”
void GUI_Menu_Device(const GUI_DeviceInfo *info, bool force)
{
	uint8_t ch[6] = {0,0,0,0,0,0};
	uint8_t str[9] = {0,0,0,0,0,0,0,0,0};
	uint8_t tmp = 0;
	uint32_t tid = 0;
	int16_t temp = 0;
	
	
	if(force == true)
	{
		DispFill(1,1,192,64,0);
		DispString(1, 9, "Tuner:", &Font8);
		DispString(2, 9, "HW .    SW .    ", &Font8);
		DispString(3, 9, "UID:", &Font8);
		DispString(4, 9, "Flash:   KB         SRAM:   KB", &Font8);
		DispString(5, 9, "Temperature                  C", &Font8);
		DispString(6, 9, "Int Vref                     V", &Font8);
		DispString(7, 9, "Software Version          2.14", &Font8);
		DispString(8, 9, "LSI Calibration             Hz", &Font8);
	}
	
	switch(info->tuner.id)
	{
		case 0 :DispString(1,51,"Not a Lithio Chip!",&Font8);break;
		case 1 :DispString(1,51,"TEF6687 Lithio FMSI",&Font8);break;
		case 3 :DispString(1,51,"TEF6689 Lithio FMSI DR",&Font8);break;
		case 9 :DispString(1,51,"TEF6688 Lithio DR",&Font8);break;
		case 14:DispString(1,51,"TEF6686 Lithio",&Font8);break;
	}
	
	//Patch Ver
	if(info->tuner.hwMajor == 1 && info->tuner.swMajor == 2)
		DispString(2, 9+16*6, "P2.24", &Font8);
	else if(info->tuner.hwMajor == 2 && info->tuner.swMajor == 5)
		DispString(2, 9+16*6, "P5.12", &Font8);
	else
		DispString(2, 9+16*6, "P?.??", &Font8);
	
	//DSP Ver
	num2str(info->tuner.hwMajor,ch);
	stroffset(ch);
	DispString(2,21,(const char*)ch+4,&Font8);
	num2str(info->tuner.hwMinor,ch);
	stroffset(ch);
	DispString(2,33,(const char*)ch+3,&Font8);
	
	num2str(info->tuner.swMajor,ch);
	stroffset(ch);
	DispString(2,69,(const char*)ch+4,&Font8);
	num2str(info->tuner.swMinor,ch);
	stroffset(ch);
	DispString(2,81,(const char*)ch+3,&Font8);
	
	//I2C Errors
	num2str(info->busErrors > 999 ? 999 : info->busErrors,ch);
	stroffset(ch);
	DispString(2,9+22*6,"I2C E",&Font8);
	DispString(2,9+27*6,(const char*)ch+2,&Font8);
	
	//UID
	for(uint8_t j = 0;j<3;j++)
	{
		tid = info->uid[j];
		for(int8_t i = 7; i >= 0; i--)
		{
			tmp = tid & 0x0F;
			if (tmp < 10)
				str[i] = tmp + '0';
			else
				str[i] = tmp - 10 + 'A';
			tid = tid >> 4;
		}
		DispString(3,33+j*48,(const char*)str,&Font8);
	}
	
	//Flash SRAM
	num2str(info->flash,ch);
	stroffset(ch);
	DispString(4,45,(const char*)ch+2,&Font8);
	num2str(info->sram,ch);
	stroffset(ch);
	DispString(4,9+25*6,(const char*)ch+2,&Font8);
	
	//Temperature
	temp = 3575.581395-1.873637*info->temperature;
	if(temp<0)
	{
		temp = -temp;
		DispChar(5,9+24*6,'-',&Font8);
	}
	else
	{
		DispChar(5,9+24*6,' ',&Font8);
	}
	num2str(temp,ch);
	stroffset(ch);
	ch[1] = ch[2], ch[2] = ch[3], ch[3] = '.';
	DispString(5,9+25*6,(const char*)ch+1,&Font8);
	//Vref
	temp = 0.8056641*info->vref;
	num2str(temp,ch);
	stroffset(ch);
	ch[0] = ch[1], ch[1] = '.';
	DispString(6,9+24*6,(const char*)ch,&Font8);
	
	//IRC40K
	num2str(info->lsiFreq,ch);
	stroffset(ch);
	DispString(8,9+23*6,(const char*)ch,&Font8);
}

//菜单“APO”
void GUI_Menu_APO(uint16_t time, bool state, bool force)
{
	uint8_t ch[5] = {0,0,0,0,0};
	uint16_t temp = 0;
	uint8_t len;
	
	if(force == true)
	{
		DispFill(1,1,192,64,0);
		DispPic(2,144, 39, 24, MINUTE);
		DispPic(1,10,32,32,CLOCK);
	}
	
	temp = time/60;
	len = num2str(temp, ch);
	DispFill(1,84,60,32,0);
	if(len >= 3)
		DispPic(1, 84, 20, 32, NUM32+ch[2]*80);
	if(len >= 2)
		DispPic(1,104, 20, 32, NUM32+ch[3]*80);
	if(len >= 1)
		DispPic(1,124, 20, 32, NUM32+ch[4]*80);
	
	state ? DispString(5, 12, "APO    SET", &Font16):DispString(5, 12, "APO    OFF", &Font16);
	
}


//菜单“关于”
void GUI_Menu_About(uint8_t sel, bool force)
{
	if(force == true)
	{
		DispFill(1,1,192,64,0);
		DispString(1,9,"TEF6686 DSP Radio",&Font16);
		DispString(3,9,"By :NyaKoishi",&Font16);
		DispString(5,9,"    Nyawv",&Font16);
		DispString(7,9,"What's hidden?", &Font16);
	}
	
	switch(sel)
	{
		case 0 :DispString(7, 121, "    ", &Font16);break;
		case 1 :DispString(7, 121, "<   ", &Font16);break;
		case 2 :DispString(7, 121, "<>  ", &Font16);break;
		case 3 :DispString(7, 121, "<>< ", &Font16);break;
		case 4 :DispString(7, 121, "<><>", &Font16);break;
	}
}


void GUI_Startup(void)
{
	DispContrast(10);
	DispPic(1,1,192,64,NEYO);
	for(uint8_t i = 0;i<20;i++)
	{
		DispContrast(5*i+10);
		delay_ms(50);
	}
}

void GUI_SeekALL(uint16_t fmin, uint16_t fmax, uint16_t fnow, uint16_t number, bool force)
{
	uint8_t ch[6] = {0,0,0,0,0,0};
	const unsigned char TAB[4] = {0x7E,0x42,0x42,0x7E}; 
	static uint8_t vpercent = 100;
	static uint16_t vnumber = 0xFFFF;
	
	uint8_t percent = 50*(fnow-fmin)/(fmax-fmin);
	
	if(force == true)
	{
		vnumber = 0xFFFF;
		DispString(8,161,"C000",&Font8);
		DispPic(8,77,2,8,TAB);
		DispPic(8,131,2,8,TAB+2);
		DispFill(8,80,50,8,0);
	}
	
	if(number != vnumber)	//展示搜索到的频道数
	{
		num2str(number, ch);
		stroffset(ch);
		DispString(8,167,(const char *)ch+2,&Font8);
		vnumber = number;
	}
	
	if(percent != vpercent)
	{
		DispFill(8 ,80 ,percent ,8 ,0x3C);
		vpercent = percent;
	}
}

void GUI_SeekDIR(int8_t dir)
{
	static uint8_t count = 0;
	DispFill(7,109,8,16,0);		// 频道序号的第3位
	if(dir == 1)
	{
		if(count == 0)
			DispString(7,77,">>  ",&Font16);
		else if(count == 4)
			DispString(7,77,"> > ",&Font16);
		else if(count == 8)
			DispString(7,77,">  >",&Font16);
	}
	else
	{
		if(count == 0)
			DispString(7,77,"  <<",&Font16);
		else if(count == 4)
			DispString(7,77," < <",&Font16);
		else if(count == 8)
			DispString(7,77,"<  <",&Font16);
	}
	count++;
	if(count == 12)
		count = 0;
}

void GUI_WaveGen(uint8_t wsel, uint8_t asel, uint8_t multi, uint8_t mode, uint16_t ch1f, int16_t ch1a, uint16_t ch2f, int16_t ch2a, bool force)
{
	uint8_t len;
	uint8_t ch[7] = {0,0,0,0,0,0,0};
	
	if(force == true)
	{
		DispFill(1,1,192,64,0);
		DispString(4,9,"Channel 1:", &Font8);
		DispString(6,9,"Channel 2:", &Font8);
		
		asel ? DispString(2,9,"Amplitude", &Font8):DispString(2,9,"Frequency", &Font8);
		
		switch(multi)
		{
			case 1  : DispString(2,9+6*16,"x1  ", &Font8);break;
			case 10 : DispString(2,9+6*16,"x10 ", &Font8);break;
			case 100: DispString(2,9+6*16,"x100", &Font8);break;
		}
		
		switch(mode)
		{
			case 0: DispString(1,9,"Left:OFF        Right:OFF    ", &Font8);break;
			case 1: DispString(1,9,"Left:CH1        Right:OFF    ", &Font8);break;
			case 2: DispString(1,9,"Left:OFF        Right:CH2    ", &Font8);break;
			case 3: DispString(1,9,"Left:CH1        Right:CH2    ", &Font8);break;
			case 4: DispString(1,9,"Left:CH1        Right:CH1    ", &Font8);break;
			case 5: DispString(1,9,"Left:CH2        Right:CH2    ", &Font8);break;
			case 6: DispString(1,9,"Left:CH1+CH2    Right:CH1+CH2", &Font8);break;
		}
	}
	
	DispFill(1,1,8,64,0);
	switch(wsel)
	{
		case 1: DispChar(1, 2, '*', &Font8);break;
		case 2: DispChar(5, 2, '*', &Font8);break;
		case 3: DispChar(7, 2, '*', &Font8);break;
	}
	
	DispString(5,9,"     Hz         -    dB", &Font8);
	DispString(7,9,"     Hz         -    dB", &Font8);
	
	len = num2str(ch1f, ch);
	stroffset(ch);
	DispString(5,9,(const char*)ch+(5-len),&Font8);
	len = num2str(ch2f, ch);
	stroffset(ch);
	DispString(7,9,(const char*)ch+(5-len),&Font8);
	
	len = num2str(-ch1a, ch);
	stroffset(ch);
	ch[5] = ch[4], ch[4] = '.', ch[6] = 0;
	DispString(5,9+17*6,(const char*)ch+(5-len),&Font8);
	len = num2str(-ch2a, ch);
	stroffset(ch);
	ch[5] = ch[4], ch[4] = '.', ch[6] = 0;
	DispString(7,9+17*6,(const char*)ch+(5-len),&Font8);
	
	
}
