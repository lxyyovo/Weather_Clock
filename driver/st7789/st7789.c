#include "st7789.h"
#include "FreeRTOS.h"	// pdMS_TO_TICKS
#include "cmsis_os.h"	// osDelay / 信号量，ST7789_Init 必须由任务调用（调度器启动之后）

/* DMA 完成等待上限（ms）：最大分片 65535 字节约 25ms，这里留足余量，
   仅用于异常时兜底，正常传输不会触及 */
#define ST7789_DMA_TIMEOUT_MS	200U
/* 阻塞发送超时（ms）：替代 HAL_MAX_DELAY，避免硬件异常时在 HAL 里死等 */
#define ST7789_SPI_TIMEOUT_MS	200U

#ifdef USE_DMA
#include <string.h>
/* 小于该长度的数据传输走阻塞方式：逐行字模（最大 128 字节）不值得每次进一次 DMA 中断 */
uint16_t DMA_MIN_SIZE = 256;
/* If you're using DMA, then u need a "framebuffer" to store datas to be displayed.
 * If your MCU onchip flash cannot
 *  store such huge image data,please
 *           do not use it.
 * These pics are for test purpose only.
 */
 #define HOR_LEN 	5	//	Also mind the resolution of your screen!
uint16_t disp_buf[ST7789_WIDTH * HOR_LEN];

/* DMA 一次发送完成信号量：代替原来的 while 忙等，让任务在传输期间让出 CPU */
static osSemaphoreId_t dma_done_sem;
/* DMA 出错标志：由 HAL_SPI_ErrorCallback 在中断中置位，WriteData 在任务中清零并检查 */
static volatile uint8_t dma_error;
#endif

/* 显示总线互斥：保护"命令 + 窗口 + 数据"整段事务。
   用递归锁，允许 DrawString 这类入口内部再调用其它绘图函数。
   当前只有一个写者(defaultTask)，加锁是为了将来把显示拆到独立任务时不会花屏/错位。 */
static osMutexId_t lcd_mutex;

static void lcd_lock(void)
{
	if (lcd_mutex != NULL)
		(void)osMutexAcquire(lcd_mutex, osWaitForever);
}

static void lcd_unlock(void)
{
	if (lcd_mutex != NULL)
		(void)osMutexRelease(lcd_mutex);
}

/**
 * @brief Write command to ST7789 controller
 * @param cmd -> command to write
 * @return none
 */
static void ST7789_WriteCommand(uint8_t cmd)
{
	ST7789_Select();
	ST7789_DC_Clr();
	(void)HAL_SPI_Transmit(&ST7789_SPI_PORT, &cmd, sizeof(cmd),
	                      ST7789_SPI_TIMEOUT_MS);
	ST7789_UnSelect();
}

/**
 * @brief Write data to ST7789 controller
 * @param buff -> pointer of data buffer
 * @param buff_size -> size of the data buffer
 * @return none
 */
static void ST7789_WriteData(uint8_t *buff, size_t buff_size)
{
	ST7789_Select();
	ST7789_DC_Set();

	// split data in small chunks because HAL can't send more than 64K at once

	while (buff_size > 0) {
		uint16_t chunk_size = buff_size > 65535 ? 65535 : buff_size;
		#ifdef USE_DMA
			if (DMA_MIN_SIZE <= chunk_size && ST7789_SPI_PORT.hdmatx != NULL)
			{
				/* 丢弃可能残留的完成令牌（上一次异常释放后若无人消费），
				   否则本次 Acquire 会立即返回，在 DMA 未完成时就继续发送 */
				while (osSemaphoreAcquire(dma_done_sem, 0U) == osOK) { }

				dma_error = 0;
				if (HAL_SPI_Transmit_DMA(&ST7789_SPI_PORT, buff, chunk_size) == HAL_OK)
				{
					/* 有界等待 DMA 完成：任务被挂起，期间 CPU 去跑其它任务 */
					if (osSemaphoreAcquire(dma_done_sem, pdMS_TO_TICKS(ST7789_DMA_TIMEOUT_MS)) != osOK)
					{
						/* 超时（中断丢失/硬件异常）：终止 DMA 并恢复 HAL 状态机，
						   降级为阻塞发送，避免任务永久阻塞或后续传输全部失败 */
						(void)HAL_SPI_Abort(&ST7789_SPI_PORT);
						(void)HAL_SPI_Transmit(&ST7789_SPI_PORT, buff, chunk_size, ST7789_SPI_TIMEOUT_MS);
					}
					else if (dma_error != 0)
					{
						/* DMA 报错：数据可能不完整，用阻塞方式重发本次分片 */
						(void)HAL_SPI_Transmit(&ST7789_SPI_PORT, buff, chunk_size, ST7789_SPI_TIMEOUT_MS);
					}
				}
				else
				{
					/* 启动失败（HAL_BUSY / HAL_ERROR）：降级为阻塞发送，绝不无限等待 */
					(void)HAL_SPI_Transmit(&ST7789_SPI_PORT, buff, chunk_size, ST7789_SPI_TIMEOUT_MS);
				}
			}
			else
				HAL_SPI_Transmit(&ST7789_SPI_PORT, buff, chunk_size, ST7789_SPI_TIMEOUT_MS);
		#else
			HAL_SPI_Transmit(&ST7789_SPI_PORT, buff, chunk_size, ST7789_SPI_TIMEOUT_MS);
		#endif
		buff += chunk_size;
		buff_size -= chunk_size;
	}

	ST7789_UnSelect();
}
/**
 * @brief Write data to ST7789 controller, simplify for 8bit data.
 * data -> data to write
 * @return none
 */
static void ST7789_WriteSmallData(uint8_t data)
{
	ST7789_Select();
	ST7789_DC_Set();
	(void)HAL_SPI_Transmit(&ST7789_SPI_PORT, &data, sizeof(data),
	                      ST7789_SPI_TIMEOUT_MS);
	ST7789_UnSelect();
}

/**
 * @brief Set the rotation direction of the display
 * @param m -> rotation parameter (please refer it in st7789.h)
 * @return none
 */
void ST7789_SetRotation(uint8_t m)
{
	ST7789_WriteCommand(ST7789_MADCTL);	// MADCTL
	switch (m) {
	case 0:
		ST7789_WriteSmallData(ST7789_MADCTL_MX | ST7789_MADCTL_MY | ST7789_MADCTL_RGB);
		break;
	case 1:
		ST7789_WriteSmallData(ST7789_MADCTL_MY | ST7789_MADCTL_MV | ST7789_MADCTL_RGB);
		break;
	case 2:
		ST7789_WriteSmallData(ST7789_MADCTL_RGB);
		break;
	case 3:
		ST7789_WriteSmallData(ST7789_MADCTL_MX | ST7789_MADCTL_MV | ST7789_MADCTL_RGB);
		break;
	default:
		break;
	}
}

/**
 * @brief Set address of DisplayWindow
 * @param xi&yi -> coordinates of window
 * @return none
 */
static void ST7789_SetAddressWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
	ST7789_Select();
	uint16_t x_start = x0 + X_SHIFT, x_end = x1 + X_SHIFT;
	uint16_t y_start = y0 + Y_SHIFT, y_end = y1 + Y_SHIFT;
	
	/* Column Address set */
	ST7789_WriteCommand(ST7789_CASET); 
	{
		uint8_t data[] = {x_start >> 8, x_start & 0xFF, x_end >> 8, x_end & 0xFF};
		ST7789_WriteData(data, sizeof(data));
	}

	/* Row Address set */
	ST7789_WriteCommand(ST7789_RASET);
	{
		uint8_t data[] = {y_start >> 8, y_start & 0xFF, y_end >> 8, y_end & 0xFF};
		ST7789_WriteData(data, sizeof(data));
	}
	/* Write to RAM */
	ST7789_WriteCommand(ST7789_RAMWR);
	ST7789_UnSelect();
}

/**
 * @brief Initialize ST7789 controller
 * @param none
 * @return none
 */
void ST7789_Init(void)
{
	osMutexAttr_t lcd_mutex_attr = {0};
	lcd_mutex_attr.name = "lcd";
	lcd_mutex_attr.attr_bits = osMutexRecursive;
	lcd_mutex = osMutexNew(&lcd_mutex_attr);
	configASSERT(lcd_mutex != NULL);

	#ifdef USE_DMA
		dma_done_sem = osSemaphoreNew(1, 0, NULL);	// 计数1、初值0：纯"完成通知"
		configASSERT(dma_done_sem != NULL);
		memset(disp_buf, 0, sizeof(disp_buf));
	#endif
	osDelay(10);
    ST7789_RST_Clr();
    osDelay(10);
    ST7789_RST_Set();
    osDelay(20);

    ST7789_WriteCommand(ST7789_COLMOD);		//	Set color mode
    ST7789_WriteSmallData(ST7789_COLOR_MODE_16bit);
  	ST7789_WriteCommand(0xB2);				//	Porch control
	{
		uint8_t data[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
		ST7789_WriteData(data, sizeof(data));
	}
	ST7789_SetRotation(ST7789_ROTATION);	//	MADCTL (Display Rotation)
	
	/* Internal LCD Voltage generator settings */
    ST7789_WriteCommand(0XB7);				//	Gate Control
    ST7789_WriteSmallData(0x35);			//	Default value
    ST7789_WriteCommand(0xBB);				//	VCOM setting
    ST7789_WriteSmallData(0x19);			//	0.725v (default 0.75v for 0x20)
    ST7789_WriteCommand(0xC0);				//	LCMCTRL	
    ST7789_WriteSmallData (0x2C);			//	Default value
    ST7789_WriteCommand (0xC2);				//	VDV and VRH command Enable
    ST7789_WriteSmallData (0x01);			//	Default value
    ST7789_WriteCommand (0xC3);				//	VRH set
    ST7789_WriteSmallData (0x12);			//	+-4.45v (defalut +-4.1v for 0x0B)
    ST7789_WriteCommand (0xC4);				//	VDV set
    ST7789_WriteSmallData (0x20);			//	Default value
    ST7789_WriteCommand (0xC6);				//	Frame rate control in normal mode
    ST7789_WriteSmallData (0x0F);			//	Default value (60HZ)
    ST7789_WriteCommand (0xD0);				//	Power control
    ST7789_WriteSmallData (0xA4);			//	Default value
    ST7789_WriteSmallData (0xA1);			//	Default value
	/**************** Division line ****************/

	ST7789_WriteCommand(0xE0);
	{
		uint8_t data[] = {0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23};
		ST7789_WriteData(data, sizeof(data));
	}

    ST7789_WriteCommand(0xE1);
	{
		uint8_t data[] = {0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23};
		ST7789_WriteData(data, sizeof(data));
	}
    //ST7789_WriteCommand (ST7789_INVON);		//	Inversion ON
	ST7789_WriteCommand (ST7789_SLPOUT);	//	Out of sleep mode
  	ST7789_WriteCommand (ST7789_NORON);		//	Normal Display on
  	ST7789_WriteCommand (ST7789_DISPON);	//	Main screen turned on	

	osDelay(50);
	ST7789_Fill_Color(BLACK);				//	Fill with Black.
}

/**
 * @brief Fill the DisplayWindow with single color
 * @param color -> color to Fill with
 * @return none
 */
void ST7789_Fill_Color(uint16_t color)
{
	uint16_t i;
	lcd_lock();
	ST7789_SetAddressWindow(0, 0, ST7789_WIDTH - 1, ST7789_HEIGHT - 1);
	ST7789_Select();

	#ifdef USE_DMA
		uint16_t k;
		/* DMA 按字节发送，ST7789 要求高字节先发，而 uint16_t 在 STM32 上是小端（低字节在低地址），
		 * 直接存 color 会先发出低字节（RED=0xF800 发出 0x00,0xF8 -> 屏幕收到 0x00F8，显示成蓝色），
		 * 所以这里先交换高低字节，保证内存里的字节顺序就是 SPI 要发送的顺序 */
		for (k = 0; k < ST7789_WIDTH * HOR_LEN; k++)
			disp_buf[k] = (uint16_t)((color >> 8) | (color << 8));
		for (i = 0; i < ST7789_HEIGHT / HOR_LEN; i++)
			ST7789_WriteData((uint8_t *)disp_buf, sizeof(disp_buf));
	#else
		uint16_t j;
		for (i = 0; i < ST7789_WIDTH; i++)
				for (j = 0; j < ST7789_HEIGHT; j++) {
					uint8_t data[] = {color >> 8, color & 0xFF};					
					ST7789_WriteData(data, sizeof(data));
				}
	#endif
	ST7789_UnSelect();
	lcd_unlock();
}

/**
 * @brief Draw a Pixel
 * @param x&y -> coordinate to Draw
 * @param color -> color of the Pixel
 * @return none
 */
void ST7789_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
	if (x >= ST7789_WIDTH || y >= ST7789_HEIGHT)
		return;
	
	ST7789_SetAddressWindow(x, y, x, y);
	uint8_t data[] = {color >> 8, color & 0xFF};
	ST7789_Select();
	ST7789_WriteData(data, sizeof(data));
	ST7789_UnSelect();
}

/**
 * @brief Fill an Area with single color
 * @param xSta&ySta -> coordinate of the start point
 * @param xEnd&yEnd -> coordinate of the end point
 * @param color -> color to Fill with
 * @return none
 */
void ST7789_Fill(uint16_t xSta, uint16_t ySta, uint16_t xEnd, uint16_t yEnd, uint16_t color)
{
	if (xEnd >= ST7789_WIDTH || yEnd >= ST7789_HEIGHT)
		return;
	lcd_lock();
	ST7789_Select();
	ST7789_SetAddressWindow(xSta, ySta, xEnd, yEnd);

	#ifdef USE_DMA
		uint16_t i;
		uint16_t w = xEnd - xSta + 1;
		uint16_t h = yEnd - ySta + 1;
		/* 用现有 disp_buf 缓存多行同色像素，一次 DMA 发送多行，避免逐像素阻塞 */
		uint16_t rows_per_chunk = (ST7789_WIDTH * HOR_LEN) / w;
		uint16_t swapped = (uint16_t)((color >> 8) | (color << 8));

		if (rows_per_chunk == 0)
			rows_per_chunk = 1;
		for (i = 0; i < w * rows_per_chunk; i++)
			disp_buf[i] = swapped;

		while (h > 0) {
			uint16_t rows = (h > rows_per_chunk) ? rows_per_chunk : h;
			ST7789_WriteData((uint8_t *)disp_buf, rows * w * sizeof(uint16_t));
			h -= rows;
		}
	#else
		uint16_t i, j;
		for (i = ySta; i <= yEnd; i++)
			for (j = xSta; j <= xEnd; j++) {
				uint8_t data[] = {color >> 8, color & 0xFF};
				ST7789_WriteData(data, sizeof(data));
			}
	#endif
	ST7789_UnSelect();
	lcd_unlock();
}

/**
 * @brief Draw a big Pixel at a point
 * @param x&y -> coordinate of the point
 * @param color -> color of the Pixel
 * @return none
 */
void ST7789_DrawPixel_4px(uint16_t x, uint16_t y, uint16_t color)
{
	if ((x <= 0) || (x > ST7789_WIDTH) ||
		 (y <= 0) || (y > ST7789_HEIGHT))	return;
	ST7789_Select();
	ST7789_Fill(x - 1, y - 1, x + 1, y + 1, color);
	ST7789_UnSelect();
}

/**
 * @brief Draw a line with single color
 * @param x1&y1 -> coordinate of the start point
 * @param x2&y2 -> coordinate of the end point
 * @param color -> color of the line to Draw
 * @return none
 */
void ST7789_DrawLine(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1,
        uint16_t color) {
	uint16_t swap;
    uint16_t steep = ABS(y1 - y0) > ABS(x1 - x0);
    if (steep) {
		swap = x0;
		x0 = y0;
		y0 = swap;

		swap = x1;
		x1 = y1;
		y1 = swap;
    }

    if (x0 > x1) {
		swap = x0;
		x0 = x1;
		x1 = swap;

		swap = y0;
		y0 = y1;
		y1 = swap;
    }

    int16_t dx, dy;
    dx = x1 - x0;
    dy = ABS(y1 - y0);

    int16_t err = dx / 2;
    int16_t ystep;

    if (y0 < y1) {
        ystep = 1;
    } else {
        ystep = -1;
    }

    for (; x0<=x1; x0++) {
        if (steep) {
            ST7789_DrawPixel(y0, x0, color);
        } else {
            ST7789_DrawPixel(x0, y0, color);
        }
        err -= dy;
        if (err < 0) {
            y0 += ystep;
            err += dx;
        }
    }
}

/**
 * @brief Draw a Rectangle with single color
 * @param xi&yi -> 2 coordinates of 2 top points.
 * @param color -> color of the Rectangle line
 * @return none
 */
void ST7789_DrawRectangle(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
	ST7789_Select();
	ST7789_DrawLine(x1, y1, x2, y1, color);
	ST7789_DrawLine(x1, y1, x1, y2, color);
	ST7789_DrawLine(x1, y2, x2, y2, color);
	ST7789_DrawLine(x2, y1, x2, y2, color);
	ST7789_UnSelect();
}

/** 
 * @brief Draw a circle with single color
 * @param x0&y0 -> coordinate of circle center
 * @param r -> radius of circle
 * @param color -> color of circle line
 * @return  none
 */
void ST7789_DrawCircle(uint16_t x0, uint16_t y0, uint8_t r, uint16_t color)
{
	int16_t f = 1 - r;
	int16_t ddF_x = 1;
	int16_t ddF_y = -2 * r;
	int16_t x = 0;
	int16_t y = r;

	ST7789_Select();
	ST7789_DrawPixel(x0, y0 + r, color);
	ST7789_DrawPixel(x0, y0 - r, color);
	ST7789_DrawPixel(x0 + r, y0, color);
	ST7789_DrawPixel(x0 - r, y0, color);

	while (x < y) {
		if (f >= 0) {
			y--;
			ddF_y += 2;
			f += ddF_y;
		}
		x++;
		ddF_x += 2;
		f += ddF_x;

		ST7789_DrawPixel(x0 + x, y0 + y, color);
		ST7789_DrawPixel(x0 - x, y0 + y, color);
		ST7789_DrawPixel(x0 + x, y0 - y, color);
		ST7789_DrawPixel(x0 - x, y0 - y, color);

		ST7789_DrawPixel(x0 + y, y0 + x, color);
		ST7789_DrawPixel(x0 - y, y0 + x, color);
		ST7789_DrawPixel(x0 + y, y0 - x, color);
		ST7789_DrawPixel(x0 - y, y0 - x, color);
	}
	ST7789_UnSelect();
}

/**
 * @brief Draw an Image on the screen
 * @param x&y -> start point of the Image
 * @param w&h -> width & height of the Image to Draw
 * @param data -> pointer of the Image array
 * @return none
 */
void ST7789_DrawImage(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *data)
{
	if ((x >= ST7789_WIDTH) || (y >= ST7789_HEIGHT))
		return;
	if ((x + w - 1) >= ST7789_WIDTH)
		return;
	if ((y + h - 1) >= ST7789_HEIGHT)
		return;

	lcd_lock();
	ST7789_Select();
	ST7789_SetAddressWindow(x, y, x + w - 1, y + h - 1);
	ST7789_WriteData((uint8_t *)data, sizeof(uint16_t) * w * h);
	ST7789_UnSelect();
	lcd_unlock();
}

/* 一整块字形的 RGB565 缓冲：最大字形是 font_76 的 ASCII 36×76 = 5472 字节。
   整块一次发送（≥256 字节自动走 DMA），替代原来逐行最多 76 次阻塞 SPI 调用 */
#define GLYPH_MAX_W	36U
#define GLYPH_MAX_H	76U
static uint8_t glyph_buf[GLYPH_MAX_W * GLYPH_MAX_H * 2U];

//通用点阵字模绘制：宽高和每行字节数由描述符决定，支持任意 8 倍数宽度的字库
static void ST7789_DrawGlyph(uint16_t x, uint16_t y, const uint8_t *model,
                             uint8_t w, uint8_t h, uint16_t color, uint16_t bgcolor)
{
	if (model == 0 || w == 0 || h == 0 || x >= ST7789_WIDTH || y >= ST7789_HEIGHT)
		return;
	if ((x + w - 1) >= ST7789_WIDTH || (y + h - 1) >= ST7789_HEIGHT)
		return;

	uint32_t bytes = (uint32_t)w * h * 2U;
	if (bytes > sizeof(glyph_buf))
		return;			// 以后引入更大字库时需同步放大 glyph_buf

	uint8_t stride = (w + 7) / 8;	// 每行字节数按 8 对齐向上取整，支持 10/12 等任意宽度

	//整窗批量发送：一次设置窗口，各像素拼进缓冲后整块发出
	ST7789_SetAddressWindow(x, y, x + w - 1, y + h - 1);
	ST7789_Select();

	uint8_t *p = glyph_buf;
	for (uint16_t row = 0; row < h; row++) {
		for (uint16_t column = 0; column < w; column++) {
			uint8_t bitmap = model[row * stride + column / 8];
			uint16_t c = (bitmap & (0x80 >> (column % 8))) ? color : bgcolor;
			*p++ = c >> 8;
			*p++ = c & 0xFF;
		}
	}
	/* 整个字形一次发出：原来是每行(72 字节)一次阻塞调用，font_76 要 76 次 */
	ST7789_WriteData(glyph_buf, (uint16_t)bytes);

	ST7789_UnSelect();
}

/**
 * @brief Draw a UTF-8 string, matching each chinese char by its name field
 * @param  x&y -> cursor of the start point
 * @param  str -> string to write (UTF-8 encoded)
 * @param  font -> font descriptor (font_32 / font_20 ...)
 * @param  color -> color of the string
 * @param  bgcolor -> background color of the string
 * @return  none
 */
void ST7789_DrawString(uint16_t x, uint16_t y, const char *str, const font_def_t *font, uint16_t color, uint16_t bgcolor)
{
	const uint8_t *p = (const uint8_t *)str;
	uint16_t cx = x;

	lcd_lock();

	while (*p) {
		if (*p < 0x80) {
			//ASCII 字符：下标 = 汉字数量 + (字符码 - ascii_min)，直接定位
			uint8_t ch = *p;
			if (ch >= font->ascii_min && ch - font->ascii_min < font->ascii_count)
				ST7789_DrawGlyph(cx, y, font->model[font->cn_count + (ch - font->ascii_min)].model,
				                 font->ascii_w, font->ascii_h, color, bgcolor);
			p++;
			cx += font->ascii_w;
		} else {
			//UTF-8 汉字：用 3 字节序列与各字模的 name(UTF-8) 匹配
			uint8_t i;
			for (i = 0; i < font->cn_count; i++) {
				const char *nm = font->model[i].name;
				if (nm && (uint8_t)nm[0] == p[0] && (uint8_t)nm[1] == p[1] && (uint8_t)nm[2] == p[2]) {
					ST7789_DrawGlyph(cx, y, font->model[i].model,
					                 font->cn_w, font->cn_h, color, bgcolor);
					break;
				}
			}
			p += 3;
			cx += font->cn_w;
		}
	}
	lcd_unlock();
}

/** 
 * @brief Draw a filled Rectangle with single color
 * @param  x&y -> coordinates of the starting point
 * @param w&h -> width & height of the Rectangle
 * @param color -> color of the Rectangle
 * @return  none
 */
void ST7789_DrawFilledRectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
	ST7789_Select();
	uint16_t i;

	/* Check input parameters */
	if (x >= ST7789_WIDTH ||
		y >= ST7789_HEIGHT) {
		/* Return error */
		return;
	}

	/* Check width and height */
	if ((x + w) >= ST7789_WIDTH) {
		w = ST7789_WIDTH - x;
	}
	if ((y + h) >= ST7789_HEIGHT) {
		h = ST7789_HEIGHT - y;
	}

	/* Draw lines */
	for (i = 0; i <= h; i++) {
		/* Draw lines */
		ST7789_DrawLine(x, y + i, x + w, y + i, color);
	}
	ST7789_UnSelect();
}

#ifdef USE_DMA
/**
 * @brief SPI DMA 发送完成回调（DMA 中断里调用），唤醒等待中的任务
 */
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi)
{
	if (hspi == &ST7789_SPI_PORT && dma_done_sem != NULL)
		osSemaphoreRelease(dma_done_sem);
}

/**
 * @brief SPI 传输出错回调：置错误标志并唤醒等待任务，由任务决定重发
 */
void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
	if (hspi == &ST7789_SPI_PORT && dma_done_sem != NULL)
	{
		/* 只置错误标志，由等待中的任务决定重发：
		   若直接当成功释放信号量（原先的写法），上层会把不完整的一帧当成功 */
		dma_error = 1;
		osSemaphoreRelease(dma_done_sem);
	}
}
#endif
