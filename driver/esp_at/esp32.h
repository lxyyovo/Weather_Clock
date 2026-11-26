#ifndef DRIVER_ESP32_H
#define DRIVER_ESP32_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    char ssid[64];
    char bssid[18];
    int channel;
    int rssi;
    bool connected;
} esp_wifi_info_t;

typedef struct
{
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t weekday;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
} esp_date_time_t;

bool esp_at_init(void);
void esp_at_rx_restart(void);
void esp_at_rx_isr(void);

bool esp_at_write_command(const char *command, uint32_t timeout_ms);
const char *esp_at_get_response(void);

bool esp_at_wifi_init(void);
bool esp_at_connect_wifi(const char *ssid, const char *password, const char *mac);
bool esp_at_get_wifi_info(esp_wifi_info_t *info);

bool esp_at_sntp_init(void);
bool esp_at_sntp_get_time(esp_date_time_t *date);
const char *esp_at_http_get(const char *url);

#endif /* DRIVER_ESP32_H */
