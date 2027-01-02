#ifndef BLE_SEARCH_H
#define BLE_SEARCH_H

#include <stdbool.h>
#include <stdint.h>

// Search for controllers that use Bluetooth Low Energy, and connection of the Xbox ones (Xbox Series, and Xbox One with newer
// software). Nothing starts by itself. The Companion App asks with /data/onefamily/onefamily.blesearch:
//   "<number> start", "<number> stop", "<number> connect <pick>", with the pick of the last search.
// The result is in onefamily.status. For a connection more_bluetooth must be 4 or 5: the app sets it.

#define BLE_PADS 5

enum {
    BLE_IDLE = 0,
    BLE_SEARCHING,
    BLE_DONE,
    BLE_FIRMWARE,       // below 9.00, and the kernel does not have the same parts
    BLE_NO_CHIP,        // the Bluetooth chip has no Low Energy
    BLE_OTHER_CODE,     // the Bluetooth driver was not found in the kernel: nothing was called
    BLE_FAILED,         // the driver refused, or a file could not be written
};

// Steps of a connection
enum {
    BLE_LINK_NONE = 0,
    BLE_LINK_CONNECT,   // connection, pairing and model: the driver tells only the end
    BLE_LINK_SAVE,
    BLE_LINK_BUTTONS,   // waiting for the first button
    BLE_LINK_DONE,
};

enum {
    BLE_ERROR_KERNEL = 1,   // "Xbox Series" could not be turned on in the Bluetooth driver
    BLE_ERROR_BUSY,         // the Bluetooth of the PS4 was busy
    BLE_ERROR_NO_ANSWER,
    BLE_ERROR_REFUSED,      // the pairing did not work
    BLE_ERROR_MODEL,        // the PS4 does not accept this model
    BLE_ERROR_FULL,         // too many controllers connected or saved
    BLE_ERROR_NO_BUTTON,
    BLE_ERROR_LOST,         // it went away, or the console was in Rest Mode
    BLE_ERROR_CANCELLED,
};

typedef struct {
    int state, id;      // id = number of the request
    int seconds;        // left, of the search or of the step
    int others;         // devices nearby that are not controllers: only counted
    bool stopped;       // OneFamily or the console stopped during the last search
    int count;
    struct {
        const char *name;   // empty = it did not tell its name
        int signal;         // 1 = weak, 2 = good, 3 = strong, 0 = not known
        int pick;           // for the command "connect"
        bool can_connect;
    } pads[BLE_PADS];
    int link, link_error;   // step, and why it stopped there
    bool unsaved;           // it works, but the PS4 does not connect it again by itself
    int slot;               // virtual pad of the connected one, -1 = none
} BleSearchState;

void ble_search_poll(uint64_t now_us);  // main loop
void ble_search_shutdown(void);
void ble_search_app_state(BleSearchState *state);

#endif // BLE_SEARCH_H
