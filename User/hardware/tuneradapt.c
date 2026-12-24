#include "tuneradapt.h"
#include "at24cxx.h"
#include "systick.h"

bool IIC_WriteByte(uint8_t Data);
extern uint16_t nBLBaseline;
extern volatile uint16_t irc40k_value;

/**************************************************************************************/

uint32_t myabs(int32_t number)
{
	if(number<0)
		return -number;
	else
		return number;
}



/**************************************************************************************/

void EXTI_Enable(void)
{
	exti_flag_clear(EXTI_4 | EXTI_10);
	exti_interrupt_enable(EXTI_4 | EXTI_10);
}

void EXTI_Disable(void)
{
	exti_interrupt_disable(EXTI_4 | EXTI_10);
	exti_flag_clear(EXTI_4 | EXTI_10);
}

/**************************************************************************************/
/*
DAC CHANNEL 1 -> PA4 -> RF_SIG
DAC CHANNEL 2 -> PA5 -> BackLight
*/
void DAC_Start(uint8_t ch)
{
	switch(ch)
	{
		case 1 : dac_enable(DAC0);break;
		case 2 : dac_enable(DAC1);break;
		default :{
			dac_enable(DAC0);
			dac_enable(DAC1);
		}break;
	}
}


void DAC_Stop(uint8_t ch)
{
	switch(ch)
	{
		case 1 : dac_disable(DAC0);break;
		case 2 : dac_disable(DAC1);break;
		default :{
			dac_disable(DAC0);
			dac_disable(DAC1);
		}break;
	}
}


void DAC_OutVol(uint8_t ch, uint16_t Voltage)
{
	uint16_t output;
	switch(ch)
	{
		case 1 : {	//RF_SIG
			if(Voltage > 1300)
				output = 1300;	
			else
				output = Voltage;
			dac_data_set(DAC0,DAC_ALIGN_12B_R, output);
			dac_software_trigger_enable(DAC0);
		};break;
		
		case 2 : {	//BackLight
			if(Voltage == 0)
				output = 0;
			else
				output = (uint16_t)(10*Voltage+nBLBaseline);
			dac_data_set(DAC1,DAC_ALIGN_12B_R, output);
			dac_software_trigger_enable(DAC1);
		};break;
	}
	
}

uint16_t DAC_GetValue(uint8_t ch)
{
	uint16_t val = 0;
	switch(ch)
	{
		case 1 : val = dac_output_value_get(DAC0);break;
		case 2 : val = dac_output_value_get(DAC1);break;
	}
	return val;
}

/**************************************************************************************/

void GetTempVref(uint16_t *temperature, uint16_t *int_ref, uint8_t oversample)
{
	adc_interrupt_flag_clear(ADC0, ADC_INT_FLAG_EOC);
	adc_interrupt_disable(ADC0, ADC_INT_EOC);
	
	/* ADC temperature and Vrefint enable */
	adc_tempsensor_vrefint_enable();
	delay_ms(20);
	
	for(uint8_t i = 0;i<oversample;i++)
	{
		adc_software_trigger_enable(ADC0, ADC_INSERTED_CHANNEL);
		while(!adc_flag_get(ADC0, ADC_FLAG_EOIC));
		adc_flag_clear(ADC0, ADC_FLAG_EOIC);
		*temperature += adc_inserted_data_read(ADC0, ADC_INSERTED_CHANNEL_0);
		*int_ref += adc_inserted_data_read(ADC0, ADC_INSERTED_CHANNEL_1);
	}
	*temperature /= oversample;
	*int_ref /= oversample;
	
	adc_tempsensor_vrefint_disable();
	adc_interrupt_flag_clear(ADC0, ADC_INT_FLAG_EOC);
	adc_interrupt_enable(ADC0, ADC_INT_EOC);
}

/*
	id[0-2] -> 96bit UniqueID
	flash   -> flash [kbyte]
	sram    -> SRAM  [kbyte]
*/
void GetMCUInfo(uint32_t *id, uint16_t *flash, uint16_t *sram)
{
	__IO uint32_t *ptr = (__IO uint32_t *)0x1FFFF7E0;
	uint32_t temp = *ptr;
	*flash = (uint16_t)(temp&0xFFFF);
	*sram = (uint16_t)((temp>>16)&0xFFFF);
	
	ptr = (__IO uint32_t *)0x1FFFF7E8;
	for(uint8_t i = 0;i<3;i++)
	{
		id[i] = *ptr;
		ptr++;
	}
	
}

void rtc_set_osc(uint16_t osc)
{
	pmu_backup_write_enable();
	rtc_register_sync_wait();
	rtc_lwoff_wait();
	
	rtc_prescaler_set(osc-1);
  
	rtc_lwoff_wait();
	pmu_backup_write_disable();
}

void rtc_set_time(uint32_t time)
{
	pmu_backup_write_enable();
	rtc_register_sync_wait();
	rtc_lwoff_wait();
	
	rtc_counter_set(time);
	
	rtc_lwoff_wait();
	pmu_backup_write_disable();
}

void rtc_set_alarm(uint32_t alarm)
{
	pmu_backup_write_enable();
	rtc_register_sync_wait();
	rtc_lwoff_wait();
	
	rtc_alarm_config(alarm);
	rtc_lwoff_wait();
	rtc_interrupt_flag_clear(RTC_INT_ALARM);
	rtc_lwoff_wait();
	rtc_interrupt_enable(RTC_INT_ALARM);
	rtc_lwoff_wait();
	
	pmu_backup_write_disable();
	
	nvic_irq_enable(RTC_IRQn,8,0);
}

uint16_t rtc_calibration(void)
{
	/* init timer */
	timer_ic_parameter_struct timer_icinitpara;
	timer_parameter_struct timer_initpara;
	irc40k_value = 0;
	
	gpio_pin_remap_config(GPIO_TIMER4CH3_IREMAP,ENABLE);
	
	rcu_periph_clock_enable(RCU_TIMER4);
	delay_ms(5);
	timer_deinit(TIMER4);
	
	/* TIMER4 configuration */
	timer_initpara.prescaler         = 0;
	timer_initpara.alignedmode       = TIMER_COUNTER_EDGE;
	timer_initpara.counterdirection  = TIMER_COUNTER_UP;
	timer_initpara.period            = 65535;
	timer_initpara.clockdivision     = TIMER_CKDIV_DIV1;
	timer_initpara.repetitioncounter = 0;
	timer_init(TIMER4,&timer_initpara);
	
	/* TIMER4  configuration */
	/* TIMER4 CH3 input capture configuration */
	timer_icinitpara.icpolarity  = TIMER_IC_POLARITY_RISING;
	timer_icinitpara.icselection = TIMER_IC_SELECTION_DIRECTTI;
	timer_icinitpara.icprescaler = TIMER_IC_PSC_DIV8;
	timer_icinitpara.icfilter    = 0U;
	timer_input_capture_config(TIMER4,TIMER_CH_3,&timer_icinitpara);
	
	/* auto-reload preload enable */
  timer_auto_reload_shadow_enable(TIMER4);
	/* clear channel 3 interrupt bit */
  timer_interrupt_flag_clear(TIMER4,TIMER_INT_CH3);
  /* channel 3 interrupt enable */
	nvic_irq_enable(TIMER4_IRQn, 0, 0);
  timer_interrupt_enable(TIMER4,TIMER_INT_CH3);
	/* TIMER4 counter enable */
	timer_enable(TIMER4);
	while(!irc40k_value);
	timer_interrupt_disable(TIMER4,TIMER_INT_CH3);
	timer_interrupt_flag_clear(TIMER4,TIMER_INT_CH3);
	nvic_irq_disable(TIMER4_IRQn);
	timer_disable(TIMER4);
	gpio_pin_remap_config(GPIO_TIMER4CH3_IREMAP,DISABLE);
	timer_deinit(TIMER4);
	rcu_periph_clock_disable(RCU_TIMER4);
	
	irc40k_value = 108000000 * 8 / irc40k_value;
	
	rtc_set_osc(irc40k_value);
	
	return irc40k_value;
}

/**************************************************************************************/

//1即是1/4个周期
static void IIC_Delay(uint8_t i)
{
	uint8_t cnt = 3;
	while(i--)
	{
		cnt = 3;
		while(cnt--);
	}
}

bool IIC_Start(uint8_t addr)
{
	IIC_SDA(0);
	IIC_Delay(4);
	IIC_SCL(0);
	return IIC_WriteByte(addr);
}

bool IIC_Restart(uint8_t addr)
{
	IIC_Delay(4);
	IIC_SDA(1);
	IIC_Delay(4);
	IIC_SCL(1);
	IIC_Delay(4);
	return IIC_Start(addr);
}

void IIC_Stop(void)
{
	IIC_SDA(0);
	IIC_Delay(4);
	IIC_SCL(1);
	IIC_Delay(4);
	IIC_SDA(1);
	IIC_Delay(4);
}

bool IIC_WriteByte(uint8_t Data)
{
	
	for (uint8_t m = 0x80; m != 0; m >>= 1)
	{
		// 循环进来的时候SCL必定是LOW，出去的时候也是
		IIC_Delay(1);
		(m & Data) ? IIC_SDA(1) : IIC_SDA(0);
		IIC_Delay(1);
		IIC_SCL(1);
		IIC_Delay(2);
		IIC_SCL(0);
	}
	IIC_Delay(1);
	IIC_SDA(1);// 释放总线，为了接收ACK
	IIC_Delay(1);
	uint8_t rtn = READ_SDA;
	IIC_SCL(1);
	IIC_Delay(2);
	IIC_SCL(0);
	IIC_SDA(0);
	return rtn == 0;
}

uint8_t IIC_ReadByte(bool last)
{
	uint8_t b = 0;
	IIC_SDA(1);// 释放总线，接收数据
	for (uint8_t count = 0; count < 8; count++)
	{
		// 循环进来的时候SCL必定是LOW，出去的时候也是
		b <<= 1;
		IIC_Delay(2);
		IIC_SCL(1);
		IIC_Delay(1);
		while (!READ_SCL); // 应对I2C Clock Stretching
		if (READ_SDA) b |= 0x01;
		IIC_Delay(1);
		IIC_SCL(0);
	}
	(last) ? IIC_SDA(1) : IIC_SDA(0);
	IIC_Delay(2);
	IIC_SCL(1);
	IIC_Delay(2);
	IIC_SCL(0);
	IIC_SDA(0);
	return b;
}

//true -> ack
bool I2C_Check(uint8_t addr)
{
	bool state = FALSE;
	state = IIC_Start(addr&0xFE);
	IIC_Stop();
	return state;
}

void I2C_Transmit(uint8_t addr, uint8_t *data, uint16_t size)
{
	IIC_Start(addr&0xFE);
	
	for(uint16_t i = 0;i<size;i++)
	{
		IIC_WriteByte(data[i]);
	}
	
	IIC_Stop();
}

void I2C_Receive(uint8_t addr, uint8_t *data, uint16_t size)
{
	uint16_t i = 0;
	IIC_Start(addr|0x01);
	
	for(i = 0;i<size-1;i++)
	{
		data[i] = IIC_ReadByte(0);
	}
	data[i] = IIC_ReadByte(1);
	
	IIC_Stop();
}

/**************************************************************************************/

void EEPROM_WriteCH(uint8_t band,uint16_t len,uint16_t * data)
{
	uint8_t temp[256] = {0};
	uint16_t tempdata = 0;
	uint16_t i =0;
	
	temp[0] = len;	//第一个为台数
	for (i = 0; i < len; i++)
	{
		tempdata = data[i];
		temp[2*i + 1] = (uint8_t)(tempdata >> 8);
		temp[2*i + 2] = (uint8_t)(tempdata);
	}
	
	eeprom_init(band);
	if(band == 0)
		eeprom_write(0x80, temp, 128U);
	else
		eeprom_write(0x00, temp, 256U);
}


uint8_t EEPROM_ReadCH(uint8_t band, uint16_t *data)
{
	uint16_t i = 0;
	uint8_t tempdata[256] = {0};
	
	eeprom_init(band);
	if(band == 0)	//LW
	{
		eeprom_read(0x80, tempdata, 128U);
	}
	else
	{
		eeprom_read(0x00, tempdata, 256U);
	}
	
	if(tempdata[0] > 100)
		return 0;
	
	for (i = 0; i < tempdata[0]; i++)
	{
		data[i] = ((uint16_t)tempdata[2*i + 1]) << 8;
		data[i] |= tempdata[2*i + 2];
	}
	return tempdata[0];
}





