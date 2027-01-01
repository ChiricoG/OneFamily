#ifndef DAEMON_USB_DRIVER_H
#define DAEMON_USB_DRIVER_H

#include <stdint.h>
#include <stdbool.h>
#include "controller_detect.h"
#include "ds4.h"
#include "usb_pair.h"

typedef struct {
    bool connected;
    uint16_t vid;
    uint16_t pid;
    ControllerType type;
    int device_handle;
    int endpoint_in;
    int endpoint_out;
    bool is_wireless;
    uint8_t bInterval;
    uint16_t wMaxPacketSize;
} UsbControllerState;

int  usb_driver_init(void);
void usb_driver_shutdown(void);
bool usb_driver_is_connected(void);
// True while any connected controller polls faster than 250 Hz (bInterval 1..3 ms)
bool usb_driver_has_high_polling(void);
// Reload the HID mapping of every connected Generic HID controller; false if there is none
bool usb_driver_reload_hid_profiles(void);
void usb_driver_poll_step(void);
// True for a device that is one of the controllers
bool usb_driver_uses_device(libusb_device *dev);
void usb_driver_send_rumble(uint8_t large_motor, uint8_t small_motor);
// Only the controller behind this virtual pad
void usb_driver_send_rumble_slot(int slot, uint8_t large_motor, uint8_t small_motor);
void usb_driver_reload_remap(void);
void usb_driver_load_remap_for_bt(void);
// pid 0 = the model is not known (Safe mode)
void usb_driver_apply_bt_remap(OrbisPadData* ds4, uint16_t vid, uint16_t pid);
// Functions of libSceUsbd for usb_pair.c, all NULL before usb_driver_init
void usb_driver_pair_api(UsbPairApi *api);

#endif // DAEMON_USB_DRIVER_H
