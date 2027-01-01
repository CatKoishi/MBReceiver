#include "channels.h"
#include "air.h"
#include "at24cxx.h"
#include "string.h"

ChannelList gChannels[NUM_BANDS];

/*
	存台有两种保存格式：
	普通格式：第1字节为台数，之后每台2字节，高位在前。与旧版本相同。
	压缩格式：台数超过旧版本的上限时使用。第1字节为PACKED，第2、3字节为台数，之后按位
	保存每台与前一台的频率差，用Rice编码：差值的高位用若干个1加一个0表示，低shift位照写。
	SW的下限后来从2300改为1711。全部不低于2300时仍从2300算起，与以前相同；否则第1字节为
	PACKED_LOW，从1711算起，以前的固件会显示没有存台。
	频率从低到高排列，所以总长度有上限：台数*(shift+1) + 频率范围/2^shift 位，
	最多为 MW 72字节、FM 163字节、SW 401字节。
*/
#define PACKED		0xF5
#define PACKED_LOW	0xF6
#define PACKED_SW_MIN	2300
#define PACKED_HEAD	3
#define PACKED_SIZE	410	//SW各段的总长度

typedef struct
{
	uint8_t block;
	uint8_t addr;
	uint16_t size;
} Area;

static const struct
{
	uint8_t plainMax;	//普通格式最多的台数
	uint8_t shift;		//压缩格式的参数，0表示不使用压缩格式
	Area area;
} Store[NUM_BANDS] =
{
	[BAND_LW]  = {  20, 0, { 0, 0x80,  41 } },
	[BAND_MW]  = {  50, 3, { 1, 0x00, 128 } },	//最多用到前101字节
	[BAND_SW]  = { 100, 5, { 2, 0x00, 256 } },
	[BAND_FM]  = { 100, 4, { 3, 0x00, 256 } },
	[BAND_AIR] = {  60, 0, { 1, 0x80, 101 } },
};

//SW的压缩数据超过256字节时，其余部分依次放在这些空闲位置
static const Area Extra[] =
{
	{ 0, 0xA9, 87 },	//LW存台之后
	{ 0, 0x58, 40 },	//航空波段设置之后
	{ 1, 0xE5, 27 },	//航空波段存台之后
};
#define EXTRA_NUM	(sizeof(Extra)/sizeof(Extra[0]))

typedef void (*Transfer)(const Area *area, uint8_t *data, uint16_t size);

static void WriteArea(const Area *area, uint8_t *data, uint16_t size)
{
	eeprom_write(area->block, area->addr, data, size);
}

static void ReadArea(const Area *area, uint8_t *data, uint16_t size)
{
	eeprom_read(area->block, area->addr, data, size);
}

//依次读写波段的存储区和空闲位置，共size字节
static void ForEachArea(uint8_t band, uint8_t *data, uint16_t size, Transfer transfer)
{
	const Area *area = &Store[band].area;
	for(uint8_t i = 0; size > 0; i++)
	{
		uint16_t len = (size < area->size) ? size : area->size;
		transfer(area, data, len);
		data += len;
		size -= len;
		if(band != BAND_SW || i >= EXTRA_NUM)
			break;
		area = &Extra[i];
	}
}

/****************************压缩格式****************************/

static void PutBit(uint8_t *data, uint16_t *pos, bool bit)
{
	if(bit)
		data[*pos / 8] |= 0x80 >> (*pos % 8);
	(*pos)++;
}

static bool GetBit(const uint8_t *data, uint16_t *pos)
{
	bool bit = *pos < PACKED_SIZE*8 && (data[*pos / 8] & (0x80 >> (*pos % 8))) != 0;
	(*pos)++;
	return bit;
}

//第1台的差值从哪个频率算起
static uint16_t PackedBase(uint8_t band, uint8_t format)
{
	return (band == BAND_SW && format == PACKED) ? PACKED_SW_MIN : Bands[band].min;
}

//data须清零。返回字节数
static uint16_t Pack(uint8_t band, uint8_t *data)
{
	const ChannelList *list = &gChannels[band];
	uint8_t shift = Store[band].shift;
	uint8_t format = (band == BAND_SW && list->freq[0] < PACKED_SW_MIN) ? PACKED_LOW : PACKED;
	uint16_t next = PackedBase(band, format);	//下一台可能的最低频率
	uint16_t pos = PACKED_HEAD*8;
	uint16_t num = 0;
	
	for(uint16_t i = 0; i < list->num; i++)
	{
		uint16_t freq = list->freq[i];
		if(freq < next || freq > Bands[band].max)	//旧版本可能留下重复的台
			continue;
		uint16_t diff = freq - next;
		for(uint16_t n = diff >> shift; n > 0; n--)
			PutBit(data, &pos, true);
		PutBit(data, &pos, false);
		for(int8_t n = shift - 1; n >= 0; n--)
			PutBit(data, &pos, (diff >> n) & 1);
		next = freq + 1;
		num++;
	}
	data[0] = format;
	data[1] = (uint8_t)(num >> 8);
	data[2] = (uint8_t)num;
	return (pos + 7) / 8;
}

//遇到不合理的内容时停止，保留之前的台
static void Unpack(uint8_t band, const uint8_t *data)
{
	ChannelList *list = &gChannels[band];
	uint8_t shift = Store[band].shift;
	uint32_t next = PackedBase(band, data[0]);
	uint16_t pos = PACKED_HEAD*8;
	uint16_t num = ((uint16_t)data[1] << 8) | data[2];
	
	if(num > Bands[band].channelMax)
		return;
	while(list->num < num)
	{
		uint32_t diff = 0;
		while(GetBit(data, &pos))
			diff++;
		for(uint8_t n = 0; n < shift; n++)
			diff = (diff << 1) | GetBit(data, &pos);
		if(pos > PACKED_SIZE*8 || next + diff > Bands[band].max)
			return;
		list->freq[list->num++] = next + diff;
		next += diff + 1;
	}
}

/****************************************************************/

void Channels_Save(uint8_t band)
{
	const ChannelList *list = &gChannels[band];
	uint8_t data[PACKED_SIZE] = {0};
	uint16_t size = Store[band].area.size;
	
	if(list->num > Store[band].plainMax)
		size = Pack(band, data);
	else
	{
		data[0] = list->num;
		for(uint16_t i = 0; i < list->num; i++)
		{
			data[2*i + 1] = (uint8_t)(list->freq[i] >> 8);
			data[2*i + 2] = (uint8_t)list->freq[i];
		}
	}
	ForEachArea(band, data, size, WriteArea);
}

void Channels_Load(void)
{
	uint8_t data[PACKED_SIZE];
	for(uint8_t band = 0; band < NUM_BANDS; band++)
	{
		ChannelList *list = &gChannels[band];
		uint16_t size = Store[band].area.size;
		
		list->sel = 0;
		list->num = 0;
		ForEachArea(band, data, size, ReadArea);
		if((data[0] == PACKED && Store[band].shift != 0) || (data[0] == PACKED_LOW && band == BAND_SW))
		{
			memset(data + size, 0, PACKED_SIZE - size);
			if(band == BAND_SW)
				ForEachArea(band, data, PACKED_SIZE, ReadArea);
			Unpack(band, data);
			continue;
		}
		
		if(data[0] > Store[band].plainMax)	//空白EEPROM为0xFF
			continue;
		list->num = (data[0] > Bands[band].channelMax) ? Bands[band].channelMax : data[0];
		for(uint16_t i = 0; i < list->num; i++)
			list->freq[i] = ((uint16_t)data[2*i + 1] << 8) | data[2*i + 2];
		
		//航空波段使用的空间以前没有定义，内容不合理时视为没有存台
		for(uint16_t i = 0; band == BAND_AIR && i < list->num; i++)
		{
			if(list->freq[i] < Bands[band].min || list->freq[i] > Bands[band].max)
				list->num = 0;
		}
	}
}

bool Channels_Insert(uint8_t band, uint16_t freq)
{
	ChannelList *list = &gChannels[band];
	uint16_t pos = 0;
	
	if(list->num >= Bands[band].channelMax)
		return false;
	while(pos < list->num && list->freq[pos] < freq)
		pos++;
	list->sel = pos;
	if(pos < list->num && list->freq[pos] == freq)	//已经存过
		return false;
	
	memmove(&list->freq[pos + 1], &list->freq[pos], (list->num - pos) * sizeof(list->freq[0]));
	list->freq[pos] = freq;
	list->num++;
	return true;
}

bool Channels_Add(uint8_t band, uint16_t freq)
{
	if(gChannels[band].num >= Bands[band].channelMax)
		return false;
	if(Channels_Insert(band, freq))
		Channels_Save(band);
	return true;
}

void Channels_Delete(uint8_t band, uint16_t index)
{
	ChannelList *list = &gChannels[band];
	if(index >= list->num)
		return;
	list->num--;
	memmove(&list->freq[index], &list->freq[index + 1], (list->num - index) * sizeof(list->freq[0]));
	if(list->sel >= list->num)
		list->sel = (list->num == 0) ? 0 : list->num - 1;
	Channels_Save(band);
}

// 直接调谐时，航空存台按实际载波比较，避免把 8.33 kHz 频道名当成当前频率。
static uint32_t ChannelFreq(uint16_t freq, bool byCarrier)
{
	return byCarrier ? Air_Carrier(freq) * 10 : freq;
}

static bool Select(ChannelList *list, uint32_t freq, int8_t dir, bool byCarrier)
{
	int16_t i;
	
	if(list->num == 0)
		return false;
	if(dir > 0)
	{
		for(i = 0; i < list->num && ChannelFreq(list->freq[i], byCarrier) <= freq; i++);
		list->sel = (i < list->num) ? i : 0;
	}
	else
	{
		for(i = list->num - 1; i >= 0 && ChannelFreq(list->freq[i], byCarrier) >= freq; i--);
		list->sel = (i >= 0) ? i : list->num - 1;
	}
	return true;
}

bool Channels_Select(uint8_t band, uint16_t freq, int8_t dir)
{
	return Select(&gChannels[band], freq, dir, false);
}

bool Channels_SelectAirCarrier(uint32_t freq, int8_t dir)
{
	return Select(&gChannels[BAND_AIR], freq, dir, true);
}
