#include "hw_i2c.h"
#include "critical.h"
#include "systick.h"

#define BUS	I2C1
#define PORT	GPIOB
#define SCL	GPIO_PIN_10
#define SDA	GPIO_PIN_11

#define TIMEOUT	6000	//us。最长的一段数据为127字节，约3ms
#define RETRY	10	//us，等待上一次的停止条件完成

#define INTERRUPTS	(I2C_CTL1_EVIE | I2C_CTL1_BUFIE | I2C_CTL1_ERRIE)
#define ERRORS		(I2C_STAT0_BERR | I2C_STAT0_LOSTARB | I2C_STAT0_AERR | I2C_STAT0_OUERR)

static enum { IDLE, WRITE, READ } phase = IDLE;
static HwI2C_Transfer job;
static HwI2C_Callback callback;
static uint8_t left;		//当前阶段剩余的字节数
static volatile uint8_t pos;

/****************************计时****************************/

static void After(uint16_t us)
{
	timer_channel_output_pulse_value_config(TIMER3, TIMER_CH_1, (uint16_t)(timer_counter_read(TIMER3) + us));
	timer_interrupt_flag_clear(TIMER3, TIMER_INT_FLAG_CH1);
	timer_interrupt_enable(TIMER3, TIMER_INT_CH1);
}

static void StartTimeout(void)
{
	timer_channel_output_pulse_value_config(TIMER3, TIMER_CH_2, (uint16_t)(timer_counter_read(TIMER3) + TIMEOUT));
	timer_interrupt_flag_clear(TIMER3, TIMER_INT_FLAG_CH2);
	timer_interrupt_enable(TIMER3, TIMER_INT_CH2);
}

static void StopTimers(void)
{
	timer_interrupt_disable(TIMER3, TIMER_INT_CH1 | TIMER_INT_CH2);
}

/****************************总线恢复****************************/

static void Wait5us(void)
{
	delay_cycles(SystemCoreClock / 200000);
}

//从机停在输出0的位置时会一直拉低SDA。用普通引脚打最多9个时钟让它放开，再补一个停止条件。
//即使总线没有卡住，这样的一次跳变也能清除I2CBSY误置位的问题
static void FreeBus(void)
{
	GPIO_BOP(PORT) = SCL | SDA;
	gpio_init(PORT, GPIO_MODE_OUT_OD, GPIO_OSPEED_10MHZ, SCL | SDA);
	Wait5us();
	for(uint8_t i = 0; i < 9 && gpio_input_bit_get(PORT, SDA) == RESET; i++)
	{
		GPIO_BC(PORT) = SCL;
		Wait5us();
		GPIO_BOP(PORT) = SCL;
		Wait5us();
	}
	GPIO_BC(PORT) = SCL;
	Wait5us();
	GPIO_BC(PORT) = SDA;
	Wait5us();
	GPIO_BOP(PORT) = SCL;
	Wait5us();
	GPIO_BOP(PORT) = SDA;
	Wait5us();
}

static void Setup(void)
{
	I2C_CTL0(BUS) = 0;
	FreeBus();
	gpio_init(PORT, GPIO_MODE_AF_OD, GPIO_OSPEED_10MHZ, SCL | SDA);
	I2C_CTL0(BUS) = I2C_CTL0_SRESET;
	I2C_CTL0(BUS) = 0;
	I2C_CTL1(BUS) = 0;
	I2C_CKCFG(BUS) = 0;
	i2c_clock_config(BUS, 400000, I2C_DTCY_2);	//54MHz / (400kHz*3) = 45，正好整除
	I2C_CTL0(BUS) = I2C_CTL0_I2CEN;
}

/****************************传输****************************/

static void Finish(HwI2C_Result result)
{
	I2C_CTL1(BUS) &= ~INTERRUPTS;
	StopTimers();
	phase = IDLE;
	callback(result);
}

//发出起始条件。上一次的停止条件还没有完成时不能写CTL0，稍后再试
static void Begin(void)
{
	uint32_t ctl = I2C_CTL0(BUS);
	if((ctl & (I2C_CTL0_START | I2C_CTL0_STOP)) != 0 || (I2C_STAT1(BUS) & I2C_STAT1_I2CBSY) != 0)
	{
		After(RETRY);	//总线一直忙则由超时处理
		return;
	}
	//只读2个字节时，应答位要提前一个字节决定
	ctl &= ~I2C_CTL0_POAP;
	if(phase == READ && left == 2)
		ctl |= I2C_CTL0_POAP;
	I2C_CTL0(BUS) = ctl | I2C_CTL0_ACKEN;
	I2C_CTL1(BUS) |= INTERRUPTS;
	I2C_CTL0(BUS) |= I2C_CTL0_START;
}

static void EnterPhase(uint8_t next, uint8_t size)
{
	phase = next;
	left = size;
	pos = 0;
}

//写完或读完一个阶段，停止条件已经发出
static void PhaseDone(void)
{
	I2C_CTL1(BUS) &= ~INTERRUPTS;
	if(phase == WRITE && job.rxSize != 0)
	{
		EnterPhase(READ, job.rxSize);
		After(HWI2C_GAP);
		return;
	}
	Finish(HWI2C_OK);
}

static uint8_t Read(void)
{
	left--;
	return (uint8_t)I2C_DATA(BUS);
}

//地址已应答，此时SCL被拉低，读过STAT1之后才继续
static void Addressed(void)
{
	if(phase != READ)
	{
		(void)I2C_STAT1(BUS);
		return;
	}
	if(left <= 2)
		I2C_CTL0(BUS) &= ~I2C_CTL0_ACKEN;
	if(left == 2 || left == 3)	//由BTC处理，见下
		I2C_CTL1(BUS) &= ~I2C_CTL1_BUFIE;
	if(left == 1)	//停止条件必须在这个字节收完之前设置
	{
		IRQ_Lock();
		(void)I2C_STAT1(BUS);
		I2C_CTL0(BUS) |= I2C_CTL0_STOP;
		IRQ_Unlock();
	}
	else
		(void)I2C_STAT1(BUS);
}

/*
	最后3个字节等到BTC才处理：此时数据寄存器和移位寄存器各有一个字节，SCL被拉低，
	中断来得再晚也不会多收或丢失
*/
static void Receive(uint32_t stat)
{
	uint8_t *rx = job.rx;
	if(left > 3)
	{
		if((stat & I2C_STAT0_RBNE) == 0)
			return;
		rx[pos++] = Read();
		if(left == 3)
			I2C_CTL1(BUS) &= ~I2C_CTL1_BUFIE;
	}
	else if(left == 3)
	{
		if((stat & I2C_STAT0_BTC) == 0)
			return;
		I2C_CTL0(BUS) &= ~I2C_CTL0_ACKEN;	//最后一个字节不应答
		rx[pos++] = Read();
	}
	else if(left == 2)
	{
		if((stat & I2C_STAT0_BTC) == 0)
			return;
		IRQ_Lock();	//停止条件发出之前要读走第一个字节
		I2C_CTL0(BUS) |= I2C_CTL0_STOP;
		rx[pos++] = Read();
		IRQ_Unlock();
		rx[pos++] = Read();
		PhaseDone();
	}
	else if((stat & I2C_STAT0_RBNE) != 0)
	{
		rx[pos++] = Read();
		PhaseDone();
	}
}

static void Send(uint32_t stat)
{
	if(left > 0)
	{
		if((stat & I2C_STAT0_TBE) == 0)
			return;
		I2C_DATA(BUS) = job.tx[pos++];
		if(--left == 0)		//最后一个字节发完时由BTC通知
			I2C_CTL1(BUS) &= ~I2C_CTL1_BUFIE;
	}
	else if((stat & I2C_STAT0_BTC) != 0)
	{
		I2C_CTL0(BUS) |= I2C_CTL0_STOP;
		PhaseDone();
	}
}

/****************************************************************/

void HwI2C_EventIRQ(void)
{
	uint32_t stat = I2C_STAT0(BUS);
	if(phase == IDLE)
		I2C_CTL1(BUS) &= ~INTERRUPTS;
	else if((stat & I2C_STAT0_SBSEND) != 0)
		I2C_DATA(BUS) = job.addr | (phase == READ);
	else if((stat & I2C_STAT0_ADDSEND) != 0)
		Addressed();
	else if(phase == READ)
		Receive(stat);
	else
		Send(stat);
}

void HwI2C_ErrorIRQ(void)
{
	uint32_t error = I2C_STAT0(BUS) & ERRORS;
	I2C_STAT0(BUS) = ~error & ERRORS;	//写0清除，其余各位只读
	if(phase == IDLE)
		return;
	if(error == I2C_STAT0_AERR)
	{
		I2C_CTL0(BUS) |= I2C_CTL0_STOP;
		Finish(HWI2C_NACK);
		return;
	}
	Setup();
	Finish(HWI2C_ERROR);
}

void HwI2C_TimerIRQ(void)
{
	if(timer_interrupt_flag_get(TIMER3, TIMER_INT_FLAG_CH2) != RESET)
	{
		timer_interrupt_flag_clear(TIMER3, TIMER_INT_FLAG_CH2);
		if(phase != IDLE)
		{
			Setup();
			Finish(HWI2C_ERROR);
			return;
		}
	}
	if(timer_interrupt_flag_get(TIMER3, TIMER_INT_FLAG_CH1) != RESET)
	{
		timer_interrupt_flag_clear(TIMER3, TIMER_INT_FLAG_CH1);
		timer_interrupt_disable(TIMER3, TIMER_INT_CH1);
		if(phase != IDLE)
			Begin();
	}
}

void HwI2C_Start(const HwI2C_Transfer *transfer, HwI2C_Callback done)
{
	job = *transfer;
	callback = done;
	if(job.txSize != 0)
		EnterPhase(WRITE, job.txSize);
	else
		EnterPhase(READ, job.rxSize);
	StartTimeout();
	Begin();
}

//地址没有应答时还没有写数据。第一个字节在地址应答之后才放入数据寄存器
bool HwI2C_Untouched(void)
{
	return pos == 0;
}

void HwI2C_Init(void)
{
	rcu_periph_clock_enable(RCU_I2C1);
	StopTimers();
	phase = IDLE;
	Setup();
	nvic_irq_enable(I2C1_EV_IRQn, HWI2C_PRIORITY, 0);
	nvic_irq_enable(I2C1_ER_IRQn, HWI2C_PRIORITY, 0);
}

void HwI2C_Stop(void)
{
	nvic_irq_disable(I2C1_EV_IRQn);
	nvic_irq_disable(I2C1_ER_IRQn);
	StopTimers();
	phase = IDLE;
	I2C_CTL0(BUS) = 0;
	FreeBus();
	rcu_periph_clock_disable(RCU_I2C1);
}
