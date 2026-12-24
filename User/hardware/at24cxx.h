#ifndef AT24CXX_H
#define AT24CXX_H

#include "gd32f10x.h"

//AT24C08：共1024字节，分4个block，每个block 256字节，每页16字节
#define EEPROM_PAGE_SIZE	16

//读写不能跨block
void eeprom_write(uint8_t block, uint8_t addr, const uint8_t *data, uint16_t size);
void eeprom_read(uint8_t block, uint8_t addr, uint8_t *data, uint16_t size);

#endif  /* AT24CXX_H */
