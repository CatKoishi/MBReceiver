/*!
    \file    at24cxx.c
    \brief   the read and write function file
    
    \version 2020-09-30, V1.0.0, firmware for GD32F10x
*/

/*
    Copyright (c) 2020, GigaDevice Semiconductor Inc.

    Redistribution and use in source and binary forms, with or without modification, 
are permitted provided that the following conditions are met:

    1. Redistributions of source code must retain the above copyright notice, this 
       list of conditions and the following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright notice, 
       this list of conditions and the following disclaimer in the documentation 
       and/or other materials provided with the distribution.
    3. Neither the name of the copyright holder nor the names of its contributors 
       may be used to endorse or promote products derived from this software without 
       specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" 
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED 
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. 
IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, 
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT 
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR 
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, 
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) 
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY 
OF SUCH DAMAGE.
*/

/*
AT24C08 -> 8192BIT-1024BYTE-64PAGE(16BYTE)-4BLOCK
ADDRESS -> Wirte:0xA0+2*Block		Read:0xA1+2*Block
*/

#include "at24cxx.h"
#include "stdio.h"

#define EEPROM_BLOCK0_ADDRESS    0xA0

bool EEP_IIC_WriteByte(uint8_t Data);


uint16_t eeprom_address;

/**************************************************************************************/

//延迟一段时间（毫秒）
void delay_page(void)
{    
  uint16_t i=0;  
	i=50000;  //自己定义
	while(i--) ;    
}

//1即是1/4个周期
static void EEP_Delay(uint8_t i)
{
	uint8_t cnt = 3;
	while(i--)
	{
		cnt = 3;
		while(cnt--);
	}
}

bool EEP_IIC_Start(uint8_t addr)
{
	EEP_SDA(0);
	EEP_Delay(4);
	EEP_SCL(0);
	return EEP_IIC_WriteByte(addr);
}

bool EEP_IIC_Restart(uint8_t addr)
{
	EEP_Delay(4);
	EEP_SDA(1);
	EEP_Delay(4);
	EEP_SCL(1);
	EEP_Delay(4);
	return EEP_IIC_Start(addr);
}

void EEP_IIC_Stop(void)
{
	EEP_SDA(0);
	EEP_Delay(4);
	EEP_SCL(1);
	EEP_Delay(4);
	EEP_SDA(1);
	EEP_Delay(4);
}

bool EEP_IIC_WriteByte(uint8_t Data)
{
	
	for (uint8_t m = 0x80; m != 0; m >>= 1)
	{
		// 循环进来的时候SCL必定是LOW，出去的时候也是
		EEP_Delay(1);
		(m & Data) ? EEP_SDA(1) : EEP_SDA(0);
		EEP_Delay(1);
		EEP_SCL(1);
		EEP_Delay(2);
		EEP_SCL(0);
	}
	EEP_Delay(1);
	EEP_SDA(1);// 释放总线，为了接收ACK
	EEP_Delay(1);
	EEP_SCL(1);
	EEP_Delay(1);
	uint8_t rtn = READ_EEP_SDA;
	EEP_Delay(1);
	EEP_SCL(0);
	EEP_SDA(0);
	return rtn == 0;
}

uint8_t EEP_IIC_ReadByte(bool last)
{
	uint8_t b = 0;
	EEP_SDA(1);// 释放总线，接收数据
	for (uint8_t count = 0; count < 8; count++)
	{
		// 循环进来的时候SCL必定是LOW，出去的时候也是
		b <<= 1;
		EEP_Delay(2);
		EEP_SCL(1);
		EEP_Delay(1);
		while (!READ_EEP_SCL); // 应对I2C Clock Stretching
		if (READ_EEP_SDA) b |= 0x01;
		EEP_Delay(1);
		EEP_SCL(0);
	}
	(last) ? EEP_SDA(1) : EEP_SDA(0);
	EEP_Delay(2);
	EEP_SCL(1);
	EEP_Delay(2);
	EEP_SCL(0);
	EEP_SDA(0);
	return b;
}

/**************************************************************************************/


/*!
    \brief      initialize peripherals used by the I2C EEPROM driver
    \param[in]  block: eeprom block to write/read [0,1,2,3]
    \param[out] none
    \retval     none
*/
void eeprom_init(uint8_t block)
{
  eeprom_address = EEPROM_BLOCK0_ADDRESS+2*block;
}

//size <= page size
void eeprom_byte_write(uint8_t addr, uint8_t *data, uint8_t size)
{
	EEP_IIC_Start(eeprom_address&0xFE);
	
	EEP_IIC_WriteByte(addr);
	
	for(uint8_t i = 0;i<size;i++)
	{
		EEP_IIC_WriteByte(data[i]);
	}
	
	EEP_IIC_Stop();
}

//size <= 256
void eeprom_write(uint8_t addr, uint8_t *data, uint16_t size)
{
	uint16_t dataleft = size;
	uint16_t count = 0;
	
	while(dataleft)
	{
		delay_page();
		if(dataleft > I2C_PAGE_SIZE)
		{
			eeprom_byte_write(addr+count,data+count,I2C_PAGE_SIZE);
			dataleft -= I2C_PAGE_SIZE;
			count += I2C_PAGE_SIZE;
		}
		else
		{
			eeprom_byte_write(addr+count,data+count,dataleft);
			break;
		}
	}
}


void eeprom_read(uint8_t addr, uint8_t *data, uint16_t size)
{
	uint16_t i = 0;
	
	EEP_IIC_Start(eeprom_address&0xFE);
	EEP_IIC_WriteByte(addr);
	
	EEP_IIC_Restart(eeprom_address|0x01);
	for(i = 0;i<size-1;i++)
	{
		data[i] = EEP_IIC_ReadByte(0);
	}
	data[i] = EEP_IIC_ReadByte(1);
	EEP_IIC_Stop();
}


