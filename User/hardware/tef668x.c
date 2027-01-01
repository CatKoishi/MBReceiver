#include "tef668x.h"
#include "tef668x_patch.h"
#include "tef668x_ext.h"
#include "tuner_bus.h"
#include "systick.h"
#include "stdarg.h"
#include "math.h"

#define WriteMemory	TunerBus_WriteMemory
#define ReadMemory	TunerBus_ReadMemory

typedef struct
{
	uint8_t mdl;
	uint8_t cmd;
	uint8_t len;
	int16_t arg[4];
} TEF_Cmd;

/****************************************************************/

/**
 * @brief  发指令
 * @param  mdl 模块
 * @param  cmd 指令
 * @param  len 参数个数，最多7个
 * @param  arg 参数
 */
static void SendCmd(uint8_t mdl, uint8_t cmd, uint8_t len, const int16_t *arg)
{
	uint8_t buf[17] = { mdl, cmd, 0x01 };
	for(uint8_t i = 0; i < len; i++)
	{
		buf[2*i + 3] = (uint8_t)((uint16_t)arg[i] >> 8);
		buf[2*i + 4] = (uint8_t)arg[i];
	}
	TunerBus_Write(TUNER_ADDRESS, buf, 2*len + 3);
}

static void Set_Cmd(uint8_t mdl, uint8_t cmd, int len, ...)
{
	int16_t arg[7] = {0};
	va_list vArgs;
	va_start(vArgs, len);
	for(uint8_t i = 0; i < len; i++)
		arg[i] = (int16_t)va_arg(vArgs, int);
	va_end(vArgs);
	SendCmd(mdl, cmd, len, arg);
}

/**
 * @brief  收信息
 * @param  receive 接收信息数组
 * @param  len 信息长度，最多8个
 */
static void Get_Cmd(uint8_t mdl, uint8_t cmd, uint16_t *receive, uint8_t len)
{
	uint8_t tx[3] = { mdl, cmd, 0x01 };
	uint8_t rx[16] = {0};
	
	TunerBus_Get(tx, sizeof(tx), rx, 2*len);
	
	for(uint8_t i = 0; i < len; i++)
		receive[i] = ((uint16_t)rx[2*i] << 8) | rx[2*i + 1];
}

/**
 * @brief  发送DSP软件数据。每段以长度开头，最高位为1表示延时，0表示结束
 */
static void WriteData(const uint8_t *data)
{
	uint8_t len;
	while((len = *data++) != 0)
	{
		if(len & 0x80)
			delay_ms(*data++);
		else
		{
			TunerBus_Write(TUNER_ADDRESS, data, len);
			data += len;
		}
	}
}

/****************************************************************/

void TEF_Boot(void)
{
	WriteData(DSP_INIT);
}

static void ResetState(TEF_Patch patch);

static void LoadStock(uint8_t hwMajor, uint8_t swMajor)
{
	if(hwMajor == 2 && swMajor == 5)
		WriteData(DSP_INIT_V205);
	else
		WriteData(DSP_INIT_V102);
	WriteData(DSP_CONFIG);
}

/****************************扩展补丁****************************/

#define COUNT(table)	(sizeof(table)/sizeof(table[0]))

//补丁按24字节一段发送，是6和2的倍数，不会拆开一个字
#define PATCH_BLOCK	24

typedef struct
{
	const TEF_PatchWord *patch;
	const TEF_LutWord *lut;
	const TEF_MemoryWord *run;	//启动之后写入
	uint8_t patchNum, lutNum, runNum;
} ExtPatch;
#define EXT_PATCH(name, chip)	{ name##_PATCH_##chip, name##_LUT_##chip, name##_RUN_##chip, \
	COUNT(name##_PATCH_##chip), COUNT(name##_LUT_##chip), COUNT(name##_RUN_##chip) }

//两种芯片的补丁不同，其内存地址也不同
typedef struct
{
	const uint8_t *init;		//原厂补丁
	ExtPatch ext[TEF_PATCH_NUM];
	const TEF_MemoryWord *boot;	//启动之前写入
	uint16_t patchSize;
	uint8_t bootNum;
	uint8_t unlock[2][4];		//开放内存读写等命令
	
	//调谐
	uint16_t fine;			//VHF频率中不足10kHz的部分，单位100Hz
	uint16_t agcSpeed;		//AM调谐期间电平控制的速度
	uint16_t fadeSpeed;		//调谐前后静音的渐变速度
	uint16_t fadeGain;		//当前的渐变系数，0x7FFF为声音全开
	uint16_t fmWait, fmWaitValue;	//FM调谐后恢复声音之前的等待
	
	//解调
	uint16_t table;			//补丁入口表，运行中可以改写
	uint8_t entryAM, entryNFM, entryGain, entryHalf;	//各功能在入口表中的位置
	uint16_t off, detector, gain, half;	//入口的取值
	uint16_t shift;			//每个采样旋转的相位，SSB和SAM用它把频率移回来
	uint16_t gainState;		//SSB增益控制的状态，共5个字：峰值、系数、保持时间、最低电平及其移位
	uint16_t gainHold;		//峰值保持的时间，只有V205的补丁使用
	uint16_t tone;			//单音滤波的结果，实部和虚部。前一个字为每个采样旋转的相位，再前一个字为相位
	uint16_t toneOn;		//为1时输出单音滤波后的声音
	uint16_t sam;			//为1时相位跟随载波
	uint16_t oscillator;		//为1时采样率为42187Hz，否则为40625Hz
	uint16_t phase, level, levelShift;	//解调器的相位、平均电平及其移位
	
	//滤波器系数
	uint16_t amTaps, amWidth;	//4组AM滤波器，每组16个系数；芯片报告的带宽
	uint16_t fmTaps;		//19组FM滤波器，每组1个字的开头加28个系数
	uint16_t fmAsked, fmChoice;	//要求和正在使用的FM滤波器
} ExtChip;

static const ExtChip ChipV102 =
{
	.init = DSP_INIT_V102,
	.ext = { [TEF_PATCH_BASE] = EXT_PATCH(BASE, V102), [TEF_PATCH_HF] = EXT_PATCH(HF, V102), [TEF_PATCH_AIR] = EXT_PATCH(AIR, V102) },
	.boot = AIR_BOOT_V102, .bootNum = COUNT(AIR_BOOT_V102), .patchSize = AIR_PATCH_SIZE_V102,
	.unlock = { { 0x78, 0xE7, 0x88, 0x73 }, { 0x8B, 0x9D, 0xF1, 0xCE } },
	.fine = 0x07FA, .agcSpeed = 0x0506, .fadeSpeed = 0x0750, .fadeGain = 0x0754, .fmWait = 0x0C19, .fmWaitValue = 2,
	.table = 0x0EA0, .entryAM = 29, .entryNFM = 36, .entryGain = 33, .entryHalf = 61,
	.off = 0x3FFF, .detector = 0x421D, .gain = 0x421B, .half = 0x668E,
	.shift = 0x07F9, .gainState = 0x07F0, .tone = 0x07FE, .toneOn = 0x0802, .sam = 0x0803,
	.oscillator = 0x0CDC, .phase = 0x04F6, .level = 0x050D, .levelShift = 0x051F,
	.amTaps = 0x10DF, .amWidth = 0x1123, .fmTaps = 0x114C, .fmAsked = 0x0B3B, .fmChoice = 0x0B4D,
};

static const ExtChip ChipV205 =
{
	.init = DSP_INIT_V205,
	.ext = { [TEF_PATCH_BASE] = EXT_PATCH(BASE, V205), [TEF_PATCH_HF] = EXT_PATCH(HF, V205), [TEF_PATCH_AIR] = EXT_PATCH(AIR, V205) },
	.boot = AIR_BOOT_V205, .bootNum = COUNT(AIR_BOOT_V205), .patchSize = AIR_PATCH_SIZE_V205,
	.unlock = { { 0x57, 0xB2, 0x2B, 0xD9 }, { 0x36, 0xC9, 0xAF, 0x64 } },
	.fine = 0x17BA, .agcSpeed = 0x051F, .fadeSpeed = 0x189E, .fadeGain = 0x18A0, .fmWait = 0x1C9E, .fmWaitValue = 0x63FC,
	.table = 0x0EA0, .entryAM = 47, .entryNFM = 48, .entryGain = 46, .entryHalf = 27,
	.off = 0xDFFF, .detector = 0x824D, .gain = 0x824B, .half = 0xB083,
	.shift = 0x17B9, .gainState = 0x17BC, .gainHold = 0x17C5, .tone = 0x17C3, .toneOn = 0x17C6, .sam = 0x17C7,
	.oscillator = 0x0D75, .phase = 0x050F, .level = 0x0526, .levelShift = 0x0538,
	.amTaps = 0x1127, .amWidth = 0x116B, .fmTaps = 0x1209, .fmAsked = 0x0BAF, .fmChoice = 0x0BC2,
};

static const ExtChip *chip = &ChipV102;
static TEF_Patch loaded = TEF_PATCH_STD;	//芯片正在运行的补丁

static void WriteMemoryTable(const TEF_MemoryWord *word, uint8_t num)
{
	for(; num > 0; num--, word++)
		WriteMemory(word->address, word->value);
}

static void Unlock(const uint8_t *code)
{
	uint8_t buf[7] = { TEF_APPL, 2, 0x01, code[0], code[1], code[2], code[3] };
	TunerBus_Write(TUNER_ADDRESS, buf, sizeof(buf));
}

//从原厂初始化数据中逐字节取出补丁内容，即0x1B开头的各段
typedef struct
{
	const uint8_t *next;	//下一段
	const uint8_t *data;
	uint8_t left;		//当前段剩余字节数
} PatchReader;

//跳到下一段数据。遇到其余命令时停在该命令上并返回false
static bool NextSegment(PatchReader *reader)
{
	const uint8_t *seg = reader->next;
	if(seg[0] == 0 || (seg[0] & 0x80) != 0 || seg[1] != 0x1B)
		return false;
	reader->data = seg + 2;
	reader->left = seg[0] - 1;
	reader->next = seg + 1 + seg[0];
	return true;
}

//跳过命令和延时，到达下一组数据
static void SkipCommands(PatchReader *reader)
{
	const uint8_t *seg = reader->next;
	while((seg[0] & 0x80) != 0 || seg[1] != 0x1B)
		seg += (seg[0] & 0x80) ? 2 : seg[0] + 1;
	reader->next = seg;
	reader->left = 0;
}

static uint8_t NextByte(PatchReader *reader)
{
	if(reader->left == 0 && !NextSegment(reader))
		return 0;
	reader->left--;
	return *reader->data++;
}

//进入补丁写入状态。mode 0x74为补丁，0x75为查找表
static void SelectPatch(uint8_t mode)
{
	uint8_t buf[3] = { 0x1C, 0x00, 0x00 };
	TunerBus_Write(TUNER_ADDRESS, buf, sizeof(buf));
	if(mode == 0)
		return;
	buf[2] = mode;
	TunerBus_Write(TUNER_ADDRESS, buf, sizeof(buf));
}

//发送原厂数据，途中替换words中的内容
static void WritePatched(PatchReader *reader, uint16_t size, const TEF_PatchWord *words, uint8_t num)
{
	uint8_t buf[PATCH_BLOCK + 1] = { 0x1B };
	SkipCommands(reader);
	for(uint16_t pos = 0; pos < size; pos += PATCH_BLOCK)
	{
		uint8_t len = (size - pos > PATCH_BLOCK) ? PATCH_BLOCK : size - pos;
		for(uint8_t i = 0; i < len; i++)
			buf[1 + i] = NextByte(reader);
		for(; num > 0 && words->index * 6 < pos + len; num--, words++)
		{
			for(uint8_t i = 0; i < 6; i++)
				buf[1 + words->index * 6 - pos + i] = words->data[i];
		}
		TunerBus_Write(TUNER_ADDRESS, buf, len + 1);
	}
}

static void WriteLut(PatchReader *reader, const TEF_LutWord *words, uint8_t num)
{
	uint8_t buf[PATCH_BLOCK + 1] = { 0x1B };
	SkipCommands(reader);
	for(uint8_t pos = 0; pos < AIR_LUT_SIZE; pos += PATCH_BLOCK)
	{
		uint8_t len = (AIR_LUT_SIZE - pos > PATCH_BLOCK) ? PATCH_BLOCK : AIR_LUT_SIZE - pos;
		for(uint8_t i = 0; i < len; i++)
			buf[1 + i] = NextByte(reader);
		for(; num > 0 && words->index * 2 < pos + len; num--, words++)
		{
			buf[1 + words->index * 2 - pos] = words->value >> 8;
			buf[2 + words->index * 2 - pos] = (uint8_t)words->value;
		}
		TunerBus_Write(TUNER_ADDRESS, buf, len + 1);
	}
}

bool TEF_ExtSupported(uint8_t hwMajor, uint8_t swMajor)
{
	return (hwMajor == 1 && swMajor == 2) || (hwMajor == 2 && swMajor == 5);
}

static void LoadExt(TEF_Patch patch, uint8_t hwMajor, uint8_t swMajor)
{
	static const uint8_t reset[] = { 0x05, 0x1E, 0x5A, 0x01, 0x5A, 0x5A, INIT_FLAG_TIMER, 100, 0 };
	static const uint8_t start[] = { 0x03, 0x14, 0x00, 0x01, INIT_FLAG_TIMER, 50, 0 };
	static const uint8_t activate[] =
	{
		0x09, 0x40, 0x04, 0x01, 0x00, 0x8C, 0xA0, 0x00, 0x00, 0x00,	//9.216MHz晶振，与原厂初始化数据一致
		0x05, 0x40, 0x05, 0x01, 0x00, 0x01,
		INIT_FLAG_TIMER, 100,
		0
	};
	chip = (hwMajor == 2 && swMajor == 5) ? &ChipV205 : &ChipV102;
	const ExtPatch *ext = &chip->ext[patch];
	PatchReader reader = { chip->init, 0, 0 };
	
	WriteData(reset);
	SelectPatch(0x74);
	WritePatched(&reader, chip->patchSize, ext->patch, ext->patchNum);
	SelectPatch(0x75);
	WriteLut(&reader, ext->lut, ext->lutNum);
	SelectPatch(0);
	WriteData(start);
	
	//内存读写命令只能在启动之后、设置时钟之前开放
	Unlock(chip->unlock[0]);
	if(chip == &ChipV102)	//V102要求内存写入先于其他命令
	{
		delay_ms(5);
		WriteMemoryTable(chip->boot, chip->bootNum);
		if(patch == TEF_PATCH_BASE)
			WriteMemoryTable(BASE_BOOT_V102, COUNT(BASE_BOOT_V102));
		Unlock(chip->unlock[0]);
	}
	Unlock(chip->unlock[1]);
	delay_ms(5);
	if(chip != &ChipV102)
		WriteMemoryTable(chip->boot, chip->bootNum);
	WriteData(activate);
	
	if(patch == TEF_PATCH_BASE)	//测量频偏的部分要在FM调谐之后启动
	{
		Set_Cmd(TEF_FM, 1, 2, Preset, 10000);
		delay_ms(30);
	}
	WriteMemoryTable(ext->run, ext->runNum);
	WriteData(DSP_CONFIG);
}

void TEF_LoadPatch(TEF_Patch patch, uint8_t hwMajor, uint8_t swMajor)
{
	TunerBus_StopSampling();	//启动完成之前不能读写内存
	TunerBus_CancelRequest();
	if(patch == TEF_PATCH_STD)
		LoadStock(hwMajor, swMajor);
	else
		LoadExt(patch, hwMajor, swMajor);
	ResetState(patch);
}

TEF_Patch TEF_LoadedPatch(void)
{
	return loaded;
}

/****************************解调方式****************************/

static TEF_Demod demod = TEF_DEMOD_AM;
static int32_t stationTuned;	//TEF_TuneFine()最近一次调谐的频率 Hz，0表示需要重新调谐
static TEF_Demod monitored;	//正在进行的后台测量属于哪种解调方式
static bool mirrored;		//解调器看到的频谱是反的
static bool lowerSide;		//使用下边带
static uint16_t cwPitch = 700;
static uint16_t rttyShift = 170;
static uint16_t toneStep;	//已经写入芯片的单音滤波中心，0表示还没有写入
#define TEXT_TONE	1000	//RTTY和PSK的音调 Hz
static uint8_t amSet[2];	//前两组AM滤波器当前的带宽，单位100Hz
static uint8_t amSetLast;
static uint8_t fmSet[2];	//第17、18组FM滤波器当前的带宽 kHz，0表示没有写过
static uint8_t fmSetLast;
static bool fmNarrow;		//正在使用上面的FM滤波器

//加载补丁之后，芯片的各项内容恢复默认
static void ResetState(TEF_Patch patch)
{
	loaded = patch;
	demod = TEF_DEMOD_AM;
	stationTuned = 0;
	toneStep = 0;
	amSet[0] = 30, amSet[1] = 40;
	amSetLast = 0;
	fmSet[0] = fmSet[1] = 0;
	fmSetLast = 0;
	fmNarrow = false;
}

static bool HasDemod(void)
{
	return loaded == TEF_PATCH_HF || loaded == TEF_PATCH_AIR;
}

static bool UsesShift(TEF_Demod mode)	//解调时需要移频
{
	return mode != TEF_DEMOD_AM && mode != TEF_DEMOD_NFM;
}

static void WriteEntry(uint8_t entry, uint16_t value)
{
	WriteMemory(chip->table + entry, value);
}

bool TEF_SetDemod(TEF_Demod mode)
{
	if(mode == demod || !HasDemod())
		return false;
	bool shift = UsesShift(mode);
	if(shift)	//增益控制从0开始，否则最初几秒声音很大
	{
		for(uint8_t i = 0; i < 4; i++)
			WriteMemory(chip->gainState + i, 0);
	}
	if(shift != UsesShift(demod) || mode == TEF_DEMOD_NFM || demod == TEF_DEMOD_NFM)
	{
		//先恢复原来的AM，再打开需要的部分
		WriteEntry(chip->entryAM, chip->off);
		WriteEntry(chip->entryNFM, mode == TEF_DEMOD_NFM ? chip->detector : chip->off);
		WriteEntry(chip->entryGain, shift ? chip->gain : chip->off);
		WriteEntry(chip->entryAM, shift ? chip->detector : chip->off);
		if(loaded == TEF_PATCH_HF)
			WriteEntry(chip->entryHalf, shift ? chip->half : chip->off);
	}
	WriteMemory(chip->sam, mode == TEF_DEMOD_SAM);
	WriteMemory(chip->toneOn, 0);
	if(mode == TEF_DEMOD_SAM)	//单音滤波停在载波上，用来测量剩余的频差
	{
		WriteMemory(chip->tone - 1, 0);
		WriteMemory(chip->tone - 2, 0);
	}
	demod = mode;
	stationTuned = 0;
	toneStep = 0;
	return true;
}

void TEF_SetCWPitch(uint16_t hz)
{
	cwPitch = hz;
}

void TEF_SetRTTYShift(uint16_t hz)
{
	rttyShift = hz;
}

bool TEF_HasTone(void)
{
	return HasDemod() && (demod == TEF_DEMOD_CW || demod == TEF_DEMOD_RTTY || demod == TEF_DEMOD_PSK);
}

uint16_t TEF_SignalTone(void)
{
	return (demod == TEF_DEMOD_CW) ? cwPitch : (demod == TEF_DEMOD_RTTY) ? TEXT_TONE + rttyShift / 2 : TEXT_TONE;
}

uint16_t TEF_ToneCenter(void)
{
	return (demod == TEF_DEMOD_CW) ? cwPitch : TEXT_TONE;
}

bool TEF_ToneMirrored(void)
{
	return mirrored != lowerSide;
}

//采样率跟随芯片的振荡器，换台后可能改变
static void SetToneCenter(uint16_t hz)
{
	int32_t step = hz * 65536L / (ReadMemory(chip->oscillator) == 1 ? 42187 : 40625);
	if(TEF_ToneMirrored())
		step = -step;
	if(toneStep == (uint16_t)step)
		return;
	toneStep = (uint16_t)step;
	WriteMemory(chip->tone - 1, toneStep);
}

void TEF_UpdateTone(void)
{
	SetToneCenter(TEF_ToneCenter());
}

void TEF_StartTone(uint16_t center, uint16_t period)
{
	SetToneCenter(center);
	TunerBus_StartSampling(chip->tone, period);
}

void TEF_SetToneFilter(bool on)
{
	if(on)
		TEF_UpdateTone();
	WriteMemory(chip->toneOn, on);
}

void TEF_SetGainHold(bool fast)
{
	if(chip->gainHold != 0)
		WriteMemory(chip->gainHold, fast ? 2000 : 24000);	//50ms或0.6s
}

bool TEF_HasGainHold(uint8_t hwMajor)
{
	return hwMajor == 2;
}

//声音已经打开时，让渐变向全开的方向进行，调谐就没有静音。刚加载补丁时声音是关闭的，必须正常渐变
static void ShortenFade(void)
{
	WriteMemory(chip->fadeSpeed, ReadMemory(chip->fadeGain) == 0x7FFF ? (uint16_t)-807 : 807);
}

//补丁缩短了AM调谐的等待时间，需要同时加快电平控制和渐变
static void TuneAM(TEF_TuneMode mode, uint16_t freq)
{
	WriteMemory(chip->agcSpeed, 3000);
	if(loaded == TEF_PATCH_AIR && !UsesShift(demod))
		WriteMemory(chip->fadeSpeed, 807);
	else
		ShortenFade();
	Set_Cmd(TEF_AM, 1, 2, mode, freq);
}

void TEF_TuneAir(uint32_t freq)
{
	stationTuned = 0;
	WriteMemory(chip->fine, freq % 100);
	TuneAM(Preset, freq / 100);
}

#define RF_SPLIT	2300000	//低于此频率的频谱不反转
#define SHIFT_RATE	40612	//采样率

//SSB把芯片调到台的一侧2到3kHz处，另一个边带落在3kHz的滤波器之外，解调时再移回来
bool TEF_TuneFine(int32_t station)
{
	bool air = (loaded == TEF_PATCH_AIR);
	int32_t half = air ? 0 : 500;	//HF补丁实际调高0.5kHz
	int32_t tuned;
	
	if(TEF_HasTone())	//当作USB收听，使载波变成单音
		station -= TEF_SignalTone();
	lowerSide = (demod == TEF_DEMOD_LSB);
	if(demod == TEF_DEMOD_SAM)
		tuned = (station - half + 500) / 1000 * 1000;
	else if(lowerSide)
		tuned = (station - 3000 - half + 999) / 1000 * 1000;
	else
		tuned = (station + 3000 - half) / 1000 * 1000;
	
	int32_t shift = tuned + half - station;
	bool side = TEF_ToneMirrored();
	mirrored = air || tuned >= RF_SPLIT;
	if(TEF_HasTone() && (toneStep == 0 || side != TEF_ToneMirrored()))
		TEF_UpdateTone();
	if(mirrored)
		shift = -shift;
	shift = shift * 65536 / SHIFT_RATE;
	
	bool retune = (tuned != stationTuned);
	if(retune && air)
		WriteMemory(chip->fine, tuned % 10000 / 100);
	WriteMemory(chip->shift, (uint16_t)shift);
	if(retune)
		TuneAM(Preset, air ? tuned / 10000 : tuned / 1000);
	stationTuned = tuned;
	return retune;
}

//后台测量的内容依次为：解调器的相位、平均电平及其移位、单音滤波的结果读两次、移频。后两项只用于SAM
void TEF_RequestMonitor(void)
{
	uint16_t address[TUNER_REQUEST_MAX];
	uint8_t num = 0;
	for(; num < TEF_PHASE_READS; num++)
		address[num] = chip->phase;
	if(UsesShift(demod))
	{
		address[num++] = chip->level;
		address[num++] = chip->levelShift;
	}
	if(demod == TEF_DEMOD_SAM)
	{
		for(uint8_t i = 0; i < 4; i++)
			address[num++] = chip->tone + i % 2;
	}
	monitored = demod;
	TunerBus_Request(address, num);
}

void TEF_CancelMonitor(void)
{
	TunerBus_CancelRequest();
}

static void FollowCarrier(const TunerReply *reply);

bool TEF_TakeMonitor(TEF_Monitor *monitor)
{
	const TunerReply *reply = TunerBus_TakeReply();
	if(reply == 0 || monitored != demod)
		return false;
	for(uint8_t i = 0; i < TEF_PHASE_READS; i++)
	{
		monitor->phase[i] = reply->value[i];
		monitor->time[i] = reply->time[i];
	}
	monitor->level = -1;
	if(UsesShift(demod))
	{
		uint16_t shift = reply->value[TEF_PHASE_READS + 1];
		if(shift <= 15)
			monitor->level = (float)reply->value[TEF_PHASE_READS] / (1 << shift);
	}
	if(demod == TEF_DEMOD_SAM)
		FollowCarrier(reply);
	return true;
}

void TEF_SetNoiseFloor(float level)
{
	uint8_t shift = 12;
	while(shift > 0 && level * (1 << shift) > 16383)
		shift--;
	level *= (1 << shift);
	WriteMemory(chip->gainState + 4, shift);
	WriteMemory(chip->gainState + 3, (level > 16383) ? 16383 : (uint16_t)level);
}

/*
	补丁里的相位跟随只能修正40Hz以内的频差，更大的由这里修正。单音滤波停在载波上时，
	它的角度就是剩余的相位差：差得多时角度会转动，由相隔很短的两次读数得到频差；
	差得少时角度不动，慢慢移动频率直到角度为0。移频的1.614个单位为1Hz
*/
static void FollowCarrier(const TunerReply *reply)
{
	const float pi = 3.14159265f;
	const uint16_t *tone = &reply->value[TEF_PHASE_READS + 2];
	const uint32_t *time = &reply->time[TEF_PHASE_READS + 2];
	float re1 = (int16_t)tone[0], im1 = (int16_t)tone[1], re2 = (int16_t)tone[2], im2 = (int16_t)tone[3];
	float period = (time[2] - time[0]) * 1e-6f;	//s
	if(re2*re2 + im2*im2 < 500.0f*500.0f || period <= 0)	//没有载波
		return;
	
	float angle = atan2f(im2, re2);
	float turn = angle - atan2f(im1, re1);
	if(turn > pi)
		turn -= 2*pi;
	else if(turn < -pi)
		turn += 2*pi;
	float hz = turn / (2*pi) / period;
	float trim = (hz > 15 || hz < -15) ? -hz * 1.614f * 0.7f : -angle * 25;
	if(trim > 400)
		trim = 400;
	else if(trim < -400)
		trim = -400;
	int16_t step = (int16_t)(trim < 0 ? trim - 0.5f : trim + 0.5f);
	if(step != 0)
		WriteMemory(chip->shift, ReadMemory(chip->shift) + step);
}

/****************************************************************/

void TEF_Shutdown(void)
{
	WriteData(DSP_SHUTDOWN);
}

void TEF_GetVersion(TEF_Version *ver)
{
	uint16_t data[3];
	Get_Cmd(TEF_APPL, 130, data, 3);
	ver->id = ((data[0] >> 8) == 9) ? (uint8_t)data[0] : 0;
	ver->hwMajor = (uint8_t)(data[1] >> 8);
	ver->hwMinor = (uint8_t)data[1];
	ver->swMajor = (uint8_t)(data[2] >> 8);
	ver->swMinor = (uint8_t)data[2];
}

/****************************************************************/

/**
 * @brief  调频，有短暂静音FM:32ms,AM:60ms
 * @param  freq FM[6500-10800] -> [65.00MHz-108.00MHz]
 *              AM{ LW[144-288]; MW[522-1710]; SW[1711-27000]; }KHz
 */
void TEF_Tune(bool am, TEF_TuneMode mode, uint16_t freq)
{
	stationTuned = 0;
	if(loaded == TEF_PATCH_STD)
		Set_Cmd(am ? TEF_AM : TEF_FM, 1, 2, mode, freq);
	else if(am)
		TuneAM(mode, freq);
	else
	{
		WriteMemory(chip->fmWait, chip->fmWaitValue);	//静音从40ms缩短到约3ms
		if(mode == AF_Update || mode == Check)	//只是短暂离开当前的台，需要静音
			WriteMemory(chip->fadeSpeed, 807);
		else
			ShortenFade();
		Set_Cmd(TEF_FM, 1, 2, mode, freq);
	}
}

/**
 * @brief  写入窄带滤波器并选用。芯片自己只会选用第0到15组，第17、18组空闲，轮流使用，不改动正在使用的一组
 */
static void SetFMNarrow(const TEF_FmFilter *filter)
{
	uint8_t set = (fmSet[0] == filter->width) ? 0 : (fmSet[1] == filter->width) ? 1 : 2;
	if(set == 2)
	{
		set = !fmSetLast;
		uint16_t address = chip->fmTaps + 30 * (17 + set);
		WriteMemory(address, 0);
		for(uint8_t i = 0; i < FM_NARROW_TAPS; i++)
			WriteMemory(address + 1 + i, filter->taps[i]);
		fmSet[set] = filter->width;
	}
	fmSetLast = set;
	if(!fmNarrow)	//收到命令后，芯片稍后会自己选择一次
	{
		Set_Cmd(TEF_FM, 10, 4, 0, 560, 1000, 1000);
		delay_ms(10);
	}
	for(uint8_t i = 0; i < 3; i++)
	{
		WriteMemory(chip->fmAsked, 17 + set);	//换台时芯片按这里重新选择
		WriteMemory(chip->fmChoice, 17 + set);
		delay_ms(3);
		if(ReadMemory(chip->fmChoice) == 17 + set)
			break;
	}
	fmNarrow = true;
}

void TEF_SetFMFilter(uint16_t width)
{
	if(loaded == TEF_PATCH_BASE)
	{
		for(uint8_t i = 0; i < COUNT(FM_FILTERS); i++)
		{
			if(FM_FILTERS[i].width == width)
			{
				SetFMNarrow(&FM_FILTERS[i]);
				return;
			}
		}
	}
	fmNarrow = false;
	if(width == 0)
		Set_Cmd(TEF_FM, 10, 4, 1, 2360, 1000, 1000);	//自动带宽
	else
		Set_Cmd(TEF_FM, 10, 4, 0, 10*(width < 56 ? 56 : width), 1000, 1000);
}

//芯片有3、4、6、8kHz共4组滤波器。其他带宽写入前两组中没有使用的一组，再按3kHz或4kHz选用
void TEF_SetAMFilter(uint8_t width)
{
	if(loaded == TEF_PATCH_STD || width == 60 || width == 80)
	{
		Set_Cmd(TEF_AM, 10, 2, 0, width < 30 ? 30 : width > 80 ? 80 : width);
		return;
	}
	uint8_t set = (amSet[0] == width) ? 0 : (amSet[1] == width) ? 1 : 2;
	if(set == 2)
	{
		const TEF_AmFilter *filter = AM_FILTERS;
		while(filter->width != width && filter < &AM_FILTERS[COUNT(AM_FILTERS) - 1])
			filter++;
		set = !amSetLast;
		for(uint8_t i = 0; i < 16; i++)
			WriteMemory(chip->amTaps + 16 * set + i, filter->taps[i < 8 ? i : 15 - i]);
		WriteMemory(chip->amWidth + set, filter->width);
		amSet[set] = filter->width;
	}
	amSetLast = set;
	Set_Cmd(TEF_AM, 10, 2, 0, set ? 40 : 30);
}

//SSB用3kHz的滤波器去掉另一个边带，再用高切限制声音的频率
void TEF_SetSSBFilter(uint8_t width)
{
	TEF_SetAMFilter(30);
	switch(width)
	{
		case 15: Set_Cmd(TEF_AM, 56, 2, 1, 1350);break;	//-6dB处为1.5、2.1、2.7kHz
		case 21: Set_Cmd(TEF_AM, 56, 2, 1, 1650);break;
		case 27: Set_Cmd(TEF_AM, 56, 2, 1, 2200);break;
		default: Set_Cmd(TEF_AM, 56, 2, 0, 7000);break;
	}
}

void TEF_GetQuality(bool am, bool afData, TEF_Quality *q)
{
	uint16_t sts[5];
	Get_Cmd(am ? TEF_AM : TEF_FM, afData ? 129 : 128, sts, 5);
	q->afReady = (sts[0] & 0x8000) != 0;
	q->time = (sts[0] & 0x3FF) / 10;
	q->level = (int16_t)sts[1] / 10;	//电平和频偏是有符号数
	q->noise = sts[2] / 10;
	q->multipath = am ? sts[3] : sts[3] / 10;
	q->offset = (int16_t)sts[4] / 10;
}

bool TEF_IsStereo(void)
{
	uint16_t sts;
	Get_Cmd(TEF_FM, 133, &sts, 1);
	return (sts & 0x8000) != 0;
}

bool TEF_ReadRDS(struct RDSBuffer *rds)
{
	uint16_t sts[6];
	Get_Cmd(TEF_FM, 130, sts, 1);
	rds->status = sts[0];
	if((sts[0] & 0x8000) == 0 || (sts[0] & 0x2000) != 0)
		return false;
	
	Get_Cmd(TEF_FM, 131, sts, 6);
	rds->status  = sts[0];
	rds->block_A = sts[1];
	rds->block_B = sts[2];
	rds->block_C = sts[3];
	rds->block_D = sts[4];
	rds->error   = sts[5];
	return true;
}

void TEF_SetLevelOffset(int8_t dB)
{
	Set_Cmd(TEF_FM, 39, 1, dB*10);
	Set_Cmd(TEF_AM, 39, 1, dB*10);
}

//AM低噪放增益衰减
void TEF_SetAntennaAttenuation(uint8_t dB)
{
	Set_Cmd(TEF_AM, 12, 1, dB*10);
}

/****************************************************************/

void TEF_SetMphSuppression(bool on)
{
	Set_Cmd(TEF_FM, 20, 1, on);
}

void TEF_SetChannelEqualizer(bool on)
{
	Set_Cmd(TEF_FM, 22, 1, on);
}

void TEF_SetDeemphasis(uint8_t mode)
{
	switch(mode)
	{
		case 0 : Set_Cmd(TEF_FM, 31, 1, 0);break;
		case 2 : Set_Cmd(TEF_FM, 31, 1, 750);break;
		default: Set_Cmd(TEF_FM, 31, 1, 500);break;
	}
}

void TEF_SetStereoMode(uint8_t mode)
{
	delay_ms(50);
	switch(mode)
	{
		case 0 : Set_Cmd(TEF_FM, 66, 2, 2, 400);break;	//强制单声道
		case 1 : WriteData(FMST_INIT);break;		//普通立体声
		case 2 : WriteData(FMSI_L0_INIT);break;		//立体声提升L0
		case 3 : WriteData(FMSI_L1_INIT);break;		//立体声提升L1
		case 4 : WriteData(FMSI_L2_INIT);break;		//立体声提升L2
	}
}

/****************************************************************/

//AM降噪，弱 -> 强，默认3
static const TEF_Cmd AMNoiseBlanker[][2] =
{
	{
		{ TEF_AM, 23, 2, { 1, 800 } },
		{ TEF_AM, 24, 2, { 1, 800 } },
	},
	{
		{ TEF_AM, 23, 2, { 1, 1000 } },
		{ TEF_AM, 24, 2, { 1, 1000 } },
	},
	{
		{ TEF_AM, 23, 2, { 1, 1200 } },
		{ TEF_AM, 24, 2, { 1, 1200 } },
	},
	{
		{ TEF_AM, 23, 2, { 1, 1500 } },
		{ TEF_AM, 24, 2, { 1, 1500 } },
	},
};

//FM降噪，弱 -> 强，默认2
static const TEF_Cmd FMNoiseBlanker[][1] =
{
	{
		{ TEF_FM, 23, 2, { 0, 1000 } },
	},
	{
		{ TEF_FM, 23, 2, { 1, 800 } },
	},
	{
		{ TEF_FM, 23, 2, { 1, 1000 } },
	},
	{
		{ TEF_FM, 23, 2, { 1, 1500 } },
	},
};

//AM软静音，弱 -> 强，默认2
static const TEF_Cmd AMSoftmute[][4] =
{
	{
		{ TEF_AM, 40, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 41, 4, { 0, 210, 120, 260 } },	// mod
		{ TEF_AM, 42, 3, { 0, 280, 250 } },	// level
		{ TEF_AM, 45, 2, { 0, 280 } },	// attenuation
	},
	{
		{ TEF_AM, 40, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 41, 4, { 1, 210, 120, 260 } },	// mod
		{ TEF_AM, 42, 3, { 2, 280, 250 } },	// level
		{ TEF_AM, 45, 2, { 1, 280 } },	// attenuation
	},
	{
		{ TEF_AM, 40, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 41, 4, { 1, 280, 120, 320 } },	// mod
		{ TEF_AM, 42, 3, { 2, 320, 280 } },	// level
		{ TEF_AM, 45, 2, { 1, 320 } },	// attenuation
	},
	{
		{ TEF_AM, 40, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 41, 4, { 1, 320, 120, 380 } },	// mod
		{ TEF_AM, 42, 3, { 2, 380, 300 } },	// level
		{ TEF_AM, 45, 2, { 1, 400 } },	// attenuation
	},
};

//FM软静音，弱 -> 强，默认1
static const TEF_Cmd FMSoftmute[][5] =
{
	{
		{ TEF_FM, 40, 4, { 120, 500, 10, 20 } },
		{ TEF_FM, 42, 3, { 0, 150, 220 } },	// level
		{ TEF_FM, 43, 3, { 0, 500, 1000 } },	// usn
		{ TEF_FM, 44, 3, { 0, 500, 1000 } },	// mph
		{ TEF_FM, 45, 2, { 0, 200 } },	// attenuation
	},
	{
		{ TEF_FM, 40, 4, { 120, 500, 10, 20 } },
		{ TEF_FM, 42, 3, { 2, 150, 220 } },	// level
		{ TEF_FM, 43, 3, { 0, 500, 1000 } },	// usn
		{ TEF_FM, 44, 3, { 0, 500, 1000 } },	// mph
		{ TEF_FM, 45, 2, { 1, 200 } },	// attenuation
	},
	{
		{ TEF_FM, 40, 4, { 120, 500, 10, 20 } },
		{ TEF_FM, 42, 3, { 2, 250, 220 } },	// level
		{ TEF_FM, 43, 3, { 1, 200, 1000 } },	// usn
		{ TEF_FM, 44, 3, { 1, 300, 1000 } },	// mph
		{ TEF_FM, 45, 2, { 1, 250 } },	// attenuation
	},
	{
		{ TEF_FM, 40, 4, { 120, 500, 10, 20 } },
		{ TEF_FM, 42, 3, { 2, 350, 220 } },	// level
		{ TEF_FM, 43, 3, { 1, 150, 1000 } },	// usn
		{ TEF_FM, 44, 3, { 1, 200, 1000 } },	// mph
		{ TEF_FM, 45, 2, { 1, 300 } },	// attenuation
	},
};

//AM高切，弱 -> 强，默认2
static const TEF_Cmd AMHighcut[][7] =
{
	{
		{ TEF_AM, 50, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 51, 4, { 0, 250, 130, 500 } },	// mod
		{ TEF_AM, 52, 3, { 0, 470, 200 } },	// level
		{ TEF_AM, 55, 2, { 0, 1500 } },	// high lim max
		{ TEF_AM, 56, 2, { 0, 6000 } },	// high lim min
		{ TEF_AM, 57, 2, { 0, 300 } },	// low lim max
		{ TEF_AM, 58, 2, { 0, 30 } },	// low lim min
	},
	{
		{ TEF_AM, 50, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 51, 4, { 0, 250, 130, 500 } },	// mod
		{ TEF_AM, 52, 3, { 2, 470, 200 } },	// level
		{ TEF_AM, 55, 2, { 1, 2300 } },	// high lim max
		{ TEF_AM, 56, 2, { 1, 6000 } },	// high lim min
		{ TEF_AM, 57, 2, { 1, 100 } },	// low lim max
		{ TEF_AM, 58, 2, { 1, 20 } },	// low lim min
	},
	{
		{ TEF_AM, 50, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 51, 4, { 1, 300, 130, 500 } },	// mod
		{ TEF_AM, 52, 3, { 2, 520, 200 } },	// level
		{ TEF_AM, 55, 2, { 1, 1800 } },	// high lim max
		{ TEF_AM, 56, 2, { 1, 4000 } },	// high lim min
		{ TEF_AM, 57, 2, { 1, 300 } },	// low lim max
		{ TEF_AM, 58, 2, { 1, 30 } },	// low lim min
	},
	{
		{ TEF_AM, 50, 4, { 500, 4000, 100, 500 } },
		{ TEF_AM, 51, 4, { 1, 400, 130, 500 } },	// mod
		{ TEF_AM, 52, 3, { 1, 580, 200 } },	// level
		{ TEF_AM, 55, 2, { 1, 1350 } },	// high lim max
		{ TEF_AM, 56, 2, { 1, 2700 } },	// high lim min
		{ TEF_AM, 57, 2, { 1, 500 } },	// low lim max
		{ TEF_AM, 58, 2, { 1, 100 } },	// low lim min
	},
};

//FM高切，弱 -> 强，默认2
static const TEF_Cmd FMHighcut[][9] =
{
	{
		{ TEF_FM, 50, 4, { 200, 500, 10, 80 } },
		{ TEF_FM, 51, 4, { 0, 250, 130, 500 } },	// mod
		{ TEF_FM, 52, 3, { 0, 360, 300 } },	// level
		{ TEF_FM, 53, 3, { 0, 150, 200 } },	// noise
		{ TEF_FM, 54, 3, { 0, 120, 160 } },	// mph
		{ TEF_FM, 55, 2, { 0, 2400 } },	// high lim max
		{ TEF_FM, 56, 2, { 0, 10000 } },	// high lim min
		{ TEF_FM, 57, 2, { 0, 100 } },	// low lim max
		{ TEF_FM, 58, 2, { 0, 20 } },	// low lim min
	},
	{
		{ TEF_FM, 50, 4, { 200, 500, 10, 80 } },
		{ TEF_FM, 51, 4, { 0, 250, 130, 500 } },	// mod
		{ TEF_FM, 52, 3, { 3, 360, 300 } },	// level
		{ TEF_FM, 53, 3, { 3, 150, 200 } },	// noise
		{ TEF_FM, 54, 3, { 3, 120, 160 } },	// mph
		{ TEF_FM, 55, 2, { 1, 7000 } },	// high lim max
		{ TEF_FM, 56, 2, { 0, 10000 } },	// high lim min
		{ TEF_FM, 57, 2, { 1, 100 } },	// low lim max
		{ TEF_FM, 58, 2, { 0, 20 } },	// low lim min
	},
	{
		{ TEF_FM, 50, 4, { 200, 500, 10, 80 } },
		{ TEF_FM, 51, 4, { 0, 250, 130, 500 } },	// mod
		{ TEF_FM, 52, 3, { 3, 360, 300 } },	// level
		{ TEF_FM, 53, 3, { 3, 150, 200 } },	// noise
		{ TEF_FM, 54, 3, { 3, 120, 160 } },	// mph
		{ TEF_FM, 55, 2, { 1, 2400 } },	// high lim max
		{ TEF_FM, 56, 2, { 0, 10000 } },	// high lim min
		{ TEF_FM, 57, 2, { 1, 100 } },	// low lim max
		{ TEF_FM, 58, 2, { 0, 20 } },	// low lim min
	},
	{
		{ TEF_FM, 50, 4, { 200, 500, 10, 80 } },
		{ TEF_FM, 51, 4, { 1, 250, 130, 500 } },	// mod
		{ TEF_FM, 52, 3, { 3, 480, 250 } },	// level
		{ TEF_FM, 53, 3, { 3, 100, 150 } },	// noise
		{ TEF_FM, 54, 3, { 3, 80, 120 } },	// mph
		{ TEF_FM, 55, 2, { 1, 1500 } },	// high lim max
		{ TEF_FM, 56, 2, { 1, 7000 } },	// high lim min
		{ TEF_FM, 57, 2, { 1, 400 } },	// low lim max
		{ TEF_FM, 58, 2, { 1, 80 } },	// low lim min
	},
};

//FM立体声混合，立体声 -> 单声道，默认2
static const TEF_Cmd FMStereo[][7] =
{
	{
		{ TEF_FM, 60, 4, { 200, 4000, 20, 80 } },
		{ TEF_FM, 61, 4, { 0, 210, 90, 500 } },	// mod
		{ TEF_FM, 62, 3, { 0, 460, 240 } },	// level
		{ TEF_FM, 63, 3, { 0, 120, 160 } },	// noise
		{ TEF_FM, 64, 3, { 0, 100, 150 } },	//mph
		{ TEF_FM, 65, 1, { 0 } },	// lim max
		{ TEF_FM, 66, 2, { 0, 400 } },	// lim min
	},
	{
		{ TEF_FM, 60, 4, { 200, 4000, 20, 80 } },
		{ TEF_FM, 61, 4, { 0, 210, 90, 500 } },	// mod
		{ TEF_FM, 62, 3, { 3, 300, 240 } },	// level
		{ TEF_FM, 63, 3, { 3, 240, 200 } },	// noise
		{ TEF_FM, 64, 3, { 3, 320, 300 } },	//mph
		{ TEF_FM, 65, 1, { 1 } },	// lim max
		{ TEF_FM, 66, 2, { 0, 400 } },	// lim min
	},
	{
		{ TEF_FM, 60, 4, { 200, 4000, 20, 80 } },
		{ TEF_FM, 61, 4, { 0, 210, 90, 500 } },	// mod
		{ TEF_FM, 62, 3, { 3, 420, 240 } },	// level
		{ TEF_FM, 63, 3, { 3, 200, 160 } },	// noise
		{ TEF_FM, 64, 3, { 3, 240, 200 } },	//mph
		{ TEF_FM, 65, 1, { 1 } },	// lim max
		{ TEF_FM, 66, 2, { 0, 400 } },	// lim min
	},
	{
		{ TEF_FM, 60, 4, { 200, 4000, 20, 80 } },
		{ TEF_FM, 61, 4, { 1, 210, 90, 500 } },	// mod
		{ TEF_FM, 62, 3, { 3, 480, 240 } },	// level
		{ TEF_FM, 63, 3, { 3, 120, 160 } },	// noise
		{ TEF_FM, 64, 3, { 3, 100, 150 } },	//mph
		{ TEF_FM, 65, 1, { 1 } },	// lim max
		{ TEF_FM, 66, 2, { 0, 400 } },	// lim min
	},
	{
		{ TEF_FM, 60, 4, { 200, 4000, 20, 80 } },
		{ TEF_FM, 61, 4, { 1, 210, 90, 500 } },	// mod
		{ TEF_FM, 62, 3, { 3, 540, 240 } },	// level
		{ TEF_FM, 63, 3, { 3, 120, 160 } },	// noise
		{ TEF_FM, 64, 3, { 3, 100, 150 } },	//mph
		{ TEF_FM, 65, 1, { 1 } },	// lim max
		{ TEF_FM, 66, 2, { 2, 400 } },	// lim min
	},
};

//FM高频混合，立体声 -> 单声道，默认2
static const TEF_Cmd FMStereoHiBlend[][7] =
{
	{
		{ TEF_FM, 70, 4, { 120, 500, 80, 160 } },
		{ TEF_FM, 71, 4, { 0, 240, 120, 670 } },	// mod
		{ TEF_FM, 72, 3, { 0, 600, 240 } },	// level
		{ TEF_FM, 73, 3, { 0, 80, 140 } },	// noise
		{ TEF_FM, 74, 3, { 0, 80, 140 } },	// mph
		{ TEF_FM, 75, 2, { 0, 4000 } },	// level
		{ TEF_FM, 75, 2, { 0, 7000 } },	// level
	},
	{
		{ TEF_FM, 70, 4, { 120, 500, 80, 160 } },
		{ TEF_FM, 71, 4, { 0, 240, 120, 670 } },	// mod
		{ TEF_FM, 72, 3, { 3, 300, 240 } },	// level
		{ TEF_FM, 73, 3, { 3, 240, 240 } },	// noise
		{ TEF_FM, 74, 3, { 3, 240, 240 } },	// mph
		{ TEF_FM, 75, 2, { 1, 7000 } },	// level
		{ TEF_FM, 75, 2, { 0, 7000 } },	// level
	},
	{
		{ TEF_FM, 70, 4, { 120, 500, 80, 160 } },
		{ TEF_FM, 71, 4, { 0, 240, 120, 670 } },	// mod
		{ TEF_FM, 72, 3, { 3, 400, 240 } },	// level
		{ TEF_FM, 73, 3, { 3, 160, 200 } },	// noise
		{ TEF_FM, 74, 3, { 3, 160, 200 } },	// mph
		{ TEF_FM, 75, 2, { 1, 4000 } },	// level
		{ TEF_FM, 75, 2, { 0, 7000 } },	// level
	},
	{
		{ TEF_FM, 70, 4, { 120, 500, 80, 160 } },
		{ TEF_FM, 71, 4, { 1, 240, 120, 670 } },	// mod
		{ TEF_FM, 72, 3, { 3, 500, 240 } },	// level
		{ TEF_FM, 73, 3, { 3, 80, 140 } },	// noise
		{ TEF_FM, 74, 3, { 3, 80, 140 } },	// mph
		{ TEF_FM, 75, 2, { 1, 3000 } },	// level
		{ TEF_FM, 75, 2, { 1, 7000 } },	// level
	},
	{
		{ TEF_FM, 70, 4, { 120, 500, 80, 160 } },
		{ TEF_FM, 71, 4, { 1, 240, 120, 670 } },	// mod
		{ TEF_FM, 72, 3, { 3, 600, 240 } },	// level
		{ TEF_FM, 73, 3, { 3, 80, 120 } },	// noise
		{ TEF_FM, 74, 3, { 3, 80, 120 } },	// mph
		{ TEF_FM, 75, 2, { 1, 2700 } },	// level
		{ TEF_FM, 75, 2, { 1, 4000 } },	// level
	},
};

#define PROFILE(table)	{ &table[0][0], sizeof(table[0])/sizeof(table[0][0]), sizeof(table)/sizeof(table[0]) }

static const struct
{
	const TEF_Cmd *cmd;
	uint8_t cmdNum;		//每档的命令条数
	uint8_t levelNum;	//档位数量
} Profiles[TEF_PROFILE_NUM] =
{
	[TEF_AM_NOISE_BLANKER]  = PROFILE(AMNoiseBlanker),
	[TEF_FM_NOISE_BLANKER]  = PROFILE(FMNoiseBlanker),
	[TEF_AM_SOFTMUTE]       = PROFILE(AMSoftmute),
	[TEF_FM_SOFTMUTE]       = PROFILE(FMSoftmute),
	[TEF_AM_HIGHCUT]        = PROFILE(AMHighcut),
	[TEF_FM_HIGHCUT]        = PROFILE(FMHighcut),
	[TEF_FM_STEREO]         = PROFILE(FMStereo),
	[TEF_FM_STEREO_HIBLEND] = PROFILE(FMStereoHiBlend),
};

void TEF_SetProfile(TEF_Profile profile, uint8_t level)
{
	if(level >= Profiles[profile].levelNum)
		return;
	const TEF_Cmd *cmd = Profiles[profile].cmd + level * Profiles[profile].cmdNum;
	for(uint8_t i = 0; i < Profiles[profile].cmdNum; i++, cmd++)
		SendCmd(cmd->mdl, cmd->cmd, cmd->len, cmd->arg);
}

/****************************************************************/

void TEF_SetMute(bool mute)
{
	Set_Cmd(TEF_AUDIO, 11, 1, mute);
}

//[-40,24]dB
void TEF_SetAudioGain(int8_t dB)
{
	Set_Cmd(TEF_AUDIO, 10, 1, dB*10);
}

void TEF_SetAudioInput(bool waveGen)
{
	Set_Cmd(TEF_AUDIO, 12, 1, waveGen ? 240 : 0);
}

/**
 * @brief  设置音频输出
 * @param  device 输出路径选择
 *                33  -> I2S输出
 *                128 -> DAC输出
 * @param  source 输出源选择，默认音频处理器就可以
 *                4   -> 模拟广播
 *                32  -> I2S输入
 *                224 -> 音频处理器（默认）
 *                240 -> 波形发射器
 */
void TEF_SetAudioOutput(uint16_t device, uint16_t source)
{
	Set_Cmd(TEF_AUDIO, 13, 2, device, source);
}

void TEF_SetDACOutput(uint8_t source)
{
	Set_Cmd(TEF_FM, 85, 1, source);
}

/**
 * @brief  设置正弦波发射器
 * @param  mode   模式
 *                0 -> 正弦信号关闭
 *                1 -> CH1输出到左声道
 *                2 -> CH2输出到右声道
 *                3 -> CH1输出到左声道，CH2输出到右声道
 *                4 -> CH1输出到左、右声道
 *                5 -> CH2输出到左、右声道
 *                6 -> CH1+CH2输出到左、右声道
 * @param  chxf   CHx频率	[10 - 20000]Hz
 * @param  chxa   CHx振幅	[-300 - 0]*0.1dB
 */
void TEF_SetWaveGen(uint8_t mode, uint16_t ch1f, int16_t ch1a, uint16_t ch2f, int16_t ch2a)
{
	if(mode > 6)
		return;
	if(mode >= 4)
		mode++;
	Set_Cmd(TEF_AUDIO, 24, 6, mode, 0, ch1a, ch1f, ch2a, ch2f);
}

/****************************************************************/

/**
 * @brief  设置耳放音量
 *         bit7:工作 bit6:低频增益 bit5:6dB增益 bit4-0:音量
 */
void Amp_SetVolume(uint8_t vol, bool bass, bool mute)
{
	uint8_t data = 0x80;
	if(bass)
		data |= 0x40;
	if(!mute)
		data |= (vol > 31) ? (0x20 | 31) : vol;
	TunerBus_Write(AMP_ADDRESS, &data, 1);
}
