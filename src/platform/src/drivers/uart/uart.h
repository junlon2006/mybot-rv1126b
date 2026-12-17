/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RV1126B_UART_H
#define RV1126B_UART_H

#include <stddef.h>
#include <stdint.h>
#include <termios.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int fd;
    struct termios saved;
} rv_uart_t;

int rv_uart_open(rv_uart_t *port, const char *path);

int rv_uart_send(rv_uart_t *port, const uint8_t *bytes, size_t size);

int rv_uart_receive(rv_uart_t *port, uint8_t *bytes, size_t size, int timeout_ms);

void rv_uart_close(rv_uart_t *port);

#ifdef __cplusplus
}
#endif

#endif
