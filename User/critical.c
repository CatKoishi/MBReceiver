#include "critical.h"
#include "gd32f10x.h"

void IRQ_Lock(void)
{
	__disable_irq();
}

void IRQ_Unlock(void)
{
	__enable_irq();
}
