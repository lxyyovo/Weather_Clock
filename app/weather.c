#include <stdlib.h>
#include <string.h>

#include "weather.h"

typedef struct
{
    const char *begin;
    const char *end;
} json_range_t;

static const char *skip_spaces(const char *cursor, const char *end)
{
    while (cursor < end &&
           (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n'))
    {
        cursor++;
    }

    return cursor;
}

static const char *find_text(json_range_t range, const char *text)
{
    size_t length = strlen(text);

    if (length == 0U || (size_t)(range.end - range.begin) < length)
    {
        return NULL;
    }

    for (const char *cursor = range.begin; cursor + length <= range.end; cursor++)
    {
        if (memcmp(cursor, text, length) == 0)
        {
            return cursor;
        }
    }

    return NULL;
}

static bool find_value(json_range_t range, const char *key, const char **value)
{
    const char *cursor = find_text(range, key);

    if (cursor == NULL)
    {
        return false;
    }

    cursor += strlen(key);
    cursor = skip_spaces(cursor, range.end);
    if (cursor >= range.end || *cursor != ':')
    {
        return false;
    }

    cursor = skip_spaces(cursor + 1, range.end);
    if (cursor >= range.end)
    {
        return false;
    }

    *value = cursor;
    return true;
}

static bool find_object(json_range_t range, const char *key, json_range_t *object)
{
    const char *value;
    unsigned int depth = 0U;
    bool in_string = false;
    bool escaped = false;

    if (!find_value(range, key, &value) || *value != '{')
    {
        return false;
    }

    for (const char *cursor = value; cursor < range.end; cursor++)
    {
        char ch = *cursor;

        if (in_string)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (ch == '\\')
            {
                escaped = true;
            }
            else if (ch == '"')
            {
                in_string = false;
            }
            continue;
        }

        if (ch == '"')
        {
            in_string = true;
        }
        else if (ch == '{')
        {
            depth++;
        }
        else if (ch == '}')
        {
            if (--depth == 0U)
            {
                object->begin = value + 1;
                object->end = cursor;
                return true;
            }
        }
    }

    return false;
}

static bool read_string(json_range_t range, const char *key, char *output, size_t size)
{
    const char *value;
    size_t length = 0U;

    if (size == 0U || !find_value(range, key, &value) || *value != '"')
    {
        return false;
    }

    value++;
    while (value < range.end && *value != '"')
    {
        if (*value == '\\' || length + 1U >= size)
        {
            return false;
        }

        output[length++] = *value++;
    }

    if (value >= range.end || *value != '"')
    {
        return false;
    }

    output[length] = '\0';
    return length > 0U;
}

static bool parse_integer(const char *text, int minimum, int maximum, int *value)
{
    const char *cursor = text;
    char *end;
    long parsed;

    if (text == NULL || *text == '\0')
    {
        return false;
    }

    while (*cursor != '\0')
    {
        if (*cursor < '0' || *cursor > '9')
        {
            return false;
        }
        cursor++;
    }

    parsed = strtol(text, &end, 10);

    if (end == text || *end != '\0' || parsed < minimum || parsed > maximum)
    {
        return false;
    }

    *value = (int)parsed;
    return true;
}

static bool parse_temperature(const char *text, float *temperature)
{
    const char *cursor = text;
    bool has_digit = false;
    char *end;
    double parsed;

    if (text == NULL || *text == '\0')
    {
        return false;
    }

    if (*cursor == '+' || *cursor == '-')
    {
        cursor++;
    }

    while (*cursor >= '0' && *cursor <= '9')
    {
        has_digit = true;
        cursor++;
    }

    if (*cursor == '.')
    {
        cursor++;
        while (*cursor >= '0' && *cursor <= '9')
        {
            has_digit = true;
            cursor++;
        }
    }

    if (!has_digit || *cursor != '\0')
    {
        return false;
    }

    parsed = strtod(text, &end);

    if (end == text || *end != '\0' || parsed < -100.0 || parsed > 100.0)
    {
        return false;
    }

    *temperature = (float)parsed;
    return true;
}

bool parse_seniverse_response(const char *response, weather_info_t *info)
{
    json_range_t response_range;
    json_range_t location;
    json_range_t now;
    weather_info_t parsed = {0};
    char code[8];
    char temperature[16];

    if (response == NULL || info == NULL)
    {
        return false;
    }

    response_range.begin = response;
    response_range.end = response + strlen(response);

    if (find_text(response_range, "\"results\"") == NULL ||
        !find_object(response_range, "\"location\"", &location) ||
        !find_object(response_range, "\"now\"", &now))
    {
        return false;
    }

    if (!read_string(location, "\"name\"", parsed.city, sizeof(parsed.city)) ||
        !read_string(location, "\"path\"", parsed.location, sizeof(parsed.location)) ||
        !read_string(now, "\"text\"", parsed.weather, sizeof(parsed.weather)) ||
        !read_string(now, "\"code\"", code, sizeof(code)) ||
        !read_string(now, "\"temperature\"", temperature, sizeof(temperature)) ||
        !parse_integer(code, 0, 99, &parsed.weather_code) ||
        !parse_temperature(temperature, &parsed.temperature))
    {
        return false;
    }

    *info = parsed;
    return true;
}
