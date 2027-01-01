#ifndef __MENU_H
#define __MENU_H

//菜单。列表页面由menu.c中的表描述，其余页面在menu_pages.c

#include "gd32f10x.h"
#include "stdbool.h"

void Menu_Run(void);		//显示主菜单，按MENU键退出并保存设置

//以下页面按MENU键返回
void Page_Memory(void);
void Page_Device(void);
void Page_AutoPowerOff(void);
void Page_About(void);
void Page_WaveGen(void);

void Page_Mode(void);		//主界面的设置面板：解调方式、带宽、降噪等。按OK或MENU键返回

#endif
