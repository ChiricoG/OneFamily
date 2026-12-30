/*
 * Motion sensors: drift correction for all controllers, and orientation quaternion fusion
 * for USB controllers (DualShock 4 mode, Switch Pro).
 *
 * The fusion is a complementary filter with the same math as extended_sample() in bt_driver.c
 * (DualSense Bluetooth path), which keeps its own copy on purpose.
 *
 * Inputs are expressed in the PlayStation frame: gyro in rad/s, accel in g.
 * Header-only (static inline) so no build script change is needed.
 */

#ifndef MOTION_FUSION_H
#define MOTION_FUSION_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    float    q[4];        /* x, y, z, w */
    uint64_t last_us;     /* timestamp of the previous update, 0 = none yet */
} MotionFusionState;

static inline float motion_fusion_sqrt(float value) {
    if (value <= 0.0f) return 0.0f;
    float result = value > 1.0f ? value : 1.0f;
    for (unsigned i = 0; i < 12; ++i) {
        result = (result + value / result) * 0.5f;
    }
    return result;
}

static inline void motion_fusion_reset(MotionFusionState* s) {
    s->q[0] = 0.0f;
    s->q[1] = 0.0f;
    s->q[2] = 0.0f;
    s->q[3] = 1.0f;
    s->last_us = 0;
}

/*
 * Integrate one sample. The first call after a reset only records the
 * timestamp. Samples more than 100 ms apart are not integrated.
 */
static inline void motion_fusion_update(MotionFusionState* s,
                                        const float gyro[3], const float accel[3],
                                        uint64_t now_us) {
    float dt = 0.0f;
    if (s->last_us != 0 && now_us > s->last_us) {
        dt = (float)(now_us - s->last_us) * 0.000001f;
    }
    s->last_us = now_us;
    if (dt <= 0.0f || dt > 0.1f) {
        return;
    }

    float omega[3] = { gyro[0], gyro[1], gyro[2] };
    float x = s->q[0];
    float y = s->q[1];
    float z = s->q[2];
    float w = s->q[3];

    float magnitude = motion_fusion_sqrt(accel[0] * accel[0] +
                                         accel[1] * accel[1] +
                                         accel[2] * accel[2]);
    if (magnitude > 0.8f && magnitude < 1.2f) {
        float ax = accel[0] / magnitude;
        float ay = accel[1] / magnitude;
        float az = accel[2] / magnitude;
        float gx = 2.0f * (x * y + w * z);
        float gy = 1.0f - 2.0f * (x * x + z * z);
        float gz = 2.0f * (y * z - w * x);
        omega[0] += 2.0f * (ay * gz - az * gy);
        omega[1] += 2.0f * (az * gx - ax * gz);
        omega[2] += 2.0f * (ax * gy - ay * gx);
    }

    float half = dt * 0.5f;
    s->q[0] += ( w * omega[0] + y * omega[2] - z * omega[1]) * half;
    s->q[1] += ( w * omega[1] + z * omega[0] - x * omega[2]) * half;
    s->q[2] += ( w * omega[2] + x * omega[1] - y * omega[0]) * half;
    s->q[3] += (-x * omega[0] - y * omega[1] - z * omega[2]) * half;

    float norm = motion_fusion_sqrt(s->q[0] * s->q[0] + s->q[1] * s->q[1] +
                                    s->q[2] * s->q[2] + s->q[3] * s->q[3]);
    if (norm > 0.0001f) {
        s->q[0] /= norm;
        s->q[1] /= norm;
        s->q[2] /= norm;
        s->q[3] /= norm;
    }
}

/*
 * Drift correction. A gyroscope reports a small rotation also when it does not move, and in games
 * the aim moves by itself. While the controller lies still this error is measured, and then it is
 * subtracted from every sample. A hand never holds a controller this still.
 */
#define MOTION_DPS              0.01745329252f        /* 1 deg/s in rad/s */
#define MOTION_STILL_GYRO       (1.5f * MOTION_DPS)   /* highest - lowest value of an axis */
#define MOTION_STILL_ACCEL      0.04f                 /* the same, in g */
#define MOTION_BIAS_MAX         (10.0f * MOTION_DPS)  /* more is a real movement or a broken sensor */
#define MOTION_BIAS_STEP        (1.5f * MOTION_DPS)   /* a larger change needs more time */
#define MOTION_STILL_US         2000000ULL
#define MOTION_STILL_LONG_US    6000000ULL
#define MOTION_STILL_SAMPLES    50

typedef struct {
    float    bias[3];     /* rad/s, 0 until the controller lies still for the first time */
    bool     ready;
    float    logged[3];
    float    sum[3], low[6], high[6];
    unsigned count;       /* samples since the controller is still */
    uint64_t start_us, last_us;
} MotionBias;

/* Corrects gyro. Returns true when the correction is new or clearly different, to write it in the log. */
static inline bool motion_bias_update(MotionBias* b, float gyro[3], const float accel[3], uint64_t now_us) {
    bool news = false, still = b->count > 0 && now_us >= b->last_us && now_us - b->last_us <= 100000ULL;
    const float v[6] = { gyro[0], gyro[1], gyro[2], accel[0], accel[1], accel[2] };

    for (int i = 0; i < 6 && still; i++) {
        float low = v[i] < b->low[i] ? v[i] : b->low[i], high = v[i] > b->high[i] ? v[i] : b->high[i];
        still = high - low <= (i < 3 ? MOTION_STILL_GYRO : MOTION_STILL_ACCEL);
        b->low[i] = low;
        b->high[i] = high;
    }
    if (!still) {
        b->count = 0;
        b->start_us = now_us;
        for (int i = 0; i < 6; i++) b->low[i] = b->high[i] = v[i];
        for (int i = 0; i < 3; i++) b->sum[i] = 0.0f;
    }
    b->last_us = now_us;
    b->count++;
    for (int i = 0; i < 3; i++) b->sum[i] += gyro[i];

    uint64_t time = now_us - b->start_us;
    if (time >= MOTION_STILL_US && b->count >= MOTION_STILL_SAMPLES) {
        float mean[3];
        bool valid = true, far = false;
        for (int i = 0; i < 3; i++) {
            mean[i] = b->sum[i] / (float)b->count;
            float change = mean[i] - b->bias[i];
            if (mean[i] > MOTION_BIAS_MAX || mean[i] < -MOTION_BIAS_MAX) valid = false;
            if (b->ready && (change > MOTION_BIAS_STEP || change < -MOTION_BIAS_STEP)) far = true;
        }
        if (!far || time >= MOTION_STILL_LONG_US) {
            for (int i = 0; i < 3 && valid; i++) {
                float change = mean[i] - b->logged[i];
                if (!b->ready || change > 0.3f * MOTION_DPS || change < -0.3f * MOTION_DPS) news = true;
                b->bias[i] = mean[i];
            }
            if (valid) b->ready = true;
            if (news) for (int i = 0; i < 3; i++) b->logged[i] = mean[i];
            b->count = 0;   /* measure again from the next sample */
        }
    }
    for (int i = 0; i < 3; i++) gyro[i] -= b->bias[i];
    return news;
}

/* For the log: thousandths of deg/s, as whole numbers */
static inline int motion_bias_mdps(const MotionBias* b, int axis) {
    return (int)(b->bias[axis] / MOTION_DPS * 1000.0f);
}

#endif /* MOTION_FUSION_H */
