#ifndef __TUNER_BUS_H
#define __TUNER_BUS_H

/*
	收音芯片和耳放共用的I2C总线。主循环的命令按顺序等待完成；单音滤波的定时采样和降噪的
	读取在后台进行，只在主循环没有使用总线时插入，一次“写地址、等待、读内容”不会被拆开
*/

#include "gd32f10x.h"
#include "stdbool.h"

//1：退回软件I2C。后台读取仍然可用，但每次约0.3ms都占用CPU
#ifndef TUNER_SOFT_I2C
#define TUNER_SOFT_I2C	0
#endif

#define TUNER_ADDRESS	0xC8
#define AMP_ADDRESS	0x9A	//MAX9723

void TunerBus_Init(void);
void TunerBus_Stop(void);	//休眠前调用，之后不能再使用

//以下两个函数等待传输完成，没有应答或出错时返回false
bool TunerBus_Write(uint8_t addr, const uint8_t *data, uint8_t size);
bool TunerBus_Get(const uint8_t *cmd, uint8_t cmdSize, uint8_t *data, uint8_t size);	//收音芯片，写命令后读结果

uint16_t TunerBus_ReadMemory(uint16_t address);		//芯片内存，出错时返回0
void TunerBus_WriteMemory(uint16_t address, uint16_t value);

//定时读取相邻的两个字，放入缓冲区
typedef struct
{
	uint32_t time;		//us，只有差值有意义
	int16_t i, q;
} TunerSample;
#define TUNER_SAMPLES	256

void TunerBus_StartSampling(uint16_t address, uint16_t period);	//us，缓冲区从空开始
void TunerBus_StopSampling(void);
bool TunerBus_Sampling(void);
bool TunerBus_TakeSample(TunerSample *sample);

//在后台依次读取若干个字，用于不急着要结果的测量
#define TUNER_REQUEST_MAX	16
typedef struct
{
	uint16_t value[TUNER_REQUEST_MAX];
	uint32_t time[TUNER_REQUEST_MAX];	//us
} TunerReply;
void TunerBus_Request(const uint16_t *address, uint8_t num);	//取代上一次没有完成的请求
const TunerReply *TunerBus_TakeReply(void);	//没有完成时返回0，每次请求只返回一次
void TunerBus_CancelRequest(void);

uint16_t TunerBus_Errors(void);	//开机以来出错的次数，包括已经重试成功的

void TunerBus_TimerIRQ(void);	//TIMER3中断

#endif
