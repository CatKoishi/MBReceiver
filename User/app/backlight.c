#include "backlight.h"
#include "board.h"
#include "settings.h"

static volatile uint16_t timeLeft = 0;	//单位0.1s，0为不计时

void Backlight_Apply(void)
{
	if(gSettings.backlight == 0)
		DAC_OutVol(BLSIG_CH, 0);
	else
		DAC_OutVol(BLSIG_CH, 10*gSettings.backlight + gSettings.backlightBase);
}

void Backlight_Off(void)
{
	DAC_OutVol(BLSIG_CH, 0);
}

void Backlight_Wake(void)
{
	timeLeft = gSettings.backlightTime;
}

void Backlight_Tick100ms(void)
{
	if(timeLeft == 0)
		return;
	if(DAC_GetValue(BLSIG_CH) == 0 && gSettings.backlight != 0)
		Backlight_Apply();
	timeLeft--;
	if(timeLeft == 0)
		Backlight_Off();
}
