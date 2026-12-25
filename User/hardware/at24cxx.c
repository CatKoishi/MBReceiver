#include "at24cxx.h"
#include "soft_i2c.h"
#include "systick.h"
#include "string.h"

#define EEPROM_ADDRESS(block)	(0xA0 + 2*(block))
#define EEPROM_WRITE_TIME	5	//写入周期，单位ms

//PB8,9 -> SCL,SDA
static const SoftI2C EEPROMBus = { GPIOB, GPIO_PIN_8, GPIO_PIN_9 };

void eeprom_write(uint8_t block, uint8_t addr, const uint8_t *data, uint16_t size)
{
	uint8_t buf[EEPROM_PAGE_SIZE + 1];
	while(size > 0)
	{
		//一次写入不能跨页
		uint16_t len = EEPROM_PAGE_SIZE - addr % EEPROM_PAGE_SIZE;
		if(len > size)
			len = size;
		buf[0] = addr;
		memcpy(buf + 1, data, len);
		SoftI2C_Write(&EEPROMBus, EEPROM_ADDRESS(block), buf, len + 1);
		delay_ms(EEPROM_WRITE_TIME);
		addr += len;
		data += len;
		size -= len;
	}
}

void eeprom_read(uint8_t block, uint8_t addr, uint8_t *data, uint16_t size)
{
	SoftI2C_ReadReg(&EEPROMBus, EEPROM_ADDRESS(block), addr, data, size);
}
