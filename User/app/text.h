#ifndef __TEXT_H
#define __TEXT_H

//CW、RTTY和PSK31的文字解码：在后台采样，把解出的文字排好行，交给界面显示

#include "gd32f10x.h"
#include "stdbool.h"
#include "gui_row.h"

bool Text_Active(void);		//当前使用文字界面
void Text_Background(uint32_t freq);	//在Radio_Background()中调用。freq单位10Hz，换台时另起一行
const GUI_TextView *Text_View(void);
void Text_Clear(void);
void Text_Message(const char *message);	//在状态栏显示2秒
bool Text_Find(int16_t *offset);	//在附近约700Hz内找最强的信号，需要1到2秒。offset为频率应增加多少 Hz

#endif
