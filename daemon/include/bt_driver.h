#ifndef ONEFAMILY_BT_DRIVER_H
#define ONEFAMILY_BT_DRIVER_H

#include <stdint.h>
#include <stdbool.h>

#define BT_MAX_DEVICES 8 // four players, and a pair of Joy-Con is two controllers. Bluetooth itself allows seven

// Part of the kernel code that is read on FW 9.00 and later: the Bluetooth driver is in it
#define BT_CODE_START 0x4E0000u
#define BT_CODE_END   0x660000u

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize the DualSense Bluetooth Driver Subsystem.
 * Performs kernel allowlist patching (via SigScan / Firmware matrix)
 * and starts the background /dev/bt listener thread.
 *
 * @return 0 on success, negative error code on failure.
 */
int bt_driver_init(void);

/**
 * Non-blocking poll step executed in the main daemon loop (250 Hz).
 * Checks kqueue for /dev/bt events, queries reports via ioctl 0x80206233,
 * decodes input and feeds the virtual DualShock 4 controller.
 */
void bt_driver_poll_step(void);

/**
 * Shutdown the Bluetooth Driver Subsystem and restore original kernel allowlist.
 */
void bt_driver_shutdown(void);

/**
 * Check if the DualSense Bluetooth Subsystem is active and supported on this firmware.
 */
bool bt_driver_is_supported(void);

/**
 * Check if at least one DualSense controller is connected via Bluetooth.
 */
bool bt_driver_is_connected(void);

/**
 * Firmware of this console, for example 0x0900. Valid after bt_driver_init.
 */
uint32_t bt_driver_firmware(void);

/**
 * Check if the DualSense with this Bluetooth address is connected.
 */
bool bt_driver_address_connected(uint64_t address);

/**
 * Number of DualSense controllers currently connected over Bluetooth.
 */
int bt_driver_connected_count(void);

/**
 * True while the DualSense speaker audio stream is active (used to poll faster for 10 ms frames).
 */
bool bt_driver_audio_active(void);

/**
 * Send rumble and LED color feedback to the Bluetooth-connected DualSense.
 *
 * @param large Large rumble motor intensity (0-255).
 * @param small Small rumble motor intensity (0-255).
 * @param color RGB lightbar color [R, G, B].
 */
void bt_driver_send_rumble(uint8_t large, uint8_t small, const uint8_t color[3]);

/**
 * All virtual pads are taken: gives back the one that is held for the controller that has been off the longest.
 * False when nobody is off.
 */
bool bt_driver_free_away_slot(void);

/**
 * Send rumble and LED feedback to the DualSense bound to a specific virtual pad slot.
 *
 * @param vpad_slot Virtual pad slot index (0..3).
 * @param large Large rumble motor intensity (0-255).
 * @param small Small rumble motor intensity (0-255).
 * @param color RGB lightbar color [R, G, B].
 */
void bt_driver_send_rumble_slot(int vpad_slot, uint8_t large, uint8_t small, const uint8_t color[3]);

/**
 * Re-send current hardware configuration (lightbar, brightness, player LEDs, trigger effects)
 * to all connected DualSense controllers on the fly without waiting for game rumble events.
 */
void bt_driver_refresh_settings(void);

/**
 * Copy up to 4096 bytes of kernel code, only between BT_CODE_START and BT_CODE_END. Only for FW 9.00 and later.
 */
bool bt_driver_kernel_code(uint32_t offset, uint8_t *data, uint32_t size);

/**
 * The same for all the code of the kernel, with the limit that the kernel gives in its own header.
 * @return bytes read: 0 after the end or if it cannot be read, otherwise less than "size" only at the end.
 */
uint32_t bt_driver_kernel_text(uint32_t offset, uint8_t *data, uint32_t size);

/**
 * Places in the kernel of this console: pointer to the context of the Bluetooth driver, and its lock. 0 = not known.
 */
void bt_driver_kernel_places(uint32_t *context, uint32_t *lock);

/**
 * Xbox controllers with Bluetooth Low Energy: -1 = not turned on yet, then as "more" in app_link.h (1 = they can connect).
 */
int bt_driver_low_energy_state(void);

/**
 * True below FW 9.00 if the kernel has everything that Low Energy needs, as on 9.00. The next two are then known:
 * the table of the devices that were found, in the context, and the function of the kernel that copies memory safely.
 */
bool bt_driver_low_energy_older(void);
uint32_t bt_driver_low_energy_table(void);
uint32_t bt_driver_kernel_copyout(void);

/**
 * Crash guard for the next 30 s, before a new controller is connected. False = it cannot be written, or not turned on.
 */
bool bt_driver_low_energy_guard(void);

/**
 * Virtual pad of a Bluetooth controller that sends input, -1 = none. Bit 48 of the address = Low Energy.
 */
int bt_driver_slot_of(uint64_t address);

/**
 * The user of this virtual pad logged out: a DualSense gives the pad back and turns off, as a DualShock 4 does.
 */
void bt_driver_user_left(int vpad_slot);

#ifdef __cplusplus
}
#endif

#endif // ONEFAMILY_BT_DRIVER_H
