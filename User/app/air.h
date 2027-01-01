#ifndef __AIR_H
#define __AIR_H

/*
	航空波段和其他VHF：频道、静噪和扫描
	
	不超过137MHz时，频率单位为5kHz，与航空频道的命名一致，例如118.005MHz为23601。
	AM和SAM按频道名换算载波，每25kHz内有4个频道名：
		.000  25kHz间隔的频道
		.005  8.33kHz间隔，载波与.000相同
		.010  8.33kHz间隔，载波高8.33kHz
		.015  8.33kHz间隔，载波高16.67kHz
	其余解调方式按实际频率计算。
	
	超过137MHz时，单位为2.5kHz，可以表示12.5kHz和5kHz间隔的频道，例如145.0125MHz为30605。
	这样所有频率仍然从小到大排列，原有的存台和设置不变。
*/

#include "gd32f10x.h"
#include "stdbool.h"

#define AIR_MHZ		200	//137MHz以下1MHz对应的数值
#define AIR_SPLIT	(137*AIR_MHZ)	//137.000MHz
#define AIR_DEFAULT	(118*AIR_MHZ + 20)	//118.100MHz

//Bands[BAND_AIR].step中的取值，用于137MHz以下的AM和SAM
#define AIR_STEP_25K	5
#define AIR_STEP_833	1

uint32_t Air_Carrier(uint16_t freq);		//频道的实际载波频率，单位100Hz
uint32_t Air_Direct(uint16_t freq);		//不按频道名换算的频率，单位10Hz
uint16_t Air_FromFreq(uint32_t freq);		//不大于该频率的最大数值，单位10Hz
uint16_t Air_Nearest(uint32_t freq);		//最接近的频道，单位10Hz
uint16_t Air_Step(uint16_t freq, uint16_t step, int8_t dir);	//137MHz以下按步进得到下一个频道，限制在波段内

//静噪。信号低于门限时关闭收音芯片的声音，不影响静音键
void Air_SquelchInit(void);		//收音芯片重新初始化后调用，此时芯片处于静音
void Air_SquelchReset(void);		//换台后重新判断，之前保持安静
void Air_SquelchHold(bool hold);	//暂停判断并打开声音，用于信号发生器和扫描
bool Air_SquelchOpen(void);
void Air_Background(void);		//在Radio_Background()中调用
void Air_Tick100ms(void);		//在中断里调用

void Air_Scan(int8_t dir);	//向上或向下循环扫描，任意按键或左旋钮停止
void Air_SeekAll(void);		//搜索扫描范围，把有信号的频道加入存台，按MENU键停止

#endif
