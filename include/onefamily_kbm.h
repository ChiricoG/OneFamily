#ifndef ONEFAMILY_KBM_H
#define ONEFAMILY_KBM_H

// Mouse and keyboard as one DualShock 4: settings (/data/onefamily/kbm.ini) and the conversion itself.
// Shared by the payload, the Companion App and the tests, so all of them agree on what a key does.
//
//   enabled = 1
//   speed = 10             1..20, 10 = normal
//   aim = 75               percent of the speed while L2 is held
//   cross = space          one key or mouse button per action, "none" = nothing

#include <math.h>
#include <orbis/Pad.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OF_KBM_FILE         "/data/onefamily/kbm.ini"
#define OF_KBM_USER_FILE    "/user/data/onefamily/kbm.ini"
#define OF_KBM_MAX_FILE     2048
#define OF_KBM_LEARN_SLOT   9       // "slot" of onefamily.learn for the mouse and the keyboard

// A key is its USB number (HID usage page 7). The mouse follows after the last one
enum {
    OF_KEY_NONE = 0, OF_MOUSE_LEFT = 0x100, OF_MOUSE_RIGHT, OF_MOUSE_MIDDLE, OF_MOUSE_BACK, OF_MOUSE_FORWARD,
    OF_WHEEL_UP, OF_WHEEL_DOWN, OF_KEY_COUNT
};

enum {
    KBM_FORWARD, KBM_BACK, KBM_LEFT, KBM_RIGHT, KBM_WALK, KBM_UP, KBM_DOWN, KBM_DLEFT, KBM_DRIGHT,
    KBM_CROSS, KBM_CIRCLE, KBM_SQUARE, KBM_TRIANGLE, KBM_L1, KBM_R1, KBM_L2, KBM_R2, KBM_L3,
    KBM_R3, KBM_OPTIONS, KBM_TOUCHPAD, KBM_SHARE, KBM_PS, KBM_DRIVE, KBM_PAUSE,
    KBM_ACTIONS
};

typedef struct {
    int enabled;
    int speed;              // 1..20
    int aim;                // percent
    int invert;             // up and down
    int deadzone;           // percent: the part of the stick that games ignore
    int smoothing;          // 0..3
    int aim_toggle;         // the L2 key: 0 = hold, 1 = press once
    uint16_t key[KBM_ACTIONS];
} OfKbmConfig;

static const struct { const char *name, *title; uint32_t bit; uint16_t key; } OF_KBM_ACTIONS[KBM_ACTIONS] = {
    { "forward", "Move forward", 0, 0x1A }, { "back", "Move back", 0, 0x16 }, { "left", "Move left", 0, 0x04 }, { "right", "Move right", 0, 0x07 },
    { "walk", "Walk slowly", 0, 0xE2 },
    { "dpad_up", "D-pad up", ORBIS_PAD_BUTTON_UP, 0x52 }, { "dpad_down", "D-pad down", ORBIS_PAD_BUTTON_DOWN, 0x51 },
    { "dpad_left", "D-pad left", ORBIS_PAD_BUTTON_LEFT, 0x50 }, { "dpad_right", "D-pad right", ORBIS_PAD_BUTTON_RIGHT, 0x4F },
    { "cross", "Cross", ORBIS_PAD_BUTTON_CROSS, 0x2C }, { "circle", "Circle", ORBIS_PAD_BUTTON_CIRCLE, 0xE0 },
    { "square", "Square", ORBIS_PAD_BUTTON_SQUARE, 0x15 }, { "triangle", "Triangle", ORBIS_PAD_BUTTON_TRIANGLE, 0x09 },
    { "l1", "L1", ORBIS_PAD_BUTTON_L1, 0x14 }, { "r1", "R1", ORBIS_PAD_BUTTON_R1, 0x08 },
    { "l2", "L2", ORBIS_PAD_BUTTON_L2, OF_MOUSE_RIGHT }, { "r2", "R2", ORBIS_PAD_BUTTON_R2, OF_MOUSE_LEFT },
    { "l3", "L3", ORBIS_PAD_BUTTON_L3, 0xE1 },
    { "r3", "R3", ORBIS_PAD_BUTTON_R3, 0x19 }, { "options", "Options", ORBIS_PAD_BUTTON_OPTIONS, 0x29 },
    { "touchpad", "Touchpad", ORBIS_PAD_BUTTON_TOUCH_PAD, 0x2B }, { "share", "Share", 0x01, 0x4D }, { "ps", "PS", 0x10000, 0x4A },
    { "drive", "Driving mode", 0, 0x44 }, { "pause", "Pause", 0, 0x45 }
};

// Names of the keys: in the file, on the screen
static const struct { uint16_t key; const char *name, *title; } OF_KEYS[] = {
    { 0x28, "enter", "Enter" }, { 0x29, "esc", "Esc" }, { 0x2A, "backspace", "Backspace" }, { 0x2B, "tab", "Tab" }, { 0x2C, "space", "Space" },
    { 0x2D, "minus", "Minus" }, { 0x2E, "equal", "Equals" }, { 0x2F, "bracket_left", "[" }, { 0x30, "bracket_right", "]" },
    { 0x31, "backslash", "\\" }, { 0x33, "semicolon", ";" }, { 0x34, "quote", "'" }, { 0x35, "grave", "Key below Esc" },
    { 0x36, "comma", "," }, { 0x37, "dot", "." }, { 0x38, "slash", "/" }, { 0x39, "caps_lock", "Caps Lock" }, { 0x46, "print", "Print" },
    { 0x49, "insert", "Insert" }, { 0x4A, "home", "Home" }, { 0x4B, "page_up", "Page Up" }, { 0x4C, "delete", "Delete" },
    { 0x4D, "end", "End" }, { 0x4E, "page_down", "Page Down" }, { 0x4F, "arrow_right", "Arrow right" }, { 0x50, "arrow_left", "Arrow left" },
    { 0x51, "arrow_down", "Arrow down" }, { 0x52, "arrow_up", "Arrow up" }, { 0x54, "pad_slash", "Pad /" }, { 0x55, "pad_star", "Pad *" },
    { 0x56, "pad_minus", "Pad -" }, { 0x57, "pad_plus", "Pad +" }, { 0x58, "pad_enter", "Pad Enter" }, { 0x63, "pad_dot", "Pad ." },
    { 0x64, "iso", "Next to Shift" },
    { 0xE0, "ctrl", "Left Ctrl" }, { 0xE1, "shift", "Left Shift" }, { 0xE2, "alt", "Left Alt" }, { 0xE4, "right_ctrl", "Right Ctrl" },
    { 0xE5, "right_shift", "Right Shift" }, { 0xE6, "right_alt", "Right Alt" },
    { OF_MOUSE_LEFT, "mouse_left", "Mouse left" }, { OF_MOUSE_RIGHT, "mouse_right", "Mouse right" }, { OF_MOUSE_MIDDLE, "mouse_middle", "Mouse middle" },
    { OF_MOUSE_BACK, "mouse_back", "Mouse back" }, { OF_MOUSE_FORWARD, "mouse_forward", "Mouse forward" },
    { OF_WHEEL_UP, "wheel_up", "Wheel up" }, { OF_WHEEL_DOWN, "wheel_down", "Wheel down" }
};

// "out" has at least 24 characters. False = a key without a name, it cannot be assigned
static inline int of_kbm_key_text(int key, int title, char *out) {
    if (key == OF_KEY_NONE) return strcpy(out, title ? "None" : "none"), 1;
    if (key >= 0x04 && key <= 0x1D) return sprintf(out, "%c", (title ? 'A' : 'a') + key - 0x04), 1;
    if (key >= 0x1E && key <= 0x27) return sprintf(out, "%d", (key - 0x1D) % 10), 1;
    if (key >= 0x3A && key <= 0x45) return sprintf(out, title ? "F%d" : "f%d", key - 0x39), 1;
    if (key >= 0x59 && key <= 0x62) return sprintf(out, title ? "Pad %d" : "pad_%d", (key - 0x58) % 10), 1;
    for (unsigned i = 0; i < sizeof(OF_KEYS) / sizeof(OF_KEYS[0]); i++) {
        if (OF_KEYS[i].key == key) return strcpy(out, title ? OF_KEYS[i].title : OF_KEYS[i].name), 1;
    }
    return strcpy(out, "?"), 0;
}

static inline void of_kbm_defaults(OfKbmConfig *c) {
    memset(c, 0, sizeof(*c));
    c->speed = 10; c->aim = 75; c->deadzone = 15;
    for (int i = 0; i < KBM_ACTIONS; i++) c->key[i] = OF_KBM_ACTIONS[i].key;
}

static inline int of_kbm_number(const char *value, int min, int max) {
    long n = strtol(value, NULL, 10);
    return (int)(n < min ? min : n > max ? max : n);
}

// Lines that it does not know are skipped
static inline void of_kbm_parse(OfKbmConfig *c, const char *text) {
    of_kbm_defaults(c);
    while (text && *text) {
        char name[24], value[24], known[24];
        if (sscanf(text, " %23[a-z0-9_] = %23[a-z0-9_]", name, value) == 2) {
            if (!strcmp(name, "enabled")) c->enabled = of_kbm_number(value, 0, 1);
            else if (!strcmp(name, "speed")) c->speed = of_kbm_number(value, 1, 20);
            else if (!strcmp(name, "aim")) c->aim = of_kbm_number(value, 10, 100);
            else if (!strcmp(name, "invert")) c->invert = of_kbm_number(value, 0, 1);
            else if (!strcmp(name, "deadzone")) c->deadzone = of_kbm_number(value, 0, 40);
            else if (!strcmp(name, "smoothing")) c->smoothing = of_kbm_number(value, 0, 3);
            else if (!strcmp(name, "aim_toggle")) c->aim_toggle = of_kbm_number(value, 0, 1);
            else for (int i = 0; i < KBM_ACTIONS; i++) {
                if (strcmp(name, OF_KBM_ACTIONS[i].name)) continue;
                for (int key = 0; key < OF_KEY_COUNT; key++) {
                    if (of_kbm_key_text(key, 0, known) && !strcmp(known, value)) c->key[i] = (uint16_t)key;
                }
            }
        }
        text = strchr(text, '\n');
        if (text) text++;
    }
}

// Returns the length, 0 = too long
static inline int of_kbm_print(const OfKbmConfig *c, char *out, int size) {
    int n = snprintf(out, (size_t)size, "# Mouse and keyboard. Written by the OneFamily app\nenabled = %d\nspeed = %d\naim = %d\ninvert = %d\n"
                     "deadzone = %d\nsmoothing = %d\naim_toggle = %d\n", c->enabled, c->speed, c->aim, c->invert, c->deadzone, c->smoothing, c->aim_toggle);
    for (int i = 0; i < KBM_ACTIONS && n < size; i++) {
        char key[24];
        of_kbm_key_text(c->key[i], 0, key);
        n += snprintf(out + n, (size_t)(size - n), "%s = %s\n", OF_KBM_ACTIONS[i].name, key);
    }
    return n < size ? n : 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Conversion
// ---------------------------------------------------------------------------------------------------------------------
typedef struct {
    // Mouse movement that the camera still has to do, in seconds of a full stick, and how long it takes for it
    struct { float x, y, left; } part[24];
    int parts;
    float x, y;             // due already: too fast for the stick, or too small for it
    float steer;
    float wheel[2];         // how long the wheel still counts as pressed
    uint8_t was[KBM_ACTIONS];
    int aiming, driving, paused;
} OfKbmState;

// Seconds, by "smoothing": every movement turns the stick for whole frames. A game that looks at the stick once per
// frame then sees all of it, neither half nor double: the first one is for 60 frames per second, the second for 30.
static const float OF_KBM_SPREAD[4] = { 1 / 60.0f, 2 / 60.0f, 3 / 60.0f, 5 / 60.0f };

// down[] = keys and mouse buttons that are held; dx, dy, wheel = movement since the last call, dt = seconds since then.
// A stick can only say how fast to turn, so the movement is spread over time: the total stays exact, however
// often this is called, and what is too fast for the stick follows right after it.
static inline void of_kbm_step(OfKbmState *s, const OfKbmConfig *c, const uint8_t down[OF_KEY_COUNT], int dx, int dy, int wheel, float dt, OrbisPadData *out) {
    uint8_t on[KBM_ACTIONS];
    if (wheel) s->wheel[wheel < 0] = 0.06f;
    for (int i = 0; i < KBM_ACTIONS; i++) {
        int key = c->key[i];
        on[i] = key == OF_WHEEL_UP ? s->wheel[0] > 0 : key == OF_WHEEL_DOWN ? s->wheel[1] > 0 : key != OF_KEY_NONE && down[key];
    }
    for (int i = 0; i < 2; i++) s->wheel[i] = s->wheel[i] > dt ? s->wheel[i] - dt : 0;
    #define KBM_PRESSED(a) (on[a] && !s->was[a])
    if (KBM_PRESSED(KBM_PAUSE)) s->paused = !s->paused;
    if (KBM_PRESSED(KBM_DRIVE)) s->driving = !s->driving;
    if (KBM_PRESSED(KBM_L2)) s->aiming = !s->aiming;
    #undef KBM_PRESSED
    memcpy(s->was, on, sizeof(on));

    memset(out, 0, sizeof(*out));
    out->connected = 1;
    out->leftStick.x = out->leftStick.y = out->rightStick.x = out->rightStick.y = 128;
    if (s->paused) { s->parts = 0; s->x = s->y = s->steer = 0; s->aiming = 0; return; }
    if (c->aim_toggle) on[KBM_L2] = (uint8_t)s->aiming;
    else s->aiming = 0;

    float lx = (float)(on[KBM_RIGHT] - on[KBM_LEFT]), ly = (float)(on[KBM_BACK] - on[KBM_FORWARD]);
    if (s->driving) {
        on[KBM_R2] |= on[KBM_FORWARD]; on[KBM_L2] |= on[KBM_BACK];
        float step = dt / 0.18f;    // a wheel does not turn at once
        s->steer += lx - s->steer > step ? step : lx - s->steer < -step ? -step : lx - s->steer;
        lx = s->steer; ly = 0;
    } else {
        s->steer = 0;
        float scale = (lx != 0 && ly != 0 ? 0.7071f : 1.0f) * (on[KBM_WALK] ? 0.45f : 1.0f);
        lx *= scale; ly *= scale;
    }
    out->leftStick.x = (uint8_t)(128.5f + lx * 127); out->leftStick.y = (uint8_t)(128.5f + ly * 127);

    float gain = 0.00025f * powf(1.15f, (float)(c->speed - 10)) * (on[KBM_L2] ? c->aim / 100.0f : 1.0f);
    if (dx || dy) {
        if (s->parts == 24) { s->x += s->part[0].x; s->y += s->part[0].y; s->parts--; memmove(s->part, s->part + 1, sizeof(s->part) - sizeof(s->part[0])); }
        s->part[s->parts].x = dx * gain; s->part[s->parts].y = (c->invert ? -dy : dy) * gain;
        s->part[s->parts++].left = OF_KBM_SPREAD[c->smoothing & 3];
    }
    int kept = 0;
    for (int i = 0; i < s->parts; i++) {
        float x = s->part[i].x, y = s->part[i].y, left = s->part[i].left, now = left > dt * 1.001f ? dt / left : 1;
        s->x += x * now; s->y += y * now;
        if (now == 1) continue;
        s->part[kept].x = x - x * now; s->part[kept].y = y - y * now; s->part[kept++].left = left - dt;
    }
    s->parts = kept;
    float due = sqrtf(s->x * s->x + s->y * s->y), limit = 0.15f, dz = c->deadzone / 100.0f;
    if (due > limit) { s->x *= limit / due; s->y *= limit / due; due = limit; }   // do not keep turning for long
    float speed = dt > 0 ? due / dt : 0;
    if (speed > 1) speed = 1;
    if (speed > 0.001f) {
        float stick = (dz + speed * (1 - dz)) * 127 / due;
        int x = (int)floorf(s->x * stick + 0.5f), y = (int)floorf(s->y * stick + 0.5f);
        float size = sqrtf((float)(x * x + y * y)), done = (size / 127 - dz) / (1 - dz);
        if (done > 0 && done < 1.8f * speed) {  // the smallest step of the stick would be too much: wait for more
            out->rightStick.x = (uint8_t)(128 + x); out->rightStick.y = (uint8_t)(128 + y);
            s->x -= x / size * done * dt; s->y -= y / size * done * dt;     // what the rounded stick really does
        }
    }

    for (int i = 0; i < KBM_ACTIONS; i++) if (on[i]) out->buttons |= OF_KBM_ACTIONS[i].bit;
    out->analogButtons.l2 = on[KBM_L2] ? 255 : 0; out->analogButtons.r2 = on[KBM_R2] ? 255 : 0;
}

#endif
