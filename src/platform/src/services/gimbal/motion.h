/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RV1126B_GIMBAL_MOTION_H
#define RV1126B_GIMBAL_MOTION_H

#include "protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EB521_HOME,
    EB521_NEUTRAL,
    EB521_OPENING,
    EB521_LISTENING_CENTER,
    EB521_LISTENING,
    EB521_THINKING,
    EB521_SPEAKING,
    EB521_HAPPY,
    EB521_SAD,
    EB521_ANGRY,
    EB521_SURPRISED,
    EB521_LIMIT
} eb521_motion_t;

size_t eb521_move(uint8_t *frame, uint8_t id, int16_t pan, int16_t pitch, uint16_t move_ms,
                  eb521_plan_t *plan);

size_t eb521_motion(uint8_t *frame, eb521_motion_t kind, uint8_t id, int16_t from_pan,
                    int16_t from_pitch, eb521_plan_t *plan);

/* Include unsampled waypoints from an interrupted RUN in the transition budget. */
size_t eb521_takeover(uint8_t *frame, eb521_motion_t kind, uint8_t id, int16_t from_pan,
                      int16_t from_pitch, const eb521_plan_t *previous, eb521_plan_t *plan);

#ifdef __cplusplus
}
#endif
#endif
