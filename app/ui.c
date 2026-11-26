#include <stdint.h>
#include <string.h>
#include "FreeRTOS.h"
#include "cmsis_os.h"
#include "st7789.h"
#include "ui.h"

/* 消息内自带字符串副本的最大长度：当前最长文本是错误页提示（23 字节）与日期行（约 20 字节） */
#define UI_STR_MAX          40U
#define UI_QUEUE_LENGTH     24U
#define UI_QUEUE_TIMEOUT_MS 100U

/* ARMCC 的 C99 模式默认不允许匿名联合/匿名结构体，
   下面的消息体用匿名 union 共享存储，需显式开启该扩展 */
#pragma anon_unions

typedef enum
{
    UI_ACTION_FILL_COLOR,
    UI_ACTION_WRITE_STRING,
    UI_ACTION_DRAW_IMAGE,
} ui_action_t;

typedef struct
{
    ui_action_t action;
    union
    {
        struct
        {
            uint16_t x;
            uint16_t y;
            uint16_t width;
            uint16_t height;
            uint16_t color;
        } fill_color;
        struct
        {
            uint16_t x;
            uint16_t y;
            char str[UI_STR_MAX];
            uint16_t color;
            uint16_t bg_color;
            const font_def_t *font;
        } write_string;
        struct
        {
            uint16_t x;
            uint16_t y;
            uint16_t width;
            uint16_t height;
            const uint16_t *image;
        } draw_image;
    };
} ui_message_t;

static osMessageQueueId_t ui_queue;
static osSemaphoreId_t ui_ready;

static void ui_submit(const ui_message_t *message)
{
    if (ui_queue != NULL)
    {
        (void)osMessageQueuePut(ui_queue, message, 0U,
                                pdMS_TO_TICKS(UI_QUEUE_TIMEOUT_MS));
    }
}

/* 显示驱动的唯一所有者：初始化、刷屏、绘图都在这个任务里执行，
   其它任务只通过队列提交请求，避免并发访问 SPI/屏幕 */
static void ui_func(void *param)
{
    ui_message_t msg;
    (void)param;

    ST7789_Init();                  // 必须在调度器启动后调用
    (void)osSemaphoreRelease(ui_ready);

    while (1)
    {
        if (osMessageQueueGet(ui_queue, &msg, NULL, osWaitForever) != osOK)
            continue;

        switch (msg.action)
        {
        case UI_ACTION_FILL_COLOR:
            ST7789_Fill(msg.fill_color.x, msg.fill_color.y,
                        msg.fill_color.x + msg.fill_color.width - 1,
                        msg.fill_color.y + msg.fill_color.height - 1,
                        msg.fill_color.color);
            break;
        case UI_ACTION_WRITE_STRING:
            ST7789_DrawString(msg.write_string.x, msg.write_string.y,
                              msg.write_string.str, msg.write_string.font,
                              msg.write_string.color, msg.write_string.bg_color);
            break;
        case UI_ACTION_DRAW_IMAGE:
            ST7789_DrawImage(msg.draw_image.x, msg.draw_image.y,
                             msg.draw_image.width, msg.draw_image.height,
                             msg.draw_image.image);
            break;
        default:
            break;
        }
    }
}

void ui_init(void)
{
    static const osThreadAttr_t ui_attr = {
        .name = "ui",
        .stack_size = 768 * 4,
        .priority = (osPriority_t)osPriorityAboveNormal,
    };

    ui_queue = osMessageQueueNew(UI_QUEUE_LENGTH, sizeof(ui_message_t), NULL);
    configASSERT(ui_queue != NULL);

    ui_ready = osSemaphoreNew(1, 0, NULL);
    configASSERT(ui_ready != NULL);

    osThreadId_t ui_task = osThreadNew(ui_func, NULL, &ui_attr);
    configASSERT(ui_task != NULL);

    /* 等 ST7789_Init 完成再返回，保持原来“初始化 → 欢迎页”的时序 */
    (void)osSemaphoreAcquire(ui_ready, osWaitForever);
}

void ui_fill_color(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t color)
{
    ui_message_t msg;

    if (width == 0 || height == 0)
        return;

    msg.action = UI_ACTION_FILL_COLOR;
    msg.fill_color.x = x;
    msg.fill_color.y = y;
    msg.fill_color.width = width;
    msg.fill_color.height = height;
    msg.fill_color.color = color;

    ui_submit(&msg);
}

void ui_write_string(uint16_t x, uint16_t y, const char *str, uint16_t color, uint16_t bg_color, const font_def_t *font)
{
    ui_message_t msg;
    size_t len;

    if (str == NULL || font == NULL)
        return;

    msg.action = UI_ACTION_WRITE_STRING;
    msg.write_string.x = x;
    msg.write_string.y = y;
    msg.write_string.color = color;
    msg.write_string.bg_color = bg_color;
    msg.write_string.font = font;

    len = strlen(str);
    if (len >= UI_STR_MAX)
        len = UI_STR_MAX - 1;
    memcpy(msg.write_string.str, str, len);
    msg.write_string.str[len] = '\0';

    ui_submit(&msg);
}

void ui_draw_image(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint16_t *image)
{
    ui_message_t msg;

    if (image == NULL)
        return;

    msg.action = UI_ACTION_DRAW_IMAGE;
    msg.draw_image.x = x;
    msg.draw_image.y = y;
    msg.draw_image.width = width;
    msg.draw_image.height = height;
    msg.draw_image.image = image;

    ui_submit(&msg);
}
