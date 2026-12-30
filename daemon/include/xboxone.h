/*
 * Xbox One Controller USB Protocol Definitions
 * Based on USB Host Shield 2.0 library and reverse engineering
 */

#ifndef XBOXONE_H
#define XBOXONE_H

#include <stdint.h>

/*
 * Xbox One Input Report Structure
 * Note: Xbox One uses a different report format than Xbox 360
 *
 * Byte layout:
 *   [0]     Report type (0x20 for input report)
 *   [1]     Unknown/flags
 *   [2]     Report counter
 *   [3]     Report length
 *   [4]     Buttons low byte (Sync, unused, Menu, View, A, B, X, Y)
 *   [5]     Buttons high byte (D-pad, LB, RB, L3, R3)
 *   [6-7]   Left trigger (uint16_t, little-endian, 0-1023)
 *   [8-9]   Right trigger (uint16_t, little-endian, 0-1023)
 *   [10-11] Left stick X (int16_t, little-endian)
 *   [12-13] Left stick Y (int16_t, little-endian)
 *   [14-15] Right stick X (int16_t, little-endian)
 *   [16-17] Right stick Y (int16_t, little-endian)
 */
typedef struct __attribute__((packed)) {
    uint8_t  report_type;       // 0x20 for input report
    uint8_t  flags;             // Unknown flags
    uint8_t  counter;           // Report counter
    uint8_t  length;            // Report length
    uint8_t  buttons_low;       // Face buttons and menu
    uint8_t  buttons_high;      // D-pad, bumpers, stick clicks
    uint16_t left_trigger;      // LT analog value (0-1023)
    uint16_t right_trigger;     // RT analog value (0-1023)
    int16_t  left_stick_x;      // Left stick X (-32768 to 32767)
    int16_t  left_stick_y;      // Left stick Y (-32768 to 32767)
    int16_t  right_stick_x;     // Right stick X (-32768 to 32767)
    int16_t  right_stick_y;     // Right stick Y (-32768 to 32767)
} XboxOneReport;

/*
 * Share button of the Xbox Series controllers. It is behind the fields above, at a place that depends on the
 * length of the report. Sources: Linux drivers/input/joystick/xpad.c (MAP_SHARE_BUTTON) and SDL_hidapi_xboxone.c.
 */
static inline int xboxone_has_share(uint16_t vid, uint16_t pid) {
    static const uint32_t MODELS[] = {
        0x045E0B12, 0x03F008B6, 0x0B051A38, 0x0B051C96, 0x0B051D04, 0x0F0D01B2, 0x10F57008, 0x10F57073, 0x20D62064,
        0x20D6400B, 0x20D6890B, 0x2DC8200A, 0x2DC8200F, 0x2DC8201B, 0x2DC8201E, 0x2E240423, 0x2E24072E, 0x2E950504,
        0x3537109C, 0x366C0005, 0x044FD012, 0x0E6F02D6
    };
    for (unsigned i = 0; i < sizeof(MODELS) / sizeof(MODELS[0]); i++) {
        if (MODELS[i] == (((uint32_t)vid << 16) | pid)) return 1;
    }
    return 0;
}

static inline int xboxone_share_pressed(const uint8_t *report, int len, uint16_t vid, uint16_t pid) {
    if (len < 22 || report[0] != 0x20 || !xboxone_has_share(vid, pid)) return 0;
    // Bytes that a host controller adds at the end are not part of the report
    if (report[3] >= 18 && report[3] < 0x80 && report[3] + 4 <= len) len = report[3] + 4;
    int at = len - 18;                                  // licensed controllers
    if (vid == 0x045E) at = len < 48 ? 18 : len - 26;   // Microsoft: 36 and 44 bytes, then 48 from firmware 5.5
    return at >= 18 && at < len && (report[at] & 0x01);
}

/*
 * Button bit definitions for buttons_low (byte 4)
 */
#define XBOXONE_SYNC            (1 << 0)    // 0x01 - Sync button
#define XBOXONE_UNUSED1         (1 << 1)    // 0x02 - Unused
#define XBOXONE_MENU            (1 << 2)    // 0x04 - Menu (Start)
#define XBOXONE_VIEW            (1 << 3)    // 0x08 - View (Back/Select)
#define XBOXONE_A               (1 << 4)    // 0x10
#define XBOXONE_B               (1 << 5)    // 0x20
#define XBOXONE_X               (1 << 6)    // 0x40
#define XBOXONE_Y               (1 << 7)    // 0x80

/*
 * Button bit definitions for buttons_high (byte 5)
 */
#define XBOXONE_DPAD_UP         (1 << 0)    // 0x01
#define XBOXONE_DPAD_DOWN       (1 << 1)    // 0x02
#define XBOXONE_DPAD_LEFT       (1 << 2)    // 0x04
#define XBOXONE_DPAD_RIGHT      (1 << 3)    // 0x08
#define XBOXONE_LB              (1 << 4)    // 0x10 - Left bumper
#define XBOXONE_RB              (1 << 5)    // 0x20 - Right bumper
#define XBOXONE_LEFT_STICK      (1 << 6)    // 0x40 (L3)
#define XBOXONE_RIGHT_STICK     (1 << 7)    // 0x80 (R3)

/*
 * Xbox button comes in separate report (type 0x07)
 */
#define XBOXONE_REPORT_INPUT    0x20
#define XBOXONE_REPORT_GUIDE    0x07

/*
 * Trigger constants (Xbox One uses 10-bit triggers)
 */
#define XBOXONE_TRIGGER_MIN     (0)
#define XBOXONE_TRIGGER_MAX     (1023)

/*
 * Known Xbox One Controller Product IDs (VID is always 0x045E)
 */
#define XBOX_VID                0x045E
#define XBOXONE_PID_ORIGINAL    0x02D1  // Original Xbox One controller
#define XBOXONE_PID_S_USB       0x02EA  // Xbox One S controller (USB)
#define XBOXONE_PID_S_BT        0x02E0  // Xbox One S controller (Bluetooth), first firmware. Other brands copy it
#define XBOXONE_PID_S_BT_NEW    0x02FD  // Xbox One S controller (Bluetooth), firmware 3 and 4
#define XBOXONE_PID_ELITE       0x02E3  // Xbox Elite controller
#define XBOXONE_PID_ELITE2      0x0B00  // Xbox Elite 2 controller
#define XBOXONE_PID_ADAPTIVE    0x0B0A  // Xbox Adaptive controller
#define XBOXONE_PID_SERIES_USB  0x0B12  // Xbox Series X|S controller (USB)
#define XBOXONE_PID_SERIES_BT   0x0B13  // Xbox Series X|S controller (Bluetooth)
#define XBOXONE_PID_2021        0x0B20  // Xbox One S controller (Bluetooth Low Energy), software 5
#define XBOXONE_PID_ELITE2_LE   0x0B22  // Xbox Elite 2 controller (Bluetooth Low Energy)

/*
 * Utility functions (inline for performance)
 */

// Check if report is valid Xbox One input report
static inline int xboxone_report_valid(const XboxOneReport* report) {
    return report->report_type == XBOXONE_REPORT_INPUT;
}

// Get D-pad as 4-bit value (up=1, down=2, left=4, right=8)
static inline uint8_t xboxone_get_dpad(const XboxOneReport* report) {
    return report->buttons_high & 0x0F;
}

// Convert 10-bit trigger to 8-bit (for DS4 compatibility) with strict 0..1023 clamp
static inline uint8_t xboxone_trigger_to_8bit(uint16_t trigger) {
    if (trigger > 1023) trigger = 1023;
    return (uint8_t)((trigger * 255U + 511U) / 1023U);  // 1023 -> 255
}

#endif // XBOXONE_H
