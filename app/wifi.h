#ifndef APP_WIFI_H
#define APP_WIFI_H

#include <stdbool.h>

#include "esp32.h"

bool wifi_prepare(void);
bool wifi_connect(esp_wifi_info_t *info);
bool wifi_get_info(esp_wifi_info_t *info);

#endif /* APP_WIFI_H */
