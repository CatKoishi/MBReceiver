#ifndef __BACKLIGHT_H
#define __BACKLIGHT_H

//LCD背光亮度和超时熄灭

void Backlight_Apply(void);	//按设置的亮度输出
void Backlight_Off(void);
void Backlight_Wake(void);	//有操作时调用，重新开始计时
void Backlight_Tick100ms(void);	//在100ms中断里调用

#endif
