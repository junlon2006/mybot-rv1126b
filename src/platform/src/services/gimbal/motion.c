/* SPDX-License-Identifier: Apache-2.0 */
#include "motion.h"

#include <stdlib.h>
#include <string.h>

enum { PAN = 1, PITCH = 2, BOTH = 3 };

/* Set both axes on entry so a new action also cancels the other axis's target. */
static const eb521_step_t opening[] = {{BOTH, 35, 0, 250, 0}, {PAN, 0, 0, 250, 0}};
static const eb521_step_t listening[] = {{BOTH, 0, 30, 560, 0}, {PITCH, 0, 0, 560, 0}};
static const eb521_step_t happy[] = {
    {BOTH, 60, 0, 313, 0}, {PAN, -60, 0, 625, 0}, {PAN, 60, 0, 625, 0}, {PAN, 0, 0, 437, 0}};
static const eb521_step_t angry[] = {
    {BOTH, 80, 0, 300, 0}, {PAN, -80, 0, 500, 0}, {PAN, 0, 0, 410, 0}};
static const eb521_step_t surprised[] = {{BOTH, 300, 0, 800, 300}, {PAN, 0, 0, 650, 0}};

#define TABLE(array)                                                                               \
    { array, sizeof(array) / sizeof((array)[0]) }
static const struct {
    const eb521_step_t *steps;
    size_t count;
} motions[EB521_LIMIT + 1] = {
    [EB521_OPENING] = TABLE(opening),     [EB521_LISTENING] = TABLE(listening),
    [EB521_HAPPY] = TABLE(happy),         [EB521_ANGRY] = TABLE(angry),
    [EB521_SURPRISED] = TABLE(surprised),
};

static size_t speaking_steps(eb521_step_t *steps, int16_t from_pan) {
    /* An odd batch ends at one side, so the next batch starts across from it. */
    int16_t pan = from_pan >= 60 ? -60 : 60;
    for (size_t i = 0; i < 7; ++i) {
        steps[i] = (eb521_step_t){i ? PAN : BOTH, pan, 0, 625, 0};
        pan = -pan;
    }
    steps[0].move_ms = (uint16_t)((abs(steps[0].pan - from_pan) * 625U + 60U) / 120U);
    return 7;
}

static size_t sad_steps(eb521_step_t *steps) {
    /* Lift by 8 degrees, then ease down to a per-play endpoint of 9 to 15 degrees. */
    float travel = 170.0f + 60.0f * ((float)rand() / (float)RAND_MAX);
    steps[0] = (eb521_step_t){BOTH, 0, -80, 280, 0};
    for (unsigned i = 1; i <= 12; ++i) {
        float t = (float)i / 12.0f;
        float eased = t * t * t * (t * (6.0f * t - 15.0f) + 10.0f);
        int16_t pitch = -80 + (int16_t)(travel * eased + 0.5f);
        steps[i] = (eb521_step_t){PITCH, 0, pitch, 250, 0};
    }
    return 13;
}

static size_t limit_steps(eb521_step_t *steps) {
    /* Diagnostic only. Each full diagonal traverses both axes in 900 ms. */
    static const struct {
        int16_t pan, pitch;
        uint16_t move_ms;
    } targets[] = {
        {0, -300, 150},   {0, 0, 150},      {0, 150, 75},    {0, 0, 75},        {-900, 0, 450},
        {0, 0, 450},      {900, 0, 450},    {0, 0, 450},     {-900, -300, 450}, {900, 150, 900},
        {900, -300, 225}, {-900, 150, 900}, {900, 150, 900}, {-900, -300, 900}, {-900, 150, 225},
        {900, -300, 900}, {0, 0, 450},
    };
    const size_t count = sizeof(targets) / sizeof(targets[0]);
    for (size_t i = 0; i < count; ++i)
        steps[i] = (eb521_step_t){BOTH, targets[i].pan, targets[i].pitch, targets[i].move_ms, 500};
    return count;
}

static unsigned maximum(unsigned a, unsigned b) {
    return a > b ? a : b;
}

static void budget_entry(eb521_step_t *step, eb521_motion_t kind, int16_t from_pan,
                         int16_t from_pitch, const eb521_plan_t *previous) {
    unsigned distance = maximum(abs(step->pan - from_pan), abs(step->pitch - from_pitch));
    bool target = kind == EB521_THINKING || kind == EB521_NEUTRAL || kind == EB521_LISTENING_CENTER;
    if (target && previous) {
        /* The last reply can be the start pose of a multi-step run. */
        distance = maximum(distance, maximum(abs(step->pan - previous->pan_min),
                                             abs(step->pan - previous->pan_max)));
        distance = maximum(distance, maximum(abs(step->pitch - previous->pitch_min),
                                             abs(step->pitch - previous->pitch_max)));
    }
    unsigned ms_per_degree = target || kind == EB521_LISTENING || kind == EB521_SPEAKING ? 25 : 18;
    step->move_ms = (uint16_t)maximum(step->move_ms, (distance * ms_per_degree + 9) / 10);
}

size_t eb521_move(uint8_t *frame, uint8_t id, int16_t pan, int16_t pitch, uint16_t move_ms,
                  eb521_plan_t *plan) {
    const eb521_step_t step = {BOTH, pan, pitch, move_ms, 0};
    return eb521_run(frame, &step, 1, id, 0, 0, plan);
}

size_t eb521_motion(uint8_t *frame, eb521_motion_t kind, uint8_t id, int16_t from_pan,
                    int16_t from_pitch, eb521_plan_t *plan) {
    return eb521_takeover(frame, kind, id, from_pan, from_pitch, NULL, plan);
}

size_t eb521_takeover(uint8_t *frame, eb521_motion_t kind, uint8_t id, int16_t from_pan,
                      int16_t from_pitch, const eb521_plan_t *previous, eb521_plan_t *plan) {
    eb521_step_t steps[EB521_STEPS_MAX];
    size_t count = 1;
    switch (kind) {
    case EB521_HOME:
        steps[0] = (eb521_step_t){BOTH, 0, 0, 450, 0};
        break;
    case EB521_NEUTRAL:
        steps[0] = (eb521_step_t){BOTH, 0, 0, 240, 0};
        break;
    case EB521_LISTENING_CENTER:
        steps[0] = (eb521_step_t){BOTH, 0, 0, 560, 0};
        break;
    case EB521_THINKING:
        steps[0] = (eb521_step_t){BOTH, 120, 0, 700, 0};
        break;
    case EB521_SPEAKING:
        count = speaking_steps(steps, from_pan);
        break;
    case EB521_SAD:
        count = sad_steps(steps);
        break;
    case EB521_LIMIT:
        if (from_pan || from_pitch || previous)
            return 0;
        count = limit_steps(steps);
        break;
    default:
        if ((unsigned)kind >= sizeof(motions) / sizeof(motions[0]) || !motions[kind].steps)
            return 0;
        count = motions[kind].count;
        memcpy(steps, motions[kind].steps, count * sizeof(*steps));
        break;
    }
    if (kind != EB521_HOME && kind != EB521_LIMIT)
        budget_entry(steps, kind, from_pan, from_pitch, previous);
    eb521_plan_t result;
    if (!plan)
        return 0;
    size_t length = eb521_run(frame, steps, count, id, from_pan, from_pitch, &result);
    if (!length)
        return 0;
    if (previous) {
        if (previous->pan_min < result.pan_min)
            result.pan_min = previous->pan_min;
        if (previous->pan_max > result.pan_max)
            result.pan_max = previous->pan_max;
        if (previous->pitch_min < result.pitch_min)
            result.pitch_min = previous->pitch_min;
        if (previous->pitch_max > result.pitch_max)
            result.pitch_max = previous->pitch_max;
    }
    *plan = result;
    return length;
}
