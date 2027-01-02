#ifndef APP_LINK_H
#define APP_LINK_H

#include <stdbool.h>
#include <stdint.h>

// Everything the Companion App needs to know about the controllers, and the button it asks for.
// The files are in /data/onefamily (or /user/data/onefamily), read and written by app/src/hid_profile.cpp:
//   onefamily.status   written when something changes: all controllers, USB and Bluetooth
//   onefamily.learn    request of the app: "<number> <slot>", slot 0 cancels, slot 9 = mouse and keyboard
//   onefamily.blesearch  see ble_search.h
//   onefamily.learned  answer: "<number> <value>", the next button pressed on that controller
// For the sticks of a generic controller the request is "<number> <slot> axis <n>", where axis n was already found
// (0 = none). The answer is the axis that is pushed next, from 1, negative when its value goes down.

#define APP_LINK_MAX_PADS 8
#define APP_LINK_AXES     10     // x, y, z, rx, ry, rz, slider, dial, brake, accel

typedef struct {
    int slot;                   // virtual pad, -1 = not used yet
    const char *type, *name;
    uint16_t vid, pid;
    bool bluetooth;
    int battery;                // -1 = unknown
    bool charging, extended, extended_refused;
    int silent;                 // 1 = nothing arrives, 2 = nothing arrived yet, maybe nobody pressed a button
    bool wait_cross;            // PS2 adapter: a pad joins when Cross is held
    bool motion, vibration;
    const char *extras;         // buttons that a DualShock 4 does not have: keys of the profile file, NULL = none
    bool model_unknown;         // DualSense in Safe mode: it may be an Edge
    // Generic HID only
    int nbuttons;
    const uint32_t *button_defaults; // mapping before the profile file; NULL = not a generic controller
    bool builtin_map, axis_l2, axis_r2;
    const uint8_t *role_defaults;    // axis of lx, ly, rx, ry, l2, r2 before the profile file
    uint16_t axes;                   // bit n: it has axis n
} AppLinkPad;

typedef struct {
    uint32_t fw_bcd;
    int extended;               // Extended mode on this firmware: 0 = not confirmed yet, 1 = it works, 2 = off, nothing arrived with it,
                                // 3 = below 9.00, code not recognised, 4 = below 9.00, off after a crash
    bool bluetooth;             // /dev/bt is open: a DualSense can connect
    int search;                 // SEARCH_* in bt_driver.c: 0 = firmware with a table, 1 = found, 2 = not found, 3 = turned off in the
                                // INI file, 4 = off after a crash, 5 = the kernel cannot be read, 6 = no crash guard
    int more;                   // One more brand, MORE_* in bt_driver.c: 0 = turned off, 1 = on, 2 = place not found, 3 = off after a crash,
                                // 4 = could not be turned on
    int more_setting;           // more_bluetooth of the INI file that "more" is about
    int both;                   // all the brands at the same time: 1 = possible, 0 = not here, or off after a crash, -1 = not known yet
    bool low_energy;            // this firmware can use Xbox controllers with Low Energy: below 9.00 only if the kernel has the same parts
    int edge;                   // DualSense Edge, the same values as "more"
    int pairing_fix;            // 0 = not used on this firmware, 1 = on, 2 = turned off in the INI file,
                                // 3 = off until the next start, the console stopped with it, 4 = could not be turned on,
                                // 5 = off with this version, the console stopped twice
    int audio;                  // Game Audio: 0 = not used yet, 1 = ready, 2 = kernel code not recognised, 3 = off after a crash,
                                // 4 = no crash guard, 5 = it works on this firmware
} AppLinkBluetooth;

// Implemented by the drivers: add the connected controllers, return the new count
int usb_driver_app_pads(AppLinkPad *pads, int count, int max);
int bt_driver_app_pads(AppLinkPad *pads, int count, int max);
void bt_driver_app_state(AppLinkBluetooth *state);

// Main loop: about every 50 ms and every 250 ms
void app_link_poll_learn(uint64_t now_us);
void app_link_write_status(void);

// Called for every input report, before any remapping: the buttons that are down. Bit n - 1 is button n of a
// generic controller, or the DualShock 4 button bits of the others.
void app_link_input(int slot, uint32_t pressed);

// Before app_link_input, for generic controllers only: position of the axes, 128 = center. Bit n of "known": axis n is valid
void app_link_axes(int slot, int known, const uint8_t values[APP_LINK_AXES]);

// The key for the request "id" of the mouse and keyboard page (kbm.c)
void app_link_answer(int id, int value);

// While the app waits for a button or a stick, that controller must not control the console
bool app_link_is_muted(int slot);

#endif // APP_LINK_H
