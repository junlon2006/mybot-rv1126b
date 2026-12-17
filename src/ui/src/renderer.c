/* SPDX-License-Identifier: Apache-2.0 */
#include "mybot_ui/renderer.h"
#include "expression_policy.h"
#include "lvgl_view.h"
#include "pixel_glasses.h"
#include "ui_config.h"

#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(mybot_lvgl_font_40);
LV_FONT_DECLARE(mybot_settings_font_28);
LV_FONT_DECLARE(mybot_terminal_font_18);

#if CONFIG_MYBOT_LANGUAGE_ZH_CN
#define RESET_TITLE "恢复出厂设置"
#define RESET_QUESTION "恢复出厂设置？"
#define RESET_CONFIRM "确认恢复"
#define RESET_WARNING                                                                              \
    "清除已存 Wi-Fi 和本机绑定\n音量恢复为 70\n重置舵机和供电设置\n之后需重新配网和配对"
#define RESET_PROGRESS "正在恢复设置"
#define RESET_FAILURE "未能开始恢复"
#define RESET_RETRY "请返回设置后重试"
#define SETTINGS_TITLE "设置"
#define SETTINGS_WIFI "设备配网"
#define WIFI_QUESTION "开始配网？"
#define WIFI_WARNING "当前会话将结束。\n请连接设备热点，在网页上设置 Wi-Fi。"
#define WIFI_START "开始配网"
#define WIFI_CANCEL "取消配网"
#define WIFI_RETRY "重新配网"
#define MOTION_ENABLE "开启舵机控制"
#define MOTION_DISABLE "关闭舵机控制"
#define CHARGE_ENABLE "开启供电请求"
#define CHARGE_DISABLE "关闭供电请求"
#define SETTINGS_SAVING "正在保存设置"
#define SETTINGS_SAVE_FAILED "保存失败，点击重试"
#define SETTINGS_UNAVAILABLE "部分设置暂不可用"
#define SETTINGS_POWEROFF "关机"
#define SETTINGS_BACK "返回"
#define SETTINGS_CANCEL "取消"
#define SETTINGS_CONFIRM "确认关机"
#define SETTINGS_QUESTION "确认关机？"
#define SETTINGS_WARNING "设备将停止运行\n确认关闭设备？"
#define SETTINGS_PROGRESS "正在关机"
#define SETTINGS_WAIT "请稍候"
#define SETTINGS_FAILURE "关机失败"
#define SETTINGS_RETRY "设备仍在运行\n请重试或检查系统"
#else
#define RESET_TITLE "Factory reset"
#define RESET_QUESTION "Factory reset?"
#define RESET_CONFIRM "Reset device"
#define RESET_WARNING                                                                              \
    "Clear saved Wi-Fi and local pairing.\nSet volume to 70. Reset servo\nand power settings. "    \
    "Then set up\nWi-Fi and pair again."
#define RESET_PROGRESS "Resetting device"
#define RESET_FAILURE "Reset could not start"
#define RESET_RETRY "Go back and try again."
#define SETTINGS_TITLE "Settings"
#define SETTINGS_WIFI "Wi-Fi setup"
#define WIFI_QUESTION "Start Wi-Fi setup?"
#define WIFI_WARNING                                                                               \
    "Current calls will end.\nConnect to the device hotspot\nto set up Wi-Fi in your browser."
#define WIFI_START "Start setup"
#define WIFI_CANCEL "Cancel setup"
#define WIFI_RETRY "Retry Wi-Fi setup"
#define MOTION_ENABLE "Enable servos"
#define MOTION_DISABLE "Disable servos"
#define CHARGE_ENABLE "Start power request"
#define CHARGE_DISABLE "Stop power request"
#define SETTINGS_SAVING "Saving settings"
#define SETTINGS_SAVE_FAILED "Save failed. Tap to retry"
#define SETTINGS_UNAVAILABLE "Some settings are unavailable"
#define SETTINGS_POWEROFF "Power off"
#define SETTINGS_BACK "Back"
#define SETTINGS_CANCEL "Cancel"
#define SETTINGS_CONFIRM "Power off"
#define SETTINGS_QUESTION "Power off?"
#define SETTINGS_WARNING "Current calls will end.\nPower off this device?"
#define SETTINGS_PROGRESS "Powering off"
#define SETTINGS_WAIT "Please wait"
#define SETTINGS_FAILURE "Power off failed"
#define SETTINGS_RETRY "The device is still on.\nPlease try again."
#endif

static struct {
    lv_display_t *display;
    uint32_t *draw;
    uint32_t *canvas;
    rv1126b_present_fn present;
    void *user;
    mybot_expression_policy_t policy;
    int override_expression;
    bool failed;
    bool initialized;
    lv_obj_t *settings_panel;
    lv_obj_t *settings_title;
    lv_obj_t *settings_detail;
    lv_obj_t *settings_controls[MYBOT_SETTINGS_CONTROL_COUNT];
    mybot_settings_page_t settings_page;
    mybot_settings_status_t settings;
    bool settings_changed;
} s_renderer;
static uint32_t s_tick;

static lv_obj_t *settings_panel(lv_obj_t *parent, int x, int y, int width, int height,
                                uint32_t color) {
    if (!parent)
        return NULL;
    lv_obj_t *panel = lv_obj_create(parent);
    if (!panel)
        return NULL;
    lv_obj_remove_style_all(panel);
    lv_obj_set_pos(panel, x, y);
    lv_obj_set_size(panel, width, height);
    lv_obj_set_style_bg_color(panel, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    return panel;
}

static lv_obj_t *settings_label(lv_obj_t *parent, int x, int y, int width, int height,
                                const char *text, const lv_font_t *font, uint32_t color) {
    if (!parent)
        return NULL;
    lv_obj_t *label = lv_label_create(parent);
    if (!label)
        return NULL;
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, width, height);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(label, 4, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_label_set_text_static(label, text);
    return label;
}

static bool settings_button(mybot_settings_control_t control, const char *text, uint32_t color) {
    mybot_settings_rect_t bounds = mybot_settings_bounds(control);
    lv_obj_t *parent = control == MYBOT_SETTINGS_WIFI_ACTION
                           ? lv_display_get_screen_active(s_renderer.display)
                           : s_renderer.settings_panel;
    lv_obj_t *button =
        settings_panel(parent, bounds.x, bounds.y, bounds.width, bounds.height, 0x10191b);
    if (!button)
        return false;
    lv_obj_set_style_border_width(button, 2, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_radius(button, 8, 0);
    const lv_font_t *font = control == MYBOT_SETTINGS_BACK || control == MYBOT_SETTINGS_CANCEL ||
                                    control == MYBOT_SETTINGS_CONFIRM ||
                                    control == MYBOT_SETTINGS_RESET_CONFIRM
                                ? &mybot_lvgl_font_40
                                : &mybot_settings_font_28;
    if (!settings_label(button, 0, (bounds.height - 4 - font->line_height) / 2, bounds.width - 4,
                        font->line_height, text, font, color))
        return false;
    s_renderer.settings_controls[control] = button;
    return true;
}

static bool settings_create(void) {
    lv_obj_t *screen = lv_display_get_screen_active(s_renderer.display);
    if (!settings_button(MYBOT_SETTINGS_WIFI_ACTION, WIFI_CANCEL, 0x91e7d0))
        return false;
    lv_obj_add_flag(s_renderer.settings_controls[MYBOT_SETTINGS_WIFI_ACTION], LV_OBJ_FLAG_HIDDEN);
    const mybot_settings_rect_t bounds = mybot_settings_bounds(MYBOT_SETTINGS_GEAR);
    lv_obj_t *gear =
        settings_panel(screen, bounds.x, bounds.y, bounds.width, bounds.height, 0x0d1619);
    s_renderer.settings_controls[MYBOT_SETTINGS_GEAR] = gear;
    if (!gear)
        return false;
    lv_obj_set_style_border_width(gear, 1, 0);
    lv_obj_set_style_border_color(gear, lv_color_hex(0x37565b), 0);
    lv_obj_set_style_radius(gear, 10, 0);
    static const lv_point_precise_t outline[] = {
        {23, 8},  {31, 8},  {32, 14}, {36, 16}, {41, 13}, {46, 19}, {42, 24}, {42, 30}, {46, 35},
        {41, 41}, {36, 38}, {32, 40}, {31, 46}, {23, 46}, {22, 40}, {18, 38}, {13, 41}, {8, 35},
        {12, 30}, {12, 24}, {8, 19},  {13, 13}, {18, 16}, {22, 14}, {23, 8}};
    lv_obj_t *line = lv_line_create(gear);
    if (!line)
        return false;
    lv_line_set_points(line, outline, sizeof(outline) / sizeof(outline[0]));
    lv_obj_set_style_line_width(line, 3, 0);
    lv_obj_set_style_line_color(line, lv_color_hex(0x91e7d0), 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_t *hub = settings_panel(gear, 19, 19, 16, 16, 0x0d1619);
    if (!hub)
        return false;
    lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(hub, 3, 0);
    lv_obj_set_style_border_color(hub, lv_color_hex(0x91e7d0), 0);
    s_renderer.settings_panel =
        settings_panel(screen, 0, 0, RV1126B_UI_WIDTH, RV1126B_UI_HEIGHT, 0x050708);
    if (!s_renderer.settings_panel ||
        !settings_label(s_renderer.settings_panel, 64, 28, 512, 26, "MYBOT / SETTINGS",
                        &mybot_terminal_font_18, 0x72b6aa))
        return false;
    s_renderer.settings_title = settings_label(s_renderer.settings_panel, 48, 76, 544, 56,
                                               SETTINGS_TITLE, &mybot_lvgl_font_40, 0xe8f4ee);
    s_renderer.settings_detail = settings_label(s_renderer.settings_panel, 48, 160, 544, 228, "",
                                                &mybot_lvgl_font_40, 0xabc1ba);
    if (!s_renderer.settings_title || !s_renderer.settings_detail ||
        !settings_button(MYBOT_SETTINGS_MOTION, MOTION_ENABLE, 0x91e7d0) ||
        !settings_button(MYBOT_SETTINGS_CHARGE, CHARGE_ENABLE, 0x91e7d0) ||
        !settings_button(MYBOT_SETTINGS_STATUS, "", 0xee9b8c) ||
        !settings_button(MYBOT_SETTINGS_WIFI, SETTINGS_WIFI, 0x91e7d0) ||
        !settings_button(MYBOT_SETTINGS_WIFI_CONFIRM, WIFI_START, 0x91e7d0) ||
        !settings_button(MYBOT_SETTINGS_POWEROFF, SETTINGS_POWEROFF, 0xee9b8c) ||
        !settings_button(MYBOT_SETTINGS_BACK, SETTINGS_BACK, 0xabc1ba) ||
        !settings_button(MYBOT_SETTINGS_CANCEL, SETTINGS_CANCEL, 0xabc1ba) ||
        !settings_button(MYBOT_SETTINGS_CONFIRM, SETTINGS_CONFIRM, 0xee9b8c) ||
        !settings_button(MYBOT_SETTINGS_FACTORY_RESET, RESET_TITLE, 0xee9b8c) ||
        !settings_button(MYBOT_SETTINGS_RESET_CONFIRM, RESET_CONFIRM, 0xee9b8c))
        return false;
    lv_obj_add_flag(s_renderer.settings_panel, LV_OBJ_FLAG_HIDDEN);
    return true;
}

static void set_button_text(mybot_settings_control_t control, const char *text) {
    lv_label_set_text_static(lv_obj_get_child(s_renderer.settings_controls[control], 0), text);
}

void rv1126b_renderer_settings(mybot_settings_page_t page) {
    if (!s_renderer.initialized || !s_renderer.settings_panel)
        return;
    const mybot_settings_controls_t *controls = mybot_settings_controls(page);
    if (!controls) {
        page = MYBOT_SETTINGS_CLOSED;
        controls = mybot_settings_controls(page);
    }
    if (page == s_renderer.settings_page && !s_renderer.settings_changed)
        return;
    s_renderer.settings_changed = false;
    const mybot_settings_status_t *status = &s_renderer.settings;
    set_button_text(MYBOT_SETTINGS_MOTION, status->motion_enabled ? MOTION_DISABLE : MOTION_ENABLE);
    set_button_text(MYBOT_SETTINGS_CHARGE, status->charge_enabled ? CHARGE_DISABLE : CHARGE_ENABLE);
    set_button_text(MYBOT_SETTINGS_STATUS, status->pending       ? SETTINGS_SAVING
                                           : status->save_failed ? SETTINGS_SAVE_FAILED
                                                                 : SETTINGS_UNAVAILABLE);
    lv_obj_t *notice = s_renderer.settings_controls[MYBOT_SETTINGS_STATUS];
    const bool retry = mybot_settings_enabled(MYBOT_SETTINGS_STATUS, status);
    lv_obj_set_style_border_width(notice, retry ? 2 : 0, 0);
    lv_obj_set_style_bg_opa(notice, retry ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(notice, 0),
                                lv_color_hex(retry ? 0xee9b8c : 0xabc1ba), 0);
    set_button_text(MYBOT_SETTINGS_WIFI_ACTION,
                    status->wifi_cancellable ? WIFI_CANCEL : WIFI_RETRY);
    s_renderer.settings_page = page;
    for (int control = 0; control < MYBOT_SETTINGS_CONTROL_COUNT; ++control)
        lv_obj_add_flag(s_renderer.settings_controls[control], LV_OBJ_FLAG_HIDDEN);
    for (unsigned int i = 0; i < controls->count; ++i) {
        mybot_settings_control_t id = controls->controls[i];
        if (!mybot_settings_visible(id, status))
            continue;
        lv_obj_t *button = s_renderer.settings_controls[id];
        lv_obj_remove_flag(button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(button,
                             mybot_settings_enabled(id, status) || id == MYBOT_SETTINGS_STATUS
                                 ? LV_OPA_COVER
                                 : LV_OPA_40,
                             0);
    }
    lv_obj_set_flag(s_renderer.settings_panel, LV_OBJ_FLAG_HIDDEN, page == MYBOT_SETTINGS_CLOSED);
    if (page == MYBOT_SETTINGS_CLOSED)
        return;
    const char *title = SETTINGS_TITLE;
    const char *detail = "";
    if (page == MYBOT_SETTINGS_CONFIRM_WIFI) {
        title = WIFI_QUESTION;
        detail = WIFI_WARNING;
    } else if (page == MYBOT_SETTINGS_CONFIRM_POWEROFF) {
        title = SETTINGS_QUESTION;
        detail = SETTINGS_WARNING;
    } else if (page == MYBOT_SETTINGS_POWERING_OFF) {
        title = SETTINGS_PROGRESS;
        detail = SETTINGS_WAIT;
    } else if (page == MYBOT_SETTINGS_CONFIRM_RESET) {
        title = RESET_QUESTION;
        detail = RESET_WARNING;
    } else if (page == MYBOT_SETTINGS_RESETTING) {
        title = RESET_PROGRESS;
        detail = SETTINGS_WAIT;
    } else if (page == MYBOT_SETTINGS_RESET_ERROR || page == MYBOT_SETTINGS_POWEROFF_ERROR) {
        title = page == MYBOT_SETTINGS_RESET_ERROR ? RESET_FAILURE : SETTINGS_FAILURE;
        detail = page == MYBOT_SETTINGS_RESET_ERROR ? RESET_RETRY : SETTINGS_RETRY;
    }
    const bool compact =
        page == MYBOT_SETTINGS_CONFIRM_WIFI || page == MYBOT_SETTINGS_CONFIRM_RESET;
    lv_obj_t *cancel = lv_obj_get_child(s_renderer.settings_controls[MYBOT_SETTINGS_CANCEL], 0);
    const lv_font_t *cancel_font =
        page == MYBOT_SETTINGS_CONFIRM_WIFI ? &mybot_settings_font_28 : &mybot_lvgl_font_40;
    lv_obj_set_style_text_font(cancel, cancel_font, 0);
    lv_obj_set_height(cancel, cancel_font->line_height);
    lv_obj_set_y(
        cancel,
        (mybot_settings_bounds(MYBOT_SETTINGS_CANCEL).height - 4 - cancel_font->line_height) / 2);
    lv_obj_set_style_text_font(s_renderer.settings_detail,
                               compact ? &mybot_settings_font_28 : &mybot_lvgl_font_40, 0);
    lv_label_set_text_static(s_renderer.settings_title, title);
    lv_label_set_text_static(s_renderer.settings_detail, detail);
}

static uint32_t tick(void) {
    return s_tick;
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    rv1126b_rect_t rect = {area->x1, area->y1, area->x2, area->y2};
    if (rect.x1 < 0 || rect.y1 < 0 || rect.x2 >= RV1126B_UI_WIDTH || rect.y2 >= RV1126B_UI_HEIGHT ||
        rect.x2 < rect.x1 || rect.y2 < rect.y1) {
        s_renderer.failed = true;
    } else {
        size_t row_bytes = (size_t)(rect.x2 - rect.x1 + 1) * sizeof(uint32_t);
        size_t stride = lv_draw_buf_width_to_stride((uint32_t)(rect.x2 - rect.x1 + 1),
                                                    LV_COLOR_FORMAT_XRGB8888);
        for (int y = rect.y1; y <= rect.y2; ++y) {
            memcpy(s_renderer.canvas + (size_t)y * RV1126B_UI_WIDTH + rect.x1, pixels, row_bytes);
            pixels += stride;
        }
        if (s_renderer.present &&
            s_renderer.present(s_renderer.canvas, &rect, s_renderer.user) < 0) {
            s_renderer.failed = true;
        }
    }
    lv_display_flush_ready(display);
}

int rv1126b_renderer_create(rv1126b_present_fn present, void *user, uint32_t now) {
    if (s_renderer.initialized)
        return -1;
    s_tick = now;
    lv_init();
    s_renderer.initialized = true;
    s_renderer.override_expression = -1;
    s_renderer.present = present;
    s_renderer.user = user;
    lv_tick_set_cb(tick);
    s_renderer.canvas = calloc(RV1126B_UI_WIDTH * RV1126B_UI_HEIGHT, sizeof(uint32_t));
    s_renderer.draw = calloc(RV1126B_UI_WIDTH * 32, sizeof(uint32_t));
    s_renderer.display = lv_display_create(RV1126B_UI_WIDTH, RV1126B_UI_HEIGHT);
    if (!s_renderer.canvas || !s_renderer.draw || !s_renderer.display)
        goto fail;
    lv_display_set_color_format(s_renderer.display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(s_renderer.display, s_renderer.draw, NULL,
                           RV1126B_UI_WIDTH * 32 * sizeof(uint32_t),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_renderer.display, flush);
    mybot_expression_policy_init(&s_renderer.policy);
    if (mybot_lvgl_view_create(s_renderer.display) < 0)
        goto fail;
    if (!settings_create())
        goto fail;
    return 0;
fail:
    rv1126b_renderer_destroy();
    return -1;
}

void rv1126b_renderer_update(const mybot_lcd_content_t *content,
                             const mybot_display_runtime_status_t *status, uint32_t now) {
    if (!s_renderer.initialized || !content)
        return;
    s_tick = now;
    const mybot_settings_status_t settings =
        status ? status->settings : (mybot_settings_status_t){0};
    if (memcmp(&settings, &s_renderer.settings, sizeof(settings))) {
        s_renderer.settings = settings;
        s_renderer.settings_changed = true;
        rv1126b_renderer_settings(s_renderer.settings_page);
    }
    mybot_expression_policy_update(&s_renderer.policy, content, now);
    mybot_pixel_glasses_update(content, status ? status->provisioning_ssid : NULL, status);
}

void rv1126b_renderer_step(uint32_t now) {
    if (!s_renderer.initialized)
        return;
    s_tick = now;
    mybot_expression_t expression;
    bool replay;
    const uint32_t transition =
        CONFIG_MYBOT_LVGL_UI_ANIMATIONS ? MYBOT_EXPRESSION_TRANSITION_MS : 0;
    if (s_renderer.override_expression >= 0) {
        (void)mybot_pixel_glasses_show_expression(
            (mybot_expression_t)s_renderer.override_expression);
    } else if (mybot_expression_policy_select(&s_renderer.policy, now, transition, &expression,
                                              &replay)) {
        int result = replay ? mybot_pixel_glasses_replay_expression(expression)
                            : mybot_pixel_glasses_show_expression(expression);
        if (result == 0)
            mybot_expression_policy_displayed(&s_renderer.policy, now);
    }
    (void)lv_timer_handler();
}

int rv1126b_renderer_expression(int expression) {
    if (expression < -1 || expression >= MYBOT_EXPRESSION_COUNT)
        return -1;
    s_renderer.override_expression = expression;
    return 0;
}

const uint32_t *rv1126b_renderer_canvas(void) {
    if (!s_renderer.display)
        return NULL;
    lv_refr_now(s_renderer.display);
    return s_renderer.canvas;
}

int rv1126b_renderer_failed(void) {
    return s_renderer.failed ? 1 : 0;
}

void rv1126b_renderer_destroy(void) {
    if (!s_renderer.initialized)
        return;
    mybot_lvgl_view_destroy();
    if (s_renderer.display)
        lv_display_delete(s_renderer.display);
    free(s_renderer.draw);
    free(s_renderer.canvas);
    lv_deinit();
    memset(&s_renderer, 0, sizeof(s_renderer));
}
