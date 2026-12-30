#ifndef APP_LINK_H
#define APP_LINK_H

#include <stdbool.h>
#include <stdint.h>

// Everything the Companion App needs to know about the controllers, and the button it asks for.
// The files are in /data/onefamily (or /user/data/onefamily), read and written by app/src/hid_profile.cpp:
//   onefamily.status   written when something changes: all controllers, USB and Bluetooth
//   onefamily.learn    request of the app: "<number> <slot>", slot 0 cancels, slot 9 = mouse and keyboard
//   onefamily.learned  answer: "<number> <value>", the next button pressed on that controller

#define APP_LINK_MAX_PADS 8

typedef struct {
    int slot;                   // virtual pad, -1 = not used yet
    const char *type, *name;
    uint16_t vid, pid;
    bool bluetooth;
    int battery;                // -1 = unknown
    bool charging, extended, capacity_unsupported;
    int silent;                 // 1 = nothing arrives, 2 = nothing arrived yet, maybe nobody pressed a button
    bool wait_cross;            // PS2 adapter: a pad joins when Cross is held
    bool motion, vibration;
    const char *extras;         // buttons that a DualShock 4 does not have: keys of the profile file, NULL = none
    bool model_unknown;         // DualSense in Safe mode: it may be an Edge
    // Generic HID only
    int nbuttons;
    const uint32_t *button_defaults; // mapping before the profile file; NULL = not a generic controller
    bool builtin_map, axis_l2, axis_r2;
} AppLinkPad;

typedef struct {
    uint32_t fw_bcd;
    int experimental;           // 1 = Extended (Experimental) can be tried on this firmware, 2 = turned off after a crash
    bool bluetooth;             // /dev/bt is open: a DualSense can connect
    int search;                 // SEARCH_* in bt_driver.c: 0 = firmware with a table, 1 = found, 2 = not found, 3 = turned off in the
                                // INI file, 4 = off after a crash, 5 = the kernel cannot be read, 6 = no crash guard
    int switch_pro;             // SWITCH_* in bt_driver.c: 0 = turned off, 1 = on, 2 = place not found, 3 = firmware too old,
                                // 4 = off after a crash, 5 = could not be turned on
    bool verified;              // Extended mode was confirmed on this firmware
    int pairing_fix;            // 0 = not used on this firmware, 1 = on, 2 = turned off in the INI file,
                                // 3 = off until the next start, the console stopped with it, 4 = could not be turned on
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

// The key for the request "id" of the mouse and keyboard page (kbm.c)
void app_link_answer(int id, int value);

// While the app waits for a button, that controller must not control the console
bool app_link_is_muted(int slot);

#endif // APP_LINK_H
