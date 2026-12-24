#include "init.h"
#include "gd32f10x.h"
#include "systick.h"


void SYS_Init(void)
{
	nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
	systick_config();
	rcu_periph_clock_enable(RCU_GPIOA);
	rcu_periph_clock_enable(RCU_GPIOB);
	rcu_periph_clock_enable(RCU_GPIOC);
	rcu_periph_clock_enable(RCU_GPIOD);
	rcu_periph_clock_enable(RCU_AF);
	rcu_periph_clock_enable(RCU_TIMER1);
	rcu_periph_clock_enable(RCU_TIMER2);
	rcu_periph_clock_enable(RCU_ADC0);
	rcu_adc_clock_config(RCU_CKADC_CKAPB2_DIV16);
	rcu_periph_clock_enable(RCU_DAC);
	rcu_periph_clock_enable(RCU_SPI1);
	//rcu_periph_clock_enable(RCU_I2C0);
	//rcu_periph_clock_enable(RCU_I2C1);
	rcu_periph_clock_enable(RCU_BKPI);
	rcu_periph_clock_enable(RCU_PMU);
	delay_ms(5);
}


void GPIO_Init(void)
{
	/******************************GPIO INPUT***********************************/
	gpio_pin_remap_config(GPIO_SWJ_SWDPENABLE_REMAP, ENABLE);//下载口NJTRST引脚当做普通I/O口
	
	//UP,MENU,B1,S1,A1 -> PB3,4,5,6,7
	gpio_init(GPIOB, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_2MHZ, GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7);
	gpio_exti_source_select(GPIO_PORT_SOURCE_GPIOB, GPIO_PIN_SOURCE_4);
	exti_init(EXTI_4, EXTI_INTERRUPT, EXTI_TRIG_FALLING);
	exti_interrupt_disable(EXTI_4);
	nvic_irq_enable(EXTI4_IRQn, 1U, 0U);
	exti_interrupt_flag_clear(EXTI_4);
	
	//MUTE,A2,OK -> PC10,11,12
	gpio_init(GPIOC, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_2MHZ, GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12);
	gpio_exti_source_select(GPIO_PORT_SOURCE_GPIOC, GPIO_PIN_SOURCE_10);
	exti_init(EXTI_10, EXTI_INTERRUPT, EXTI_TRIG_FALLING);
	exti_interrupt_disable(EXTI_10);
	nvic_irq_enable(EXTI10_15_IRQn, 0U, 0U);
	exti_interrupt_flag_clear(EXTI_10);
	
	//DOWN -> PD2
	gpio_init(GPIOD, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_2MHZ, GPIO_PIN_2);
	
	//B2 -> PA15
	gpio_init(GPIOA, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_2MHZ, GPIO_PIN_15);
	
	/******************************GPIO OUTPUT***********************************/
	
	//ADC_CTR -> PC2
	GPIO_BC(GPIOC) = GPIO_PIN_2;
	gpio_init(GPIOC, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, GPIO_PIN_2);
	//BIAS_CTR -> PA3
	GPIO_BC(GPIOA) = GPIO_PIN_3;
	gpio_init(GPIOA, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, GPIO_PIN_3);
	
	/******************************ANALOG IN***********************************/
	
	//PC1 -> ADC_IN11
	gpio_init(GPIOC, GPIO_MODE_AIN, GPIO_OSPEED_50MHZ, GPIO_PIN_1);
	
	//PA4,5 -> DAC0
	gpio_init(GPIOA, GPIO_MODE_AIN, GPIO_OSPEED_50MHZ, GPIO_PIN_4 | GPIO_PIN_5);
	
	/******************************COM PORT***********************************/
	
	//PC6,7,8 -> LCD_RST,DC,CS
	gpio_init(GPIOC, GPIO_MODE_OUT_PP, GPIO_OSPEED_10MHZ, GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_8);
	//PB13,15 -> SPI1_SCK,SDA
	gpio_init(GPIOB, GPIO_MODE_AF_PP, GPIO_OSPEED_10MHZ, GPIO_PIN_13 | GPIO_PIN_15);
	
	//PB8,9 -> I2C0_SCL,SDA(REMAP)
	//gpio_pin_remap_config(GPIO_I2C0_REMAP, ENABLE);
	GPIO_BOP(GPIOB) = GPIO_PIN_8 | GPIO_PIN_9;
	gpio_init(GPIOB, GPIO_MODE_OUT_OD, GPIO_OSPEED_2MHZ, GPIO_PIN_8 | GPIO_PIN_9);
	//PB10,11 -> I2C1_SCL,SDA
	GPIO_BOP(GPIOB) = GPIO_PIN_10 | GPIO_PIN_11;
	gpio_init(GPIOB, GPIO_MODE_OUT_OD, GPIO_OSPEED_2MHZ, GPIO_PIN_10 | GPIO_PIN_11);
	
}


//TIMER 0-7
void Timer_Init(void)
{
	timer_parameter_struct htim1,htim2;
	
	timer_deinit(TIMER1);
	htim1.prescaler = 108-1;
	htim1.alignedmode = TIMER_COUNTER_EDGE;
	htim1.counterdirection = TIMER_COUNTER_UP;
	htim1.period = 999;		//108M/(107+1)*(999+1);	1ms
	htim1.clockdivision     = TIMER_CKDIV_DIV1;
  timer_init(TIMER1, &htim1);
	
	nvic_irq_enable(TIMER1_IRQn, 2U, 0U);
	timer_interrupt_flag_clear(TIMER1, TIMER_INT_FLAG_UP);
	timer_interrupt_enable(TIMER1, TIMER_INT_UP);
	
	timer_deinit(TIMER2);
	htim2.prescaler = 1080-1;
	htim2.alignedmode = TIMER_COUNTER_EDGE;
	htim2.counterdirection = TIMER_COUNTER_UP;
	htim2.period = 9999;		//108M/(1079+1)*(9999+1);	100ms
	htim2.clockdivision     = TIMER_CKDIV_DIV1;
  timer_init(TIMER2, &htim2);
	
	nvic_irq_enable(TIMER2_IRQn, 4U, 0U);
	timer_interrupt_flag_clear(TIMER2, TIMER_INT_FLAG_UP);
	timer_interrupt_enable(TIMER2, TIMER_INT_UP);
}


//ADC0
void ADC_Init(void)
{
	adc_deinit(ADC0);
	adc_mode_config(ADC_MODE_FREE);
	adc_special_function_config(ADC0, ADC_SCAN_MODE, ENABLE);
	adc_data_alignment_config(ADC0, ADC_DATAALIGN_RIGHT);
	
	adc_channel_length_config(ADC0, ADC_REGULAR_CHANNEL,1U);
	adc_regular_channel_config(ADC0, 0, ADC_CHANNEL_11, ADC_SAMPLETIME_239POINT5);
	adc_external_trigger_source_config(ADC0, ADC_REGULAR_CHANNEL, ADC0_1_2_EXTTRIG_REGULAR_NONE);
	adc_external_trigger_config(ADC0, ADC_REGULAR_CHANNEL, ENABLE);
	
	adc_channel_length_config(ADC0, ADC_INSERTED_CHANNEL, 2U);
	adc_inserted_channel_config(ADC0, 0, ADC_CHANNEL_16, ADC_SAMPLETIME_239POINT5);
	adc_inserted_channel_config(ADC0, 1, ADC_CHANNEL_17, ADC_SAMPLETIME_239POINT5);
	adc_external_trigger_source_config(ADC0, ADC_INSERTED_CHANNEL, ADC0_1_2_EXTTRIG_INSERTED_NONE);
	adc_external_trigger_config(ADC0, ADC_INSERTED_CHANNEL, ENABLE);
	
	adc_enable(ADC0);
	delay_ms(5);
	
	adc_calibration_enable(ADC0);
	
	nvic_irq_enable(ADC0_1_IRQn, 3U, 0U);
	adc_interrupt_flag_clear(ADC0, ADC_INT_FLAG_EOC);
	adc_interrupt_enable(ADC0, ADC_INT_EOC);
}


//DAC0,1
void DAC_Init(void)
{
	dac_deinit();
	
	//PA4-RFSIG
	dac_trigger_source_config(DAC0,DAC_TRIGGER_SOFTWARE);
	dac_trigger_enable(DAC0);
	dac_wave_mode_config(DAC0, DAC_WAVE_DISABLE);
	dac_output_buffer_disable(DAC0);
	
	//PA5-BLSIG
	dac_trigger_source_config(DAC1,DAC_TRIGGER_SOFTWARE);
	dac_trigger_enable(DAC1);
	dac_wave_mode_config(DAC1, DAC_WAVE_DISABLE);
	dac_output_buffer_disable(DAC1);
	
	dac_disable(DAC0);
	dac_disable(DAC1);
}


//SPI1
void SPI_Init(void)
{
	spi_parameter_struct hspi1;
	/* deinitilize SPI and the parameters */
	spi_i2s_deinit(SPI1);
	spi_struct_para_init(&hspi1);

	/* SPI1 parameter config */
	hspi1.trans_mode           = SPI_TRANSMODE_BDTRANSMIT;
	hspi1.device_mode          = SPI_MASTER;
	hspi1.frame_size           = SPI_FRAMESIZE_8BIT;
	hspi1.clock_polarity_phase = SPI_CK_PL_HIGH_PH_2EDGE;
	hspi1.nss                  = SPI_NSS_SOFT;
	hspi1.prescale             = SPI_PSC_8;  //F = 54MHz(APB1) / 16(PSC) = 3.375MHz (Max = 9.09MHz)
	hspi1.endian               = SPI_ENDIAN_MSB;
	spi_init(SPI1, &hspi1);
	
	spi_nss_output_disable(SPI1);
	spi_bidirectional_transfer_config(SPI1, SPI_BIDIRECTIONAL_TRANSMIT);
	
}


//I2C0,1
void I2C_Init(void)
{
//	//I2C0 -> EEPROM
//	i2c_clock_config(I2C0, 400000U, I2C_DTCY_2);
//	i2c_mode_addr_config(I2C0, I2C_I2CMODE_ENABLE, I2C_ADDFORMAT_7BITS, 0xA0);
//	i2c_enable(I2C0);
//	i2c_ack_config(I2C0, I2C_ACK_ENABLE);
	
//	//I2C1 -> DAC,TUNER
//	i2c_clock_config(I2C1, 400000U, I2C_DTCY_2);
//	i2c_mode_addr_config(I2C1, I2C_I2CMODE_ENABLE, I2C_ADDFORMAT_7BITS, 0xC8);
//	i2c_enable(I2C1);
//	i2c_ack_config(I2C1, I2C_ACK_ENABLE);
}

void RTC_Init(void)
{
	/* allow access to BKP domain */
	pmu_backup_write_enable();

	/* reset backup domain */
	bkp_deinit();

	/* enable LXTAL */
	rcu_osci_on(RCU_IRC40K);
	/* wait till LXTAL is ready */
	rcu_osci_stab_wait(RCU_IRC40K);
	
	/* select RCU_LXTAL as RTC clock source */
	rcu_rtc_clock_config(RCU_RTCSRC_IRC40K);

	/* enable RTC Clock */
	rcu_periph_clock_enable(RCU_RTC);
	
	pmu_backup_write_disable();
}


