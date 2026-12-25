#include "settings.h"
#include "at24cxx.h"
#include "string.h"

/*
	EEPROM布局：
	block 0  0x00-0x26  设置
	         0x40-0x49  波段、前4个波段的频率、音量
	         0x4A-0x4B  航空波段频率
	         0x50-0x57  航空波段设置
	         0x80-0xA8  LW存台
	block 1  0x00-0x7F  MW存台
	         0x80-0xE4  航空波段存台
	block 2-3           SW、FM存台
	其余位置在SW存台较多时使用，见channels.c
	多字节数据高位在前
*/
#define SETTINGS_ADDR	0x00
#define SETTINGS_SIZE	39
#define SETTINGS_INDEX	0x56	//标志设置有效
#define STATE_ADDR	0x40
#define STATE_SIZE	12
#define AIR_ADDR	0x50
#define AIR_SIZE	8
#define AIR_INDEX	0xA1

Settings gSettings =
{
	.backlight = 0,
	.backlightBase = 15,
	.backlightTime = 0,
	.contrast = 0x7F,
	.lcdBias = 3,
	.lcdFps = 0,
	.lcdInvert = false,
	
	.bass = false,
	.stereoMode = 1,
	.channelEqualizer = true,
	.mphSuppression = true,
	.deemphasis = 1,
	.audioSource = 0,
	.audioGain = -1,
	
	.seekMode = SEEK_SLOW,
	.seekLevel = 25,
	.scanMin = 8700,
	.scanMax = 10800,
	.levelOffset = 0,
	
	.profile =
	{
		[TEF_AM_NOISE_BLANKER] = 3,
		[TEF_FM_NOISE_BLANKER] = 2,
		[TEF_AM_SOFTMUTE] = 2,
		[TEF_FM_SOFTMUTE] = 1,
		[TEF_AM_HIGHCUT] = 2,
		[TEF_FM_HIGHCUT] = 2,
		[TEF_FM_STEREO] = 2,
		[TEF_FM_STEREO_HIBLEND] = 2,
	},
	
	.lsiFreq = 40000,
	.tunerId = 14,
	.tunerHw = 1,
	.tunerSw = 2,
	.sleepTime = 60*60,
	
	.airSquelch = 15,
	.airScanMemory = false,
	.airResume = 3,
	.airScanMin = 118*200,	//低于118MHz的是导航台，载波一直存在
	.airScanMax = 137*200,
};

/****************************************************************/

static void Put16(uint8_t *data, uint16_t value)
{
	data[0] = (uint8_t)(value >> 8);
	data[1] = (uint8_t)value;
}

static uint16_t Get16(const uint8_t *data)
{
	return ((uint16_t)data[0] << 8) | data[1];
}

static uint8_t savedAir[AIR_SIZE];	//EEPROM中当前保存的值

static void PackAir(uint8_t *data)
{
	data[0] = AIR_INDEX;
	data[1] = gSettings.airSquelch;
	data[2] = gSettings.airScanMemory;
	data[3] = gSettings.airResume;
	Put16(&data[4], gSettings.airScanMin);
	Put16(&data[6], gSettings.airScanMax);
}

void Settings_SaveAir(void)
{
	uint8_t data[AIR_SIZE];
	PackAir(data);
	if(memcmp(data, savedAir, AIR_SIZE) == 0)
		return;
	eeprom_write(0, AIR_ADDR, data, AIR_SIZE);
	memcpy(savedAir, data, AIR_SIZE);
}

//内容无效时保持默认值，等用户修改后才写入
static void LoadAir(void)
{
	Settings *s = &gSettings;
	const BandInfo *band = &Bands[BAND_AIR];
	uint8_t data[AIR_SIZE];
	
	eeprom_read(0, AIR_ADDR, data, AIR_SIZE);
	uint16_t min = Get16(&data[4]), max = Get16(&data[6]);
	if(data[0] == AIR_INDEX && data[1] <= AIR_SQUELCH_MAX && data[3] <= AIR_RESUME_MAX
		&& min >= band->min && min < max && max <= band->max)
	{
		s->airSquelch = data[1];
		s->airScanMemory = (data[2] != 0);
		s->airResume = data[3];
		s->airScanMin = min;
		s->airScanMax = max;
	}
	PackAir(savedAir);
}

void Settings_Save(void)
{
	const Settings *s = &gSettings;
	uint8_t data[SETTINGS_SIZE];
	
	data[0]  = SETTINGS_INDEX;
	data[1]  = s->backlight;
	Put16(&data[2], s->backlightBase);
	Put16(&data[4], s->backlightTime);
	data[6]  = s->contrast;
	data[7]  = s->lcdBias;
	data[8]  = s->lcdFps;
	data[9]  = s->lcdInvert;
	data[10] = s->bass;
	data[11] = s->stereoMode;
	data[12] = s->channelEqualizer;
	data[13] = s->mphSuppression;
	data[14] = s->deemphasis;
	data[15] = s->audioSource;
	data[16] = (uint8_t)s->audioGain;
	data[17] = s->seekMode;
	data[18] = s->seekLevel;
	Put16(&data[19], s->scanMin);
	Put16(&data[21], s->scanMax);
	data[23] = (uint8_t)s->levelOffset;
	Put16(&data[24], s->lsiFreq);
	for(uint8_t i = 0; i < TEF_PROFILE_NUM; i++)
		data[26 + i] = s->profile[i];
	data[34] = s->tunerId;
	data[35] = s->tunerHw;
	data[36] = s->tunerSw;
	Put16(&data[37], s->sleepTime);
	
	eeprom_write(0, SETTINGS_ADDR, data, SETTINGS_SIZE);
	Settings_SaveAir();
}

bool Settings_Load(void)
{
	Settings *s = &gSettings;
	uint8_t data[SETTINGS_SIZE];
	
	LoadAir();
	eeprom_read(0, SETTINGS_ADDR, data, SETTINGS_SIZE);
	if(data[0] != SETTINGS_INDEX)
		return false;
	
	s->backlight = data[1];
	s->backlightBase = Get16(&data[2]);
	s->backlightTime = Get16(&data[4]);
	s->contrast = data[6];
	s->lcdBias = data[7];
	s->lcdFps = data[8];
	s->lcdInvert = data[9];
	s->bass = data[10];
	s->stereoMode = data[11];
	s->channelEqualizer = data[12];
	s->mphSuppression = data[13];
	s->deemphasis = data[14];
	s->audioSource = data[15];
	s->audioGain = (int8_t)data[16];
	s->seekMode = data[17];
	s->seekLevel = data[18];
	s->scanMin = Get16(&data[19]);
	s->scanMax = Get16(&data[21]);
	s->levelOffset = (int8_t)data[23];
	s->lsiFreq = Get16(&data[24]);
	for(uint8_t i = 0; i < TEF_PROFILE_NUM; i++)
		s->profile[i] = data[26 + i];
	s->tunerId = data[34];
	s->tunerHw = data[35];
	s->tunerSw = data[36];
	s->sleepTime = Get16(&data[37]);
	return true;
}

/****************************************************************/

//EEPROM中当前保存的值
static uint8_t savedBand;
static uint16_t savedFreq[NUM_BANDS];
static uint8_t savedVolume;

//各波段频率相对STATE_ADDR的位置。音量在第9字节，后来增加的航空波段排在它后面
static uint8_t FreqOffset(uint8_t band)
{
	return (band == BAND_AIR) ? 10 : 1 + 2*band;
}

//超出范围的值不采用，保留传入的默认值
void State_Load(uint8_t *band, uint16_t *freq, uint8_t *volume)
{
	uint8_t data[STATE_SIZE];
	eeprom_read(0, STATE_ADDR, data, STATE_SIZE);
	
	if(data[0] < NUM_BANDS)
		*band = data[0];
	for(uint8_t i = 0; i < NUM_BANDS; i++)
	{
		uint16_t value = Get16(&data[FreqOffset(i)]);
		if(value >= Bands[i].min && value <= Bands[i].max)
			freq[i] = value;
		savedFreq[i] = freq[i];
	}
	savedBand = *band;
	if(data[9] <= VOLUME_MAX)
	{
		*volume = data[9];
		savedVolume = data[9];
	}
}

void State_Save(uint8_t band, const uint16_t *freq, uint8_t volume)
{
	uint8_t data[2];
	if(savedBand != band)
	{
		eeprom_write(0, STATE_ADDR, &band, 1);
		savedBand = band;
	}
	for(uint8_t i = 0; i < NUM_BANDS; i++)
	{
		if(savedFreq[i] != freq[i])
		{
			Put16(data, freq[i]);
			eeprom_write(0, STATE_ADDR + FreqOffset(i), data, 2);
			savedFreq[i] = freq[i];
		}
	}
	if(savedVolume != volume)
	{
		eeprom_write(0, STATE_ADDR + 9, &volume, 1);
		savedVolume = volume;
	}
}
