/****************************************************************/
// JLX19264G-925-PN-S
// 串行接口
// 驱动IC : ST7525
// 水平显示，192x64像素
// 共有6 4行，8行为一个page，共有8个page，写入页数据时，由上到下写入，及最上面的像素对应数据最低位。
// 共有192列，即192column，写入顺序由左到右，写完最后一列不会自动换行。
//
// 取图像模使用img2lcd，数据水平，字节垂直，字节内数据倒序，不包含图像头数据
// 取字模使用Pctolcd2002，阴码，列行式，逆向
/****************************************************************/


#include "LCD19264.h"
#include "tuneradapt.h"
#include "stdint.h"
#include "gd32f10x.h"
#include "systick.h"

/****************************************************************/

//等待最后1字节移位输出完成，之后才能拉高CS或改变DC
static void lcd_wait_sent(void)
{
	while(RESET == spi_i2s_flag_get(SPI1, SPI_FLAG_TBE));
	while(SET == spi_i2s_flag_get(SPI1, SPI_FLAG_TRANS));
}

/****************************************************************/


/**
 * @brief  写指令
 * @param  cmd 指令
 */
void transfer_command(uint8_t cmd)
{
	CS_PIN_LOW
	DC_PIN_LOW
	while(RESET == spi_i2s_flag_get(SPI1, SPI_FLAG_TBE));
	spi_i2s_data_transmit(SPI1, cmd);
	lcd_wait_sent();
	CS_PIN_HIGH
}


/**
 * @brief  写数据
 * @param  data 数据
 */
void transfer_data(uint8_t data)
{
	CS_PIN_LOW
	DC_PIN_HIGH
	while(RESET == spi_i2s_flag_get(SPI1, SPI_FLAG_TBE));
	spi_i2s_data_transmit(SPI1, data);
	lcd_wait_sent();
	CS_PIN_HIGH
}


/**
 * @brief  写多个数据
 * @param  data 数据指针
 * @param  length 数据长度
 */
void transfer_muilt_data(uint8_t * data, uint16_t length)
{
	uint16_t i = 0;
	CS_PIN_LOW
	DC_PIN_HIGH
	for(i = 0;i<length;i++)
	{
		while(RESET == spi_i2s_flag_get(SPI1, SPI_FLAG_TBE));
		spi_i2s_data_transmit(SPI1, data[i]);
	}
	lcd_wait_sent();
	CS_PIN_HIGH
	
}


/**
 * @brief  设置LCD显存指针
 * @param  page 页数[1-8]
 * @param  column 列数[1-192]
 */
void lcd_address(uint8_t page,uint8_t column)
{
	column=column-1; //第1列，在LCD驱动IC里是第0列，所以在这里减去1
	page=page-1;		 //第1页，在LCD驱动IC里是第0页，所以在这里减去1
	transfer_command(0xB0+page); //设置页地址。每页是8行。一个画面的64行被分成8个页
	transfer_command(((column>>4)&0x0f)+0x10); //设置列地址的高4位
	transfer_command(column&0x0f); 						 //设置列地址的低4位
}


/**
 * @brief  填充屏幕（高度需为8的倍数）
 * @param  page 起始页
 * @param  column 起始列
 * @param  x 长度
 * @param  y 高度
 * @param  color 颜色 0:白色
 */
void DispFill(uint8_t page ,uint8_t column ,uint8_t x ,uint8_t y ,uint8_t color)
{
	uint8_t i,j;
	uint8_t height = (uint8_t)(y/8);
	
	for(i=0;i<height;i++)
	{
		lcd_address(page+i,column);
		for(j=0;j<x;j++)
		{
			transfer_data(color);
		}
	}
}


/**
 * @brief  写入任意大小的图像（高度需为8的倍数）
 * @param  page 页
 * @param  column 列
 * @param  x 长度
 * @param  y 高度
 * @param  *dp 图像指针
 */
void DispPic(uint8_t page, uint8_t column, uint8_t x ,uint8_t y ,const unsigned char *dp)
{
	uint8_t length, height;
	length = x;
	height = (uint8_t)(y/8);
	uint8_t i;
	for(i=0;i<height;i++)
	{
		lcd_address(page+i,column);
		transfer_muilt_data((uint8_t *)dp, length);
		dp = dp + length;
	}
}


/**
 * @brief  显示一个ASCII字符
 * @param  page 页
 * @param  column 列
 * @param  ascii 字符
 * @param  font 字体
 */
void DispChar(uint8_t page, uint8_t column, char ascii, sFONT* font)
{
	uint8_t i, ch;
	char stdch = ascii;
	if(stdch < 32 || stdch > 126)
		stdch = '?';
	uint16_t char_offset = (stdch - ' ') * font->Height * font->Width / 8;
	const unsigned char* ptr = &font->table[char_offset];
	
	for(i=0;i<(font->Height/8);i++)
	{
		lcd_address(page+i,column);
		transfer_muilt_data((uint8_t *)ptr, font->Width);
		ptr = ptr + font->Width;
	}
}


/**
 * @brief  显示ASCII字符串
 * @param  page 页
 * @param  column 列
 * @param  text 字符串
 * @param  font 字体
 */
void DispString(uint8_t page, uint8_t column, const char* text, sFONT* font)
{
	const char* p_text = text;
	uint8_t x = column;
	
	while(*p_text != 0)
	{
		DispChar(page,x,*p_text,font);
		x = x + font->Width;
		if(x+font->Width > 193)  // Wrap
		{
			x=column;
			page += font->Height/8;
			if(page > 8)
				break;
		}
		p_text++;
	}
}


/**
 * @brief  显示ASCII字符串的一部分
 * @param  page 页
 * @param  column 列
 * @param  text 字符串
 * @param  font 字体
 * @param  start 起始字符位号
 * @param  length 显示长度
 */
void DispStringPart(uint8_t page, uint8_t column, const char* text, sFONT* font, uint16_t start, uint16_t length)
{
	const char* p_text = text;
	uint8_t x = column;
	uint16_t count = length;
	p_text += start;
	
	while(*p_text != 0)
	{
		DispChar(page,x,*p_text,font);
		
		count--;
		if(count == 0)
			break;
		
		x = x + font->Width;
		if(x+font->Width > 193)  // Wrap
		{
			x=column;
			page += font->Height/8;
			if(page > 8)
				break;
		}
		p_text++;
	}
}


void DispNumber(uint8_t page, uint8_t column, int32_t number, sFONT* font, uint8_t length)
{
	int32_t num = number;
	uint8_t x = column;
}

/****************************************************************/

/**
 * @brief  LCD背光模式
 * @param  lumi 0-100 背光强度
 */
void DispBacklight(uint8_t lumi)
{
	DAC_OutVol(2, lumi);	//背光开启
}

/**
 * @brief  LCD对比度
 * @param  contrast 0-255/norm:121
 */
void DispContrast(uint8_t contrast)
{
	transfer_command(0x81); //调对比度
	transfer_command(contrast); //调对比度的值，可设置范围0x00～0xFF
}

/**
 * @brief  LCD偏压
 * @param  bias	0->1/6, 1->1/7, 2->1/8, 3->1/9
 */
void DispBias(uint8_t bias)
{
	uint8_t temp = 0xE8+bias;
	if(bias<=3)
	{
		transfer_command(temp);
	}
}

/**
 * @brief  屏幕扫描速度
 * @param  fps 0->76fps, 1->95fps, 2->132fps, 3->168fps
 */
void DispFrame(uint8_t fps)
{
	uint8_t temp = 0xA0+fps;
	if(fps<=3)
	{
		transfer_command(temp);
	}
}

/**
 * @brief  屏幕反显
 * @param  inv true->Inverse display
 */
void DispInverse(bool inv)
{
	uint8_t temp = 0xA6;
	if(inv)
		temp+=1;
	transfer_command(temp);
}

/**
 * @brief  LCD电源模式
 * @param  mode 0:正常显示 1:关闭模式
 */
void DispPower(uint8_t mode)
{
	if(mode == 0)
		transfer_command(0xAF);	//PD = 1 退出省电模式
	else if (mode ==1)
	{
		transfer_command(0xAE);	//PD = 0 省电模式
		DispBacklight(0);		//关闭背光
	}
	delay_ms(300);	//最小250ms以关闭或开启LCD升压电路
}


/**
 * @brief  LCD初始化
 */
void LCD_Init()
{
	spi_enable(SPI1);
	RST_PIN_LOW
	delay_ms(100);
	RST_PIN_HIGH
	delay_ms(200);
	transfer_command(0xE2); //软复位
	delay_ms(200);
	transfer_command(0x2F);
	delay_ms(200);
	transfer_command(0xA0); //刷新率76fps
	transfer_command(0xEB); //1/9 偏压比（bias）
	transfer_command(0xC4); //行列扫描顺序：从上到下
	transfer_command(0x81); //微调对比度
	transfer_command(0x79); //微调对比度的值，可设置范围0x00～0xFF
	DispFill(1,1,192,64,0);	//清空显存
	transfer_command(0xAF); //开显示
	DAC_Start(2);
	delay_ms(5);
}




