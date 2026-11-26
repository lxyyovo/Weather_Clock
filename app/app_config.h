#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "app_secrets.h"

/* WiFi 配置 */
#define APP_WIFI_SSID           "YOUR_WIFI_NAME"
#define APP_WIFI_PASSWORD       "YOUR_WIFI_PASSWORD"

/* 天气服务配置 */
#define APP_WEATHER_CITY        "韶关"
#define APP_WEATHER_URL         \
    "https://api.seniverse.com/v3/weather/now.json?" \
    "key=" APP_WEATHER_API_KEY \
    "&location=Shaoguan&language=en&unit=c"

#endif /* APP_CONFIG_H */
