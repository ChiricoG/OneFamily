/*
 * USB Controller Driver Subsystem for OneFamily Daemon
 * Handles 250 Hz asynchronous USB polling, GIP handshakes, hotplug, and rumble
 */

#include "usb_driver.h"
#include "vpad.h"
#include "config.h"
#include "log.h"
#include "ds4.h"
#include "xbox360.h"
#include "xboxone.h"
#include "switch_controller.h"
#include "ps_controllers.h"
#include "controller_detect.h"
#include "translator.h"
#include "app_link.h"
#include "generic_hid.h"
#include "bt_driver.h"
#include "kbm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "daemon_syscalls.h"

static int g_hUsbd = 0;
static const char* controller_type_to_str(ControllerType type);
static const char* controller_type_to_id(ControllerType type);

// libSceUsbd dynamic function pointers
typedef int32_t (*sceUsbdInit_t)(void);
typedef void    (*sceUsbdExit_t)(void);
typedef ssize_t (*sceUsbdGetDeviceList_t)(libusb_device***);
typedef void    (*sceUsbdFreeDeviceList_t)(libusb_device**);
typedef int32_t (*sceUsbdGetDeviceDescriptor_t)(libusb_device*, struct libusb_device_descriptor*);
typedef int32_t (*sceUsbdGetActiveConfigDescriptor_t)(libusb_device*, struct libusb_config_descriptor**);
typedef void    (*sceUsbdFreeConfigDescriptor_t)(struct libusb_config_descriptor*);
typedef int32_t (*sceUsbdOpen_t)(libusb_device*, libusb_device_handle**);
typedef void    (*sceUsbdClose_t)(libusb_device_handle*);
typedef int32_t (*sceUsbdClaimInterface_t)(libusb_device_handle*, int32_t);
typedef int32_t (*sceUsbdReleaseInterface_t)(libusb_device_handle*, int32_t);
typedef int32_t (*sceUsbdInterruptTransfer_t)(libusb_device_handle*, uint8_t, uint8_t*, int32_t, int32_t*, uint32_t);
typedef int32_t (*sceUsbdControlTransfer_t)(libusb_device_handle*, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char*, uint16_t, uint32_t);
typedef int32_t (*sceUsbdCheckConnected_t)(libusb_device_handle*);
typedef int32_t (*sceUsbdClearHalt_t)(libusb_device_handle*, uint8_t);
typedef int32_t (*sceUsbdDetachKernelDriver_t)(libusb_device_handle*, int32_t);
typedef int32_t (*sceUsbdKernelDriverActive_t)(libusb_device_handle*, int32_t);
typedef int32_t (*sceUsbdSetInterfaceAltSetting_t)(libusb_device_handle*, int32_t, int32_t);
typedef int32_t (*sceUsbdGetConfiguration_t)(libusb_device_handle*, int32_t*);
typedef int32_t (*sceUsbdSetConfiguration_t)(libusb_device_handle*, int32_t);
typedef int32_t (*sceUsbdGetConfigDescriptor_t)(libusb_device*, uint8_t, struct libusb_config_descriptor**);
typedef uint8_t (*sceUsbdGetBusNumber_t)(libusb_device*);
typedef uint8_t (*sceUsbdGetDeviceAddress_t)(libusb_device*);

static sceUsbdInit_t                       p_sceUsbdInit = NULL;
static sceUsbdExit_t                       p_sceUsbdExit = NULL;
static sceUsbdGetDeviceList_t              p_sceUsbdGetDeviceList = NULL;
static sceUsbdFreeDeviceList_t             p_sceUsbdFreeDeviceList = NULL;
static sceUsbdGetDeviceDescriptor_t        p_sceUsbdGetDeviceDescriptor = NULL;
static sceUsbdGetActiveConfigDescriptor_t  p_sceUsbdGetActiveConfigDescriptor = NULL;
static sceUsbdFreeConfigDescriptor_t       p_sceUsbdFreeConfigDescriptor = NULL;
static sceUsbdOpen_t                       p_sceUsbdOpen = NULL;
static sceUsbdClose_t                      p_sceUsbdClose = NULL;
static sceUsbdClaimInterface_t             p_sceUsbdClaimInterface = NULL;
static sceUsbdReleaseInterface_t           p_sceUsbdReleaseInterface = NULL;
static sceUsbdInterruptTransfer_t          p_sceUsbdInterruptTransfer = NULL;
static sceUsbdControlTransfer_t            p_sceUsbdControlTransfer = NULL;
static sceUsbdCheckConnected_t             p_sceUsbdCheckConnected = NULL;
static sceUsbdClearHalt_t                  p_sceUsbdClearHalt = NULL;
static sceUsbdDetachKernelDriver_t         p_sceUsbdDetachKernelDriver = NULL;
static sceUsbdKernelDriverActive_t         p_sceUsbdKernelDriverActive = NULL;
static sceUsbdSetInterfaceAltSetting_t     p_sceUsbdSetInterfaceAltSetting = NULL;
static sceUsbdGetConfiguration_t           p_sceUsbdGetConfiguration = NULL;
static sceUsbdSetConfiguration_t           p_sceUsbdSetConfiguration = NULL;
static sceUsbdGetConfigDescriptor_t        p_sceUsbdGetConfigDescriptor = NULL;
static sceUsbdGetBusNumber_t               p_sceUsbdGetBusNumber = NULL;
static sceUsbdGetDeviceAddress_t           p_sceUsbdGetDeviceAddress = NULL;

int32_t usbd_get_active_config_descriptor(libusb_device* dev, struct libusb_config_descriptor** config) {
    if (p_sceUsbdGetActiveConfigDescriptor && p_sceUsbdGetActiveConfigDescriptor(dev, config) == 0 && *config) {
        return 0;
    }
    if (p_sceUsbdGetConfigDescriptor && p_sceUsbdGetConfigDescriptor(dev, 0, config) == 0 && *config) {
        return 0;
    }
    return -1;
}

void usbd_free_config_descriptor(struct libusb_config_descriptor* config) {
    if (p_sceUsbdFreeConfigDescriptor && config) {
        p_sceUsbdFreeConfigDescriptor(config);
    }
}

static int load_usbd(void) {
    if (g_hUsbd != 0) return 0;

    int h = 0;
    if (daemon_sys_load_prx("/system/common/lib/libSceUsbd.sprx", &h) < 0 || h == 0) {
        if (daemon_sys_load_prx("libSceUsbd.sprx", &h) < 0 || h == 0) {
            daemon_log(LOG_LEVEL_ERROR, "Failed to load libSceUsbd.sprx");
            return -1;
        }
    }
    g_hUsbd = h;

    daemon_sys_dlsym(g_hUsbd, "sceUsbdInit", (void**)&p_sceUsbdInit);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdExit", (void**)&p_sceUsbdExit);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetDeviceList", (void**)&p_sceUsbdGetDeviceList);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdFreeDeviceList", (void**)&p_sceUsbdFreeDeviceList);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetDeviceDescriptor", (void**)&p_sceUsbdGetDeviceDescriptor);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetActiveConfigDescriptor", (void**)&p_sceUsbdGetActiveConfigDescriptor);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdFreeConfigDescriptor", (void**)&p_sceUsbdFreeConfigDescriptor);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdOpen", (void**)&p_sceUsbdOpen);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdClose", (void**)&p_sceUsbdClose);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdClaimInterface", (void**)&p_sceUsbdClaimInterface);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdReleaseInterface", (void**)&p_sceUsbdReleaseInterface);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdInterruptTransfer", (void**)&p_sceUsbdInterruptTransfer);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdControlTransfer", (void**)&p_sceUsbdControlTransfer);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdCheckConnected", (void**)&p_sceUsbdCheckConnected);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdClearHalt", (void**)&p_sceUsbdClearHalt);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdDetachKernelDriver", (void**)&p_sceUsbdDetachKernelDriver);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdKernelDriverActive", (void**)&p_sceUsbdKernelDriverActive);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdSetInterfaceAltSetting", (void**)&p_sceUsbdSetInterfaceAltSetting);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetConfiguration", (void**)&p_sceUsbdGetConfiguration);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdSetConfiguration", (void**)&p_sceUsbdSetConfiguration);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetConfigDescriptor", (void**)&p_sceUsbdGetConfigDescriptor);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetBusNumber", (void**)&p_sceUsbdGetBusNumber);
    daemon_sys_dlsym(g_hUsbd, "sceUsbdGetDeviceAddress", (void**)&p_sceUsbdGetDeviceAddress);

    if (p_sceUsbdInit) {
        p_sceUsbdInit();
    }
    daemon_log(LOG_LEVEL_INFO, "libSceUsbd initialized successfully (handle=0x%X)", g_hUsbd);
    return 0;
}

void usb_driver_pair_api(UsbPairApi *api) {
    *api = (UsbPairApi){
        .list = p_sceUsbdGetDeviceList, .free_list = p_sceUsbdFreeDeviceList, .descriptor = p_sceUsbdGetDeviceDescriptor,
        .open = p_sceUsbdOpen, .close = p_sceUsbdClose, .detach = p_sceUsbdDetachKernelDriver,
        .claim = p_sceUsbdClaimInterface, .release = p_sceUsbdReleaseInterface,
        .interrupt = p_sceUsbdInterruptTransfer, .control = p_sceUsbdControlTransfer,
        .bus = p_sceUsbdGetBusNumber, .address = p_sceUsbdGetDeviceAddress,
    };
}

// One virtual pad fed by a USB controller. Two-port adapters use two of them.
typedef struct {
    int slot;
    OrbisPadData last;
    bool share_combo_active, share_was_down, share_hold_forwarded;
    uint64_t share_down_since_us, share_tap_until_us;
    uint64_t last_report_us;
    // Only the twin adapter waits for a deliberate Cross hold before joining.
    enum { PORT_WAIT_RELEASE, PORT_DEFAULT, PORT_JOINING } state;
    uint64_t wake_since_us, join_us, retry_us, chord_since_us, touch_until_us;
    bool suppress_chord, suppress_wake, ps_chord_down;
} UsbPad;

typedef struct {
    uint32_t src_bit;
    uint32_t dst_bit;
} ButtonRemapRule;

#define MAX_REMAP_RULES 32

// One more controller in a device that has several (Issue #163): another interface of the same handle, which belongs
// to the first one. The player joins with a button, so that nobody gets a second player when playing alone.
typedef struct {
    bool on;
    bool waiting;                   // nobody plays with it
    bool released, pressed;         // since it waits: no button was down, a button was down
    uint64_t away_us;               // when its wireless controller was turned off, 0 = it is there
} ExtraPlayer;

// Everything that belongs to one physical USB controller (Issues #137, #144)
typedef struct {
    UsbControllerState usb;
    libusb_device_handle *handle;
    libusb_device *dev;
    uint8_t bus, address;
    int claimed_interface;
    uint32_t claimed_keyboards;     // bit n = interface n
    UsbPad primary, secondary;
    ExtraPlayer extra;
    uint32_t buttons;               // down now, before the rules
    uint64_t buttons_us;            // since when
    ButtonRemapRule remap_rules[MAX_REMAP_RULES];
    int remap_rule_count;

    int logged_first_report, logged_x360_report, logged_xone_report, logged_generic_report;
    uint32_t last_switch_buttons, last_stadia_buttons;
    int last_guide_pressed;
    uint8_t xboxone_guide;
    XboxOneReport xone_last;    // last input report as sent by the controller
    bool xone_share;            // Share button in that report
    bool xone_resend;           // a short tap was held for one frame, the real state still has to be sent
    int consecutive_disconnects, consecutive_transfer_errors, consecutive_timeouts;
    int x360_ep_out_stalls, xone_ep_out_stalls, ds4_ep_out_stalls;
    int ds4_foreign_reports;    // consecutive reports that are not in PS4 format
    int x360_wireless_present;
    bool switch_pro_full_mode, switch_pro_clone_handshake_tried;

    // When the controller was connected, to suppress spurious notifications for multi-mode
    // controllers that re-enumerate (e.g. Trust GXT Muta 542 DS4->Switch Pro).
    uint64_t connect_time_us;
    uint64_t gip_init_us;   // last GIP start sequence sent to a Flydigi Vader 5S
    int gip_init_retries;
    bool is_reenum_ds4; // true when DS4 third-party claimed as re-enum step
} UsbDevice;

#define USB_DEVICE_INIT { .claimed_interface = -1, .x360_wireless_present = -1, \
                          .primary = { .slot = -1 }, .secondary = { .slot = -1 } }

static UsbDevice s_devices[USB_MAX_CONTROLLERS] = { [0 ... USB_MAX_CONTROLLERS - 1] = USB_DEVICE_INIT };
static UsbDevice *s_usb = &s_devices[0];

// The driver code below works on the selected controller through these names.
#define g_usb_state                        (s_usb->usb)
#define g_dev_handle                       (s_usb->handle)
#define g_cur_dev                          (s_usb->dev)
#define g_claimed_interface                (s_usb->claimed_interface)
#define s_claimed_keyboards                (s_usb->claimed_keyboards)
#define s_primary                          (s_usb->primary)
#define s_secondary                        (s_usb->secondary)
#define s_remap_rules                      (s_usb->remap_rules)
#define s_remap_rule_count                 (s_usb->remap_rule_count)
#define s_logged_first_report              (s_usb->logged_first_report)
#define s_logged_x360_report               (s_usb->logged_x360_report)
#define s_logged_xone_report               (s_usb->logged_xone_report)
#define s_logged_generic_report            (s_usb->logged_generic_report)
#define s_last_sw_btn                      (s_usb->last_switch_buttons)
#define s_last_stadia_btn                  (s_usb->last_stadia_buttons)
#define s_last_guide_pressed               (s_usb->last_guide_pressed)
#define s_xboxone_guide                    (s_usb->xboxone_guide)
#define s_consecutive_disconnects          (s_usb->consecutive_disconnects)
#define s_consecutive_transfer_errors      (s_usb->consecutive_transfer_errors)
#define s_consecutive_timeouts             (s_usb->consecutive_timeouts)
#define s_x360_ep_out_stalls               (s_usb->x360_ep_out_stalls)
#define s_xone_ep_out_stalls               (s_usb->xone_ep_out_stalls)
#define s_ds4_ep_out_stalls                (s_usb->ds4_ep_out_stalls)
#define s_x360_wireless_present            (s_usb->x360_wireless_present)
#define s_switch_pro_full_mode             (s_usb->switch_pro_full_mode)
#define s_switch_pro_clone_handshake_tried (s_usb->switch_pro_clone_handshake_tried)
#define s_usb_connect_time_us              (s_usb->connect_time_us)
#define s_usb_is_reenum_ds4                (s_usb->is_reenum_ds4)

// Full scan passes left after a topology change while a controller is already connected
#define USB_EXTRA_SCAN_PASSES 4
static int s_scan_passes_left = 0;

static void usb_select(int device) {
    s_usb = &s_devices[device];
    generic_hid_select(device);
    translator_select(device);
}

static int usb_selected(void) {
    return (int)(s_usb - s_devices);
}

static bool usb_in_use(int device) {
    return s_devices[device].usb.connected && s_devices[device].handle;
}

// USB devices, whatever the number of their players
static int usb_active_count(void) {
    int count = 0;
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        if (usb_in_use(i) && !s_devices[i].extra.on) count++;
    }
    return count;
}

// Virtual pad device_key: controller index and port (1 or 2). The first controller keeps keys 0 and 1.
static uint64_t usb_pad_key(int port) {
    return (uint64_t)usb_selected() * 2 + (port == 2 ? 1 : 0);
}

static void close_controller(void);

// Track multi-mode Switch Pro / DS4 clones cycling on the USB bus (e.g. GXtrust Muta 542)
static uint64_t s_last_switch_clone_seen_us = 0;
static uint64_t s_last_unclaimed_ds4_disconnect_us = 0;
static int      s_unclaimed_ds4_cycle_count = 0;
static bool     s_force_claim_cycling_ds4 = false;
static uint16_t s_cached_sony_vid = 0;
static uint16_t s_cached_sony_pid = 0;
static int      s_cached_sony_result = -1;

// What went wrong with a model that is on the bus, to try again without disturbing. Forgotten once it is unplugged.
#define MAX_USB_TROUBLES 16
#define USB_FAILURE_PAUSE_US 15000000ULL
typedef struct {
    uint16_t vid, pid;
    bool     rejected;          // no interface is a gamepad: leave it to the PS4 (headsets, DACs, mice, keyboards)
    uint8_t  hid_index;         // HID interface to try, the previous ones are not a gamepad
    uint8_t  silent_reads;      // times it did not send its report descriptor
    uint8_t  claim_failures;    // consecutive
    uint64_t retry_us;          // not before this time
} UsbTrouble;
static UsbTrouble s_troubles[MAX_USB_TROUBLES];
static int s_trouble_count = 0;

static UsbTrouble *find_trouble(uint16_t vid, uint16_t pid) {
    for (int i = 0; i < s_trouble_count; i++) {
        if (s_troubles[i].vid == vid && s_troubles[i].pid == pid) return &s_troubles[i];
    }
    return NULL;
}

static UsbTrouble *note_trouble(uint16_t vid, uint16_t pid) {
    UsbTrouble *trouble = find_trouble(vid, pid);
    if (trouble) return trouble;
    // Table full: reuse the last entry
    trouble = &s_troubles[s_trouble_count < MAX_USB_TROUBLES ? s_trouble_count++ : MAX_USB_TROUBLES - 1];
    *trouble = (UsbTrouble){ .vid = vid, .pid = pid };
    return trouble;
}

// Universal per-controller button remapping (Issue #59: supports all native and generic controllers via VVVV_PPPP.ini)
#define REMAP_BTN_COUNT 17
typedef struct {
    const char* name;
    uint32_t    bit;
} RemapButtonDef;

static const RemapButtonDef s_remap_btns[REMAP_BTN_COUNT] = {
    { "cross",    DS4_BUTTON_CROSS },
    { "circle",   DS4_BUTTON_CIRCLE },
    { "square",   DS4_BUTTON_SQUARE },
    { "triangle", DS4_BUTTON_TRIANGLE },
    { "l1",       DS4_BUTTON_L1 },
    { "r1",       DS4_BUTTON_R1 },
    { "l2",       DS4_BUTTON_L2 },
    { "r2",       DS4_BUTTON_R2 },
    { "l3",       DS4_BUTTON_L3 },
    { "r3",       DS4_BUTTON_R3 },
    { "share",    DS4_BUTTON_SHARE },
    { "create",   DS4_BUTTON_SHARE },
    { "options",  DS4_BUTTON_OPTIONS },
    { "touchpad", DS4_BUTTON_TOUCHPAD },
    { "ps",       DS4_BUTTON_PS },
    { "up",       DS4_BUTTON_DPAD_UP },
    { "down",     DS4_BUTTON_DPAD_DOWN }
};

// Buttons that a DualShock 4 does not have: only on the left side of a rule
static const RemapButtonDef s_extra_btns[] = {
    { "xbox_share", DS4_EXTRA_XBOX_SHARE },
    { "mute",       DS4_EXTRA_MUTE },
    { "back_left",  DS4_EXTRA_BACK_LEFT },
    { "back_right", DS4_EXTRA_BACK_RIGHT },
    { "fn_left",    DS4_EXTRA_FN_LEFT },
    { "fn_right",   DS4_EXTRA_FN_RIGHT }
};

// Bluetooth: DualSense, DualSense Edge, then the controllers of other brands
static struct {
    ButtonRemapRule rules[MAX_REMAP_RULES];
    int count;
    bool exists;
} s_bt_remap, s_bt_edge_remap, s_bt_more_remap[5];

// One Joy-Con has the file of the left one on both sides, a pair the file of the charging grip. bt_driver_app_pads() tells the app
static const struct { uint16_t vid, pid; } s_bt_more[5] = {
    { SWITCH_PRO_VID, SWITCH_PRO_PID }, { SWITCH_PRO_VID, SWITCH_JOYCON_L_PID }, { SWITCH_PRO_VID, SWITCH_JOYCON_GRIP_PID }, { XBOX_VID, XBOXONE_PID_S_BT },
    { XBOX_VID, XBOXONE_PID_SERIES_BT }
};

static bool remap_str_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (*b + 32) : *b;
        if (ca != cb) return false;
        a++; b++;
    }
    return (*a == '\0' && *b == '\0');
}

static bool parse_remap_btn_name(const char* name, uint32_t* out_bit) {
    if (!name || !out_bit) return false;
    if (remap_str_eq(name, "none") || remap_str_eq(name, "disabled")) {
        *out_bit = 0;
        return true;
    }
    if (remap_str_eq(name, "left")  || remap_str_eq(name, "dpad_left"))  { *out_bit = DS4_BUTTON_DPAD_LEFT;  return true; }
    if (remap_str_eq(name, "right") || remap_str_eq(name, "dpad_right")) { *out_bit = DS4_BUTTON_DPAD_RIGHT; return true; }
    if (remap_str_eq(name, "dpad_up"))   { *out_bit = DS4_BUTTON_DPAD_UP;   return true; }
    if (remap_str_eq(name, "dpad_down")) { *out_bit = DS4_BUTTON_DPAD_DOWN; return true; }
    if (remap_str_eq(name, "a")) { *out_bit = DS4_BUTTON_CROSS;    return true; }
    if (remap_str_eq(name, "b")) { *out_bit = DS4_BUTTON_CIRCLE;   return true; }
    if (remap_str_eq(name, "x")) { *out_bit = DS4_BUTTON_SQUARE;   return true; }
    if (remap_str_eq(name, "y")) { *out_bit = DS4_BUTTON_TRIANGLE; return true; }
    if (remap_str_eq(name, "lb") || remap_str_eq(name, "l"))  { *out_bit = DS4_BUTTON_L1; return true; }
    if (remap_str_eq(name, "rb") || remap_str_eq(name, "r"))  { *out_bit = DS4_BUTTON_R1; return true; }
    if (remap_str_eq(name, "lt") || remap_str_eq(name, "zl")) { *out_bit = DS4_BUTTON_L2; return true; }
    if (remap_str_eq(name, "rt") || remap_str_eq(name, "zr")) { *out_bit = DS4_BUTTON_R2; return true; }
    if (remap_str_eq(name, "ls")) { *out_bit = DS4_BUTTON_L3; return true; }
    if (remap_str_eq(name, "rs")) { *out_bit = DS4_BUTTON_R3; return true; }
    if (remap_str_eq(name, "view") || remap_str_eq(name, "back") ||
        remap_str_eq(name, "select") || remap_str_eq(name, "minus")) {
        *out_bit = DS4_BUTTON_SHARE;
        return true;
    }
    if (remap_str_eq(name, "menu") || remap_str_eq(name, "start") || remap_str_eq(name, "plus")) {
        *out_bit = DS4_BUTTON_OPTIONS;
        return true;
    }
    if (remap_str_eq(name, "home") || remap_str_eq(name, "guide")) {
        *out_bit = DS4_BUTTON_PS;
        return true;
    }
    for (int i = 0; i < REMAP_BTN_COUNT; i++) {
        if (remap_str_eq(name, s_remap_btns[i].name)) {
            *out_bit = s_remap_btns[i].bit;
            return true;
        }
    }
    return false;
}

static bool parse_remap_source(const char* name, uint32_t* out_bit) {
    for (size_t i = 0; i < sizeof(s_extra_btns) / sizeof(s_extra_btns[0]); i++) {
        if (remap_str_eq(name, s_extra_btns[i].name)) {
            *out_bit = s_extra_btns[i].bit;
            return true;
        }
    }
    return parse_remap_btn_name(name, out_bit);
}

// Returns true when there is a file, also without any rule
static bool load_controller_remap_ini_into(uint16_t vid, uint16_t pid, ButtonRemapRule* out_rules, int* out_count) {
    *out_count = 0;
    if (vid == 0 && pid == 0) return false;

    char path[128];
    snprintf(path, sizeof(path), "/data/onefamily/controllers/%04X_%04X.ini", vid, pid);
    int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) {
        snprintf(path, sizeof(path), "/user/data/onefamily/controllers/%04X_%04X.ini", vid, pid);
        fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    }
    if (fd < 0) return false;

    char buf[2048];
    memset(buf, 0, sizeof(buf));
    int n = daemon_sys_read(fd, buf, sizeof(buf) - 1);
    daemon_sys_close(fd);
    if (n <= 0) return false;

    char* line = buf;
    while (line && *line) {
        char* next = strchr(line, '\n');
        if (next) *next++ = '\0';

        while (*line == ' ' || *line == '\t' || *line == '\r') line++;
        if (*line == '\0' || *line == '#' || *line == ';' || *line == '[') {
            line = next;
            continue;
        }

        char* eq = strchr(line, '=');
        if (eq && *out_count < MAX_REMAP_RULES) {
            *eq = '\0';
            char* key = line;
            char* val = eq + 1;
            char* kend = key + strlen(key) - 1;
            while (kend > key && (*kend == ' ' || *kend == '\t' || *kend == '\r')) *kend-- = '\0';
            while (*val == ' ' || *val == '\t' || *val == '\r') val++;
            char* vend = val + strlen(val) - 1;
            while (vend > val && (*vend == ' ' || *vend == '\t' || *vend == '\r')) *vend-- = '\0';

            if ((strncmp(key, "remap_", 6) == 0 || strncmp(key, "REMAP_", 6) == 0)) {
                key += 6;
            }
            uint32_t src_bit = 0, dst_bit = 0;
            if (parse_remap_source(key, &src_bit) && src_bit != 0 && parse_remap_btn_name(val, &dst_bit)) {
                daemon_log(LOG_LEVEL_INFO, "  Remap rule [%d]: %s (0x%08X) -> %s (0x%08X)",
                           *out_count, key, src_bit, val, dst_bit);
                out_rules[*out_count].src_bit = src_bit;
                out_rules[*out_count].dst_bit = dst_bit;
                (*out_count)++;
            }
        }
        line = next;
    }

    if (*out_count > 0) {
        daemon_log(LOG_LEVEL_INFO, "Loaded %d custom button remap rule(s) from %s", *out_count, path);
    }
    return true;
}

static void load_controller_remap_ini(uint16_t vid, uint16_t pid) {
    load_controller_remap_ini_into(vid, pid, s_remap_rules, &s_remap_rule_count);
}

void usb_driver_load_remap_for_bt(void) {
    s_bt_remap.exists = load_controller_remap_ini_into(0x054C, SONY_DUALSENSE_PID, s_bt_remap.rules, &s_bt_remap.count);
    s_bt_edge_remap.exists = load_controller_remap_ini_into(0x054C, SONY_DUALSENSE_EDGE_PID, s_bt_edge_remap.rules, &s_bt_edge_remap.count);
    for (int i = 0; i < 5; i++) {
        s_bt_more_remap[i].exists = load_controller_remap_ini_into(s_bt_more[i].vid, s_bt_more[i].pid, s_bt_more_remap[i].rules, &s_bt_more_remap[i].count);
    }
}

// All rules see the original state, so two buttons can be swapped. L2/R2 are analog too: the value has to
// follow the rule, otherwise a remapped or disabled trigger still acts in games that read the analog axis.
static void apply_remap_rules(const ButtonRemapRule *rules, int count, OrbisPadData *ds4) {
    const uint32_t orig_btns = ds4->buttons;
    const uint8_t orig_l2 = ds4->analogButtons.l2, orig_r2 = ds4->analogButtons.r2;
    for (int i = 0; i < count; i++) {
        ds4->buttons &= ~rules[i].src_bit;
        if (rules[i].src_bit == DS4_BUTTON_L2) ds4->analogButtons.l2 = 0;
        if (rules[i].src_bit == DS4_BUTTON_R2) ds4->analogButtons.r2 = 0;
    }
    for (int i = 0; i < count; i++) {
        bool pressed = (orig_btns & rules[i].src_bit) != 0;
        uint8_t value = pressed ? 255 : 0;
        if (rules[i].src_bit == DS4_BUTTON_L2 && orig_l2 != 0) value = orig_l2;
        if (rules[i].src_bit == DS4_BUTTON_R2 && orig_r2 != 0) value = orig_r2;
        if (pressed) ds4->buttons |= rules[i].dst_bit;
        if (rules[i].dst_bit == DS4_BUTTON_L2 && value > ds4->analogButtons.l2) ds4->analogButtons.l2 = value;
        if (rules[i].dst_bit == DS4_BUTTON_R2 && value > ds4->analogButtons.r2) ds4->analogButtons.r2 = value;
    }
    // Still there: Mute has no rule
    if ((ds4->buttons & DS4_EXTRA_MUTE) && g_daemon_config.dualsense_mute_action == 1) ds4->buttons |= DS4_BUTTON_TOUCHPAD;
    ds4->buttons &= ~DS4_EXTRA_MASK;
}

// ButtonProfile::load() of the Companion App makes the same choice.
void usb_driver_apply_bt_remap(OrbisPadData* ds4, uint16_t vid, uint16_t pid) {
    if (!ds4) return;
    for (int i = 0; i < 5; i++) {
        if (s_bt_more[i].vid != vid || s_bt_more[i].pid != pid) continue;
        apply_remap_rules(s_bt_more_remap[i].rules, s_bt_more_remap[i].count, ds4);
        return;
    }
    bool edge = false;
    if (pid == SONY_DUALSENSE_EDGE_PID) edge = s_bt_edge_remap.exists; // before, both models had one file
    else if (pid == 0) edge = s_bt_remap.count == 0;                   // model not known: the file that has rules
    if (edge) apply_remap_rules(s_bt_edge_remap.rules, s_bt_edge_remap.count, ds4);
    else apply_remap_rules(s_bt_remap.rules, s_bt_remap.count, ds4);
}

void usb_driver_reload_remap(void) {
    int previous = usb_selected();
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        usb_select(i);
        if (g_usb_state.connected) {
            load_controller_remap_ini(g_usb_state.vid, g_usb_state.pid);
        }
    }
    usb_select(previous);
    usb_driver_load_remap_for_bt();
}

static bool is_twin_usb(void) {
    return g_usb_state.type == CONTROLLER_GENERIC_HID && generic_hid_is_twin();
}

static bool primary_needs_slot(void) {
    // Both the initial claim and the deferred open path must respect idle ports.
    return s_primary.slot < 0 && !is_twin_usb() && !s_usb->extra.waiting;
}

static void close_usb_pads(void) {
    if (s_secondary.slot >= 0) vpad_slot_close(s_secondary.slot);
    if (s_primary.slot >= 0) vpad_slot_close(s_primary.slot);
    s_primary = (UsbPad){ .slot = -1 };
    s_secondary = (UsbPad){ .slot = -1 };
}

// Keyboard interfaces of a controller (8BitDo and GameSir dongles): claimed so that the PS4 does not see a keyboard.
// Only once the controller itself is ours, so ordinary keyboards and headsets are never touched (Issue #119).
static void claim_keyboards(libusb_device_handle *h, uint32_t interfaces) {
    for (int i = 0; i < 32; i++) {
        if (!(interfaces & (1u << i))) continue;
        int detach_ret = p_sceUsbdDetachKernelDriver ? p_sceUsbdDetachKernelDriver(h, i) : -1;
        int claim_ret = p_sceUsbdClaimInterface(h, i);
        if (claim_ret == 0) s_claimed_keyboards |= 1u << i;
        daemon_log(LOG_LEVEL_INFO, "Secondary keyboard IF %d: detach=0x%08X, claim=0x%08X", i, detach_ret, claim_ret);
    }
}

static void release_keyboards(libusb_device_handle *h) {
    for (int i = 0; i < 32 && p_sceUsbdReleaseInterface; i++) {
        if (s_claimed_keyboards & (1u << i)) p_sceUsbdReleaseInterface(h, i);
    }
    s_claimed_keyboards = 0;
}

// The handle stays open: the first controller of the device closes it
static void close_extra_player(void) {
    daemon_log(LOG_LEVEL_INFO, "One more player (IF %d) closed", g_claimed_interface);
    close_usb_pads();
    generic_hid_reset();
    if (p_sceUsbdReleaseInterface) p_sceUsbdReleaseInterface(g_dev_handle, g_claimed_interface);
    *s_usb = (UsbDevice)USB_DEVICE_INIT;
}

static void close_controller(void) {
    if (s_usb->extra.on) {
        close_extra_player();
        return;
    }
    int self = usb_selected();
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        if (!g_dev_handle || !s_devices[i].extra.on || s_devices[i].handle != g_dev_handle) continue;
        usb_select(i);
        close_extra_player();
        usb_select(self);
    }

    bool had_vpad = vpad_slot_is_active(s_primary.slot) || vpad_slot_is_active(s_secondary.slot);
    uint16_t closing_vid = g_usb_state.vid;
    uint16_t closing_pid = g_usb_state.pid;
    int had_any_reports = s_logged_first_report;
    int had_errors = s_consecutive_transfer_errors;

    // Detect fast-disconnect re-enumeration: a DS4 third-party (multi-mode clone cycling personality)
    // that disconnects within 2 seconds with zero input reports is just re-enumerating.
    // Suppress the user-visible notifications to avoid spam (e.g. Trust GXT Muta 542 DS4->Switch Pro).
    uint64_t alive_us = (s_usb_connect_time_us > 0) ? (daemon_sys_time_us() - s_usb_connect_time_us) : UINT64_MAX;
    bool is_reenum_disconnect = (s_usb_is_reenum_ds4 && !had_any_reports && alive_us < 2000000ULL);
    s_usb_connect_time_us = 0;
    s_usb_is_reenum_ds4 = false;

    close_usb_pads();
    generic_hid_reset();
    if (g_dev_handle) {
        release_keyboards(g_dev_handle);
        if (g_claimed_interface >= 0 && p_sceUsbdReleaseInterface) {
            p_sceUsbdReleaseInterface(g_dev_handle, g_claimed_interface);
        }
        if (p_sceUsbdClose) {
            p_sceUsbdClose(g_dev_handle);
        }
        g_dev_handle = NULL;
    }
    g_claimed_interface = -1;
    g_cur_dev = NULL;
    s_usb->bus = s_usb->address = 0;
    g_usb_state.connected = false;
    s_xboxone_guide = 0;
    memset(&s_usb->xone_last, 0, sizeof(s_usb->xone_last));
    s_usb->xone_resend = s_usb->xone_share = false;
    s_logged_first_report = 0;
    s_logged_x360_report = 0;
    s_logged_xone_report = 0;
    s_logged_generic_report = 0;
    s_last_guide_pressed = 0;
    s_consecutive_disconnects = 0;
    s_consecutive_transfer_errors = 0;
    s_consecutive_timeouts = 0;
    s_x360_ep_out_stalls = 0;
    s_xone_ep_out_stalls = 0;
    s_ds4_ep_out_stalls = 0;
    s_usb->ds4_foreign_reports = 0;
    s_x360_wireless_present = -1;
    s_switch_pro_full_mode = false;
    s_switch_pro_clone_handshake_tried = false;
    s_remap_rule_count = 0;

    // Notification loop mitigation: if controller closed due to persistent transfer errors without streaming,
    // apply a 15-second cooldown before attempting to claim this device again.
    if (!had_any_reports && closing_vid != 0 && had_errors >= 25) {
        note_trouble(closing_vid, closing_pid)->retry_us = daemon_sys_time_us() + USB_FAILURE_PAUSE_US;
        daemon_log(LOG_LEVEL_WARN, "Controller VID:0x%04X PID:0x%04X entered 15s cooldown (persistent transfer errors=%d)",
                   closing_vid, closing_pid, had_errors);
    }

    if (had_any_reports || had_errors < 25) {
        s_scan_passes_left = USB_EXTRA_SCAN_PASSES; // it may come straight back while another one is in use
    }

    if (is_reenum_disconnect) {
        daemon_log(LOG_LEVEL_INFO, "Controller disconnected from USB (re-enumeration: personality switch in progress)");
    } else {
        daemon_log(LOG_LEVEL_INFO, "Controller disconnected from USB");
        if (had_vpad) {
            daemon_notify("OneFamily: Controller Disconnected");
        }
    }
}

// Gives the interfaces back when a controller cannot be used after all
static void abandon_claim(libusb_device_handle *h) {
    release_keyboards(h);
    if (p_sceUsbdReleaseInterface && g_claimed_interface >= 0) p_sceUsbdReleaseInterface(h, g_claimed_interface);
    p_sceUsbdClose(h);
    g_claimed_interface = -1;
    g_dev_handle = NULL;
    g_cur_dev = NULL;
    s_usb->bus = s_usb->address = 0;
    g_usb_state.connected = false;
}

static int send_init_packet(const uint8_t* pkt, int len) {
    if (!g_dev_handle || !p_sceUsbdInterruptTransfer || g_usb_state.endpoint_out == 0) return -1;
    int transferred = 0;
    int r = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_out, (uint8_t*)pkt, len, &transferred, 20);
    if (r != 0 && p_sceUsbdClearHalt) {
        p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_out);
    }
    return r;
}

static int send_gip_ack(const uint8_t* pkt, int len) {
    if (!g_dev_handle || !p_sceUsbdInterruptTransfer || g_usb_state.endpoint_out == 0) return -1;
    int transferred = 0;
    return p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_out, (uint8_t*)pkt, len, &transferred, 5);
}

static uint8_t s_gip_init_seq = 1;

// Flydigi Vader 5S (Issue #143): leaves the USB bus and comes back in a loop when it only gets the
// Power On command. It expects identify ACK, LED, authentication done, then Power On.
#define VADER5S_GUARD_US   300000ULL
#define VADER5S_RETRY_US  1000000ULL
#define VADER5S_RETRIES   5

static bool is_vader5s(void) {
    return g_usb_state.vid == 0x37D7 && g_usb_state.pid == 0x2801;
}

static void send_vader5s_start(void) {
    uint64_t now = daemon_sys_time_us();
    if (s_usb->gip_init_us != 0 && now - s_usb->gip_init_us < VADER5S_GUARD_US) return;

    uint8_t ack_identify[] = { 0x01, 0x20, s_gip_init_seq++, 0x09, 0x00, 0x04, 0x20, 0x3A, 0x00, 0x00, 0x00, 0x80, 0x00 };
    uint8_t led_on[]       = { 0x0A, 0x20, s_gip_init_seq++, 0x03, 0x00, 0x01, 0x14 };
    uint8_t auth_done[]    = { 0x06, 0x20, s_gip_init_seq++, 0x02, 0x01, 0x00 };
    uint8_t power_on[]     = { 0x05, 0x20, s_gip_init_seq++, 0x01, 0x00 };
    int r[4];
    r[0] = send_init_packet(ack_identify, sizeof(ack_identify));
    daemon_sys_usleep(10000);
    r[1] = send_init_packet(led_on, sizeof(led_on));
    daemon_sys_usleep(10000);
    r[2] = send_init_packet(auth_done, sizeof(auth_done));
    daemon_sys_usleep(10000);
    r[3] = send_init_packet(power_on, sizeof(power_on));
    s_usb->gip_init_us = daemon_sys_time_us();
    daemon_log(LOG_LEVEL_INFO, "Flydigi Vader 5S start sequence sent (ack=0x%X, led=0x%X, auth=0x%X, power=0x%X)",
               r[0], r[1], r[2], r[3]);
}

static void send_gip_announce_response(void) {
    if (is_vader5s()) {
        send_vader5s_start();
        return;
    }
    uint8_t start_cmd[] = { 0x05, 0x20, s_gip_init_seq++, 0x01, 0x00 };
    send_init_packet(start_cmd, sizeof(start_cmd));
    if (g_usb_state.vid == 0x045E) {
        uint8_t led_cmd[] = { 0x0A, 0x20, s_gip_init_seq++, 0x03, 0x00, 0x01, 0x14 };
        send_init_packet(led_cmd, sizeof(led_cmd));
    } else if (g_usb_state.vid == 0x0E6F || g_usb_state.vid == 0x10F5) {
        uint8_t pdp_init1[] = { 0x0a, 0x20, s_gip_init_seq++, 0x03, 0x00, 0x01, 0x14 };
        send_init_packet(pdp_init1, sizeof(pdp_init1));
        uint8_t pdp_init2[] = { 0x06, 0x20, s_gip_init_seq++, 0x02, 0x01, 0x00 };
        send_init_packet(pdp_init2, sizeof(pdp_init2));
    }
}

static void init_gip_controller(void) {
    daemon_log(LOG_LEVEL_INFO, "Sending GIP initialization handshake (VID=0x%04X, PID=0x%04X)...",
               g_usb_state.vid, g_usb_state.pid);

    if (is_vader5s()) {
        send_vader5s_start();
        s_xone_ep_out_stalls = 0;
        return;
    }

    // PowerA MOGA XP-Ultra (0x20D6:0x4005 - Issue #23 & AGENTS.md Section 4.3):
    // Only send standard GIP power-on without proprietary PowerA init/rumble packets that stall EP_IN.
    bool is_powera_moga = (g_usb_state.vid == 0x20D6 && g_usb_state.pid == 0x4005);

    // 1. Power On / Host connection request (Generic Xbox One baseline)
    uint8_t start_cmd[] = { 0x05, 0x20, s_gip_init_seq++, 0x01, 0x00 };
    send_init_packet(start_cmd, sizeof(start_cmd));
    daemon_sys_usleep(10000);

    // 2. Mode switch / host wake-up packet (Linux xpad: Xbox One S 0x02EA only)
    if (g_usb_state.vid == 0x045E && g_usb_state.pid == 0x02EA) {
        uint8_t s_init[] = { 0x05, 0x20, s_gip_init_seq++, 0x0F, 0x06 };
        send_init_packet(s_init, sizeof(s_init));
        daemon_sys_usleep(10000);
    }

    // 2b. Solid LED on Microsoft Xbox One / Series X|S controllers (Issue #104: stop blinking Xbox Guide button)
    if (g_usb_state.vid == 0x045E) {
        uint8_t led_cmd[] = { 0x0A, 0x20, s_gip_init_seq++, 0x03, 0x00, 0x01, 0x14 };
        send_init_packet(led_cmd, sizeof(led_cmd));
        daemon_sys_usleep(10000);
    }

    // 3. Vendor specific handshakes:
    // Only send PowerA / Hori sequences to PowerA (0x20D6, excluding MOGA XP-Ultra) or Hori (0x0F0D) controllers
    if ((g_usb_state.vid == 0x20D6 && !is_powera_moga) || g_usb_state.vid == 0x0F0D) {
        uint8_t powera_init[] = { 0x01, 0x20, s_gip_init_seq++, 0x09, 0x00, 0x04, 0x20, 0x3a, 0x00, 0x00, 0x00, 0x80, 0x00 };
        send_init_packet(powera_init, sizeof(powera_init));
        daemon_sys_usleep(10000);

        uint8_t powera_rumble_start[] = {
            0x09, 0x00, s_gip_init_seq++, 0x09, 0x00, 0x0F, 0x00, 0x00, 0x1D, 0x1D, 0xFF, 0x00, 0x00
        };
        send_init_packet(powera_rumble_start, sizeof(powera_rumble_start));
        daemon_sys_usleep(10000);

        uint8_t powera_rumble_stop[] = {
            0x09, 0x00, s_gip_init_seq++, 0x09, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
        };
        send_init_packet(powera_rumble_stop, sizeof(powera_rumble_stop));
        daemon_sys_usleep(10000);
    }
    // Only send PDP / Victrix / Turtle Beach sequences to PDP (0x0E6F) or Turtle Beach (0x10F5)
    else if (g_usb_state.vid == 0x0E6F || g_usb_state.vid == 0x10F5) {
        uint8_t pdp_init1[] = { 0x0a, 0x20, s_gip_init_seq++, 0x03, 0x00, 0x01, 0x14 };
        send_init_packet(pdp_init1, sizeof(pdp_init1));
        daemon_sys_usleep(10000);

        uint8_t pdp_init2[] = { 0x06, 0x20, s_gip_init_seq++, 0x02, 0x01, 0x00 };
        send_init_packet(pdp_init2, sizeof(pdp_init2));
        daemon_sys_usleep(10000);
    }

    s_xone_ep_out_stalls = 0;
}

static void send_xbox360_led(libusb_device_handle* h, uint8_t ep_out, int is_wireless, int player) {
    if (ep_out && p_sceUsbdInterruptTransfer && h) {
        int transferred = 0;
        int ir = 0;
        if (is_wireless) {
            // Linux xpad: XTYPE_XBOX360W sends a 12-byte LED command via RF header:
            // byte[0]=0x00, byte[1]=0x00, byte[2]=0x08, byte[3]=0x40 + (cmd % 16), byte[4..11]=0x00
            // Command 0x02: LED 1 / top-left blink, then steady on (Player 1), 0x03: the next one
            uint8_t led_pkt[12] = { 0x00, 0x00, 0x08, (uint8_t)(0x41 + player), 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
            ir = p_sceUsbdInterruptTransfer(h, ep_out, led_pkt, sizeof(led_pkt), &transferred, 100);
        } else {
            uint8_t led_pkt[3] = { 0x01, 0x03, (uint8_t)(0x01 + player) };
            ir = p_sceUsbdInterruptTransfer(h, ep_out, led_pkt, sizeof(led_pkt), &transferred, 100);
        }
        daemon_log(LOG_LEVEL_INFO, "Xbox 360 LED %d command sent (ret=0x%08X, wireless=%d)", player, ir, is_wireless);
        if (ir != 0 && p_sceUsbdClearHalt) {
            daemon_log(LOG_LEVEL_WARN, "Xbox 360 LED command rejected (0x%08X), executing ClearHalt on ep_out=0x%02X", ir, ep_out);
            p_sceUsbdClearHalt(h, ep_out);
            daemon_sys_usleep(5000);
        }
        if (ir == 0x802400FF || ir == 0x80240009) {
            // Wireless dongles (e.g. GuliKit KK3 Max 2.4GHz adapter) do not have LEDs and return 0x802400FF (Pipe Stall).
            // Permanently disable EP_OUT commands to avoid stalling the dongle's USB engine or flooding retries.
            // Note: Transient timeouts (0x80240007) are ignored to preserve rumble for wired controllers that answer slowly.
            s_x360_ep_out_stalls = 5;
        }
    }
}

static void init_xbox360_controller(libusb_device_handle* h, uint8_t interface_num, uint8_t ep_out, int is_wireless, int player) {
    if (h && p_sceUsbdClearHalt && g_usb_state.endpoint_in) {
        p_sceUsbdClearHalt(h, g_usb_state.endpoint_in);
        daemon_sys_usleep(5000);
    }

    daemon_log(LOG_LEVEL_INFO, "Sending Xbox 360 clone wake-up handshake (Shanwan/xpad, IF=%d)...", interface_num);
    uint8_t dummy[20];
    memset(dummy, 0, sizeof(dummy));
    if (p_sceUsbdControlTransfer && h) {
        // Linux xpad: bmRequestType=0xC1 (Vendor Interface IN), bRequest=0x01, wValue=0x0100, wIndex=interface_num, len=20
        int ret = p_sceUsbdControlTransfer(h, 0xC1, 0x01, 0x0100, interface_num, dummy, sizeof(dummy), 100);
        daemon_log(LOG_LEVEL_INFO, "Xbox 360 clone control handshake sent (ret=0x%08X)", ret);
    }

    send_xbox360_led(h, ep_out, is_wireless, player);
}



static int switch_pro_send_and_wait(const uint8_t* tx, int tx_len, uint8_t expected_ack, int timeout_ms) {
    if (!g_dev_handle || !p_sceUsbdInterruptTransfer || g_usb_state.endpoint_out == 0 || g_usb_state.endpoint_in == 0) return -1;

    int transferred = 0;
    int r = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_out, (uint8_t*)tx, tx_len, &transferred, 100);
    if (r != 0) {
        daemon_log(LOG_LEVEL_WARN, "Switch Pro send failed (ret=0x%08X)", r);
        return r;
    }

    uint64_t end_time = daemon_sys_time_us() + (uint64_t)timeout_ms * 1000;
    uint8_t rx[64];
    while (daemon_sys_time_us() < end_time) {
        transferred = 0;
        int in_ret = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_in, rx, sizeof(rx), &transferred, 20);
        if (in_ret == 0 && transferred > 0) {
            daemon_log(LOG_LEVEL_INFO, "Switch Pro handshake recv [%d bytes]: rx[0]=0x%02X rx[1]=0x%02X",
                       transferred, rx[0], (transferred > 1 ? rx[1] : 0));
            if (expected_ack == 0) {
                return 0; // Don't care about specific ack, packet successfully drained
            }
            if (rx[0] == 0x81 && (expected_ack == 0xFF || rx[1] == expected_ack)) {
                return 0; // Matched expected proprietary ACK
            }
        }
        daemon_sys_usleep(2000);
    }

    return -1; // Timed out waiting for ack
}

static bool is_official_nintendo_switch_pro(libusb_device_handle* h, const struct libusb_device_descriptor* desc) {
    if (!h || !p_sceUsbdControlTransfer || !desc) return false;
    if (desc->idVendor != SWITCH_PRO_VID ||
        (desc->idProduct != SWITCH_PRO_PID && desc->idProduct != SWITCH_JOYCON_GRIP_PID)) {
        return false;
    }

    int any_string_read = 0;

    // 1. Query Manufacturer String Descriptor (index desc->iManufacturer)
    if (desc->iManufacturer != 0) {
        uint8_t str_buf[64];
        memset(str_buf, 0, sizeof(str_buf));
        int ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, (0x03 << 8) | desc->iManufacturer, 0x0409, str_buf, sizeof(str_buf), 150);
        if (ret < 0) {
            daemon_sys_usleep(5000);
            ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, (0x03 << 8) | desc->iManufacturer, 0x0000, str_buf, sizeof(str_buf), 150);
        }

        if (ret >= 4 && str_buf[1] == 0x03) {
            any_string_read = 1;
            if (ret >= 18 && str_buf[0] >= 18) {
                // Check for "Nintendo" in UTF-16LE: 'N', 0, 'i', 0, 'n', 0, 't', 0, 'e', 0, 'n', 0, 'd', 0, 'o', 0
                static const uint8_t nintendo_sig[16] = {
                    'N', 0x00, 'i', 0x00, 'n', 0x00, 't', 0x00,
                    'e', 0x00, 'n', 0x00, 'd', 0x00, 'o', 0x00
                };
                if (memcmp(&str_buf[2], nintendo_sig, sizeof(nintendo_sig)) == 0) {
                    daemon_log(LOG_LEVEL_INFO, "Device verified as Official Nintendo Switch Pro Controller via USB manufacturer descriptor");
                    return true;
                }
            }
        }
    }

    // 2. Query Product String Descriptor (index desc->iProduct)
    if (desc->iProduct != 0) {
        uint8_t str_buf[64];
        memset(str_buf, 0, sizeof(str_buf));
        int ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, (0x03 << 8) | desc->iProduct, 0x0409, str_buf, sizeof(str_buf), 150);
        if (ret < 0) {
            daemon_sys_usleep(5000);
            ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, (0x03 << 8) | desc->iProduct, 0x0000, str_buf, sizeof(str_buf), 150);
        }

        if (ret >= 4 && str_buf[1] == 0x03) {
            any_string_read = 1;
            if (ret >= 30 && str_buf[0] >= 30) {
                // Check for "Pro Controller" in UTF-16LE
                static const uint8_t pro_ctrl_sig[28] = {
                    'P', 0x00, 'r', 0x00, 'o', 0x00, ' ', 0x00,
                    'C', 0x00, 'o', 0x00, 'n', 0x00, 't', 0x00,
                    'r', 0x00, 'o', 0x00, 'l', 0x00, 'l', 0x00,
                    'e', 0x00, 'r', 0x00
                };
                if (memcmp(&str_buf[2], pro_ctrl_sig, sizeof(pro_ctrl_sig)) == 0) {
                    daemon_log(LOG_LEVEL_INFO, "Device verified as Official Nintendo Pro Controller via USB product descriptor");
                    return true;
                }
            }
        }
    }

    // If the device is 0x057E:0x2009 with non-zero string indices, but EP0 string reads timed out/failed,
    // treat as Official Nintendo Switch Pro so the 0x80 0x02 / 0x80 0x04 wake-up sequence is still attempted.
    if (!any_string_read && desc->iManufacturer != 0 && desc->iProduct != 0) {
        daemon_log(LOG_LEVEL_INFO, "Switch Pro (0x057E:0x2009) string descriptor read failed — attempting official 0x80 handshake");
        return true;
    }

    if (desc->idVendor == SWITCH_PRO_VID && desc->idProduct == SWITCH_PRO_PID) {
        s_last_switch_clone_seen_us = daemon_sys_time_us();
    }
    daemon_log(LOG_LEVEL_INFO, "Device is a Switch Pro Clone (non-Nintendo descriptor) - passive mode enforced");
    return false;
}

static void switch_pro_send_subcommands(void) {
    uint8_t pkt[64];

    // Standard Switch Subcommands (AnyPad / Linux hid-nintendo model):
    // Step 1: Subcommand 0x03 (Set Input Report Mode to 0x30 Full Mode)
    // Note: Never send HID SET_REPORT (0x21, 0x09) on EP0 to Switch Pro controllers as EP0 stalls on output reports.
    for (int attempt = 1; attempt <= 3; attempt++) {
        memset(pkt, 0, sizeof(pkt));
        pkt[0] = 0x01; // Output report ID
        pkt[1] = attempt; // Packet counter
        pkt[2] = 0x00; pkt[3] = 0x01; pkt[4] = 0x40; pkt[5] = 0x40; // Neutral rumble L
        pkt[6] = 0x00; pkt[7] = 0x01; pkt[8] = 0x40; pkt[9] = 0x40; // Neutral rumble R
        pkt[10] = 0x03; // Subcommand: Set Input Mode
        pkt[11] = 0x30; // 0x30 = Standard full report mode
        int r = switch_pro_send_and_wait(pkt, sizeof(pkt), 0, 100);
        daemon_log(LOG_LEVEL_INFO, "Switch Pro SetInputMode 0x30 attempt %d ret=%d", attempt, r);
        if (r == 0) break;
        daemon_sys_usleep(10000);
    }

    // Step 2: Subcommand 0x40 (Enable IMU / Motion Sensors)
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x01;
    pkt[1] = 0x04;
    pkt[2] = 0x00; pkt[3] = 0x01; pkt[4] = 0x40; pkt[5] = 0x40;
    pkt[6] = 0x00; pkt[7] = 0x01; pkt[8] = 0x40; pkt[9] = 0x40;
    pkt[10] = 0x40; // Subcommand: Enable IMU
    pkt[11] = 0x01;
    switch_pro_send_and_wait(pkt, sizeof(pkt), 0, 50);

    // Step 3: Subcommand 0x48 (Enable Vibration)
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x01;
    pkt[1] = 0x05;
    pkt[2] = 0x00; pkt[3] = 0x01; pkt[4] = 0x40; pkt[5] = 0x40;
    pkt[6] = 0x00; pkt[7] = 0x01; pkt[8] = 0x40; pkt[9] = 0x40;
    pkt[10] = 0x48; // Subcommand: Enable Vibration
    pkt[11] = 0x01;
    switch_pro_send_and_wait(pkt, sizeof(pkt), 0, 50);

    // Step 4: Subcommand 0x30 (Player 1 LED)
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x01;
    pkt[1] = 0x06;
    pkt[2] = 0x00; pkt[3] = 0x01; pkt[4] = 0x40; pkt[5] = 0x40;
    pkt[6] = 0x00; pkt[7] = 0x01; pkt[8] = 0x40; pkt[9] = 0x40;
    pkt[10] = 0x30; // Subcommand: Set Player Lights
    pkt[11] = 0x01; // LED 1 ON
    switch_pro_send_and_wait(pkt, sizeof(pkt), 0, 50);
}

static bool switch_pro_handshake_from_81(void) {
    if (g_usb_state.endpoint_out == 0 || g_usb_state.endpoint_in == 0) return false;
    uint8_t cmd_pkt[2];

    // Verify controller responds with 0x81 0x02 ACK before sending any 0x01 UART subcommands.
    // Passive clones that do not implement the Switch Pro USB handshake never emit 0x81 0x01 0x00 0x03
    // and would never reach here or ACK 0x80 0x02 (AGENTS.md Section 4.2).
    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x02; // Handshake
    int r2 = switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x02, 250);
    daemon_log(LOG_LEVEL_INFO, "Switch Pro-compatible 0x80 0x02 handshake ret=%d", r2);
    if (r2 != 0) {
        return false;
    }
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x03; // HighSpeed baudrate
    switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x03, 200);
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x02; // Handshake repeat
    switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x02, 200);
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x04; // Force USB
    int r4 = switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x04, 200);
    daemon_log(LOG_LEVEL_INFO, "Switch Pro-compatible 0x80 0x04 Force USB ret=%d", r4);
    daemon_sys_usleep(5000);

    s_switch_pro_full_mode = true;
    switch_pro_send_subcommands();
    daemon_log(LOG_LEVEL_INFO, "Switch Pro-compatible USB handshake completed (full 0x30 mode enabled)");
    return true;
}

static void init_switch_pro_controller(libusb_device_handle* h, const struct libusb_device_descriptor* desc) {
    daemon_log(LOG_LEVEL_INFO, "Starting Switch Pro / Clone wake-up sequence...");
    s_switch_pro_full_mode = false;
    s_switch_pro_clone_handshake_tried = false;

    // 1. Distinguish official Nintendo from third-party clones:
    // Passive Switch Pro clones (like Trust GXT Muta, Nyko, PowerA, Shanwan) start streaming
    // standard HID input reports immediately without needing any 0x80 handshake or 0x01 subcommands.
    // Sending unprompted OUT commands to passive clones stalls them (0x802400FF / 0x80240004).
    // However, Switch Pro protocol controllers with non-Nintendo strings (e.g. GameSir Cyclone 2, Issue #148)
    // actively emit the Nintendo USB boot announcement packet (rx[0]=0x81, rx[1]=0x01, rx[3]=0x03)
    // requesting a 0x80 0x02 / 0x80 0x04 handshake. Passively check EP_IN first without writing anything.
    bool is_official = is_official_nintendo_switch_pro(h, desc);

    uint8_t probe_rx[64];
    int     probe_len  = 0;
    uint8_t cmd_pkt[2];
    int     handshake_r;

    if (!is_official) {
        if (g_usb_state.endpoint_out != 0 && g_usb_state.endpoint_in != 0 && p_sceUsbdInterruptTransfer) {
            memset(probe_rx, 0, sizeof(probe_rx));
            int pr = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_in, probe_rx, sizeof(probe_rx), &probe_len, 60);
            if (pr == 0 && probe_len >= 4 && probe_rx[0] == 0x81 && probe_rx[1] == 0x01 && probe_rx[3] == 0x03) {
                daemon_log(LOG_LEVEL_INFO, "Switch Pro-compatible controller (VID:0x%04X PID:0x%04X) requested 0x80 USB handshake (0x81 0x01 0x00 0x03)",
                           desc->idVendor, desc->idProduct);
                s_switch_pro_clone_handshake_tried = true;
                switch_pro_handshake_from_81();
                return;
            }
        }
        daemon_log(LOG_LEVEL_INFO, "Switch Pro Clone / Non-Pro controller (VID:0x%04X PID:0x%04X) - passive mode (no OUT commands)",
                   desc->idVendor, desc->idProduct);
        return;
    }

    // Drain any leftover input in the USB FIFO first
    for (int i = 0; i < 3; i++) {
        probe_len = 0;
        int dr = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_in, probe_rx, sizeof(probe_rx), &probe_len, 10);
        if (dr != 0 || probe_len == 0) break;
    }

    // If device has no OUT endpoint, it is an input-only clone: do NOT attempt OUT transfers
    if (g_usb_state.endpoint_out == 0) {
        daemon_log(LOG_LEVEL_INFO, "Switch Pro / Clone has no OUT endpoint — skipping 0x80 wake-up handshake (passive mode)");
        return;
    }

    s_switch_pro_full_mode = true;

    // 2. Official Switch Pro USB Handshake (0x80 commands):
    // The 0x80 command packet is strictly 2 BYTES (u8 buf[2] = { 0x80, cmd }),
    // matching Linux kernel hid-nintendo (joycon_send_usb).
    // Note: Always execute through 0x80 0x04 (Force USB) for official Nintendo Switch Pro controllers
    // even if an early ACK arrives slightly after the poll window, otherwise the controller stays in charging-only mode.
    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x01; // MAC / Status request
    switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x01, 200);
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x02; // Handshake
    handshake_r = switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x02, 300);
    daemon_log(LOG_LEVEL_INFO, "Switch Pro 0x80 0x02 handshake ret=%d", handshake_r);
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x03; // HighSpeed baudrate
    switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x03, 250);
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x02; // Handshake repeat
    switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x02, 250);
    daemon_sys_usleep(5000);

    cmd_pkt[0] = 0x80; cmd_pkt[1] = 0x04; // Force USB (mandatory for Official Switch Pro)
    switch_pro_send_and_wait(cmd_pkt, sizeof(cmd_pkt), 0x04, 250);
    daemon_sys_usleep(5000);

    switch_pro_send_subcommands();

    daemon_log(LOG_LEVEL_INFO, "Switch Pro initialization sequence completed");
}

static const char* controller_type_to_str(ControllerType type) {
    switch (type) {
        case CONTROLLER_XBOX360:  return "Xbox 360";
        case CONTROLLER_XBOXONE:  return "Xbox One/Series";
        case CONTROLLER_SWITCH:   return "Switch";
        case CONTROLLER_SWITCH_PRO:return "Switch Pro";
        case CONTROLLER_DS3:      return "DualShock 3";
        case CONTROLLER_DUALSENSE:return "DualSense";
        case CONTROLLER_STADIA:   return "Google Stadia";
        case CONTROLLER_GENERIC_HID:return "Generic HID Gamepad";
        case CONTROLLER_DS4:      return "DualShock 4";
        default:                  return "Unknown";
    }
}

static const char* controller_friendly_name(ControllerType type, uint16_t vid, uint16_t pid) {
    if (type == CONTROLLER_GENERIC_HID) {
        if (vid == 0x046D && pid == 0xC218) return "Logitech RumblePad 2";
        if (vid == 0x046D && pid == 0xC216) return "Logitech Dual Action";
        if (vid == 0x046D && (pid == 0xC219 || pid == 0xC21D)) return "Logitech F310/F710 DirectInput";
        if (vid == 0x2563) return "ShanWan Gamepad";
        if (vid == 0x20BC) return "Betop Gamepad";
        if (vid == 0x145F && pid == 0x02CD) return "Trust GXT 540 Yula";
        if (vid == 0x145F && pid == 0x02E3) return "Trust GXT 542 Muta";
        return "Generic HID Gamepad";
    }
    return controller_type_to_str(type);
}

static const char* controller_type_to_id(ControllerType type) {
    switch (type) {
        case CONTROLLER_XBOX360:   return "xbox360";
        case CONTROLLER_XBOXONE:   return "xboxone";
        case CONTROLLER_SWITCH:    return "switch";
        case CONTROLLER_SWITCH_PRO:return "switch_pro";
        case CONTROLLER_DS3:       return "ds3";
        case CONTROLLER_DUALSENSE: return "dualsense";
        case CONTROLLER_STADIA:    return "stadia";
        case CONTROLLER_GENERIC_HID:return "generic_hid";
        case CONTROLLER_DS4:       return "ds4";
        default:                   return "none";
    }
}

static int usb_get_string_ascii(libusb_device_handle* h, uint8_t idx, char* buf, size_t max_len) {
    if (!h || idx == 0 || !buf || max_len == 0 || !p_sceUsbdControlTransfer) return -1;
    uint8_t desc[256];
    memset(desc, 0, sizeof(desc));
    int ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, (0x03 << 8) | idx, 0x0409, desc, sizeof(desc), 100);
    if (ret < 0) {
        ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, (0x03 << 8) | idx, 0x0000, desc, sizeof(desc), 100);
    }
    if (ret >= 2 && desc[1] == 0x03) {
        int len = desc[0];
        if (len > ret) len = ret;
        size_t out_idx = 0;
        for (int i = 2; i < len && out_idx < max_len - 1; i += 2) {
            buf[out_idx++] = (char)desc[i];
        }
        buf[out_idx] = '\0';
        return (int)out_idx;
    }
    return -1;
}

static bool str_contains_nocase(const char* haystack, const char* needle) {
    if (!haystack || !needle || !*needle) return false;
    for (int i = 0; haystack[i]; i++) {
        int j = 0;
        while (needle[j] && haystack[i + j]) {
            char c1 = haystack[i + j];
            char c2 = needle[j];
            if (c1 >= 'a' && c1 <= 'z') c1 -= 32;
            if (c2 >= 'a' && c2 <= 'z') c2 -= 32;
            if (c1 != c2) break;
            j++;
        }
        if (!needle[j]) return true;
    }
    return false;
}

#define USB_MAX_SNAPSHOT_DEVICES 16

typedef struct {
    uint16_t vid;
    uint16_t pid;
    uint8_t  bDeviceClass;
} UsbDeviceSnapshot;

static UsbDeviceSnapshot s_last_bus_devices[USB_MAX_SNAPSHOT_DEVICES];
static int s_last_bus_device_count = -1; // -1 = first scan pending

static void get_device_location(libusb_device *dev, uint8_t *bus, uint8_t *address) {
    *bus = p_sceUsbdGetBusNumber ? p_sceUsbdGetBusNumber(dev) : 0;
    *address = p_sceUsbdGetDeviceAddress ? p_sceUsbdGetDeviceAddress(dev) : 0;
}

static bool is_device_in_use(libusb_device *dev) {
    uint8_t bus, address;
    get_device_location(dev, &bus, &address);
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        if (!s_devices[i].usb.connected || !s_devices[i].handle) continue;
        if (s_devices[i].dev == dev) return true;
        if (address != 0 && s_devices[i].bus == bus && s_devices[i].address == address) return true;
    }
    return false;
}

static const uint8_t s_ds3_output_template[49] = {
    0x01, /* Report ID 0x01 */
    0x00, /* padding */
    0xFF, 0x00, /* right (small) motor duration, on/off (0 or 1) */
    0xFF, 0x00, /* left (large) motor duration, force (0..255) */
    0x00, 0x00, 0x00, 0x00,
    0x02, /* LED_1 = 0x02 */
    0xFF, 0x27, 0x10, 0x00, 0x32, /* LED 4 */
    0xFF, 0x27, 0x10, 0x00, 0x32, /* LED 3 */
    0xFF, 0x27, 0x10, 0x00, 0x32, /* LED 2 */
    0xFF, 0x27, 0x10, 0x00, 0x32, /* LED 1 */
    0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

int usbd_is_sony_device(libusb_device* dev, const struct libusb_device_descriptor* desc) {
    if (!dev || !desc || desc->idVendor != SONY_VID) return 0;

    uint64_t now_us = daemon_sys_time_us();

    // 1. If a multi-mode clone (e.g. GXtrust Muta 542) recently enumerated as a Switch Pro clone,
    // claim its 0x054C:0x05C4 personality immediately (AGENTS.md Section 4.2).
    if (desc->idProduct == SONY_DS4_V1_PID) {
        if (s_force_claim_cycling_ds4 ||
            (s_last_switch_clone_seen_us != 0 && (now_us - s_last_switch_clone_seen_us) < 25000000ULL)) {
            s_force_claim_cycling_ds4 = true;
            daemon_log(LOG_LEVEL_INFO, "Device 0x%04X:0x%04X detected as multi-mode Switch/DS4 clone — claiming as CONTROLLER_DS4",
                       desc->idVendor, desc->idProduct);
            return 0;
        }
    }

    // 2. Structural USB Configuration Descriptor check for DS4 v1 (0x05C4) and DS4 v2 (0x09CC) (Issues #22, #77, #84, #87):
    // Every genuine Sony DualShock 4 (CUH-ZCT1 0x05C4 and CUH-ZCT2 0x09CC) exposes USB Audio interfaces
    // (bInterfaceClass == 0x01 for headset/speaker) alongside the HID interface (bNumInterfaces >= 3).
    // Third-party clones spoofing 0x054C:0x05C4 or 0x054C:0x09CC (e.g. GXtrust Muta 542, GameSir Cyclone 2, PS4 clones)
    // expose only the HID interface without USB Audio (bInterfaceClass == 0x01).
    if (desc->idProduct == SONY_DS4_V1_PID || desc->idProduct == SONY_DS4_V2_PID) {
        struct libusb_config_descriptor* cfg = NULL;
        if (usbd_get_active_config_descriptor(dev, &cfg) == 0 && cfg != NULL) {
            bool has_usb_audio = false;
            for (uint8_t i = 0; i < cfg->bNumInterfaces; i++) {
                const struct libusb_interface* iface = &cfg->interface[i];
                for (int j = 0; j < iface->num_altsetting; j++) {
                    if (iface->altsetting[j].bInterfaceClass == 0x01 /* LIBUSB_CLASS_AUDIO */) {
                        has_usb_audio = true;
                        break;
                    }
                }
                if (has_usb_audio) break;
            }
            uint8_t num_ifaces = cfg->bNumInterfaces;
            usbd_free_config_descriptor(cfg);

            if (!has_usb_audio) {
                daemon_log(LOG_LEVEL_INFO, "Device 0x%04X:0x%04X has %u interface(s) and no USB Audio class — claiming third-party DS4 clone",
                           desc->idVendor, desc->idProduct, (unsigned)num_ifaces);
                s_cached_sony_vid = desc->idVendor;
                s_cached_sony_pid = desc->idProduct;
                s_cached_sony_result = 0;
                return 0;
            }
        }
    }

    // 3. Return cached result if the USB bus topology has not changed since the last check
    // and at most 1 device on the bus shares this VID:PID
    int same_vid_pid_count = 0;
    for (int i = 0; i < s_last_bus_device_count && i < USB_MAX_SNAPSHOT_DEVICES; i++) {
        if (s_last_bus_devices[i].vid == desc->idVendor && s_last_bus_devices[i].pid == desc->idProduct) {
            same_vid_pid_count++;
        }
    }
    if (same_vid_pid_count <= 1 && s_cached_sony_result >= 0 &&
        s_cached_sony_vid == desc->idVendor && s_cached_sony_pid == desc->idProduct) {
        return s_cached_sony_result;
    }

    libusb_device_handle* h = NULL;
    if (p_sceUsbdOpen && p_sceUsbdOpen(dev, &h) == 0 && h != NULL) {
        char mfg[128] = {0};
        int r = (desc->iManufacturer != 0) ? usb_get_string_ascii(h, desc->iManufacturer, mfg, sizeof(mfg)) : -1;
        if (p_sceUsbdClose) p_sceUsbdClose(h);

        if (r >= 4) {
            daemon_log(LOG_LEVEL_INFO, "Device 0x%04X:0x%04X iManufacturer='%s'", desc->idVendor, desc->idProduct, mfg);
            // Both "Sony Computer Entertainment" and "Sony Interactive Entertainment" are left to the PS4, also on v1:
            // claimed, a charging DualShock 4 is read by the PS4 too, fails and comes back without end (Issue #157).
            if (str_contains_nocase(mfg, "SONY")) {
                s_cached_sony_vid = desc->idVendor;
                s_cached_sony_pid = desc->idProduct;
                s_cached_sony_result = 1;
                return 1;
            }
            s_cached_sony_vid = desc->idVendor;
            s_cached_sony_pid = desc->idProduct;
            s_cached_sony_result = 0;
            return 0; // Read successfully, does not contain "Sony" (e.g. GameSir, Brook, etc.)
        }
        // Issue #87: If string descriptor read was truncated or collided with Orbis OS EP0 traffic while
        // plugging a genuine DualShock 4 into USB for charging, NEVER hijack it unless it just cycled from Switch mode.
        if (desc->idProduct == SONY_DS4_V1_PID &&
            s_last_switch_clone_seen_us != 0 && (now_us - s_last_switch_clone_seen_us) < 25000000ULL) {
            daemon_log(LOG_LEVEL_INFO, "Device 0x054C:0x05C4 string read failed after Switch clone cycle — claiming as third-party DS4");
            s_force_claim_cycling_ds4 = true;
            return 0;
        }
    }
    // Default to treating Sony VID with USB Audio interfaces as genuine Sony so charging DS4s are never hijacked
    return 1;
}

static bool probe_microsoft_os_descriptor(libusb_device_handle* h) {
    if (!p_sceUsbdControlTransfer || !h) return false;

    // Microsoft OS 1.0 String Descriptor probe
    // Standard Device Request:
    // bmRequestType: 0x80 (DEVICE_TO_HOST | STANDARD | DEVICE)
    // bRequest:      0x06 (GET_DESCRIPTOR)
    // wValue:        0x03EE (Descriptor Type 0x03 = String, Index 0xEE)
    // wIndex:        0x0000 (neutral language / OS string)
    // wLength:       18 (0x12)
    uint8_t ms_desc[18];
    memset(ms_desc, 0, sizeof(ms_desc));

    int ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, 0x03EE, 0x0000, ms_desc, sizeof(ms_desc), 100);
    if (ret < 0) {
        // Fallback: try with wIndex = 0x0409 (English US) as some firmware requires language ID
        ret = p_sceUsbdControlTransfer(h, 0x80, 0x06, 0x03EE, 0x0409, ms_desc, sizeof(ms_desc), 100);
    }

    if (ret >= 14 && ms_desc[0] >= 14 && ms_desc[1] == 0x03) {
        // Verify "MSFT100" in UTF-16LE: 'M', 0, 'S', 0, 'F', 0, 'T', 0, '1', 0, '0', 0, '0', 0
        static const uint8_t msft100_sig[14] = {
            'M', 0x00, 'S', 0x00, 'F', 0x00, 'T', 0x00,
            '1', 0x00, '0', 0x00, '0', 0x00
        };
        if (memcmp(&ms_desc[2], msft100_sig, 14) == 0) {
            uint8_t vendor_code = (ret >= 17) ? ms_desc[16] : 0;
            daemon_log(LOG_LEVEL_INFO, "Device acknowledged Microsoft OS Descriptor (MSFT100, vendor_code=0x%02X)", vendor_code);

            // In Microsoft's protocol, if MSFT100 is returned, the host issues the vendor-specific query:
            // bmRequestType = 0xC0 (DEVICE_TO_HOST | VENDOR | DEVICE)
            // bRequest = vendor_code
            // wValue = 0x0000
            // wIndex = 0x0004 (Extended Compat ID feature descriptor)
            // Multi-mode controllers (Trust GXT Muta, etc.) use this secondary request to trigger personality switch to XInput.
            if (vendor_code != 0) {
                uint8_t compat_id[40];
                memset(compat_id, 0, sizeof(compat_id));
                int vc_ret = p_sceUsbdControlTransfer(h, 0xC0, vendor_code, 0x0000, 0x0004, compat_id, sizeof(compat_id), 100);
                daemon_log(LOG_LEVEL_INFO, "Microsoft Extended Compat ID query (code=0x%02X) returned %d", vendor_code, vc_ret);
            }
            return true;
        }
    }
    return false;
}

static void note_claim_failure(const struct libusb_device_descriptor *desc, const char *what, int iface, int ret) {
    UsbTrouble *trouble = note_trouble(desc->idVendor, desc->idProduct);
    if (trouble->claim_failures == 0) {
        daemon_log(LOG_LEVEL_WARN, "Device 0x%04X:0x%04X recognized but %s failed (IF %d, 0x%08X)",
                   desc->idVendor, desc->idProduct, what, iface, ret);
    }
    // At once a few times, then rarely
    if (trouble->claim_failures < 5) trouble->claim_failures++;
    else trouble->retry_us = daemon_sys_time_us() + USB_FAILURE_PAUSE_US;
}

// This HID interface is not a gamepad: go on with the next one, or leave the device alone if there is none
static void skip_hid_interface(libusb_device *dev, const struct libusb_device_descriptor *desc, int iface) {
    UsbTrouble *trouble = note_trouble(desc->idVendor, desc->idProduct);
    DetectedController next;
    trouble->silent_reads = 0;
    trouble->hid_index++;
    trouble->rejected = !generic_hid_detect(dev, trouble->hid_index, &next);
    daemon_log(LOG_LEVEL_INFO, "Generic HID (0x%04X:0x%04X): IF %d is not a gamepad, %s", desc->idVendor, desc->idProduct, iface,
               trouble->rejected ? "device left to the PS4 until it is unplugged" : "trying the next HID interface");
    if (!trouble->rejected && s_scan_passes_left < 1) s_scan_passes_left = 1;
}

// Takes the other controllers of a device whose first one was just claimed
static void claim_extra_players(libusb_device *dev, libusb_device_handle *h, const DetectedController *first) {
    if (!g_daemon_config.multi_usb) return;
    if (first->type == CONTROLLER_GENERIC_HID && (generic_hid_is_twin() || generic_hid_is_dual())) return; // both players are in one interface
    const int self = usb_selected();
    DetectedController at = *first, det;
    int player = 2;
    for (; player <= VPAD_MAX_SLOTS && controller_next_player(dev, &at, &det); at = det) {
        if (det.type == CONTROLLER_GENERIC_HID && generic_hid_can_skip(h, det.vid, det.pid, det.interface_num, false, p_sceUsbdControlTransfer)) continue;
        int place = self + 1;
        while (place < USB_MAX_CONTROLLERS && usb_in_use(place)) place++;
        if (place == USB_MAX_CONTROLLERS) break;

        if (p_sceUsbdDetachKernelDriver) p_sceUsbdDetachKernelDriver(h, det.interface_num);
        int ret = p_sceUsbdClaimInterface(h, det.interface_num);
        if (ret != 0) {
            daemon_log(LOG_LEVEL_WARN, "One more player: IF %d cannot be claimed (0x%08X)", det.interface_num, ret);
            continue;
        }
        if (det.alt_setting > 0 && p_sceUsbdSetInterfaceAltSetting) p_sceUsbdSetInterfaceAltSetting(h, det.interface_num, det.alt_setting);

        s_devices[place] = (UsbDevice)USB_DEVICE_INIT;
        s_devices[place].bus = s_devices[self].bus;
        s_devices[place].address = s_devices[self].address;
        usb_select(place);
        translator_motion_reset();
        g_dev_handle = h;
        g_cur_dev = dev;
        g_claimed_interface = det.interface_num;
        g_usb_state.connected = true;
        g_usb_state.vid = det.vid;
        g_usb_state.pid = det.pid;
        g_usb_state.type = det.type;
        g_usb_state.endpoint_in = det.ep_in;
        g_usb_state.endpoint_out = det.ep_out;
        g_usb_state.is_wireless = det.is_wireless;
        g_usb_state.bInterval = det.bInterval;
        g_usb_state.wMaxPacketSize = det.wMaxPacketSize;
        s_usb->extra = (ExtraPlayer){ .on = true, .waiting = true };
        s_usb_connect_time_us = daemon_sys_time_us();
        s_primary.last.leftStick.x = s_primary.last.leftStick.y = 128;
        s_primary.last.rightStick.x = s_primary.last.rightStick.y = 128;
        s_primary.last.connected = s_primary.last.count = 1;

        if (det.type == CONTROLLER_GENERIC_HID) {
            if (!generic_hid_setup(h, det.vid, det.pid, det.interface_num, p_sceUsbdControlTransfer) || generic_hid_is_twin() || generic_hid_is_dual()) {
                close_extra_player();
                usb_select(self);
                continue;
            }
        } else if (det.is_wireless) {
            // Linux xpad: asks the receiver if a controller is there. It answers like when one is turned on
            uint8_t ask[12] = { 0x08, 0x00, 0x0F, 0xC0 };
            send_init_packet(ask, sizeof(ask));
        } else {
            init_xbox360_controller(h, det.interface_num, det.ep_out, 0, player);
        }
        load_controller_remap_ini(det.vid, det.pid);
        daemon_log(LOG_LEVEL_INFO, "One more player: IF %d of 0x%04X:0x%04X (EP_IN:0x%02X, EP_OUT:0x%02X, interval=%dms) waits for a button",
                   det.interface_num, det.vid, det.pid, det.ep_in, det.ep_out, det.bInterval);
        usb_select(self);
        player++;
    }
}

static int scan_and_open(void) {
    if (g_dev_handle != NULL) return 0;
    if (!p_sceUsbdGetDeviceList || !p_sceUsbdFreeDeviceList) return -1;

    libusb_device** list = NULL;
    ssize_t count = p_sceUsbdGetDeviceList(&list);
    if (count <= 0 || !list) {
        if (s_last_bus_device_count != 0) {
            // Check if an unclaimed 0x054C:0x05C4 just dropped off the bus (watchdog reset of a multi-mode clone like Muta 542)
            uint64_t disc_now_us = daemon_sys_time_us();
            for (int i = 0; i < s_last_bus_device_count && i < USB_MAX_SNAPSHOT_DEVICES; i++) {
                if (s_last_bus_devices[i].vid == SONY_VID && s_last_bus_devices[i].pid == SONY_DS4_V1_PID) {
                    if (s_last_unclaimed_ds4_disconnect_us != 0 && (disc_now_us - s_last_unclaimed_ds4_disconnect_us) < 15000000ULL) {
                        s_unclaimed_ds4_cycle_count++;
                    } else {
                        s_unclaimed_ds4_cycle_count = 1;
                    }
                    s_last_unclaimed_ds4_disconnect_us = disc_now_us;
                }
                if (s_last_bus_devices[i].vid == SWITCH_PRO_VID && s_last_bus_devices[i].pid == SWITCH_PRO_PID) {
                    s_last_switch_clone_seen_us = disc_now_us;
                }
            }
            daemon_log(LOG_LEVEL_INFO, "USB Bus: 0 devices detected (bus empty)");
            s_last_bus_device_count = 0;
            memset(s_last_bus_devices, 0, sizeof(s_last_bus_devices));
            s_cached_sony_result = -1;
            s_trouble_count = 0;
        }
        if (s_force_claim_cycling_ds4 && s_last_unclaimed_ds4_disconnect_us != 0 &&
            (daemon_sys_time_us() - s_last_unclaimed_ds4_disconnect_us) > 20000000ULL) {
            s_force_claim_cycling_ds4 = false;
            s_unclaimed_ds4_cycle_count = 0;
        }
        if (list) p_sceUsbdFreeDeviceList(list);
        return -1;
    }

    // Capture current bus topology snapshot
    UsbDeviceSnapshot cur_devices[USB_MAX_SNAPSHOT_DEVICES];
    int cur_count = (count > USB_MAX_SNAPSHOT_DEVICES) ? USB_MAX_SNAPSHOT_DEVICES : (int)count;
    memset(cur_devices, 0, sizeof(cur_devices));

    for (int i = 0; i < cur_count; i++) {
        struct libusb_device_descriptor d;
        if (p_sceUsbdGetDeviceDescriptor(list[i], &d) == 0) {
            cur_devices[i].vid = d.idVendor;
            cur_devices[i].pid = d.idProduct;
            cur_devices[i].bDeviceClass = d.bDeviceClass;
        }
    }

    // Detect topology changes (device connected, disconnected, or changed)
    bool bus_changed = (cur_count != s_last_bus_device_count);
    if (!bus_changed) {
        for (int i = 0; i < cur_count; i++) {
            if (cur_devices[i].vid != s_last_bus_devices[i].vid ||
                cur_devices[i].pid != s_last_bus_devices[i].pid ||
                cur_devices[i].bDeviceClass != s_last_bus_devices[i].bDeviceClass) {
                bus_changed = true;
                break;
            }
        }
    }

    if (bus_changed) {
        // Check if a previously present 0x054C:0x05C4 or 0x057E:0x2009 vanished in this topology transition
        if (s_last_bus_device_count > 0) {
            for (int i = 0; i < s_last_bus_device_count && i < USB_MAX_SNAPSHOT_DEVICES; i++) {
                uint16_t old_vid = s_last_bus_devices[i].vid;
                uint16_t old_pid = s_last_bus_devices[i].pid;
                bool still_here = false;
                for (int j = 0; j < cur_count; j++) {
                    if (cur_devices[j].vid == old_vid && cur_devices[j].pid == old_pid) {
                        still_here = true;
                        break;
                    }
                }
                if (!still_here) {
                    uint64_t disc_now_us = daemon_sys_time_us();
                    if (old_vid == SONY_VID && old_pid == SONY_DS4_V1_PID) {
                        if (s_last_unclaimed_ds4_disconnect_us != 0 && (disc_now_us - s_last_unclaimed_ds4_disconnect_us) < 15000000ULL) {
                            s_unclaimed_ds4_cycle_count++;
                        } else {
                            s_unclaimed_ds4_cycle_count = 1;
                        }
                        s_last_unclaimed_ds4_disconnect_us = disc_now_us;
                    } else if (old_vid == SWITCH_PRO_VID && old_pid == SWITCH_PRO_PID) {
                        s_last_switch_clone_seen_us = disc_now_us;
                    }
                }
            }
        }
        // Forget the troubles of models that are no longer on the bus
        int write_idx = 0;
        for (int i = 0; i < s_trouble_count; i++) {
            bool present = false;
            for (int j = 0; j < cur_count; j++) {
                if (cur_devices[j].vid == s_troubles[i].vid && cur_devices[j].pid == s_troubles[i].pid) {
                    present = true;
                    break;
                }
            }
            if (present) {
                s_troubles[write_idx++] = s_troubles[i];
            }
        }
        s_trouble_count = write_idx;
        s_cached_sony_result = -1;

        daemon_log(LOG_LEVEL_INFO, "USB Bus topology change detected (%d devices on bus):", (int)count);
        for (int i = 0; i < cur_count; i++) {
            daemon_log(LOG_LEVEL_INFO, "  USB Device [%d]: VID:0x%04X PID:0x%04X (Class:0x%02X)",
                       i, cur_devices[i].vid, cur_devices[i].pid, cur_devices[i].bDeviceClass);
        }
        memcpy(s_last_bus_devices, cur_devices, sizeof(cur_devices));
        s_last_bus_device_count = cur_count;
        s_scan_passes_left = USB_EXTRA_SCAN_PASSES;
    }

    // With a controller already in use, only look at the devices again after something was plugged in
    if (usb_active_count() > 0) {
        if (s_scan_passes_left <= 0) {
            p_sceUsbdFreeDeviceList(list);
            return -1;
        }
        s_scan_passes_left--;
    }

    int found = 0;

    for (ssize_t i = 0; i < count && !found; i++) {
        libusb_device* dev = list[i];
        struct libusb_device_descriptor desc;
        if (p_sceUsbdGetDeviceDescriptor(dev, &desc) != 0) continue;
        if (is_device_in_use(dev) || kbm_uses_device(dev)) continue;

        // Not a gamepad, or it failed too many times just now
        const UsbTrouble *trouble = find_trouble(desc.idVendor, desc.idProduct);
        if (trouble && (trouble->rejected || daemon_sys_time_us() < trouble->retry_us)) continue;

        // Skip USB Hubs (Class 0x09) and Mass Storage (Class 0x08)
        if (desc.bDeviceClass == 0x09 || desc.bDeviceClass == 0x08) continue;

        controller_log_interfaces(dev, &desc);

        DetectedController det;
        memset(&det, 0, sizeof(det));
        if (controller_identify(dev, &desc, trouble ? trouble->hid_index : 0, &det)) {
            if (det.type == CONTROLLER_DUALSENSE) {
                static bool s_ds_usb_logged = false;
                if (!s_ds_usb_logged) {
                    daemon_log(LOG_LEVEL_INFO, "DualSense detected on USB: bypassing interface claim (charging mode only)");
                    s_ds_usb_logged = true;
                }
                continue; // Leave USB port free for charging, do not claim or stall
            }

            libusb_device_handle* h = NULL;
            int open_ret = p_sceUsbdOpen(dev, &h);
            if (open_ret != 0 || !h) note_claim_failure(&desc, "sceUsbdOpen", 0, open_ret);
            if (open_ret == 0 && h != NULL) {

                // Probe Microsoft OS String Descriptor (Index 0xEE "MSFT100"):
                // Skip MS OS probe for Nintendo VID 0x057E (stalls official Switch Pro EP0 before string check)
                // and for legacy PC DirectInput controllers (Logitech 0x046D, ShanWan 0x2563, Betop 0x20BC).
                bool is_legacy_hid = (desc.idVendor == 0x046D || desc.idVendor == 0x2563 || desc.idVendor == 0x20BC || desc.idVendor == SWITCH_PRO_VID);
                if (det.type == CONTROLLER_GENERIC_HID && !is_legacy_hid) {
                    if (probe_microsoft_os_descriptor(h)) {
                        daemon_sys_usleep(20000);
                        if (p_sceUsbdCheckConnected && p_sceUsbdCheckConnected(h) != 0) {
                            daemon_log(LOG_LEVEL_INFO, "Device detached following MS OS Descriptor probe (re-enumerating personality)");
                            p_sceUsbdClose(h);
                            continue;
                        }
                    }
                }

                // An interface that says it is not a gamepad is never taken from the PS4 (media keys, headsets): try the next one
                if (det.type == CONTROLLER_GENERIC_HID &&
                    generic_hid_can_skip(h, desc.idVendor, desc.idProduct, det.interface_num,
                                         !trouble || trouble->hid_index == 0, p_sceUsbdControlTransfer)) {
                    p_sceUsbdClose(h);
                    skip_hid_interface(dev, &desc, det.interface_num);
                    continue;
                }

                if (p_sceUsbdDetachKernelDriver) {
                    p_sceUsbdDetachKernelDriver(h, det.interface_num);
                }

                int claim_ret = p_sceUsbdClaimInterface(h, det.interface_num);
                if (claim_ret == 0) {
                    if (det.alt_setting > 0 && p_sceUsbdSetInterfaceAltSetting) {
                        int as_ret = p_sceUsbdSetInterfaceAltSetting(h, det.interface_num, det.alt_setting);
                        daemon_log(LOG_LEVEL_INFO, "SetInterfaceAltSetting(IF=%d, alt=%d) = 0x%08X", det.interface_num, det.alt_setting, as_ret);
                    }

                    g_dev_handle = h;
                    g_cur_dev = dev;
                    get_device_location(dev, &s_usb->bus, &s_usb->address);
                    translator_motion_reset();
                    g_claimed_interface = det.interface_num;
                    g_usb_state.connected = true;
                    g_usb_state.vid = desc.idVendor;
                    g_usb_state.pid = desc.idProduct;
                    g_usb_state.type = det.type;
                    g_usb_state.endpoint_in = det.ep_in;
                    g_usb_state.endpoint_out = det.ep_out;
                    g_usb_state.is_wireless = det.is_wireless;
                    g_usb_state.bInterval = det.bInterval;
                    g_usb_state.wMaxPacketSize = det.wMaxPacketSize;
                    found = 1;

                    s_usb_connect_time_us = daemon_sys_time_us();
                    s_usb_is_reenum_ds4 = false;

                    if (det.type == CONTROLLER_GENERIC_HID) {
                        if (!generic_hid_setup(h, desc.idVendor, desc.idProduct, det.interface_num, p_sceUsbdControlTransfer)) {
                            abandon_claim(h);
                            // Some controllers and receivers do not answer right after they are plugged in
                            UsbTrouble *silent = note_trouble(desc.idVendor, desc.idProduct);
                            if (generic_hid_was_described() || ++silent->silent_reads >= 3) {
                                skip_hid_interface(dev, &desc, det.interface_num);
                            } else if (s_scan_passes_left < 1) {
                                s_scan_passes_left = 1;
                            }
                            found = 0;
                            continue;
                        }
                    }
                    claim_keyboards(h, det.kbd_interfaces);
                    if (trouble) note_trouble(desc.idVendor, desc.idProduct)->claim_failures = 0;

                    const char* friendly_name = controller_friendly_name(det.type, desc.idVendor, desc.idProduct);
                    load_controller_remap_ini(desc.idVendor, desc.idProduct);

                    daemon_log(LOG_LEVEL_INFO, "Controller claimed: %s (VID:0x%04X PID:0x%04X, EP_IN:0x%02X, EP_OUT:0x%02X, interval=%dms, wireless=%d)",
                               friendly_name, desc.idVendor, desc.idProduct, det.ep_in, det.ep_out, det.bInterval, det.is_wireless);

                    memset(&s_primary.last, 0, sizeof(s_primary.last));
                    s_primary.last.leftStick.x = 128;
                    s_primary.last.leftStick.y = 128;
                    s_primary.last.rightStick.x = 128;
                    s_primary.last.rightStick.y = 128;
                    s_primary.last.connected = 1;
                    s_primary.last.count = 1;

                    if (det.type == CONTROLLER_XBOX360) {
                        init_xbox360_controller(h, det.interface_num, det.ep_out, det.is_wireless, 1);
                    } else if (det.type == CONTROLLER_XBOXONE) {
                        init_gip_controller();
                    } else if (det.type == CONTROLLER_DS3) {
                        if (h && p_sceUsbdClearHalt && g_usb_state.endpoint_in) {
                            p_sceUsbdClearHalt(h, g_usb_state.endpoint_in);
                            daemon_sys_usleep(5000);
                        }
                        if (p_sceUsbdControlTransfer) {
                            // 1. Linux hid-sony / Sixaxis operational mode activation: GET_REPORT Feature 0xF2 (Issue #52)
                            uint8_t op_buf[17];
                            memset(op_buf, 0, sizeof(op_buf));
                            int r_f2 = p_sceUsbdControlTransfer(h, 0xA1, 0x01, 0x03F2, det.interface_num, op_buf, sizeof(op_buf), 100);
                            daemon_log(LOG_LEVEL_INFO, "DualShock 3 operational mode query 0xF2 sent (ret=%d)", r_f2);

                            // 2. SET_REPORT Feature 0xF4 magic packet (standard 4-byte hid-sony payload)
                            uint8_t magic_c[4] = { 0x42, 0x0C, 0x00, 0x00 };
                            int cret = p_sceUsbdControlTransfer(h, DS3_MAGIC_REQ_TYPE, DS3_MAGIC_REQUEST, DS3_MAGIC_VALUE, det.interface_num, magic_c, sizeof(magic_c), 500);
                            if (cret < 0) {
                                uint8_t magic[5] = { 0xF4, 0x42, 0x03, 0x00, 0x00 };
                                cret = p_sceUsbdControlTransfer(h, DS3_MAGIC_REQ_TYPE, DS3_MAGIC_REQUEST, DS3_MAGIC_VALUE, det.interface_num, magic, sizeof(magic), 500);
                            }
                            daemon_log(LOG_LEVEL_INFO, "DualShock 3 operational handshake sent (ret=%d)", cret);

                            // 3. Only query Feature Report 0xF5 on third-party clones that rejected 0xF2;
                            // genuine Sony DS3 controllers treat 0xF5 as Bluetooth master MAC pairing and reset USB if queried after 0xF4.
                            if (r_f2 < 0) {
                                uint8_t dummy[64];
                                p_sceUsbdControlTransfer(h, 0xA1, 0x01, 0x03F5, det.interface_num, dummy, 8, 100);
                            }
                        }
                        daemon_sys_usleep(10000);
                        // 4. Send initial 49-byte LED 1 output report
                        uint8_t ds3_led[49];
                        memcpy(ds3_led, s_ds3_output_template, sizeof(ds3_led));
                        int transferred_led = 0;
                        int led_sent = 0;
                        if (det.ep_out && p_sceUsbdInterruptTransfer) {
                            if (p_sceUsbdInterruptTransfer(h, det.ep_out, ds3_led, sizeof(ds3_led), &transferred_led, 100) == 0) {
                                led_sent = 1;
                            }
                        }
                        if (!led_sent && p_sceUsbdControlTransfer) {
                            p_sceUsbdControlTransfer(h, 0x21, 0x09, 0x0201, det.interface_num, ds3_led, sizeof(ds3_led), 100);
                        }
                    } else if (det.type == CONTROLLER_DS4) {
                        if (h && p_sceUsbdClearHalt && g_usb_state.endpoint_in) {
                            p_sceUsbdClearHalt(h, g_usb_state.endpoint_in);
                            daemon_sys_usleep(5000);
                        }
                        if (det.ep_out && p_sceUsbdInterruptTransfer) {
                            DS4OutputReport init_out;
                            memset(&init_out, 0, sizeof(init_out));
                            init_out.report_id = 0x05;
                            init_out.valid_flag0 = 0x07;
                            init_out.lightbar_blue = 255;
                            int transferred_out = 0;
                            p_sceUsbdInterruptTransfer(h, det.ep_out, (uint8_t*)&init_out, sizeof(init_out), &transferred_out, 50);
                        }
                        if (g_daemon_config.disable_speaker) {
                            usb_driver_send_rumble(0, 0); // carries the speaker volume
                        }
                    } else if (det.type == CONTROLLER_SWITCH_PRO) {
                        init_switch_pro_controller(h, &desc);
                    } else if (det.type == CONTROLLER_GENERIC_HID && desc.idVendor == 0x046D) {
                        // Send initial Logitech lg2ff rumble stop (0xF3) so any latched motor state is cleared on claim
                        usb_driver_send_rumble(0, 0);
                    }

                    // Check if controller is still connected and alive after wake-up/handshake
                    if (p_sceUsbdCheckConnected && p_sceUsbdCheckConnected(h) != 0) {
                        daemon_log(LOG_LEVEL_WARN, "Controller detached during initialization handshake — aborting vpad allocation");
                        abandon_claim(h);
                        found = 0;
                        continue;
                    }

                    // Initialize Virtual DualShock 4 (Type 1) ONLY once controller is confirmed ready!
                    // Note: vpad_slot_open may return -16 (EBUSY) during the 2.5s multi-controller settle guard,
                    // in which case usb_driver_poll_step() retries opening without blocking input reads.
                    if (primary_needs_slot()) {
                        vpad_slot_open_dev(VPAD_SOURCE_USB, usb_pad_key(1), &s_primary.slot);
                    }
                    if (s_primary.slot >= 0) {
                        vpad_send_data_slot(s_primary.slot, &s_primary.last);
                    }

                    int slot = (s_primary.slot >= 0) ? vpad_get_assigned_slot_num(s_primary.slot) : 1;
                    if (is_twin_usb()) {
                        daemon_log(LOG_LEVEL_INFO, "Twin PS2 adapter ready, no virtual pads requested");
                    } else if (s_usb_is_reenum_ds4) {
                        // Suppress notification: this is a multi-mode clone in DS4 personality
                        // during re-enumeration. The user will see the notification only after the
                        // controller settles in its final mode (e.g. Switch Pro).
                        daemon_log(LOG_LEVEL_INFO, "OneFamily: %s claimed (re-enumeration: suppressing notification)", friendly_name);
                    } else if (slot >= 2) {
                        daemon_notify("OneFamily: %s (Player %d)", friendly_name, slot);
                    } else {
                        daemon_notify("OneFamily: %s Connected", friendly_name);
                    }
                    claim_extra_players(dev, h, &det);
                } else {
                    abandon_claim(h);
                    note_claim_failure(&desc, "ClaimInterface", det.interface_num, claim_ret);
                }
            }
        }
    }

    p_sceUsbdFreeDeviceList(list);
    return found ? 0 : -1;
}

static void send_device_rumble(int port, uint8_t large_motor, uint8_t small_motor);

static void send_usb_rumble(uint64_t key, uint8_t large_motor, uint8_t small_motor) {
    if (key >= USB_MAX_CONTROLLERS * 2) return;
    int previous = usb_selected();
    usb_select((int)(key / 2));
    send_device_rumble((key & 1) ? 2 : 1, large_motor, small_motor);
    usb_select(previous);
}

static void send_device_rumble(int port, uint8_t large_motor, uint8_t small_motor) {
    if (!g_dev_handle || !g_usb_state.connected || !p_sceUsbdInterruptTransfer) {
        return;
    }
    // Note: In-game rumble filtering is handled upstream in vpad.c via g_daemon_config.enable_rumble.
    // We allow direct calls to usb_driver_send_rumble so hardware diagnostic tests (e.g. Companion App tester)
    // can verify motor functionality regardless of in-game rumble configuration.

    // Switch input-only pads (PowerA, PDP, etc.) have no rumble hardware or endpoint OUT
    if (g_usb_state.type == CONTROLLER_SWITCH) {
        return;
    }

    uint8_t ep = g_usb_state.endpoint_out;
    if (ep == 0) {
        ep = (g_usb_state.type == CONTROLLER_XBOXONE) ? 0x02 : 0x01;
    }

    // Use a timeout >= endpoint bInterval (5ms on GameSir Cyclone 2, 8ms on Switch Pro, 10ms on Logitech)
    // so libSceUsbd does not abort the Interrupt OUT transfer before the USB frame is scheduled.
    uint32_t rumble_timeout_ms = (large_motor == 0 && small_motor == 0) ? 16 : 12;

    // Do not spam synchronous disk I/O on dynamic rumble steps to avoid thread latency
    int transferred = 0;
    if (g_usb_state.type == CONTROLLER_XBOX360) {
        if (g_usb_state.is_wireless) {
            // Wireless Xbox 360 Receiver Rumble (12 bytes)
            uint8_t pkt12[12] = {
                0x00, 0x01, 0x0F, 0xC0,
                0x00, large_motor, small_motor, 0x00,
                0x00, 0x00, 0x00, 0x00
            };
            p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt12, sizeof(pkt12), &transferred, rumble_timeout_ms);
        } else {
            if (s_x360_ep_out_stalls >= 5) {
                // If endpoint OUT is permanently stalled on this controller, avoid flooding
                return;
            }
            uint8_t pkt[8] = { 0x00, 0x08, 0x00, large_motor, small_motor, 0x00, 0x00, 0x00 };
            int ret = p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt, sizeof(pkt), &transferred, rumble_timeout_ms);
            if (ret != 0) {
                if (ret == 0x802400FF || ret == 0x80240009) {
                    s_x360_ep_out_stalls += 2;
                }
                uint8_t pkt4[4] = { 0x00, 0x04, large_motor, small_motor };
                int ret4 = p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt4, sizeof(pkt4), &transferred, rumble_timeout_ms);
                if (ret4 != 0) {
                    s_x360_ep_out_stalls += 3;
                } else {
                    s_x360_ep_out_stalls = 0;
                }
            } else {
                s_x360_ep_out_stalls = 0;
            }
        }
    } else if (g_usb_state.type == CONTROLLER_XBOXONE) {
        if (s_xone_ep_out_stalls >= 5) {
            return;
        }
        // If user disabled rumble, only permit stop commands (lg=0, sm=0)
        if (!g_daemon_config.enable_rumble && (large_motor > 0 || small_motor > 0)) {
            return;
        }
        static uint8_t s_xone_seq = 0;
        // Standard Microsoft GIP / Linux xpad.c Xbox One rumble packet (13 bytes)
        // Motor mask 0x0C selects Left Grip (0x04) and Right Grip (0x08) motors.
        // Motor mask 0x0F enables all motors; 0x0C targets grip motors exclusively
        // ensuring 3rd-party controllers without trigger motors (e.g. PowerA) never stall or reject.
        uint8_t pkt[13] = {
            0x09, 0x00, s_xone_seq++, 0x09,
            0x00, 0x0C, // Mode 0x00, Motor select: 0x04 (Left grip) | 0x08 (Right grip) = 0x0C
            0x00, 0x00, // Left/Right trigger motors: 0x00 (not present on 3rd-party)
            large_motor, // Left heavy grip motor (0..255)
            small_motor, // Right light grip motor (0..255)
            (large_motor > 0 || small_motor > 0) ? 0xFF : 0x00, // Duration (0xFF = continuous, 0 = stop)
            0x00, // Delay
            0x00  // Repeat count (0 = continuous until next packet)
        };
        int ret = p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt, sizeof(pkt), &transferred, 20);
        if (ret != 0) {
            // Issue #94: Ignore transient USB timeouts (0x80240007) so Xbox One vibration is never permanently disabled
            if (ret == 0x802400FF || ret == 0x80240009) {
                s_xone_ep_out_stalls += 2;
                if (p_sceUsbdClearHalt) {
                    p_sceUsbdClearHalt(g_dev_handle, ep);
                }
            } else if (ret != 0x80240007 && ret != -7) {
                s_xone_ep_out_stalls++;
            }
        } else {
            s_xone_ep_out_stalls = 0;
        }
    } else if (g_usb_state.type == CONTROLLER_DS3) {
        uint8_t pkt[49];
        memcpy(pkt, s_ds3_output_template, sizeof(pkt));
        pkt[2] = (small_motor > 0) ? 0xFE : 0x00;
        pkt[3] = (small_motor > 0) ? 0x01 : 0x00;
        pkt[4] = (large_motor > 0) ? 0xFE : 0x00;
        pkt[5] = large_motor;
        int sent = 0;
        if (ep != 0) {
            if (p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt, sizeof(pkt), &transferred, rumble_timeout_ms) == 0) {
                sent = 1;
            }
        }
        if (!sent && p_sceUsbdControlTransfer) {
            p_sceUsbdControlTransfer(g_dev_handle, 0x21, 0x09, 0x0201, g_claimed_interface, pkt, sizeof(pkt), 15);
        }
    } else if (g_usb_state.type == CONTROLLER_SWITCH_PRO) {
        if (!s_switch_pro_full_mode || ep == 0) {
            return;
        }
        uint8_t pkt[10];
        static uint8_t s_switch_rumble_cnt = 0;
        memset(pkt, 0, sizeof(pkt));
        pkt[0] = 0x10; // Output report ID: Rumble only
        pkt[1] = s_switch_rumble_cnt++ & 0x0F;
        // As on a DualShock 4 (and in Linux hid-nintendo): strong motor on the left, light motor on the right (Issue #132)
        encode_switch_rumble(&pkt[2], large_motor, large_motor);
        encode_switch_rumble(&pkt[6], small_motor, small_motor);

        p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt, sizeof(pkt), &transferred, rumble_timeout_ms);
    } else if (g_usb_state.type == CONTROLLER_STADIA) {
        // Stadia Rumble Output Report (Report ID 0x05, 5 bytes)
        // [0] = 0x05
        // [1..2] = strong_magnitude (16-bit LE, 0..65535)
        // [3..4] = weak_magnitude (16-bit LE, 0..65535)
        uint16_t strong = (uint16_t)large_motor * 257;
        uint16_t weak   = (uint16_t)small_motor * 257;
        uint8_t pkt[5] = {
            STADIA_REPORT_ID_RUMBLE,
            (uint8_t)(strong & 0xFF),
            (uint8_t)((strong >> 8) & 0xFF),
            (uint8_t)(weak & 0xFF),
            (uint8_t)((weak >> 8) & 0xFF)
        };
        int sent = 0;
        if (ep != 0) {
            if (p_sceUsbdInterruptTransfer(g_dev_handle, ep, pkt, sizeof(pkt), &transferred, rumble_timeout_ms) == 0) {
                sent = 1;
            }
        }
        if (!sent && p_sceUsbdControlTransfer) {
            p_sceUsbdControlTransfer(g_dev_handle, 0x21, 0x09, 0x0205, g_claimed_interface, pkt, sizeof(pkt), 10);
        }
    } else if (g_usb_state.type == CONTROLLER_DS4) {
        if (s_ds4_ep_out_stalls >= 5) {
            return;
        }
        DS4OutputReport pkt;
        memset(&pkt, 0, sizeof(pkt));
        pkt.report_id = 0x05;
        pkt.valid_flag0 = 0x07; // Rumble + LED valid
        if (g_daemon_config.disable_speaker) {
            pkt.valid_flag0 |= 0x80; // Volume enable flag with speaker volume 0x00 (reserved2[10] == offset 21)
        }
        pkt.motor_right = small_motor;
        pkt.motor_left = large_motor;
        pkt.lightbar_blue = 255; // Default blue LED
        if (ep != 0) {
            int ret = p_sceUsbdInterruptTransfer(g_dev_handle, ep, (uint8_t*)&pkt, sizeof(pkt), &transferred, rumble_timeout_ms);
            if (ret != 0) {
                if (ret == 0x802400FF || ret == 0x80240009) {
                    s_ds4_ep_out_stalls += 2;
                    if (p_sceUsbdClearHalt) {
                        p_sceUsbdClearHalt(g_dev_handle, ep);
                    }
                }
            } else {
                s_ds4_ep_out_stalls = 0;
            }
        } else if (p_sceUsbdControlTransfer) {
            p_sceUsbdControlTransfer(g_dev_handle, 0x21, 0x09, 0x0205, g_claimed_interface, (unsigned char*)&pkt, sizeof(pkt), 10);
        }
    } else if (g_usb_state.type == CONTROLLER_GENERIC_HID) {
        if (port == 2 && generic_hid_is_dual()) return; // arcade encoders have no per-player motors
        generic_hid_send_rumble(g_dev_handle, g_usb_state.vid, g_usb_state.pid,
                                g_usb_state.endpoint_out, g_claimed_interface,
                                (uint8_t)port, large_motor, small_motor,
                                p_sceUsbdInterruptTransfer, p_sceUsbdControlTransfer);
    }
}

// Companion diagnostics have no slot ID. Target the first pad that joined,
// even if the user picked up the controller on physical port 2 first.
void usb_driver_send_rumble(uint8_t large_motor, uint8_t small_motor) {
    int previous = usb_selected();
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        usb_select(i);
        if (!g_usb_state.connected) continue;
        int port = 1;
        if (is_twin_usb()) {
            if (s_primary.slot < 0 && s_secondary.slot < 0) continue;
            if (s_secondary.slot >= 0 &&
                (s_primary.slot < 0 || s_secondary.join_us < s_primary.join_us)) {
                port = 2;
            }
        }
        send_device_rumble(port, large_motor, small_motor);
        break;
    }
    usb_select(previous);
}

void usb_driver_send_rumble_slot(int slot, uint8_t large_motor, uint8_t small_motor) {
    if (slot < 0) return;
    int previous = usb_selected();
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        usb_select(i);
        if (s_primary.slot == slot) send_device_rumble(1, large_motor, small_motor);
        else if (s_secondary.slot == slot) send_device_rumble(2, large_motor, small_motor);
    }
    usb_select(previous);
}

int usb_driver_app_pads(AppLinkPad *pads, int count, int max) {
    int previous = usb_selected();
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        usb_select(i);
        // A clone that is only changing personality is gone in a moment
        if (!g_usb_state.connected || !g_dev_handle || s_usb->extra.waiting || (s_usb_is_reenum_ds4 && !s_logged_first_report)) continue;
        ControllerType type = g_usb_state.type;
        AppLinkPad pad = {
            .slot = s_primary.slot, .type = controller_type_to_id(type),
            .name = controller_friendly_name(type, g_usb_state.vid, g_usb_state.pid),
            .vid = g_usb_state.vid, .pid = g_usb_state.pid, .battery = -1, .extended = true,
            // A wireless receiver answers without its controller too
            .silent = !s_logged_first_report || (g_usb_state.is_wireless && s_x360_wireless_present == 0) ? 2 : 0,
            .motion = type == CONTROLLER_DUALSENSE || type == CONTROLLER_DS4 || type == CONTROLLER_SWITCH_PRO,
            .vibration = type != CONTROLLER_SWITCH && (type != CONTROLLER_XBOXONE || g_daemon_config.enable_rumble),
        };
        if (type == CONTROLLER_GENERIC_HID) generic_hid_describe(&pad);
        if (type == CONTROLLER_XBOXONE && xboxone_has_share(pad.vid, pad.pid)) pad.extras = "xbox_share";
        pad.wait_cross = is_twin_usb() && s_primary.slot < 0 && s_secondary.slot < 0;
        if (count < max && (s_primary.slot >= 0 || s_secondary.slot < 0)) pads[count++] = pad;
        if (count < max && s_secondary.slot >= 0) {
            pad.slot = s_secondary.slot;
            pads[count++] = pad;
        }
    }
    usb_select(previous);
    return count;
}

static inline uint32_t get_guide_button_mask(void) {
    if (g_daemon_config.guide_action == CONFIG_GUIDE_TOUCHPAD) {
        return DS4_BUTTON_TOUCHPAD;
    } else if (g_daemon_config.guide_action == CONFIG_GUIDE_SHARE) {
        return DS4_BUTTON_SHARE;
    } else {
        // CONFIG_GUIDE_NONE (Default): Focus strictly on native PS Button!
        return DS4_BUTTON_PS;
    }
}

static TranslatorConfig s_trans_cfg;
static uint64_t s_last_rescan_us = 0;

static bool is_current_device_present_on_bus(void) {
    if (!p_sceUsbdGetDeviceList || !p_sceUsbdFreeDeviceList) {
        return true;
    }
    libusb_device** list = NULL;
    ssize_t count = p_sceUsbdGetDeviceList(&list);
    if (count <= 0 || !list) {
        if (list) p_sceUsbdFreeDeviceList(list);
        return false;
    }
    // Identical controllers share VID:PID: count how many of them this driver holds, so that
    // unplugging one is noticed while its twin is still on the bus.
    int same_model = 0, same_on_bus = 0;
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        if (s_devices[i].usb.connected && !s_devices[i].extra.on && s_devices[i].usb.vid == g_usb_state.vid &&
            s_devices[i].usb.pid == g_usb_state.pid) same_model++;
    }
    bool found = false;
    for (ssize_t i = 0; i < count; i++) {
        struct libusb_device_descriptor desc;
        if (p_sceUsbdGetDeviceDescriptor && p_sceUsbdGetDeviceDescriptor(list[i], &desc) == 0) {
            if (desc.idVendor == g_usb_state.vid && desc.idProduct == g_usb_state.pid) {
                uint8_t bus, address;
                get_device_location(list[i], &bus, &address);
                if (++same_on_bus >= same_model || list[i] == g_cur_dev ||
                    (address != 0 && bus == s_usb->bus && address == s_usb->address)) {
                    found = true;
                    break;
                }
            }
        } else if (list[i] == g_cur_dev) {
            found = true;
            break;
        }
    }
    p_sceUsbdFreeDeviceList(list);
    return found;
}

int usb_driver_init(void) {
    if (load_usbd() != 0) {
        return -1;
    }

    kbm_init(g_hUsbd);
    translator_init(&s_trans_cfg);
    vpad_set_rumble_callback(send_usb_rumble);
    daemon_log(LOG_LEVEL_INFO, "USB Driver initialized successfully, ready for main loop polling");
    return 0;
}

static void apply_universal_shortcuts(UsbPad *pad, OrbisPadData* ds4) {
    int combo_mod = g_daemon_config.touchpad_combo_modifier;
    if (combo_mod == CONFIG_COMBO_MOD_DISABLED) {
        pad->share_combo_active = false;
        pad->share_was_down = false;
        pad->share_hold_forwarded = false;
        pad->share_tap_until_us = 0;
        return;
    }

    uint64_t now_us = daemon_sys_time_us();
    uint32_t mod_bit = (combo_mod == CONFIG_COMBO_MOD_L3) ? DS4_BUTTON_L3 : DS4_BUTTON_SHARE;
    bool mod_phys_down = (ds4->buttons & mod_bit) != 0;

    // The adapter can report Select released one or more frames before
    // Down. Keep that same Down press out of the game until it is released.
    if (pad->ps_chord_down) {
        if (!(ds4->buttons & DS4_BUTTON_DPAD_DOWN)) pad->ps_chord_down = false;
        else if (!mod_phys_down) ds4->buttons &= ~DS4_BUTTON_DPAD_DOWN;
    }

    if (combo_mod == CONFIG_COMBO_MOD_SHARE) {
        if (mod_phys_down && !pad->share_was_down) {
            pad->share_was_down = true;
            pad->share_down_since_us = now_us;
            pad->share_combo_active = false;
            pad->share_hold_forwarded = false;
            pad->share_tap_until_us = 0;
        } else if (!mod_phys_down && pad->share_was_down) {
            pad->share_was_down = false;
            if (!pad->share_combo_active && !pad->share_hold_forwarded) {
                pad->share_tap_until_us = now_us + 80000ULL;
            }
            pad->share_combo_active = false;
            pad->share_hold_forwarded = false;
        }
    } else {
        pad->share_was_down = false;
        pad->share_hold_forwarded = false;
        pad->share_tap_until_us = 0;
    }

    if (mod_phys_down) {
        bool eval_combos = (combo_mod == CONFIG_COMBO_MOD_L3) || !pad->share_hold_forwarded;
        bool combo_matched = false;
        if (eval_combos) {
            int rx_delta = (int)ds4->rightStick.x - 128;
            int ry_delta = (int)ds4->rightStick.y - 128;

            // 1. Modifier + Options (Back + Start / Minus + Plus / Select + Start) -> Center Touchpad Click
            if (ds4->buttons & DS4_BUTTON_OPTIONS) {
                ds4->buttons &= ~(mod_bit | DS4_BUTTON_OPTIONS);
                ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                if (ds4->touch.fingers == 0) {
                    ds4->touch.fingers = 1;
                    ds4->touch.touch[0].finger = 1;
                    ds4->touch.touch[0].x = 960;
                    ds4->touch.touch[0].y = 470;
                }
                combo_matched = true;
            }
            // 2. Modifier + D-Pad Up -> Center Touchpad Click
            else if (ds4->buttons & DS4_BUTTON_DPAD_UP) {
                ds4->buttons &= ~(mod_bit | DS4_BUTTON_DPAD_UP);
                ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                if (ds4->touch.fingers == 0) {
                    ds4->touch.fingers = 1;
                    ds4->touch.touch[0].finger = 1;
                    ds4->touch.touch[0].x = 960;
                    ds4->touch.touch[0].y = 470;
                }
                combo_matched = true;
            }
            // 3. Modifier + L1 or D-Pad Left -> Left Touchpad Click (Issue #89)
            else if (ds4->buttons & (DS4_BUTTON_L1 | DS4_BUTTON_DPAD_LEFT)) {
                ds4->buttons &= ~(mod_bit | DS4_BUTTON_L1 | DS4_BUTTON_DPAD_LEFT);
                ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                ds4->touch.fingers = 1;
                ds4->touch.touch[0].finger = 1;
                ds4->touch.touch[0].x = 400;
                ds4->touch.touch[0].y = 470;
                combo_matched = true;
            }
            // 4. Modifier + R1 or D-Pad Right -> Right Touchpad Click (Issue #89)
            else if (ds4->buttons & (DS4_BUTTON_R1 | DS4_BUTTON_DPAD_RIGHT)) {
                ds4->buttons &= ~(mod_bit | DS4_BUTTON_R1 | DS4_BUTTON_DPAD_RIGHT);
                ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                ds4->touch.fingers = 1;
                ds4->touch.touch[0].finger = 1;
                ds4->touch.touch[0].x = 1520;
                ds4->touch.touch[0].y = 470;
                combo_matched = true;
            }
            // 5. Modifier + D-Pad Down -> PS Button (Home)
            else if (ds4->buttons & DS4_BUTTON_DPAD_DOWN) {
                pad->ps_chord_down = is_twin_usb();
                ds4->buttons &= ~(mod_bit | DS4_BUTTON_DPAD_DOWN);
                ds4->buttons |= DS4_BUTTON_PS;
                combo_matched = true;
            }
            // 6. Modifier + Right Stick -> Directional Capacitive Touchpad Swipe (Issues #82, #83, #88)
            else if (rx_delta > 45 || rx_delta < -45 || ry_delta > 45 || ry_delta < -45) {
                ds4->buttons &= ~mod_bit;
                ds4->rightStick.x = 128;
                ds4->rightStick.y = 128;
                uint32_t phase = (uint32_t)((now_us / 1000ULL) % 180ULL);
                int abs_rx = rx_delta < 0 ? -rx_delta : rx_delta;
                int abs_ry = ry_delta < 0 ? -ry_delta : ry_delta;
                ds4->touch.fingers = 1;
                ds4->touch.touch[0].finger = 1;
                if (abs_rx >= abs_ry) {
                    ds4->touch.touch[0].y = 470;
                    if (rx_delta > 0) {
                        ds4->touch.touch[0].x = (uint16_t)(360 + (phase * 1200) / 180);
                    } else {
                        ds4->touch.touch[0].x = (uint16_t)(1560 - (phase * 1200) / 180);
                    }
                } else {
                    ds4->touch.touch[0].x = 960;
                    if (ry_delta > 0) {
                        ds4->touch.touch[0].y = (uint16_t)(170 + (phase * 600) / 180);
                    } else {
                        ds4->touch.touch[0].y = (uint16_t)(770 - (phase * 600) / 180);
                    }
                }
                combo_matched = true;
            }
        }

        if (combo_matched) {
            pad->share_combo_active = true;
        } else if (pad->share_combo_active) {
            // Asynchronous release de-ghosting: suppress modifier until released
            ds4->buttons &= ~mod_bit;
        } else if (combo_mod == CONFIG_COMBO_MOD_SHARE && !pad->share_hold_forwarded) {
            if ((now_us - pad->share_down_since_us) >= 600000ULL) {
                pad->share_hold_forwarded = true;
            } else {
                ds4->buttons &= ~DS4_BUTTON_SHARE;
            }
        }
    } else {
        pad->share_combo_active = false;
        if (combo_mod == CONFIG_COMBO_MOD_SHARE && pad->share_tap_until_us != 0) {
            if (now_us < pad->share_tap_until_us) {
                ds4->buttons |= DS4_BUTTON_SHARE;
            } else {
                pad->share_tap_until_us = 0;
            }
        }
    }
}

static void update_deferred_share_keepalive(UsbPad *pad, uint64_t now_us) {
    if (g_daemon_config.touchpad_combo_modifier != CONFIG_COMBO_MOD_SHARE) return;
    if (pad->share_tap_until_us != 0) {
        if (now_us < pad->share_tap_until_us) {
            pad->last.buttons |= DS4_BUTTON_SHARE;
        } else {
            pad->share_tap_until_us = 0;
            pad->last.buttons &= ~DS4_BUTTON_SHARE;
        }
    } else if (pad->share_was_down && !pad->share_combo_active) {
        if (pad->share_hold_forwarded || (now_us - pad->share_down_since_us) >= 600000ULL) {
            pad->share_hold_forwarded = true;
            pad->last.buttons |= DS4_BUTTON_SHARE;
        }
    }
}

static void send_pad_input(UsbPad *pad, const OrbisPadData* ds4) {
    if (pad == &s_primary && ds4->buttons != s_usb->buttons) {
        s_usb->buttons = ds4->buttons;
        s_usb->buttons_us = daemon_sys_time_us();
        if (s_usb->buttons) s_usb->extra.away_us = 0;
    }
    OrbisPadData out_ds4 = *ds4;
    if (s_usb->extra.waiting) {
        // only remembered: the button that makes the player join is sent once the virtual pad is there
    } else if (g_usb_state.type == CONTROLLER_GENERIC_HID) {
        uint8_t axes[APP_LINK_AXES];
        int known = generic_hid_axes(axes);
        app_link_axes(pad->slot, known, axes);
        app_link_input(pad->slot, generic_hid_pressed());
    } else {
        app_link_input(pad->slot, ds4->buttons & ~DS4_DPAD_MASK);
    }
    apply_remap_rules(s_remap_rules, s_remap_rule_count, &out_ds4);
    apply_universal_shortcuts(pad, &out_ds4);

    pad->last = out_ds4;
    if (pad->slot >= 0) {
        vpad_send_data_slot(pad->slot, &out_ds4);
    }
}

static void handle_pad_input_and_send(const OrbisPadData *ds4) {
    send_pad_input(&s_primary, ds4);
}

// Linux xpad360w: byte 0 bit 3 marks a presence change of the wireless pad (2-byte packets 08 80 / 08 00).
// Returns true when the pad went away: the caller must not reuse an older input report after that.
static bool x360_wireless_presence(const uint8_t *rx, int len) {
    if (len < 2 || !(rx[0] & 0x08)) return false;
    int pad_present = (rx[1] & 0x80) ? 1 : 0;
    if (pad_present != s_x360_wireless_present) {
        s_x360_wireless_present = pad_present;
        daemon_log(LOG_LEVEL_INFO, "Xbox 360 Wireless pad %s (slot %d, flags=0x%02X)",
                   pad_present ? "Connected" : "Disconnected / Idle", rx[0] & 0x03, rx[1]);
        if (!pad_present) {
            // Release everything, otherwise the last held button or direction stays pressed
            OrbisPadData neutral;
            memset(&neutral, 0, sizeof(neutral));
            neutral.leftStick.x = neutral.leftStick.y = 128;
            neutral.rightStick.x = neutral.rightStick.y = 128;
            neutral.connected = neutral.count = 1;
            neutral.timestamp = daemon_sys_time_us();
            s_last_guide_pressed = 0;
            handle_pad_input_and_send(&neutral);
        }
        s_usb->extra.away_us = pad_present ? 0 : daemon_sys_time_us();
    }
    return !pad_present;
}

static void sync_translator_config(void) {
    // Sync user config settings
    s_trans_cfg.stick_deadzone = g_daemon_config.stick_deadzone;
    s_trans_cfg.trigger_threshold = g_daemon_config.trigger_threshold;

    if (g_usb_state.type == CONTROLLER_SWITCH || g_usb_state.type == CONTROLLER_SWITCH_PRO) {
        s_trans_cfg.swap_ab = (g_daemon_config.switch_positional == 0);
        s_trans_cfg.swap_xy = (g_daemon_config.switch_positional == 0);
        s_trans_cfg.invert_left_y = 0;
        s_trans_cfg.invert_right_y = 0;
    } else {
        // Xbox and PlayStation controllers: never swap face buttons (A=Cross, B=Circle, X=Square, Y=Triangle)
        s_trans_cfg.swap_ab = 0;
        s_trans_cfg.swap_xy = 0;
        s_trans_cfg.invert_left_y = 1;
        s_trans_cfg.invert_right_y = 1;
    }
}

// Translates the last Xbox One input report again, with the current Guide state
static void send_xboxone_state(void) {
    OrbisPadData ds4;
    memset(&ds4, 0, sizeof(ds4));
    s_usb->xone_resend = false;
    sync_translator_config();
    translator_convert_xboxone(&s_usb->xone_last, &ds4, &s_trans_cfg);
    if (s_xboxone_guide) ds4.buttons |= get_guide_button_mask();
    if (s_usb->xone_share) ds4.buttons |= DS4_EXTRA_XBOX_SHARE;
    handle_pad_input_and_send(&ds4);
}

static void keep_usb_pad_alive(UsbPad *pad, uint64_t now, bool neutral) {
    if (!pad->last.connected || pad->slot < 0 || !vpad_slot_is_active(pad->slot)) return;
    if (neutral) {
        *pad = (UsbPad){ .slot = pad->slot, .join_us = pad->join_us };
        pad->last.connected = pad->last.count = 1;
        pad->last.leftStick.x = pad->last.leftStick.y = 128;
        pad->last.rightStick.x = pad->last.rightStick.y = 128;
    } else {
        update_deferred_share_keepalive(pad, now);
        if (pad->touch_until_us && now >= pad->touch_until_us) {
            pad->last.buttons &= ~DS4_BUTTON_TOUCHPAD;
            pad->touch_until_us = 0;
        }
    }
    pad->last.timestamp = now;
    vpad_send_data_slot(pad->slot, &pad->last);
}

#define EXTRA_STEADY_US    40000ULL
#define EXTRA_OTHER_US    100000ULL     // for the other players
#define EXTRA_AWAY_US   10000000ULL     // a controller out of range for a moment keeps its player

// Some devices may send the same buttons on two interfaces: that is not one more player. The others have to be
// steady, because they are not read at the same time.
static bool is_same_as_other_player(uint64_t now) {
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        if (i == usb_selected() || !usb_in_use(i) || s_devices[i].handle != g_dev_handle) continue;
        if (s_devices[i].buttons == s_usb->buttons || now - s_devices[i].buttons_us < EXTRA_OTHER_US) return true;
    }
    return false;
}

static void poll_extra_player(uint64_t now) {
    ExtraPlayer *extra = &s_usb->extra;
    if (!extra->on) return;
    if (!extra->waiting) {
        if (!extra->away_us || now - extra->away_us < EXTRA_AWAY_US) return;
        daemon_log(LOG_LEVEL_INFO, "One more player (IF %d): turned off, slot %d closed", g_claimed_interface, s_primary.slot);
        if (s_primary.slot >= 0) daemon_notify("OneFamily: Controller Disconnected");
        close_usb_pads();
        *extra = (ExtraPlayer){ .on = true, .waiting = true };
        return;
    }
    if (!s_usb->buttons) {
        if (!extra->pressed) {
            extra->released = s_logged_first_report != 0;
            return;
        }
    } else {
        if (now - s_usb->buttons_us < EXTRA_STEADY_US || is_same_as_other_player(now)) return;
        extra->pressed = true;
        if (!extra->released) return; // a button that was always down is not a person: wait until it is released
    }
    *extra = (ExtraPlayer){ .on = true };
    daemon_log(LOG_LEVEL_INFO, "One more player (IF %d) joins", g_claimed_interface);
    if (g_usb_state.type == CONTROLLER_XBOX360 && g_usb_state.is_wireless) {
        int player = 1;
        for (int i = 0; i < usb_selected(); i++) if (usb_in_use(i) && s_devices[i].handle == g_dev_handle) player++;
        send_xbox360_led(g_dev_handle, g_usb_state.endpoint_out, 1, player);
    }
}

static void poll_twin_pads(uint64_t now) {
    if (!is_twin_usb()) return;
    UsbPad *pads[] = { &s_primary, &s_secondary };
    UsbPad *next = NULL;
    for (int i = 0; i < 2; i++) {
        UsbPad *pad = pads[i];
        if (pad->last_report_us && now - pad->last_report_us >= 1000000ULL) {
            // Never complete a hold or a pending join on stale input.
            if (pad->state == PORT_JOINING) {
                *pad = (UsbPad){ .slot = -1, .state = PORT_WAIT_RELEASE };
            } else {
                keep_usb_pad_alive(pad, now, true);
            }
            continue;
        }
        // Preserve button order even when the login picker delays both ports.
        if (pad->state == PORT_JOINING && (!next || pad->join_us < next->join_us)) next = pad;
    }
    if (!next || now < next->retry_us) return;
    int port = next == &s_primary ? 1 : 2;
    int ret = vpad_slot_open_dev(VPAD_SOURCE_USB, usb_pad_key(port), &next->slot);
    if (ret != 0 || next->slot < 0) {
        next->retry_us = now + (ret == -16 ? 250000ULL : 2500000ULL);
        return;
    }
    next->state = PORT_DEFAULT;
    next->retry_us = 0;
    daemon_log(LOG_LEVEL_INFO, "Twin PS2 adapter: port %d joined USB slot %d", port, next->slot);
    keep_usb_pad_alive(next, now, false);
}

// A tap keeps the original touchpad shortcut. Decide on release so a long
// hold never clicks the touchpad or leaves Share/Options pressed in the game.
static bool twin_power_shortcut(UsbPad *pad, int port, OrbisPadData *ds4, uint64_t now) {
    const uint32_t chord = DS4_BUTTON_SHARE | DS4_BUTTON_OPTIONS;
    uint32_t held = ds4->buttons & chord;
    if (!pad->suppress_chord && held == chord && pad->slot >= 0) {
        if (!pad->chord_since_us) {
            pad->chord_since_us = now;
            pad->share_was_down = pad->share_combo_active = pad->share_hold_forwarded = false;
            pad->share_tap_until_us = pad->touch_until_us = 0;
        }
        if (now - pad->chord_since_us >= 5000000ULL) {
            send_device_rumble(port, 0, 0);
            vpad_slot_close(pad->slot);
            *pad = (UsbPad){ .slot = -1, .state = PORT_WAIT_RELEASE };
            daemon_log(LOG_LEVEL_INFO, "Twin PS2 adapter: port %d sleeping", port);
            daemon_notify("OneFamily: PS2 port %d disconnected. Hold X for 0.5s to reconnect.", port);
            return false;
        }
    } else if (pad->chord_since_us) {
        pad->chord_since_us = 0;
        pad->suppress_chord = true;
        if (g_daemon_config.touchpad_combo_modifier == CONFIG_COMBO_MOD_SHARE) {
            pad->touch_until_us = now + 80000ULL;
        }
    }
    if (pad->chord_since_us || pad->suppress_chord) ds4->buttons &= ~chord;
    if (!held) pad->suppress_chord = false;
    if (now < pad->touch_until_us) ds4->buttons |= DS4_BUTTON_TOUCHPAD;
    else pad->touch_until_us = 0;
    return true;
}

// A receiver can keep reporting while its handset is off. Require a released
// sample, then continuous physical Cross (button 3) on this specific port.
static bool twin_wake_ready(UsbPad *pad, unsigned buttons, uint64_t now) {
    const unsigned cross = 1u << 2;
    if (!buttons) {
        pad->state = PORT_DEFAULT;
        pad->last_report_us = now;
        pad->wake_since_us = 0;
        return false;
    }
    if (buttons != cross || pad->state == PORT_WAIT_RELEASE ||
        now - pad->last_report_us > 150000ULL) {
        pad->state = PORT_WAIT_RELEASE;
        pad->wake_since_us = pad->last_report_us = 0;
        return false;
    }
    pad->last_report_us = now;
    if (!pad->wake_since_us) pad->wake_since_us = now;
    return now - pad->wake_since_us >= 500000ULL;
}

static void handle_generic_report(const uint8_t *rx, int len) {
    OrbisPadData ds4 = {0};
    int port = generic_hid_parse_report(rx, len, &ds4, &s_trans_cfg);
    if (!port) return;
    if (!generic_hid_is_twin()) {
        if (port == 2 && s_secondary.slot < 0) {
            // Player 2 of an arcade encoder: ask for a user only once somebody presses a button
            uint64_t now_p2 = daemon_sys_time_us();
            if (!ds4.buttons || now_p2 < s_secondary.retry_us) return;
            int ret = vpad_slot_open_dev(VPAD_SOURCE_USB, usb_pad_key(2), &s_secondary.slot);
            if (ret != 0 || s_secondary.slot < 0) {
                s_secondary.slot = -1;
                s_secondary.retry_us = now_p2 + (ret == -16 ? 250000ULL : 2500000ULL);
                return;
            }
            daemon_log(LOG_LEVEL_INFO, "Two-player encoder: player 2 joined slot %d", s_secondary.slot);
        }
        send_pad_input(port == 2 ? &s_secondary : &s_primary, &ds4);
        return;
    }

    UsbPad *pad = port == 1 ? &s_primary : &s_secondary;
    uint64_t now = daemon_sys_time_us();
    unsigned buttons = (rx[5] >> 4) | ((unsigned)rx[6] << 4);
    if (pad->slot < 0 && pad->state != PORT_JOINING) {
        if (!twin_wake_ready(pad, buttons, now)) return;
        daemon_log(LOG_LEVEL_INFO, "Twin PS2 adapter: port %d confirmed Cross hold", port);
        pad->join_us = now;
        pad->state = PORT_JOINING;
        pad->suppress_wake = true;
    }
    if (pad->suppress_wake) {
        // Consume the wake press so it cannot confirm the wrong user.
        if (!buttons && !(ds4.buttons & DS4_BUTTON_DPAD_DOWN)) pad->suppress_wake = false;
        ds4 = (OrbisPadData){ .connected = 1, .count = 1 };
        ds4.leftStick.x = ds4.leftStick.y = ds4.rightStick.x = ds4.rightStick.y = 128;
    }
    if (!twin_power_shortcut(pad, port, &ds4, now)) return;
    pad->last_report_us = now;
    send_pad_input(pad, &ds4);
}

// Some brands are treated as PS4 controllers by vendor ID, but also make other models. One that keeps
// sending reports in another format would stay silent: handle it as a generic HID controller.
static void check_ds4_format(const uint8_t *rx, int len) {
    if (rx[0] == 0x01 && len >= 10) {
        s_usb->ds4_foreign_reports = 0;
        return;
    }
    if (++s_usb->ds4_foreign_reports != 10 || !is_ds4_compatible_controller(g_usb_state.vid, g_usb_state.pid)) return;
    if (!generic_hid_setup(g_dev_handle, g_usb_state.vid, g_usb_state.pid, g_claimed_interface, p_sceUsbdControlTransfer)) {
        generic_hid_reset();
        return;
    }
    daemon_log(LOG_LEVEL_INFO, "Controller 0x%04X:0x%04X does not send PS4 reports (rx[0]=0x%02X, %d bytes): using it as Generic HID",
               g_usb_state.vid, g_usb_state.pid, rx[0], len);
    g_usb_state.type = CONTROLLER_GENERIC_HID;
}

static void log_motion_drift(void) {
    int drift[3];
    if (translator_motion_news(drift)) {
        daemon_log(LOG_LEVEL_INFO, "Controller 0x%04X:0x%04X: motion drift corrected (x=%d y=%d z=%d, 1000 = 1 deg/s)",
                   g_usb_state.vid, g_usb_state.pid, drift[0], drift[1], drift[2]);
    }
}

static void poll_controller(int active);

void usb_driver_poll_step(void) {
    uint64_t now_us = daemon_sys_time_us();
    int active = usb_active_count();
    int limit = g_daemon_config.multi_usb ? USB_MAX_DEVICES : 1;

    // 1. Look for new controllers at a throttled pace: every 1.5 s, or 5 s while one is already in use
    // and nothing was plugged in or unplugged
    uint64_t rescan_us = (active > 0 && s_scan_passes_left <= 0) ? 5000000ULL : 1500000ULL;
    if (active < limit && now_us - s_last_rescan_us >= rescan_us) {
        s_last_rescan_us = now_us;
        for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
            if (usb_in_use(i)) continue;
            s_devices[i] = (UsbDevice)USB_DEVICE_INIT;
            usb_select(i);
            scan_and_open();
            break;
        }
    }

    // 2. Serve every connected controller. One that waits for its player would slow the others down: it is read
    // now and then, until a button is down
    static int s_waiting_turn = 0;
    static uint64_t s_waiting_us = 0;
    int readers = 0, waiting = -1;
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) readers += usb_in_use(i) && !s_devices[i].extra.waiting;
    if (now_us - s_waiting_us >= 50000ULL) {
        for (int n = 1; n <= USB_MAX_CONTROLLERS && waiting < 0; n++) {
            int i = (s_waiting_turn + n) % USB_MAX_CONTROLLERS;
            if (usb_in_use(i) && s_devices[i].extra.waiting && !s_devices[i].buttons) waiting = i;
        }
        s_waiting_us = now_us;
        if (waiting >= 0) s_waiting_turn = waiting;
    }
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        if (!usb_in_use(i)) continue;
        bool waits = s_devices[i].extra.waiting;
        if (waits && !s_devices[i].buttons && i != waiting) continue;
        usb_select(i);
        poll_controller(readers + waits);
    }
}

static void poll_controller(int active) {
    uint64_t now_us = daemon_sys_time_us();

    poll_extra_player(now_us);

    // Retry deferred virtual pad slot open if a settle guard delayed allocation at USB connect
    if (primary_needs_slot() && now_us >= s_primary.retry_us) {
        int open_ret = vpad_slot_open_dev(VPAD_SOURCE_USB, usb_pad_key(1), &s_primary.slot);
        if (open_ret == 0 && s_primary.slot >= 0) {
            s_primary.retry_us = 0;
            vpad_send_data_slot(s_primary.slot, &s_primary.last);
            if (s_usb->extra.on) {
                daemon_notify("OneFamily: %s (Player %d)", controller_friendly_name(g_usb_state.type, g_usb_state.vid, g_usb_state.pid),
                              vpad_get_assigned_slot_num(s_primary.slot));
            }
        } else if (open_ret != -16 && s_usb->extra.on) {
            s_usb->extra.waiting = true; // all virtual pads are taken: the next press tries again
        } else if (open_ret != -16) {
            s_primary.retry_us = now_us + 2500000ULL; // e.g. all virtual pads are taken
        }
    }

    poll_twin_pads(now_us);

    if (is_vader5s() && !s_logged_first_report && s_usb->gip_init_retries < VADER5S_RETRIES &&
        now_us - s_usb->gip_init_us >= VADER5S_RETRY_US) {
        s_usb->gip_init_retries++;
        send_vader5s_start();
    }

    // Read from connected controller
    uint8_t rx[128];
    memset(rx, 0, sizeof(rx));
    int transferred = 0;
    int read_len = sizeof(rx);
    if (g_usb_state.type == CONTROLLER_XBOX360) {
        read_len = (g_usb_state.wMaxPacketSize >= 20 && g_usb_state.wMaxPacketSize <= 64) ? g_usb_state.wMaxPacketSize : 32;
    } else if (g_usb_state.type == CONTROLLER_DUALSENSE ||
        g_usb_state.type == CONTROLLER_DS4 ||
        g_usb_state.type == CONTROLLER_DS3 ||
        g_usb_state.type == CONTROLLER_STADIA ||
        g_usb_state.type == CONTROLLER_SWITCH_PRO ||
        g_usb_state.type == CONTROLLER_SWITCH) {
        read_len = 64; // DualSense, DS4, DS3, Stadia, and Switch Pro endpoints have wMaxPacketSize = 64 bytes
    } else if (g_usb_state.type == CONTROLLER_GENERIC_HID) {
        read_len = generic_hid_read_len(g_usb_state.wMaxPacketSize);
    }
    // Timeout: 8ms for high-polling (bInterval < 4ms) and Xbox One, 16ms for standard 125Hz/250Hz controllers (as in v1.2.1)
    int poll_timeout_ms = (g_usb_state.type == CONTROLLER_XBOXONE || (g_usb_state.bInterval > 0 && g_usb_state.bInterval < 4)) ? 8 : 16;
    if (active > 1 || bt_driver_is_connected() || kbm_in_use()) {
        // USB and Bluetooth controllers are read in turn: an idle one must not hold back the others for longer than it
        // takes to be polled once.
        int turn_ms = (g_usb_state.bInterval > 0 ? g_usb_state.bInterval : 4) + 2;
        if (turn_ms > 10) turn_ms = 10;
        if (turn_ms < poll_timeout_ms) poll_timeout_ms = turn_ms;
    }
    uint64_t xfer_start_us = daemon_sys_time_us();
    int ret = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_in, rx, read_len, &transferred, poll_timeout_ms);
    uint64_t xfer_dur_us = daemon_sys_time_us() - xfer_start_us;

    // High-Polling USB FIFO Drain (Issue #24):
    // Only drain already-queued packets when initial xfer completed fast (< 2000 us),
    // and abort immediately if a drain xfer approaches its timeout (>= 400 us) so we never block waiting for future frames.
    bool is_high_polling = (g_usb_state.bInterval > 0 && g_usb_state.bInterval < 4);
    bool xone_burst = false, xone_share = g_usb_state.type == CONTROLLER_XBOXONE && ret == 0 && xboxone_share_pressed(rx, transferred, g_usb_state.vid, g_usb_state.pid);
    bool should_drain = (is_high_polling || g_usb_state.type == CONTROLLER_XBOXONE);
    if (ret == 0 && should_drain && xfer_dur_us < 2000ULL &&
        ((g_usb_state.type == CONTROLLER_XBOX360 && transferred >= 14) ||
         (g_usb_state.type == CONTROLLER_XBOXONE && transferred >= 4))) {
        uint8_t next_rx[128];
        int next_transferred = 0;
        int drain_count = 0;
        int max_drain = is_high_polling ? 4 : 6;
        uint8_t xone_burst_btn_low = (g_usb_state.type == CONTROLLER_XBOXONE && rx[0] == XBOXONE_REPORT_INPUT && transferred >= 5) ? rx[4] : 0;
        uint8_t xone_burst_btn_high = (g_usb_state.type == CONTROLLER_XBOXONE && rx[0] == XBOXONE_REPORT_INPUT && transferred >= 6) ? rx[5] : 0;
        while (drain_count < max_drain) {
            uint64_t d_start = daemon_sys_time_us();
            int drain_ret = p_sceUsbdInterruptTransfer(g_dev_handle, g_usb_state.endpoint_in, next_rx, read_len, &next_transferred, 1);
            uint64_t d_dur = daemon_sys_time_us() - d_start;
            if (drain_ret == 0 && next_transferred > 0) {
                if (g_usb_state.type == CONTROLLER_XBOX360) {
                    if (g_usb_state.is_wireless) {
                        // Wireless receiver report
                        if (next_transferred >= 24 && next_rx[1] == 0x01 && next_rx[4] == XBOX360_REPORT_INPUT) {
                            memcpy(rx, next_rx, next_transferred);
                            transferred = next_transferred;
                        } else {
                            // Non-input RF report (keepalive 0x00, status 0x0F, announce, etc.)
                            bool pad_gone = x360_wireless_presence(next_rx, next_transferred);
                            // Only overwrite rx if rx is not already holding a valid input report
                            if (pad_gone || !(transferred >= 24 && rx[1] == 0x01 && rx[4] == XBOX360_REPORT_INPUT)) {
                                memcpy(rx, next_rx, next_transferred);
                                transferred = next_transferred;
                            }
                        }
                    } else if (next_transferred >= 14) {
                        // Wired report: adopt newest state directly without button OR-merging
                        memcpy(rx, next_rx, next_transferred);
                        transferred = next_transferred;
                    }
                } else if (g_usb_state.type == CONTROLLER_XBOXONE) {
                    if (next_rx[0] == XBOXONE_REPORT_INPUT && next_transferred >= 6) {
                        // Accumulate button/D-pad transitions so short taps in the burst are never skipped
                        xone_burst_btn_low |= next_rx[4];
                        xone_burst_btn_high |= next_rx[5];
                        xone_share |= xboxone_share_pressed(next_rx, next_transferred, g_usb_state.vid, g_usb_state.pid);
                        // Adopt newest input report directly for sticks, triggers, and physical state
                        memcpy(rx, next_rx, next_transferred);
                        transferred = next_transferred;
                    } else if (next_rx[0] == XBOXONE_REPORT_GUIDE) {
                        // Guide report (0x07): send ACK if requested and update Guide state
                        if ((next_rx[1] & 0x10) || (next_rx[1] & 0x01)) {
                            uint8_t ack_pkt[13] = {
                                0x01, 0x20, next_rx[2], 0x09, 0x00, 0x07, 0x20, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00
                            };
                            send_gip_ack(ack_pkt, sizeof(ack_pkt));
                        }
                        uint8_t gval = (next_transferred >= 5) ? next_rx[4] : next_rx[3];
                        s_xboxone_guide = (gval & 0x01) ? 1 : 0;
                        // Only overwrite rx if rx is not already holding a valid input report
                        if (!(rx[0] == XBOXONE_REPORT_INPUT && transferred >= 6)) {
                            memcpy(rx, next_rx, next_transferred);
                            transferred = next_transferred;
                        }
                    } else {
                        // General GIP packet (ACK, announce, status): send ACK if requested
                        if (next_transferred >= 3 && ((next_rx[1] & 0x10) || (next_rx[1] & 0x01))) {
                            uint8_t ack_pkt[13] = {
                                0x01, 0x20, next_rx[2], 0x09, 0x00, next_rx[0], 0x20, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00
                            };
                            send_gip_ack(ack_pkt, sizeof(ack_pkt));
                        }
                        if (next_rx[0] == 0x02) {
                            send_gip_announce_response();
                        }
                        // Only overwrite rx if rx is not already holding a valid input report
                        if (!(rx[0] == XBOXONE_REPORT_INPUT && transferred >= 6)) {
                            memcpy(rx, next_rx, next_transferred);
                            transferred = next_transferred;
                        }
                    }
                }
                drain_count++;
                if (d_dur >= 400ULL) {
                    break;
                }
            } else {
                break; // Hardware FIFO queue is now fully drained!
            }
        }
        // Apply latched burst buttons to the final input report:
        // Analog sticks and triggers remain at the newest real-time snapshot,
        // while any button or D-pad tap that occurred during the burst is guaranteed to be held for this 4ms frame.
        if (g_usb_state.type == CONTROLLER_XBOXONE && rx[0] == XBOXONE_REPORT_INPUT && transferred >= 6) {
            memcpy(&s_usb->xone_last, rx, transferred < (int)sizeof(XboxOneReport) ? (size_t)transferred : sizeof(XboxOneReport));
            s_usb->xone_share = xboxone_share_pressed(rx, transferred, g_usb_state.vid, g_usb_state.pid);
            xone_burst = (xone_burst_btn_low & ~rx[4]) || (xone_burst_btn_high & ~rx[5]) || (xone_share && !s_usb->xone_share);
            rx[4] |= xone_burst_btn_low;
            rx[5] |= xone_burst_btn_high;
        }
    }

    if (ret == 0 && transferred > 0) {
        if (g_usb_state.type == CONTROLLER_DS4) check_ds4_format(rx, transferred);
        s_consecutive_disconnects = 0;
        s_consecutive_transfer_errors = 0;
        s_consecutive_timeouts = 0;
        if (!s_logged_first_report) {
            daemon_log(LOG_LEVEL_INFO, "USB first input report received (%d bytes) from %s",
                       transferred, controller_type_to_str(g_usb_state.type));
            s_logged_first_report = 1;
        }

        OrbisPadData ds4;
        memset(&ds4, 0, sizeof(ds4));

        sync_translator_config();

        if (g_usb_state.type == CONTROLLER_XBOX360 && g_usb_state.is_wireless) {
            x360_wireless_presence(rx, transferred);
        }

        if (g_usb_state.type == CONTROLLER_XBOX360 && transferred >= 14) {
            if (s_logged_x360_report < 5) {
                daemon_log(LOG_LEVEL_INFO, "Xbox 360 report [%d bytes, wireless=%d]: rx[0]=0x%02X rx[1]=0x%02X rx[2]=0x%02X rx[3]=0x%02X",
                           transferred, g_usb_state.is_wireless, rx[0], rx[1], rx[2], rx[3]);
                s_logged_x360_report++;
            }

            const Xbox360Report* x360 = NULL;
            Xbox360Report temp_report;

            if (g_usb_state.is_wireless) {
                // Wireless receiver report (4-byte RF/slot header prefix, payload at &rx[4])
                // Linux xpad360w: ONLY rx[1] == 0x01 indicates a valid controller input report.
                // Status, keepalive, and announce packets (rx[1] == 0x00, 0x0F, 0xF8) must NOT be parsed as input.
                if (transferred >= 24 && rx[1] == 0x01 && rx[4] == XBOX360_REPORT_INPUT) {
                    x360 = (const Xbox360Report*)(&rx[4]);
                }
            } else if (!g_usb_state.is_wireless && rx[0] == XBOX360_REPORT_INPUT) {
                // Wired Xbox 360 report (Linux xpad style: accepts any report starting with type 0x00)
                if (transferred < (int)sizeof(Xbox360Report)) {
                    memset(&temp_report, 0, sizeof(temp_report));
                    memcpy(&temp_report, rx, transferred);
                    x360 = &temp_report;
                } else {
                    x360 = (const Xbox360Report*)rx;
                }
            } else if (transferred >= 24 && rx[1] == 0x01 && rx[4] == XBOX360_REPORT_INPUT) {
                // Wireless receiver report fallback if descriptor flag was wired
                x360 = (const Xbox360Report*)(&rx[4]);
            }

            if (x360 != NULL) {
                translator_convert(x360, &ds4, &s_trans_cfg);
                int guide_pressed = (x360->buttons_high & XBOX360_GUIDE) ? 1 : 0;
                if (guide_pressed != s_last_guide_pressed) {
                    s_last_guide_pressed = guide_pressed;
                    daemon_log(LOG_LEVEL_INFO, "Xbox 360 Guide button %s (mask=0x%08X)",
                               guide_pressed ? "PRESSED" : "RELEASED", get_guide_button_mask());
                }
                if (guide_pressed) {
                    ds4.buttons |= get_guide_button_mask();
                }
                handle_pad_input_and_send(&ds4);
            }
        } else if (g_usb_state.type == CONTROLLER_XBOXONE && transferred >= 4) {
            if (rx[0] == XBOXONE_REPORT_INPUT && transferred >= 14) {
                XboxOneReport xone_padded;
                const XboxOneReport* xone_ptr = (const XboxOneReport*)rx;
                if (transferred < (int)sizeof(XboxOneReport)) {
                    memset(&xone_padded, 0, sizeof(xone_padded));
                    memcpy(&xone_padded, rx, (size_t)transferred);
                    xone_ptr = &xone_padded;
                }
                if (s_logged_xone_report < 5) {
                    daemon_log(LOG_LEVEL_INFO, "Xbox One report [%d bytes]: b_lo=0x%02X b_hi=0x%02X lt=%u rt=%u",
                               transferred, xone_ptr->buttons_low, xone_ptr->buttons_high,
                               (unsigned)xone_ptr->left_trigger, (unsigned)xone_ptr->right_trigger);
                    s_logged_xone_report++;
                }
                if (!xone_burst) {
                    memcpy(&s_usb->xone_last, xone_ptr, sizeof(XboxOneReport));
                    s_usb->xone_share = xone_share;
                }
                s_usb->xone_resend = xone_burst;
                translator_convert_xboxone(xone_ptr, &ds4, &s_trans_cfg);
                if (s_xboxone_guide) {
                    ds4.buttons |= get_guide_button_mask();
                }
                if (xone_share) ds4.buttons |= DS4_EXTRA_XBOX_SHARE;
                handle_pad_input_and_send(&ds4);
            } else if (rx[0] == XBOXONE_REPORT_GUIDE) {
                // Send GIP ACK to controller if requested (GIP_OPT_ACK: 0x10 or 0x01)
                if ((rx[1] & 0x10) || (rx[1] & 0x01)) {
                    uint8_t ack_pkt[13] = {
                        0x01, 0x20, rx[2], 0x09, 0x00, 0x07, 0x20, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00
                    };
                    send_gip_ack(ack_pkt, sizeof(ack_pkt));
                }

                uint8_t gval = (transferred >= 5) ? rx[4] : rx[3];
                int guide_pressed = (gval & 0x01) ? 1 : 0;
                if (guide_pressed != s_last_guide_pressed) {
                    s_last_guide_pressed = guide_pressed;
                    daemon_log(LOG_LEVEL_INFO, "Xbox One Guide button %s (val=0x%02X, len=%d, mask=0x%08X)",
                               guide_pressed ? "PRESSED" : "RELEASED", gval, transferred, get_guide_button_mask());
                }
                s_xboxone_guide = guide_pressed;
                send_xboxone_state();
            } else {
                // Handle general GIP control / status / announce packets requiring host ACK
                if (transferred >= 3 && ((rx[1] & 0x10) || (rx[1] & 0x01))) {
                    uint8_t ack_pkt[13] = {
                        0x01, 0x20, rx[2], 0x09, 0x00, rx[0], 0x20, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00
                    };
                    send_gip_ack(ack_pkt, sizeof(ack_pkt));
                    daemon_log(LOG_LEVEL_INFO, "GIP ACK sent for cmd 0x%02X (seq 0x%02X, len %d)", rx[0], rx[2], transferred);
                }
                // Issue #23 & #70: When a GIP controller (e.g. PDP, PowerA MOGA) sends GIP Announce (0x02),
                // respond with GIP Power-On (0x05) + vendor init so it transitions into active input streaming.
                if (rx[0] == 0x02) {
                    daemon_log(LOG_LEVEL_INFO, "GIP Announce (0x02) received (len=%d) — sending GIP Power-On response", transferred);
                    send_gip_announce_response();
                }
            }
        } else if (g_usb_state.type == CONTROLLER_SWITCH && transferred >= sizeof(SwitchInputOnlyReport)) {
            translator_convert_switch((const SwitchInputOnlyReport*)rx, &ds4, &s_trans_cfg);
            const SwitchInputOnlyReport* sw = (const SwitchInputOnlyReport*)rx;
            if (sw->buttons1 & SWITCH_BTN_HOME) {
                ds4.buttons |= get_guide_button_mask();
            }
            handle_pad_input_and_send(&ds4);
        } else if (g_usb_state.type == CONTROLLER_SWITCH_PRO && transferred >= (int)sizeof(SwitchInputOnlyReport)) {
            static int s_logged_sw_report = 0;
            if (s_logged_sw_report < 10) {
                daemon_log(LOG_LEVEL_INFO, "Switch Pro report [%d bytes]: rx[0]=0x%02X b3=0x%02X b4=0x%02X b5=0x%02X",
                           transferred, rx[0], (transferred > 3 ? rx[3] : 0), (transferred > 4 ? rx[4] : 0), (transferred > 5 ? rx[5] : 0));
                s_logged_sw_report++;
            }

            // Short reports have no ID: there the same values are buttons (0x30 = L + R)
            if (transferred >= 12 && (rx[0] == 0x30 || rx[0] == 0x21 || rx[0] == 0x31)) {
                SwitchFullReport sw_pkt;
                const SwitchFullReport* sw_ptr = (const SwitchFullReport*)rx;
                if (transferred < (int)sizeof(SwitchFullReport) || rx[0] == 0x21) {
                    memset(&sw_pkt, 0, sizeof(sw_pkt));
                    memcpy(&sw_pkt, rx, transferred < (int)sizeof(sw_pkt) ? transferred : sizeof(sw_pkt));
                    if (transferred < 25 || rx[0] == 0x21) {
                        memset(sw_pkt.imu_data, 0, sizeof(sw_pkt.imu_data));
                    }
                    sw_ptr = &sw_pkt;
                }
                translator_convert_switch_pro(sw_ptr, &ds4, &s_trans_cfg);
                log_motion_drift();

                if (ds4.buttons != s_last_sw_btn) {
                    s_last_sw_btn = ds4.buttons;
                    daemon_log(LOG_LEVEL_INFO, "Switch Pro buttons active: 0x%08X", ds4.buttons);
                }

                handle_pad_input_and_send(&ds4);
            } else if (rx[0] == 0x3F && transferred >= sizeof(SwitchSimpleReport)) {
                const SwitchSimpleReport* simple = (const SwitchSimpleReport*)rx;
                SwitchInputOnlyReport sw_fallback;
                sw_fallback.buttons0 = simple->buttons0;
                sw_fallback.buttons1 = simple->buttons1;
                sw_fallback.hat = simple->hat;
                sw_fallback.left_stick_x = (uint8_t)(simple->left_stick_x >> 8);
                sw_fallback.left_stick_y = (uint8_t)(simple->left_stick_y >> 8);
                sw_fallback.right_stick_x = (uint8_t)(simple->right_stick_x >> 8);
                sw_fallback.right_stick_y = (uint8_t)(simple->right_stick_y >> 8);

                translator_convert_switch(&sw_fallback, &ds4, &s_trans_cfg);
                if (sw_fallback.buttons1 & SWITCH_BTN_HOME) {
                    ds4.buttons |= get_guide_button_mask();
                }
                handle_pad_input_and_send(&ds4);
            } else if (rx[0] == 0x81 && transferred >= 4 && rx[1] == 0x01 && rx[3] == 0x03 &&
                       !s_switch_pro_full_mode && !s_switch_pro_clone_handshake_tried && g_usb_state.endpoint_out != 0) {
                // Issue #148: Late Switch Pro USB handshake request from non-Nintendo Pro-compatible controller
                // (e.g. GameSir Cyclone 2 wired/dongle in Switch mode).
                daemon_log(LOG_LEVEL_INFO, "Switch Pro-compatible controller sent late 0x81 0x01 handshake request — performing 0x80 handshake");
                s_switch_pro_clone_handshake_tried = true;
                switch_pro_handshake_from_81();
            } else if (transferred >= (int)sizeof(SwitchInputOnlyReport) && rx[0] != 0x81) {
                // Passive mode fallback for clone controllers streaming direct reports without 0x30/0x3F prefix
                translator_convert_switch((const SwitchInputOnlyReport*)rx, &ds4, &s_trans_cfg);
                const SwitchInputOnlyReport* sw = (const SwitchInputOnlyReport*)rx;
                if (sw->buttons1 & SWITCH_BTN_HOME) {
                    ds4.buttons |= get_guide_button_mask();
                }
                handle_pad_input_and_send(&ds4);
            }
        } else if (g_usb_state.type == CONTROLLER_DS3 && transferred >= 10) {
            DS3Report ds3_pkt;
            const DS3Report* ds3_report = NULL;
            if (rx[0] == 0x01 && transferred >= (int)sizeof(DS3Report)) {
                ds3_report = (const DS3Report*)rx;
            } else if (rx[0] == 0x01) {
                memset(&ds3_pkt, 0, sizeof(ds3_pkt));
                memcpy(&ds3_pkt, rx, transferred < (int)sizeof(ds3_pkt) ? transferred : sizeof(ds3_pkt));
                if (transferred < 20) {
                    if (ds3_pkt.buttons2 & (1 << 0)) ds3_pkt.pressure_l2 = 0xFF;
                    if (ds3_pkt.buttons2 & (1 << 1)) ds3_pkt.pressure_r2 = 0xFF;
                }
                ds3_report = &ds3_pkt;
            }
            if (ds3_report) {
                translator_convert_ds3(ds3_report, &ds4, &s_trans_cfg);
                handle_pad_input_and_send(&ds4);
            }
        } else if (g_usb_state.type == CONTROLLER_STADIA && transferred >= 9) {
            static int s_logged_stadia_report = 0;
            if (s_logged_stadia_report < 10) {
                daemon_log(LOG_LEVEL_INFO, "Stadia report [%d bytes]: rx[0]=0x%02X rx[1]=0x%02X rx[2]=0x%02X rx[3]=0x%02X",
                           transferred, rx[0], (transferred > 1 ? rx[1] : 0), (transferred > 2 ? rx[2] : 0), (transferred > 3 ? rx[3] : 0));
                s_logged_stadia_report++;
            }

            const StadiaInputReport* stadia = NULL;
            StadiaInputReport temp_report;
            if (rx[0] == STADIA_REPORT_ID_INPUT && transferred >= (int)sizeof(StadiaInputReport)) {
                stadia = (const StadiaInputReport*)rx;
            } else if (transferred >= 9) {
                // If report ID 0x03 was stripped by USB host
                memset(&temp_report, 0, sizeof(temp_report));
                temp_report.report_id = STADIA_REPORT_ID_INPUT;
                int copy_len = transferred > (int)(sizeof(StadiaInputReport) - 1) ? (int)(sizeof(StadiaInputReport) - 1) : transferred;
                memcpy(&temp_report.dpad, rx, copy_len);
                stadia = &temp_report;
            }

            if (stadia) {
                translator_convert_stadia(stadia, &ds4, &s_trans_cfg);

                if (ds4.buttons != s_last_stadia_btn) {
                    s_last_stadia_btn = ds4.buttons;
                    daemon_log(LOG_LEVEL_INFO, "Stadia buttons active: 0x%08X", ds4.buttons);
                }

                handle_pad_input_and_send(&ds4);
            }
        } else if (g_usb_state.type == CONTROLLER_DS4 && transferred >= 10) {
            static int s_logged_ds4_report = 0;
            if (s_logged_ds4_report < 10) {
                daemon_log(LOG_LEVEL_INFO, "DS4 report [%d bytes]: rx[0]=0x%02X rx[1]=0x%02X rx[2]=0x%02X rx[3]=0x%02X",
                           transferred, rx[0], (transferred > 1 ? rx[1] : 0), (transferred > 2 ? rx[2] : 0), (transferred > 3 ? rx[3] : 0));
                s_logged_ds4_report++;
            }

            DS4Report ds4_pkt;
            const DS4Report* ds4_report = NULL;
            if (rx[0] == 0x01 && transferred >= (int)sizeof(DS4Report)) {
                ds4_report = (const DS4Report*)rx;
            } else if (rx[0] == 0x01) {
                memset(&ds4_pkt, 0, sizeof(ds4_pkt));
                memcpy(&ds4_pkt, rx, transferred < (int)sizeof(ds4_pkt) ? transferred : sizeof(ds4_pkt));
                ds4_report = &ds4_pkt;
            }

            if (ds4_report) {
                translator_convert_ds4(ds4_report, &ds4, &s_trans_cfg);
                log_motion_drift();
                handle_pad_input_and_send(&ds4);
            }
        } else if (g_usb_state.type == CONTROLLER_GENERIC_HID && transferred > 0) {
            if (s_logged_generic_report < 10) {
                daemon_log(LOG_LEVEL_INFO, "Generic HID report [%d bytes]: rx[0]=0x%02X rx[1]=0x%02X rx[2]=0x%02X rx[3]=0x%02X",
                           transferred, rx[0], (transferred > 1 ? rx[1] : 0), (transferred > 2 ? rx[2] : 0), (transferred > 3 ? rx[3] : 0));
                s_logged_generic_report++;
            }

            handle_generic_report(rx, transferred);
        }
    } else {
        // Immediate release on SCE_USBD_ERROR_NO_DEVICE (0x80240004 / -4) or repeated disconnect
        // during PS4 Rest Mode suspend (AGENTS.md Section 4.5 & Issue #92):
        // Do NOT call is_current_device_present_on_bus() here as querying the USB device list
        // while Orbis OS is suspending the USB stack blocks Rest Mode entry.
        if (ret == 0x80240004 || ret == -4) {
            daemon_log(LOG_LEVEL_INFO, "USB controller removed or system entering Rest Mode (ret=0x%08X) — releasing immediately", ret);
            s_consecutive_disconnects = 0;
            s_consecutive_timeouts = 0;
            s_consecutive_transfer_errors = 0;
            close_controller();
            return;
        }

        if (p_sceUsbdCheckConnected != NULL && p_sceUsbdCheckConnected(g_dev_handle) != 0) {
            s_consecutive_disconnects++;
            if (s_consecutive_disconnects >= 3) {
                daemon_log(LOG_LEVEL_INFO, "USB controller physical disconnect confirmed via CheckConnected (ret=0x%08X, count=%d)",
                           ret, s_consecutive_disconnects);
                s_consecutive_disconnects = 0;
                s_consecutive_timeouts = 0;
                s_consecutive_transfer_errors = 0;
                close_controller();
                return;
            }
        } else {
            s_consecutive_disconnects = 0;
        }

        if (ret == 0x80240007 || ret == -7) {
            s_consecutive_timeouts++;
            // Active bus presence probe: if device has timed out for ~30 consecutive polls (~500ms),
            // verify if the device is still physically enumerated on the USB bus.
            if (s_consecutive_timeouts >= 30) {
                if (!is_current_device_present_on_bus()) {
                    daemon_log(LOG_LEVEL_INFO, "USB controller physical disconnect confirmed (device gone from bus)");
                    s_consecutive_timeouts = 0;
                    s_consecutive_transfer_errors = 0;
                    close_controller();
                    return;
                }
                // Controller is still present on the bus, just idle
                s_consecutive_timeouts = 0;
            }

            // The controller sends reports only when something changes: end a tap that was held for one frame
            if (s_usb->xone_resend) send_xboxone_state();

            // Normal USB interrupt timeout: keep 250 Hz stream alive with last known state
            uint64_t now_to = daemon_sys_time_us();
            keep_usb_pad_alive(&s_primary, now_to, false);
            keep_usb_pad_alive(&s_secondary, now_to, false);
        } else if (ret != 0) {
            s_consecutive_transfer_errors++;
            if (g_usb_state.type == CONTROLLER_XBOX360 || g_usb_state.type == CONTROLLER_XBOXONE) {
                static int s_logged_xb_err = 0;
                if (s_logged_xb_err < 10) {
                    daemon_log(LOG_LEVEL_WARN, "%s interrupt transfer returned 0x%08X (ep=0x%02X, count=%d)",
                               controller_type_to_str(g_usb_state.type), ret, g_usb_state.endpoint_in, s_consecutive_transfer_errors);
                    s_logged_xb_err++;
                }
                int is_ep_error = (ret == 0x80240009 || ret == 0x802400FF);
                if (is_ep_error && p_sceUsbdClearHalt && (s_consecutive_transfer_errors == 1 || s_consecutive_transfer_errors % 25 == 0)) {
                    daemon_log(LOG_LEVEL_WARN, "%s EP_IN error 0x%08X — attempting ClearHalt recovery (count=%d)",
                               controller_type_to_str(g_usb_state.type), ret, s_consecutive_transfer_errors);
                    p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_in);
                    daemon_sys_usleep(10000);
                }
            } else if (g_usb_state.type == CONTROLLER_SWITCH_PRO || g_usb_state.type == CONTROLLER_SWITCH) {
                static int s_logged_sw_err = 0;
                if (s_logged_sw_err < 10) {
                    daemon_log(LOG_LEVEL_WARN, "Switch Pro interrupt transfer returned 0x%08X (ep=0x%02X, count=%d)",
                               ret, g_usb_state.endpoint_in, s_consecutive_transfer_errors);
                    s_logged_sw_err++;
                }
                int is_ep_error = (ret == 0x80240009 || ret == 0x802400FF);
                if (is_ep_error && p_sceUsbdClearHalt && (s_consecutive_transfer_errors == 1 || s_consecutive_transfer_errors % 25 == 0)) {
                    daemon_log(LOG_LEVEL_WARN, "Switch Pro EP_IN error 0x%08X — attempting ClearHalt recovery (count=%d)",
                               ret, s_consecutive_transfer_errors);
                    p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_in);
                    daemon_sys_usleep(10000);
                }
            } else if (g_usb_state.type == CONTROLLER_STADIA) {
                static int s_logged_st_err = 0;
                if (s_logged_st_err < 10) {
                    daemon_log(LOG_LEVEL_WARN, "Stadia interrupt transfer returned 0x%08X (ep=0x%02X, count=%d)",
                               ret, g_usb_state.endpoint_in, s_consecutive_transfer_errors);
                    s_logged_st_err++;
                }
                int is_ep_error = (ret == 0x80240009 || ret == 0x802400FF);
                if (is_ep_error && p_sceUsbdClearHalt && (s_consecutive_transfer_errors == 1 || s_consecutive_transfer_errors % 25 == 0)) {
                    daemon_log(LOG_LEVEL_WARN, "Stadia EP_IN error 0x%08X — attempting ClearHalt recovery (count=%d)",
                               ret, s_consecutive_transfer_errors);
                    p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_in);
                    daemon_sys_usleep(10000);
                }
            } else if (g_usb_state.type == CONTROLLER_DS4) {
                static int s_logged_ds4_err = 0;
                if (s_logged_ds4_err < 10) {
                    daemon_log(LOG_LEVEL_WARN, "DualShock 4 interrupt transfer returned 0x%08X (ep=0x%02X, count=%d)",
                               ret, g_usb_state.endpoint_in, s_consecutive_transfer_errors);
                    s_logged_ds4_err++;
                }
                int is_ep_error = (ret == 0x80240009 || ret == 0x802400FF);
                if (is_ep_error && p_sceUsbdClearHalt && (s_consecutive_transfer_errors == 1 || s_consecutive_transfer_errors % 25 == 0)) {
                    daemon_log(LOG_LEVEL_WARN, "DualShock 4 EP_IN error 0x%08X — attempting ClearHalt recovery (count=%d)",
                               ret, s_consecutive_transfer_errors);
                    p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_in);
                    daemon_sys_usleep(10000);
                }
            } else if (g_usb_state.type == CONTROLLER_DS3) {
                static int s_logged_ds3_err = 0;
                if (s_logged_ds3_err < 10) {
                    daemon_log(LOG_LEVEL_WARN, "DualShock 3 interrupt transfer returned 0x%08X (ep=0x%02X, count=%d)",
                               ret, g_usb_state.endpoint_in, s_consecutive_transfer_errors);
                    s_logged_ds3_err++;
                }
                int is_ep_error = (ret == 0x80240009 || ret == 0x802400FF);
                if (is_ep_error && p_sceUsbdClearHalt && (s_consecutive_transfer_errors == 1 || s_consecutive_transfer_errors % 25 == 0)) {
                    daemon_log(LOG_LEVEL_WARN, "DualShock 3 EP_IN error 0x%08X — attempting ClearHalt recovery (count=%d)",
                               ret, s_consecutive_transfer_errors);
                    p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_in);
                    daemon_sys_usleep(10000);
                }
            } else if (g_usb_state.type == CONTROLLER_GENERIC_HID) {
                static int s_logged_gen_err = 0;
                if (s_logged_gen_err < 10) {
                    daemon_log(LOG_LEVEL_WARN, "Generic HID interrupt transfer returned 0x%08X (ep=0x%02X, count=%d)",
                               ret, g_usb_state.endpoint_in, s_consecutive_transfer_errors);
                    s_logged_gen_err++;
                }
                int is_ep_error = (ret == 0x80240009 || ret == 0x802400FF);
                if (is_ep_error && p_sceUsbdClearHalt && (s_consecutive_transfer_errors == 1 || s_consecutive_transfer_errors % 10 == 0)) {
                    // Skip ClearHalt for Logitech controllers (VID 0x046D) due to LG_NOGET hardware quirk:
                    // EP0 control requests while active crash the internal microcontroller.
                    if (g_usb_state.vid != 0x046D) {
                        daemon_log(LOG_LEVEL_WARN, "Generic HID EP_IN error 0x%08X — attempting ClearHalt recovery (count=%d)",
                                   ret, s_consecutive_transfer_errors);
                        p_sceUsbdClearHalt(g_dev_handle, g_usb_state.endpoint_in);
                        daemon_sys_usleep(10000);
                    }
                }
            }

            // Check if device has persistent transfer failures
            int max_allowed_errors = 100;
            if (g_usb_state.type == CONTROLLER_GENERIC_HID) {
                max_allowed_errors = 250;
            } else if (g_usb_state.type == CONTROLLER_DS4) {
                max_allowed_errors = 25;
            }
            if (s_consecutive_transfer_errors >= max_allowed_errors) {
                daemon_log(LOG_LEVEL_INFO, "Closing controller after persistent transfer failure (ret=0x%08X, err_count=%d)",
                           ret, s_consecutive_transfer_errors);
                close_controller(); // reads the error count to pause before the next attempt
            } else {
                // Prevent "ghost phase" during USB transfer error loops: after 3 consecutive transfer errors
                // (e.g. pipe stall 0x802400FF), neutralize held buttons and sticks so the game never latches
                // the last pressed direction or button while the endpoint recovers or closes.
                uint64_t now_err = daemon_sys_time_us();
                keep_usb_pad_alive(&s_primary, now_err, s_consecutive_transfer_errors >= 3);
                keep_usb_pad_alive(&s_secondary, now_err, s_consecutive_transfer_errors >= 3);
            }
        }
    }
}

void usb_driver_shutdown(void) {
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        usb_select(i);
        if (i == 0 || g_usb_state.connected) close_controller();
    }
    if (p_sceUsbdExit) {
        p_sceUsbdExit();
    }
}

bool usb_driver_uses_device(libusb_device *dev) {
    return is_device_in_use(dev);
}

bool usb_driver_is_connected(void) {
    return usb_active_count() > 0;
}

bool usb_driver_has_high_polling(void) {
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        const UsbControllerState *usb = &s_devices[i].usb;
        if (usb->connected && usb->bInterval > 0 && usb->bInterval < 4) return true;
    }
    return false;
}

bool usb_driver_reload_hid_profiles(void) {
    bool reloaded = false;
    int previous = usb_selected();
    for (int i = 0; i < USB_MAX_CONTROLLERS; i++) {
        usb_select(i);
        if (!g_usb_state.connected || g_usb_state.type != CONTROLLER_GENERIC_HID) continue;
        generic_hid_reload(g_usb_state.vid, g_usb_state.pid);
        reloaded = true;
    }
    usb_select(previous);
    return reloaded;
}
