/* SPDX-License-Identifier: Apache-2.0 */
#ifndef MYBOT_PLATFORM_GIMBAL_H
#define MYBOT_PLATFORM_GIMBAL_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RV1126B_GIMBAL_NEUTRAL,
    RV1126B_GIMBAL_LISTENING,
    RV1126B_GIMBAL_THINKING,
    RV1126B_GIMBAL_SPEAKING
} rv1126b_gimbal_phase_t;

typedef struct {
    bool available, ready;
    bool motion_enabled, charge_enabled;
    bool pending, save_failed;
} rv1126b_gimbal_status_t;

/* The product owns the worker across SDK sessions. Start never waits for the board. */
int rv1126b_gimbal_start(const char *device, const char *directory);

void rv1126b_gimbal_stop(void);

/* Only the latest phase is retained. Duplicate notifications preserve timing. */
void rv1126b_gimbal_dialogue(bool active, rv1126b_gimbal_phase_t phase);

rv1126b_gimbal_status_t rv1126b_gimbal_status(void);

/* Apply now and persist asynchronously. Repeat the selection to retry a failed save. */
int rv1126b_gimbal_configure(bool motion, bool charge);

#ifdef __cplusplus
}
#endif
#endif
