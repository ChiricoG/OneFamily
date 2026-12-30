// Linux host test for the drift correction of the motion sensors (USB controllers). The sensors are simulated:
// it cannot tell how much a real controller drifts, or how still a real one lies on a table.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../daemon/include/translator.h"
#include "../daemon/include/motion_fusion.h"

PluginConfig g_config;
static uint64_t now;
uint64_t sceKernelGetProcessTime(void) { return now; }

static float noise(float size) { return ((float)rand() / (float)RAND_MAX * 2.0f - 1.0f) * size; }
static float worst(const float *v) { return fmaxf(fabsf(v[0]), fmaxf(fabsf(v[1]), fabsf(v[2]))) / MOTION_DPS; }

// Runs s seconds at 250 Hz: error of the sensor, real rotation and noise in deg/s, noise of the accelerometer in g.
// Returns how many times the correction was written in the log, out: the last corrected sample.
static int run(MotionBias *b, double s, const float error[3], const float turn[3], float gyro_noise, float accel_noise, float out[3]) {
    int news = 0;
    for (int i = 0; i < s * 250; i++, now += 4000) {
        float g[3], a[3] = { noise(accel_noise), 1.0f + noise(accel_noise), noise(accel_noise) };
        for (int k = 0; k < 3; k++) g[k] = (error[k] + turn[k] + noise(gyro_noise)) * MOTION_DPS;
        news += motion_bias_update(b, g, a, now);
        memcpy(out, g, sizeof(g));
    }
    return news;
}

static const float zero[3] = { 0, 0, 0 }, drift[3] = { 2.0f, -1.5f, 0.8f };

static void test_estimator(void) {
    MotionBias b = { 0 };
    float g[3];

    // On a table: nothing changes for 2 seconds, then the drift is gone. One line in the log, not one every 2 seconds.
    assert(run(&b, 1.9, drift, zero, 0, 0, g) == 0 && fabsf(worst(g) - 2.0f) < 0.01f);
    assert(run(&b, 60, drift, zero, 0.3f, 0.01f, g) == 1 && b.ready && worst(g) < 0.4f);

    // Then it is used in a hand: the correction stays, and a real rotation arrives whole
    float saved[3];
    memcpy(saved, b.bias, sizeof(saved));
    float turn[3] = { 0, 90, 0 };
    assert(run(&b, 10, drift, turn, 3, 0.1f, g) == 0 && !memcmp(saved, b.bias, sizeof(saved)));
    assert(fabsf(g[1] / MOTION_DPS - 90) < 4);

    // A slow and constant movement of a hand is not still
    float slow[3] = { 0, 4, 0 };
    assert(run(&b, 30, drift, slow, 1.5f, 0.01f, g) == 0 && !memcmp(saved, b.bias, sizeof(saved)));
    // The same with a very steady hand and a wrist that moves
    assert(run(&b, 30, drift, slow, 0.3f, 0.05f, g) == 0 && !memcmp(saved, b.bias, sizeof(saved)));
    // Perfectly constant for a short time, for example a slow pan with a stand: a large change needs 6 seconds
    assert(run(&b, 5, drift, slow, 0.1f, 0.005f, g) == 0 && !memcmp(saved, b.bias, sizeof(saved)));

    // Vibration on the table does not count as still
    run(&b, 0.1, drift, zero, 8, 0.3f, g);
    assert(run(&b, 30, drift, zero, 8, 0.3f, g) == 0 && !memcmp(saved, b.bias, sizeof(saved)));

    // The error changes with the temperature, a little and a lot
    float warm[3] = { 2.8f, -1.5f, 0.8f }, hot[3] = { 6, -1.5f, 0.8f };
    assert(run(&b, 5, warm, zero, 0.2f, 0.01f, g) == 1 && worst(g) < 0.3f);
    assert(run(&b, 4, hot, zero, 0.2f, 0.01f, g) == 0 && worst(g) > 2.5f);
    assert(run(&b, 6, hot, zero, 0.2f, 0.01f, g) == 1 && worst(g) < 0.3f);

    // Too much for an error of the sensor: a turntable, or a broken sensor
    MotionBias c = { 0 };
    float fast[3] = { 0, 0, 15 };
    assert(run(&c, 30, zero, fast, 0.1f, 0.005f, g) == 0 && !c.ready && worst(g) > 14);

    // Too few samples, with holes: the measure starts again each time
    MotionBias d = { 0 };
    for (int i = 0; i < 100; i++, now += 150000) {
        float v[3] = { 0.03f, 0, 0 }, a[3] = { 0, 1, 0 };
        assert(!motion_bias_update(&d, v, a, now) && !d.ready);
    }
    // The clock goes back
    now -= 1000000;
    run(&d, 1.9, drift, zero, 0, 0, g);
    assert(!d.ready);
}

static void ds4_report(DS4Report *r, float error) {
    memset(r, 0, sizeof(*r));
    r->report_id = 1;
    r->buttons[0] = 8;
    r->gyro[1] = (int16_t)(error / 2000.0f * 32768.0f);
    r->gyro[2] = (int16_t)(noise(4));
    r->accel[1] = (int16_t)(8192 + noise(40));
}

static float ds4_seconds(double s, float error, OrbisPadData *pad) {
    DS4Report r;
    for (int i = 0; i < s * 250; i++, now += 4000) { ds4_report(&r, error); translator_convert_ds4(&r, pad, NULL); }
    return pad->acell.y / MOTION_DPS;
}

static float yaw(const OrbisPadData *p) { return 2.0f * asinf(p->quat.y) / MOTION_DPS; }

static void test_controllers(void) {
    OrbisPadData pad;
    int mdps[3];

    // PS4 mode of another brand. The orientation stops turning as well.
    translator_select(0);
    translator_motion_reset();
    assert(ds4_seconds(1.5, 3, &pad) > 2.9f && !translator_motion_news(mdps));
    assert(fabsf(ds4_seconds(3, 3, &pad)) < 0.1f);
    assert(translator_motion_news(mdps) && abs(mdps[1] - 3000) < 60 && !translator_motion_news(mdps));
    float before = yaw(&pad);
    ds4_seconds(20, 3, &pad);
    assert(before > 1 && fabsf(yaw(&pad) - before) < 0.5f);

    // Another controller on another port, then the first one connects again: each has its own correction
    translator_select(1);
    translator_motion_reset();
    assert(ds4_seconds(1, -2, &pad) < -1.9f);
    translator_select(0);
    assert(fabsf(ds4_seconds(0.1, 3, &pad)) < 0.1f);
    translator_motion_reset();
    assert(ds4_seconds(0.1, 3, &pad) > 2.9f);

    // Switch Pro: 3 samples in a report, and answers without sensors (0x21) that repeat the last one
    translator_select(2);
    translator_motion_reset();
    SwitchFullReport sw;
    for (int i = 0; i < 200; i++, now += 15000) {
        memset(&sw, 0, sizeof(sw));
        sw.report_id = i % 10 == 9 ? 0x21 : 0x30;
        for (int k = 0; k < 3 && sw.report_id == 0x30; k++) {
            int16_t v[6] = { (int16_t)noise(20), (int16_t)noise(20), (int16_t)(4096 + noise(20)), 0, 0, (int16_t)(50 + noise(3)) };
            memcpy(sw.imu_data + k * 12, v, 12);
        }
        translator_convert_switch_pro(&sw, &pad, NULL);
        if (i == 100) assert(pad.acell.y / MOTION_DPS > 3.2f);
    }
    assert(sw.report_id == 0x21 && fabsf(pad.acell.y) / MOTION_DPS < 0.3f && fabsf(pad.vel.y - 1) < 0.02f);
    assert(translator_motion_news(mdps) && abs(mdps[1] - 3500) < 100);

    // A clone without sensors stays at rest
    translator_motion_reset();
    for (int i = 0; i < 1000; i++, now += 4000) {
        DS4Report r = { .report_id = 1, .buttons = { 8 }, .gyro = { 0, 100, 0 } };
        translator_convert_ds4(&r, &pad, NULL);
    }
    assert(pad.acell.y == 0 && pad.vel.z == 1 && pad.quat.w == 1 && !translator_motion_news(mdps));
}

int main(void) {
    now = 1000000;
    test_estimator();
    test_controllers();
    puts("motion: OK");
    return 0;
}
