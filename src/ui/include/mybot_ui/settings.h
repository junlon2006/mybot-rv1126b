/* SPDX-License-Identifier: Apache-2.0 */
#ifndef MYBOT_UI_SETTINGS_H
#define MYBOT_UI_SETTINGS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MYBOT_SETTINGS_CLOSED,
    MYBOT_SETTINGS_MENU,
    MYBOT_SETTINGS_CONFIRM_POWEROFF,
    MYBOT_SETTINGS_POWERING_OFF,
    MYBOT_SETTINGS_POWEROFF_ERROR,
    MYBOT_SETTINGS_CONFIRM_WIFI,
    MYBOT_SETTINGS_CONFIRM_RESET,
    MYBOT_SETTINGS_RESETTING,
    MYBOT_SETTINGS_RESET_ERROR
} mybot_settings_page_t;

typedef enum {
    MYBOT_SETTINGS_GEAR,
    MYBOT_SETTINGS_WIFI,
    MYBOT_SETTINGS_POWEROFF,
    MYBOT_SETTINGS_BACK,
    MYBOT_SETTINGS_CANCEL,
    MYBOT_SETTINGS_CONFIRM,
    MYBOT_SETTINGS_FACTORY_RESET,
    MYBOT_SETTINGS_RESET_CONFIRM,
    MYBOT_SETTINGS_MOTION,
    MYBOT_SETTINGS_CHARGE,
    MYBOT_SETTINGS_STATUS,
    MYBOT_SETTINGS_WIFI_CONFIRM,
    MYBOT_SETTINGS_WIFI_ACTION,
    MYBOT_SETTINGS_CONTROL_COUNT
} mybot_settings_control_t;

typedef struct {
    bool motion_available, charge_available;
    bool motion_enabled, charge_enabled;
    bool pending, save_failed;
    bool wifi_busy, wifi_cancellable, wifi_retry, wifi_disabled;
} mybot_settings_status_t;

typedef enum {
    MYBOT_SETTING_NONE,
    MYBOT_SETTING_ENABLE_MOTION,
    MYBOT_SETTING_DISABLE_MOTION,
    MYBOT_SETTING_ENABLE_CHARGE,
    MYBOT_SETTING_DISABLE_CHARGE,
    MYBOT_SETTING_RETRY_SAVE,
    MYBOT_SETTING_CANCEL_WIFI
} mybot_setting_action_t;

/* Controls visible to the renderer and available for touch on each page. */
typedef struct {
    unsigned int count;
    mybot_settings_control_t controls[7];
} mybot_settings_controls_t;

static inline const mybot_settings_controls_t *mybot_settings_controls(mybot_settings_page_t page) {
    /* Indexed by mybot_settings_page_t. Progress pages accept no input. */
    static const mybot_settings_controls_t pages[] = {
        {2, {MYBOT_SETTINGS_GEAR, MYBOT_SETTINGS_WIFI_ACTION}},
        {7,
         {MYBOT_SETTINGS_MOTION, MYBOT_SETTINGS_CHARGE, MYBOT_SETTINGS_WIFI,
          MYBOT_SETTINGS_POWEROFF, MYBOT_SETTINGS_FACTORY_RESET, MYBOT_SETTINGS_BACK,
          MYBOT_SETTINGS_STATUS}},
        {2, {MYBOT_SETTINGS_CANCEL, MYBOT_SETTINGS_CONFIRM}},
        {0, {MYBOT_SETTINGS_CONTROL_COUNT}},
        {1, {MYBOT_SETTINGS_BACK}},
        {2, {MYBOT_SETTINGS_CANCEL, MYBOT_SETTINGS_WIFI_CONFIRM}},
        {2, {MYBOT_SETTINGS_BACK, MYBOT_SETTINGS_RESET_CONFIRM}},
        {0, {MYBOT_SETTINGS_CONTROL_COUNT}},
        {1, {MYBOT_SETTINGS_BACK}},
    };
    return (unsigned)page < sizeof(pages) / sizeof(pages[0]) ? &pages[page] : 0;
}

static inline bool mybot_settings_visible(mybot_settings_control_t control,
                                          const mybot_settings_status_t *status) {
    if (control == MYBOT_SETTINGS_WIFI_ACTION)
        return !status->wifi_disabled && (status->wifi_cancellable || status->wifi_retry);
    if (control == MYBOT_SETTINGS_STATUS)
        return status->pending || status->save_failed || !status->motion_available ||
               !status->charge_available;
    return true;
}

static inline bool mybot_settings_enabled(mybot_settings_control_t control,
                                          const mybot_settings_status_t *status) {
    switch (control) {
    case MYBOT_SETTINGS_MOTION:
        return status->motion_available && !status->pending;
    case MYBOT_SETTINGS_CHARGE:
        return status->charge_available && !status->pending;
    case MYBOT_SETTINGS_STATUS:
        return status->save_failed && !status->pending;
    case MYBOT_SETTINGS_WIFI:
    case MYBOT_SETTINGS_WIFI_CONFIRM:
        return !status->wifi_busy && !status->wifi_disabled;
    default:
        return true;
    }
}

typedef struct {
    int x, y, width, height;
} mybot_settings_rect_t;

/* One geometry contract for native 640x480 rendering and touch hit testing. */
static inline mybot_settings_rect_t mybot_settings_bounds(mybot_settings_control_t control) {
    static const mybot_settings_rect_t rectangles[MYBOT_SETTINGS_CONTROL_COUNT] = {
        {568, 16, 56, 56},   /* gear */
        {24, 228, 288, 68},  /* Wi-Fi */
        {328, 228, 288, 68}, /* power off */
        {16, 16, 128, 56},   /* back / cancel reset */
        {96, 300, 208, 64},  /* cancel power off */
        {336, 300, 208, 64}, /* confirm power off */
        {24, 312, 592, 68},  /* factory reset */
        {160, 408, 320, 64}, /* confirm reset, outside the menu entry's bounds */
        {24, 144, 288, 68},  /* motion */
        {328, 144, 288, 68}, /* power request */
        {24, 396, 592, 60},  /* save status / retry */
        {336, 300, 208, 64}, /* start setup */
        {156, 414, 328, 58}  /* cancel / retry setup */
    };
    const mybot_settings_rect_t empty = {0, 0, 0, 0};
    return (unsigned)control < sizeof(rectangles) / sizeof(rectangles[0]) ? rectangles[control]
                                                                          : empty;
}

static inline bool mybot_settings_contains(mybot_settings_control_t control, int x, int y) {
    mybot_settings_rect_t rectangle = mybot_settings_bounds(control);
    return x >= rectangle.x && y >= rectangle.y && x < rectangle.x + rectangle.width &&
           y < rectangle.y + rectangle.height;
}

#ifdef __cplusplus
}
#endif

#endif
