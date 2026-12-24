#include "channels.h"
#include "at24cxx.h"
#include "string.h"

ChannelList gChannels[NUM_BANDS];

//LW和设置共用block 0，其余波段各占一个block。第1字节为台数，之后每台2字节
static uint8_t StoreAddr(uint8_t band)
{
	return (band == BAND_LW) ? 0x80 : 0x00;
}

static uint16_t StoreSize(uint8_t band)
{
	return (band == BAND_LW) ? 128 : 256;
}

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
	eeprom_write(band, StoreAddr(band), data, StoreSize(band));
}

void Channels_Load(void)
{
	uint8_t data[256];
	for(uint8_t band = 0; band < NUM_BANDS; band++)
	{
		ChannelList *list = &gChannels[band];
		eeprom_read(band, StoreAddr(band), data, StoreSize(band));
		list->sel = 0;
		list->num = (data[0] > Bands[band].channelMax) ? 0 : data[0];	//空白EEPROM为0xFF
		for(uint8_t i = 0; i < list->num; i++)
			list->freq[i] = ((uint16_t)data[2*i + 1] << 8) | data[2*i + 2];
	}
}

bool Channels_Add(uint8_t band, uint16_t freq)
{
	ChannelList *list = &gChannels[band];
	uint8_t pos = 0;
	
	if(list->num >= Bands[band].channelMax)
		return false;
	while(pos < list->num && list->freq[pos] < freq)
		pos++;
	list->sel = pos;
	if(pos < list->num && list->freq[pos] == freq)	//已经存过
		return true;
	
	memmove(&list->freq[pos + 1], &list->freq[pos], (list->num - pos) * sizeof(list->freq[0]));
	list->freq[pos] = freq;
	list->num++;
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
