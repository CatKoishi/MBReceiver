#ifndef __LCD19264_H
#define __LCD19264_H

/****************************************************************/

#include "main.h"
#include "font.h"
#include "gd32f10x.h"

#define LCD_RST_PIN		GPIO_PIN_6
#define LCD_RST_PORT	GPIOC

#define LCD_CS_PIN		GPIO_PIN_8
#define LCD_CS_PORT		GPIOC

#define LCD_DC_PIN		GPIO_PIN_7
#define LCD_DC_PORT		GPIOC


#define CS_PIN_LOW 		gpio_bit_reset(LCD_CS_PORT,LCD_CS_PIN);
#define CS_PIN_HIGH 	gpio_bit_set(LCD_CS_PORT,LCD_CS_PIN);
#define DC_PIN_LOW 		gpio_bit_reset(LCD_DC_PORT,LCD_DC_PIN);
#define DC_PIN_HIGH 	gpio_bit_set(LCD_DC_PORT,LCD_DC_PIN);
#define RST_PIN_LOW 	gpio_bit_reset(LCD_RST_PORT,LCD_RST_PIN);
#define RST_PIN_HIGH 	gpio_bit_set(LCD_RST_PORT,LCD_RST_PIN);

void LCD_Init(void);
void DispFill(uint8_t page ,uint8_t column ,uint8_t x ,uint8_t y ,uint8_t color);
void DispPic(uint8_t page, uint8_t column, uint8_t x ,uint8_t y ,const unsigned char *dp);
void DispChar(uint8_t page, uint8_t column, char ascii, sFONT* font);
void DispString(uint8_t page, uint8_t column, const char* text, sFONT* font);
void DispStringPart(uint8_t page, uint8_t column, const char* text, sFONT* font, uint16_t start, uint16_t length);

void DispBacklight(uint8_t lumi);
void DispContrast(uint8_t contrast);
void DispBias(uint8_t bias);
void DispFrame(uint8_t fps);
void DispInverse(bool inv);
void DispPower(uint8_t mode);

/****************************************************************/

#endif
