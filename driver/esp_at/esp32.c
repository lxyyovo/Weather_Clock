/**
 * @file esp32.c
 * @brief ESP-AT 串口驱动及 WiFi、SNTP、HTTP 命令封装。
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cmsis_os.h"

#include "esp32.h"
#include "usart.h"

#define ARRAY_SIZE(array)                (sizeof(array) / sizeof((array)[0]))

#define ESP_RESPONSE_SIZE                2048U
#define ESP_RX_RING_SIZE                 1024U
#define ESP_UART_TX_TIMEOUT_MS           200U
#define ESP_COMMAND_RETRY_COUNT          2U

typedef enum
{
    AT_ACK_NONE,
    AT_ACK_OK,
    AT_ACK_ERROR,
    AT_ACK_BUSY,
    AT_ACK_READY,
} at_ack_t;

typedef struct
{
    at_ack_t ack;
    const char *text;
} at_ack_match_t;

static const at_ack_match_t ack_matches[] =
{
    {AT_ACK_OK, "OK\r\n"},
    {AT_ACK_ERROR, "ERROR\r\n"},
    {AT_ACK_BUSY, "busy p...\r\n"},
    {AT_ACK_READY, "ready\r\n"},
};

static char response_buffer[ESP_RESPONSE_SIZE];
static uint8_t rx_ring[ESP_RX_RING_SIZE];
static volatile uint16_t rx_head;
static volatile uint16_t rx_tail;
static volatile bool rx_overflow;
static uint8_t rx_byte;

static bool wait_for_boot(uint32_t timeout_ms);

void esp_at_rx_restart(void)
{
    (void)HAL_UART_Receive_IT(&huart1, &rx_byte, 1U);
}

void esp_at_rx_isr(void)
{
    uint16_t next = (uint16_t)((rx_head + 1U) % ESP_RX_RING_SIZE);

    if (next != rx_tail)
    {
        rx_ring[rx_head] = rx_byte;
        rx_head = next;
    }
    else
    {
        rx_overflow = true;
    }

    esp_at_rx_restart();
}

static bool receive_byte(uint8_t *byte)
{
    if (rx_tail == rx_head)
    {
        return false;
    }

    *byte = rx_ring[rx_tail];
    rx_tail = (uint16_t)((rx_tail + 1U) % ESP_RX_RING_SIZE);
    return true;
}

static void flush_receive_buffer(void)
{
    rx_tail = rx_head;
    rx_overflow = false;
}

static bool write_line(const char *text)
{
    size_t length;

    if (text == NULL)
    {
        return false;
    }

    length = strlen(text);
    if (length > UINT16_MAX)
    {
        return false;
    }

    if (HAL_UART_Transmit(&huart1, (uint8_t *)text, (uint16_t)length,
                          ESP_UART_TX_TIMEOUT_MS) != HAL_OK)
    {
        return false;
    }

    return HAL_UART_Transmit(&huart1, (uint8_t *)"\r\n", 2U,
                             ESP_UART_TX_TIMEOUT_MS) == HAL_OK;
}

static at_ack_t match_ack(const char *line)
{
    for (uint32_t index = 0U; index < ARRAY_SIZE(ack_matches); index++)
    {
        if (strcmp(line, ack_matches[index].text) == 0)
        {
            return ack_matches[index].ack;
        }
    }

    return AT_ACK_NONE;
}

static at_ack_t wait_for_response(uint32_t timeout_ms)
{
    uint32_t length = 0U;
    uint32_t started = HAL_GetTick();
    const char *line = response_buffer;

    response_buffer[0] = '\0';
    while (length < sizeof(response_buffer) - 1U)
    {
        uint8_t byte;

        if (rx_overflow)
        {
            return AT_ACK_NONE;
        }

        if (!receive_byte(&byte))
        {
            if ((uint32_t)(HAL_GetTick() - started) >= timeout_ms)
            {
                return AT_ACK_NONE;
            }

            osDelay(1U);
            continue;
        }

        response_buffer[length++] = (char)byte;
        response_buffer[length] = '\0';

        if (byte == '\n')
        {
            at_ack_t ack = match_ack(line);
            if (ack != AT_ACK_NONE)
            {
                return ack;
            }

            line = response_buffer + length;
        }
    }

    return AT_ACK_NONE;
}

bool esp_at_write_command(const char *command, uint32_t timeout_ms)
{
    if (command == NULL || timeout_ms == 0U)
    {
        return false;
    }

    for (uint32_t attempt = 0U; attempt < ESP_COMMAND_RETRY_COUNT; attempt++)
    {
        at_ack_t ack;

        flush_receive_buffer();
        if (!write_line(command))
        {
            return false;
        }

        ack = wait_for_response(timeout_ms);
        if (ack == AT_ACK_OK)
        {
            return true;
        }

        if (ack != AT_ACK_BUSY)
        {
            return false;
        }

        osDelay(100U);
    }

    return false;
}

const char *esp_at_get_response(void)
{
    return response_buffer;
}

static bool wait_for_boot(uint32_t timeout_ms)
{
    uint32_t started = HAL_GetTick();

    while ((uint32_t)(HAL_GetTick() - started) < timeout_ms)
    {
        if (esp_at_write_command("AT", 250U))
        {
            return true;
        }

        osDelay(100U);
    }

    return false;
}

bool esp_at_init(void)
{
    flush_receive_buffer();
    esp_at_rx_restart();
    return wait_for_boot(3000U);
}

bool esp_at_wifi_init(void)
{
    return esp_at_write_command("AT+CWMODE=1", 2000U);
}

bool esp_at_connect_wifi(const char *ssid, const char *password, const char *mac)
{
    char command[192];
    int length;

    if (ssid == NULL || password == NULL)
    {
        return false;
    }

    length = snprintf(command, sizeof(command),
                      "AT+CWJAP=\"%s\",\"%s\"", ssid, password);
    if (length < 0 || (size_t)length >= sizeof(command))
    {
        return false;
    }

    if (mac != NULL)
    {
        int appended = snprintf(command + length, sizeof(command) - (size_t)length,
                                ",\"%s\"", mac);
        if (appended < 0 || (size_t)appended >= sizeof(command) - (size_t)length)
        {
            return false;
        }
    }

    return esp_at_write_command(command, 15000U);
}

static bool parse_connection_state(const char *response, esp_wifi_info_t *info)
{
    int state;
    const char *line = strstr(response, "+CWSTATE:");

    if (line == NULL || sscanf(line, "+CWSTATE:%d", &state) != 1)
    {
        return false;
    }

    info->connected = state == 2;
    if (!info->connected)
    {
        info->ssid[0] = '\0';
        return true;
    }

    return sscanf(line, "+CWSTATE:%d,\"%63[^\"]", &state, info->ssid) == 2;
}

static bool parse_access_point(const char *response, esp_wifi_info_t *info)
{
    const char *line = strstr(response, "+CWJAP:");

    if (line == NULL)
    {
        return false;
    }

    return sscanf(line, "+CWJAP:\"%63[^\"]\",\"%17[^\"]\",%d,%d",
                  info->ssid, info->bssid, &info->channel, &info->rssi) == 4;
}

bool esp_at_get_wifi_info(esp_wifi_info_t *info)
{
    if (info == NULL)
    {
        return false;
    }

    memset(info, 0, sizeof(*info));
    if (!esp_at_write_command("AT+CWSTATE?", 2000U) ||
        !parse_connection_state(esp_at_get_response(), info))
    {
        return false;
    }

    if (info->connected && esp_at_write_command("AT+CWJAP?", 2000U))
    {
        (void)parse_access_point(esp_at_get_response(), info);
    }

    return true;
}

bool esp_at_sntp_init(void)
{
    return esp_at_write_command("AT+CIPSNTPCFG=1,8", 2000U);
}

static uint8_t month_number(const char *month)
{
    static const char *const months[] =
    {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };

    for (uint8_t index = 0U; index < ARRAY_SIZE(months); index++)
    {
        if (strcmp(month, months[index]) == 0)
        {
            return (uint8_t)(index + 1U);
        }
    }

    return 0U;
}

static uint8_t weekday_number(const char *weekday)
{
    static const char *const weekdays[] =
    {
        "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"
    };

    for (uint8_t index = 0U; index < ARRAY_SIZE(weekdays); index++)
    {
        if (strcmp(weekday, weekdays[index]) == 0)
        {
            return (uint8_t)(index + 1U);
        }
    }

    return 0U;
}

static bool parse_network_time(const char *response, esp_date_time_t *date)
{
    char weekday[4];
    char month[4];
    const char *line = strstr(response, "+CIPSNTPTIME:");

    if (line == NULL)
    {
        return false;
    }

    if (sscanf(line, "+CIPSNTPTIME:%3s %3s %hhu %hhu:%hhu:%hhu %hu",
               weekday, month, &date->day, &date->hour, &date->minute,
               &date->second, &date->year) != 7)
    {
        return false;
    }

    date->weekday = weekday_number(weekday);
    date->month = month_number(month);
    return date->weekday != 0U && date->month != 0U;
}

bool esp_at_sntp_get_time(esp_date_time_t *date)
{
    if (date == NULL || !esp_at_write_command("AT+CIPSNTPTIME?", 2000U))
    {
        return false;
    }

    memset(date, 0, sizeof(*date));
    return parse_network_time(esp_at_get_response(), date);
}

const char *esp_at_http_get(const char *url)
{
    char command[384];
    int length;

    if (url == NULL)
    {
        return NULL;
    }

    length = snprintf(command, sizeof(command),
                      "AT+HTTPCLIENT=2,1,\"%s\",,,2", url);
    if (length < 0 || (size_t)length >= sizeof(command))
    {
        return NULL;
    }

    if (!esp_at_write_command(command, 15000U) ||
        strstr(response_buffer, "+HTTPCLIENT:") == NULL)
    {
        return NULL;
    }

    return response_buffer;
}
