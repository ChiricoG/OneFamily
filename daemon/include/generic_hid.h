/*
 * Generic HID Controller Support for OneFamily
 * Architecture based on AnyPad-PS4 (Vld439 / elmonomalvad0)
 *
 * Provides dynamic HID report descriptor parsing, universal mapping,
 * secondary composite keyboard interface detaching, and rumble support.
 */

#ifndef GENERIC_HID_H
#define GENERIC_HID_H

#include <stdbool.h>
#include <stdint.h>
#include "ds4.h"
#include "translator.h"
#include "controller_detect.h"
#include "app_link.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Detect if device has a valid generic HID gamepad interface.
 * Also records the secondary boot keyboard interfaces.
 *
 * @param dev        libusb device
 * @param hid_index  Which HID interface to use (0 = first), keyboards and mice not counted
 * @param out  Output DetectedController struct
 * @return 1 if generic HID gamepad found, 0 otherwise
 */
int generic_hid_detect(libusb_device* dev, int hid_index, DetectedController* out);

/*
 * Query and parse the HID report descriptor, apply built-in or user .map overrides.
 *
 * @param h              libusb device handle
 * @param vid            Vendor ID
 * @param pid            Product ID
 * @param iface          Claimed gamepad interface number
 * @param ctrl_transfer  Pointer to sceUsbdControlTransfer
 * @return 1 on success, 0 on failure
 */
typedef int (*ctrl_transfer_t)(libusb_device_handle*, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char*, uint16_t, uint32_t);
int generic_hid_setup(libusb_device_handle* h, uint16_t vid, uint16_t pid, uint8_t iface, ctrl_transfer_t ctrl_transfer);

// Before claiming: true if the interface answers and is not a gamepad, so the PS4 can keep it (media keys, headsets).
// With first = false only an interface that calls itself gamepad or joystick is good: gaming keyboards and mice also have
// interfaces with X and Y.
bool generic_hid_can_skip(libusb_device_handle* h, uint16_t vid, uint16_t pid, uint8_t iface, bool first, ctrl_transfer_t ctrl_transfer);

// After generic_hid_setup(): false when the controller did not send its report descriptor
bool generic_hid_was_described(void);

// Bytes to ask for in each read: the longest input report, which can take several packets
int generic_hid_read_len(int packet);

/*
 * Reset internal generic HID parser state on disconnect.
 */
void generic_hid_reset(void);

/*
 * Select which USB controller the following calls refer to (0 .. USB_MAX_CONTROLLERS - 1).
 */
void generic_hid_select(int device);

/* True for a two-player encoder exposing two identical collections (Issue #144). */
bool generic_hid_is_dual(void);

/* True only for the verified two-port PS2 report layout. */
bool generic_hid_is_twin(void);

/*
 * Get detected button count for the current generic HID controller.
 */
int generic_hid_get_nbuttons(void);

/* Buttons that are down, before the mapping: bit n - 1 is button n. */
uint32_t generic_hid_pressed(void);

/* Position of every axis (0 - 255) before the mapping. Returns which ones are known: bit n is axis n. */
int generic_hid_axes(uint8_t values[APP_LINK_AXES]);

/* Name used in the profile files, "none" when there is no such axis. */
const char *generic_hid_axis_name(int axis);

/* Name used in the profile files, "none" when the bit is not a single button. */
const char *generic_hid_button_name(uint32_t bit);

/* Buttons, mapping and vibration of the current controller, for the Companion App. */
void generic_hid_describe(AppLinkPad *pad);

/*
 * Reload controller .ini mapping for the specified device.
 */
void generic_hid_reload(uint16_t vid, uint16_t pid);

/*
 * Parse an incoming USB interrupt report into OrbisPadData.
 *
 * @param rx    Raw USB report buffer
 * @param len   Length of received packet
 * @param out   Output DualShock 4 data structure
 * @param cfg   Translator configuration (deadzones, triggers)
 * @return Physical port (1 or 2) if handled, 0 otherwise
 */
int generic_hid_parse_report(const uint8_t* rx, int len, OrbisPadData* out, const TranslatorConfig* cfg);

/*
 * Send rumble feedback to generic HID / 8BitDo controller.
 *
 * @param h              libusb device handle
 * @param vid            Vendor ID
 * @param pid            Product ID
 * @param ep_out         OUT endpoint address (0 if none)
 * @param iface          Gamepad interface number
 * @param port           Physical port (1 for ordinary controllers)
 * @param large_motor    Left motor (strong) 0-255
 * @param small_motor    Right motor (weak) 0-255
 * @param intr_transfer  Pointer to sceUsbdInterruptTransfer
 * @param ctrl_transfer  Pointer to sceUsbdControlTransfer
 */
void generic_hid_send_rumble(libusb_device_handle* h, uint16_t vid, uint16_t pid,
                             uint8_t ep_out, uint8_t iface, uint8_t port,
                             uint8_t large_motor, uint8_t small_motor,
                             int (*intr_transfer)(libusb_device_handle*, uint8_t, uint8_t*, int32_t, int32_t*, uint32_t),
                             int (*ctrl_transfer)(libusb_device_handle*, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char*, uint16_t, uint32_t));

#ifdef __cplusplus
}
#endif

#endif // GENERIC_HID_H
