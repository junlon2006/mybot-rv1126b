/* SPDX-License-Identifier: Apache-2.0 */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#include "platform_internal.h"
#include "linux_platform_adapters.h"
#include "mybot_platform/display.h"
#include "mybot_platform/gimbal.h"
#include "mybot_platform/volume.h"

#include <linux/input.h>
#include <net/if.h>
#include <string.h>

static rv1126b_platform_config_t s_config;
static bool s_registered;
static const mybot_lcd_ops_t *display;

static int display_init(void **context) {
    return display->init(context);
}

static int display_render(void *context, const mybot_lcd_content_t *content) {
    if (!content)
        return -1;
    const uint32_t bits = content->indicators;
    rv1126b_gimbal_phase_t phase = RV1126B_GIMBAL_NEUTRAL;
    if (bits & MYBOT_LCD_INDICATOR_SPEAKING)
        phase = RV1126B_GIMBAL_SPEAKING;
    else if (bits & MYBOT_LCD_INDICATOR_THINKING)
        phase = RV1126B_GIMBAL_THINKING;
    else if (bits & MYBOT_LCD_INDICATOR_LISTENING)
        phase = RV1126B_GIMBAL_LISTENING;
    rv1126b_gimbal_dialogue(content->screen == MYBOT_LCD_SCREEN_IN_CONVERSATION, phase);
    return display->render(context, content);
}

static void display_destroy(void *context) {
    rv1126b_gimbal_dialogue(false, RV1126B_GIMBAL_NEUTRAL);
    display->destroy(context);
}

/* Both screen and headless modes receive the same semantic SDK events. */
static const mybot_lcd_ops_t presentation = {
    .init = display_init, .render = display_render, .destroy = display_destroy};

const rv1126b_platform_config_t *rv1126b_platform_config(void) {
    return &s_config;
}

int rv1126b_platform_register(const rv1126b_platform_config_t *config) {
    if (s_registered || !config || !config->capture_device || !config->capture_device[0] ||
        !config->playback_device || !config->playback_device[0] || !config->network_interface ||
        strlen(config->network_interface) >= IFNAMSIZ || !config->input_device ||
        !config->touch_device || config->talk_key == KEY_RESERVED || config->talk_key > KEY_MAX ||
        config->talk_key == KEY_VOLUMEUP || config->talk_key == KEY_VOLUMEDOWN ||
        config->talk_key == KEY_LEFT || config->talk_key == KEY_RIGHT) {
        return -1;
    }
    s_config = *config;
    display = config->enable_ui ? rv1126b_ui_lcd_ops() : linux_lcd_platform_console_ops();
    const mybot_platform_descriptor_t platform = {
        .wifi = rv1126b_network_ops(),
        .kv_store = linux_kv_store_platform_file_ops(),
        .key = rv1126b_key_ops(),
        .audio_capture = rv1126b_capture_ops(),
        .audio_playback = rv1126b_playback_ops(),
        .audio_volume = rv1126b_volume_ops(),
        .https = linux_https_platform_openssl_ops(),
        .lcd = &presentation,
        .announce = linux_announce_platform_file_ops(),
#if MYBOT_ENABLE_VIDEO
        .video = rv1126b_video_ops(),
#endif
    };
    if (mybot_platform_register(&platform) < 0) {
        memset(&s_config, 0, sizeof(s_config));
        return -1;
    }
    s_registered = true;
    return 0;
}
