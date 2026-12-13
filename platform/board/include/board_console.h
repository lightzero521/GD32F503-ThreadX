#ifndef BOARD_CONSOLE_H
#define BOARD_CONSOLE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bare UART console — no mutex / formatting. Module console wraps this. */
int board_console_open(void);
int board_console_write(const void *data, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif
