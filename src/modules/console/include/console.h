#ifndef MODULES_CONSOLE_H
#define MODULES_CONSOLE_H

#include <stdint.h>

int console_open(void);
int console_write(const char *data, uint32_t size);
int console_puts(const char *text);
/* %s %c %d %u %lu %x %% only. No width, precision, or float. */
int console_print(const char *fmt, ...);

#endif
