#include "tuner.h"
#include "gd32f10x.h"
#include "systick.h"
#include "at24cxx.h"
#include "LCD19264.h"
#include "tuneradapt.h"
#include "font.h"
#include "stdarg.h"
#include "gui.h"
#include "lowpower.h"
#include "critical.h"
#include "tuner_patch.h"

/****************************************************************/
uint8_t lastA1 = 0;
uint8_t lastA2 = 0;
uint8_t nowA1 = 0;
uint8_t nowA2 = 0;
	
volatile int8_t lcode = 0;	//左旋转编码器
volatile int8_t rcode = 0;	//右旋转编码器
volatile uint8_t Lkey = 0;	//左旋转编码器按键
volatile uint8_t Ukey = 0;	//上按键
volatile uint8_t Dkey = 0;	//下按键
volatile uint8_t Okey = 0;	//确认按键
volatile uint8_t Mkey = 0;	//目录按键
static volatile uint8_t Mdebounce = 0;	//MENU键消抖倒计时，单位ms
static volatile uint8_t Sdebounce = 0;	//MUTE键消抖倒计时，单位ms

volatile uint16_t TIM1_count = 0;
volatile uint16_t TIM2_count = 0;
extern const unsigned short tone[];
extern const unsigned char music[];

volatile uint8_t BAT_Volt = 37;


/********************Device********************/
volatile uint16_t irc40k_value = 40000;
uint8_t tuner_id = 14;
uint8_t tuner_hw = 1;
uint8_t tuner_sw = 2;
uint16_t nSleepTime = 0*3600 + 60*60 + 0;
uint16_t nSleepCount = 0;
bool bAPO = false;

/********************Display********************/
// 设置（10个设置）
// 背光亮度 0-100%
uint8_t nBL = 0;
// 背光基线
uint16_t nBLBaseline = 15;
// 屏幕偏压 0->1/6, 1->1/7, 2->1/8, 3->1/9
uint8_t nLCDBias = 3;
// 屏幕扫描速度 0->76fps, 1->95fps, 2->132fps, 3->168fps
uint8_t nLCDFps = 0;
// 屏幕反显 true->Inverse display
bool bLCDInv = false;
// 背光时间 0-600/10s
uint16_t nBLTime = 0;
volatile uint16_t nBLTimeCount = 0;
// LCD对比度 0x00-0xFF
uint8_t nContrast = 0x7F;

/********************Audio********************/
// 低频增益 false->无增益 true->低频3dB增益
bool bBASS = false;
// FM立体声 0->单声道 1->立体声 2->FMSI
uint8_t nFMST = 1;
// FM频道均衡器，FM增强多径效应抑制器
bool bFMCEQ = 1;         // FM channel equalizer, 0=off, 1=on
bool bFMEMS = 1;         // FM enhanced multipath suppression, 0=off, 1=on
// FM去加重时间常数
uint8_t nDeemphasis = 1;    // FM de-emphasis, 0=off, 1=50us(default), 2=75us
// 音频输出 0->Radio, 1->MPX+Mono
uint8_t nAudioSource = 0;
// 音频增益 [-40dB,+24dB]
int8_t nAudioGain = -1;

/********************Tuning********************/
// ATS搜索模式 0->慢速 1->快速 2->先进
uint8_t nATSMode = 0;
// 小信号阈值
uint8_t nLowSig = 25;      // Normal/reduced signal quality for seek/scan/any
// FM ATS频率低值
uint16_t nFMATSFmin = 8700;
// FM ATS频率低值
uint16_t nFMATSFmax = 10800;
// 天线偏馈 false->关 true->开
bool bBIAS = false;
// 线路增益 [-48,+15]dB
int8_t nLevelOffset = 0;

/********************Advance********************/
uint8_t nAMNB = 3;
uint8_t nFMNB = 2;
uint8_t nAMSM = 2;
uint8_t nFMSM = 1;
uint8_t nAMHC = 2;
uint8_t nFMHC = 2;
uint8_t nFMSC = 2;
uint8_t nFMSB = 2;

/********************Indicator********************/
//中断只设置下面的标志，I2C和EEPROM操作都在主循环里完成
volatile bool bMenu = false;
volatile bool bFlagStatus = false;
volatile bool bFlagStereo = false;
volatile bool bFlagVolume = false;
volatile bool bFlagRDS = false;
volatile bool bFlagRTC = false;		//5分钟定时到
//接收信号强度指示、超声波噪声检测/噪声比例、多径/同信道检测、接收信噪比、立体声指示
int8_t nRSSI;     // Received signal strength, in dBuv
uint16_t nUSN;		// FM:0-100%		AM:0-5000%
uint8_t nWAM;			// FM:0-100%		AM:0/1
int8_t nOffset;		// 与信号频率的频偏值 -120KHz-120KHz
int8_t nSNR;      // Signal noise ratio, in dB
bool bSTIN;       // FM stereo indicator
uint8_t nQSR;			// Quality Detector Status [0,100]ms
bool bAFOK;

struct RDSBuffer sRDSBuffer;
extern struct RDSData sRDSData;


// 接收模式
const uint8_t nRFMode[NUM_BANDS] =
{ RFMODE_AM, RFMODE_AM, RFMODE_AM, RFMODE_FM };  // 频段RF模式
volatile bool bSeek = false;

// 音量
uint8_t nVolume = 18;        // 音量控制, 0-31
volatile bool bMuted = false;    // 静音指示

// 当前的波段
uint8_t nBandMode = BAND_FM;	//LW,MW,SW,FM

//不同波段的步进值
uint16_t nBandStep[NUM_BANDS][NUM_STEPS] = 
{
	{ 1,  9 , 0  , 0    },
	{ 1,  9 , 100, 0    },
	{ 1,  5 , 100, 1000 },	//x1  KHz
	{ 1, 10 , 0  , 0    }		//x10 KHz
};

//不同波段的步进值的数量
const uint8_t nBandStepNum[NUM_BANDS] = 
{ 2, 3, 4, 2 };

//当前不同波段的步进序号
uint8_t nFreqStep[NUM_BANDS] = 
{ 0, 1, 1, 1 };

uint8_t nBandStepATS[NUM_BANDS] = 
{ 1, 9, 5, 10};

const uint16_t nFastATS[14][2] = 
{
	{2300, 2500},
	{3200, 3400},
	{3900, 4000},
	{4750, 5060},
	{5900, 6200},
	{7100, 7600},
	{9100, 10000},
	{11600, 12100},
	{13500, 13870},
	{15100, 15800},
	{17480, 17900},
	{18900, 19020},
	{21450, 21850},
	{25600, 26100}
};


const int16_t nBandFMin[NUM_BANDS] =
{ 144, 522, 2300, 6500 };

const int16_t nBandFMax[NUM_BANDS] =
{ 288, 1710, 27000, 10800 };

uint16_t nBandFreq[NUM_BANDS] = 
{ 144, 522, 2300, 10170 };						 // 频段频率


const uint8_t nBandChMax[NUM_BANDS] =
{ CHS_LW, CHS_MW, CHS_SW, CHS_FM };  // 频段最大台数

uint8_t nBandCh[NUM_BANDS] = 
{ 0, 0, 0, 0};	//当前的台号

uint8_t nBandChNum[NUM_BANDS] = 
{ 0, 0, 0, 0};	//共有多少台

uint16_t nChannelFreq[NUM_BANDS][100] = {0};

// Filters
uint8_t nFMFilter = 0;   // Current FIR filter index for FM
uint8_t nAMFilter = 1;   // Current FIR filter index for AM
bool bFilterSel = false;	//是否设置带宽

uint16_t M_FMFilter[] =
{ 0,56,64,72,84,97,114,133,151,168,184,200,217,236,254,287,311 };
uint8_t M_AMFilter[] =
{ 3,4,6,8 };

uint8_t nvband = BAND_FM;
uint16_t nvfreq[4] = { 144, 522, 2300, 10170 };
uint8_t nvvol = 0;

/****************************************************************/

////延迟一段时间（毫秒）
//void delay_ms_ms(uint16_t time)
//{    
//   uint16_t i=0;  
//   while(time--)
//   {
//      i=9812;  //自己定义
//      while(i--) ;    
//   }
//}

//void delay_ms_us(uint16_t time)
//{    
//   uint16_t i=0;  
//   while(time--)
//   {
//      i=10;  //自己定义
//      while(i--) ;    
//   }
//}

static void RTCTask(void);
void AdjustVolume(int8_t dir);

/**
 * @brief  后台任务，所有等待用户操作的循环都要调用
 */
static void BackgroundTask(void)
{
	int8_t dir;
	if(bFlagVolume == true)
	{
		IRQ_Lock();
		bFlagVolume = false;
		dir = rcode;
		rcode = 0;
		IRQ_Unlock();
		AdjustVolume(dir);
	}
	if(bFlagRTC == true)
	{
		bFlagRTC = false;
		RTCTask();
	}
}

void flush_key(void)
{
	lcode = 0;
	Lkey = 0;
	Mkey = 0;
	Ukey = 0;
	Dkey = 0;
	Okey = 0;
}

/****************************************************************/
//同步数据

void EEPROM_Save_Setting(void)
{
	uint8_t data[39];
	{
		data[0]  = 0x56;	//INDEX
		data[1]  = nBL;
		data[2]  = (uint8_t)(nBLBaseline >> 8);
		data[3]  = (uint8_t)(nBLBaseline);
		data[4]  = (uint8_t)(nBLTime >> 8);
		data[5]  = (uint8_t)(nBLTime);
		data[6]  = nContrast;
		data[7]  = nLCDBias;
		data[8]  = nLCDFps;
		data[9]  = bLCDInv;
		data[10] = bBASS;
		data[11] = nFMST;
		data[12] = bFMCEQ;
		data[13] = bFMEMS;
		data[14] = nDeemphasis;
		data[15] = nAudioSource;
		data[16] = (uint8_t)nAudioGain;
		data[17] = nATSMode;
		data[18] = nLowSig;
		data[19] = (uint8_t)(nFMATSFmin >> 8);
		data[20] = (uint8_t)(nFMATSFmin);
		data[21] = (uint8_t)(nFMATSFmax >> 8);
		data[22] = (uint8_t)(nFMATSFmax);
		data[23] = (uint8_t)nLevelOffset;
		data[24] = (uint8_t)(irc40k_value >> 8);
		data[25] = (uint8_t)(irc40k_value);
		data[26] = nAMNB;
		data[27] = nFMNB;
		data[28] = nAMSM;
		data[29] = nFMSM;
		data[30] = nAMHC;
		data[31] = nFMHC;
		data[32] = nFMSC;
		data[33] = nFMSB;
		data[34] = tuner_id;
		data[35] = tuner_hw;
		data[36] = tuner_sw;
		data[37] = (uint8_t)(nSleepTime >> 8);
		data[38] = (uint8_t)(nSleepTime);
	}
	
	eeprom_init(0);
	eeprom_write(0x00, data, 39);
}


bool EEPROM_Dump_Setting(void)
{
	bool state = false;
	uint8_t data[39];
	uint8_t nvdata[10];
	
	uint16_t tempdata = 0;
	eeprom_init(0);
	eeprom_read(0x00, data, 39U);
	
	if(data[0] == 0x56)
	{
		nBL = data[1];
		nBLBaseline = ((uint16_t)data[2]) << 8;
		nBLBaseline |= data[3];
		nBLTime = ((uint16_t)data[4]) << 8;
		nBLTime |= data[5];
		nContrast = data[6];
		nLCDBias = data[7];
		nLCDFps = data[8];
		bLCDInv = data[9];
		bBASS = data[10];
		nFMST = data[11];
		bFMCEQ = data[12];
		bFMEMS = data[13];
		nDeemphasis = data[14];
		nAudioSource = data[15];
		nAudioGain = (int8_t)data[16];
		nATSMode = data[17];
		nLowSig = data[18];
		nFMATSFmin = ((uint16_t)data[19]) << 8;
		nFMATSFmin |= data[20];
		nFMATSFmax = ((uint16_t)data[21]) << 8;
		nFMATSFmax |= data[22];
		nLevelOffset = (int8_t)data[23];
		irc40k_value = ((uint16_t)data[24]) << 8;
		irc40k_value |= data[25];
		nAMNB = data[26];
		nFMNB = data[27];
		nAMSM = data[28];
		nFMSM = data[29];
		nAMHC = data[30];
		nFMHC = data[31];
		nFMSC = data[32];
		nFMSB = data[33];
		tuner_id = data[34];
		tuner_hw = data[35];
		tuner_sw = data[36];
		nSleepTime = ((uint16_t)data[37]) << 8;
		nSleepTime |= data[38];
		state = true;
	}
	
	eeprom_init(0);
	eeprom_read(64, nvdata, 10U);
	if(nvdata[0] <= 3)
	{
		nBandMode = nvdata[0];
		nvband = nvdata[0];
	}
	
	tempdata = ((uint16_t)nvdata[1]) << 8;
	tempdata |= nvdata[2];
	if(tempdata >= 144 && tempdata <= 288)
	{
		nBandFreq[BAND_LW] = tempdata;
		nvfreq[BAND_LW] = tempdata;
	}
	
	tempdata = ((uint16_t)nvdata[3]) << 8;
	tempdata |= nvdata[4];
	if(tempdata >= 522 && tempdata <= 1710)
	{
		nBandFreq[BAND_MW] = tempdata;
		nvfreq[BAND_MW] = tempdata;
	}
	
	tempdata = ((uint16_t)nvdata[5]) << 8;
	tempdata |= nvdata[6];
	if(tempdata >= 2300 && tempdata <= 27000)
	{
		nBandFreq[BAND_SW] = tempdata;
		nvfreq[BAND_SW] = tempdata;
	}
	
	tempdata = ((uint16_t)nvdata[7]) << 8;
	tempdata |= nvdata[8];
	if(tempdata >= 6500 && tempdata <= 10800)
	{
		nBandFreq[BAND_FM] = tempdata;
		nvfreq[BAND_FM] = tempdata;
	}
	
	if(nvdata[9] <= 32)
	{
		nVolume = nvdata[9];
		nvvol = nvdata[9];
	}
	
	return state;
}

void EEPROM_Save_Channel(void)
{
	EEPROM_WriteCH(nBandMode, nBandChNum[nBandMode],nChannelFreq[nBandMode]);
}

void EEPROM_Dump_Channel(void)
{
	nBandChNum[BAND_LW] = EEPROM_ReadCH(BAND_LW, nChannelFreq[BAND_LW]);
	delay_ms(10);
	nBandChNum[BAND_MW] = EEPROM_ReadCH(BAND_MW, nChannelFreq[BAND_MW]);
	delay_ms(10);
	nBandChNum[BAND_SW] = EEPROM_ReadCH(BAND_SW, nChannelFreq[BAND_SW]);
	delay_ms(10);
	nBandChNum[BAND_FM] = EEPROM_ReadCH(BAND_FM, nChannelFreq[BAND_FM]);
}


/************************************************************************************************************************************/


/**
 * @brief  发指令
 * @param  mdl 模块[FM:32,AM:33,AUDIO:48,APPL:64]
 * @param  cmd 指令
 * @param  len 指令长度
 * @param  ... 指令内容
 */
void Set_Cmd(uint8_t mdl, uint8_t cmd, int len, ...)
{
	uint16_t temp;
	va_list vArgs;
	va_start(vArgs, len);
	uint8_t	str[17] = { mdl, cmd, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

	for (uint8_t i = 0; i < len; i++)
	{
		temp = va_arg(vArgs, uint32_t);
		str[2*i + 3] = (uint8_t)(temp >> 8);
		str[2*i + 4] = (uint8_t)(temp);
	}
	
	I2C_Transmit(DSP_I2C_WRITE, str, 2*len+3);

	va_end(vArgs);
}

/**
 * @brief  收信息
 * @param  mdl 模块[FM:32,AM:33,AUDIO:48,APPL:64]
 * @param  cmd 指令
 * @param  receive 接收信息数组
 * @param  len 信息长度
 */
void Get_Cmd(uint8_t mdl, uint8_t cmd, uint16_t *receive, uint8_t len)
{
	uint8_t tx[3] = { mdl,cmd,0x01 };
	uint8_t rx[16] = {0};
	
	I2C_Transmit(DSP_I2C_WRITE, tx, 3);
	delay_us(30);
	I2C_Receive(DSP_I2C_READ, rx, 2*len);

	for (uint8_t i = 0; i < len; i++)
	{
		receive[i] = ((uint16_t)rx[2 * i]) << 8;
		receive[i] |= rx[2 * i + 1];
	}

}

/**
 * @brief  发送DSP软件数据
 * @param  data 软件数据指针
 */
void DSP_WRITE_DATA(const uint8_t* data)
{
	uint8_t len;
	uint8_t *pa = (uint8_t *)data;	//指针复制
	for (;;)
	{
		len = *pa;
		pa++;
		if (!len)
			break;
		if (len & 0x80)
		{
			delay_ms(*pa);
			pa++;
		}
		else
		{
			I2C_Transmit(DSP_I2C_WRITE, pa, len);
			pa = pa + len;
		}
	}
}


/****************************************************************/


/**
 * @brief  设置音量
 * @param  vol 音量大小 0~32
 */
void SetVolume(uint8_t vol)
{
	uint8_t data = 0x80;
	if(bBASS)
		data |= 0x40;	//Set bit6 to 1
	else
		data &= 0xBF;	//Set bit6 to 0
	
	if(!bMuted)
	{
		if(vol>31)
		{
			data |= 0x20;  // Set Maximum Gain Bit(Bit5)
			data |= vol-1;
		}
		else
		{
			data |= vol;	//Set bit0-4
		}
	}
	I2C_Transmit(0x9A, &data, 1);
}


void AdjustVolume(int8_t dir)
{
	if((dir > 0 && nVolume < 32) || (dir < 0 && nVolume > 0))
		nVolume = nVolume + dir;
	SetVolume(nVolume);
}

/**
 * @brief  设置收音FIR滤波器带宽,默认参数13即236kHz
 * @param  f 带宽		[0-16] -> [自动,56,64,72,84,97,114,133,151,168,184,200,217,236,254,287,311]
 *					        [0-3]  -> [3,4,6,8]
 */
void SetFilter(int8_t f)
{
	if (nRFMode[nBandMode] == RFMODE_FM)
	{
		if (nFMFilter == 0)
			Set_Cmd(32, 10, 4, 1, 2360, 1000, 1000);	//自动带宽
		else
			Set_Cmd(32, 10, 4, 0, 10 * M_FMFilter[f], 1000, 1000);
	}
	else
		Set_Cmd(33, 10, 2, 0, 10 * M_AMFilter[f]);
}

void AdjustFilter(int8_t dir)
{
	if (nRFMode[nBandMode] == RFMODE_FM)
	{
		if(nFMFilter == 0 && dir == -1)
			return;
		nFMFilter = nFMFilter + dir;
		if(nFMFilter>16)
		{
			nFMFilter = 16;
			return;
		}
		SetFilter(nFMFilter);
	}
	else
	{
		if(nAMFilter == 0 && dir == -1)
			return;
		nAMFilter = nAMFilter + dir;
		if(nAMFilter>3)
		{
			nAMFilter = 3;
			return;
		}
		SetFilter(nAMFilter);
	}
	
}

/**
 * @brief  设置FM参数（频道均衡器,增强多径效应抑制器,去加重，立体声）
 */
void SetMphSuppression(void)
{
	if(bFMEMS)
		Set_Cmd(32, 20, 1, 1);
	else
		Set_Cmd(32, 20, 1, 0);
}

void SetChannelEqualizer(void)
{
	if(bFMCEQ)
		Set_Cmd(32, 22, 1, 1);
	else
		Set_Cmd(32, 22, 1, 0);
}

void SetDeemphasis(void)
{
	switch(nDeemphasis)	//去加重
	{
		case 0 : Set_Cmd(32, 31, 1, 0);break;
		case 1 : Set_Cmd(32, 31, 1, 500);break;
		case 2 : Set_Cmd(32, 31, 1, 750);break;
		default :Set_Cmd(32, 31, 1, 500);break;
	}
}

/***************************************************************************/

// weak -> strong default:2
void SetFMNoiseBlanker(uint8_t profile)
{
	switch(profile)
	{
		case 0:{ Set_Cmd(32,23,2,0,1000); };break;
		case 1:{ Set_Cmd(32,23,2,1,800 ); };break;
		case 2:{ Set_Cmd(32,23,2,1,1000); };break;
		case 3:{ Set_Cmd(32,23,2,1,1500); };break;
	}
}

// weak -> strong default:3
void SetAMNoiseBlanker(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(33,23,2,1,800);
			Set_Cmd(33,24,2,1,800);
		};break;
		case 1:{
			Set_Cmd(33,23,2,1,1000);
			Set_Cmd(33,24,2,1,1000);
		};break;
		case 2:{
			Set_Cmd(33,23,2,1,1200);
			Set_Cmd(33,24,2,1,1200);
		};break;
		case 3:{
			Set_Cmd(33,23,2,1,1500);
			Set_Cmd(33,24,2,1,1500);
		};break;
	}
}

// weak -> strong default:1
void SetFMSoftmute(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(32,40,4,120,500,10,20);
			Set_Cmd(32,42,3,0,150,220);  // level
			Set_Cmd(32,43,3,0,500,1000);  // usn
			Set_Cmd(32,44,3,0,500,1000);  // mph
			Set_Cmd(32,45,2,0,200);  // attenuation
		};break;
		case 1:{
			Set_Cmd(32,40,4,120,500,10,20);
			Set_Cmd(32,42,3,2,150,220);  // level
			Set_Cmd(32,43,3,0,500,1000);  // usn
			Set_Cmd(32,44,3,0,500,1000);  // mph
			Set_Cmd(32,45,2,1,200);  // attenuation
		};break;
		case 2:{
			Set_Cmd(32,40,4,120,500,10,20);
			Set_Cmd(32,42,3,2,250,220);  // level
			Set_Cmd(32,43,3,1,200,1000);  // usn
			Set_Cmd(32,44,3,1,300,1000);  // mph
			Set_Cmd(32,45,2,1,250);  // attenuation
		};break;
		case 3:{
			Set_Cmd(32,40,4,120,500,10,20);
			Set_Cmd(32,42,3,2,350,220);  // level
			Set_Cmd(32,43,3,1,150,1000);  // usn
			Set_Cmd(32,44,3,1,200,1000);  // mph
			Set_Cmd(32,45,2,1,300);  // attenuation
		};break;
	}
}

// weak -> strong default:2
void SetAMSoftmute(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(33,40,4,500,4000,100,500);
			Set_Cmd(33,41,4,0,210,120,260);  // mod
			Set_Cmd(33,42,3,0,280,250);  // level
			Set_Cmd(33,45,2,0,280);  // attenuation
		};break;
		case 1:{
			Set_Cmd(33,40,4,500,4000,100,500);
			Set_Cmd(33,41,4,1,210,120,260);  // mod
			Set_Cmd(33,42,3,2,280,250);  // level
			Set_Cmd(33,45,2,1,280);  // attenuation
		};break;
		case 2:{
			Set_Cmd(33,40,4,500,4000,100,500);
			Set_Cmd(33,41,4,1,280,120,320);  // mod
			Set_Cmd(33,42,3,2,320,280);  // level
			Set_Cmd(33,45,2,1,320);  // attenuation
		};break;
		case 3:{
			Set_Cmd(33,40,4,500,4000,100,500);
			Set_Cmd(33,41,4,1,320,120,380);  // mod
			Set_Cmd(33,42,3,2,380,300);  // level
			Set_Cmd(33,45,2,1,400);  // attenuation
		};break;
	}
}

// weak -> strong default:2
void SetFMHighcut(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(32,50,4,200,500,10,80);
			Set_Cmd(32,51,4,0,250,130,500);  // mod
			Set_Cmd(32,52,3,0,360,300);  // level
			Set_Cmd(32,53,3,0,150,200);  // noise
			Set_Cmd(32,54,3,0,120,160);  // mph
			Set_Cmd(32,55,2,0,2400);  // high lim max
			Set_Cmd(32,56,2,0,10000);  // high lim min
			Set_Cmd(32,57,2,0,100);  // low lim max
			Set_Cmd(32,58,2,0,20);  // low lim min
		};break;
		case 1:{
			Set_Cmd(32,50,4,200,500,10,80);
			Set_Cmd(32,51,4,0,250,130,500);  // mod
			Set_Cmd(32,52,3,3,360,300);  // level
			Set_Cmd(32,53,3,3,150,200);  // noise
			Set_Cmd(32,54,3,3,120,160);  // mph
			Set_Cmd(32,55,2,1,7000);  // high lim max
			Set_Cmd(32,56,2,0,10000);  // high lim min
			Set_Cmd(32,57,2,1,100);  // low lim max
			Set_Cmd(32,58,2,0,20);  // low lim min
		};break;
		case 2:{
			Set_Cmd(32,50,4,200,500,10,80);
			Set_Cmd(32,51,4,0,250,130,500);  // mod
			Set_Cmd(32,52,3,3,360,300);  // level
			Set_Cmd(32,53,3,3,150,200);  // noise
			Set_Cmd(32,54,3,3,120,160);  // mph
			Set_Cmd(32,55,2,1,2400);  // high lim max
			Set_Cmd(32,56,2,0,10000);  // high lim min
			Set_Cmd(32,57,2,1,100);  // low lim max
			Set_Cmd(32,58,2,0,20);  // low lim min
		};break;
		case 3:{
			Set_Cmd(32,50,4,200,500,10,80);
			Set_Cmd(32,51,4,1,250,130,500);  // mod
			Set_Cmd(32,52,3,3,480,250);  // level
			Set_Cmd(32,53,3,3,100,150);  // noise
			Set_Cmd(32,54,3,3,80,120);  // mph
			Set_Cmd(32,55,2,1,1500);  // high lim max
			Set_Cmd(32,56,2,1,7000);  // high lim min
			Set_Cmd(32,57,2,1,400);  // low lim max
			Set_Cmd(32,58,2,1,80);  // low lim min
		};break;
	}
}

// weak -> strong default:2
void SetAMHighcut(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(33,50,4,500,4000,100,500);
			Set_Cmd(33,51,4,0,250,130,500);  // mod
			Set_Cmd(33,52,3,0,470,200);  // level
			Set_Cmd(33,55,2,0,1500);  // high lim max
			Set_Cmd(33,56,2,0,6000);  // high lim min
			Set_Cmd(33,57,2,0,300);  // low lim max
			Set_Cmd(33,58,2,0,30);  // low lim min
		};break;
		case 1:{
			Set_Cmd(33,50,4,500,4000,100,500);
			Set_Cmd(33,51,4,0,250,130,500);  // mod
			Set_Cmd(33,52,3,2,470,200);  // level
			Set_Cmd(33,55,2,1,2300);  // high lim max
			Set_Cmd(33,56,2,1,6000);  // high lim min
			Set_Cmd(33,57,2,1,100);  // low lim max
			Set_Cmd(33,58,2,1,20);  // low lim min
		};break;
		case 2:{
			Set_Cmd(33,50,4,500,4000,100,500);
			Set_Cmd(33,51,4,1,300,130,500);  // mod
			Set_Cmd(33,52,3,2,520,200);  // level
			Set_Cmd(33,55,2,1,1800);  // high lim max
			Set_Cmd(33,56,2,1,4000);  // high lim min
			Set_Cmd(33,57,2,1,300);  // low lim max
			Set_Cmd(33,58,2,1,30);  // low lim min
		};break;
		case 3:{
			Set_Cmd(33,50,4,500,4000,100,500);
			Set_Cmd(33,51,4,1,400,130,500);  // mod
			Set_Cmd(33,52,3,1,580,200);  // level
			Set_Cmd(33,55,2,1,1350);  // high lim max
			Set_Cmd(33,56,2,1,2700);  // high lim min
			Set_Cmd(33,57,2,1,500);  // low lim max
			Set_Cmd(33,58,2,1,100);  // low lim min
		};break;
	}
}

// stereo -> mono default:2
void SetFMStereo(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(32,60,4,200,4000,20,80);
			Set_Cmd(32,61,4,0,210,90,500);  // mod
			Set_Cmd(32,62,3,0,460,240);  // level
			Set_Cmd(32,63,3,0,120,160);  // noise
			Set_Cmd(32,64,3,0,100,150);  //mph
			Set_Cmd(32,65,1,0);  // lim max
			Set_Cmd(32,66,2,0,400);  // lim min
		};break;
		case 1:{
			Set_Cmd(32,60,4,200,4000,20,80);
			Set_Cmd(32,61,4,0,210,90,500);  // mod
			Set_Cmd(32,62,3,3,300,240);  // level
			Set_Cmd(32,63,3,3,240,200);  // noise
			Set_Cmd(32,64,3,3,320,300);  //mph
			Set_Cmd(32,65,1,1);  // lim max
			Set_Cmd(32,66,2,0,400);  // lim min
		};break;
		case 2:{
			Set_Cmd(32,60,4,200,4000,20,80);
			Set_Cmd(32,61,4,0,210,90,500);  // mod
			Set_Cmd(32,62,3,3,420,240);  // level
			Set_Cmd(32,63,3,3,200,160);  // noise
			Set_Cmd(32,64,3,3,240,200);  //mph
			Set_Cmd(32,65,1,1);  // lim max
			Set_Cmd(32,66,2,0,400);  // lim min
		};break;
		case 3:{
			Set_Cmd(32,60,4,200,4000,20,80);
			Set_Cmd(32,61,4,1,210,90,500);  // mod
			Set_Cmd(32,62,3,3,480,240);  // level
			Set_Cmd(32,63,3,3,120,160);  // noise
			Set_Cmd(32,64,3,3,100,150);  //mph
			Set_Cmd(32,65,1,1);  // lim max
			Set_Cmd(32,66,2,0,400);  // lim min
		};break;
		case 4:{
			Set_Cmd(32,60,4,200,4000,20,80);
			Set_Cmd(32,61,4,1,210,90,500);  // mod
			Set_Cmd(32,62,3,3,540,240);  // level
			Set_Cmd(32,63,3,3,120,160);  // noise
			Set_Cmd(32,64,3,3,100,150);  //mph
			Set_Cmd(32,65,1,1);  // lim max
			Set_Cmd(32,66,2,2,400);  // lim min
		};break;
	}
}
// stereo -> mono default:2
void SetFMStereoHiBlend(uint8_t profile)
{
	switch(profile)
	{
		case 0:{
			Set_Cmd(32,70,4,120,500,80,160);
			Set_Cmd(32,71,4,0,240,120,670);  // mod
			Set_Cmd(32,72,3,0,600,240);  // level
			Set_Cmd(32,73,3,0,80,140);  // noise
			Set_Cmd(32,74,3,0,80,140);  // mph
			Set_Cmd(32,75,2,0,4000);  // level
			Set_Cmd(32,75,2,0,7000);  // level
		};break;
		case 1:{
			Set_Cmd(32,70,4,120,500,80,160);
			Set_Cmd(32,71,4,0,240,120,670);  // mod
			Set_Cmd(32,72,3,3,300,240);  // level
			Set_Cmd(32,73,3,3,240,240);  // noise
			Set_Cmd(32,74,3,3,240,240);  // mph
			Set_Cmd(32,75,2,1,7000);  // level
			Set_Cmd(32,75,2,0,7000);  // level
		};break;
		case 2:{
			Set_Cmd(32,70,4,120,500,80,160);
			Set_Cmd(32,71,4,0,240,120,670);  // mod
			Set_Cmd(32,72,3,3,400,240);  // level
			Set_Cmd(32,73,3,3,160,200);  // noise
			Set_Cmd(32,74,3,3,160,200);  // mph
			Set_Cmd(32,75,2,1,4000);  // level
			Set_Cmd(32,75,2,0,7000);  // level
		};break;
		case 3:{
			Set_Cmd(32,70,4,120,500,80,160);
			Set_Cmd(32,71,4,1,240,120,670);  // mod
			Set_Cmd(32,72,3,3,500,240);  // level
			Set_Cmd(32,73,3,3,80,140);  // noise
			Set_Cmd(32,74,3,3,80,140);  // mph
			Set_Cmd(32,75,2,1,3000);  // level
			Set_Cmd(32,75,2,1,7000);  // level
		};break;
		case 4:{
			Set_Cmd(32,70,4,120,500,80,160);
			Set_Cmd(32,71,4,1,240,120,670);  // mod
			Set_Cmd(32,72,3,3,600,240);  // level
			Set_Cmd(32,73,3,3,80,120);  // noise
			Set_Cmd(32,74,3,3,80,120);  // mph
			Set_Cmd(32,75,2,1,2700);  // level
			Set_Cmd(32,75,2,1,4000);  // level
		};break;
	}
}

/***************************************************************************/

void SetStereo(void)
{
	delay_ms(50);
	switch(nFMST)
	{
		case 0 : Set_Cmd(32,66,2,2,400);break;        //强制单声道
		case 1 : DSP_WRITE_DATA(FMST_INIT);break;     //普通立体声
		case 2 : DSP_WRITE_DATA(FMSI_L0_INIT);break;  //立体声提升L0
		case 3 : DSP_WRITE_DATA(FMSI_L1_INIT);break;  //立体声提升L1
		case 4 : DSP_WRITE_DATA(FMSI_L2_INIT);break;  //立体声提升L2
	}
}


/**
 * @brief  设置天线偏馈
 */
void SetBias(void)
{
	if(bBIAS)
	{
		Set_Cmd(33,12,1,180);	//Set_Antenna AM LNA gain reduction 18dB
		gpio_bit_set(GPIOA,GPIO_PIN_3);
	}
	else
	{
		gpio_bit_reset(GPIOA,GPIO_PIN_3);
		Set_Cmd(33,12,1,0);
	}
}


/**
 * @brief  调频，有短暂静音FM:32ms,AM:60ms
 * @param  freq FM[6500-10800] -> [65.00MHz-108.00MHz]
				AM{ 
					LW[144-288];
					MW[522-1710];
					SW[2300-27000];
				  }KHz
 * @return 1：传输超时，0：传输完成。
 */
void TuneFreq(uint16_t freq, uint8_t mode)
{
	Set_Cmd(32 + nRFMode[nBandMode], 1, 2, mode, freq);
}


void AdjustFreq(int8_t dir)
{
	nBandFreq[nBandMode]  = (uint16_t)(nBandFreq[nBandMode] + (dir * nBandStep[nBandMode][nFreqStep[nBandMode]]));
	if(nBandFreq[nBandMode] > nBandFMax[nBandMode])
		nBandFreq[nBandMode] = nBandFMax[nBandMode];
	else if(nBandFreq[nBandMode] < nBandFMin[nBandMode])
		nBandFreq[nBandMode] = nBandFMin[nBandMode];
	TuneFreq(nBandFreq[nBandMode], Preset);
}


/**
 * @brief  收集RF状态信息，写入到以下3个变量中
 * 		   nRSSI   : -20 - 120dBuV RF输入信号强度
 * 		   bSTIN   : 立体声指示 0:单声道 1:立体声
 * 		   nSNR    : 信噪比 dB
 * 		   nWAM    : 多径效应 %
 * 		   nOffset : 频偏 kHz
 */
void GetRFStatReg(uint8_t way)
{
	uint16_t sts[5];
	Get_Cmd(32 + nRFMode[nBandMode], 128+way, sts, 5);
	bAFOK = (sts[0]&0x8000) >> 15;
	nQSR = (sts[0]&0x3FF) / 10;
	nRSSI = sts[1] / 10;
	nUSN = sts[2] / 10;
	if(nRFMode[nBandMode] == RFMODE_FM)
		nWAM = sts[3] / 10;
	else
		nWAM = sts[3];
	nOffset = sts[4] / 10;
	
//	if (nRFMode[nBandMode] == RFMODE_FM)  // In FM mode, SNR is NOT calibrated accurately. For reference only
//		nSNR = (int)(0.46222375 * (float)nRSSI - 0.082495118 * (float)REG_USN) + 10;  // Emprical formula
//	else  // AM
//		nSNR = -((int8_t)REG_USN);
}


bool IsStereo(void)
{
	uint16_t temp;
	if(nRFMode[nBandMode] == RFMODE_AM)
	{
		bSTIN = false;
		return bSTIN;
	}
	else
	{
		Get_Cmd(32 + nRFMode[nBandMode], 133, &temp, 1);
		bSTIN = (temp >> 15) & 1;
		return bSTIN;
	}
}

bool IsSigOK(void)
{
	if (nRFMode[nBandMode] == RFMODE_FM)
	{
		if(nATSMode == 1)	// Fast FM Judge
		{
			delay_ms(5);  // Reliable RSSI, First USN,WAM,Offset
			GetRFStatReg(Status);
			if(nQSR < 4)
			{
				delay_ms(2);
				GetRFStatReg(Status);
			}
			if(nRSSI < nLowSig || nUSN > 33 || nWAM > 33)
				return false;
			
			delay_ms(32);  // Reliable Status
			GetRFStatReg(Status);
			if(nQSR < 32)
			{
				delay_ms(33-nQSR);
				GetRFStatReg(Status);
			}
			IsStereo();
			if (bSTIN == true && nRSSI >= 12)
				return true;
			else if (nRSSI >= nLowSig && nUSN < 20 && nWAM < 23 && (nOffset < 8 && nOffset > -8))
				return true;
		}
		else if(nATSMode == 0)	// Slow FM Judge
		{
			delay_ms(35);  // Reliable Status
			GetRFStatReg(Status);
			if(nQSR < 32)
			{
				delay_ms(35-nQSR);
				GetRFStatReg(Status);
			}
			IsStereo();
			if (bSTIN == true && nRSSI >= 12)
				return true;
			else if (nRSSI >= nLowSig && nUSN < 20 && nWAM < 23 && (nOffset < 8 && nOffset > -8))
				return true;
		}
		else if(nATSMode == 2)	// AF FM Judge
		{
			delay_ms(10);
			GetRFStatReg(Data);
			if(bAFOK == true)
			{
				if(nRSSI >= nLowSig && nUSN < 20 && nWAM < 23 && (nOffset < 8 && nOffset > -8))
					return true;
			}
		}
	}
	else	// AM
	{
		if(nATSMode != 0)	// Fast AM Judge
		{
			delay_ms(9);  // Reliable Offset, First RSSI,USN,WAM
			GetRFStatReg(Status);
			if(nQSR < 8)
			{
				delay_ms(2);
				GetRFStatReg(Status);
			}
			if(nOffset < -3 || nOffset > 3 || nUSN > 50)
				return false;
			
			delay_ms(32);  // Reliable Status
			GetRFStatReg(Status);
			if(nQSR < 32)
			{
				delay_ms(33-nQSR);
				GetRFStatReg(Status);
			}
			if (nRSSI >= nLowSig+10 && nUSN < 35 && (nOffset <= 2 && nOffset >= -2))
				return true;
		}
		else	// Slow AM Judge
		{
			delay_ms(35);  // Reliable Status
			GetRFStatReg(Status);
			if(nQSR < 32)
			{
				delay_ms(35-nQSR);
				GetRFStatReg(Status);
			}
			if (nRSSI >= nLowSig+10 && nUSN < 35 && (nOffset <= 3 && nOffset >= -3))
				return true;
			delay_ms(5);
			GetRFStatReg(Status);
			if (nRSSI >= nLowSig+10 && nUSN < 25 && (nOffset <= 2 && nOffset >= -2))
				return true;
		}
	}
	return false;
}


void SearchCH(int8_t dir)
{
	bSeek = true;
	uint16_t temp = nBandFreq[nBandMode];
	bool CHQ = false;
	
	if(nATSMode != 2 || nBandMode != BAND_FM)
	{
		bMuted = true;
		SetVolume(nVolume);
		if (nRFMode[nBandMode] == RFMODE_FM)
			SetFilter(9);
		else
			SetFilter(1);
	}
	
	while(!CHQ)
	{
		//show animation
		GUI_SeekDIR(dir);
		if(lcode!=0)	//Rotate to abort action
		{
			lcode = 0;
			nBandFreq[nBandMode] = temp;
			break;
		}
		temp = temp + (dir * nBandStepATS[nBandMode]);
		if(temp>nBandFMax[nBandMode] || temp<nBandFMin[nBandMode])
		{
			break;
		}
		if(nATSMode == 2 && nBandMode == BAND_FM)
		{
			TuneFreq(temp, AF_Update);
			delay_ms(100);
		}
		else
			TuneFreq(temp, Search);
		CHQ = IsSigOK();
		if(CHQ)
			nBandFreq[nBandMode] = temp;
	}
	
	//搜到电台、中止或到达波段边缘都从这里退出
	TuneFreq(nBandFreq[nBandMode], Preset);
	GUI_Main(nBandFreq[nBandMode], nBandMode, nBandStep[nBandMode][nFreqStep[nBandMode]], nFMFilter, nAMFilter, nRSSI, bBIAS, BAT_Volt, nVolume, bSTIN, bMuted, nBandCh[nBandMode], bFilterSel, &sRDSData, true);
	
	if(nATSMode != 2 || nBandMode != BAND_FM)
	{
		if (nRFMode[nBandMode] == RFMODE_FM)
			SetFilter(nFMFilter);
		else
			SetFilter(nAMFilter);
		bMuted = false;
		SetVolume(nVolume);
	}
	bSeek = false;
}

void SearchAllCH()
{
	uint8_t ch[5] = {0};
	
	uint8_t j = 0;
	uint16_t i = 0;
	uint16_t temp = 0;
	uint16_t fmin = 0;
	uint16_t fmax = 0;
	bool CHQ = false;
	bSeek = true;
	bMuted = true;
	SetVolume(nVolume);
	nBandChNum[nBandMode] = 0;
	SetFilter(1);
	
	GUI_SeekALL(nBandFMin[nBandMode],nBandFMax[nBandMode],nBandFMin[nBandMode],nBandChNum[nBandMode],true);
	
	if(nBandMode == BAND_SW && nATSMode != 0)
	{
		for(j = 0;j<14;j++)
		{
			temp = nFastATS[j][0];
			for(i = 0;i<=(nFastATS[j][1]-nFastATS[j][0])/nBandStepATS[nBandMode];i++)
			{
				TuneFreq(temp, Search);
				CHQ = IsSigOK();
				if(CHQ)
				{
					nChannelFreq[nBandMode][nBandChNum[nBandMode]] = temp;
					nBandChNum[nBandMode]++;
					CHQ = false;
				}
				GUI_SeekALL(nFastATS[0][0],nFastATS[13][1],temp,nBandChNum[nBandMode],false);
				BackgroundTask();
				temp = temp + nBandStepATS[nBandMode];
				
				if(Mkey != 0 || nBandChNum[nBandMode] == nBandChMax[nBandMode])	//手动退出或存满
					break;
			}
			
			if(Mkey != 0 || nBandChNum[nBandMode] == nBandChMax[nBandMode])	//手动退出或存满
			{
				break;
			}
		}
	}
	else
	{
		if(nBandMode == BAND_FM)
		{
			fmin = nFMATSFmin,fmax = nFMATSFmax;
		}
		else if(nBandMode == BAND_MW && nBandStepATS[BAND_MW] == 10)
		{
			fmin = 530,fmax = 1710;
		}
		else
		{
			fmin = nBandFMin[nBandMode],fmax = nBandFMax[nBandMode];
		}
		temp = fmin;
		for(i = 0;i<=(fmax-fmin)/nBandStepATS[nBandMode];i++)
		{
			TuneFreq(temp, Search);
			CHQ = IsSigOK();
			if(CHQ)
			{
				nChannelFreq[nBandMode][nBandChNum[nBandMode]] = temp;
				nBandChNum[nBandMode]++;
				CHQ = false;
			}
			GUI_SeekALL(fmin,fmax,temp,nBandChNum[nBandMode],false);
			BackgroundTask();
			temp = temp + nBandStepATS[nBandMode];
			
			if(Mkey != 0 || nBandChNum[nBandMode] == nBandChMax[nBandMode])	//手动退出或存满
			{
				break;
			}
		}
	}
	nBandCh[nBandMode] = 0;
	
	if (nRFMode[nBandMode] == RFMODE_FM)
		SetFilter(nFMFilter);
	else
		SetFilter(nAMFilter);
	TuneFreq(nBandFreq[nBandMode], Preset);
	bMuted = false;
	SetVolume(nVolume);
	bSeek = false;
	if(Mkey != 0)
		DispString(8, 92, "STOP", &Font8);
	else
		DispString(8, 92, "DONE", &Font8);
	Lkey = 0;
	lcode = 0;
	Mkey = 0;
	Dkey = 0;
	Ukey = 0;
	Okey = 0;
}

void GoChannel(int8_t dir)
{
	int8_t index = 0;
	uint8_t flag = 0;
	if(nBandChNum[nBandMode] != 0)	//有台记录
	{
		if(dir>0)
		{
			for(index = 0; index<nBandChNum[nBandMode]; index++)
			{
				if(nChannelFreq[nBandMode][index] > nBandFreq[nBandMode])
				{
					nBandCh[nBandMode] = index;
					flag = 1;
					break;
				}
			}
			if(flag == 0)
			{
				nBandCh[nBandMode] = 0;
			}
		}
		else
		{
			for(index = nBandChNum[nBandMode]-1; index>=0; index--)
			{
				if(nChannelFreq[nBandMode][index] < nBandFreq[nBandMode])
				{
					nBandCh[nBandMode] = index;
					flag = 1;
					break;
				}
			}
			if(flag == 0)
			{
				nBandCh[nBandMode] = nBandChNum[nBandMode]-1;
			}
		}
		
		
		
		
		/*
		if(nBandCh[nBandMode] == 0 && dir == -1)
			nBandCh[nBandMode] = nBandChNum[nBandMode] - 1;
		else if(nBandCh[nBandMode] == (nBandChNum[nBandMode] - 1) && dir == 1)
			nBandCh[nBandMode] = 0;
		else
			nBandCh[nBandMode] = nBandCh[nBandMode] + dir;
		*/
		
		nBandFreq[nBandMode] = nChannelFreq[nBandMode][nBandCh[nBandMode]];
		if(nBandMode == BAND_FM)
			TuneFreq(nBandFreq[nBandMode], Jump);
		else
			TuneFreq(nBandFreq[nBandMode], Preset);
		
	}
}


bool AddChannel(void)
{
	if(nBandChNum[nBandMode] >= nBandChMax[nBandMode])
		return false;	//full
	if(nBandChNum[nBandMode] == 0)
	{
		nChannelFreq[nBandMode][0] = nBandFreq[nBandMode];
		nBandChNum[nBandMode]++;
		nBandCh[nBandMode] = 0;
		EEPROM_Save_Channel();
		return true;
	}
	
	uint8_t i = 0;
	for(i = nBandChNum[nBandMode] - 1;i >= 0;i--)
	{
		
		if(nBandFreq[nBandMode]==nChannelFreq[nBandMode][i])
		{
			nBandCh[nBandMode] = i;
			return true;	//same
		}
		else if(nBandFreq[nBandMode]<nChannelFreq[nBandMode][i])
			nChannelFreq[nBandMode][i+1] = nChannelFreq[nBandMode][i];	//后移
		else if(nBandFreq[nBandMode]>nChannelFreq[nBandMode][i])
		{
			nChannelFreq[nBandMode][i+1] = nBandFreq[nBandMode];
			nBandCh[nBandMode] = i+1;
			break;
		}
		if(i == 0)
		{
			nChannelFreq[nBandMode][i] = nBandFreq[nBandMode];
			nBandCh[nBandMode] = i;
			break;
		}
	}
	nBandChNum[nBandMode]++;
	EEPROM_Save_Channel();
	return true;
}

// index 1--nBandChNum[nBandMode]
bool DeleteChannel(uint8_t index)
{
	if(nBandChNum[nBandMode] == 0)	//empty memory
		return false;
	if(index > nBandChNum[nBandMode])	//index out of range
		return false;
	
	nChannelFreq[nBandMode][index-1] = 0;
	for(uint8_t i = index-1;i<nBandChNum[nBandMode]-1;i++)
	{
		nChannelFreq[nBandMode][i] = nChannelFreq[nBandMode][i+1];
	}
	nBandChNum[nBandMode]--;
	EEPROM_Save_Channel();
	return true;
}

void SetLevelOffset()
{
	Set_Cmd(32, 39, 1, nLevelOffset*10);
	Set_Cmd(33, 39, 1, nLevelOffset*10);
}


/**
 * @brief  设置音频输入
 * @param  source 音源
									0 -> 模拟广播
									1 -> 正弦波发生器
 */
void SetAudioInput(uint8_t source)
{
	switch(source)
	{
		case 0 : Set_Cmd(48,12,1,0);break;		//radio(default)
		case 1 : Set_Cmd(48,12,1,240);break;	//wave generator
	}
}


/**
 * @brief  设置音频输出
 * @param  device 输出路径选择
									33  -> I2S输出
									128 -> DAC输出
 * @param  source 输出源选择，默认音频处理器就可以
									4   -> 模拟广播
									32  -> I2S输入
									224 -> 音频处理器（默认）
									240 -> 波形发射器
 * @return 1：传输超时，0：传输完成。
 */
void SetAudioOutput(uint16_t device, uint16_t source)
{
	Set_Cmd(48, 13, 2, device, source);
}

void SetDACOutput()
{
	Set_Cmd(32, 85, 1, nAudioSource);
}

void SetAudioGain()
{
	Set_Cmd(48, 10, 1, nAudioGain*10);
}

/**
 * @brief  设置正弦波发射器
 * @param  mode   模式
									0 -> 正弦信号关闭
									1 -> CH1输出到左声道
									2 -> CH2输出到右声道
									3 -> CH1输出到左声道，CH2输出到右声道
									4 -> CH1输出到左、右声道
									5 -> CH2输出到左、右声道
									6 -> CH1+CH2输出到左、右声道
 * @param  chxf   CHx频率	[10 - 20000]Hz
 * @param  chxa   CHx振幅	[-300 - 0]*0.1dB
 */
void SetWaveGen(uint16_t mode,uint16_t ch1f, int16_t ch1a, uint16_t ch2f, int16_t ch2a)
{
	if(mode > 6)
		return;
	if(mode >= 4)
		mode++;
	Set_Cmd(48, 24, 6, mode, 0,ch1a,ch1f,ch2a,ch2f);
}


void SetI2S(uint8_t mode)
{
	switch(mode)
	{
		case 0 : 	Set_Cmd(48, 22, 5, 32, 0, 32, 0, 4410);break;	//I2S关闭（默认）
		case 1 : 	Set_Cmd(48, 22, 5, 32, 1, 32, 0, 4410);break;	//I2S输入
		case 2 : 	Set_Cmd(48, 22, 5, 33, 2, 32, 256, 4410);break;	//I2S输出
	}
}

void Get_RDS(struct RDSBuffer *rds)
{
	uint16_t sts[6];
	
	if(nRSSI < 20 || nBandMode != BAND_FM)
		return;
	
	Get_Cmd(32, 130, sts, 1);
	rds->status  = sts[0];
	if( ((rds->status & 0x8000) != 0) && ((rds->status & 0x2000) == 0) )
	{
		Get_Cmd(32, 131, sts, 6);
		rds->status  = sts[0];
		rds->block_A = sts[1];
		rds->block_B = sts[2];
		rds->block_C = sts[3];
		rds->block_D = sts[4];
		rds->error   = sts[5];
		DecodeRDS(rds);
	}
	
}

/*
	id	[0,14,1,9,3]
	 - 0  :Not TEF668X Lithio series
	 - 14 :TEF6686 Lithio
	 - 1  :TEF6687 Lithio FMSI
	 - 9  :TEF6688 Lithio DR
	 - 3  :TEF6689 Lithio FMSI DR
	hw1  major hardware version
	hw2  minor hardware version
	sw1  major software version
	sw2  minor software version
*/
void GetTunerID(uint8_t *id, uint8_t *hw1, uint8_t *hw2, uint8_t *sw1, uint8_t *sw2)
{
	uint16_t str[3];
	uint8_t tmp = 0;
	Get_Cmd(64,130,str,3);
	tmp = (uint8_t)(str[0]>>8);
	if(tmp != 9)
		*id = 0;
	else
		*id = (uint8_t)(str[0]);
	
	*hw1 = (uint8_t)(str[1]>>8);
	*hw2 = (uint8_t)(str[1]);
	*sw1 = (uint8_t)(str[2]>>8);
	*sw2 = (uint8_t)(str[2]);
}

/**
 * @brief  TEF6686低功耗模式
					 可以通过TuneFreq()退出
 */
void TunerSleep(void)
{
	Set_Cmd(64,1,1,1);
}


/**
 * @brief  TEF6686初始化
 */
void TunerInit(void)
{
	uint16_t status;
	uint8_t t1, t3;
	delay_ms(20);
	
	bMuted = true;
	SetVolume(0);
	
	if(EEPROM_Dump_Setting())
	{
		if(tuner_hw == 1 && tuner_sw == 2)
			DSP_WRITE_DATA(DSP_INIT_V102);
		else if(tuner_hw == 2 && tuner_sw == 5)
			DSP_WRITE_DATA(DSP_INIT_V205);
		else
			DSP_WRITE_DATA(DSP_INIT_V102);
	}
	else
	{
		DSP_WRITE_DATA(DSP_INIT);
		GetTunerID(&tuner_id, &tuner_hw, &t1, &tuner_sw, &t3);
		EEPROM_Save_Setting();
		if(tuner_hw == 1 && tuner_sw == 2)
			DSP_WRITE_DATA(DSP_INIT_V102);
		else if(tuner_hw == 2 && tuner_sw == 5)
			DSP_WRITE_DATA(DSP_INIT_V205);
		else
			DSP_WRITE_DATA(DSP_INIT_V102);
	}
	
	DSP_WRITE_DATA(DSP_CONFIG);
	
	EEPROM_Dump_Channel();
	
  //rtc set alarm to 5min
	rtc_set_osc(irc40k_value);
	rtc_set_time(0);
	rtc_set_alarm(3600*0 + 60*5 + 1*0);
	
	// RF Setting
	SetFilter(nFMFilter);
  TuneFreq(nBandFreq[nBandMode], Preset);
	SetStereo();
	SetMphSuppression();
	SetChannelEqualizer();
	SetDeemphasis();
	
	// Advance Setting
	SetAMNoiseBlanker(nAMNB);
	SetAMSoftmute(nAMSM);
	SetAMHighcut(nAMHC);
	SetFMNoiseBlanker(nFMNB);
	SetFMSoftmute(nFMSM);
	SetFMHighcut(nFMHC);
	SetFMStereo(nFMSC);
	SetFMStereoHiBlend(nFMSB);
	
	// Audio Setting
	SetAudioInput(0);
	SetAudioOutput(128, 224);
	SetDACOutput();
	SetAudioGain();
	bMuted = false;
	SetVolume(nVolume);
	Set_Cmd(48, 11, 1, 0);	//Mute disable
	
	SetLevelOffset();
	
	// Analog Setting
	DAC_Start(RFSIG_CH);
	
	DispBias(nLCDBias);
	DispFrame(nLCDFps);
	DispInverse(bLCDInv);
	DispContrast(nContrast);
	DispBacklight(nBL);
	nBLTimeCount = nBLTime;
	
	lastA1 = gpio_input_bit_get(GPIOB,GPIO_PIN_7);
	lastA2 = gpio_input_bit_get(GPIOC,GPIO_PIN_11);
	
	GUI_Main(nBandFreq[nBandMode], nBandMode, nBandStep[nBandMode][nFreqStep[nBandMode]], nFMFilter, nAMFilter, nRSSI, bBIAS, BAT_Volt, nVolume, bSTIN, bMuted, nBandCh[nBandMode], bFilterSel, &sRDSData, true);
	delay_ms(5);
}

/******************************************************************************/
void FuncWaveGen()
{
	uint8_t WaveSel = 1;
	uint8_t AmpSel = 0;
	uint16_t multiple = 1;
	
	uint8_t OutputMode = 0;
	static int16_t ch1f = 1000;
	static int16_t ch2f = 1000;
	static int16_t  ch1a = -100;
	static int16_t  ch2a = -100;
	
	GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, true);
	SetAudioInput(1);
	
	while(1)
	{
		BackgroundTask();
		if(Ukey != 0)
		{
			WaveSel--;
			Ukey = 0;
			if(WaveSel == 0)
				WaveSel = 3;
			GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, false);
		}
		if(Dkey != 0)
		{
			WaveSel++;
			Dkey = 0;
			if(WaveSel == 4)
				WaveSel = 1;
			GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, false);
		}
		if(Okey != 0)
		{
			Okey = 0;
			if(AmpSel == 0)
				AmpSel = 1;
			else
				AmpSel = 0;
			GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, true);
		}
		if(Lkey != 0)
		{
			Lkey = 0;
			multiple = multiple*10;
			if(multiple == 1000)
				multiple = 1;
			GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, true);
		}
		
		if(lcode != 0)
		{
			switch(WaveSel)
			{
				case 1:{	// Mode Selection
					if((OutputMode == 0 && lcode == -1) || (OutputMode == 6 && lcode == 1))
						break;
					OutputMode = OutputMode + lcode;
					SetWaveGen(OutputMode, ch1f, ch1a, ch2f, ch2a);
					GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, true);
				};break;
				case 2:{	// Channel 1
					if(AmpSel == 0)  // Frequency
					{
						if((ch1f == 10 && lcode == -1) || (ch1f == 20000 && lcode == 1))
							break;
						ch1f = ch1f + lcode*multiple;
						if(ch1f < 10)
							ch1f = 10;
						else if(ch1f > 20000)
							ch1f = 20000;
						SetWaveGen(OutputMode, ch1f, ch1a, ch2f, ch2a);
					}
					else
					{
						if((ch1a == -300 && lcode == -1) || (ch1a == 0 && lcode == 1))
							break;
						ch1a = ch1a + lcode*multiple;
						if(ch1a < -300)
							ch1a = -300;
						else if(ch1a > 0)
							ch1a = 0;
						SetWaveGen(OutputMode, ch1f, ch1a, ch2f, ch2a);
					}
					GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, false);
				};break;
				case 3:{	// Channel 2
					if(AmpSel == 0)  // Frequency
					{
						if((ch2f == 10 && lcode == -1) || (ch2f == 20000 && lcode == 1))
							break;
						ch2f = ch2f + lcode*multiple;
						if(ch2f < 10)
							ch2f = 10;
						else if(ch2f > 20000)
							ch2f = 20000;
						SetWaveGen(OutputMode, ch1f, ch1a, ch2f, ch2a);
					}
					else
					{
						if((ch2a == -300 && lcode == -1) || (ch2a == 0 && lcode == 1))
							break;
						ch2a = ch2a + lcode*multiple;
						if(ch2a < -300)
							ch2a = -300;
						else if(ch2a > 0)
							ch2a = 0;
						SetWaveGen(OutputMode, ch1f, ch1a, ch2f, ch2a);
					}
					GUI_WaveGen(WaveSel, AmpSel, multiple, OutputMode, ch1f, ch1a, ch2f, ch2a, false);
				};break;
				default:break;
			}
			lcode = 0;
		}
		
		if(Mkey != 0)
		{
			SetAudioInput(0);
			flush_key();
			break;
		}
	}
}


void MenuDisplay()
{
	uint8_t DispSel = 1;
	GUI_Menu_Display(DispSel, nBL, nBLTime, nContrast, nBLBaseline, nLCDBias, nLCDFps, bLCDInv, true);
	
	while(1)
	{
		BackgroundTask();
		if(Ukey != 0)
		{
			DispSel--;
			Ukey = 0;
			if(DispSel == 0)
				DispSel = 7;
			GUI_Menu_Display(DispSel, nBL, nBLTime, nContrast, nBLBaseline, nLCDBias, nLCDFps, bLCDInv, false);
		}
		if(Dkey != 0)
		{
			DispSel++;
			Dkey = 0;
			if(DispSel == 8)
				DispSel = 1;
			GUI_Menu_Display(DispSel, nBL, nBLTime, nContrast, nBLBaseline, nLCDBias, nLCDFps, bLCDInv, false);
		}
		
		if(lcode != 0)
		{
			switch(DispSel)
			{
				case 1 :{	// 亮度
					if((nBL == 0 && lcode == -1) || (nBL >= 100 && lcode == 1))
						break;
					nBL = nBL + lcode;
					DispBacklight(nBL);
				};break;
				case 2 :{	// 直流偏移
					if((nBLBaseline == 0 && lcode == -1) || (nBLBaseline >= 999 && lcode == 1))
						break;
					nBLBaseline = nBLBaseline + lcode;
					DispBacklight(nBL);
				};break;
				case 3 :{	// 背光时间
					if((nBLTime == 0 && lcode == -1) || (nBLTime == 600 && lcode == 1))
						break;
					nBLTime = nBLTime + lcode * 50;
				};break;
				case 4 :{	// 对比度
					if((nContrast <= 4 && lcode == -1) || (nContrast >= 223 && lcode == 1))
						break;
					nContrast = nContrast + lcode;
					DispContrast(nContrast);
				};break;
				case 5 :{	// 偏压比
					if((nLCDBias == 0 && lcode == -1) || (nLCDBias ==3 && lcode == 1))
						break;
					nLCDBias = nLCDBias + lcode;
					DispBias(nLCDBias);
				};break;
				case 6 :{	// 扫描速率
					if((nLCDFps == 0 && lcode == -1) || (nLCDFps ==3 && lcode == 1))
						break;
					nLCDFps = nLCDFps + lcode;
					DispFrame(nLCDFps);
				};break;
				case 7 :{	// 反转显示
					bLCDInv = !bLCDInv;
					DispInverse(bLCDInv);
				};break;
			}
			lcode = 0;
			GUI_Menu_Display(DispSel, nBL, nBLTime, nContrast, nBLBaseline, nLCDBias, nLCDFps, bLCDInv, false);
		}
		
		if(Okey != 0)
		{
			Okey = 0;
			if(DispSel == 2 && nBLBaseline>500)
				nBLBaseline = 0;
			else if(DispSel == 2 && nBLBaseline<=500)
				nBLBaseline = 540;
		}
		
		if(Lkey != 0)
		{
			Lkey = 0;
		}
		
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
	
}

void MenuAudio()
{
	uint8_t AudioSel = 1;
	GUI_Menu_Audio(AudioSel, bFMEMS, bFMCEQ, nDeemphasis, nFMST, nAudioSource, nAudioGain, bBASS, true);
	while(1)
	{
		BackgroundTask();
		if(Ukey != 0)
		{
			AudioSel--;
			Ukey = 0;
			if(AudioSel == 0)
				AudioSel = 8;
			GUI_Menu_Audio(AudioSel, bFMEMS, bFMCEQ, nDeemphasis, nFMST, nAudioSource, nAudioGain, bBASS, false);
		}
		if(Dkey != 0)
		{
			AudioSel++;
			Dkey = 0;
			if(AudioSel == 9)
				AudioSel = 1;
			GUI_Menu_Audio(AudioSel, bFMEMS, bFMCEQ, nDeemphasis, nFMST, nAudioSource, nAudioGain, bBASS, false);
		}
		
		if(lcode != 0)
		{
			switch(AudioSel)
			{
				case 1:{	// FM增强
					bFMEMS = !bFMEMS;
					SetMphSuppression();
				};break;
				case 2:{	// FM增强
					bFMCEQ = !bFMCEQ;
					SetChannelEqualizer();
				};break;
				case 3:{	// FM去加重
					if((nDeemphasis == 0 && lcode == -1) || (nDeemphasis == 2 && lcode == 1))
						break;
					nDeemphasis = nDeemphasis + lcode;
					SetDeemphasis();
				};break;
				case 4:{	// FM立体声
					if((nFMST == 0 && lcode == -1) || (nFMST == 4 && lcode == 1))
						break;
					nFMST = nFMST + lcode;
					SetStereo();
				};break;
				case 5:{
					if(nAudioSource)
						nAudioSource = 0;
					else
						nAudioSource = 1;
					SetDACOutput();
				};break;
				case 6:{
					if((nAudioGain <= -40 && lcode == -1) || (nAudioGain >= 24 && lcode == 1))
						break;
					nAudioGain = nAudioGain + lcode;
					SetAudioGain();
				};break;
				case 7:{	// BassMax
					if(bBASS)
						bBASS = false;
					else
						bBASS = true;
					SetVolume(nVolume);
				};break;
				default:break;
			}
			lcode = 0;
			GUI_Menu_Audio(AudioSel, bFMEMS, bFMCEQ, nDeemphasis, nFMST, nAudioSource, nAudioGain, bBASS, false);
		}
		
		if(Okey != 0)	//sinwave gen
		{
			Okey = 0;
			if(AudioSel == 8)
			{
				FuncWaveGen();
				GUI_Menu_Audio(AudioSel, bFMEMS, bFMCEQ, nDeemphasis, nFMST, nAudioSource, nAudioGain, bBASS, true);
			}
		}
		
		if(Lkey != 0)
		{
			Lkey = 0;
		}
		
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
	
}

void MenuTune()
{
	uint8_t TuneSel = 1;
	GUI_Menu_Tune(TuneSel, nATSMode, nLowSig, nFMATSFmin, nFMATSFmax, bBIAS, nLevelOffset, nBandStepATS[BAND_MW], true);
	while(1)
	{
		BackgroundTask();
		if(Ukey != 0)
		{
			TuneSel--;
			Ukey = 0;
			if(TuneSel == 0)
				TuneSel = 8;
			GUI_Menu_Tune(TuneSel, nATSMode, nLowSig, nFMATSFmin, nFMATSFmax, bBIAS, nLevelOffset, nBandStepATS[BAND_MW], false);
		}
		if(Dkey != 0)
		{
			TuneSel++;
			Dkey = 0;
			if(TuneSel == 9)
				TuneSel = 1;
			GUI_Menu_Tune(TuneSel, nATSMode, nLowSig, nFMATSFmin, nFMATSFmax, bBIAS, nLevelOffset, nBandStepATS[BAND_MW], false);
		}
		
		if(lcode != 0)
		{
			switch(TuneSel)
			{
				case 1:{	// ATS MODE
					if((nATSMode <= 0 && lcode == -1) || (nATSMode >= 2 && lcode == 1))
						break;
					nATSMode = nATSMode + lcode;
				};break;
				case 2:{	// LowSig
					if((nLowSig <= 5 && lcode == -1) || (nLowSig >= 40 && lcode == 1))
						break;
					nLowSig = nLowSig + lcode;
				};break;
				case 3:{
					if((nFMATSFmin <= 6500 && lcode == -1) || (nFMATSFmin >= nFMATSFmax-100 && lcode == 1))
						break;
					nFMATSFmin = nFMATSFmin + lcode * 100;
				};break;
				case 4:{
					if((nFMATSFmax <= nFMATSFmin+100 && lcode == -1) || (nFMATSFmax >= 10800 && lcode == 1))
						break;
					nFMATSFmax = nFMATSFmax + lcode * 100;
				};break;
				case 5:{	// BIAS
					bBIAS = !bBIAS;
					SetBias();
				};break;
				case 6:{
					if((nLevelOffset <= -48 && lcode == -1) || (nLevelOffset >= 15 && lcode == 1))
						break;
					nLevelOffset = nLevelOffset + lcode;
					SetLevelOffset();
				};break;
				case 7:{
					if(nBandStepATS[BAND_MW] == 9)
					{
						nBandStepATS[BAND_MW] = 10;
						nBandStep[BAND_MW][1] = 10;
					}
					else
					{
						nBandStepATS[BAND_MW] = 9;
						nBandStep[BAND_MW][1] = 9;
					}
				};break;
				default:break;
			}
			lcode = 0;
			GUI_Menu_Tune(TuneSel, nATSMode, nLowSig, nFMATSFmin, nFMATSFmax, bBIAS, nLevelOffset, nBandStepATS[BAND_MW], false);
		}
		
		if(Okey != 0)	// SEEK CH
		{
			Okey = 0;
			if(TuneSel == 8)
			{
				SearchAllCH();
				EEPROM_Save_Channel();
			}
		}
		
		if(Lkey != 0)
			Lkey = 0;
		
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
	
}

//没有存台时的提示，按MENU键返回
static void MenuMemoryEmpty(void)
{
	DispFill(1,1,192,64,0);
	DispString(1,9,"Empty Memory!",&Font8);
	DispString(3,9,"Searching at Tuning Submenu",&Font8);
	DispString(5,9,"Press Menu Key to Exit...",&Font8);
	while(Mkey == 0)
		BackgroundTask();
	flush_key();
}

//试听第index个台，index从1开始。Jump模式只适用于FM
static void MenuMemoryTune(uint8_t index)
{
	TuneFreq(nChannelFreq[nBandMode][index-1], (nBandMode == BAND_FM) ? Jump : Preset);
}

void MenuMemory()
{
	uint8_t MemSel = 1;
	if(nBandChNum[nBandMode] == 0)
	{
		MenuMemoryEmpty();
		return;
	}
	GUI_Menu_Memory(MemSel, nBandMode, nBandChNum[nBandMode], nChannelFreq[nBandMode], true);
	MenuMemoryTune(MemSel);
	while(1)
	{
		BackgroundTask();
		if(lcode != 0)
		{
			MemSel = MemSel + lcode;
			if(MemSel == 0)
				MemSel = 1;
			else if(MemSel > nBandChNum[nBandMode])
				MemSel = nBandChNum[nBandMode];
			lcode = 0;
			MenuMemoryTune(MemSel);
			GUI_Menu_Memory(MemSel, nBandMode, nBandChNum[nBandMode], nChannelFreq[nBandMode], false);
		}
		
		if(Okey != 0)	// Delete Ch
		{
			if(Okey == 2)
			{
				DeleteChannel(MemSel);
				if(nBandChNum[nBandMode] == 0)
				{
					nBandCh[nBandMode] = 0;
					TuneFreq(nBandFreq[nBandMode], Preset);
					MenuMemoryEmpty();
					return;
				}
				if(MemSel > nBandChNum[nBandMode])
					MemSel = nBandChNum[nBandMode];
				MenuMemoryTune(MemSel);
				GUI_Menu_Memory(MemSel, nBandMode, nBandChNum[nBandMode], nChannelFreq[nBandMode], true);
			}
			Okey = 0;
		}
		
		if(Mkey != 0)
		{
			flush_key();
			TuneFreq(nBandFreq[nBandMode], Preset);
			if(nBandCh[nBandMode]>=nBandChNum[nBandMode])
				nBandCh[nBandMode] = nBandChNum[nBandMode]-1;
			break;
		}
	}
}

void MenuDevice()
{
	uint8_t dsp_hw2,dsp_sw2;
	uint32_t mcuid[3] = {0};
	uint16_t flash,sram;
	uint16_t temperature = 0, vref = 0;	//GetTempVref()在此基础上累加
	GetTunerID(&tuner_id, &tuner_hw, &dsp_hw2, &tuner_sw, &dsp_sw2);
	
	GetMCUInfo(mcuid, &flash, &sram);
	GetTempVref(&temperature, &vref, 4);
	GUI_Menu_Device(tuner_id,tuner_hw,dsp_hw2,tuner_sw,dsp_sw2,mcuid,flash,sram,temperature,vref,irc40k_value,true);
	
	while(1)
	{
		BackgroundTask();
		if(Okey != 0)
		{
			Okey = 0;
			rtc_calibration();
			GUI_Menu_Device(tuner_id,tuner_hw,dsp_hw2,tuner_sw,dsp_sw2,mcuid,flash,sram,temperature,vref,irc40k_value,false);
		}
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
}

void MenuAdvance()
{
	uint8_t AdvSel = 1;
	GUI_Menu_Advance(AdvSel, nAMNB, nFMNB, nAMSM, nFMSM, nAMHC, nFMHC, nFMSC, nFMSB, true);
	
	while(1)
	{
		BackgroundTask();
		if(Ukey != 0)
		{
			AdvSel--;
			Ukey = 0;
			if(AdvSel == 0)
				AdvSel = 8;
			GUI_Menu_Advance(AdvSel, nAMNB, nFMNB, nAMSM, nFMSM, nAMHC, nFMHC, nFMSC, nFMSB, false);
		}
		if(Dkey != 0)
		{
			AdvSel++;
			Dkey = 0;
			if(AdvSel == 9)
				AdvSel = 1;
			GUI_Menu_Advance(AdvSel, nAMNB, nFMNB, nAMSM, nFMSM, nAMHC, nFMHC, nFMSC, nFMSB, false);
		}
		
		if(lcode != 0)
		{
			switch(AdvSel)
			{
				case 1 :{	// 
					if((nAMNB == 0 && lcode == -1) || (nAMNB >= 3 && lcode == 1))
						break;
					nAMNB = nAMNB + lcode;
					SetAMNoiseBlanker(nAMNB);
				};break;
				case 2 :{	// 
					if((nFMNB == 0 && lcode == -1) || (nFMNB >= 3 && lcode == 1))
						break;
					nFMNB = nFMNB + lcode;
					SetFMNoiseBlanker(nFMNB);
				};break;
				case 3 :{	// 
					if((nAMSM == 0 && lcode == -1) || (nAMSM >= 3 && lcode == 1))
						break;
					nAMSM = nAMSM + lcode;
					SetAMSoftmute(nAMSM);
				};break;
				case 4 :{	// 
					if((nFMSM == 0 && lcode == -1) || (nFMSM >= 3 && lcode == 1))
						break;
					nFMSM = nFMSM + lcode;
					SetFMSoftmute(nFMSM);
				};break;
				case 5 :{	// 
					if((nAMHC == 0 && lcode == -1) || (nAMHC >= 3 && lcode == 1))
						break;
					nAMHC = nAMHC + lcode;
					SetAMHighcut(nAMHC);
				};break;
				case 6 :{	// 
					if((nFMHC == 0 && lcode == -1) || (nFMHC >= 3 && lcode == 1))
						break;
					nFMHC = nFMHC + lcode;
					SetFMHighcut(nFMHC);
				};break;
				case 7 :{	// 
					if((nFMSC == 0 && lcode == -1) || (nFMSC >= 4 && lcode == 1))
						break;
					nFMSC = nFMSC + lcode;
					SetFMStereo(nFMSC);
				};break;
				case 8 :{	// 
					if((nFMSB == 0 && lcode == -1) || (nFMSB >= 4 && lcode == 1))
						break;
					nFMSB = nFMSB + lcode;
					SetFMStereoHiBlend(nFMSB);
				};break;
			}
			lcode = 0;
			GUI_Menu_Advance(AdvSel, nAMNB, nFMNB, nAMSM, nFMSM, nAMHC, nFMHC, nFMSC, nFMSB, false);
		}
		
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
	
}


void MenuAPO()
{
	
	GUI_Menu_APO(nSleepTime, bAPO, true);
	
	while(1)
	{
		BackgroundTask();
		if(lcode != 0)
		{
			if( (nSleepTime <= 300 && lcode == -1) || (nSleepTime >= 7200 && lcode == 1) )
				lcode = 0;
			else
				nSleepTime += lcode*300;
			nSleepCount = 0;
			lcode = 0;
			GUI_Menu_APO(nSleepTime, bAPO, false);
		}
		
		if(Okey != 0)
		{
			bAPO = !bAPO;
			nSleepCount = 0;
			Okey = 0;
			GUI_Menu_APO(nSleepTime, bAPO, false);
		}
		
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
	
}

void MenuAbout()
{
	uint8_t stat = 0;
	uint8_t i = 0;
	GUI_Menu_About(stat, true);
	
	while(1)
	{
		BackgroundTask();
		if(Ukey != 0 || Dkey != 0)
		{
			if(Ukey == 1 && stat == 0)
				stat = 1;
			else if(Dkey == 1 && stat == 1)
				stat = 2;
			else if(Ukey == 1 && stat == 2)
				stat = 3;
			else if(Dkey == 1 && stat == 3)
				stat = 4;
			else
				stat = 0;
			GUI_Menu_About(stat, false);
			Ukey = 0;
			Dkey = 0;
		}
		
		if(stat == 4)
		{
			SetAudioInput(1);
			while(Mkey == 0 && i<192)
			{
				if(music[i] != 11)
					SetWaveGen(5,tone[music[i]],-100,tone[music[i]],-100);
				i++;
				BackgroundTask();
				delay_ms(120);
			}
			i = 0;
			stat = 0;
			SetWaveGen(0,400,-100,400,-100);
			SetAudioInput(0);
		}
		
		if(Mkey != 0)
		{
			flush_key();
			break;
		}
	}
	
}


void MenuMain()
{
	uint8_t MainSel = 1;
	GUI_Menu(MainSel,true);
	
	while(1)
	{
		BackgroundTask();
		if(lcode != 0)
			lcode = 0;
		
		if(Ukey != 0)
		{
			MainSel--;
			Ukey = 0;
			if(MainSel == 0)
				MainSel = 8;
			GUI_Menu(MainSel,false);
		}
		if(Dkey != 0)
		{
			MainSel++;
			Dkey = 0;
			if(MainSel == 9)
				MainSel = 1;
			GUI_Menu(MainSel,false);
		}
		if(Okey != 0)
		{
			Okey = 0;
			switch(MainSel)
			{
				case 1 :MenuDisplay();break;
				case 2 :MenuAudio();break;
				case 3 :MenuTune();break;
				case 4 :MenuMemory();break;
				case 5 :MenuDevice();break;
				case 6 :MenuAdvance();break;
				case 7 :MenuAPO();break;
				case 8 :MenuAbout();break;
				default : MainSel = 1;break;
			}
			GUI_Menu(MainSel,true);
		}
		if(Mkey != 0)
		{
			flush_key();
			EEPROM_Save_Setting();		//SYNC TO EEPROM
			GUI_Main(nBandFreq[nBandMode], nBandMode, nBandStep[nBandMode][nFreqStep[nBandMode]], nFMFilter, nAMFilter, nRSSI, bBIAS, BAT_Volt, nVolume, bSTIN, bMuted, nBandCh[nBandMode], bFilterSel, &sRDSData, true);
			break;
		}
	}
	
}


/******************************************************************************/


void Tuner(void)
{
	uint16_t temp = 0;
	
	while(1)
	{
		// 左旋转编码器
		if(lcode != 0)
		{
			if(bFilterSel == true)	// 调整带宽
			{
				AdjustFilter(lcode);
				lcode = 0;
			}
			else	// 调整频率
			{
				AdjustFreq(lcode);
				RDS_Init();
				lcode = 0;
			}
		}
		
		// 左旋转编码器按键
		if(Lkey != 0)	
		{
			if(Lkey == 1)	// 步进切换
			{
				nFreqStep[nBandMode]++;
				if(nFreqStep[nBandMode] == nBandStepNum[nBandMode])
					nFreqStep[nBandMode] = 0;		
			}
			else	// 波段切换
			{
				nBandMode++;
				if(nBandMode == 4)
					nBandMode = BAND_LW;
				TuneFreq(nBandFreq[nBandMode], Preset);
			}
			Lkey = 0;
		}
		
		
		if(Ukey != 0)
		{
			if(Ukey == 1)	//上一频道
				GoChannel(-1);
			else					//向上搜台
				SearchCH(-1);
			RDS_Init();
			Ukey = 0;
		}
		if(Dkey != 0)
		{
			if(Dkey == 1)	//下一频道
				GoChannel(1);
			else					//向下搜台
				SearchCH(1);
			RDS_Init();
			Dkey = 0;
		}
		
		// OK/SAVE键
		if(Okey != 0)
		{
			if(Okey == 1)	//带宽选择
			{
				if(bFilterSel)
					bFilterSel = false;
				else
					bFilterSel = true;
			}
			else	//存台
				AddChannel();
			Okey = 0;
		}
		
		// MENU键
		if(Mkey != 0)
		{
			Mkey = 0;
			RDS_Init();
			bMenu = true;
			MenuMain();
			bMenu = false;
		}
		
		if(bFlagStatus == true)
		{
			bFlagStatus = false;
			GetRFStatReg(Status);
			if(nBandMode == BAND_FM)
				temp = 8*nUSN + 4*nWAM + myabs(nOffset);
			else
				temp = 8*nUSN + 100*nWAM + 2*myabs(nOffset);
			DAC_OutVol(RFSIG_CH, temp);
		}
		
		if(bFlagStereo == true)
		{
			bFlagStereo = false;
			IsStereo();
		}
		
		BackgroundTask();
		
		if(bFlagRDS == true)
		{
			bFlagRDS = false;
			Get_RDS(&sRDSBuffer);
		}
		GUI_Main(nBandFreq[nBandMode], nBandMode, nBandStep[nBandMode][nFreqStep[nBandMode]], nFMFilter, nAMFilter, nRSSI, bBIAS, BAT_Volt, nVolume, bSTIN, bMuted, nBandCh[nBandMode], bFilterSel, &sRDSData, false);
	}
}
	

/******************************************************************************/


void EXTI_Callback(uint8_t exti_line)
{
	switch(exti_line)
	{
		case 4 :{	//MENU -> PB4
			if(Mdebounce == 0)
				Mdebounce = 10;
			exti_interrupt_flag_clear(EXTI_4);
		};break;
		
		case 10 :{	//MUTE -> PC10
			if(Sdebounce == 0)
				Sdebounce = 5;
			exti_interrupt_flag_clear(EXTI_10);
		};break;
		
		default:break;
	}
}


/*
 *程序中请判断Xkey
 *Xkey  	0 -> 松开
 *				1 -> 短按
 *				2 -> 长按
 *
 *Xstate  0 -> 松开
 *				1 -> 确认
 *				2 -> 长按
 *
 *Xcount	2-100 -> 短按
 *				100-? -> 长按
 */


void TIM_Callback(uint8_t tim)
{
	static uint8_t Lcount = 0;
	static uint8_t Lstate = 0;
	static uint8_t Ucount = 0;
	static uint8_t Ustate = 0;
	static uint8_t Dcount = 0;
	static uint8_t Dstate = 0;
	static uint8_t Ocount = 0;
	static uint8_t Ostate = 0;
	
	static uint8_t timer_RDS = 80;
	static uint8_t timer_KEY = 10;
	
	
	if(tim == 1)	//1ms IT
	{
		timer_RDS--;
		if(timer_RDS == 0)  //80ms
		{
			timer_RDS = 80;
			if(nBandMode == BAND_FM)
				bFlagRDS = true;
		}
		
		/****************************************/
		
		nowA1 = gpio_input_bit_get(GPIOB,GPIO_PIN_7);
		if(nowA1 != lastA1)
		{
			nBLTimeCount = nBLTime;
			if(nowA1 == gpio_input_bit_get(GPIOB,GPIO_PIN_5))
				lcode = -1;
			else
				lcode = 1;
			lastA1 = nowA1;
		}
		
		nowA2 = gpio_input_bit_get(GPIOC,GPIO_PIN_11);
		if(nowA2 != lastA2)
		{
			nBLTimeCount = nBLTime;
			if(nowA2 == gpio_input_bit_get(GPIOA,GPIO_PIN_15))
				rcode = -1;
			else
				rcode = 1;
			lastA2 = nowA2;
		}
		
		if(rcode != 0)
			bFlagVolume = true;
		
		//MENU和MUTE键由外部中断触发，延时后仍为低电平才算按下
		if(Mdebounce != 0 && --Mdebounce == 0 && gpio_input_bit_get(GPIOB,GPIO_PIN_4) == RESET)
		{
			Mkey = 1;
			nBLTimeCount = nBLTime;
		}
		if(Sdebounce != 0 && --Sdebounce == 0 && gpio_input_bit_get(GPIOC,GPIO_PIN_10) == RESET)
		{
			bMuted = !bMuted;
			bFlagVolume = true;
			nBLTimeCount = nBLTime;
		}
		
		/****************************************/
		
		timer_KEY--;
		if(timer_KEY == 0)
		{
			timer_KEY = 10;
			switch(Lstate)
			{
				case 0 :{	//松开
					if(Lcount>=2)
					{
						Lcount = 0;
						Lkey = 1;
					}
					if(gpio_input_bit_get(GPIOB,GPIO_PIN_6) == RESET)
						Lstate = 1;
				};break;
				
				case 1 :{	//确认
					nBLTimeCount = nBLTime;
					if(gpio_input_bit_get(GPIOB,GPIO_PIN_6) == RESET)
						Lcount++;
					else
						Lstate = 0;
					
					if(Lcount >=100)
					{
						Lstate = 2;
						Lcount = 0;
						Lkey = 2;
					}
				};break;
				
				case 2 :{	//长按
					if(gpio_input_bit_get(GPIOB,GPIO_PIN_6) == SET)
						Lstate = 0;
				};break;
				
				default :break;
			}
			
			
			
			switch(Ustate)
			{
				case 0 :{	//松开
					if(Ucount>=2)
					{
						Ucount = 0;
						Ukey = 1;
					}
					if(gpio_input_bit_get(GPIOB,GPIO_PIN_3) == RESET)
						Ustate = 1;
				};break;
				
				case 1 :{	//确认
					nBLTimeCount = nBLTime;
					if(gpio_input_bit_get(GPIOB,GPIO_PIN_3) == RESET)
						Ucount++;
					else
						Ustate = 0;
					
					if(Ucount >=100)
					{
						Ustate = 2;
						Ucount = 0;
						Ukey = 2;
					}
				};break;
				
				case 2 :{	//长按
					if(gpio_input_bit_get(GPIOB,GPIO_PIN_3) == SET)
						Ustate = 0;
				};break;
				
				default :break;
			}
			
			
			
			switch(Dstate)
			{
				case 0 :{	//松开
					if(Dcount>=2)
					{
						Dcount = 0;
						Dkey = 1;
					}
					if(gpio_input_bit_get(GPIOD,GPIO_PIN_2) == RESET)
						Dstate = 1;
				};break;
				
				case 1 :{	//确认
					nBLTimeCount = nBLTime;
					if(gpio_input_bit_get(GPIOD,GPIO_PIN_2) == RESET)
						Dcount++;
					else
						Dstate = 0;
					
					if(Dcount >=100)
					{
						Dstate = 2;
						Dcount = 0;
						Dkey = 2;
					}
				};break;
				
				case 2 :{	//长按
					if(gpio_input_bit_get(GPIOD,GPIO_PIN_2) == SET)
						Dstate = 0;
				};break;
				
				default :break;
			}
			
			
			switch(Ostate)
			{
				case 0 :{	//松开
					if(Ocount>=2)
					{
						Ocount = 0;
						Okey = 1;
					}
					if(gpio_input_bit_get(GPIOC,GPIO_PIN_12) == RESET)
						Ostate = 1;
				};break;
				
				case 1 :{	//确认
					nBLTimeCount = nBLTime;
					if(gpio_input_bit_get(GPIOC,GPIO_PIN_12) == RESET)
						Ocount++;
					else
						Ostate = 0;
					
					if(Ocount >=100)
					{
						Ostate = 2;
						Ocount = 0;
						Okey = 2;
					}
				};break;
				
				case 2 :{	//长按
					if(gpio_input_bit_get(GPIOC,GPIO_PIN_12) == SET)
						Ostate = 0;
				};break;
				
				default :break;
			}
		}
		timer_interrupt_flag_clear(TIMER1, TIMER_INT_FLAG_UP);
	}
	
	else if(tim == 2)	//100ms IT
	{
		TIM2_count++;	//0-599
		if(TIM2_count == 600)
			TIM2_count = 0;
		
		if(nBLTimeCount != 0)
		{
			if(DAC_GetValue(BLSIG_CH) == 0 && nBL != 0)
				DispBacklight(nBL);
			nBLTimeCount--;
			if(nBLTimeCount == 0)
			{
				DispBacklight(0);
			}
		}
		
		if(bSeek == false && bMenu == false)
		{
			bFlagStatus = true;
		}
		
		if(bSeek == false && TIM2_count%10 == 0 && bMenu == false)
		{
			bFlagStereo = true;
		}
		
		if(TIM2_count == 10)
		{
			gpio_bit_set(GPIOC,GPIO_PIN_2);
		}
		if(TIM2_count == 20)
		{
			adc_software_trigger_enable(ADC0, ADC_REGULAR_CHANNEL);
		}
		timer_interrupt_flag_clear(TIMER2, TIMER_INT_FLAG_UP);
	}
	
}


void ADC_Callback(uint8_t adc)
{
	uint16_t val = 0;
	val = ADC_RDATA(ADC0);
	BAT_Volt = myround(val*0.1612);	//add conpensation & round
	gpio_bit_reset(GPIOC,GPIO_PIN_2);
	adc_interrupt_flag_clear(ADC0,ADC_INT_FLAG_EOC);
}

void RTC_Callback(uint8_t line)
{
	bFlagRTC = true;
}

/**
 * @brief  每5分钟在主循环里执行一次：定时关机，保存波段、频率和音量
 */
static void RTCTask(void)
{
	if(bAPO == true)
		nSleepCount += 0*3600 + 5*60 + 0;
	if(nSleepCount >= nSleepTime)
	{
		nSleepCount = 0;
		bAPO = false;
		//GUI
		DispPower(1);
		DSP_WRITE_DATA(DSP_SHUTDOWN);
		LP_EnterDeepsleep();
	}
	
	uint8_t temp[2] = {0};
	if(nvband != nBandMode)
	{
		eeprom_init(0);
		eeprom_write(64,&nBandMode,1);
		nvband = nBandMode;
	}
	
	if(nvfreq[BAND_LW] != nBandFreq[BAND_LW])
	{
		temp[0]  = (uint8_t)(nBandFreq[BAND_LW] >> 8);
		temp[1]  = (uint8_t)(nBandFreq[BAND_LW]);
		eeprom_init(0);
		eeprom_write(65,temp,2);
		nvfreq[BAND_LW] = nBandFreq[BAND_LW];
	}
	
	if(nvfreq[BAND_MW] != nBandFreq[BAND_MW])
	{
		temp[0]  = (uint8_t)(nBandFreq[BAND_MW] >> 8);
		temp[1]  = (uint8_t)(nBandFreq[BAND_MW]);
		eeprom_init(0);
		eeprom_write(67,temp,2);
		nvfreq[BAND_MW] = nBandFreq[BAND_MW];
	}
	
	if(nvfreq[BAND_SW] != nBandFreq[BAND_SW])
	{
		temp[0]  = (uint8_t)(nBandFreq[BAND_SW] >> 8);
		temp[1]  = (uint8_t)(nBandFreq[BAND_SW]);
		eeprom_init(0);
		eeprom_write(69,temp,2);
		nvfreq[BAND_SW] = nBandFreq[BAND_SW];
	}
	
	if(nvfreq[BAND_FM] != nBandFreq[BAND_FM])
	{
		temp[0]  = (uint8_t)(nBandFreq[BAND_FM] >> 8);
		temp[1]  = (uint8_t)(nBandFreq[BAND_FM]);
		eeprom_init(0);
		eeprom_write(71,temp,2);
		nvfreq[BAND_FM] = nBandFreq[BAND_FM];
	}
	
	if(nvvol != nVolume)
	{
		eeprom_init(0);
		eeprom_write(73,&nVolume,1);
		nvvol = nVolume;
	}
}








