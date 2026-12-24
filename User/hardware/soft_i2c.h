#ifndef __SOFT_I2C_H
#define __SOFT_I2C_H

#include "gd32f10x.h"
#include "stdbool.h"

//GPIO模拟的I2C主机。SCL和SDA需在同一端口，并配置为开漏输出
typedef struct
{
	uint32_t port;
	uint32_t scl;
	uint32_t sda;
} SoftI2C;

//addr为8位写地址，读写位由函数处理。所有从机都应答时返回true
bool SoftI2C_Write(const SoftI2C *bus, uint8_t addr, const uint8_t *data, uint16_t size);
bool SoftI2C_Read(const SoftI2C *bus, uint8_t addr, uint8_t *data, uint16_t size);
//先写1字节寄存器地址，再重复起始读取
bool SoftI2C_ReadReg(const SoftI2C *bus, uint8_t addr, uint8_t reg, uint8_t *data, uint16_t size);

#endif
