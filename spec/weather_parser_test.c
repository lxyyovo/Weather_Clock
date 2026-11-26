#include <stdio.h>
#include <string.h>

#include "weather.h"

static int failures;

static void expect_true(const char *name, int condition)
{
    if (!condition)
    {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

int main(void)
{
    static const char valid_response[] =
        "+HTTPCLIENT:200,{\"results\":[{\"location\":{\"name\":\"Shaoguan\","
        "\"path\":\"Shaoguan,Guangdong,China\"},\"now\":{\"text\":\"Sunny\","
        "\"code\":\"0\",\"temperature\":\"27\"}}]}\r\nOK\r\n";
    static const char spaced_response[] =
        "{ \"results\" : [ { \"location\" : { \"name\" : \"Shaoguan\","
        " \"path\" : \"Shaoguan,China\" }, \"now\" : { \"text\" : \"Cloudy\","
        " \"code\" : \"4\", \"temperature\" : \"18.5\" } } ] }";
    static const char missing_temperature[] =
        "{\"results\":[{\"location\":{\"name\":\"A\",\"path\":\"B\"},"
        "\"now\":{\"text\":\"Sunny\",\"code\":\"0\"}}]}";
    static const char invalid_temperature[] =
        "{\"results\":[{\"location\":{\"name\":\"A\",\"path\":\"B\"},"
        "\"now\":{\"text\":\"Sunny\",\"code\":\"0\","
        "\"temperature\":\"unknown\"}}]}";
    static const char non_finite_temperature[] =
        "{\"results\":[{\"location\":{\"name\":\"A\",\"path\":\"B\"},"
        "\"now\":{\"text\":\"Sunny\",\"code\":\"0\","
        "\"temperature\":\"nan\"}}]}";
    static const char out_of_range_temperature[] =
        "{\"results\":[{\"location\":{\"name\":\"A\",\"path\":\"B\"},"
        "\"now\":{\"text\":\"Sunny\",\"code\":\"0\","
        "\"temperature\":\"101\"}}]}";
    static const char invalid_weather_code[] =
        "{\"results\":[{\"location\":{\"name\":\"A\",\"path\":\"B\"},"
        "\"now\":{\"text\":\"Sunny\",\"code\":\"100\","
        "\"temperature\":\"20\"}}]}";
    weather_info_t weather = {0};
    weather_info_t previous;

    expect_true("valid response", parse_seniverse_response(valid_response, &weather));
    expect_true("city parsed", strcmp(weather.city, "Shaoguan") == 0);
    expect_true("weather code parsed", weather.weather_code == 0);
    expect_true("temperature parsed", weather.temperature == 27.0f);

    memset(&weather, 0, sizeof(weather));
    expect_true("whitespace accepted", parse_seniverse_response(spaced_response, &weather));
    expect_true("decimal temperature parsed", weather.temperature == 18.5f);

    previous = weather;
    expect_true("missing field rejected",
                !parse_seniverse_response(missing_temperature, &weather));
    expect_true("failed parse leaves output unchanged",
                memcmp(&weather, &previous, sizeof(weather)) == 0);
    expect_true("invalid number rejected",
                !parse_seniverse_response(invalid_temperature, &weather));
    expect_true("non-finite number rejected",
                !parse_seniverse_response(non_finite_temperature, &weather));
    expect_true("out-of-range temperature rejected",
                !parse_seniverse_response(out_of_range_temperature, &weather));
    expect_true("out-of-range weather code rejected",
                !parse_seniverse_response(invalid_weather_code, &weather));
    expect_true("null input rejected", !parse_seniverse_response(NULL, &weather));
    expect_true("null output rejected", !parse_seniverse_response(valid_response, NULL));

    if (failures == 0)
    {
        printf("weather parser tests passed\n");
    }

    return failures == 0 ? 0 : 1;
}
