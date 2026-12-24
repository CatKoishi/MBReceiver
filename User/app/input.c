#include "input.h"
#include "backlight.h"
#include "critical.h"

#define KEY_SCAN_TIME	10	//按键扫描周期 ms
#define KEY_SHORT_COUNT	2
#define KEY_LONG_COUNT	100

typedef struct
{
	uint32_t port;
	uint32_t pin;
} Pin;

//按下为低电平。MENU和MUTE由外部中断触发，不在扫描之列
static const Pin KeyPin[] =
{
	[KEY_L] = { GPIOB, GPIO_PIN_6 },
	[KEY_U] = { GPIOB, GPIO_PIN_3 },
	[KEY_D] = { GPIOD, GPIO_PIN_2 },
	[KEY_O] = { GPIOC, GPIO_PIN_12 },
};
#define KEY_SCAN_NUM	(sizeof(KeyPin)/sizeof(KeyPin[0]))
static const Pin MenuPin = { GPIOB, GPIO_PIN_4 };
static const Pin MutePin = { GPIOC, GPIO_PIN_10 };

//旋转编码器，A相跳变时由B相判断方向
typedef struct
{
	Pin a, b;
	uint8_t last;		//A相上次的电平
	volatile int8_t code;
} Encoder;

static Encoder Tune = { { GPIOB, GPIO_PIN_7 }, { GPIOB, GPIO_PIN_5 }, 0, 0 };
static Encoder Volume = { { GPIOC, GPIO_PIN_11 }, { GPIOA, GPIO_PIN_15 }, 0, 0 };

static volatile uint8_t keys[KEY_NUM];
static volatile bool mute = false;
static volatile uint8_t menuDebounce = 0;	//消抖倒计时 ms
static volatile uint8_t muteDebounce = 0;

/****************************************************************/

static FlagStatus ReadPin(const Pin *pin)
{
	return gpio_input_bit_get(pin->port, pin->pin);
}

static void ScanEncoder(Encoder *enc)
{
	uint8_t now = ReadPin(&enc->a);
	if(now == enc->last)
		return;
	enc->last = now;
	enc->code = (now == ReadPin(&enc->b)) ? -1 : 1;
	Backlight_Wake();
}

static void ScanKey(Key key)
{
	static struct
	{
		enum { RELEASED, PRESSED, HELD } state;
		uint8_t count;
	} scan[KEY_SCAN_NUM];
	
	bool down = (ReadPin(&KeyPin[key]) == RESET);
	switch(scan[key].state)
	{
		case RELEASED:
			if(scan[key].count >= KEY_SHORT_COUNT)
			{
				scan[key].count = 0;
				keys[key] = KEY_SHORT;
			}
			if(down)
				scan[key].state = PRESSED;
			break;
		
		case PRESSED:
			Backlight_Wake();
			if(down)
				scan[key].count++;
			else
				scan[key].state = RELEASED;
			if(scan[key].count >= KEY_LONG_COUNT)
			{
				scan[key].state = HELD;
				scan[key].count = 0;
				keys[key] = KEY_LONG;
			}
			break;
		
		case HELD:
			if(!down)
				scan[key].state = RELEASED;
			break;
	}
}

//外部中断触发后，延时结束时仍为低电平才算按下
static bool Debounced(volatile uint8_t *count, const Pin *pin)
{
	if(*count == 0)
		return false;
	(*count)--;
	if(*count != 0 || ReadPin(pin) != RESET)
		return false;
	Backlight_Wake();
	return true;
}

/****************************************************************/

void Input_Init(void)
{
	Tune.last = ReadPin(&Tune.a);
	Volume.last = ReadPin(&Volume.a);
}

void Input_Tick1ms(void)
{
	static uint8_t scanTimer = KEY_SCAN_TIME;
	
	ScanEncoder(&Tune);
	ScanEncoder(&Volume);
	if(Debounced(&menuDebounce, &MenuPin))
		keys[KEY_M] = KEY_SHORT;
	if(Debounced(&muteDebounce, &MutePin))
		mute = !mute;
	
	scanTimer--;
	if(scanTimer == 0)
	{
		scanTimer = KEY_SCAN_TIME;
		for(uint8_t i = 0; i < KEY_SCAN_NUM; i++)
			ScanKey((Key)i);
	}
}

void Input_EdgeMenu(void)
{
	if(menuDebounce == 0)
		menuDebounce = 10;
}

void Input_EdgeMute(void)
{
	if(muteDebounce == 0)
		muteDebounce = 5;
}

/****************************************************************/

uint8_t Input_PeekKey(Key key)
{
	return keys[key];
}

//没有操作时不关中断
uint8_t Input_TakeKey(Key key)
{
	if(keys[key] == 0)
		return 0;
	IRQ_Lock();
	uint8_t value = keys[key];
	keys[key] = 0;
	IRQ_Unlock();
	return value;
}

static int8_t TakeCode(Encoder *enc)
{
	if(enc->code == 0)
		return 0;
	IRQ_Lock();
	int8_t code = enc->code;
	enc->code = 0;
	IRQ_Unlock();
	return code;
}

int8_t Input_TakeTune(void)
{
	return TakeCode(&Tune);
}

int8_t Input_TakeVolume(void)
{
	return TakeCode(&Volume);
}

bool Input_TakeMute(void)
{
	if(!mute)
		return false;
	mute = false;	//抖动时间内不会再次改变
	return true;
}

void Input_Flush(void)
{
	Input_TakeTune();
	for(uint8_t i = 0; i < KEY_NUM; i++)
		Input_TakeKey((Key)i);
}
