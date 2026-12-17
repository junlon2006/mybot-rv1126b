/* SPDX-License-Identifier: Apache-2.0 */
#include "check.h"
#include "motion.h"

#include <string.h>

static void check_frames(void) {
    /* Complete wire captures catch length byte order and CRC coverage errors. */
    const uint8_t query[] = {3, 0x6b, 0, 0xae, 0xf0};
    const uint8_t charge[] = {3, 0x66, 0, 1, 1, 0xbe, 0xd8};
    const uint8_t stop[] = {3, 0x66, 0, 1, 0, 0x7f, 0x18};
    const uint8_t home[] = {3, 0x6a, 12, 1, 1, 1, 3, 0, 0, 0, 0, 0xc2, 1, 0, 0, 0xa8, 0x6a};
    const uint8_t opening[] = {3, 0x6a, 19, 1, 1, 2, 3,   35, 0, 0, 0,    250,
                               0, 0,    0,  1, 0, 0, 250, 0,  0, 0, 0x81, 0xf9};
    const uint8_t listening[] = {3, 0x6a, 19, 2, 1, 2, 3,    0, 0, 30, 0,    0x30,
                                 2, 0,    0,  2, 0, 0, 0x30, 2, 0, 0,  0x5f, 0xb3};
    const uint8_t thinking[] = {3, 0x6a, 12, 3, 1, 1, 3, 120, 0, 0, 0, 0xbc, 2, 0, 0, 0xbf, 7};
    const uint8_t neutral[] = {3, 0x6a, 12, 5, 1, 1, 3, 0, 0, 0, 0, 0x2c, 1, 0, 0, 0x6c, 0x8d};
    uint8_t frame[EB521_FRAME_MAX];
    eb521_plan_t plan;
    CHECK(eb521_get_pos(frame) == sizeof(query) && !memcmp(query, frame, sizeof(query)));
    CHECK(eb521_charge(frame, true) == sizeof(charge) && !memcmp(charge, frame, sizeof(charge)));
    CHECK(eb521_charge(frame, false) == sizeof(stop) && !memcmp(stop, frame, sizeof(stop)));
    CHECK(eb521_motion(frame, EB521_HOME, 1, 900, -300, &plan) == sizeof(home));
    CHECK(!memcmp(home, frame, sizeof(home)));
    CHECK(eb521_motion(frame, EB521_OPENING, 1, 0, 0, &plan) == sizeof(opening));
    CHECK(!memcmp(opening, frame, sizeof(opening)));
    CHECK(eb521_motion(frame, EB521_LISTENING, 2, 0, 0, &plan) == sizeof(listening));
    CHECK(!memcmp(listening, frame, sizeof(listening)));
    CHECK(eb521_motion(frame, EB521_THINKING, 3, 0, 0, &plan) == sizeof(thinking));
    CHECK(!memcmp(thinking, frame, sizeof(thinking)));
    CHECK(eb521_motion(frame, EB521_SPEAKING, 4, 120, 0, &plan) == 59);
    CHECK(plan.steps == 7 && plan.pan == -60 && frame[57] == 0x92 && frame[58] == 0xa3);
    /* The old trajectory may still be at +12 degrees even if the last sample is near zero. */
    CHECK(eb521_takeover(frame, EB521_NEUTRAL, 5, -20, 0, &plan, &plan) == sizeof(neutral));
    CHECK(!memcmp(neutral, frame, sizeof(neutral)));
}

static void check_motions(void) {
    const uint16_t duration[] = {
        [EB521_HOME] = 450,       [EB521_NEUTRAL] = 240,
        [EB521_OPENING] = 500,    [EB521_LISTENING_CENTER] = 560,
        [EB521_LISTENING] = 1120, [EB521_THINKING] = 700,
        [EB521_SPEAKING] = 4063,  [EB521_HAPPY] = 2000,
        [EB521_SAD] = 3280,       [EB521_ANGRY] = 1210,
        [EB521_SURPRISED] = 1750, [EB521_LIMIT] = 16600,
    };
    uint8_t frame[EB521_FRAME_MAX];
    eb521_plan_t plan;
    for (int kind = 0; kind <= EB521_LIMIT; ++kind) {
        CHECK(eb521_motion(frame, (eb521_motion_t)kind, 1, 0, 0, &plan));
        CHECK(plan.duration_ms == duration[kind] && plan.repeats == 1);
        CHECK(plan.pan == (kind == EB521_THINKING ? 120 : kind == EB521_SPEAKING ? 60 : 0));
        if (kind == EB521_SAD) {
            CHECK(plan.steps == 13 && plan.pitch_min == -80);
            CHECK(plan.pitch >= 90 && plan.pitch <= 150);
        } else {
            CHECK(plan.pitch == 0);
        }
    }
    CHECK(plan.steps == 17 && plan.pan_min == -900 && plan.pan_max == 900);
    CHECK(plan.pitch_min == -300 && plan.pitch_max == 150);
    CHECK(!eb521_motion(frame, EB521_LIMIT, 2, 1, 0, &plan));
    CHECK(eb521_motion(frame, EB521_SPEAKING, 3, 60, 0, &plan));
    CHECK(plan.pan == -60 && plan.duration_ms == 4375);
    CHECK(eb521_motion(frame, EB521_LISTENING_CENTER, 4, 900, 0, &plan));
    CHECK(plan.duration_ms == 2250);
    CHECK(!eb521_move(frame, 1, 901, 0, 500, &plan));
    CHECK(!eb521_move(frame, 1, 0, -301, 500, &plan));
    CHECK(!eb521_move(frame, 1, 0, 151, 500, &plan));
    CHECK(!eb521_move(frame, 1, 0, 0, 0, &plan));
    CHECK(!eb521_move(frame, 0, 0, 0, 1, &plan));
    eb521_step_t steps[20];
    for (size_t i = 0; i < 20; ++i)
        steps[i] = (eb521_step_t){3, -900, 150, 65535, 65535};
    CHECK(!eb521_run(frame, steps, 21, 255, 0, 0, &plan));
    CHECK(eb521_run(frame, steps, 20, 255, 0, 0, &plan) == 188);
    CHECK(plan.duration_ms == 20U * (65535U + 65535U));
}

static void check_stream(void) {
    const uint8_t stream[] = {
        0x55, 0,    3, 0xeb, 0xff, 3,    0xeb, 4,    0,    0,    0,    0,    0xce, 0xda, /* Noise
                                                                                            and bad
                                                                                            CRC */
        3,    0xea, 9, 0,    3,    0xe6, 0,    1,    0,    0x56, 0xd8, /* Truncated EA, valid E6 */
        3,    0xe6, 0, 1,    1,    0x97, 0x18, /* Invalid status, good CRC */
        3,    0xe6, 0, 1,    2,    0xd7, 0x19, 3,    0xeb, 4,    0x7b, 0xfc, 0xd4, 0xfe, 0xc8,
        0x8f, /* Pan out of range */
        3,    0xeb, 4, 0x7c, 0xfc, 0xd4, 0xfe, 0xc9, 0xfb, 3,    0xea, 9,    1,    0,    0,
        2,    1,    0, 0,    0,    0,    0xf7, 0x80, /* Invalid RUNNING step */
        3,    0xea, 9, 42,   0,    0,    1,    1,    0,    0,    0,    0,    0x1d, 0x42, 3,
        0xea, 9,    1, 3,    4,    1,    1,    0,    0,    0,    0,    0xf2, 0x66, /* Invalid fault
                                                                                      reason */
        3,    0xea, 9, 1,    3,    5,    1,    1,    0,    0,    0,    0,    0xe2, 0xa6, 3,
        0xea, 9,    1, 1,    6,    0,    0,    0,    0,    0,    0,    0x6c, 0x6e, 3,    0xea,
        9,    1,    2, 0,    1,    1,    0,    0,    0,    0,    0x76, 0x6a,
    };
    eb521_parser_t parser = {0};
    eb521_reply_t replies[8] = {0};
    size_t count = 0;
    for (size_t i = 0; i < sizeof(stream); ++i) {
        eb521_reply_t reply;
        if (eb521_feed(&parser, stream[i], &reply)) {
            CHECK(count < 8);
            replies[count++] = reply;
        }
    }
    CHECK(count == 7);
    CHECK(replies[0].command == EB521_CHARGE_REPLY && replies[0].state == 0);
    CHECK(replies[1].command == EB521_CHARGE_REPLY && replies[1].state == 2);
    CHECK(replies[2].command == EB521_POS_REPLY && replies[2].pan == -900 &&
          replies[2].pitch == -300);
    CHECK(replies[3].command == EB521_RUN_REPLY && replies[3].state == EB521_RUNNING);
    CHECK(replies[4].state == EB521_FAULT && replies[4].reason == 5);
    CHECK(replies[5].state == EB521_REJECTED && replies[5].reason == 6);
    eb521_plan_t home = {.id = 1, .steps = 1, .repeats = 1};
    CHECK(!eb521_matches(&home, &replies[3]));
    CHECK(eb521_matches(&home, &replies[6]) && replies[6].state == EB521_DONE);
    home.pitch = 1;
    CHECK(!eb521_matches(&home, &replies[6]));
    home.pitch = 0;
    home.steps = 2;
    CHECK(!eb521_matches(&home, &replies[6]));
}

int main(void) {
    check_frames();
    check_motions();
    check_stream();
    puts("EB521 V1.3 frames, trajectories and reply matching passed");
    return 0;
}
