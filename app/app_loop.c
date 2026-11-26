/**
 * @file app_loop.c
 * @brief 本地采集和网络采集的周期调度。
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "FreeRTOS.h"
#include "cmsis_os.h"
#include "task.h"

#include "aht20.h"
#include "app_config.h"
#include "app_loop.h"
#include "console.h"
#include "esp32.h"
#include "page.h"
#include "rtctime.h"
#include "weather.h"
#include "wifi.h"

#define SECONDS(value)                  ((uint32_t)(value) * 1000U)
#define MINUTES(value)                  (SECONDS(value) * 60U)
#define HOURS(value)                    (MINUTES(value) * 60U)
#define DAYS(value)                     (HOURS(value) * 24U)

#define TIME_UPDATE_INTERVAL_MS         SECONDS(1)
#define SENSOR_UPDATE_INTERVAL_MS       SECONDS(3)
#define SENSOR_RETRY_INTERVAL_MS        SECONDS(30)
#define WIFI_STATUS_INTERVAL_MS         SECONDS(5)
#define WIFI_RECONNECT_INTERVAL_MS      SECONDS(10)
#define NETWORK_RECOVERY_INTERVAL_MS    SECONDS(2)
#define WEATHER_UPDATE_INTERVAL_MS      MINUTES(1)
#define WEATHER_RETRY_INTERVAL_MS       SECONDS(15)
#define TIME_SYNC_INTERVAL_MS           DAYS(1)
#define TIME_SYNC_RETRY_INTERVAL_MS     SECONDS(10)

#define WIFI_STATUS_FAILURE_LIMIT       3U
#define WIFI_CONNECT_FAILURE_LIMIT      3U
#define SENSOR_FAILURE_LIMIT            3U

typedef enum
{
    NETWORK_EVENT_WIFI,
    NETWORK_EVENT_TIME,
    NETWORK_EVENT_WEATHER,
} network_event_type_t;

typedef struct
{
    network_event_type_t type;
    union
    {
        struct
        {
            char ssid[33];
            bool connected;
        } wifi;
        esp_date_time_t time;
        struct
        {
            float temperature;
            int code;
        } weather;
    } data;
} network_event_t;

static osMessageQueueId_t network_event_queue;

static TickType_t next_time_update;
static TickType_t next_sensor_update;
static TickType_t next_wifi_status;
static TickType_t next_wifi_reconnect;
static TickType_t next_weather_update;
static TickType_t next_time_sync;

static bool sensor_ready;
static uint8_t sensor_failures;
static bool network_ready;
static bool wifi_connected;
static uint8_t wifi_status_failures;
static uint8_t wifi_connect_failures;

static TickType_t milliseconds_to_ticks(uint32_t milliseconds)
{
    return (TickType_t)(((uint64_t)milliseconds * configTICK_RATE_HZ) / 1000U);
}

static bool is_due(TickType_t *next, uint32_t interval_ms)
{
    TickType_t now = xTaskGetTickCount();

    if ((int32_t)(now - *next) < 0)
    {
        return false;
    }

    *next = now + milliseconds_to_ticks(interval_ms);
    return true;
}

static void schedule_after(TickType_t *next, uint32_t delay_ms)
{
    *next = xTaskGetTickCount() + milliseconds_to_ticks(delay_ms);
}

static void post_network_event(const network_event_t *event)
{
    if (network_event_queue != NULL)
    {
        (void)osMessageQueuePut(network_event_queue, event, 0U, 0U);
    }
}

static void post_wifi_status(const esp_wifi_info_t *info, bool connected)
{
    network_event_t event;

    memset(&event, 0, sizeof(event));
    event.type = NETWORK_EVENT_WIFI;
    event.data.wifi.connected = connected;
    if (connected && info != NULL)
    {
        strncpy(event.data.wifi.ssid, info->ssid, sizeof(event.data.wifi.ssid) - 1U);
        event.data.wifi.ssid[sizeof(event.data.wifi.ssid) - 1U] = '\0';
    }

    post_network_event(&event);
}

static void set_wifi_connected(const esp_wifi_info_t *info)
{
    wifi_connected = true;
    wifi_status_failures = 0U;
    next_time_sync = xTaskGetTickCount();
    next_weather_update = xTaskGetTickCount();
    schedule_after(&next_wifi_status, WIFI_STATUS_INTERVAL_MS);
    post_wifi_status(info, true);
}

static void set_wifi_disconnected(void)
{
    if (wifi_connected)
    {
        wifi_connected = false;
        post_wifi_status(NULL, false);
    }
}

static void recover_network_module(void)
{
    if (!is_due(&next_wifi_reconnect, WIFI_RECONNECT_INTERVAL_MS))
    {
        return;
    }

    console_log("[NET] initializing ESP32\n");
    if (!wifi_prepare())
    {
        console_log("[NET] ESP32 initialization failed, retrying\n");
        schedule_after(&next_wifi_reconnect, WIFI_RECONNECT_INTERVAL_MS);
        return;
    }

    network_ready = true;
    wifi_status_failures = 0U;
    wifi_connect_failures = 0U;
    next_wifi_reconnect = xTaskGetTickCount();
    console_log("[NET] ESP32 ready\n");
}

static void reconnect_wifi(void)
{
    esp_wifi_info_t info = {0};

    if (!is_due(&next_wifi_reconnect, WIFI_RECONNECT_INTERVAL_MS))
    {
        return;
    }

    console_log("[WIFI] connecting to %s\n", APP_WIFI_SSID);
    if (!wifi_connect(&info))
    {
        wifi_connect_failures++;
        console_log("[WIFI] connection failed (%u/%u)\n",
                    wifi_connect_failures, WIFI_CONNECT_FAILURE_LIMIT);

        if (wifi_connect_failures >= WIFI_CONNECT_FAILURE_LIMIT)
        {
            console_log("[NET] restarting ESP32 communication\n");
            wifi_connect_failures = 0U;
            network_ready = false;
            schedule_after(&next_wifi_reconnect, NETWORK_RECOVERY_INTERVAL_MS);
        }
        else
        {
            schedule_after(&next_wifi_reconnect, WIFI_RECONNECT_INTERVAL_MS);
        }
        return;
    }

    wifi_connect_failures = 0U;
    console_log("[WIFI] connected, channel %d, RSSI %d\n", info.channel, info.rssi);
    set_wifi_connected(&info);
}

static bool update_wifi_status(void)
{
    esp_wifi_info_t info = {0};

    if (!is_due(&next_wifi_status, WIFI_STATUS_INTERVAL_MS))
    {
        return true;
    }

    if (!wifi_get_info(&info))
    {
        wifi_status_failures++;
        console_log("[WIFI] status query failed (%u/%u)\n",
                    wifi_status_failures, WIFI_STATUS_FAILURE_LIMIT);

        if (wifi_status_failures >= WIFI_STATUS_FAILURE_LIMIT)
        {
            console_log("[NET] restarting ESP32 communication\n");
            wifi_status_failures = 0U;
            network_ready = false;
            set_wifi_disconnected();
            schedule_after(&next_wifi_reconnect, NETWORK_RECOVERY_INTERVAL_MS);
            return false;
        }

        return true;
    }

    wifi_status_failures = 0U;
    if (!info.connected)
    {
        console_log("[WIFI] connection lost\n");
        set_wifi_disconnected();
        next_wifi_reconnect = xTaskGetTickCount();
        return false;
    }

    return true;
}

static void synchronize_time(void)
{
    esp_date_time_t date = {0};
    network_event_t event;

    if (!is_due(&next_time_sync, TIME_SYNC_INTERVAL_MS))
    {
        return;
    }

    if (!esp_at_sntp_get_time(&date) || date.year < 2000U ||
        date.month < 1U || date.month > 12U ||
        date.day < 1U || date.day > 31U ||
        date.hour > 23U || date.minute > 59U || date.second > 59U ||
        date.weekday < 1U || date.weekday > 7U)
    {
        console_log("[SNTP] time is not ready\n");
        schedule_after(&next_time_sync, TIME_SYNC_RETRY_INTERVAL_MS);
        return;
    }

    console_log("[SNTP] %04u-%02u-%02u %02u:%02u:%02u\n",
                date.year, date.month, date.day,
                date.hour, date.minute, date.second);

    memset(&event, 0, sizeof(event));
    event.type = NETWORK_EVENT_TIME;
    event.data.time = date;
    post_network_event(&event);
}

static void update_weather(void)
{
    weather_info_t weather = {0};
    network_event_t event;
    const char *response;

    if (!is_due(&next_weather_update, WEATHER_UPDATE_INTERVAL_MS))
    {
        return;
    }

    response = esp_at_http_get(APP_WEATHER_URL);
    if (response == NULL)
    {
        console_log("[WEATHER] request failed\n");
        schedule_after(&next_weather_update, WEATHER_RETRY_INTERVAL_MS);
        return;
    }

    if (!parse_seniverse_response(response, &weather))
    {
        console_log("[WEATHER] invalid response\n");
        schedule_after(&next_weather_update, WEATHER_RETRY_INTERVAL_MS);
        return;
    }

    console_log("[WEATHER] %s, %s, %.1f C\n",
                weather.city, weather.weather, weather.temperature);

    memset(&event, 0, sizeof(event));
    event.type = NETWORK_EVENT_WEATHER;
    event.data.weather.temperature = weather.temperature;
    event.data.weather.code = weather.weather_code;
    post_network_event(&event);
}

static void update_time_display(void)
{
    static rtc_date_time_t previous = {0};
    static bool previous_valid;
    rtc_date_time_t current = {0};

    if (!is_due(&next_time_update, TIME_UPDATE_INTERVAL_MS))
    {
        return;
    }

    rtc_get_time(&current);

    if (!previous_valid || current.hour != previous.hour || current.minute != previous.minute)
    {
        main_page_redraw_time(&current);
    }
    else if ((current.second & 1U) != (previous.second & 1U))
    {
        main_page_redraw_time_colon((current.second & 1U) == 0U);
    }

    if (!previous_valid || current.year != previous.year || current.month != previous.month ||
        current.day != previous.day || current.weekday != previous.weekday)
    {
        main_page_redraw_date(&current);
    }

    previous = current;
    previous_valid = true;
}

static void record_sensor_failure(const char *message)
{
    sensor_failures++;
    console_log("[AHT20] %s\n", message);

    if (sensor_failures >= SENSOR_FAILURE_LIMIT)
    {
        sensor_ready = false;
        sensor_failures = 0U;
    }

    schedule_after(&next_sensor_update, SENSOR_RETRY_INTERVAL_MS);
}

static void update_indoor_environment(void)
{
    static float previous_temperature;
    static float previous_humidity;
    static bool previous_valid;
    float temperature;
    float humidity;

    if (!is_due(&next_sensor_update, SENSOR_UPDATE_INTERVAL_MS))
    {
        return;
    }

    if (!sensor_ready)
    {
        if (!aht20_init())
        {
            console_log("[AHT20] initialization failed, retrying\n");
            schedule_after(&next_sensor_update, SENSOR_RETRY_INTERVAL_MS);
            return;
        }

        sensor_ready = true;
        sensor_failures = 0U;
        console_log("[AHT20] ready\n");
    }

    if (!aht20_start_measurement())
    {
        record_sensor_failure("measurement start failed");
        return;
    }

    if (!aht20_wait_for_measurement())
    {
        record_sensor_failure("measurement timeout");
        return;
    }

    if (!aht20_read_measurement(&temperature, &humidity))
    {
        record_sensor_failure("measurement CRC or read failed");
        return;
    }

    sensor_failures = 0U;
    if (!previous_valid || temperature != previous_temperature || humidity != previous_humidity)
    {
        console_log("[AHT20] %.1f C, %.1f %%\n", temperature, humidity);
        main_page_redraw_inner_temperature(temperature);
        main_page_redraw_inner_humidity(humidity);
        previous_temperature = temperature;
        previous_humidity = humidity;
        previous_valid = true;
    }
}

static void process_network_events(void)
{
    network_event_t event;

    while (osMessageQueueGet(network_event_queue, &event, NULL, 0U) == osOK)
    {
        switch (event.type)
        {
        case NETWORK_EVENT_WIFI:
            main_page_redraw_wifi_ssid(event.data.wifi.connected
                                           ? event.data.wifi.ssid
                                           : "offline");
            break;

        case NETWORK_EVENT_TIME:
        {
            rtc_date_time_t date = {
                .year = event.data.time.year,
                .month = event.data.time.month,
                .day = event.data.time.day,
                .hour = event.data.time.hour,
                .minute = event.data.time.minute,
                .second = event.data.time.second,
                .weekday = event.data.time.weekday,
            };
            rtc_set_time(&date);
            break;
        }

        case NETWORK_EVENT_WEATHER:
            main_page_redraw_outdoor_temperature(event.data.weather.temperature);
            main_page_redraw_outdoor_weather_icon(event.data.weather.code);
            break;

        default:
            break;
        }
    }
}

void app_loop_init(void)
{
    TickType_t now = xTaskGetTickCount();

    network_event_queue = osMessageQueueNew(8U, sizeof(network_event_t), NULL);
    configASSERT(network_event_queue != NULL);

    next_time_update = now;
    next_sensor_update = now;
    next_wifi_status = now;
    next_wifi_reconnect = now;
    next_weather_update = now;
    next_time_sync = now;
}

void app_loop_run_local(void)
{
    process_network_events();
    update_time_display();
    update_indoor_environment();
}

void app_loop_run_network(void)
{
    if (!network_ready)
    {
        recover_network_module();
        return;
    }

    if (!wifi_connected)
    {
        reconnect_wifi();
        return;
    }

    if (!update_wifi_status())
    {
        return;
    }

    synchronize_time();
    update_weather();
}
