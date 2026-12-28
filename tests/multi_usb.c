// Linux host regression test for several USB controllers at once (Issues #137, #144).
// Simulates the USB bus and the virtual pads; runs the real driver, detection and HID parser.
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include "../daemon/src/usb_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 10000000;

enum { XINPUT, ARCADE, KEYBOARD, GIP };
typedef struct { bool plugged; int kind; uint8_t address; uint16_t vid, pid; uint8_t report[20]; int len; bool open; int writes; uint8_t out[8]; } Fake;
static Fake bus[6];
static libusb_device *listed[6];
static int list_calls;

static struct { bool active; uint64_t key; OrbisPadData data; } pads[VPAD_MAX_SLOTS];
static uint64_t last_add;
static int adds;
static vpad_rumble_cb_t rumble;

// Xin-Mo style encoder: two identical collections, 2-bit signed axes, 14 buttons
static const uint8_t arcade[] = {
    0x05,0x01, 0x09,0x04, 0xA1,0x01, 0x85,0x01, 0x09,0x01, 0xA1,0x00,
    0x09,0x30, 0x09,0x31, 0x15,0xFF, 0x25,0x01, 0x75,0x02, 0x95,0x02, 0x81,0x02, 0xC0,
    0x05,0x09, 0x19,0x01, 0x29,0x0C, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x0C, 0x81,0x02, 0xC0,
};

void daemon_log(int level, const char *fmt, ...) {
    if (!getenv("VERBOSE")) return;
    va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); puts("");
}
void daemon_notify(const char *fmt, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_usleep(uint32_t us) { now += us; return 0; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
static char status[256];
int daemon_sys_open(const char *path, int flags, int mode) { return strstr(path, "status") ? 7 : -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { memcpy(status, b, n); status[n] = 0; return (int)n; }
int daemon_sys_load_prx(const char *n, int *h) { return -1; }
int daemon_sys_dlsym(int h, const char *s, void **o) { return -1; }
uint64_t sceKernelGetProcessTime(void) { return now; }

void vpad_set_rumble_callback(vpad_rumble_cb_t cb) { rumble = cb; }
int vpad_get_assigned_slot_num(int slot) { return slot + 1; }
const char *vpad_get_assigned_user(void) { return "User"; }
bool vpad_slot_is_active(int slot) { return slot >= 0 && pads[slot].active; }
int vpad_slot_open_dev(VPadSource source, uint64_t key, int *slot) {
    if (last_add && now - last_add < 2500000) return -16;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) assert(!pads[i].active || pads[i].key != key);
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (pads[i].active) continue;
        pads[i].active = true; pads[i].key = key; *slot = i; last_add = now; adds++;
        return 0;
    }
    return -1;
}
void vpad_slot_close(int slot) { pads[slot].active = false; }
int vpad_send_data_slot(int slot, const OrbisPadData *d) { assert(pads[slot].active); pads[slot].data = *d; return 0; }

static struct libusb_endpoint_descriptor eps[4][2] = {
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 4},
     {.bEndpointAddress = 0x02, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 8}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 64, .bInterval = 4},
     {.bEndpointAddress = 0x01, .bmAttributes = 3, .wMaxPacketSize = 64, .bInterval = 4}},
};
static struct libusb_interface_descriptor alts[4] = {
    {.bNumEndpoints = 2, .bInterfaceClass = 0xFF, .bInterfaceSubClass = 0x5D, .bInterfaceProtocol = 1, .endpoint = eps[0]},
    {.bNumEndpoints = 1, .bInterfaceClass = 3, .endpoint = eps[1]},
    {.bNumEndpoints = 1, .bInterfaceClass = 3, .bInterfaceSubClass = 1, .bInterfaceProtocol = 1, .endpoint = eps[2]},
    {.bNumEndpoints = 2, .bInterfaceClass = 0xFF, .bInterfaceSubClass = 0x47, .bInterfaceProtocol = 0xD0, .endpoint = eps[3]},
};
static struct libusb_interface ifaces[4] = {{&alts[0], 1}, {&alts[1], 1}, {&alts[2], 1}, {&alts[3], 1}};
static struct libusb_config_descriptor cfgs[4] = {
    {.bNumInterfaces = 1, .interface = &ifaces[0]}, {.bNumInterfaces = 1, .interface = &ifaces[1]},
    {.bNumInterfaces = 1, .interface = &ifaces[2]}, {.bNumInterfaces = 1, .interface = &ifaces[3]}};

static ssize_t get_list(libusb_device ***out) {
    int n = 0; list_calls++;
    for (int i = 0; i < 6; i++) if (bus[i].plugged) listed[n++] = (libusb_device *)&bus[i];
    *out = listed; return n;
}
static void free_list(libusb_device **l) {}
static int32_t get_desc(libusb_device *d, struct libusb_device_descriptor *o) {
    Fake *f = (Fake *)d; memset(o, 0, sizeof *o); o->idVendor = f->vid; o->idProduct = f->pid; return 0;
}
static int32_t get_cfg(libusb_device *d, struct libusb_config_descriptor **o) { *o = &cfgs[((Fake *)d)->kind]; return 0; }
static uint8_t get_bus(libusb_device *d) { return 1; }
static uint8_t get_addr(libusb_device *d) { return ((Fake *)d)->address; }
static int32_t dev_open(libusb_device *d, libusb_device_handle **h) {
    Fake *f = (Fake *)d; assert(f->plugged && !f->open); f->open = true; *h = (libusb_device_handle *)f; return 0;
}
static void dev_close(libusb_device_handle *h) { assert(((Fake *)h)->open); ((Fake *)h)->open = false; }
static int32_t claim(libusb_device_handle *h, int32_t i) { return 0; }
static int32_t connected(libusb_device_handle *h) { return ((Fake *)h)->plugged ? 0 : 1; }
static int32_t control(libusb_device_handle *h, uint8_t t, uint8_t r, uint16_t v, uint16_t i, unsigned char *d, uint16_t n, uint32_t to) {
    Fake *f = (Fake *)h;
    if (r == 6 && v == 0x2200 && f->kind == ARCADE) {
        int half = sizeof arcade; assert(n >= 2 * half);
        memcpy(d, arcade, half); memcpy(d + half, arcade, half); d[half + 7] = 2; return 2 * half;
    }
    return -1;
}
static uint32_t max_timeout;
static uint8_t gip[64];
static int gip_n;
static int32_t interrupt(libusb_device_handle *h, uint8_t ep, uint8_t *d, int32_t n, int32_t *done, uint32_t to) {
    Fake *f = (Fake *)h; *done = 0;
    if (!f->plugged) return (int32_t)0x80240004;
    if (!(ep & 0x80)) { if (f->kind == GIP && gip_n < 64) gip[gip_n++] = d[0]; f->writes++; memset(f->out, 0, 8); memcpy(f->out, d, n < 8 ? n : 8); *done = n; return 0; }
    if (to > max_timeout) max_timeout = to;
    if (!f->len) { now += to * 1000; return (int32_t)0x80240007; }
    memcpy(d, f->report, f->len); *done = f->len; f->len = 0; now += 500; return 0;
}

static void run(uint64_t us) { uint64_t end = now + us; while (now < end) { usb_driver_poll_step(); now += 1000; } }
static void plug(int i, int kind, uint8_t address, uint16_t vid, uint16_t pid) {
    bus[i] = (Fake){ .plugged = true, .kind = kind, .address = address, .vid = vid, .pid = pid };
}
static void press_x360(int i, uint8_t buttons_high) {
    memset(bus[i].report, 0, 20); bus[i].report[1] = 0x14; bus[i].report[3] = buttons_high; bus[i].len = 20;
}
static void arcade_report(int i, uint8_t rid, uint8_t x, uint16_t buttons) {
    bus[i].report[0] = rid; bus[i].report[1] = (uint8_t)(x | (buttons << 4)); bus[i].report[2] = (uint8_t)(buttons >> 4); bus[i].len = 3;
}
static int pad_count(void) { int n = 0; for (int i = 0; i < VPAD_MAX_SLOTS; i++) n += pads[i].active; return n; }

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    p_sceUsbdGetDeviceList = get_list; p_sceUsbdFreeDeviceList = free_list; p_sceUsbdGetDeviceDescriptor = get_desc;
    p_sceUsbdGetActiveConfigDescriptor = get_cfg; p_sceUsbdOpen = dev_open; p_sceUsbdClose = dev_close;
    p_sceUsbdClaimInterface = claim; p_sceUsbdCheckConnected = connected; p_sceUsbdControlTransfer = control;
    p_sceUsbdInterruptTransfer = interrupt; p_sceUsbdGetBusNumber = get_bus; p_sceUsbdGetDeviceAddress = get_addr;
    vpad_set_rumble_callback(send_usb_rumble);
    g_daemon_config.enable_rumble = 1;
    g_daemon_config.trigger_threshold = 30; g_daemon_config.stick_deadzone = 15;
    translator_init(&s_trans_cfg);

    // One controller: same read timeout as before, and no repeated work after the extra scan passes
    g_daemon_config.multi_usb = 1;
    plug(0, XINPUT, 5, 0x3537, 0x1098);
    run(3000000);
    assert(pad_count() == 1 && pads[0].key == 0 && max_timeout == 16);
    press_x360(0, 0x10); run(20000);
    assert(pads[0].data.buttons == DS4_BUTTON_CROSS);

    // A second identical controller becomes an independent pad (#137)
    plug(1, XINPUT, 6, 0x3537, 0x1098);
    run(9000000);
    assert(pad_count() == 2 && pads[1].key == 2 && usb_active_count() == 2);
    max_timeout = 0;
    press_x360(0, 0x10); press_x360(1, 0x20); run(40000);
    assert(pads[0].data.buttons == DS4_BUTTON_CROSS && pads[1].data.buttons == DS4_BUTTON_CIRCLE);
    assert(max_timeout == 6);

    // Rumble reaches only the matching controller
    int w0 = bus[0].writes, w1 = bus[1].writes;
    rumble(2, 200, 100);
    assert(bus[0].writes == w0 && bus[1].writes == w1 + 1 && bus[1].out[3] == 200 && bus[1].out[4] == 100);
    rumble(0, 50, 60);
    assert(bus[0].writes == w0 + 1 && bus[1].writes == w1 + 1);
    rumble(99, 1, 1);

    // Unplugging one leaves the other working and still reported as connected
    bus[0].plugged = false; run(200000);
    assert(!pads[0].active && pads[1].active && usb_active_count() == 1 && !bus[0].open);
    assert(strstr(status, "connected = 1") && strstr(status, "player_slot = 2"));
    press_x360(1, 0x40); run(20000);
    assert(pads[1].data.buttons == DS4_BUTTON_SQUARE);
    plug(0, XINPUT, 9, 0x3537, 0x1098); run(9000000);
    assert(pad_count() == 2 && pads[0].key == 0);

    // Quick replug between two scans: the bus looks the same, the controller still comes back
    bus[0].plugged = false; run(100000);
    plug(0, XINPUT, 10, 0x3537, 0x1098); run(9000000);
    assert(pad_count() == 2 && usb_active_count() == 2);

    // A keyboard is never claimed, and steady state does not rescan devices
    plug(2, KEYBOARD, 7, 0x046D, 0xC31C); run(25000000);
    assert(usb_active_count() == 2 && !bus[2].open && s_scan_passes_left == 0);

    // Two-player encoder (#144): player 1 joins at once, player 2 on the first button
    plug(3, ARCADE, 8, 0x16C0, 0x05E1); run(10000000);
    assert(usb_active_count() == 3 && pad_count() == 3 && pads[2].key == 4);
    arcade_report(3, 2, 0, 0); run(30000);
    assert(pad_count() == 3);
    arcade_report(3, 2, 0, 1); run(30000);
    assert(pad_count() == 4 && pads[3].key == 5);
    arcade_report(3, 1, 1, 0); run(30000);           // player 1 right
    uint32_t p2 = pads[3].data.buttons;
    assert(p2 != 0 && pads[2].data.buttons == 0 && pads[2].data.leftStick.x == 255 && pads[3].data.leftStick.x == 128);
    arcade_report(3, 2, 2, 0); run(30000);           // player 2 left: hardware sends -2, not -1
    assert(pads[3].data.leftStick.x == 0 && pads[2].data.leftStick.x == 255 && pads[3].data.buttons == 0);
    bus[3].plugged = false; run(300000);
    assert(pad_count() == 2);

    // Limited to one controller by multi_usb = 0
    bus[0].plugged = bus[1].plugged = false; run(300000);
    assert(usb_active_count() == 0 && pad_count() == 0 && strstr(status, "connected = 0"));
    g_daemon_config.multi_usb = 0;
    plug(0, XINPUT, 11, 0x3537, 0x1098); plug(1, XINPUT, 12, 0x3537, 0x1098); run(20000000);
    assert(usb_active_count() == 1 && pad_count() == 1);

    // Flydigi Vader 5S (#143): full start sequence, repeated while silent and on announce, never twice at once
    bus[0].plugged = bus[1].plugged = false; run(300000);
    plug(4, GIP, 13, 0x37D7, 0x2801); run(2000000);
    assert(usb_active_count() == 1 && gip_n >= 4 && !memcmp(gip, "\x01\x0A\x06\x05", 4));
    run(20000000); assert(gip_n == 4 * 6);
    memset(bus[4].report, 0, 20); bus[4].report[0] = 0x02; bus[4].report[1] = 0x20; bus[4].len = 20;
    run(50000); assert(gip_n == 4 * 7);
    bus[4].len = 20; run(50000); assert(gip_n == 4 * 7);
    memset(bus[4].report, 0, 20); bus[4].report[0] = 0x20; bus[4].report[3] = 14; bus[4].report[4] = 0x10; bus[4].len = 20;
    run(50000); assert(pads[0].active && pads[0].data.buttons == DS4_BUTTON_CROSS);
    bus[4].plugged = false; run(100000);
    // Any other GIP controller still gets Power On only
    gip_n = 0; plug(4, GIP, 14, 0x045E, 0x0B12); run(2000000);
    assert(usb_active_count() == 1 && gip[0] == 0x05 && !memchr(gip, 0x06, gip_n));
    bus[4].plugged = false; run(100000);

    // Rest mode: the first transfer after suspend fails and everything is released
    bus[0].plugged = bus[1].plugged = false; run(50000);
    assert(usb_active_count() == 0);
    usb_driver_shutdown();
    puts("multi_usb: OK");
    return 0;
}
