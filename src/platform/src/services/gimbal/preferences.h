/* SPDX-License-Identifier: Apache-2.0 */
#ifndef GIMBAL_PREFERENCES_H
#define GIMBAL_PREFERENCES_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

int gimbal_load(int dir, bool *motion, bool *charge);

int gimbal_save(int dir, bool motion, bool charge);

#ifdef __cplusplus
}
#endif
#endif
