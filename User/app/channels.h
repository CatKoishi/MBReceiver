#ifndef __CHANNELS_H
#define __CHANNELS_H

//各波段的存台列表，按频率从低到高排列

#include "band.h"

typedef struct
{
	uint16_t num;			//共有多少台
	uint16_t sel;			//当前台号，从0开始
	uint16_t freq[MAX_CHANNELS];
} ChannelList;

extern ChannelList gChannels[NUM_BANDS];

void Channels_Load(void);
void Channels_Save(uint8_t band);
bool Channels_Insert(uint8_t band, uint16_t freq);	//插入但不保存，返回列表是否有变化
bool Channels_Add(uint8_t band, uint16_t freq);		//插入并保存，列表已满时返回false
void Channels_Delete(uint8_t band, uint16_t index);	//删除并保存，index从0开始
bool Channels_Select(uint8_t band, uint16_t freq, int8_t dir);	//选中freq之后或之前的台，到头后循环。没有存台时返回false
bool Channels_SelectAirCarrier(uint32_t freq, int8_t dir);	//按载波频率选台，单位10Hz

#endif
