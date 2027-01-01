#ifndef __SEEK_H
#define __SEEK_H

//搜台

#include "gd32f10x.h"

void Seek_Next(int8_t dir);	//搜索下一个台，转动左旋钮中止
void Seek_All(void);		//搜索整个波段，结果写入gChannels，按MENU键中止

#endif
