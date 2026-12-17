/* SPDX-License-Identifier: Apache-2.0 */
#include "protocol.h"

#include <string.h>

static uint16_t crc16(const uint8_t *bytes, size_t count) {
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < count; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
    }
    return crc;
}

static uint16_t read16(const uint8_t *data) {
    return (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
}

static void write16(uint8_t *data, uint16_t value) {
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
}

static size_t finish(uint8_t *frame, size_t length) {
    write16(frame + length, crc16(frame, length));
    return length + 2;
}

size_t eb521_get_pos(uint8_t *frame) {
    if (!frame)
        return 0;
    frame[0] = 3;
    frame[1] = 0x6b;
    frame[2] = 0;
    return finish(frame, 3);
}

size_t eb521_charge(uint8_t *frame, bool enabled) {
    if (!frame)
        return 0;
    frame[0] = 3;
    frame[1] = 0x66;
    /* Power commands alone have a two-byte big-endian payload length. */
    frame[2] = 0;
    frame[3] = 1;
    frame[4] = enabled;
    return finish(frame, 5);
}

static bool valid_pose(int16_t pan, int16_t pitch) {
    return pan >= -900 && pan <= 900 && pitch >= -300 && pitch <= 150;
}

size_t eb521_run(uint8_t *frame, const eb521_step_t *steps, size_t count, uint8_t id,
                 int16_t from_pan, int16_t from_pitch, eb521_plan_t *plan) {
    if (!frame || !steps || !count || count > EB521_STEPS_MAX || !id || !plan ||
        !valid_pose(from_pan, from_pitch))
        return 0;
    eb521_plan_t result = {.id = id,
                           .steps = (uint8_t)count,
                           .repeats = 1,
                           .pan = from_pan,
                           .pitch = from_pitch,
                           .pan_min = from_pan,
                           .pan_max = from_pan,
                           .pitch_min = from_pitch,
                           .pitch_max = from_pitch};
    frame[0] = 3;
    frame[1] = 0x6a;
    frame[3] = id;
    frame[4] = result.repeats;
    frame[5] = result.steps;
    size_t pos = 6;
    for (size_t i = 0; i < count; ++i) {
        const eb521_step_t *step = &steps[i];
        if (!step->axes || step->axes > 3 || !step->move_ms || pos + 9 + 2 > EB521_FRAME_MAX)
            return 0;
        frame[pos++] = step->axes;
        if (step->axes & 1) {
            write16(frame + pos, (uint16_t)step->pan);
            pos += 2;
            result.pan = step->pan;
            if (step->pan < result.pan_min)
                result.pan_min = step->pan;
            if (step->pan > result.pan_max)
                result.pan_max = step->pan;
        }
        if (step->axes & 2) {
            write16(frame + pos, (uint16_t)step->pitch);
            pos += 2;
            result.pitch = step->pitch;
            if (step->pitch < result.pitch_min)
                result.pitch_min = step->pitch;
            if (step->pitch > result.pitch_max)
                result.pitch_max = step->pitch;
        }
        if (!valid_pose(result.pan, result.pitch))
            return 0;
        write16(frame + pos, step->move_ms);
        write16(frame + pos + 2, step->hold_ms);
        pos += 4;
        result.duration_ms += (uint32_t)step->move_ms + step->hold_ms;
    }
    frame[2] = (uint8_t)(pos - 3);
    *plan = result;
    return finish(frame, pos);
}

static bool decode_run(const uint8_t *data, eb521_reply_t *reply) {
    reply->id = data[0];
    reply->state = data[1];
    reply->reason = data[2];
    reply->step = data[3];
    reply->cycle = data[4];
    reply->pan = (int16_t)read16(data + 5);
    reply->pitch = (int16_t)read16(data + 7);
    if (reply->step > EB521_STEPS_MAX)
        return false;
    switch (reply->state) {
    case EB521_RUNNING:
        if (reply->step != 1 || reply->cycle != 1)
            return false;
        /* fall through */
    case EB521_DONE:
        return reply->id && !reply->reason && reply->step && reply->cycle &&
               valid_pose(reply->pan, reply->pitch);
    case EB521_REJECTED:
        /* A malformed request can be rejected before its ID is available. */
        return reply->reason && reply->reason <= 6 && reply->reason != 5 &&
               ((reply->id == 0) == (reply->reason == 4));
    case EB521_FAULT:
        return reply->id && reply->reason == 5;
    default:
        return false;
    }
}

static bool decode(const uint8_t *frame, size_t size, eb521_reply_t *reply) {
    if (frame[0] != 3)
        return false;
    uint8_t command = frame[1];
    if (!((size == 14 && command == EB521_RUN_REPLY && frame[2] == 9) ||
          (size == 9 && command == EB521_POS_REPLY && frame[2] == 4) ||
          (size == 7 && command == EB521_CHARGE_REPLY && frame[2] == 0 && frame[3] == 1)))
        return false;
    if (read16(frame + size - 2) != crc16(frame, size - 2))
        return false;
    *reply = (eb521_reply_t){.command = command};
    if (command == EB521_RUN_REPLY)
        return decode_run(frame + 3, reply);
    if (command == EB521_CHARGE_REPLY) {
        reply->state = frame[4];
        return reply->state == 0 || reply->state == 2;
    }
    reply->pan = (int16_t)read16(frame + 3);
    reply->pitch = (int16_t)read16(frame + 5);
    return valid_pose(reply->pan, reply->pitch);
}

bool eb521_feed(eb521_parser_t *parser, uint8_t byte, eb521_reply_t *reply) {
    if (!parser || !reply)
        return false;
    /* A truncated long reply must not swallow the next complete short reply.
     * Check only the three legal suffix lengths, independent of UART reads. */
    if (parser->used == sizeof(parser->bytes)) {
        --parser->used;
        memmove(parser->bytes, parser->bytes + 1, parser->used);
    }
    parser->bytes[parser->used++] = byte;
    static const uint8_t sizes[] = {14, 9, 7};
    for (size_t i = 0; i < sizeof(sizes); ++i) {
        size_t size = sizes[i];
        if (parser->used >= size && decode(parser->bytes + (parser->used - size), size, reply)) {
            parser->used = 0;
            return true;
        }
    }
    return false;
}

bool eb521_matches(const eb521_plan_t *plan, const eb521_reply_t *reply) {
    if (!plan || !reply || !plan->id || reply->command != EB521_RUN_REPLY ||
        reply->id != plan->id || reply->step > plan->steps || reply->cycle > plan->repeats)
        return false;
    return reply->state != EB521_DONE ||
           (reply->step == plan->steps && reply->cycle == plan->repeats &&
            reply->pan == plan->pan && reply->pitch == plan->pitch);
}
