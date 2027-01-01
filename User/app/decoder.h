#ifndef __DECODER_H
#define __DECODER_H

/*
	CW、RTTY和PSK31的解码。输入是收音芯片里单音滤波的结果，即以音调为中心、约200Hz宽的信号，
	每1到2ms一个复数。只做计算，不访问硬件，可以在电脑上用合成的信号测试
*/

#include "gd32f10x.h"
#include "stdbool.h"

typedef enum
{
	DECODER_CW,
	DECODER_RTTY,
	DECODER_PSK
} DecoderKind;

//RTTY的参数。顺序与EEPROM中的取值一致，不要改动
#define RTTY_MODE_NUM	3
typedef struct
{
	uint16_t bitTime;	//每位的长度 us
	uint16_t shift;		//两个音的间隔 Hz
	uint8_t baud;
	const char *name;
} RttyMode;
extern const RttyMode RttyModes[RTTY_MODE_NUM];

typedef struct
{
	DecoderKind kind;
	uint8_t rttyMode;
	bool reverse;		//RTTY的两个音对调
	bool mirrored;		//输入的频谱是反的
} DecoderConfig;

typedef struct
{
	bool locked;		//正在解出有效的文字
	uint8_t speed;		//CW每分钟的单词数，不知道时为0
	int16_t offset;		//信号偏离音调多少 Hz，正数表示信号的频率偏高
	bool offsetValid;
	uint8_t snr;		//信噪比 dB，没有信号时为0
} DecoderStatus;

void Decoder_Start(const DecoderConfig *config);	//重新开始，忘掉以前的信号
char Decoder_Feed(uint32_t time, int16_t i, int16_t q);	//time单位us，可以回绕。没有新的文字时返回0
DecoderStatus Decoder_Status(void);

//以下也用于找信号
float Decoder_Magnitude(int16_t i, int16_t q);
uint16_t Decoder_Angle(int16_t i, int16_t q);		//65536为一周

#endif
