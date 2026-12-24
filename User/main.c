#include "main.h"
#include "init.h"
#include "gd32f10x.h"
#include "systick.h"
#include "tuner.h"
#include "LCD19264.h"
#include "gui.h"
#include "tuneradapt.h"

/******************************************************************************/

int main(void)
{
	SYS_Init();
	GPIO_Init();
	Timer_Init();
	RTC_Init();
	ADC_Init();
	DAC_Init();
	SPI_Init();
	I2C_Init();
	LCD_Init();
	GUI_Startup();
	TunerInit();
	EXTI_Enable();
	timer_enable(TIMER1);
	timer_enable(TIMER2);
	
	while(1)
	{
		Tuner();
	}
}

