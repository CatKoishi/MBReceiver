#ifndef __BAND_H
#define __BAND_H

//波段参数

#include "gd32f10x.h"
#include "stdbool.h"

#define NUM_BANDS	5
#define BAND_LW		0
#define BAND_MW		1
#define BAND_SW		2
#define BAND_FM		3
#define BAND_AIR	4	//航空波段，VHF AM

#define MAX_CHANNELS	400	//各波段channelMax的最大值

typedef struct
{
	uint16_t min;		//频率范围，FM单位10kHz，航空波段5kHz（见air.h），其余1kHz
	uint16_t max;
	uint16_t channelMax;	//最多存台数。修改时注意EEPROM空间，见channels.c
	uint8_t stepNum;
	uint16_t step[4];	//可选的调谐步进
	uint8_t seekStep;	//搜台步进
} BandInfo;

extern const BandInfo Bands[NUM_BANDS];

static inline bool Band_IsAM(uint8_t band)
{
	return band != BAND_FM;
}

#endif
