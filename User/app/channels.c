#include "channels.h"
#include "at24cxx.h"
#include "string.h"

ChannelList gChannels[NUM_BANDS];

//EEPROM中的位置。第1字节为台数，之后每台2字节
static const struct
{
	uint8_t block;
	uint8_t addr;
	uint16_t size;
} Store[NUM_BANDS] =
{
	[BAND_LW]  = { 0, 0x80, 128 },	//前半部分是设置
	[BAND_MW]  = { 1, 0x00, 128 },
	[BAND_SW]  = { 2, 0x00, 256 },
	[BAND_FM]  = { 3, 0x00, 256 },
	[BAND_AIR] = { 1, 0x80, 128 },	//MW最多50个台，用不到后半部分
};

void Channels_Save(uint8_t band)
{
	const ChannelList *list = &gChannels[band];
	uint8_t data[256] = {0};
	
	data[0] = list->num;
	for(uint8_t i = 0; i < list->num; i++)
	{
		data[2*i + 1] = (uint8_t)(list->freq[i] >> 8);
		data[2*i + 2] = (uint8_t)list->freq[i];
	}
	eeprom_write(Store[band].block, Store[band].addr, data, Store[band].size);
}

void Channels_Load(void)
{
	uint8_t data[256];
	for(uint8_t band = 0; band < NUM_BANDS; band++)
	{
		ChannelList *list = &gChannels[band];
		eeprom_read(Store[band].block, Store[band].addr, data, Store[band].size);
		list->sel = 0;
		list->num = (data[0] > Bands[band].channelMax) ? 0 : data[0];	//空白EEPROM为0xFF
		for(uint8_t i = 0; i < list->num; i++)
			list->freq[i] = ((uint16_t)data[2*i + 1] << 8) | data[2*i + 2];
		
		//航空波段使用的空间以前没有定义，内容不合理时视为没有存台
		for(uint8_t i = 0; band == BAND_AIR && i < list->num; i++)
		{
			if(list->freq[i] < Bands[band].min || list->freq[i] > Bands[band].max)
				list->num = 0;
		}
	}
}

bool Channels_Insert(uint8_t band, uint16_t freq)
{
	ChannelList *list = &gChannels[band];
	uint8_t pos = 0;
	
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

void Channels_Delete(uint8_t band, uint8_t index)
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

bool Channels_Select(uint8_t band, uint16_t freq, int8_t dir)
{
	ChannelList *list = &gChannels[band];
	int8_t i;
	
	if(list->num == 0)
		return false;
	if(dir > 0)
	{
		for(i = 0; i < list->num && list->freq[i] <= freq; i++);
		list->sel = (i < list->num) ? i : 0;
	}
	else
	{
		for(i = list->num - 1; i >= 0 && list->freq[i] >= freq; i--);
		list->sel = (i >= 0) ? i : list->num - 1;
	}
	return true;
}
