#ifndef __HW_I2C_H
#define __HW_I2C_H

#include "gd32f10x.h"
#include "stdbool.h"

/*
	GD32的硬件I2C1主机，PB10 SCL、PB11 SDA，400kHz，由中断收发，不占用CPU等待。
	TIMER3是1us的自由计数器：通道1产生写和读之间的间隔，通道2是超时。通道0留给tuner_bus.c。
	I2C1的两个中断和TIMER3的优先级相同，互相不会打断
*/
#define HWI2C_PRIORITY	1

typedef enum
{
	HWI2C_OK,
	HWI2C_NACK,	//从机没有应答
	HWI2C_ERROR	//超时、总线错误等，总线已经重新初始化
} HwI2C_Result;

//先写tx，间隔HWI2C_GAP后再读rx。其中一个长度可以为0
typedef struct
{
	uint8_t addr;	//8位写地址
	uint8_t txSize;
	uint8_t rxSize;
	const uint8_t *tx;
	uint8_t *rx;
} HwI2C_Transfer;

#define HWI2C_GAP	30	//us

//结束时调用，在中断里。已经可以发起下一次传输
typedef void (*HwI2C_Callback)(HwI2C_Result result);

void HwI2C_Init(void);		//总线卡住时先恢复
void HwI2C_Stop(void);		//中止传输并释放引脚，用于休眠前
void HwI2C_Start(const HwI2C_Transfer *transfer, HwI2C_Callback done);	//空闲时在中断里或关中断后调用
bool HwI2C_Untouched(void);	//最近一次传输没有写入任何数据，可以重试

//在中断里调用
void HwI2C_EventIRQ(void);
void HwI2C_ErrorIRQ(void);
void HwI2C_TimerIRQ(void);

#endif
