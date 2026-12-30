#ifndef BLE_SEARCH_H
#define BLE_SEARCH_H

#include <stdbool.h>
#include <stdint.h>

// Search for controllers that use Bluetooth Low Energy (Xbox Series and others). Only a search: nothing is connected.
// It never starts by itself. The Companion App asks for it with /data/onefamily/onefamily.blesearch: "<number> start"
// or "<number> stop". The result is in onefamily.status.

#define BLE_PADS 5

enum {
    BLE_IDLE = 0,
    BLE_SEARCHING,
    BLE_DONE,
    BLE_FIRMWARE,       // the functions of the kernel are known only on 9.00
    BLE_NO_CHIP,        // the Bluetooth chip has no Low Energy
    BLE_OTHER_CODE,     // the kernel does not have the expected code: nothing was called
    BLE_FAILED,         // the kernel refused, or a file could not be written
};

typedef struct {
    int state, id;      // id = number of the request
    int seconds;        // left
    int others;         // devices nearby that are not controllers: only counted
    bool stopped;       // OneFamily or the console stopped during the last search
    int count;
    struct {
        const char *name;   // empty = it did not tell its name
        int signal;         // 1 = weak, 2 = good, 3 = strong, 0 = not known
    } pads[BLE_PADS];
} BleSearchState;

void ble_search_poll(uint64_t now_us);  // main loop
void ble_search_shutdown(void);
void ble_search_app_state(BleSearchState *state);

#endif // BLE_SEARCH_H
