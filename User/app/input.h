#ifndef __INPUT_H
#define __INPUT_H

//按键和旋钮。Input_Tick1ms()和Input_EdgeXxx()在中断里调用，其余在主循环里调用

#include "gd32f10x.h"
#include "stdbool.h"

typedef enum
{
	KEY_L,		//左旋钮按键
	KEY_U,		//上
	KEY_D,		//下
	KEY_O,		//确认
	KEY_M,		//目录
	KEY_NUM
} Key;

#define KEY_SHORT	1	//短按，松开时产生
#define KEY_LONG	2	//长按1s

void Input_Init(void);
void Input_Tick1ms(void);
void Input_EdgeMenu(void);
void Input_EdgeMute(void);

uint8_t Input_PeekKey(Key key);	//0、KEY_SHORT或KEY_LONG
uint8_t Input_TakeKey(Key key);	//读取并清除
int8_t Input_TakeTune(void);	//左旋钮，-1、0或1
int8_t Input_TakeVolume(void);	//右旋钮，-1、0或1
bool Input_TakeMute(void);	//MUTE键按过奇数次时返回true
void Input_Flush(void);		//丢弃按键和左旋钮的操作

#endif
