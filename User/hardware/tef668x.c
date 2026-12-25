#include "tef668x.h"
#include "tef668x_patch.h"
#include "tef668x_air.h"
#include "soft_i2c.h"
#include "systick.h"
#include "stdarg.h"

#define TEF_ADDRESS	0xC8
#define AMP_ADDRESS	0x9A	//MAX9723

//PB10,11 -> SCL,SDA
static const SoftI2C TunerBus = { GPIOB, GPIO_PIN_10, GPIO_PIN_11 };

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
	SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, 2*len + 3);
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
	
	SoftI2C_Write(&TunerBus, TEF_ADDRESS, tx, 3);
	delay_us(30);
	SoftI2C_Read(&TunerBus, TEF_ADDRESS, rx, 2*len);
	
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
			SoftI2C_Write(&TunerBus, TEF_ADDRESS, data, len);
			data += len;
		}
	}
}

/****************************************************************/

void TEF_Boot(void)
{
	WriteData(DSP_INIT);
}

void TEF_LoadPatch(uint8_t hwMajor, uint8_t swMajor)
{
	if(hwMajor == 2 && swMajor == 5)
		WriteData(DSP_INIT_V205);
	else
		WriteData(DSP_INIT_V102);
	WriteData(DSP_CONFIG);
}

/****************************航空波段****************************/

#define COUNT(table)	(sizeof(table)/sizeof(table[0]))

//补丁按24字节一段发送，是6和2的倍数，不会拆开一个字
#define PATCH_BLOCK	24

//两种芯片的补丁不同，其内存地址也不同
typedef struct
{
	const uint8_t *init;		//原厂补丁
	const TEF_PatchWord *patch;
	const TEF_LutWord *lut;
	const TEF_MemoryWord *boot, *run;
	uint16_t patchSize;
	uint8_t patchNum, lutNum, bootNum, runNum;
	uint8_t unlock[2][4];		//开放内存写入等命令
	uint16_t fineAddr;		//频率中不足10kHz的部分，单位100Hz
	uint16_t agcAddr;		//调谐期间电平控制的速度
	uint16_t fadeAddr;		//调谐前后静音的渐变速度
} AirChip;

static const AirChip AirV102 =
{
	.init = DSP_INIT_V102,
	.patch = AIR_PATCH_V102, .patchNum = COUNT(AIR_PATCH_V102), .patchSize = AIR_PATCH_SIZE_V102,
	.lut = AIR_LUT_V102, .lutNum = COUNT(AIR_LUT_V102),
	.boot = AIR_BOOT_V102, .bootNum = COUNT(AIR_BOOT_V102),
	.run = AIR_RUN_V102, .runNum = COUNT(AIR_RUN_V102),
	.unlock = { { 0x78, 0xE7, 0x88, 0x73 }, { 0x8B, 0x9D, 0xF1, 0xCE } },
	.fineAddr = 0x07FA, .agcAddr = 0x0506, .fadeAddr = 0x0750,
};

static const AirChip AirV205 =
{
	.init = DSP_INIT_V205,
	.patch = AIR_PATCH_V205, .patchNum = COUNT(AIR_PATCH_V205), .patchSize = AIR_PATCH_SIZE_V205,
	.lut = AIR_LUT_V205, .lutNum = COUNT(AIR_LUT_V205),
	.boot = AIR_BOOT_V205, .bootNum = COUNT(AIR_BOOT_V205),
	.run = AIR_RUN_V205, .runNum = COUNT(AIR_RUN_V205),
	.unlock = { { 0x57, 0xB2, 0x2B, 0xD9 }, { 0x36, 0xC9, 0xAF, 0x64 } },
	.fineAddr = 0x17BA, .agcAddr = 0x051F, .fadeAddr = 0x189E,
};

static const AirChip *airChip = &AirV102;	//最近一次加载的航空波段补丁

static void WriteMemory(uint16_t address, uint16_t value)
{
	uint8_t buf[9] = { 0xFA, 0x02, 0x01, 0, 0, address >> 8, (uint8_t)address, value >> 8, (uint8_t)value };
	SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, sizeof(buf));
}

static void WriteMemoryTable(const TEF_MemoryWord *word, uint8_t num)
{
	for(; num > 0; num--, word++)
		WriteMemory(word->address, word->value);
}

static void Unlock(const uint8_t *code)
{
	uint8_t buf[7] = { TEF_APPL, 2, 0x01, code[0], code[1], code[2], code[3] };
	SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, sizeof(buf));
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
	SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, sizeof(buf));
	if(mode == 0)
		return;
	buf[2] = mode;
	SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, sizeof(buf));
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
		SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, len + 1);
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
		SoftI2C_Write(&TunerBus, TEF_ADDRESS, buf, len + 1);
	}
}

bool TEF_AirSupported(uint8_t hwMajor, uint8_t swMajor)
{
	return (hwMajor == 1 && swMajor == 2) || (hwMajor == 2 && swMajor == 5);
}

void TEF_LoadAirPatch(uint8_t hwMajor, uint8_t swMajor)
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
	const AirChip *chip = (hwMajor == 2 && swMajor == 5) ? &AirV205 : &AirV102;
	PatchReader reader = { chip->init, 0, 0 };
	
	airChip = chip;
	WriteData(reset);
	SelectPatch(0x74);
	WritePatched(&reader, chip->patchSize, chip->patch, chip->patchNum);
	SelectPatch(0x75);
	WriteLut(&reader, chip->lut, chip->lutNum);
	SelectPatch(0);
	WriteData(start);
	
	//内存写入命令只能在启动之后、设置时钟之前开放
	Unlock(chip->unlock[0]);
	if(chip == &AirV102)	//V102要求内存写入先于其他命令
	{
		delay_ms(5);
		WriteMemoryTable(chip->boot, chip->bootNum);
		Unlock(chip->unlock[0]);
	}
	Unlock(chip->unlock[1]);
	delay_ms(5);
	if(chip != &AirV102)
		WriteMemoryTable(chip->boot, chip->bootNum);
	WriteData(activate);
	
	WriteMemoryTable(chip->run, chip->runNum);
	WriteData(DSP_CONFIG);
}

void TEF_TuneAir(uint32_t freq)
{
	WriteMemory(airChip->fineAddr, freq % 100);
	//补丁缩短了调谐的等待时间，需要同时加快电平控制和渐变
	WriteMemory(airChip->agcAddr, 3000);
	WriteMemory(airChip->fadeAddr, 807);
	Set_Cmd(TEF_AM, 1, 2, Preset, (int)(freq / 100));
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
 *              AM{ LW[144-288]; MW[522-1710]; SW[2300-27000]; }KHz
 */
void TEF_Tune(bool am, TEF_TuneMode mode, uint16_t freq)
{
	Set_Cmd(am ? TEF_AM : TEF_FM, 1, 2, mode, freq);
}

/**
 * @brief  设置FM滤波器带宽 [0-16] -> [自动,56,64,72,84,97,114,133,151,168,184,200,217,236,254,287,311]kHz
 */
void TEF_SetFMFilter(uint8_t index)
{
	static const uint16_t bandwidth[] =
	{ 0,56,64,72,84,97,114,133,151,168,184,200,217,236,254,287,311 };
	if(index == 0)
		Set_Cmd(TEF_FM, 10, 4, 1, 2360, 1000, 1000);	//自动带宽
	else
		Set_Cmd(TEF_FM, 10, 4, 0, 10*bandwidth[index], 1000, 1000);
}

/**
 * @brief  设置AM滤波器带宽 [0-3] -> [3,4,6,8]kHz
 */
void TEF_SetAMFilter(uint8_t index)
{
	static const uint8_t bandwidth[] = { 3,4,6,8 };
	Set_Cmd(TEF_AM, 10, 2, 0, 10*bandwidth[index]);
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
	SoftI2C_Write(&TunerBus, AMP_ADDRESS, &data, 1);
}
