#include "lowpower.h"
#include "gd32f10x.h"


void LP_EnterDeepsleep(void)
{
	uint32_t tt = 0;
	// Stop SysTick
	SysTick->CTRL = 0x00;
	SysTick->VAL  = 0x00;
	// Disable unnecessary EXTI
	exti_interrupt_disable(EXTI_10);
	exti_flag_clear(EXTI_4 | EXTI_10);
	// Disable LSI,RTC
	pmu_backup_write_enable();
	rcu_periph_clock_disable(RCU_RTC);
	rcu_osci_off(RCU_IRC40K);
	// Clear Flag
	pmu_flag_clear(PMU_FLAG_RESET_WAKEUP);
	// Disable irq
	__disable_irq();
	// DeepSleep...
	while(1)
	{
		pmu_to_deepsleepmode(PMU_LDO_LOWPOWER, WFI_CMD);
		while(gpio_input_bit_get(GPIOB,GPIO_PIN_4) == RESET)
		{
			tt++;
			if(tt>800000)
				break;
		}
		if(tt>800000)
			break;
		tt=0;
	}
	
	// System Reset
	__set_FAULTMASK(1);
	NVIC_SystemReset();
	
}
