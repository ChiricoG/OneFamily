/*
 * Link with the Companion App: the list of controllers, and "press the button you want".
 */

#include "app_link.h"
#include "usb_pair.h"
#include "ble_search.h"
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
    char text[5120];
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
    add(&now, "format = 2\nfw_bcd = 0x%04X\nextended_state = %d\n"
              "bluetooth_ready = %d\nbluetooth_search = %d\nmore_bluetooth = %d\nmore_setting = %d\nbluetooth_both = %d\nlow_energy = %d\ndualsense_edge = %d\npairing_fix = %d\naudio_state = %d\ncable_pairing = %d\n"
              "guide_action = %d\nback_action = %d\nswap_triggers = %d\nswitch_positional = %d\nmute_touchpad = %d\n",
        bt.fw_bcd, bt.extended, bt.bluetooth, bt.search, bt.more, bt.more_setting, bt.both, bt.low_energy, bt.edge, bt.pairing_fix, bt.audio, usb_pair_app_state(), (int)g_daemon_config.guide_action, (int)g_daemon_config.back_button_action,
        g_daemon_config.swap_triggers_bumpers ? 1 : 0, g_daemon_config.switch_positional ? 1 : 0,
        g_daemon_config.dualsense_mute_action == 1);
    add(&now, "kbm_keyboard = %d\nkbm_mouse = %d\nkbm_ready = %d\nkbm_failed = %d\nkbm_slot = %d\nkbm_player = %d\nkbm_paused = %d\nkbm_driving = %d\n",
        kbm.keyboard, kbm.mouse, kbm.ready, kbm.failed, kbm_pad ? kbm.slot + 1 : 0, kbm_pad ? vpad_get_assigned_slot_num(kbm.slot) : 0, kbm.paused, kbm.driving);
    BleSearchState ble;
    ble_search_app_state(&ble);
    add(&now, "ble_state = %d\nble_id = %d\nble_seconds = %d\nble_others = %d\nble_stopped = %d\n", ble.state, ble.id, ble.seconds, ble.others, ble.stopped);
    for (int i = 0; i < ble.count; i++) {
        add(&now, "ble_pad = %d %s\n", ble.pads[i].signal, ble.pads[i].name);
        add(&now, "ble_pick = %d\n", ble.pads[i].can_connect ? ble.pads[i].pick : 0);
    }
    if (ble.link) add(&now, "ble_link = %d\nble_link_error = %d\nble_unsaved = %d\nble_player = %d\n", ble.link, ble.link_error, ble.unsaved,
        ble.slot >= 0 ? vpad_get_assigned_slot_num(ble.slot) : 0);
    // The DualShock 4 plugin looks for this line: the settings of the original controller are not for this user
    if (kbm_pad) add(&now, "user_id = 0x%08X\n", (unsigned)vpad_get_slot_user_id(kbm.slot));
    // Pads in use first, in the order of the virtual pads
    for (int slot = 0; slot <= VPAD_MAX_SLOTS; slot++) {
        for (int i = 0; i < count; i++) {
            const AppLinkPad *p = &pads[i];
            bool used = p->slot >= 0 && p->slot < VPAD_MAX_SLOTS;
            if ((used ? p->slot : VPAD_MAX_SLOTS) != slot) continue;
            add(&now, "[pad]\nslot = %d\nplayer = %d\nuser_id = 0x%08X\nuser = %s\ntype = %s\nname = %s\nvid = 0x%04X\npid = 0x%04X\n"
                      "bluetooth = %d\nbattery = %d\ncharging = %d\nextended = %d\nextended_refused = %d\n"
                      "silent = %d\nwait_cross = %d\nmotion = %d\nvibration = %d\n",
                used ? slot + 1 : 0, used ? vpad_get_assigned_slot_num(slot) : 0,
                used ? (unsigned)vpad_get_slot_user_id(slot) : 0u, used ? vpad_get_slot_user(slot) : "",
                p->type, p->name, p->vid, p->pid, p->bluetooth, p->battery, p->charging, p->extended,
                p->extended_refused, p->silent, p->wait_cross, p->motion, p->vibration);
            if (p->extras) add(&now, "extras = %s\n", p->extras);
            if (p->model_unknown) add(&now, "model_unknown = 1\n");
            if (p->button_defaults) {
                add(&now, "nbuttons = %d\nbuiltin = %d\naxis_l2 = %d\naxis_r2 = %d\n",
                    p->nbuttons, p->builtin_map, p->axis_l2, p->axis_r2);
                add(&now, "axes = ");
                for (int a = 0, n = 0; a < APP_LINK_AXES; a++) if (p->axes & (1u << a)) add(&now, n++ ? ",%s" : "%s", generic_hid_axis_name(a));
                add(&now, "\nroles = ");
                for (int r = 0; r < 6; r++) add(&now, r ? ",%s" : "%s", generic_hid_axis_name(p->role_defaults[r]));
                add(&now, "\ndefaults = ");
                for (int b = 0; b < p->nbuttons; b++) add(&now, b ? ",%s" : "%s", generic_hid_button_name(p->button_defaults[b]));
                add(&now, "\n");
            }
        }
    }
    add(&now, "end = 1\n"); // the app ignores a file that is still being written

    if (now.len == last.len && memcmp(now.text, last.text, (size_t)now.len) == 0) return;
    if (write_file("onefamily.status", now.text, now.len)) last = now;
}

/* ---- Press the button you want, push the stick ---- */

#define LEARN_TIMEOUT_US  6000000ULL // the app gives up after 5 s
#define STICK_TIMEOUT_US 11000000ULL // the same for a stick: 10 s
#define RELEASE_LIMIT_US  3000000ULL // a button that never comes up must not block the controller

static enum { LEARN_OFF, LEARN_WAIT, LEARN_RELEASE } s_learn;
static int s_learn_slot, s_learn_id;
static uint64_t s_learn_until_us;
static uint32_t s_learn_ignored;            // already down when the app asked
static uint32_t s_pressed[VPAD_MAX_SLOTS];  // last known state

// A stick rests in the middle. A trigger rests at one end and only passes through the middle, so an axis counts when it
// was there for a moment before it moves away.
#define AXIS_CENTER       40                // from the middle: at rest
#define AXIS_PUSHED       64                // half of the way
#define AXIS_REST_US      80000ULL
static struct { int known; uint8_t value[APP_LINK_AXES]; } s_axes[VPAD_MAX_SLOTS];
static int s_learn_axis;                    // -1 = the app wants a button, 0 = any axis, others = not this one
static int s_axis_found;
static uint32_t s_axis_ready;               // was at rest
static uint64_t s_axis_rest_us[APP_LINK_AXES];

static int from_center(uint8_t v) { return v > 128 ? v - 128 : 128 - v; }

void app_link_answer(int id, int value) {
    char text[32];
    int len = snprintf(text, sizeof(text), "%d %d\n", id, value);
    write_file("onefamily.learned", text, len);
}

void app_link_input(int slot, uint32_t pressed) {
    if (slot < 0 || slot >= VPAD_MAX_SLOTS) return;
    s_pressed[slot] = pressed;
    if (s_learn == LEARN_OFF || slot != s_learn_slot) return;
    if (s_learn_axis >= 0) return;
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

void app_link_axes(int slot, int known, const uint8_t values[APP_LINK_AXES]) {
    if (slot < 0 || slot >= VPAD_MAX_SLOTS) return;
    uint8_t old[APP_LINK_AXES];
    memcpy(old, s_axes[slot].value, sizeof(old));
    s_axes[slot].known = known;
    memcpy(s_axes[slot].value, values, sizeof(old));
    if (s_learn == LEARN_OFF || slot != s_learn_slot || s_learn_axis < 0) return;
    if (s_learn == LEARN_RELEASE) {
        if (from_center(values[s_axis_found - 1]) <= AXIS_CENTER) s_learn = LEARN_OFF;
        return;
    }

    uint64_t now_us = daemon_sys_time_us();
    int best = -1;
    for (int a = 0; a < APP_LINK_AXES; a++) {
        if (!(known & (1 << a)) || a == s_learn_axis - 1) continue;
        bool was = from_center(old[a]) <= AXIS_CENTER, is = from_center(values[a]) <= AXIS_CENTER;
        if (was && now_us - s_axis_rest_us[a] >= AXIS_REST_US) s_axis_ready |= 1u << a;
        if (is && !was) {
            s_axis_ready &= ~(1u << a);
            s_axis_rest_us[a] = now_us;
        }
        if (!(s_axis_ready & (1u << a)) || from_center(values[a]) < AXIS_PUSHED) continue;
        if (best < 0 || from_center(values[a]) > from_center(values[best])) best = a;
    }
    if (best < 0) return;

    s_axis_found = best + 1;
    bool down = values[best] < 128;
    app_link_answer(s_learn_id, down ? -s_axis_found : s_axis_found);
    daemon_log(LOG_LEVEL_INFO, "Companion App: axis %s goes %s on virtual pad %d", generic_hid_axis_name(best), down ? "down" : "up", slot + 1);
    s_learn = LEARN_RELEASE;
    s_learn_until_us = now_us + RELEASE_LIMIT_US;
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
    int id = (int)strtol(text, &next, 10), slot = (int)strtol(next, &next, 10) - 1;
    const char *axis = strstr(next, "axis ");
    s_learn = LEARN_OFF;
    kbm_learn_cancel();
    if (slot == OF_KBM_LEARN_SLOT - 1) kbm_learn(id);
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !vpad_slot_is_active(slot)) return;
    s_learn = LEARN_WAIT;
    s_learn_id = id;
    s_learn_slot = slot;
    s_learn_ignored = s_pressed[slot];
    s_learn_until_us = now_us + (axis ? STICK_TIMEOUT_US : LEARN_TIMEOUT_US);
    s_learn_axis = axis ? (int)strtol(axis + 5, NULL, 10) : -1;
    if (s_learn_axis < -1) s_learn_axis = 0;
    s_axis_ready = 0;
    for (int a = 0; a < APP_LINK_AXES; a++) {
        s_axis_rest_us[a] = now_us;
        if (from_center(s_axes[slot].value[a]) <= AXIS_CENTER) s_axis_ready |= 1u << a; // not moving when the app asks
    }
}
