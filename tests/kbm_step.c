// Linux host test for the mouse and keyboard conversion: what a game turns, whatever it does with the stick.
#include <assert.h>
#include "onefamily_kbm.h"

static uint8_t down[OF_KEY_COUNT];

// A game that reads the stick "fps" times per second, first after "phase" seconds; 0 = after every step of the payload
static float game_turn(OfKbmConfig *c, int counts, float hz, float dt, float fps, float phase) {
    OfKbmState s = {0};
    OrbisPadData o = {0};
    float turn = 0, dz = c->deadzone / 100.0f, next_mouse = 0, next_frame = phase;
    int sent = 0, per = counts < 0 ? -1 : 1;
    o.rightStick.x = o.rightStick.y = 128;
    for (float t = 0; t < 2.2f; t += dt) {
        int dx = 0;
        while (next_mouse <= t && sent != counts) { dx += per; sent += per; next_mouse += 1 / hz; }
        while (fps == 0 ? next_frame < t : next_frame <= t) {
            float v = (o.rightStick.x - 128) / 127.0f, m = fabsf(v);
            if (m > dz) turn += (v > 0 ? 1 : -1) * (m - dz) / (1 - dz) * (fps == 0 ? dt : 1 / fps);
            next_frame = fps == 0 ? t : next_frame + 1 / fps;
        }
        of_kbm_step(&s, c, down, dx, 0, 0, dt, &o);
    }
    return turn;
}

int main(void) {
    int bad = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    OfKbmConfig c;
    of_kbm_defaults(&c);
    // All movement arrives, at every rate, deadzone and smoothing: 200 counts = 0.05 s of a full stick
    for (int smooth = 0; smooth < 4; smooth++) for (int dz = 0; dz <= 40; dz += 20) for (int hz = 125; hz <= 1000; hz *= 2) for (int n = 0; n < 3; n++) {
        c.smoothing = smooth; c.deadzone = dz;
        float dt = n == 0 ? 0.001f : n == 1 ? 0.005f : 1 / 60.0f, got = game_turn(&c, 200, hz, dt, 0, 0);
        if (fabsf(got - 0.05f) > 0.0006f) { printf("smooth %d dz %d hz %d dt %f: %f\n", smooth, dz, hz, dt, got); bad++; }
        assert(fabsf(game_turn(&c, -200, hz, dt, 0, 0) + 0.05f) < 0.0006f);
    }
    assert(!bad);
    // One short movement, looked at once per frame: the worst phase of the frame
    c.deadzone = 15;
    for (int fps = 30; fps <= 60; fps += 30) for (int smooth = 0; smooth < 2; smooth++) {
        float worst = 0, sum = 0;
        c.smoothing = smooth;
        for (int i = 0; i < 40; i++) {
            float got = game_turn(&c, 40, 1000, 0.005f, fps, i / 40.0f / fps) / 0.01f;
            if (getenv("VERBOSE")) printf("%d %d phase %d: %.2f\n", fps, smooth, i, got);
            sum += got / 40;
            if (fabsf(got - 1) > worst) worst = fabsf(got - 1);
        }
        printf("%d fps, smoothing %d: average %.2f, worst %.0f%% off\n", fps, smooth, sum, worst * 100);
        assert(fabsf(sum - 1) < 0.03f && (fps == 30 && !smooth || worst < 0.4f));
    }
    // Too fast for a stick: it follows, but not for long
    OfKbmState s = {0}; OrbisPadData o;
    of_kbm_defaults(&c);
    of_kbm_step(&s, &c, down, 30000, 0, 0, 0.005f, &o); assert(o.rightStick.x == 255 && o.rightStick.y == 128);
    int busy = 0;
    for (int i = 0; i < 200; i++) { of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); busy += o.rightStick.x != 128; }
    assert(busy > 10 && busy < 40);
    // Keys: diagonal, walk, opposite keys, aim factor, pause drops everything, driving, wheel as a key
    down[0x1A] = down[0x07] = 1; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); assert(o.leftStick.x == 218 && o.leftStick.y == 38);
    down[0x04] = 1; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); assert(o.leftStick.x == 128 && o.leftStick.y == 1);
    down[0xE2] = 1; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); assert(o.leftStick.y == 71);
    memset(down, 0, sizeof down); down[OF_MOUSE_RIGHT] = 1;
    of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); assert(o.buttons == ORBIS_PAD_BUTTON_L2 && o.analogButtons.l2 == 255);
    float aim = game_turn(&c, 200, 1000, 0.005f, 0, 0); assert(fabsf(aim - 0.05f * 0.75f) < 0.0006f);
    down[0x45] = 1; of_kbm_step(&s, &c, down, 500, 0, 0, 0.005f, &o); assert(s.paused && !o.buttons && o.rightStick.x == 128 && o.connected);
    down[0x45] = 0; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); down[0x45] = 1; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); assert(!s.paused && o.buttons);
    memset(down, 0, sizeof down); down[0x44] = down[0x1A] = 1; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o);
    assert(s.driving && (o.buttons & ORBIS_PAD_BUTTON_R2) && o.leftStick.y == 128);
    memset(down, 0, sizeof down); c.key[KBM_CROSS] = OF_WHEEL_UP;
    int held = 0; of_kbm_step(&s, &c, down, 0, 0, 1, 0.005f, &o);
    while (o.buttons & ORBIS_PAD_BUTTON_CROSS) { held++; of_kbm_step(&s, &c, down, 0, 0, 0, 0.005f, &o); }
    assert(held >= 11 && held <= 13);   // 60 ms: every game sees it
    // Settings file: there and back, and nonsense does not break it
    OfKbmConfig d; char text[OF_KBM_MAX_FILE];
    c.enabled = 1; c.speed = 17; c.key[KBM_PS] = 0; c.key[KBM_L3] = 0x64; c.key[KBM_R1] = 0x3A;
    assert(of_kbm_print(&c, text, sizeof text) > 0); of_kbm_parse(&d, text); assert(!memcmp(&c, &d, sizeof c));
    of_kbm_parse(&d, "speed = 900\naim = -4\ncross = nokey\ncircle=\nenabled\n = \nxyz = 3\nsmoothing = 9"); of_kbm_defaults(&c); c.speed = 20; c.smoothing = 3;
    assert(!memcmp(&c, &d, sizeof c)); of_kbm_parse(&d, ""); of_kbm_parse(&d, NULL);
    assert(of_kbm_print(&c, text, 100) == 0);
    puts("kbm_step: OK");
}
