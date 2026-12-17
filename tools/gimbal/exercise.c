/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "motion.h"
#include "uart.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    rv_uart_t port;
    int16_t pan, pitch;
    unsigned queries, sent, done, stale;
    uint8_t next_id;
} exercise_t;

static volatile sig_atomic_t interrupted;

static void interrupt(int signal_number) {
    (void)signal_number;
    interrupted = 1;
}

static uint64_t now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Allow fragmented replies and unrelated late acknowledgements without
 * extending the deadline. An EA RUNNING alone never completes an action. */
static bool await_reply(exercise_t *test, const eb521_plan_t *plan) {
    eb521_parser_t parser = {0};
    uint64_t deadline = now_ms() + (plan ? plan->duration_ms + 1000 : 250);
    uint64_t now;
    while (!interrupted && (now = now_ms()) < deadline) {
        uint8_t bytes[EB521_FRAME_MAX];
        int left = (int)(deadline - now);
        int count = rv_uart_receive(&test->port, bytes, sizeof(bytes), left > 100 ? 100 : left);
        if (count < 0) {
            fprintf(stderr, "UART read failed\n");
            return false;
        }
        for (int i = 0; i < count; ++i) {
            eb521_reply_t reply;
            if (!eb521_feed(&parser, bytes[i], &reply))
                continue;
            if (reply.command == EB521_RUN_REPLY &&
                (reply.state == EB521_REJECTED || reply.state == EB521_FAULT)) {
                fprintf(stderr, "RUN error id=%u state=%u reason=%u\n", reply.id, reply.state,
                        reply.reason);
                return false;
            }
            if (plan ? !eb521_matches(plan, &reply) : reply.command != EB521_POS_REPLY) {
                ++test->stale;
                continue;
            }
            if (plan && reply.state != EB521_DONE)
                continue;
            test->pan = reply.pan;
            test->pitch = reply.pitch;
            return true;
        }
    }
    fprintf(stderr, "%s: %s\n", plan ? "RUN" : "GET_POS",
            interrupted ? "interrupted" : "reply timeout");
    return false;
}

static bool run(exercise_t *test, eb521_motion_t kind, const char *name) {
    uint8_t bytes[EB521_FRAME_MAX];
    eb521_plan_t plan;
    if (++test->next_id == 0)
        ++test->next_id;
    size_t length = eb521_motion(bytes, kind, test->next_id, test->pan, test->pitch, &plan);
    if (interrupted || !length || rv_uart_send(&test->port, bytes, length) < 0) {
        fprintf(stderr, "%s: RUN not sent\n", name);
        return false;
    }
    ++test->sent;
    printf("%s id=%u steps=%u duration=%ums\n", name, plan.id, plan.steps, plan.duration_ms);
    if (!await_reply(test, &plan))
        return false;
    ++test->done;
    return true;
}

static bool center(exercise_t *test) {
    uint8_t bytes[EB521_FRAME_MAX];
    size_t length = eb521_get_pos(bytes);
    if (interrupted || rv_uart_send(&test->port, bytes, length) < 0)
        return false;
    ++test->queries;
    if (!await_reply(test, NULL))
        return false;
    printf("GET_POS pan=%d pitch=%d (0.1 degrees)\n", test->pan, test->pitch);
    return (!test->pan && !test->pitch) || run(test, EB521_HOME, "home");
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        eb521_motion_t kind;
    } scenes[] = {{"happy", EB521_HAPPY},
                  {"sad", EB521_SAD},
                  {"angry", EB521_ANGRY},
                  {"surprised", EB521_SURPRISED}};
    const size_t count = sizeof(scenes) / sizeof(scenes[0]);
    const char *choice = argc == 3 ? argv[2] : "";
    const bool all = !strcmp(choice, "all"), limits = !strcmp(choice, "--limits");
    size_t selected = 0;
    while (selected < count && strcmp(scenes[selected].name, choice))
        ++selected;
    if ((!all && !limits && selected == count) || strncmp(argv[1], "/dev/", 5)) {
        fprintf(stderr, "Usage: mybot-gimbal-exercise /dev/ttyS<N> "
                        "{happy|sad|angry|surprised|all|--limits}\n");
        return 2;
    }
    const struct sigaction action = {.sa_handler = interrupt};
    if (sigaction(SIGINT, &action, NULL) || sigaction(SIGTERM, &action, NULL))
        return 1;
    exercise_t test = {.next_id = (uint8_t)now_ms()};
    srand((unsigned)now_ms());
    if (rv_uart_open(&test.port, argv[1]) < 0) {
        perror("UART");
        return 1;
    }
    bool ok = center(&test);
    if (ok && limits)
        ok = run(&test, EB521_LIMIT, "limits") && center(&test);
    if (ok && all) {
        ok = run(&test, EB521_OPENING, "opening") && run(&test, EB521_LISTENING, "listening") &&
             run(&test, EB521_THINKING, "thinking") && run(&test, EB521_SPEAKING, "speaking") &&
             run(&test, EB521_NEUTRAL, "neutral") && center(&test);
    }
    for (size_t i = 0; ok && i < count; ++i)
        if (all || i == selected)
            ok = run(&test, scenes[i].kind, scenes[i].name) && center(&test);
    rv_uart_close(&test.port);
    printf("queries=%u runs=%u done=%u stale=%u failed=%u\n", test.queries, test.sent, test.done,
           test.stale, ok ? 0U : 1U);
    return ok ? 0 : 1;
}
