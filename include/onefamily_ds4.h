#ifndef ONEFAMILY_DS4_H
#define ONEFAMILY_DS4_H

// Settings of the original DualShock 4, for games: /data/onefamily/dualshock4.ini
// The Companion App writes the file, the GoldHEN plugin onefamily_dualshock4.prx reads and applies it.
// Shared by both and by the tests, so the app shows exactly what a game gets.
//
//   enabled = 1
//   [all]                  every user without own settings
//   r2 = none
//   [0x10000001]           one PS4 user
//   left_deadzone = 12     percent, like right_deadzone, l2_deadzone, r2_deadzone and vibration

#include <orbis/Pad.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OF_DS4_FILE         "/data/onefamily/dualshock4.ini"
#define OF_DS4_USER_FILE    "/user/data/onefamily/dualshock4.ini"
#define OF_DS4_MAX          17      // [all] and 16 users, as many as a PS4 can have
#define OF_DS4_MAX_FILE     8192
#define OF_DS4_BUTTONS      16

typedef struct {
    int32_t  user_id;               // 0 = all users
    uint8_t  left, right, l2, r2;   // deadzones, percent
    uint8_t  vibration;             // percent
    uint32_t to[OF_DS4_BUTTONS];    // what each button of OF_DS4_NAMES does, 0 = nothing
} OfDs4Settings;

typedef struct {
    int enabled;
    int count;                      // at least 1: s[0] is always "all users"
    OfDs4Settings s[OF_DS4_MAX];
} OfDs4Config;

// Games never see PS and Share: the PS4 keeps them
static const struct { const char *name; uint32_t bit; } OF_DS4_NAMES[OF_DS4_BUTTONS] = {
    { "cross", ORBIS_PAD_BUTTON_CROSS }, { "circle", ORBIS_PAD_BUTTON_CIRCLE }, { "square", ORBIS_PAD_BUTTON_SQUARE },
    { "triangle", ORBIS_PAD_BUTTON_TRIANGLE }, { "l1", ORBIS_PAD_BUTTON_L1 }, { "r1", ORBIS_PAD_BUTTON_R1 },
    { "l2", ORBIS_PAD_BUTTON_L2 }, { "r2", ORBIS_PAD_BUTTON_R2 }, { "l3", ORBIS_PAD_BUTTON_L3 }, { "r3", ORBIS_PAD_BUTTON_R3 },
    { "options", ORBIS_PAD_BUTTON_OPTIONS }, { "touchpad", ORBIS_PAD_BUTTON_TOUCH_PAD },
    { "up", ORBIS_PAD_BUTTON_UP }, { "down", ORBIS_PAD_BUTTON_DOWN }, { "left", ORBIS_PAD_BUTTON_LEFT }, { "right", ORBIS_PAD_BUTTON_RIGHT }
};

static inline void of_ds4_defaults(OfDs4Settings *s, int32_t user_id) {
    memset(s, 0, sizeof(*s));
    s->user_id = user_id;
    s->vibration = 100;
    for (int i = 0; i < OF_DS4_BUTTONS; i++) s->to[i] = OF_DS4_NAMES[i].bit;
}

// The settings of this user only, NULL = none of its own
static inline OfDs4Settings *of_ds4_own(const OfDs4Config *c, int32_t user_id) {
    for (int i = 1; i < c->count; i++) {
        if (c->s[i].user_id == user_id) return (OfDs4Settings *)&c->s[i];
    }
    return NULL;
}

// Its own settings, a copy of "all users" when it has none yet. NULL = no space
static inline OfDs4Settings *of_ds4_add(OfDs4Config *c, int32_t user_id) {
    if (user_id == 0) return &c->s[0];
    OfDs4Settings *s = of_ds4_own(c, user_id);
    if (s || c->count >= OF_DS4_MAX) return s;
    s = &c->s[c->count++];
    *s = c->s[0];
    s->user_id = user_id;
    return s;
}

static inline void of_ds4_remove(OfDs4Config *c, int32_t user_id) {
    OfDs4Settings *s = of_ds4_own(c, user_id);
    if (s) *s = c->s[--c->count];
}

static inline char *of_ds4_trim(char *text) {
    while (*text == ' ' || *text == '\t' || *text == '\r') text++;
    size_t n = strlen(text);
    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t' || text[n - 1] == '\r')) text[--n] = '\0';
    return text;
}

static inline int of_ds4_button(const char *name) {
    for (int i = 0; i < OF_DS4_BUTTONS; i++) {
        if (strcmp(name, OF_DS4_NAMES[i].name) == 0) return i;
    }
    return -1;
}

static inline uint8_t of_ds4_percent(const char *value, int max) {
    long n = strtol(value, NULL, 10);
    return (uint8_t)(n < 0 ? 0 : n > max ? max : n);
}

// Changes "text". Lines that it does not know are skipped
static inline void of_ds4_parse(OfDs4Config *c, char *text) {
    memset(c, 0, sizeof(*c));
    c->count = 1;
    of_ds4_defaults(&c->s[0], 0);
    OfDs4Settings *s = NULL, ignored;
    for (char *line = text, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        line = of_ds4_trim(line);
        if (*line == '[') {
            int all = strncmp(line, "[all]", 5) == 0;
            int32_t user = all ? 0 : (int32_t)strtoul(line + 1, NULL, 16);
            s = all ? &c->s[0] : user == 0 ? NULL : of_ds4_own(c, user);
            if (!s && user != 0 && c->count < OF_DS4_MAX) s = &c->s[c->count++];
            if (!s) s = &ignored;
            of_ds4_defaults(s, user);
            continue;
        }
        char *value = strchr(line, '=');
        if (*line == '#' || *line == ';' || !value) continue;
        *value++ = '\0';
        line = of_ds4_trim(line);
        value = of_ds4_trim(value);
        if (!s) {
            if (strcmp(line, "enabled") == 0) c->enabled = strtol(value, NULL, 10) != 0;
            continue;
        }
        int button = of_ds4_button(line), to = of_ds4_button(value);
        if (button >= 0 && (to >= 0 || strcmp(value, "none") == 0)) s->to[button] = to >= 0 ? OF_DS4_NAMES[to].bit : 0;
        else if (strcmp(line, "left_deadzone") == 0) s->left = of_ds4_percent(value, 90);
        else if (strcmp(line, "right_deadzone") == 0) s->right = of_ds4_percent(value, 90);
        else if (strcmp(line, "l2_deadzone") == 0) s->l2 = of_ds4_percent(value, 90);
        else if (strcmp(line, "r2_deadzone") == 0) s->r2 = of_ds4_percent(value, 90);
        else if (strcmp(line, "vibration") == 0) s->vibration = of_ds4_percent(value, 100);
    }
}

// Returns the length, 0 = too long
static inline int of_ds4_print(const OfDs4Config *c, char *out, int size) {
    int n = snprintf(out, (size_t)size, "# DualShock 4 in games. Written by the OneFamily app\nenabled = %d\n", c->enabled ? 1 : 0);
    #define OF_DS4_ADD(...) do { if (n < size) n += snprintf(out + n, (size_t)(size - n), __VA_ARGS__); } while (0)
    for (int i = 0; i < c->count; i++) {
        const OfDs4Settings *s = &c->s[i];
        if (s->user_id == 0) OF_DS4_ADD("[all]\n");
        else OF_DS4_ADD("[0x%08X]\n", (unsigned)s->user_id);
        if (s->left) OF_DS4_ADD("left_deadzone = %d\n", s->left);
        if (s->right) OF_DS4_ADD("right_deadzone = %d\n", s->right);
        if (s->l2) OF_DS4_ADD("l2_deadzone = %d\n", s->l2);
        if (s->r2) OF_DS4_ADD("r2_deadzone = %d\n", s->r2);
        if (s->vibration != 100) OF_DS4_ADD("vibration = %d\n", s->vibration);
        for (int b = 0; b < OF_DS4_BUTTONS; b++) {
            if (s->to[b] == OF_DS4_NAMES[b].bit) continue;
            int to = -1;
            for (int t = 0; t < OF_DS4_BUTTONS; t++) if (s->to[b] == OF_DS4_NAMES[t].bit) to = t;
            OF_DS4_ADD("%s = %s\n", OF_DS4_NAMES[b].name, to >= 0 ? OF_DS4_NAMES[to].name : "none");
        }
    }
    #undef OF_DS4_ADD
    return n < size ? n : 0;
}

// The rest of the way is stretched, so slow movements stay possible
static inline uint8_t of_ds4_stick(uint8_t value, int percent) {
    int v = (int)value - 128, full = v < 0 ? 128 : 127, zone = 127 * percent / 100, a = v < 0 ? -v : v;
    if (percent == 0) return value;
    if (a <= zone) return 128;
    a = (a - zone) * full / (full - zone);
    return (uint8_t)(128 + (v < 0 ? -a : a));
}

static inline uint8_t of_ds4_trigger(uint8_t value, int percent) {
    int zone = 255 * percent / 100;
    if (percent == 0) return value;
    if (value <= zone) return 0;
    int v = (value - zone) * 255 / (255 - zone);
    return (uint8_t)(v > 0 ? v : 1);
}

static inline void of_ds4_apply(const OfDs4Settings *s, OrbisPadData *d) {
    if (d->buttons & 0x80000000u) return;   // a PS4 menu is open: the game gets nothing anyway
    d->leftStick.x = of_ds4_stick(d->leftStick.x, s->left);
    d->leftStick.y = of_ds4_stick(d->leftStick.y, s->left);
    d->rightStick.x = of_ds4_stick(d->rightStick.x, s->right);
    d->rightStick.y = of_ds4_stick(d->rightStick.y, s->right);

    uint8_t l2 = of_ds4_trigger(d->analogButtons.l2, s->l2), r2 = of_ds4_trigger(d->analogButtons.r2, s->r2);
    uint32_t in = d->buttons, known = 0, out = 0;
    if (s->l2 && l2 == 0) in &= ~(uint32_t)ORBIS_PAD_BUTTON_L2;
    if (s->r2 && r2 == 0) in &= ~(uint32_t)ORBIS_PAD_BUTTON_R2;

    // Every button sees the original state, so two can be swapped. L2 and R2 are analog too: the value follows the button
    uint8_t new_l2 = 0, new_r2 = 0;
    for (int i = 0; i < OF_DS4_BUTTONS; i++) {
        uint32_t bit = OF_DS4_NAMES[i].bit, to = s->to[i];
        uint8_t value = bit == ORBIS_PAD_BUTTON_L2 ? l2 : bit == ORBIS_PAD_BUTTON_R2 ? r2 : (in & bit) ? 255 : 0;
        known |= bit;
        if (in & bit) out |= to;
        if (to == ORBIS_PAD_BUTTON_L2 && value > new_l2) new_l2 = value;
        if (to == ORBIS_PAD_BUTTON_R2 && value > new_r2) new_r2 = value;
    }
    d->buttons = (in & ~known) | out;
    d->analogButtons.l2 = new_l2;
    d->analogButtons.r2 = new_r2;
}

#endif
