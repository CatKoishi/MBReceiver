#include "tuner_bus.h"
#include "hw_i2c.h"
#include "soft_i2c.h"
#include "critical.h"
#include "systick.h"
#include "string.h"

/****************************两种总线****************************/

#if TUNER_SOFT_I2C

//软件I2C在调用者里收发完才返回，done在返回之前调用。中断的优先级最低，不影响按键和计时
static const SoftI2C Bus = { GPIOB, GPIO_PIN_10, GPIO_PIN_11 };
#define TIMER_PRIORITY	10

static void StartTransfer(const HwI2C_Transfer *t, HwI2C_Callback done)
{
	bool ack = true;
	if(t->txSize != 0)
		ack = SoftI2C_Write(&Bus, t->addr, t->tx, t->txSize);
	if(t->rxSize != 0)
	{
		delay_cycles(SystemCoreClock / 1000000 * HWI2C_GAP);
		ack &= SoftI2C_Read(&Bus, t->addr, t->rx, t->rxSize);
	}
	done(ack ? HWI2C_OK : HWI2C_NACK);
}

static void InitBus(void) {}
static void StopBus(void) {}
static bool CanRetry(void) { return false; }	//与原来的行为相同
static void Lock(void) { nvic_irq_disable(TIMER3_IRQn); }
static void Unlock(void) { nvic_irq_enable(TIMER3_IRQn, TIMER_PRIORITY, 0); }

#else

#define TIMER_PRIORITY	HWI2C_PRIORITY
#define StartTransfer	HwI2C_Start
#define InitBus		HwI2C_Init
#define StopBus		HwI2C_Stop
#define CanRetry	HwI2C_Untouched
#define Lock		IRQ_Lock
#define Unlock		IRQ_Unlock

#endif

/****************************************************************/

//正在使用总线的是谁。除了NONE，都由Done()结束
static volatile enum { NONE, MAIN, SAMPLE_I, SAMPLE_Q, REQUEST } job = NONE;
static volatile bool wanted = false;	//主循环在等总线，后台读取要让开
static volatile HwI2C_Result mainResult;
static volatile uint16_t errors = 0;
static bool scheduling = false;

static uint8_t memoryCmd[7] = { 0xFA, 0x82, 0x01, 0, 0 };	//后台读取使用
static uint8_t memoryValue[2];

static volatile bool sampling = false;
static volatile bool due = false;	//该采样了
static uint16_t sampleAddress, samplePeriod;
static uint16_t sampleNext;		//下一次的时间，TIMER3的计数
static uint32_t sampleTime;
static int16_t sampleI;
static TunerSample samples[TUNER_SAMPLES];
static volatile uint16_t head = 0, tail = 0;	//head由中断改变，tail由主循环改变

static uint16_t requestAddress[TUNER_REQUEST_MAX];
static volatile uint8_t requestNum = 0, requestPos = 0;	//requestPos等于requestNum时完成
static volatile bool requestFailed;
static TunerReply reply;

//us，溢出时回绕。相隔不能超过39s，只在中断里或关中断后调用
static uint32_t Now(void)
{
	static uint32_t last = 0, us = 0;
	uint32_t mhz = SystemCoreClock / 1000000;
	uint32_t passed = (cycle_count() - last) / mhz;
	last += passed * mhz;
	us += passed;
	return us;
}

static void Done(HwI2C_Result result);

static void StartRead(uint8_t who, uint16_t address)
{
	static const HwI2C_Transfer transfer = { TUNER_ADDRESS, sizeof(memoryCmd), 2, memoryCmd, memoryValue };
	job = who;
	memoryCmd[5] = address >> 8;
	memoryCmd[6] = (uint8_t)address;
	StartTransfer(&transfer, Done);
}

//总线空闲时开始下一次后台读取，采样优先。在中断里或关中断后调用
static void Schedule(void)
{
	if(scheduling)
		return;
	scheduling = true;
	while(job == NONE && !wanted)
	{
		if(due)
		{
			due = false;
			sampleTime = Now();
			StartRead(SAMPLE_I, sampleAddress);
		}
		else if(requestPos < requestNum)
		{
			reply.time[requestPos] = Now();
			StartRead(REQUEST, requestAddress[requestPos]);
		}
		else
			break;
	}
	scheduling = false;
}

static void Done(HwI2C_Result result)
{
	uint16_t value = ((uint16_t)memoryValue[0] << 8) | memoryValue[1];
	uint8_t who = job;
	if(result != HWI2C_OK)
		errors++;
	job = NONE;
	switch(who)
	{
		case MAIN:
			mainResult = result;
			return;		//由主循环继续
		
		case SAMPLE_I:
			if(result != HWI2C_OK || !sampling)
				break;
			sampleI = (int16_t)value;
			StartRead(SAMPLE_Q, sampleAddress + 1);	//两个字要连续读，中间不让开
			return;
		
		case SAMPLE_Q:
			if(result == HWI2C_OK && sampling && (uint16_t)(head - tail) < TUNER_SAMPLES)
			{
				TunerSample *s = &samples[head % TUNER_SAMPLES];
				s->time = sampleTime;
				s->i = sampleI;
				s->q = (int16_t)value;
				head++;
			}
			break;
		
		case REQUEST:
			if(result != HWI2C_OK)
				requestFailed = true;
			if(requestPos < requestNum)
				reply.value[requestPos++] = value;
			break;
		
		default:
			break;
	}
	Schedule();
}

/****************************主循环****************************/

//传输自己有超时，这里只防备中断没有响应的情况
static void WaitDone(void)
{
	uint32_t start = cycle_count();
	while(job != NONE)
	{
		if(cycle_count() - start < SystemCoreClock / 50)
			continue;
		Lock();
		if(job != NONE)
		{
			InitBus();
			Done(HWI2C_ERROR);
		}
		Unlock();
		return;
	}
}

static bool Transfer(const HwI2C_Transfer *transfer)
{
	wanted = true;
	WaitDone();
	for(uint8_t i = 0; i < 3; i++)
	{
		job = MAIN;
		Lock();
		StartTransfer(transfer, Done);
		Unlock();
		WaitDone();
		if(mainResult == HWI2C_OK || !CanRetry())
			break;
		delay_us(100);
	}
	wanted = false;
	Lock();
	Schedule();
	Unlock();
	return mainResult == HWI2C_OK;
}

bool TunerBus_Write(uint8_t addr, const uint8_t *data, uint8_t size)
{
	HwI2C_Transfer transfer = { addr, size, 0, data, 0 };
	return Transfer(&transfer);
}

bool TunerBus_Get(const uint8_t *cmd, uint8_t cmdSize, uint8_t *data, uint8_t size)
{
	HwI2C_Transfer transfer = { TUNER_ADDRESS, cmdSize, size, cmd, data };
	return Transfer(&transfer);
}

uint16_t TunerBus_ReadMemory(uint16_t address)
{
	uint8_t cmd[7] = { 0xFA, 0x82, 0x01, 0, 0, address >> 8, (uint8_t)address };
	uint8_t value[2];
	if(!TunerBus_Get(cmd, sizeof(cmd), value, 2))
		return 0;
	return ((uint16_t)value[0] << 8) | value[1];
}

void TunerBus_WriteMemory(uint16_t address, uint16_t value)
{
	uint8_t cmd[9] = { 0xFA, 0x02, 0x01, 0, 0, address >> 8, (uint8_t)address, value >> 8, (uint8_t)value };
	TunerBus_Write(TUNER_ADDRESS, cmd, sizeof(cmd));
}

/****************************定时采样****************************/

static void SetAlarm(uint16_t time)
{
	sampleNext = time;
	timer_channel_output_pulse_value_config(TIMER3, TIMER_CH_0, time);
}

void TunerBus_StartSampling(uint16_t address, uint16_t period)
{
	TunerBus_StopSampling();
	Lock();
	sampleAddress = address;
	samplePeriod = period;
	tail = head;
	due = false;
	sampling = true;
	SetAlarm(timer_counter_read(TIMER3) + period);
	timer_interrupt_flag_clear(TIMER3, TIMER_INT_FLAG_CH0);
	timer_interrupt_enable(TIMER3, TIMER_INT_CH0);
	Unlock();
}

void TunerBus_StopSampling(void)
{
	Lock();
	timer_interrupt_disable(TIMER3, TIMER_INT_CH0);
	sampling = false;
	due = false;
	Unlock();
}

bool TunerBus_Sampling(void)
{
	return sampling;
}

bool TunerBus_TakeSample(TunerSample *sample)
{
	if(tail == head)
		return false;
	*sample = samples[tail % TUNER_SAMPLES];
	tail++;
	return true;
}

void TunerBus_TimerIRQ(void)
{
	if(timer_interrupt_flag_get(TIMER3, TIMER_INT_FLAG_CH0) != RESET)
	{
		timer_interrupt_flag_clear(TIMER3, TIMER_INT_FLAG_CH0);
		uint16_t now = timer_counter_read(TIMER3);
		uint16_t next = sampleNext + samplePeriod;	//按原定的时间推算，不会越来越晚
		if((uint16_t)(next - now) - 5U >= samplePeriod)	//已经来不及，或者马上就到
			next = now + samplePeriod;
		SetAlarm(next);
		due = true;
		Schedule();
	}
#if !TUNER_SOFT_I2C
	HwI2C_TimerIRQ();
#endif
}

/****************************后台读取****************************/

void TunerBus_Request(const uint16_t *address, uint8_t num)
{
	Lock();
	memcpy(requestAddress, address, num * sizeof(address[0]));
	requestFailed = (job == REQUEST);	//上一次的结果会记在这一次，作废
	requestPos = 0;
	requestNum = num;
	Schedule();
	Unlock();
}

const TunerReply *TunerBus_TakeReply(void)
{
	if(requestNum == 0 || requestPos < requestNum)
		return 0;
	requestNum = requestPos = 0;
	return requestFailed ? 0 : &reply;
}

void TunerBus_CancelRequest(void)
{
	Lock();
	requestNum = requestPos = 0;
	Unlock();
}

/****************************************************************/

uint16_t TunerBus_Errors(void)
{
	return errors;
}

void TunerBus_Init(void)
{
	InitBus();
	nvic_irq_enable(TIMER3_IRQn, TIMER_PRIORITY, 0);
}

void TunerBus_Stop(void)
{
	TunerBus_StopSampling();
	TunerBus_CancelRequest();
	wanted = true;
	WaitDone();
	nvic_irq_disable(TIMER3_IRQn);
	StopBus();
}
