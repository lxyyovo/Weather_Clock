#ifndef DRIVER_CONSOLE_H
#define DRIVER_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>

typedef void (*console_received_func_t)(uint8_t data);

void console_init(void);
void console_log(const char *format, ...);
bool console_write(const char *text);
void console_received_register(console_received_func_t function);

#endif /* DRIVER_CONSOLE_H */
