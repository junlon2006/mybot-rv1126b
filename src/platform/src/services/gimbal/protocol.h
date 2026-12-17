/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RV1126B_GIMBAL_PROTOCOL_H
#define RV1126B_GIMBAL_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    EB521_FRAME_MAX = 200,
    EB521_STEPS_MAX = 20,
    EB521_RUN_REPLY = 0xea,
    EB521_POS_REPLY = 0xeb,
    EB521_CHARGE_REPLY = 0xe6
};

enum { EB521_RUNNING, EB521_REJECTED, EB521_DONE, EB521_FAULT };

/* Absolute angles in tenths of a degree, positive right and down. */
typedef struct {
    uint8_t axes; /* Bit 0 selects pan, bit 1 selects pitch. */
    int16_t pan, pitch;
    uint16_t move_ms, hold_ms;
} eb521_step_t;

typedef struct {
    uint8_t id, steps, repeats;
    int16_t pan, pitch;
    int16_t pan_min, pan_max, pitch_min, pitch_max;
    uint32_t duration_ms;
} eb521_plan_t;

typedef struct {
    uint8_t command, id, state, reason, step, cycle;
    int16_t pan, pitch;
} eb521_reply_t;

typedef struct {
    uint8_t bytes[14]; /* Largest V1.3 reply, including CRC. */
    size_t used;
} eb521_parser_t;

/* Encoders write complete wire frames. Provide EB521_FRAME_MAX bytes. */
size_t eb521_get_pos(uint8_t *frame);

size_t eb521_charge(uint8_t *frame, bool enabled);

size_t eb521_run(uint8_t *frame, const eb521_step_t *steps, size_t count, uint8_t id,
                 int16_t from_pan, int16_t from_pitch, eb521_plan_t *plan);

/* Zero-initialize the parser at each connection boundary. */
bool eb521_feed(eb521_parser_t *parser, uint8_t byte, eb521_reply_t *reply);

bool eb521_matches(const eb521_plan_t *plan, const eb521_reply_t *reply);

#ifdef __cplusplus
}
#endif
#endif
