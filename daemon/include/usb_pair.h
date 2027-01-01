#ifndef ONEFAMILY_USB_PAIR_H
#define ONEFAMILY_USB_PAIR_H

#include <stdint.h>
#include <sys/types.h>
#include "libusb_endpoint_patch.h"

// Functions of libSceUsbd that the cable pairing needs, resolved by usb_driver.c. NULL if missing.
typedef struct {
    ssize_t (*list)(libusb_device***);
    void    (*free_list)(libusb_device**);
    int32_t (*descriptor)(libusb_device*, struct libusb_device_descriptor*);
    int32_t (*open)(libusb_device*, libusb_device_handle**);
    void    (*close)(libusb_device_handle*);
    int32_t (*detach)(libusb_device_handle*, int32_t);
    int32_t (*claim)(libusb_device_handle*, int32_t);
    int32_t (*release)(libusb_device_handle*, int32_t);
    int32_t (*interrupt)(libusb_device_handle*, uint8_t, uint8_t*, int32_t, int32_t*, uint32_t);
    int32_t (*control)(libusb_device_handle*, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char*, uint16_t, uint32_t);
    uint8_t (*bus)(libusb_device*);     // these two can be missing
    uint8_t (*address)(libusb_device*);
} UsbPairApi;

// For the Companion App, "cable_pairing" in onefamily.controllers
enum {
    USB_PAIR_WAITS = 0,     // not known yet
    USB_PAIR_READY = 1,
    USB_PAIR_OFF = 2,       // dualsense_usb_pair = 0
    USB_PAIR_MISSING = 3,   // the kernel is not as expected, or the DualSense cannot be used by Bluetooth
    USB_PAIR_CRASHED = 4    // the console stopped with it
};
int usb_pair_app_state(void);

/**
 * DualSense on the cable: PS pairs it with this console if needed and turns its Bluetooth on.
 * Plugging it in only to charge does not change its pairing. Call it from the main loop.
 */
void usb_pair_poll_step(void);

/** Puts the kernel code back and lets the controller go. */
void usb_pair_shutdown(void);

#endif // ONEFAMILY_USB_PAIR_H
