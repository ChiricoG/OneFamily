// Linux host test for USB mouse and keyboard: the real kbm.c and app_link.c on a simulated bus.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/kbm.c"
#include "ble_search.h"

DaemonConfig g_daemon_config;
static uint64_t now = 10000000;

/* ---- Devices ---- */
static const uint8_t KEYBOARD_6[] = { 0x05,0x01, 0x09,0x06, 0xA1,0x01, 0x05,0x07, 0x19,0xE0, 0x29,0xE7, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02, 0x95,0x01, 0x75,0x08, 0x81,0x01,
    0x95,0x05, 0x75,0x01, 0x05,0x08, 0x19,0x01, 0x29,0x05, 0x91,0x02, 0x95,0x01, 0x75,0x03, 0x91,0x01, 0x95,0x06, 0x75,0x08, 0x15,0x00, 0x26,0xFF,0x00, 0x05,0x07, 0x19,0x00, 0x2A,0xFF,0x00, 0x81,0x00, 0xC0 };
// Media keys (report 1) and every key as a bit (report 2)
static const uint8_t KEYBOARD_BITS[] = { 0x05,0x0C, 0x09,0x01, 0xA1,0x01, 0x85,0x01, 0x15,0x00, 0x26,0xFF,0x03, 0x19,0x00, 0x2A,0xFF,0x03, 0x75,0x10, 0x95,0x01, 0x81,0x00, 0xC0,
    0x05,0x01, 0x09,0x06, 0xA1,0x01, 0x85,0x02, 0x05,0x07, 0x19,0xE0, 0x29,0xE7, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02, 0x19,0x00, 0x29,0x77, 0x95,0x78, 0x81,0x02, 0xC0 };
static const uint8_t MOUSE_8[] = { 0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x09,0x01, 0xA1,0x00, 0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02, 0x95,0x01, 0x75,0x05, 0x81,0x01,
    0x05,0x01, 0x09,0x30, 0x09,0x31, 0x09,0x38, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x03, 0x81,0x06, 0xC0, 0xC0 };
// Receiver: report 2, 16 buttons, 12-bit movement, wheel, sideways wheel; then media keys in report 3
static const uint8_t MOUSE_12[] = { 0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x85,0x02, 0x09,0x01, 0xA1,0x00, 0x05,0x09, 0x19,0x01, 0x29,0x10, 0x15,0x00, 0x25,0x01, 0x95,0x10, 0x75,0x01, 0x81,0x02,
    0x05,0x01, 0x16,0x01,0xF8, 0x26,0xFF,0x07, 0x75,0x0C, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x06, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x01, 0x09,0x38, 0x81,0x06,
    0x05,0x0C, 0x0A,0x38,0x02, 0x95,0x01, 0x81,0x06, 0xC0, 0xC0, 0x05,0x0C, 0x09,0x01, 0xA1,0x01, 0x85,0x03, 0x75,0x10, 0x95,0x02, 0x15,0x01, 0x26,0xFF,0x02, 0x19,0x01, 0x2A,0xFF,0x02, 0x81,0x00, 0xC0 };
// X and Y as a range
static const uint8_t MOUSE_RANGE[] = { 0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x09,0x01, 0xA1,0x00, 0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02, 0x95,0x01, 0x75,0x05, 0x81,0x01,
    0x05,0x01, 0x19,0x30, 0x29,0x31, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02, 0x81,0x06, 0x09,0x38, 0x95,0x01, 0x81,0x06, 0xC0, 0xC0 };
static const uint8_t VENDOR[] = { 0x06,0x00,0xFF, 0x09,0x01, 0xA1,0x01, 0x85,0x10, 0x75,0x08, 0x95,0x06, 0x15,0x00, 0x26,0xFF,0x00, 0x09,0x01, 0x81,0x00, 0xC0 };
static const uint8_t PAD[] = { 0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02, 0xC0 };
static const uint8_t TABLET[] = { 0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02, 0xC0 };

typedef struct { int cls, sub, proto; const uint8_t *desc; int desc_len; } Intf;
#define HID(p, d) { 3, (p) ? 1 : 0, p, d, sizeof(d) }
typedef struct { uint16_t vid, pid; int count; Intf i[3]; } Model;
enum { KEYS6, KEYSBITS, MOUSE, GAMING, RECEIVER, HEADSET, PADKEYS, XPAD, POINTER, SONYKEYS, PLAINMOUSE, PLAINKEYS, PLAINPAD, PLAINVENDOR, MODELS };
static const Model MODEL[MODELS] = {
    [KEYS6] = { 0x046D, 0xC31C, 1, { HID(1, KEYBOARD_6) } }, [KEYSBITS] = { 0x1038, 0x161C, 2, { HID(1, KEYBOARD_6), HID(0, KEYBOARD_BITS) } },
    [MOUSE] = { 0x093A, 0x2510, 1, { HID(2, MOUSE_8) } }, [GAMING] = { 0x1532, 0x0084, 2, { HID(2, MOUSE_12), HID(1, KEYBOARD_6) } },
    [RECEIVER] = { 0x046D, 0xC52B, 3, { HID(1, KEYBOARD_6), HID(2, MOUSE_12), HID(0, VENDOR) } },
    [HEADSET] = { 0x0D8C, 0x0014, 2, { { 1, 1, 0, 0, 0 }, HID(1, KEYBOARD_6) } }, [PADKEYS] = { 0x0F0D, 0x0001, 2, { HID(0, PAD), HID(1, KEYBOARD_6) } },
    [XPAD] = { 0x3537, 0x1098, 2, { { 0xFF, 0x5D, 1, 0, 0 }, HID(1, KEYBOARD_6) } }, [POINTER] = { 0x056A, 0x0001, 1, { HID(2, TABLET) } },
    [SONYKEYS] = { 0x054C, 0x0001, 1, { HID(1, KEYBOARD_6) } },
    // Without the boot flag
    [PLAINMOUSE] = { 0x1234, 0x0001, 1, { HID(0, MOUSE_RANGE) } }, [PLAINKEYS] = { 0x1234, 0x0002, 1, { HID(0, KEYBOARD_6) } },
    [PLAINPAD] = { 0x1234, 0x0003, 1, { HID(0, PAD) } }, [PLAINVENDOR] = { 0x1234, 0x0004, 1, { HID(0, VENDOR) } }
};
typedef struct { uint8_t d[32]; int n; } Report;
typedef struct { bool plugged, open, by_pads; int model; uint8_t address; Report queue[3][64]; int queued[3]; int claimed[3], detached[3], protocol[3]; } Fake;
static Fake bus[4];
static libusb_device *listed[4];
static struct libusb_endpoint_descriptor eps[MODELS][3];
static struct libusb_interface_descriptor alts[MODELS][3];
static struct libusb_interface intfs[MODELS][3];
static struct libusb_config_descriptor cfgs[MODELS];

/* ---- The rest of the daemon ---- */
static int logs, notes, answers;
static char note[128];
void daemon_log(int level, const char *fmt, ...) { logs++; if (!getenv("VERBOSE")) return; va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); puts(""); }
void daemon_notify(const char *fmt, ...) { va_list a; va_start(a, fmt); vsnprintf(note, sizeof note, fmt, a); va_end(a); notes++; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_usleep(uint32_t us) { now += us; return 0; }
static char config[OF_KBM_MAX_FILE], status[4096], learn[32], learned[32], trying[4];
static char *file(const char *p) { return strstr(p, "kbm.ini") ? config : strstr(p, ".status") ? status : strstr(p, ".learned") ? learned : strstr(p, ".learn") ? learn : strstr(p, "kbm.async") ? trying : NULL; }
static char *fds[8];
int daemon_sys_open(const char *path, int flags, int mode) {
    if (strncmp(path, "/data/", 6)) return -1;
    char *f = file(path);
    assert(f);
    if (flags) strcpy(f, f == trying ? "x" : ""); else if (!f[0]) return -1;
    for (int i = 3; i < 8; i++) if (!fds[i]) { fds[i] = f; return i; }
    assert(!"files left open");
}
int daemon_sys_close(int fd) { assert(fds[fd]); fds[fd] = NULL; return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { size_t l = strlen(fds[fd]); assert(l <= n); memcpy(b, fds[fd], l); return (int)l; }
int daemon_sys_write(int fd, const void *b, size_t n) { memcpy(fds[fd], b, n); fds[fd][n] = 0; return (int)n; }
int daemon_sys_unlink(const char *path) { char *f = strncmp(path, "/data/", 6) ? NULL : file(path); if (f) f[0] = 0; return 0; }
int usb_driver_app_pads(AppLinkPad *p, int count, int max) { return count; }
int bt_driver_app_pads(AppLinkPad *p, int count, int max) { return count; }
void bt_driver_app_state(AppLinkBluetooth *b) {}
int usb_pair_app_state(void) { return 1; }
void ble_search_app_state(BleSearchState *b) { memset(b, 0, sizeof *b); }
const char *generic_hid_button_name(uint32_t bit) { return ""; }
const char *generic_hid_axis_name(int axis) { (void)axis; return "none"; }
int generic_hid_detect(libusb_device *d, int i, DetectedController *o) { o->type = CONTROLLER_GENERIC_HID; return MODEL[((Fake *)d)->model].count > 1; }
bool usb_driver_uses_device(libusb_device *d) { return ((Fake *)d)->by_pads; }
int usbd_is_sony_device(libusb_device *d, const struct libusb_device_descriptor *x) { return 1; }

static bool full;
static int busy, opened, pad_open = -1;
static OrbisPadData pad;
static uint32_t pad_seen;
static float turned;    // like a game with 15 % deadzone
static uint64_t pad_us;
int vpad_slot_open_dev(VPadSource s, uint64_t key, int *slot) { assert(key >= 8 && pad_open < 0); if (busy) { busy--; return -16; } if (full) return -1; *slot = pad_open = 2; opened++; pad_us = now; return 0; }
void vpad_slot_close(int slot) { assert(slot == pad_open); pad_open = -1; }
bool vpad_slot_is_active(int slot) { return slot == pad_open; }
int vpad_get_assigned_slot_num(int slot) { return slot + 1; }
const char *vpad_get_slot_user(int slot) { return ""; }
int32_t vpad_get_slot_user_id(int slot) { return 0x10000001 + slot; }
int vpad_send_data_slot(int slot, const OrbisPadData *d) {
    assert(slot == pad_open && d->connected && d->count == 1 && d->timestamp == now);
    float v = (pad.rightStick.x - 128) / 127.0f, m = fabsf(v);
    if (m > 0.15f) turned += (v > 0 ? 1 : -1) * (m - 0.15f) / 0.85f * (now - pad_us) / 1e6f;
    pad_us = now; pad = *d; pad_seen |= d->buttons;
    return 0;
}

/* ---- libSceUsbd ---- */
static bool no_async, refuse_submit, never_ends, stuck, refuse_claim, no_descriptor, always_error, stall_once;
static int in_flight, reads, submits, longest_wait, halts;
static struct libusb_transfer *flying[16];
static ssize_t get_list(libusb_device ***out) { int n = 0; for (int i = 0; i < 4; i++) if (bus[i].plugged) listed[n++] = (libusb_device *)&bus[i]; *out = listed; return n; }
static void free_list(libusb_device **l) {}
static int32_t get_desc(libusb_device *d, struct libusb_device_descriptor *o) { memset(o, 0, sizeof *o); o->idVendor = MODEL[((Fake *)d)->model].vid; o->idProduct = MODEL[((Fake *)d)->model].pid; return 0; }
int32_t usbd_get_active_config_descriptor(libusb_device *d, struct libusb_config_descriptor **o) { *o = &cfgs[((Fake *)d)->model]; return 0; }
void usbd_free_config_descriptor(struct libusb_config_descriptor *c) {}
static uint8_t get_bus(libusb_device *d) { return 1; }
static uint8_t get_address(libusb_device *d) { return ((Fake *)d)->address; }
static int32_t dev_open(libusb_device *d, libusb_device_handle **h) { Fake *f = (Fake *)d; assert(!f->open && !f->by_pads); f->open = true; *h = (libusb_device_handle *)f; return 0; }
static void dev_close(libusb_device_handle *h) { Fake *f = (Fake *)h; assert(f->open); for (int i = 0; i < 16; i++) assert(!flying[i] || flying[i]->dev_handle != h); f->open = false; memset(f->claimed, 0, sizeof f->claimed); }
static int32_t detach(libusb_device_handle *h, int32_t i) { ((Fake *)h)->detached[i]++; return 0; }
static int32_t claim(libusb_device_handle *h, int32_t i) { if (refuse_claim) return -6; assert(!((Fake *)h)->claimed[i]); ((Fake *)h)->claimed[i] = 1; return 0; }
static int32_t release(libusb_device_handle *h, int32_t i) { assert(((Fake *)h)->claimed[i]); ((Fake *)h)->claimed[i] = 0; return 0; }
static int32_t connected(libusb_device_handle *h) { return ((Fake *)h)->plugged ? 0 : 1; }
static int32_t clear_halt(libusb_device_handle *h, uint8_t ep) { halts++; return 0; }
static int32_t control(libusb_device_handle *h, uint8_t type, uint8_t r, uint16_t v, uint16_t i, unsigned char *d, uint16_t n, uint32_t to) {
    Fake *f = (Fake *)h; const Intf *x = &MODEL[f->model].i[i];
    assert(f->open);
    if (r == 6 && v == 0x2200) { reads++; if (no_descriptor) return -7; memcpy(d, x->desc, x->desc_len); return x->desc_len; }
    assert(f->claimed[i]);
    if (r == 0x0B) { assert(x->sub == 1); f->protocol[i] = v; return 0; }
    return r == 0x0A ? 0 : -1;
}
static bool next_report(Fake *f, int i, uint8_t *d, int max, int *n) {
    if (!f->queued[i]) return false;
    Report *r = &f->queue[i][0];
    assert(r->n <= max); memcpy(d, r->d, r->n); *n = r->n;
    memmove(r, r + 1, sizeof(Report) * --f->queued[i]);
    return true;
}
static int32_t interrupt(libusb_device_handle *h, uint8_t ep, uint8_t *d, int32_t max, int32_t *n, uint32_t to) {
    Fake *f = (Fake *)h; assert(f->claimed[ep - 0x81]);
    if (!f->plugged) return USBD_NO_DEVICE;
    if ((int)to > longest_wait) longest_wait = to;
    if (next_report(f, ep - 0x81, d, max, n)) { now += 200; return 0; }
    now += to * 1000; return USBD_TIMEOUT;
}
static struct libusb_transfer *alloc(int32_t n) { return calloc(1, sizeof(struct libusb_transfer)); }
static void fill(struct libusb_transfer *t, libusb_device_handle *h, unsigned char ep, unsigned char *b, int32_t n, libusb_transfer_cb_fn cb, void *u, uint32_t to) {
    t->dev_handle = h; t->endpoint = ep; t->buffer = b; t->length = n; t->callback = cb; t->user_data = u; t->timeout = to;
}
static uint64_t deadline[16];
static int32_t submit(struct libusb_transfer *t) {
    if (refuse_submit) return -1;
    assert(((Fake *)t->dev_handle)->claimed[t->endpoint - 0x81]);
    if (!((Fake *)t->dev_handle)->plugged) return -4;
    for (int i = 0; i < 16; i++) assert(flying[i] != t);
    for (int i = 0; i < 16; i++) if (!flying[i]) { flying[i] = t; deadline[i] = t->timeout ? now + t->timeout * 1000 : 0; submits++; return 0; }
    assert(0);
}
static bool cancelled[16];
static int32_t cancel(struct libusb_transfer *t) { for (int i = 0; i < 16; i++) if (flying[i] == t) cancelled[i] = true; return 0; }
static int32_t events(void *tv) {
    assert(((int64_t *)tv)[0] == 0 && ((int64_t *)tv)[1] == 0);
    for (int i = 0; i < 16; i++) {
        struct libusb_transfer *t = flying[i];
        if (!t) continue;
        Fake *f = (Fake *)t->dev_handle; int n = 0;
        if (never_ends && !(cancelled[i] && !stuck)) continue;
        if (!f->plugged && !always_error) t->status = LIBUSB_TRANSFER_NO_DEVICE;
        else if (cancelled[i]) t->status = LIBUSB_TRANSFER_CANCELLED;
        else if (stall_once) { stall_once = false; t->status = LIBUSB_TRANSFER_STALL; }
        else if (always_error) t->status = LIBUSB_TRANSFER_ERROR;
        else if (next_report(f, t->endpoint - 0x81, t->buffer, t->length, &n)) t->status = LIBUSB_TRANSFER_COMPLETED;
        else if (deadline[i] && now >= deadline[i]) t->status = LIBUSB_TRANSFER_TIMED_OUT;
        else continue;
        t->actual_length = n; flying[i] = NULL; cancelled[i] = false;
        t->callback(t);
    }
    return 0;
}

/* ---- Helpers ---- */
static void plug(int i, int model, uint8_t address) { bool open = bus[i].open; assert(!open); bus[i] = (Fake){ .plugged = true, .model = model, .address = address }; }
static void unplug(int i) { bus[i].plugged = false; }
static void send(int i, int intf, int n, ...) { va_list a; va_start(a, n); Report *r = &bus[i].queue[intf][bus[i].queued[intf]++]; r->n = n; for (int k = 0; k < n; k++) r->d[k] = va_arg(a, int); va_end(a); }
static void run(uint64_t us) { uint64_t end = now + us; while (now < end) { kbm_poll(); app_link_poll_learn(now); now += 1000; } }
static void key(int i, int code) { send(i, 0, 8, 0, 0, code, 0, 0, 0, 0, 0); }
static void turn(int on) { sprintf(config, "enabled = %d\n", on); kbm_reload(); }
static const char *get_status(void) { app_link_write_status(); assert(strstr(status, "\nend = 1\n")); return status; }
#define HAS(text) assert(strstr(get_status(), text))
static void start(const char *ini) {    // the daemon starts
    memset(s_devices, 0, sizeof s_devices); memset(s_interfaces, 0, sizeof s_interfaces); memset(s_ignored, 0, sizeof s_ignored); memset(s_down, 0, sizeof s_down); memset(s_tapped, 0, sizeof s_tapped);
    s_known_count = 0; s_async = no_async ? ASYNC_OFF : ASYNC_UNKNOWN; s_async_read = false; s_async_since_us = s_scan_us = s_open_us = s_learn_until_us = 0; s_failed = false; s_slot = -1; s_wanted = false;
    memset(bus, 0, sizeof bus); strcpy(config, ini); notes = opened = submits = 0; pad_seen = 0; memset(&pad, 0, sizeof pad);
    kbm_init(0);
}
static void stop(void) { kbm_shutdown(); assert(pad_open < 0); for (int i = 0; i < 4; i++) assert(!bus[i].open); for (int i = 0; i < 16; i++) assert(!flying[i]); }
int daemon_sys_dlsym(int h, const char *name, void **out) {
    static const struct { const char *name; void *f; } F[] = { { "GetDeviceDescriptor", get_desc }, { "GetDeviceList", get_list }, { "FreeDeviceList", free_list }, { "GetBusNumber", get_bus },
        { "GetDeviceAddress", get_address }, { "Open", dev_open }, { "Close", dev_close }, { "DetachKernelDriver", detach }, { "ClaimInterface", claim }, { "ReleaseInterface", release },
        { "CheckConnected", connected }, { "ClearHalt", clear_halt }, { "ControlTransfer", control }, { "InterruptTransfer", interrupt }, { "AllocTransfer", alloc }, { "SubmitTransfer", submit },
        { "CancelTransfer", cancel }, { "FillInterruptTransfer", fill }, { "HandleEventsTimeout", events } };
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) if (!strcmp(name + 7, F[i].name)) { *out = F[i].f; return 0; }
    assert(!"unknown function");
}

// Everything a player does, with both ways of reading
static void play(void) {
    // Off: nothing is opened, but the app sees what is connected
    start(""); plug(0, KEYS6, 3); plug(1, MOUSE, 4); run(12000000);
    assert(!bus[0].open && !bus[1].open && !bus[0].detached[0] && !notes); HAS("kbm_keyboard = 1\nkbm_mouse = 1\nkbm_ready = 0\nkbm_failed = 0\nkbm_slot = 0\n");
    key(0, 0x1A); run(30000); assert(pad_open < 0); bus[0].queued[0] = 0;

    // On: taken, but no player until a key or a click. Moving the mouse, the wheel and the pause key do not count
    turn(1); run(3000000);
    assert(bus[0].claimed[0] && bus[1].claimed[0] && bus[0].detached[0] == 1 && bus[0].protocol[0] == 1 && !opened && !notes);
    HAS("kbm_ready = 1\nkbm_failed = 0\nkbm_slot = 0\n");
    assert(trying[0] == 0);
    send(1, 0, 4, 0, 50, 5, 1); key(0, 0x45); key(0, 0); run(100000); assert(!opened);
    key(0, 0x2C); run(100000); assert(opened == 1 && notes == 1 && !strcmp(note, "OneFamily: Mouse and Keyboard (Player 3)")); HAS("kbm_slot = 3\nkbm_player = 3\nkbm_paused = 0\n"); HAS("\nuser_id = 0x10000003\n");
    assert(pad_seen == 0);                                  // the key that woke it up chooses nothing
    key(0, 0); run(30000); key(0, 0x2C); run(30000); assert(pad.buttons == ORBIS_PAD_BUTTON_CROSS);
    key(0, 0); run(30000); assert(pad.buttons == 0);

    // Keys together, the modifiers, and a tap that is over before the next step
    send(0, 0, 8, 0x02, 0, 0x1A, 0x07, 0, 0, 0, 0); run(30000); assert(pad.buttons == ORBIS_PAD_BUTTON_L3 && pad.leftStick.x == 218 && pad.leftStick.y == 38);
    send(0, 0, 8, 0, 0, 1, 1, 1, 1, 1, 1); run(30000); assert(pad.buttons == ORBIS_PAD_BUTTON_L3 && pad.leftStick.x == 218);  // too many keys: as before
    key(0, 0); run(30000); assert(pad.leftStick.x == 128 && !pad.buttons); pad_seen = 0;
    key(0, 0x15); key(0, 0); run(30000); assert(pad_seen == ORBIS_PAD_BUTTON_SQUARE && !pad.buttons);

    // Mouse: buttons, and all of the movement
    send(1, 0, 4, 1, 0, 0, 0); run(30000); assert(pad.buttons == ORBIS_PAD_BUTTON_R2 && pad.analogButtons.r2 == 255);
    send(1, 0, 4, 0, 0, 0, 0); run(100000); turned = 0;
    for (int i = 0; i < 50; i++) { send(1, 0, 4, 0, 10, 0, 0); run(8000); }
    run(200000); assert(fabsf(turned - 500 * 0.00025f) < 0.003f);
    turned = 0; for (int i = 0; i < 60; i++) send(1, 0, 4, 0, 0xF6, 0, 0);
    run(900000); assert(fabsf(turned + 0.15f) < 0.004f);        // a jump: limited

    // Pause: nothing gets through, and back
    key(0, 0x45); run(30000); key(0, 0x2C); run(30000); assert(!pad.buttons); HAS("kbm_paused = 1"); key(0, 0); run(30000);
    key(0, 0x45); run(30000); key(0, 0); run(30000); HAS("kbm_paused = 0");

    // The app asks for a key: not the one that is already down, and the pad does nothing meanwhile
    key(0, 0x1A); run(30000); assert(pad.leftStick.y == 1); strcpy(learn, "7 9\n"); run(30000); assert(pad.leftStick.y == 128 && !learned[0]);
    pad_seen = 0; send(0, 0, 8, 0, 0, 0x1A, 0x2C, 0, 0, 0, 0); run(50000); assert(!strcmp(learned, "7 44\n") && !pad_seen);
    run(50000); assert(!pad_seen); key(0, 0); run(30000); key(0, 0x2C); run(30000); assert(pad_seen == ORBIS_PAD_BUTTON_CROSS); key(0, 0); run(30000);
    learned[0] = 0; strcpy(learn, "8 9\n"); run(30000); send(1, 0, 4, 0, 9, 9, 0xFF); run(30000); assert(!strcmp(learned, "8 262\n"));  // wheel down
    learned[0] = 0; strcpy(learn, "9 9\n"); run(30000); strcpy(learn, "9 0\n"); run(30000); key(0, 0x2C); run(30000); assert(!learned[0] && pad.buttons); key(0, 0); run(30000);
    strcpy(learn, "10 9\n"); run(9200000); key(0, 0x2C); run(30000); assert(!learned[0] && pad.buttons); key(0, 0); run(30000);

    // The keyboard goes away with a key down: released, the mouse goes on. Back again without a new player
    key(0, 0x2C); run(30000); assert(pad.buttons); unplug(0); run(1200000); assert(!pad.buttons && pad_open >= 0 && !bus[0].open); run(6000000); HAS("kbm_keyboard = 0\nkbm_mouse = 1\n");
    plug(0, KEYSBITS, 9); run(6000000); assert(bus[0].claimed[0] && bus[0].claimed[1] && opened == 1);
    { uint8_t d[17] = { 2, 1 }; Report *r = &bus[0].queue[1][bus[0].queued[1]++]; d[2 + 0x09 / 8] |= 1 << (0x09 % 8); d[2 + 0x1A / 8] |= 1 << (0x1A % 8); memcpy(r->d, d, 17); r->n = 17; }
    run(30000); assert(pad.buttons == (ORBIS_PAD_BUTTON_TRIANGLE | ORBIS_PAD_BUTTON_CIRCLE) && pad.leftStick.y == 1);
    send(0, 1, 3, 1, 0xE9, 0); key(0, 0); run(30000); assert(pad.buttons == (ORBIS_PAD_BUTTON_TRIANGLE | ORBIS_PAD_BUTTON_CIRCLE));      // other reports change nothing
    { Report *r = &bus[0].queue[1][bus[0].queued[1]++]; memset(r, 0, sizeof *r); r->d[0] = 2; r->n = 17; } run(30000); assert(!pad.buttons);

    // Everything unplugged: the player leaves; plugged in again: a key brings it back
    unplug(0); unplug(1); run(1200000); assert(pad_open < 0 && !strcmp(note, "OneFamily: Mouse and Keyboard Disconnected"));
    plug(2, RECEIVER, 11); run(4000000); assert(bus[2].claimed[0] && bus[2].claimed[1] && !bus[2].claimed[2] && !bus[2].detached[2] && opened == 1);
    HAS("kbm_keyboard = 1\nkbm_mouse = 1\n");
    busy = 2; send(2, 1, 8, 2, 1, 0, 0, 0, 0, 0, 0); run(1000000); assert(opened == 2 && !pad.buttons);     // another controller has just joined
    send(2, 1, 8, 2, 0, 0, 0, 0, 0, 0, 0); run(30000); turned = 0;
    send(2, 1, 8, 2, 0x18, 0, 0xCE, 0x0F, 0, 0, 0); run(30000); assert(pad.buttons == 0); run(200000); assert(fabsf(turned + 50 * 0.00025f) < 0.0016f); // X = -50, 12 bits; side buttons have no action
    // Turned off: everything is given back
    turn(0); run(100000); assert(pad_open < 0 && !bus[2].open); HAS("kbm_ready = 0\n"); run(6000000); assert(!bus[2].open); HAS("kbm_keyboard = 1\n");
    stop();

    // What must be left alone
    start("enabled = 1\n"); plug(0, HEADSET, 3); plug(1, PADKEYS, 4); plug(2, XPAD, 5); plug(3, SONYKEYS, 6); run(9000000);
    for (int i = 0; i < 4; i++) assert(!bus[i].open && !bus[i].detached[1] && !bus[i].detached[0]);
    HAS("kbm_keyboard = 0\nkbm_mouse = 0\nkbm_ready = 0\nkbm_failed = 0\n");
    unplug(0); unplug(1); unplug(2); unplug(3); run(6000000); plug(0, POINTER, 7); plug(1, KEYS6, 8); bus[1].by_pads = true; run(9000000); assert(!bus[0].open && !bus[1].open);
    stop();

    // A gaming mouse alone is only a mouse. No free player: said once per try. The PS4 does not give it: the app says so
    start("enabled = 1\n"); plug(0, GAMING, 3); run(3000000); HAS("kbm_keyboard = 0\nkbm_mouse = 1\nkbm_ready = 1\n");
    full = true; send(0, 0, 8, 2, 1, 0, 0, 0, 0, 0, 0); run(1000000); assert(notes == 1 && strstr(note, "No free player")); full = false;
    send(0, 0, 8, 2, 0, 0, 0, 0, 0, 0, 0); run(3000000); assert(notes == 1); send(0, 0, 8, 2, 1, 0, 0, 0, 0, 0, 0); run(100000); assert(opened == 1); stop();
    refuse_claim = true; start("enabled = 1\n"); plug(0, KEYS6, 3); run(10000000); HAS("kbm_ready = 0\nkbm_failed = 1\n"); int l = logs; run(10000000); assert(logs - l < 12);
    refuse_claim = false; run(16000000); HAS("kbm_ready = 1\nkbm_failed = 0\n"); stop();
    // No answer about the format: the simple one
    no_descriptor = true; start("enabled = 1\n"); plug(0, KEYS6, 3); plug(1, MOUSE, 4); run(9000000); assert(bus[0].claimed[0] && bus[1].claimed[0]); assert(bus[0].protocol[0] == 0);
    key(0, 0x2C); run(30000); key(0, 0); run(30000); key(0, 0x2C); send(1, 0, 3, 2, 0, 0); run(30000); assert(pad.buttons == (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_L2)); no_descriptor = false; stop();
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int m = 0; m < MODELS; m++) {
        for (int i = 0; i < MODEL[m].count; i++) {
            const Intf *x = &MODEL[m].i[i];
            eps[m][i] = (struct libusb_endpoint_descriptor){ .bEndpointAddress = 0x81 + i, .bmAttributes = 3, .wMaxPacketSize = x->desc == KEYBOARD_BITS ? 32 : 8, .bInterval = x->proto == 2 ? 1 : 10 };
            alts[m][i] = (struct libusb_interface_descriptor){ .bInterfaceNumber = i, .bNumEndpoints = 1, .bInterfaceClass = x->cls, .bInterfaceSubClass = x->sub, .bInterfaceProtocol = x->proto, .endpoint = &eps[m][i] };
            intfs[m][i] = (struct libusb_interface){ &alts[m][i], 1 };
        }
        cfgs[m] = (struct libusb_config_descriptor){ .bNumInterfaces = MODEL[m].count, .interface = intfs[m] };
    }
    play(); assert(submits > 0 && s_async == ASYNC_WORKS && longest_wait == 0);
    no_async = true; play(); assert(submits == 0 && longest_wait <= 8); no_async = false;
    puts("play: OK in the background and in turn");

    // Reading in the background: refused, silent, crashed, errors, a stall
    start("enabled = 1\n"); plug(0, KEYS6, 3); refuse_submit = true; run(3000000); assert(s_async == ASYNC_OFF && !trying[0]); key(0, 0x2C); run(50000); assert(opened == 1); refuse_submit = false; stop();
    start("enabled = 1\n"); plug(0, KEYS6, 3); never_ends = true; run(2000000); assert(trying[0]); run(4000000); assert(s_async == ASYNC_OFF && !trying[0]); key(0, 0x2C); run(50000); assert(opened == 1);
    turn(0); turn(1); assert(s_async == ASYNC_UNKNOWN); never_ends = false; run(4000000); assert(s_async == ASYNC_WORKS); stop();
    strcpy(trying, "x"); start("enabled = 1\n"); assert(s_async == ASYNC_OFF); turn(0); assert(!trying[0]); turn(1); assert(s_async == ASYNC_UNKNOWN); stop();
    start("enabled = 1\n"); plug(0, KEYS6, 3); run(200000); assert(s_async_since_us && trying[0]); unplug(0); run(50000); assert(!trying[0] && !s_async_since_us); run(20000000); plug(0, KEYS6, 4); run(3000000); assert(s_async == ASYNC_WORKS);
    stall_once = true; run(50000); assert(halts == 1); key(0, 0x2C); run(50000); assert(opened == 1); key(0, 0); run(50000);
    always_error = true; run(2000000); assert(!bus[0].open && pad_open < 0); int l = logs; run(12000000); assert(!bus[0].open && logs - l < 5); always_error = false; run(8000000); assert(bus[0].open); stop();
    // libSceUsbd keeps a transfer: the device is not closed under it, and nothing breaks
    start("enabled = 1\n"); plug(0, KEYS6, 3); run(3000000); never_ends = stuck = true; turn(0); assert(bus[0].open && flying[0]); never_ends = stuck = false; bus[0].plugged = false; run(100000); events((int64_t[2]){ 0, 0 }); assert(!flying[0]);
    // Descriptors with nonsense
    static uint8_t junk[300]; Interface f; bool g; srand(1);
    for (int n = 0; n < 200000; n++) { int len = rand() % 300; for (int i = 0; i < len; i++) junk[i] = rand(); if (n & 1) memcpy(junk, MOUSE_12, sizeof MOUSE_12), junk[rand() % sizeof MOUSE_12] = rand(), len = sizeof MOUSE_12;
        memset(&f, 0, sizeof f); int bytes = parse_descriptor(&f, junk, len, &g); assert(bytes >= 0 && bytes <= KBM_BUFFER); handle_report(&f, junk, rand() % 64); }
    // Without the boot flag: opened after the controllers had their turn, used if it is a mouse or a keyboard
    start(""); plug(0, PLAINMOUSE, 3); plug(1, PLAINKEYS, 4); run(9000000); assert(!bus[0].open && !bus[1].open); HAS("kbm_keyboard = 0\nkbm_mouse = 0\n");
    turn(1); run(9000000); assert(bus[0].claimed[0] && bus[1].claimed[0] && !bus[0].protocol[0]); HAS("kbm_keyboard = 1\nkbm_mouse = 1\nkbm_ready = 1\n");
    key(1, 0x2C); run(50000); key(1, 0); run(50000); key(1, 0x2C); send(0, 0, 4, 2, 0, 0, 0); run(50000); assert(opened == 1 && pad.buttons == (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_L2));
    key(1, 0); send(0, 0, 4, 0, 0, 0, 0); run(100000); turned = 0; for (int i = 0; i < 50; i++) { send(0, 0, 4, 0, 10, 0, 0); run(8000); } run(200000); assert(fabsf(turned - 500 * 0.00025f) < 0.003f);
    unplug(0); run(6000000); HAS("kbm_keyboard = 1\nkbm_mouse = 0\n"); stop();
    start("enabled = 1\n"); plug(0, PLAINPAD, 3); plug(1, PLAINVENDOR, 4); reads = 0; run(2000000); assert(!reads); run(30000000); assert(reads == 2 && !bus[0].open && !bus[1].open && !bus[0].detached[0] && !bus[1].detached[0]);
    HAS("kbm_keyboard = 0\nkbm_mouse = 0\nkbm_ready = 0\nkbm_failed = 0\n"); stop();
    no_descriptor = true; start("enabled = 1\n"); plug(0, PLAINVENDOR, 3); reads = 0; run(60000000); assert(reads == 2 && !bus[0].open); no_descriptor = false; stop();    // asked twice, not forever
    // Only errors in the background, from the start or after the first try: read in turn. Unplugged is not an error of this kind
    start("enabled = 1\n"); plug(0, KEYS6, 3); always_error = true; run(3000000); assert(s_async == ASYNC_OFF && !trying[0] && bus[0].open); key(0, 0x2C); run(50000); assert(opened == 1); stop(); always_error = false;
    start("enabled = 1\n"); plug(0, KEYS6, 3); run(3000000); assert(s_async == ASYNC_WORKS); always_error = true; run(3000000); assert(s_async == ASYNC_OFF && bus[0].open); key(0, 0x2C); run(50000); assert(opened == 1); stop(); always_error = false;
    start("enabled = 1\n"); plug(0, KEYS6, 3); run(200000); assert(s_async_since_us); always_error = true; unplug(0); run(3000000); assert(s_async == ASYNC_UNKNOWN && !trying[0] && !bus[0].open); always_error = false;
    plug(0, KEYS6, 4); run(6000000); assert(s_async == ASYNC_WORKS && bus[0].open); stop();
    puts("kbm: OK");
}
