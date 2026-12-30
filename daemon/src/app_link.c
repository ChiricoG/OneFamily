/*
 * Link with the Companion App: the list of controllers, and "press the button you want".
 */

#include "app_link.h"
#include "config.h"
#include "bt_driver.h"
#include "generic_hid.h"
#include "kbm.h"
#include "onefamily_kbm.h"
#include "log.h"
#include "vpad.h"
#include "daemon_syscalls.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const DIRS[2] = { "/data/onefamily/", "/user/data/onefamily/" };

static bool write_file(const char *name, const char *text, int len) {
    bool ok = false;
    for (int i = 0; i < 2; i++) {
        char path[96];
        snprintf(path, sizeof(path), "%s%s", DIRS[i], name);
        int fd = daemon_sys_open(path, 0x0001 | 0x0200 | 0x0400 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
        if (fd < 0) continue;
        if (daemon_sys_write(fd, text, (size_t)len) == len) ok = true;
        daemon_sys_close(fd);
    }
    return ok;
}

/* ---- List of controllers ---- */

typedef struct {
    char text[4096];
    int len;
} StatusText;

static void add(StatusText *s, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(s->text + s->len, sizeof(s->text) - (size_t)s->len, fmt, args);
    va_end(args);
    if (n > 0) s->len += n;
    if (s->len >= (int)sizeof(s->text)) s->len = (int)sizeof(s->text) - 1;
}

void app_link_write_status(void) {
    static StatusText last, now;
    AppLinkPad pads[APP_LINK_MAX_PADS];
    int count = usb_driver_app_pads(pads, 0, APP_LINK_MAX_PADS);
    count = bt_driver_app_pads(pads, count, APP_LINK_MAX_PADS);

    AppLinkBluetooth bt;
    memset(&bt, 0, sizeof(bt));
    bt_driver_app_state(&bt);

    KbmAppState kbm;
    kbm_app_state(&kbm);
    bool kbm_pad = kbm.slot >= 0;

    now.len = 0;
    add(&now, "format = 2\nfw_bcd = 0x%04X\nexperimental_extended = %d\n"
              "bluetooth_ready = %d\nbluetooth_search = %d\nswitch_pro_bluetooth = %d\nextended_verified = %d\npairing_fix = %d\n"
              "guide_action = %d\nback_action = %d\nswap_triggers = %d\nswitch_positional = %d\nmute_touchpad = %d\n",
        bt.fw_bcd, bt.experimental, bt.bluetooth, bt.search, bt.switch_pro, bt.verified, bt.pairing_fix, (int)g_daemon_config.guide_action, (int)g_daemon_config.back_button_action,
        g_daemon_config.swap_triggers_bumpers ? 1 : 0, g_daemon_config.switch_positional ? 1 : 0,
        g_daemon_config.dualsense_mute_action == 1);
    add(&now, "kbm_keyboard = %d\nkbm_mouse = %d\nkbm_ready = %d\nkbm_failed = %d\nkbm_slot = %d\nkbm_player = %d\nkbm_paused = %d\nkbm_driving = %d\n",
        kbm.keyboard, kbm.mouse, kbm.ready, kbm.failed, kbm_pad ? kbm.slot + 1 : 0, kbm_pad ? vpad_get_assigned_slot_num(kbm.slot) : 0, kbm.paused, kbm.driving);
    // The DualShock 4 plugin looks for this line: the settings of the original controller are not for this user
    if (kbm_pad) add(&now, "user_id = 0x%08X\n", (unsigned)vpad_get_slot_user_id(kbm.slot));
    // Pads in use first, in the order of the virtual pads
    for (int slot = 0; slot <= VPAD_MAX_SLOTS; slot++) {
        for (int i = 0; i < count; i++) {
            const AppLinkPad *p = &pads[i];
            bool used = p->slot >= 0 && p->slot < VPAD_MAX_SLOTS;
            if ((used ? p->slot : VPAD_MAX_SLOTS) != slot) continue;
            add(&now, "[pad]\nslot = %d\nplayer = %d\nuser_id = 0x%08X\nuser = %s\ntype = %s\nname = %s\nvid = 0x%04X\npid = 0x%04X\n"
                      "bluetooth = %d\nbattery = %d\ncharging = %d\nextended = %d\ncapacity_unsupported = %d\n"
                      "silent = %d\nwait_cross = %d\nmotion = %d\nvibration = %d\n",
                used ? slot + 1 : 0, used ? vpad_get_assigned_slot_num(slot) : 0,
                used ? (unsigned)vpad_get_slot_user_id(slot) : 0u, used ? vpad_get_slot_user(slot) : "",
                p->type, p->name, p->vid, p->pid, p->bluetooth, p->battery, p->charging, p->extended,
                p->capacity_unsupported, p->silent, p->wait_cross, p->motion, p->vibration);
            if (p->extras) add(&now, "extras = %s\n", p->extras);
            if (p->model_unknown) add(&now, "model_unknown = 1\n");
            if (p->button_defaults) {
                add(&now, "nbuttons = %d\nbuiltin = %d\naxis_l2 = %d\naxis_r2 = %d\n",
                    p->nbuttons, p->builtin_map, p->axis_l2, p->axis_r2);
                add(&now, "defaults = ");
                for (int b = 0; b < p->nbuttons; b++) add(&now, b ? ",%s" : "%s", generic_hid_button_name(p->button_defaults[b]));
                add(&now, "\n");
            }
        }
    }
    add(&now, "end = 1\n"); // the app ignores a file that is still being written

    if (now.len == last.len && memcmp(now.text, last.text, (size_t)now.len) == 0) return;
    if (write_file("onefamily.status", now.text, now.len)) last = now;
}

/* ---- Press the button you want ---- */

#define LEARN_TIMEOUT_US  6000000ULL // the app gives up after 5 s
#define RELEASE_LIMIT_US  3000000ULL // a button that never comes up must not block the controller

static enum { LEARN_OFF, LEARN_WAIT, LEARN_RELEASE } s_learn;
static int s_learn_slot, s_learn_id;
static uint64_t s_learn_until_us;
static uint32_t s_learn_ignored;            // already down when the app asked
static uint32_t s_pressed[VPAD_MAX_SLOTS];  // last known state

void app_link_answer(int id, int value) {
    char text[32];
    int len = snprintf(text, sizeof(text), "%d %d\n", id, value);
    write_file("onefamily.learned", text, len);
}

void app_link_input(int slot, uint32_t pressed) {
    if (slot < 0 || slot >= VPAD_MAX_SLOTS) return;
    s_pressed[slot] = pressed;
    if (s_learn == LEARN_OFF || slot != s_learn_slot) return;
    s_learn_ignored &= pressed;
    uint32_t fresh = pressed & ~s_learn_ignored;
    if (s_learn == LEARN_RELEASE) {
        if (!fresh) s_learn = LEARN_OFF;
        return;
    }
    if (!fresh) return;

    int button = 1;
    while (!(fresh & 1)) { fresh >>= 1; button++; }
    app_link_answer(s_learn_id, button);
    daemon_log(LOG_LEVEL_INFO, "Companion App: button %d pressed on virtual pad %d", button, slot + 1);
    s_learn = LEARN_RELEASE;
    s_learn_until_us = daemon_sys_time_us() + RELEASE_LIMIT_US;
}

bool app_link_is_muted(int slot) {
    return s_learn != LEARN_OFF && slot == s_learn_slot;
}

void app_link_poll_learn(uint64_t now_us) {
    if (s_learn != LEARN_OFF && (now_us >= s_learn_until_us || !vpad_slot_is_active(s_learn_slot))) s_learn = LEARN_OFF;

    char path[96], text[32] = { 0 };
    int n = 0;
    for (int i = 0; i < 2 && n <= 0; i++) {
        snprintf(path, sizeof(path), "%sonefamily.learn", DIRS[i]);
        int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
        if (fd < 0) continue;
        n = daemon_sys_read(fd, text, sizeof(text) - 1);
        daemon_sys_close(fd);
    }
    if (n <= 0 || !strchr(text, '\n')) return; // no request, or still being written
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "%sonefamily.learn", DIRS[i]);
        daemon_sys_unlink(path);
    }

    char *next = NULL;
    int id = (int)strtol(text, &next, 10), slot = (int)strtol(next, NULL, 10) - 1;
    s_learn = LEARN_OFF;
    kbm_learn_cancel();
    if (slot == OF_KBM_LEARN_SLOT - 1) kbm_learn(id);
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !vpad_slot_is_active(slot)) return;
    s_learn = LEARN_WAIT;
    s_learn_id = id;
    s_learn_slot = slot;
    s_learn_ignored = s_pressed[slot];
    s_learn_until_us = now_us + LEARN_TIMEOUT_US;
}
