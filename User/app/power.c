#include "power.h"
#include "settings.h"
#include "tef668x.h"
#include "tuner_bus.h"
#include "LCD19264.h"
#include "gui.h"
#include "lowpower.h"

static volatile uint8_t batteryVoltage = 37;

//每60s测量一次，PC2接通分压电阻1s后再采样
void Battery_Tick100ms(void)
{
	static uint16_t count = 0;
	count++;
	if(count == 600)
		count = 0;
	
	if(count == 10)
		gpio_bit_set(GPIOC,GPIO_PIN_2);
	if(count == 20)
		adc_software_trigger_enable(ADC0, ADC_REGULAR_CHANNEL);
}

void Battery_ConversionDone(uint16_t value)
{
	batteryVoltage = myround(value*0.1612);	//add conpensation & round
	gpio_bit_reset(GPIOC,GPIO_PIN_2);
}

uint8_t Battery_Voltage(void)
{
	return batteryVoltage;
}

/****************************************************************/

static bool enabled = false;
static uint16_t elapsed = 0;

bool APO_Enabled(void)
{
	return enabled;
}

void APO_Enable(bool on)
{
	enabled = on;
	elapsed = 0;
}

void APO_Restart(void)
{
	elapsed = 0;
}

void APO_Tick(void)
{
	if(!enabled)
		return;
	elapsed += APO_TICK;
	if(elapsed < gSettings.sleepTime)
		return;
	DispPower(1);
	TEF_Shutdown();
	TunerBus_Stop();
	LP_EnterDeepsleep();	//按MENU键后复位
}
