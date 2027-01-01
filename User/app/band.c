#include "band.h"

//SW从MW的上限之后开始，包括160米业余波段。搜台仍从2300开始，见seek.c
//MW的9kHz步进可以在菜单里改成10kHz，见CurrentStep()
const BandInfo Bands[NUM_BANDS] =
{
	[BAND_LW] = {  144,   288,  20, 2, { 1,  9             },  1 },
	[BAND_MW] = {  522,  1710, 100, 3, { 1,  9, 100        },  9 },
	[BAND_SW] = { 1711, 27000, 400, 4, { 1,  5, 100, 1000  },  5 },
	[BAND_FM] = { 6500, 10800, 200, 2, { 1, 10             }, 10 },
	//108-210MHz，步进为25kHz、8.33kHz、100kHz、1MHz，见air.h
	[BAND_AIR] = { 21600, 56600,  50, 4, { 5,  1, 20, 200   },  5 },
};
