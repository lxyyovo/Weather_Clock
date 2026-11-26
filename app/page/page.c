#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "app_config.h"
#include "fonts.h"
#include "page.h"
#include "st7789.h"
#include "ui.h"

#define COLOR_TIME_BACKGROUND       0xFFDFU
#define COLOR_INDOOR_BACKGROUND     0x8EDDU
#define COLOR_OUTDOOR_BACKGROUND    0xFC29U
#define COLOR_SECONDARY_TEXT        0x8C71U

static void fill_area(uint16_t x1, uint16_t y1,
                      uint16_t x2, uint16_t y2,
                      uint16_t color)
{
    ui_fill_color(x1, y1,
                  (uint16_t)(x2 - x1 + 1U),
                  (uint16_t)(y2 - y1 + 1U),
                  color);
}

static const char *weekday_text(uint8_t weekday)
{
    static const char *const weekdays[] =
    {
        "X", "一", "二", "三", "四", "五", "六", "天"
    };

    return weekday <= 7U ? weekdays[weekday] : weekdays[0];
}

static const unsigned char *weather_icon(int code)
{
    if (code == 0 || code == 2 || code == 38)
    {
        return gImage_icon_qing;
    }
    if (code == 1 || code == 3)
    {
        return gImage_icon_yueliang;
    }
    if (code == 4 || code == 9)
    {
        return gImage_icon_yintian;
    }
    if (code >= 5 && code <= 8)
    {
        return gImage_icon_duoyun;
    }
    if (code == 11 || code == 12)
    {
        return gImage_icon_leizhenyu;
    }
    if (code >= 10 && code <= 19)
    {
        return gImage_icon_zhongyu;
    }
    if (code >= 20 && code <= 25)
    {
        return gImage_icon_zhongxue;
    }

    return gImage_icon_na;
}

void main_page_redraw_wifi_ssid(const char *ssid)
{
    char text[21];

    if (ssid == NULL)
    {
        return;
    }

    (void)snprintf(text, sizeof(text), "%20.20s", ssid);
    ui_write_string(50U, 23U, text,
                    COLOR_SECONDARY_TEXT, COLOR_TIME_BACKGROUND, &font_16);
}

void main_page_redraw_time(const rtc_date_time_t *time)
{
    char text[6];

    if (time == NULL)
    {
        return;
    }

    (void)snprintf(text, sizeof(text), "%02u%c%02u",
                   time->hour, (time->second & 1U) == 0U ? ':' : ' ', time->minute);
    ui_write_string(29U, 42U, text, BLACK, COLOR_TIME_BACKGROUND, &font_76);
}

void main_page_redraw_time_colon(bool visible)
{
    ui_write_string((uint16_t)(29U + 2U * font_76.ascii_w), 42U, ":",
                    visible ? BLACK : COLOR_TIME_BACKGROUND,
                    COLOR_TIME_BACKGROUND, &font_76);
}

void main_page_redraw_date(const rtc_date_time_t *date)
{
    char text[24];

    if (date == NULL)
    {
        return;
    }

    (void)snprintf(text, sizeof(text), "%04u/%02u/%02u 星期%s",
                   date->year, date->month, date->day,
                   weekday_text(date->weekday));
    ui_write_string(35U, 121U, text,
                    COLOR_SECONDARY_TEXT, COLOR_TIME_BACKGROUND, &font_20);
}

void main_page_redraw_inner_temperature(float temperature)
{
    char text[3] = "--";

    if (temperature > -9.5f && temperature < 99.5f)
    {
        (void)snprintf(text, sizeof(text), "%2.0f", temperature);
    }

    ui_write_string(30U, 192U, text, BLACK, COLOR_INDOOR_BACKGROUND, &font_54_bold);
}

void main_page_redraw_inner_humidity(float humidity)
{
    char text[3] = "--";

    if (humidity >= 0.0f && humidity < 99.5f)
    {
        (void)snprintf(text, sizeof(text), "%2.0f", humidity);
    }

    ui_write_string(25U, 239U, text, BLACK, COLOR_INDOOR_BACKGROUND, &font_64);
}

void main_page_redraw_outdoor_city(const char *city)
{
    char text[9];

    if (city == NULL)
    {
        return;
    }

    (void)snprintf(text, sizeof(text), "%s", city);
    ui_write_string(127U, 170U, text, BLACK, COLOR_OUTDOOR_BACKGROUND,
                    &font_24_semibold);
}

void main_page_redraw_outdoor_temperature(float temperature)
{
    char text[3] = "--";

    if (temperature > -9.5f && temperature < 99.5f)
    {
        (void)snprintf(text, sizeof(text), "%2.0f", temperature);
    }

    ui_write_string(135U, 190U, text, BLACK, COLOR_OUTDOOR_BACKGROUND,
                    &font_54_bold);
}

void main_page_redraw_outdoor_weather_icon(int code)
{
    ui_draw_image(166U, 240U, 54U, 54U,
                  (const uint16_t *)weather_icon(code));
}

void welcome_page(void)
{
    ui_fill_color(0U, 0U, UI_WIDTH, UI_HEIGHT, BLACK);
    ui_draw_image(30U, 10U, 180U, 180U, (const uint16_t *)gImage_hua);
    ui_write_string(40U, 205U, "梅花嵌入式", 0xEC12U, BLACK, &font_32);
    ui_write_string(56U, 237U, "天气时钟", 0x553FU, BLACK, &font_32);
    ui_write_string(40U, 280U, "loading...", WHITE, BLACK, &font_24_bold);
}

void main_page(void)
{
    ui_fill_color(0U, 0U, UI_WIDTH, UI_HEIGHT, BLACK);

    fill_area(15U, 15U, 224U, 154U, COLOR_TIME_BACKGROUND);
    ui_draw_image(23U, 20U, 24U, 24U, (const uint16_t *)gImage_icon_wifi);
    main_page_redraw_wifi_ssid("offline");
    ui_write_string(29U, 42U, "--:--", BLACK, COLOR_TIME_BACKGROUND, &font_76);
    ui_write_string(35U, 121U, "----/--/-- 星期X",
                    COLOR_SECONDARY_TEXT, COLOR_TIME_BACKGROUND, &font_20);

    fill_area(15U, 165U, 114U, 304U, COLOR_INDOOR_BACKGROUND);
    ui_write_string(18U, 170U, "室内环境", BLACK,
                    COLOR_INDOOR_BACKGROUND, &font_24_semibold);
    ui_write_string(86U, 191U, "C", BLACK, COLOR_INDOOR_BACKGROUND, &font_32);
    ui_write_string(91U, 262U, "%", BLACK, COLOR_INDOOR_BACKGROUND, &font_32);
    main_page_redraw_inner_temperature(999.9f);
    main_page_redraw_inner_humidity(999.9f);

    fill_area(125U, 165U, 224U, 304U, COLOR_OUTDOOR_BACKGROUND);
    main_page_redraw_outdoor_city(APP_WEATHER_CITY);
    ui_write_string(192U, 189U, "C", BLACK, COLOR_OUTDOOR_BACKGROUND, &font_32);
    ui_draw_image(136U, 243U, 21U, 51U, (const uint16_t *)gImage_icon_wenduji);
    main_page_redraw_outdoor_temperature(999.9f);
    main_page_redraw_outdoor_weather_icon(-1);
}
