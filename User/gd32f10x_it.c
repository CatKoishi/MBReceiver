/*!
    \file    gd32f10x_it.c
    \brief   interrupt service routines

    \version 2014-12-26, V1.0.0, firmware for GD32F10x
    \version 2017-06-20, V2.0.0, firmware for GD32F10x
    \version 2018-07-31, V2.1.0, firmware for GD32F10x
    \version 2020-09-30, V2.2.0, firmware for GD32F10x
*/

/*
    Copyright (c) 2020, GigaDevice Semiconductor Inc.

    Redistribution and use in source and binary forms, with or without modification, 
are permitted provided that the following conditions are met:

    1. Redistributions of source code must retain the above copyright notice, this 
       list of conditions and the following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright notice, 
       this list of conditions and the following disclaimer in the documentation 
       and/or other materials provided with the distribution.
    3. Neither the name of the copyright holder nor the names of its contributors 
       may be used to endorse or promote products derived from this software without 
       specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" 
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED 
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. 
IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, 
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT 
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR 
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, 
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) 
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY 
OF SUCH DAMAGE.
*/
#include "gd32f10x_it.h"
#include "board.h"
#include "input.h"
#include "backlight.h"
#include "power.h"
#include "radio.h"
#include "tuner_bus.h"
#include "hw_i2c.h"


/*!
    \brief      this function handles NMI exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void NMI_Handler(void)
{
}

/*!
    \brief      this function handles HardFault exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void HardFault_Handler(void)
{
    /* if Hard Fault exception occurs, go to infinite loop */
    while(1){
    }
}

/*!
    \brief      this function handles MemManage exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void MemManage_Handler(void)
{
    /* if Memory Manage exception occurs, go to infinite loop */
    while(1){
    }
}

/*!
    \brief      this function handles BusFault exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void BusFault_Handler(void)
{
    /* if Bus Fault exception occurs, go to infinite loop */
    while(1){
    }
}

/*!
    \brief      this function handles UsageFault exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void UsageFault_Handler(void)
{
    /* if Usage Fault exception occurs, go to infinite loop */
    while(1){
    }
}

/*!
    \brief      this function handles SVC exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void SVC_Handler(void)
{
}

/*!
    \brief      this function handles DebugMon exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void DebugMon_Handler(void)
{
}

/*!
    \brief      this function handles PendSV exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void PendSV_Handler(void)
{
}

/*!
    \brief      this function handles SysTick exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void SysTick_Handler(void)
{
}


//MENU -> PB4
void EXTI4_IRQHandler(void)
{
	if(exti_interrupt_flag_get(EXTI_4) != RESET)
	{
		exti_interrupt_flag_clear(EXTI_4);
		Input_EdgeMenu();
	}
}

//MUTE -> PC10
void EXTI10_15_IRQHandler(void)
{
	if(exti_interrupt_flag_get(EXTI_10) != RESET)
	{
		exti_interrupt_flag_clear(EXTI_10);
		Input_EdgeMute();
	}
}

//电池电压
void ADC0_1_IRQHandler(void)
{
	if(adc_interrupt_flag_get(ADC0,ADC_INT_FLAG_EOC) != RESET)
	{
		adc_interrupt_flag_clear(ADC0,ADC_INT_FLAG_EOC);
		Battery_ConversionDone(ADC_RDATA(ADC0));
	}
}

//1ms
void TIMER1_IRQHandler(void)
{
	if(timer_interrupt_flag_get(TIMER1, TIMER_INT_FLAG_UP) != RESET)
	{
		timer_interrupt_flag_clear(TIMER1, TIMER_INT_FLAG_UP);
		Radio_Tick1ms();
		Input_Tick1ms();
	}
}

//100ms
void TIMER2_IRQHandler(void)
{
	if(timer_interrupt_flag_get(TIMER2, TIMER_INT_FLAG_UP) != RESET)
	{
		timer_interrupt_flag_clear(TIMER2, TIMER_INT_FLAG_UP);
		Backlight_Tick100ms();
		Radio_Tick100ms();
		Battery_Tick100ms();
	}
}

//1us计数器，用于收音芯片的总线
void TIMER3_IRQHandler(void)
{
	TunerBus_TimerIRQ();
}

#if !TUNER_SOFT_I2C
void I2C1_EV_IRQHandler(void)
{
	HwI2C_EventIRQ();
}

void I2C1_ER_IRQHandler(void)
{
	HwI2C_ErrorIRQ();
}
#endif

//IRC40K校准
void TIMER4_IRQHandler(void)
{
	if(timer_interrupt_flag_get(TIMER4, TIMER_INT_CH3) != RESET)
	{
		rtc_calibration_irq();
		timer_interrupt_flag_clear(TIMER4, TIMER_INT_CH3);
	}
}

//每5分钟一次
void RTC_IRQHandler(void)
{
	if(rtc_flag_get(RTC_FLAG_ALARM) != RESET)
	{
		rtc_flag_clear(RTC_FLAG_ALARM);
		rtc_lwoff_wait();
		rtc_set_time(0);
		rtc_lwoff_wait();
		Radio_TickRTC();
	}
}
