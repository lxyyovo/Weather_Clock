#ifndef APP_PAGE_H
#define APP_PAGE_H

#include <stdbool.h>

#include "rtctime.h"

void welcome_page(void);
void main_page(void);

void main_page_redraw_time(const rtc_date_time_t *time);
void main_page_redraw_time_colon(bool visible);
void main_page_redraw_date(const rtc_date_time_t *date);
void main_page_redraw_wifi_ssid(const char *ssid);
void main_page_redraw_inner_temperature(float temperature);
void main_page_redraw_inner_humidity(float humidity);
void main_page_redraw_outdoor_city(const char *city);
void main_page_redraw_outdoor_temperature(float temperature);
void main_page_redraw_outdoor_weather_icon(int code);

#endif /* APP_PAGE_H */
