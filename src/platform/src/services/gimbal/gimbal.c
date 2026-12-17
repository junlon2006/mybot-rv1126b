/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "mybot_platform/gimbal.h"
#include "board_config.h"
#include "motion.h"
#include "preferences.h"
#include "uart.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum {
    QUERY_MS = 250,
    POWER_MS = 2000,
    PROBE_MS = 2000,
    NOD_MS = 3500,
    GUARD_MS = 40,
    SHUTDOWN_MS = 1450
};

typedef struct {
    rv1126b_gimbal_status_t settings;
    rv1126b_gimbal_phase_t phase;
    bool active, stopping;
    unsigned int session;
} request_t;

static struct {
    pthread_mutex_t lock;
    pthread_t thread;
    const char *device;
    int directory;
    request_t request;
} service = {.lock = PTHREAD_MUTEX_INITIALIZER};

/* Only the worker accesses the UART, the current RUN and the clocks. */
typedef struct {
    rv_uart_t uart;
    eb521_parser_t parser;
    eb521_plan_t run;
    request_t last;
    uint8_t sequence;
    int16_t pan, pitch;
    bool online, homing, ready, need_move, opening, need_home_move, phase_failed;
    bool power_sent, power_wait, power_target, last_tx_power;
    uint64_t query_deadline, next_probe, run_deadline, nod_at, next_tx;
    uint64_t power_deadline, next_power, power_expiry, shutdown_deadline;
} worker_t;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void home(worker_t *w) {
    w->homing = true;
    w->ready = w->opening = w->need_move = w->need_home_move = false;
    /* A previous RUN may still cross zero. Its deadline bounds resampling. */
    w->run.id = 0;
    /* GET_POS has no request ID. Retire any prior reply window completely. */
    w->next_probe = w->query_deadline;
    w->query_deadline = 0;
}

static void apply(worker_t *w, request_t r, uint64_t now) {
    const request_t old = w->last;
    w->last = r;
    bool motion = r.settings.motion_enabled;
    if (r.stopping && !old.stopping) {
        w->shutdown_deadline = now + SHUTDOWN_MS;
        if ((motion || old.settings.motion_enabled || w->run.id) && w->online)
            home(w);
        w->next_power = 0;
        return;
    }
    if (r.stopping)
        return;
    if (r.settings.charge_enabled != old.settings.charge_enabled)
        w->next_power = 0;
    if (motion != old.settings.motion_enabled || (motion && old.session != r.session)) {
        w->phase_failed = false;
        home(w);
        if (!motion && !w->online)
            w->homing = false;
    } else if (motion && r.active && (!old.active || old.phase != r.phase)) {
        w->phase_failed = false;
        w->opening = !old.active && w->ready && r.phase == RV1126B_GIMBAL_NEUTRAL;
        w->need_move = true;
        w->nod_at = now + NOD_MS;
    }
}

static void centered(worker_t *w, uint64_t now) {
    w->homing = w->need_home_move = false;
    w->ready = w->last.settings.motion_enabled && !w->last.stopping;
    w->need_move = w->ready && w->last.active;
    w->nod_at = now + NOD_MS;
    w->next_probe = now + PROBE_MS;
    w->run_deadline = 0;
}

static void receive_reply(worker_t *w, const eb521_reply_t *reply, uint64_t now) {
    if (reply->command == EB521_POS_REPLY) {
        if (!w->query_deadline || now > w->query_deadline)
            return;
        w->query_deadline = 0;
        if (!w->online)
            fprintf(stdout, "Gimbal: EB521 link established\n");
        w->online = true;
        w->pan = reply->pan;
        w->pitch = reply->pitch;
        w->next_probe = now + PROBE_MS;
        if (w->homing) {
            if (w->pan || w->pitch)
                w->need_home_move = true;
            else if (now < w->run_deadline)
                w->next_probe = now + 100;
            else
                centered(w, now);
        }
        return;
    }
    if (reply->command == EB521_CHARGE_REPLY) {
        if (!w->power_wait || now > w->power_deadline)
            return;
        w->power_wait = false;
        if (!reply->state && !w->power_target)
            w->power_sent = false;
        else if (reply->state)
            fprintf(stderr, "Gimbal: power command rejected\n");
        return;
    }
    if (!eb521_matches(&w->run, reply) || now > w->run_deadline)
        return;
    if (reply->state == EB521_RUNNING) {
        w->pan = reply->pan;
        w->pitch = reply->pitch;
        return;
    }
    w->run.id = 0;
    if (reply->state != EB521_DONE) {
        fprintf(stderr, "Gimbal: RUN failed (state=%u reason=%u)\n", reply->state, reply->reason);
        w->phase_failed = true;
        home(w);
        w->next_probe = now + 1000;
        return;
    }
    w->pan = reply->pan;
    w->pitch = reply->pitch;
    w->run_deadline = 0;
    w->next_probe = now + PROBE_MS;
    if (w->homing)
        centered(w, now);
    else if (w->last.active && w->last.phase == RV1126B_GIMBAL_SPEAKING)
        w->need_move = true;
}

static int send_frame(worker_t *w, const uint8_t *frame, size_t length, bool power) {
    if (!length || rv_uart_send(&w->uart, frame, length) < 0)
        return -1;
    w->last_tx_power = power;
    /* 10 bits/byte. The cross-command guard starts after the last stop bit. */
    w->next_tx = now_ms() + (length * 10000 + 115199) / 115200 + GUARD_MS;
    return 0;
}

static int move(worker_t *w, eb521_motion_t kind, uint64_t now) {
    uint8_t data[EB521_FRAME_MAX];
    eb521_plan_t plan;
    if (++w->sequence == 0)
        ++w->sequence;
    const size_t size = eb521_takeover(data, kind, w->sequence, w->pan, w->pitch,
                                       w->run.id ? &w->run : NULL, &plan);
    if (send_frame(w, data, size, false) < 0)
        return -1;
    w->run = plan;
    w->run_deadline = now + (kind == EB521_HOME ? 900 : plan.duration_ms + 1000);
    w->need_move = w->need_home_move = w->opening = false;
    return 0;
}

static int schedule(worker_t *w, uint64_t now) {
    bool charge = w->last.settings.charge_enabled && !w->last.stopping;
    if (w->power_wait && now >= w->power_deadline)
        w->power_wait = false;
    if (now >= w->power_expiry)
        w->power_sent = false;
    if (w->run.id && now >= w->run_deadline) {
        w->phase_failed = true;
        home(w);
    }
    if (w->query_deadline && now >= w->query_deadline) {
        w->online = w->ready = false;
        w->query_deadline = 0;
        if (w->last.settings.motion_enabled)
            home(w);
        w->next_probe = now + 750;
    }
    uint8_t frame[EB521_FRAME_MAX];
    if (!w->power_wait && now >= w->next_power && (charge ? w->online : w->power_sent)) {
        if (!w->last_tx_power && now < w->next_tx)
            return 0;
        size_t n = eb521_charge(frame, charge);
        if (send_frame(w, frame, n, true) < 0)
            return -1;
        w->power_target = charge;
        w->power_wait = true;
        w->power_deadline = now + QUERY_MS;
        w->next_power = now_ms() + (charge ? POWER_MS : QUERY_MS);
        if (charge) {
            w->power_sent = true;
            w->power_expiry = now + 3000;
        }
        return 0;
    }
    if ((w->last_tx_power && now < w->next_tx) || w->query_deadline)
        return 0;
    if (w->need_home_move)
        return move(w, EB521_HOME, now);
    if (w->ready && w->last.active && !w->last.stopping && !w->phase_failed) {
        rv1126b_gimbal_phase_t phase = w->last.phase;
        if (w->opening)
            return move(w, EB521_OPENING, now);
        if (w->need_move) {
            if (phase == RV1126B_GIMBAL_SPEAKING)
                return move(w, EB521_SPEAKING, now);
            if (phase == RV1126B_GIMBAL_THINKING)
                return move(w, EB521_THINKING, now);
            w->need_move = false;
            if (w->run.id || w->pan || w->pitch)
                return move(
                    w, phase == RV1126B_GIMBAL_LISTENING ? EB521_LISTENING_CENTER : EB521_NEUTRAL,
                    now);
        }
        if (phase == RV1126B_GIMBAL_LISTENING && !w->run.id && now >= w->nod_at) {
            w->nod_at = now + NOD_MS;
            return move(w, EB521_LISTENING, now);
        }
    }
    /* Idle probes detect hot-plug without depending on power heartbeats.
     * An in-flight RUN is governed by its own duration, not an idle timer. */
    if (!w->run.id && now >= w->next_probe &&
        (w->homing || w->last.settings.motion_enabled || charge)) {
        size_t n = eb521_get_pos(frame);
        if (send_frame(w, frame, n, false) < 0)
            return -1;
        w->query_deadline = now + QUERY_MS;
    }
    return 0;
}

static void *worker(void *unused) {
    (void)unused;
    worker_t w = {.uart.fd = -1};
    uint64_t reopen = 0;
    unsigned int candidate = 0;
    bool automatic = !strcmp(service.device, "auto");
    for (;;) {
        uint64_t now = now_ms();
        pthread_mutex_lock(&service.lock);
        service.request.settings.ready = w.ready;
        request_t r = service.request;
        pthread_mutex_unlock(&service.lock);
        apply(&w, r, now);
        if (r.settings.pending) {
            int result = gimbal_save(service.directory, r.settings.motion_enabled,
                                     r.settings.charge_enabled);
            pthread_mutex_lock(&service.lock);
            service.request.settings.pending = false;
            service.request.settings.save_failed = result != 0;
            pthread_mutex_unlock(&service.lock);
            continue;
        }
        if (r.stopping && ((!w.online && !w.power_sent) || now >= w.shutdown_deadline ||
                           (!w.homing && !w.power_sent)))
            break;
        if (w.uart.fd < 0) {
            if (now < reopen ||
                (!r.settings.motion_enabled && !r.settings.charge_enabled && !w.homing)) {
                const struct timespec pause = {.tv_nsec = 50000000};
                nanosleep(&pause, NULL);
                continue;
            }
            static const char *const ports[] = {RV1126B_BOARD_GIMBAL_FIRST,
                                                RV1126B_BOARD_GIMBAL_SECOND};
            const char *device = automatic ? ports[candidate++ % 2] : service.device;
            if (rv_uart_open(&w.uart, device) < 0) {
                reopen = now + 1000;
                continue;
            }
            w.parser = (eb521_parser_t){0};
            w.next_probe = 0;
        }
        bool probe_timed_out = w.query_deadline && now >= w.query_deadline;
        bool failed = schedule(&w, now) < 0;
        if (!failed && !(automatic && probe_timed_out && !w.power_sent)) {
            uint8_t bytes[128];
            int n = rv_uart_receive(&w.uart, bytes, sizeof bytes, 20);
            if (n >= 0) {
                eb521_reply_t reply;
                for (int i = 0; i < n; ++i)
                    if (eb521_feed(&w.parser, bytes[i], &reply))
                        receive_reply(&w, &reply, now_ms());
                continue;
            }
        }
        rv_uart_close(&w.uart);
        reopen = now_ms() + 750;
        /* A lease on a disconnected board will expire. Never send a stop
         * intended for the old link on a newly probed port. */
        w.power_sent = false;
        w.online = w.ready = w.power_wait = false;
        w.query_deadline = 0;
        if (r.settings.motion_enabled)
            home(&w);
        else
            w.homing = w.need_home_move = false;
    }
    rv_uart_close(&w.uart);
    return NULL;
}

int rv1126b_gimbal_start(const char *device, const char *directory) {
    if (!device || !*device || !directory || service.request.settings.available)
        return -1;
    if (!strcmp(device, "none"))
        return 0;
    int fd = open(directory, O_DIRECTORY | O_CLOEXEC | O_RDONLY | O_NOFOLLOW);
    if (fd < 0)
        return -1;
    struct stat st;
    if (fstat(fd, &st) || st.st_uid != geteuid() || (st.st_mode & 07777) != 0700) {
        close(fd);
        return -1;
    }
    service.directory = fd;
    service.device = device;
    service.request = (request_t){0};
    rv1126b_gimbal_status_t *settings = &service.request.settings;
    settings->save_failed =
        gimbal_load(fd, &settings->motion_enabled, &settings->charge_enabled) < 0;
    settings->available = true;
    if (pthread_create(&service.thread, NULL, worker, NULL)) {
        settings->available = false;
        close(fd);
        return -1;
    }
    return 0;
}

void rv1126b_gimbal_stop(void) {
    pthread_mutex_lock(&service.lock);
    bool started = service.request.settings.available;
    service.request.stopping = true;
    pthread_mutex_unlock(&service.lock);
    if (!started)
        return;
    pthread_join(service.thread, NULL);
    close(service.directory);
    pthread_mutex_lock(&service.lock);
    service.request = (request_t){0};
    pthread_mutex_unlock(&service.lock);
}

void rv1126b_gimbal_dialogue(bool active, rv1126b_gimbal_phase_t phase) {
    pthread_mutex_lock(&service.lock);
    if (service.request.settings.available && !service.request.stopping) {
        if (!active && service.request.active)
            ++service.request.session;
        service.request.active = active;
        service.request.phase = active ? phase : RV1126B_GIMBAL_NEUTRAL;
    }
    pthread_mutex_unlock(&service.lock);
}

rv1126b_gimbal_status_t rv1126b_gimbal_status(void) {
    pthread_mutex_lock(&service.lock);
    rv1126b_gimbal_status_t status = service.request.settings;
    pthread_mutex_unlock(&service.lock);
    return status;
}

int rv1126b_gimbal_configure(bool motion, bool charge) {
    pthread_mutex_lock(&service.lock);
    rv1126b_gimbal_status_t *settings = &service.request.settings;
    bool accepted = settings->available && !settings->pending && !service.request.stopping;
    if (accepted) {
        settings->motion_enabled = motion;
        settings->charge_enabled = charge;
        settings->pending = true;
        settings->save_failed = false;
    }
    pthread_mutex_unlock(&service.lock);
    return accepted ? 0 : -1;
}
