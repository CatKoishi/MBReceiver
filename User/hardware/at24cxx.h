#ifndef AT24CXX_H
#define AT24CXX_H

#include "gd32f10x.h"

//=========【配置I2C总线的信号读写】========
/* 设置SCL和SDA输出，读取电平 */
#define EEP_SCL(n) ( n ? (GPIO_BOP(GPIOB) = GPIO_PIN_8) : (GPIO_BC(GPIOB) = GPIO_PIN_8))
#define EEP_SDA(n) ( n ? (GPIO_BOP(GPIOB) = GPIO_PIN_9) : (GPIO_BC(GPIOB) = GPIO_PIN_9))
#define READ_EEP_SCL	gpio_input_bit_get(GPIOB,GPIO_PIN_8)
#define READ_EEP_SDA	gpio_input_bit_get(GPIOB,GPIO_PIN_9)
//==========================================

#define I2C_PAGE_SIZE           16

void eeprom_init(uint8_t block);
void eeprom_byte_write(uint8_t addr, uint8_t *data, uint8_t size);
void eeprom_write(uint8_t addr, uint8_t *data, uint16_t size);
void eeprom_read(uint8_t addr, uint8_t *data, uint16_t size);


#endif  /* AT24CXX_H */
