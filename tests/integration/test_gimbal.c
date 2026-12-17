/* SPDX-License-Identifier: Apache-2.0 */
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include "mybot_platform/gimbal.h"
#include "check.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Act as the board on the PTY master. Use only the product API on the slave. */
static int master;
static uint8_t frame[200];

static int64_t now_ms(void) {
    struct timespec ts;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &ts));
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint16_t crc(const uint8_t *data, size_t size) {
    uint16_t value = 0xffff;
    for (size_t i = 0; i < size; ++i) {
        value ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            value = (value & 1) ? (value >> 1) ^ 0xa001 : value >> 1;
    }
    return value;
}

static void reply(uint8_t *data, size_t size) {
    uint16_t value = crc(data, size - 2);
    data[size - 2] = (uint8_t)value;
    data[size - 1] = (uint8_t)(value >> 8);
    CHECK(write(master, data, size) == (ssize_t)size);
}

static void position(int16_t pan) {
    uint8_t response[9] = {3, 0xeb, 4, (uint8_t)pan, (uint8_t)((uint16_t)pan >> 8)};
    reply(response, sizeof(response));
}

static void feedback(uint8_t id, uint8_t state, uint8_t step, int16_t pan) {
    uint8_t response[14] = {3, 0xea, 9, id,           state,
                            0, step, 1, (uint8_t)pan, (uint8_t)((uint16_t)pan >> 8)};
    reply(response, sizeof(response));
}

static bool readable(int64_t deadline) {
    struct pollfd port = {.fd = master, .events = POLLIN};
    for (;;) {
        int64_t remaining = deadline - now_ms();
        int count = poll(&port, 1, remaining > 0 ? (int)remaining : 0);
        if (count < 0 && errno == EINTR)
            continue;
        CHECK(count >= 0);
        if (count)
            CHECK(port.revents & POLLIN);
        return count != 0;
    }
}

static unsigned command(int64_t deadline) {
    size_t size = 3;
    for (size_t i = 0; i < size; ++i) {
        CHECK(readable(deadline));
        CHECK(read(master, &frame[i], 1) == 1);
        if (i == 2) {
            CHECK(frame[0] == 3);
            size = frame[1] == 0x66 ? 7 : 5U + frame[2];
            CHECK(size <= sizeof(frame));
        }
    }
    CHECK(crc(frame, size) == 0);
    return frame[1];
}

static uint8_t expect_run(unsigned steps, int pan, int pitch) {
    CHECK(command(now_ms() + 1500) == 0x6a);
    CHECK(frame[2] >= 12 && frame[3] != 0 && frame[4] == 1 && frame[5] == steps);
    CHECK(frame[6] == 3);
    CHECK((int16_t)(frame[7] | (frame[8] << 8)) == pan);
    CHECK((int16_t)(frame[9] | (frame[10] << 8)) == pitch);
    return frame[3];
}

static void check_listening(void) {
    const int64_t started = now_ms();
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_LISTENING);
    /* Keep the board online while listening. Repeated notifications must
     * preserve the first 3.5 s deadline instead of postponing a nod. */
    while (readable(started + 1500)) {
        CHECK(command(started + 1600) == 0x6b);
        position(0);
    }
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_LISTENING);
    while (command(started + 4500) == 0x6b)
        position(0);
    CHECK(now_ms() - started >= 3400);
    CHECK(frame[1] == 0x6a && frame[2] == 19 && frame[5] == 2);
    CHECK(frame[6] == 3 && !frame[7] && !frame[8] && frame[9] == 30 && !frame[10]);
    feedback(frame[3], 2, 2, 0);
}

static void wait_status(bool motion, bool charge, bool ready) {
    const int64_t deadline = now_ms() + 1500;
    const struct timespec delay = {.tv_nsec = 5000000};
    for (;;) {
        rv1126b_gimbal_status_t s = rv1126b_gimbal_status();
        CHECK(!s.save_failed);
        if (s.available && !s.pending && s.motion_enabled == motion && s.charge_enabled == charge &&
            (!ready || s.ready))
            return;
        CHECK(now_ms() < deadline);
        nanosleep(&delay, NULL);
    }
}

static void start(const char *directory) {
    master = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(master >= 0 && !grantpt(master) && !unlockpt(master));
    const char *path = ptsname(master);
    CHECK(path && rv1126b_gimbal_start(path, directory) == 0);
}

static void check_dialogue(void) {
    CHECK(command(now_ms() + 1500) == 0x6b && frame[2] == 0);
    position(0);
    wait_status(true, false, true);
    CHECK(!readable(now_ms() + 100));

    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_NEUTRAL);
    uint8_t opening = expect_run(2, 35, 0);
    feedback(opening, 2, 2, 0);
    check_listening();
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_THINKING);
    uint8_t thinking = expect_run(1, 120, 0);
    CHECK(thinking != opening);
    feedback(thinking, 0, 1, 0);
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_SPEAKING);
    uint8_t speaking = expect_run(7, 60, 0);
    CHECK(speaking != thinking);
    feedback(speaking, 0, 1, 0);
    feedback(thinking, 2, 1, 120);

    /* A late DONE and repeated phase notification must not restart a RUN.
     * A speaking batch exceeds the old power heartbeat loss threshold. */
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_SPEAKING);
    CHECK(!readable(now_ms() + 3550));
    CHECK(rv1126b_gimbal_status().ready);
    feedback(speaking, 2, 7, 60);
    uint8_t continuation = expect_run(7, -60, 0);
    CHECK(continuation != speaking);
    rv1126b_gimbal_dialogue(false, RV1126B_GIMBAL_NEUTRAL);
    CHECK(command(now_ms() + 1500) == 0x6b);
    position(40);
    uint8_t home = expect_run(1, 0, 0);
    CHECK(frame[11] == 0xc2 && frame[12] == 1);
    feedback(continuation, 2, 7, -60);
    CHECK(!readable(now_ms() + 100));
    CHECK(!rv1126b_gimbal_status().ready);
    feedback(home, 2, 1, 0);
    wait_status(true, false, true);
}

static void expect_charge(bool enabled, unsigned timeout_ms) {
    const int64_t deadline = now_ms() + timeout_ms;
    while (command(deadline) == 0x6b)
        position(0);
    CHECK(frame[1] == 0x66 && frame[2] == 0 && frame[3] == 1 && frame[4] == enabled);
    uint8_t accepted[7] = {3, 0xe6, 0, 1, 0};
    reply(accepted, sizeof(accepted));
}

static void check_preferences(const char *directory) {
    CHECK(!rv1126b_gimbal_configure(true, true));
    expect_charge(true, 1500);
    int64_t first = now_ms();
    expect_charge(true, 2900);
    CHECK(now_ms() - first >= 1900);
    CHECK(!rv1126b_gimbal_configure(true, false));
    expect_charge(false, 1500);
    wait_status(true, false, true);
    CHECK(!rv1126b_gimbal_configure(false, false));
    CHECK(command(now_ms() + 1500) == 0x6b);
    position(0);
    wait_status(false, false, false);
    rv1126b_gimbal_stop();
    CHECK(!close(master));

    start(directory);
    wait_status(false, false, false);
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_THINKING);
    CHECK(!readable(now_ms() + 150));
    rv1126b_gimbal_stop();
    CHECK(!close(master));
}

static void check_rejection(void) {
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_THINKING);
    uint8_t id = expect_run(1, 120, 0);
    uint8_t rejected[14] = {3, 0xea, 9, id, 1, 2};
    reply(rejected, sizeof rejected);
    CHECK(command(now_ms() + 1800) == 0x6b);
    position(0);
    /* The old RUN can no longer leave center after its deadline. */
    while (readable(now_ms() + 250)) {
        CHECK(command(now_ms() + 500) == 0x6b);
        position(0);
    }
    wait_status(true, false, true);
    rv1126b_gimbal_dialogue(true, RV1126B_GIMBAL_THINKING);
    CHECK(!readable(now_ms() + 150));
    rv1126b_gimbal_dialogue(false, RV1126B_GIMBAL_NEUTRAL);
    CHECK(command(now_ms() + 1000) == 0x6b);
    position(0);
    wait_status(true, false, true);
}

int main(void) {
    char directory[] = "/tmp/mybot-gimbal-XXXXXX";
    CHECK(mkdtemp(directory));
    start(directory);
    check_dialogue();
    check_rejection();
    check_preferences(directory);
    char path[128];
    CHECK(snprintf(path, sizeof(path), "%s/gimbal.settings", directory) > 0);
    CHECK(!unlink(path) && !rmdir(directory));
    puts("EB521 PTY dialogue, takeover, homing, power and settings passed");
    return 0;
}
