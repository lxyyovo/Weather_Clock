#include <stddef.h>

#include "app_config.h"
#include "wifi.h"

bool wifi_prepare(void)
{
    return esp_at_init() &&
           esp_at_wifi_init() &&
           esp_at_sntp_init();
}

bool wifi_connect(esp_wifi_info_t *info)
{
    esp_wifi_info_t current = {0};

    if (info == NULL)
    {
        return false;
    }

    if (esp_at_get_wifi_info(&current) && current.connected)
    {
        *info = current;
        return true;
    }

    if (!esp_at_connect_wifi(APP_WIFI_SSID, APP_WIFI_PASSWORD, NULL))
    {
        return false;
    }

    if (!esp_at_get_wifi_info(&current) || !current.connected)
    {
        return false;
    }

    *info = current;
    return true;
}

bool wifi_get_info(esp_wifi_info_t *info)
{
    return info != NULL && esp_at_get_wifi_info(info);
}
