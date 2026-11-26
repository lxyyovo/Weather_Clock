/**
 * @file console.c
 * @brief USART2 调试日志，支持多个任务并发写入。
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"

#include "console.h"
#include "esp32.h"
#include "usart.h"

#define CONSOLE_UART_HANDLE          (&huart2)
#define CONSOLE_UART_INSTANCE        (USART2)

#define LOG_QUEUE_LENGTH             12U
#define LOG_TEXT_LENGTH              160U
#define UART_BUSY_TIMEOUT_MS         20U
#define UART_TX_TIMEOUT_MS           250U
#define UART_MUTEX_TIMEOUT_MS        300U

typedef struct
{
    char text[LOG_TEXT_LENGTH];
} log_message_t;

static SemaphoreHandle_t tx_complete_semaphore;
static SemaphoreHandle_t tx_mutex;
static QueueHandle_t log_queue;
static console_received_func_t received_function;
static uint8_t received_byte;

static void log_task(void *argument);

void console_init(void)
{
    tx_complete_semaphore = xSemaphoreCreateBinary();
    tx_mutex = xSemaphoreCreateMutex();
    log_queue = xQueueCreate(LOG_QUEUE_LENGTH, sizeof(log_message_t));

    configASSERT(tx_complete_semaphore != NULL);
    configASSERT(tx_mutex != NULL);
    configASSERT(log_queue != NULL);
    configASSERT(xTaskCreate(log_task, "log", 256U, NULL,
                             tskIDLE_PRIORITY + 1U, NULL) == pdPASS);

    (void)HAL_UART_Receive_IT(CONSOLE_UART_HANDLE, &received_byte, 1U);
}

void console_log(const char *format, ...)
{
    log_message_t message;
    va_list arguments;

    if (format == NULL || log_queue == NULL)
    {
        return;
    }

    va_start(arguments, format);
    (void)vsnprintf(message.text, sizeof(message.text), format, arguments);
    va_end(arguments);

    (void)xQueueSend(log_queue, &message, 0U);
}

int fputc(int character, FILE *stream)
{
    log_message_t message = {{0}};

    (void)stream;
    message.text[0] = (char)character;

    if (log_queue != NULL)
    {
        (void)xQueueSend(log_queue, &message, 0U);
    }

    return character;
}

static void log_task(void *argument)
{
    log_message_t message;

    (void)argument;
    for (;;)
    {
        if (xQueueReceive(log_queue, &message, portMAX_DELAY) == pdPASS)
        {
            (void)console_write(message.text);
        }
    }
}

bool console_write(const char *text)
{
    HAL_StatusTypeDef status;
    TickType_t busy_started;
    size_t remaining;
    bool success = true;

    if (text == NULL || tx_complete_semaphore == NULL || tx_mutex == NULL)
    {
        return false;
    }

    if (xSemaphoreTake(tx_mutex, pdMS_TO_TICKS(UART_MUTEX_TIMEOUT_MS)) != pdTRUE)
    {
        return false;
    }

    remaining = strlen(text);
    while (remaining > 0U)
    {
        uint16_t chunk_size = remaining > UINT16_MAX ? UINT16_MAX : (uint16_t)remaining;

        while (xSemaphoreTake(tx_complete_semaphore, 0U) == pdTRUE)
        {
        }

        busy_started = xTaskGetTickCount();
        do
        {
            status = HAL_UART_Transmit_DMA(CONSOLE_UART_HANDLE,
                                           (uint8_t *)text,
                                           chunk_size);
            if (status == HAL_BUSY)
            {
                vTaskDelay(pdMS_TO_TICKS(1U));
            }
        } while (status == HAL_BUSY &&
                 (xTaskGetTickCount() - busy_started) < pdMS_TO_TICKS(UART_BUSY_TIMEOUT_MS));

        if (status != HAL_OK)
        {
            success = false;
            break;
        }

        if (xSemaphoreTake(tx_complete_semaphore,
                           pdMS_TO_TICKS(UART_TX_TIMEOUT_MS)) != pdTRUE)
        {
            (void)HAL_UART_AbortTransmit(CONSOLE_UART_HANDLE);
            success = false;
            break;
        }

        text += chunk_size;
        remaining -= chunk_size;
    }

    (void)xSemaphoreGive(tx_mutex);
    return success;
}

void console_received_register(console_received_func_t function)
{
    received_function = function;
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *uart)
{
    if (uart->Instance == CONSOLE_UART_INSTANCE && tx_complete_semaphore != NULL)
    {
        BaseType_t higher_priority_task_woken = pdFALSE;

        xSemaphoreGiveFromISR(tx_complete_semaphore, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
    if (uart->Instance == CONSOLE_UART_INSTANCE)
    {
        if (received_function != NULL)
        {
            received_function(received_byte);
        }

        (void)HAL_UART_Receive_IT(uart, &received_byte, 1U);
    }
    else if (uart->Instance == USART1)
    {
        esp_at_rx_isr();
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
    if (uart->Instance == CONSOLE_UART_INSTANCE)
    {
        if (uart->RxState == HAL_UART_STATE_READY)
        {
            (void)HAL_UART_Receive_IT(uart, &received_byte, 1U);
        }
    }
    else if (uart->Instance == USART1 && uart->RxState == HAL_UART_STATE_READY)
    {
        esp_at_rx_restart();
    }
}
