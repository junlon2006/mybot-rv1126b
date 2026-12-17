/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include "uart.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Diagnostic for a known, idle UART. Never request power or movement. */
int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] != '/') {
        fprintf(stderr, "Usage: mybot-gimbal-probe /dev/ttyS<N>\n");
        return 2;
    }
    rv_uart_t port;
    if (rv_uart_open(&port, argv[1]) < 0) {
        perror("UART");
        return 1;
    }
    int result = 1;
    uint8_t bytes[EB521_FRAME_MAX];
    size_t length = eb521_get_pos(bytes);
    if (rv_uart_send(&port, bytes, length) == 0) {
        eb521_parser_t parser = {0};
        eb521_reply_t reply;
        const uint64_t deadline = now_ms() + 250;
        uint64_t now;
        while (result && (now = now_ms()) < deadline) {
            int n = rv_uart_receive(&port, bytes, sizeof(bytes), (int)(deadline - now));
            if (n < 0)
                break;
            for (int i = 0; i < n; ++i) {
                if (eb521_feed(&parser, bytes[i], &reply) && reply.command == EB521_POS_REPLY) {
                    printf("%s: EB521 pan=%d pitch=%d (tenths of a degree)\n", argv[1], reply.pan,
                           reply.pitch);
                    result = 0;
                    break;
                }
            }
        }
    }
    if (result)
        fprintf(stderr, "%s: no valid position reply\n", argv[1]);
    rv_uart_close(&port);
    return result;
}
