#include "soft_i2c.h"
#include "systick.h"

#define SCL_HIGH(bus)	(GPIO_BOP((bus)->port) = (bus)->scl)
#define SCL_LOW(bus)	(GPIO_BC((bus)->port) = (bus)->scl)
#define SDA_HIGH(bus)	(GPIO_BOP((bus)->port) = (bus)->sda)
#define SDA_LOW(bus)	(GPIO_BC((bus)->port) = (bus)->sda)
#define READ_SCL(bus)	gpio_input_bit_get((bus)->port, (bus)->scl)
#define READ_SDA(bus)	gpio_input_bit_get((bus)->port, (bus)->sda)

//1/4个周期为0.65us，SCL低电平不少于1.3us，满足400kHz模式的要求
static void Quarter(uint8_t n)
{
	delay_cycles(n * ((SystemCoreClock / 1000000 * 65 + 99) / 100));
}

//发送1字节，返回从机是否应答。进入和退出时SCL都是低电平
static bool WriteByte(const SoftI2C *bus, uint8_t data)
{
	bool ack;
	for(uint8_t mask = 0x80; mask != 0; mask >>= 1)
	{
		Quarter(1);
		if(data & mask)
			SDA_HIGH(bus);
		else
			SDA_LOW(bus);
		Quarter(1);
		SCL_HIGH(bus);
		Quarter(2);
		SCL_LOW(bus);
	}
	Quarter(1);
	SDA_HIGH(bus);	//释放总线，接收ACK
	Quarter(1);
	SCL_HIGH(bus);
	Quarter(1);
	ack = (READ_SDA(bus) == RESET);
	Quarter(1);
	SCL_LOW(bus);
	SDA_LOW(bus);
	return ack;
}

//接收1字节，最后一个字节不应答
static uint8_t ReadByte(const SoftI2C *bus, bool last)
{
	uint8_t data = 0;
	SDA_HIGH(bus);	//释放总线，接收数据
	for(uint8_t i = 0; i < 8; i++)
	{
		data <<= 1;
		Quarter(2);
		SCL_HIGH(bus);
		Quarter(1);
		while(READ_SCL(bus) == RESET);	//从机拉低SCL时等待
		if(READ_SDA(bus) != RESET)
			data |= 0x01;
		Quarter(1);
		SCL_LOW(bus);
	}
	if(last)
		SDA_HIGH(bus);
	else
		SDA_LOW(bus);
	Quarter(2);
	SCL_HIGH(bus);
	Quarter(2);
	SCL_LOW(bus);
	SDA_LOW(bus);
	return data;
}

static bool Start(const SoftI2C *bus, uint8_t addr)
{
	SDA_LOW(bus);
	Quarter(4);
	SCL_LOW(bus);
	return WriteByte(bus, addr);
}

static bool Restart(const SoftI2C *bus, uint8_t addr)
{
	Quarter(4);
	SDA_HIGH(bus);
	Quarter(4);
	SCL_HIGH(bus);
	Quarter(4);
	return Start(bus, addr);
}

static void Stop(const SoftI2C *bus)
{
	SDA_LOW(bus);
	Quarter(4);
	SCL_HIGH(bus);
	Quarter(4);
	SDA_HIGH(bus);
	Quarter(4);
}

static void ReadBytes(const SoftI2C *bus, uint8_t *data, uint16_t size)
{
	for(uint16_t i = 0; i < size; i++)
		data[i] = ReadByte(bus, i + 1 == size);
}

bool SoftI2C_Write(const SoftI2C *bus, uint8_t addr, const uint8_t *data, uint16_t size)
{
	bool ack = Start(bus, addr & 0xFE);
	for(uint16_t i = 0; i < size; i++)
		ack &= WriteByte(bus, data[i]);
	Stop(bus);
	return ack;
}

bool SoftI2C_Read(const SoftI2C *bus, uint8_t addr, uint8_t *data, uint16_t size)
{
	bool ack = Start(bus, addr | 0x01);
	ReadBytes(bus, data, size);
	Stop(bus);
	return ack;
}

bool SoftI2C_ReadReg(const SoftI2C *bus, uint8_t addr, uint8_t reg, uint8_t *data, uint16_t size)
{
	bool ack = Start(bus, addr & 0xFE);
	ack &= WriteByte(bus, reg);
	ack &= Restart(bus, addr | 0x01);
	ReadBytes(bus, data, size);
	Stop(bus);
	return ack;
}
