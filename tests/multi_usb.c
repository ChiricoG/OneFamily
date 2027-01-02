// Linux host regression test for several USB controllers at once (Issues #137, #144).
// Simulates the USB bus and the virtual pads; runs the real driver, detection, HID parser and link with the app.
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include "../daemon/src/usb_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 10000000;

enum { XINPUT, ARCADE, KEYBOARD, GIP, RECEIVER, XI2KBD, SECONDHID, KBDMEDIA, SMALLMPS, MOUSEAXES, DS4_AUDIO, DS4_HID };
typedef struct { bool plugged; int kind; uint8_t address; uint16_t vid, pid; uint8_t report[64]; int len; struct { uint8_t d[64]; int n; } next[3]; int queued; bool open; int writes; uint8_t out[8]; } Fake;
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

static int logs, notes;
void daemon_log(int level, const char *fmt, ...) {
    logs++;
    if (!getenv("VERBOSE")) return;
    va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); puts("");
}
void daemon_notify(const char *fmt, ...) { notes++; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_usleep(uint32_t us) { now += us; return 0; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
// Files shared with the Companion App, only in /data
static char status[4096], learn[32], learned[32];
static int status_writes;
static struct { const char *name; char text[128]; } profiles[2] = {{"054C_0CE6.ini"}, {"054C_0DF2.ini"}};
static char *file(int fd) { return fd >= 20 ? profiles[fd - 20].text : fd == 7 ? status : fd == 8 ? learned : learn; }
int daemon_sys_open(const char *path, int flags, int mode) {
    if (strncmp(path, "/data/", 6)) return -1;
    for (int i = 0; i < 2; i++) if (strstr(path, profiles[i].name)) return profiles[i].text[0] ? 20 + i : -1;
    return strstr(path, ".status") ? 7 : strstr(path, ".learned") ? 8 : strstr(path, ".learn") && learn[0] ? 9 : -1;
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { size_t l = strlen(file(fd)); assert(l < n); memcpy(b, file(fd), l); return (int)l; }
int daemon_sys_write(int fd, const void *b, size_t n) { memcpy(file(fd), b, n); file(fd)[n] = 0; status_writes += fd == 7; return (int)n; }
int daemon_sys_unlink(const char *path) { if (strstr(path, ".learn")) learn[0] = 0; return 0; }
int daemon_sys_load_prx(const char *n, int *h) { return -1; }
int daemon_sys_dlsym(int h, const char *s, void **o) { return -1; }
uint64_t sceKernelGetProcessTime(void) { return now; }

void vpad_set_rumble_callback(vpad_rumble_cb_t cb) { rumble = cb; }
int vpad_get_assigned_slot_num(int slot) { return slot + 1; }
const char *vpad_get_slot_user(int slot) { return "User"; }
int32_t vpad_get_slot_user_id(int slot) { return 0x10000001 + slot; }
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

static struct libusb_endpoint_descriptor eps[5][2] = {
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 4},
     {.bEndpointAddress = 0x02, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 8}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 64, .bInterval = 4},
     {.bEndpointAddress = 0x01, .bmAttributes = 3, .wMaxPacketSize = 64, .bInterval = 4}},
    {{.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 1},
     {.bEndpointAddress = 0x01, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 8}},
};
static struct libusb_interface_descriptor alts[5] = {
    {.bNumEndpoints = 2, .bInterfaceClass = 0xFF, .bInterfaceSubClass = 0x5D, .bInterfaceProtocol = 1, .endpoint = eps[0]},
    {.bNumEndpoints = 1, .bInterfaceClass = 3, .endpoint = eps[1]},
    {.bNumEndpoints = 1, .bInterfaceClass = 3, .bInterfaceSubClass = 1, .bInterfaceProtocol = 1, .endpoint = eps[2]},
    {.bNumEndpoints = 2, .bInterfaceClass = 0xFF, .bInterfaceSubClass = 0x47, .bInterfaceProtocol = 0xD0, .endpoint = eps[3]},
    {.bNumEndpoints = 2, .bInterfaceClass = 0xFF, .bInterfaceSubClass = 0x5D, .bInterfaceProtocol = 0x81, .endpoint = eps[4]},
};
static struct libusb_interface ifaces[5] = {{&alts[0], 1}, {&alts[1], 1}, {&alts[2], 1}, {&alts[3], 1}, {&alts[4], 1}};
static struct libusb_config_descriptor cfgs[5] = {
    {.bNumInterfaces = 1, .interface = &ifaces[0]}, {.bNumInterfaces = 1, .interface = &ifaces[1]},
    {.bNumInterfaces = 1, .interface = &ifaces[2]}, {.bNumInterfaces = 1, .interface = &ifaces[3]},
    {.bNumInterfaces = 1, .interface = &ifaces[4]}};

// Devices with several interfaces: XInput + two keyboards, media keys + gamepad, keyboard + media keys,
// a gamepad whose reports take two packets, keyboard + media keys + mouse axes
static struct libusb_endpoint_descriptor xe[4] = {
    {.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 32, .bInterval = 4}, {.bEndpointAddress = 0x82, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10},
    {.bEndpointAddress = 0x83, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10}, {.bEndpointAddress = 0x81, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 10}};
static struct libusb_interface_descriptor xa[] = {
    {.bInterfaceNumber = 0, .bNumEndpoints = 1, .bInterfaceClass = 0xFF, .bInterfaceSubClass = 0x5D, .bInterfaceProtocol = 1, .endpoint = &xe[0]},
    {.bInterfaceNumber = 1, .bNumEndpoints = 1, .bInterfaceClass = 3, .bInterfaceSubClass = 1, .bInterfaceProtocol = 1, .endpoint = &xe[1]},
    {.bInterfaceNumber = 2, .bNumEndpoints = 1, .bInterfaceClass = 3, .bInterfaceSubClass = 1, .bInterfaceProtocol = 1, .endpoint = &xe[2]},
    {.bInterfaceNumber = 0, .bNumEndpoints = 1, .bInterfaceClass = 3, .endpoint = &xe[3]},
    {.bInterfaceNumber = 1, .bNumEndpoints = 1, .bInterfaceClass = 3, .endpoint = &xe[1]},
    {.bInterfaceNumber = 0, .bNumEndpoints = 1, .bInterfaceClass = 3, .bInterfaceSubClass = 1, .bInterfaceProtocol = 1, .endpoint = &xe[3]},
    {.bInterfaceNumber = 2, .bNumEndpoints = 1, .bInterfaceClass = 3, .endpoint = &xe[2]}};
// DualShock 4: with the audio interfaces of the original, and a copy without them
static struct libusb_endpoint_descriptor de[2] = {{.bEndpointAddress = 0x84, .bmAttributes = 3, .wMaxPacketSize = 64, .bInterval = 5}, {.bEndpointAddress = 0x03, .bmAttributes = 3, .wMaxPacketSize = 64, .bInterval = 5}};
static struct libusb_interface_descriptor da[] = {{.bInterfaceNumber = 0, .bInterfaceClass = 1, .bInterfaceSubClass = 1}, {.bInterfaceNumber = 1, .bInterfaceClass = 1, .bInterfaceSubClass = 2},
    {.bInterfaceNumber = 2, .bInterfaceClass = 1, .bInterfaceSubClass = 2}, {.bInterfaceNumber = 3, .bNumEndpoints = 2, .bInterfaceClass = 3, .endpoint = de}, {.bInterfaceNumber = 0, .bNumEndpoints = 2, .bInterfaceClass = 3, .endpoint = de}};
static struct libusb_interface d1[] = {{&da[0], 1}, {&da[1], 1}, {&da[2], 1}, {&da[3], 1}}, d2[] = {{&da[4], 1}};
static struct libusb_interface x1[] = {{&xa[0], 1}, {&xa[1], 1}, {&xa[2], 1}}, x2[] = {{&xa[3], 1}, {&xa[4], 1}}, x3[] = {{&xa[5], 1}, {&xa[4], 1}},
    x4[] = {{&xa[3], 1}}, x5[] = {{&xa[5], 1}, {&xa[4], 1}, {&xa[6], 1}};
static struct libusb_config_descriptor xc[] = {{.bNumInterfaces = 3, .interface = x1}, {.bNumInterfaces = 2, .interface = x2},
    {.bNumInterfaces = 2, .interface = x3}, {.bNumInterfaces = 1, .interface = x4}, {.bNumInterfaces = 3, .interface = x5},
    {.bNumInterfaces = 4, .interface = d1}, {.bNumInterfaces = 1, .interface = d2}};
static const uint8_t media[] = { 0x05,0x0C, 0x09,0x01, 0xA1,0x01, 0x15,0x00, 0x25,0x01, 0x09,0xE9, 0x09,0xEA, 0x75,0x01, 0x95,0x02, 0x81,0x02, 0x75,0x06, 0x95,0x01, 0x81,0x01, 0xC0 };
// Four axes, four reserved bytes, 12 buttons: 10 bytes
static const uint8_t ten[] = { 0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x04, 0x09,0x30, 0x09,0x31, 0x09,0x32, 0x09,0x35, 0x81,0x02, 0x95,0x04, 0x81,0x01,
    0x05,0x09, 0x19,0x01, 0x29,0x0C, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x0C, 0x81,0x02, 0x95,0x04, 0x81,0x01, 0xC0 };
static const uint8_t mouse[] = { 0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02, 0xC0 };
static int taken[8], detached[8], desc_fail;
static bool always_error;
static int32_t detach(libusb_device_handle *h, int32_t i) { detached[i]++; return 0; }
static ssize_t get_list(libusb_device ***out) {
    int n = 0; list_calls++;
    for (int i = 0; i < 6; i++) if (bus[i].plugged) listed[n++] = (libusb_device *)&bus[i];
    *out = listed; return n;
}
static void free_list(libusb_device **l) {}
static int32_t get_desc(libusb_device *d, struct libusb_device_descriptor *o) {
    Fake *f = (Fake *)d; memset(o, 0, sizeof *o); o->idVendor = f->vid; o->idProduct = f->pid; o->iManufacturer = f->kind == DS4_AUDIO || f->kind == DS4_HID; return 0;
}
static int32_t get_cfg(libusb_device *d, struct libusb_config_descriptor **o) { int k = ((Fake *)d)->kind; *o = k >= XI2KBD ? &xc[k - XI2KBD] : &cfgs[k]; return 0; }
static uint8_t get_bus(libusb_device *d) { return 1; }
static uint8_t get_addr(libusb_device *d) { return ((Fake *)d)->address; }
static int32_t dev_open(libusb_device *d, libusb_device_handle **h) {
    Fake *f = (Fake *)d; assert(f->plugged && !f->open); f->open = true; *h = (libusb_device_handle *)f; return 0;
}
static void dev_close(libusb_device_handle *h) { assert(((Fake *)h)->open); ((Fake *)h)->open = false; }
static int claimed, release_calls;
static bool refuse_claim, drop_after_claim;
static int32_t claim(libusb_device_handle *h, int32_t i) {
    if (refuse_claim) return -6;
    claimed++; taken[i]++; if (drop_after_claim) ((Fake *)h)->plugged = false; return 0;
}
static int32_t release(libusb_device_handle *h, int32_t i) { release_calls++; return 0; }
static bool bt_connected;
static AppLinkPad bt_pad;
int bt_driver_app_pads(AppLinkPad *p, int count, int max) { if (bt_pad.name) p[count++] = bt_pad; return count; }
#include "ble_search.h"
static BleSearchState ble;
int usb_pair_app_state(void) { return 1; }
void ble_search_app_state(BleSearchState *b) { *b = ble; }
void bt_driver_app_state(AppLinkBluetooth *b) { *b = (AppLinkBluetooth){ .fw_bcd = 0x0900, .extended = 1, .bluetooth = true, .search = 1, .more_setting = 5, .both = 1, .low_energy = true, .pairing_fix = 3, .audio = 5 }; }
bool bt_driver_is_connected(void) { return bt_connected; }
static int32_t connected(libusb_device_handle *h) { return ((Fake *)h)->plugged ? 0 : 1; }
static const char *maker;
static int32_t control(libusb_device_handle *h, uint8_t t, uint8_t r, uint16_t v, uint16_t i, unsigned char *d, uint16_t n, uint32_t to) {
    Fake *f = (Fake *)h;
    if (r == 6 && v == 0x0301 && maker) { // the name of the manufacturer
        int l = 2 + 2 * (int)strlen(maker); assert(n >= l); memset(d, 0, l); d[0] = l; d[1] = 3;
        for (int k = 0; maker[k]; k++) d[2 + 2 * k] = maker[k];
        return l;
    }
    if (r == 6 && v == 0x2200 && f->kind == ARCADE) {
        int half = sizeof arcade; assert(n >= 2 * half);
        memcpy(d, arcade, half); memcpy(d + half, arcade, half); d[half + 7] = 2; return 2 * half;
    }
    if (r == 6 && v == 0x2200 && f->kind >= SECONDHID) {
        if (desc_fail) { desc_fail--; return -7; }
        const uint8_t *s = ten; int l = sizeof ten;
        if (f->kind == KBDMEDIA || (f->kind == SECONDHID && i == 0) || (f->kind == MOUSEAXES && i == 1)) { s = media; l = sizeof media; }
        if (f->kind == MOUSEAXES && i == 2) { s = mouse; l = sizeof mouse; }
        memcpy(d, s, l); return l;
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
    if (always_error) { now += 500; return (int32_t)0x802400FF; }
    if (f->kind == SMALLMPS && f->len > n) { memcpy(d, f->report, n); *done = n; f->len -= n; memmove(f->report, f->report + n, f->len); return 0; }
    if (!f->len) { now += to * 1000; return (int32_t)0x80240007; }
    memcpy(d, f->report, f->len); *done = f->len; f->len = 0; now += f->queued ? 100 : 500;
    if (f->queued) { memcpy(f->report, f->next[0].d, 64); f->len = f->next[0].n; memmove(f->next, f->next + 1, 2 * sizeof f->next[0]); f->queued--; }
    return 0;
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
static void queue(int i, const uint8_t *d, int n) {
    if (!bus[i].len) { memset(bus[i].report, 0, 64); memcpy(bus[i].report, d, n); bus[i].len = n; return; }
    memset(bus[i].next[bus[i].queued].d, 0, 64); memcpy(bus[i].next[bus[i].queued].d, d, n); bus[i].next[bus[i].queued++].n = n;
}
// What main.c does
static const char *get_status(void) { app_link_write_status(); assert(strstr(status, "\nend = 1\n")); return status; }
static int listed_pads(void) { int n = 0; for (const char *p = get_status(); (p = strstr(p, "[pad]")); p++) n++; return n; }
static void ask(const char *request) { strcpy(learn, request); learned[0] = 0; app_link_poll_learn(now); assert(!learn[0]); }
static void again(void) { run(300000); memset(taken, 0, sizeof taken); memset(detached, 0, sizeof detached); claimed = logs = notes = adds = 0; }
static int pad_count(void) { int n = 0; for (int i = 0; i < VPAD_MAX_SLOTS; i++) n += pads[i].active; return n; }

// Share button of the Xbox Series controllers: where it is, a short press, its rule, and that the PS4 never sees the bit
static int share_at(int len, uint16_t vid, uint16_t pid) {
    uint8_t r[64] = { 0x20, 0, 1, (uint8_t)(len - 4) };
    int found = 0;
    for (int i = 4; i < len; i++) { r[i] = 1; if (xboxone_share_pressed(r, len, vid, pid)) { assert(!found); found = i; } r[i] = 0; }
    return found;
}
static void test_xbox_share(int i, int slot) {
    // SDL_hidapi_xboxone.c counts without the four bytes of the header: 14, 14, 18 for Microsoft, 28 and 42 for two others
    assert(share_at(36, 0x045E, 0x0B12) == 18 && share_at(44, 0x045E, 0x0B12) == 18 && share_at(48, 0x045E, 0x0B12) == 22);
    assert(share_at(50, 0x0E6F, 0x02D6) == 32 && share_at(64, 0x044F, 0xD012) == 46 && share_at(36, 0x2DC8, 0x200F) == 18);
    assert(!share_at(18, 0x045E, 0x0B12) && !share_at(36, 0x045E, 0x02EA) && !share_at(36, 0x045E, 0x0B00));
    uint8_t padded[64] = { 0x20, 0, 1, 44 }; padded[22] = 1; assert(xboxone_share_pressed(padded, 64, 0x045E, 0x0B12));

    uint8_t up[48] = { 0x20, 0, 1, 44 }, down[48] = { 0x20, 0, 2, 44 }, a[48] = { 0x20, 0, 3, 44 };
    down[22] = 1; a[4] = 0x10;
    assert(strstr(get_status(), "extras = xbox_share\n"));
    queue(i, down, 48); run(20000); assert(pads[slot].data.buttons == 0);            // no rule: nothing
    queue(i, up, 48); run(20000);
    char request[16]; snprintf(request, sizeof request, "31 %d\n", slot + 1); ask(request);
    queue(i, down, 48); run(20000); assert(!strcmp(learned, "31 18\n"));
    queue(i, up, 48); run(50000); app_link_poll_learn(now);

    usb_select(0); s_remap_rules[0] = (ButtonRemapRule){ DS4_EXTRA_XBOX_SHARE, DS4_BUTTON_L2 }; s_remap_rule_count = 1;
    queue(i, down, 48); run(20000); assert(pads[slot].data.buttons == DS4_BUTTON_L2 && pads[slot].data.analogButtons.l2 == 255);
    queue(i, a, 48); run(20000); assert(pads[slot].data.buttons == DS4_BUTTON_CROSS && pads[slot].data.analogButtons.l2 == 0);
    // Pressed and released between two reads: still seen, then released
    queue(i, up, 48); run(20000); queue(i, down, 48); queue(i, up, 48);
    bool seen = false; for (int k = 0; k < 40; k++) { run(1000); seen |= pads[slot].data.buttons == DS4_BUTTON_L2; }
    assert(seen && pads[slot].data.buttons == 0);
    usb_select(0); s_remap_rule_count = 0;
}

// Mute, back and Fn buttons over Bluetooth, and which file is used
static uint32_t bt_becomes(uint16_t pid, uint32_t buttons) {
    OrbisPadData d; memset(&d, 0, sizeof d); d.buttons = buttons; usb_driver_apply_bt_remap(&d, 0x054C, pid); return d.buttons;
}
static void test_dualsense_extras(void) {
    assert(dualsense_extra_buttons(0xF7, 0x0CE6) == DS4_EXTRA_MUTE && dualsense_extra_buttons(0x03, 0x0DF2) == 0);
    assert(dualsense_extra_buttons(0x10, 0x0DF2) == DS4_EXTRA_FN_LEFT && dualsense_extra_buttons(0x20, 0x0DF2) == DS4_EXTRA_FN_RIGHT);
    assert(dualsense_extra_buttons(0x40, 0x0DF2) == DS4_EXTRA_BACK_LEFT && dualsense_extra_buttons(0x84, 0x0DF2) == (DS4_EXTRA_BACK_RIGHT | DS4_EXTRA_MUTE));
    assert(!(DS4_EXTRA_MASK & (0xFFFF | DS4_BUTTON_PS | DS4_BUTTON_TOUCHPAD)));

    usb_driver_load_remap_for_bt();
    assert(bt_becomes(0x0DF2, DS4_EXTRA_MASK | DS4_BUTTON_R1) == DS4_BUTTON_R1);     // no file: nothing
    g_daemon_config.dualsense_mute_action = 1;
    assert(bt_becomes(0x0CE6, DS4_EXTRA_MUTE) == DS4_BUTTON_TOUCHPAD && bt_becomes(0x0CE6, 0) == 0);
    strcpy(profiles[0].text, "mute = none\ncircle = r1\n"); usb_driver_load_remap_for_bt();
    assert(bt_becomes(0x0CE6, DS4_EXTRA_MUTE) == 0);                                 // the rule wins over the old setting
    assert(bt_becomes(0x0DF2, DS4_BUTTON_CIRCLE) == DS4_BUTTON_R1 && bt_becomes(0, DS4_BUTTON_CIRCLE) == DS4_BUTTON_R1); // the Edge has no file yet
    strcpy(profiles[1].text, "back_left = cross\nBACK_RIGHT = left\nfn_left = mute\nmute = options\n"); usb_driver_load_remap_for_bt();
    assert(bt_becomes(0x0DF2, DS4_EXTRA_BACK_LEFT | DS4_BUTTON_CIRCLE) == (DS4_BUTTON_CROSS | DS4_BUTTON_CIRCLE));
    assert(bt_becomes(0x0DF2, DS4_EXTRA_BACK_RIGHT) == DS4_BUTTON_DPAD_LEFT && bt_becomes(0x0DF2, DS4_EXTRA_FN_LEFT) == 0); // "mute" is not a target
    assert(bt_becomes(0x0DF2, DS4_EXTRA_MUTE) == DS4_BUTTON_OPTIONS && bt_becomes(0x0CE6, DS4_EXTRA_MUTE) == 0);
    strcpy(profiles[1].text, "# nothing changed\n"); usb_driver_load_remap_for_bt();
    assert(bt_becomes(0x0DF2, DS4_BUTTON_CIRCLE) == DS4_BUTTON_CIRCLE);
    profiles[0].text[0] = 0; strcpy(profiles[1].text, "circle = l1\n"); usb_driver_load_remap_for_bt();
    assert(bt_becomes(0, DS4_BUTTON_CIRCLE) == DS4_BUTTON_L1 && bt_becomes(0x0CE6, DS4_BUTTON_CIRCLE) == DS4_BUTTON_CIRCLE);
    profiles[1].text[0] = 0; usb_driver_load_remap_for_bt(); g_daemon_config.dualsense_mute_action = 0;
}

// A DualShock 4 on the cable belongs to the PS4, whatever Sony name it has and also when the name cannot be read (#87, #157)
static void test_ds4_charging(void) {
    static const char *names[] = { NULL, "Sony Interactive Entertainment", "Sony Computer Entertainment" };
    for (int pid = 0; pid < 2; pid++) for (int k = 0; k < 3; k++) {
        again(); maker = names[k];
        plug(5, DS4_AUDIO, 30, 0x054C, pid ? 0x09CC : 0x05C4); run(3000000);
        maker = names[1]; run(40000000);                  // the first try to read the name can fail
        assert(!usb_active_count() && !claimed && !notes && !bus[5].open);
        bus[5].plugged = false; run(300000);
    }
    for (int k = 0; k < 3; k++) {                         // copies: no audio, or another name
        again(); maker = k < 2 ? names[k] : "Brook";
        plug(5, k < 2 ? DS4_HID : DS4_AUDIO, 31, 0x054C, 0x05C4); run(4000000);
        assert(usb_active_count() == 1 && g_usb_state.type == CONTROLLER_DS4);
        bus[5].plugged = false; run(300000);
    }
    maker = NULL;
}

int main(void) {
    test_dualsense_extras();
    setvbuf(stdout, NULL, _IONBF, 0);
    p_sceUsbdGetDeviceList = get_list; p_sceUsbdFreeDeviceList = free_list; p_sceUsbdGetDeviceDescriptor = get_desc;
    p_sceUsbdGetActiveConfigDescriptor = get_cfg; p_sceUsbdOpen = dev_open; p_sceUsbdClose = dev_close;
    p_sceUsbdClaimInterface = claim; p_sceUsbdDetachKernelDriver = detach; p_sceUsbdReleaseInterface = release; p_sceUsbdCheckConnected = connected; p_sceUsbdControlTransfer = control;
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

    // Find controller: only the one of that virtual pad
    w0 = bus[0].writes; w1 = bus[1].writes;
    usb_driver_send_rumble_slot(1, 255, 255); assert(bus[0].writes == w0 && bus[1].writes == w1 + 1);
    usb_driver_send_rumble_slot(3, 255, 255); usb_driver_send_rumble_slot(-1, 255, 255); assert(bus[0].writes == w0 && bus[1].writes == w1 + 1);

    // The list for the Companion App has every controller, in the order of the virtual pads. Unchanged = not written again
    assert(listed_pads() == 2 && strstr(status, "fw_bcd = 0x0900\nextended_state = 1\nbluetooth_ready = 1\nbluetooth_search = 1\nmore_bluetooth = 0\nmore_setting = 5\nbluetooth_both = 1\nlow_energy = 1\ndualsense_edge = 0\npairing_fix = 3\naudio_state = 5\n"));
    bt_pad = (AppLinkPad){ .slot = 0, .type = "dualsense", .name = "DualSense", .bluetooth = true, .battery = 40 };
    assert(listed_pads() == 3); bt_pad.slot = -1; assert(listed_pads() == 3);
    assert(strstr(strstr(status, "type = xbox360"), "slot = 0\nplayer = 0\nuser_id = 0x00000000\nuser = \ntype = dualsense"));   // not used yet: last
    ble = (BleSearchState){ .state = BLE_SEARCHING, .id = 4, .seconds = 12, .others = 3, .count = 2, .slot = -1, .pads = { { "Xbox Wireless Controller", 3, 7, true }, { "", 0, 9, false } } };
    assert(strstr(get_status(), "\nble_state = 1\nble_id = 4\nble_seconds = 12\nble_others = 3\nble_stopped = 0\nble_pad = 3 Xbox Wireless Controller\nble_pick = 7\nble_pad = 0 \nble_pick = 0\n") && !strstr(status, "ble_link"));
    ble.link = BLE_LINK_CONNECT; ble.link_error = BLE_ERROR_MODEL; assert(strstr(get_status(), "ble_pick = 0\nble_link = 1\nble_link_error = 5\nble_unsaved = 0\nble_player = 0\n"));
    int writes = status_writes; get_status(); assert(status_writes == writes); bt_pad.battery = 39; get_status(); assert(status_writes == writes + 1);
    bt_pad = (AppLinkPad){0};

    // Press the button you want: only on the chosen controller, not the button that was already down
    press_x360(1, 0x10); run(20000); press_x360(0, 0); run(20000);
    ask("5 2\n"); assert(app_link_is_muted(1) && !app_link_is_muted(0));
    press_x360(0, 0x20); run(20000); press_x360(1, 0x10); run(20000); assert(!learned[0]);
    press_x360(1, 0x30); run(20000); assert(!strcmp(learned, "5 14\n") && app_link_is_muted(1));                  // B = Circle = bit 13
    press_x360(1, 0x20); run(20000); app_link_poll_learn(now); assert(app_link_is_muted(1));                      // until it is released
    press_x360(1, 0); run(20000); assert(!app_link_is_muted(1));
    ask("6 2\n"); now += 6100000; app_link_poll_learn(now); assert(!app_link_is_muted(1) && !learned[0]);          // no answer
    ask("7 2\n"); assert(app_link_is_muted(1)); ask("7 0\n"); assert(!app_link_is_muted(1));                       // cancelled
    ask("8 4\n"); assert(!app_link_is_muted(3)); ask("nonsense\n"); ask("9 99\n");                               // nobody there
    ask("10 2\n"); press_x360(1, 0x40); run(20000); now += 3100000; app_link_poll_learn(now); assert(!app_link_is_muted(1)); // stuck button
    press_x360(0, 0); press_x360(1, 0); run(20000);

    // Unplugging one leaves the other working and still reported as connected
    bus[0].plugged = false; run(200000);
    assert(!pads[0].active && pads[1].active && usb_active_count() == 1 && !bus[0].open);
    assert(listed_pads() == 1 && strstr(status, "slot = 2\nplayer = 2\n"));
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
    assert(listed_pads() == 4 && strstr(status, "type = generic_hid") && strstr(status, "nbuttons = 12\nbuiltin = "));
    ask("11 4\n"); arcade_report(3, 1, 0, 0x20); run(30000); assert(!learned[0]);   // player 1 of the same encoder
    arcade_report(3, 2, 0, 0x10); run(30000); assert(!strcmp(learned, "11 5\n"));   // button 5, whatever it is mapped to
    arcade_report(3, 2, 0, 0); run(30000); assert(!app_link_is_muted(3));
    bus[3].plugged = false; run(300000);
    assert(pad_count() == 2);

    // Limited to one controller by multi_usb = 0
    bus[0].plugged = bus[1].plugged = false; run(300000);
    assert(usb_active_count() == 0 && pad_count() == 0 && listed_pads() == 0);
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
    test_xbox_share(4, 0);
    bus[4].plugged = false; run(100000);

    // Xbox One: a tap that starts and ends inside one burst is sent once, then released without another report
    plug(4, GIP, 15, 0x045E, 0x0B12); run(4000000);
    uint8_t x1_idle[18] = { 0x20, 0, 0, 14 }, x1_a[18] = { 0x20, 0, 0, 14, 0x10 };
    queue(4, x1_a, 18); queue(4, x1_idle, 18);
    usb_driver_poll_step(); assert(pads[0].data.buttons == DS4_BUTTON_CROSS);
    run(30000); assert(pads[0].data.buttons == 0);
    // Guide keeps the other held buttons and follows the remap rules
    queue(4, x1_a, 18); run(30000);
    s_devices[0].remap_rules[0] = (ButtonRemapRule){ DS4_BUTTON_PS, DS4_BUTTON_TOUCHPAD }; s_devices[0].remap_rule_count = 1;
    queue(4, (uint8_t[]){ 0x07, 0x20, 1, 2, 1, 0x5B }, 6); run(30000);
    assert(pads[0].data.buttons == (DS4_BUTTON_CROSS | DS4_BUTTON_TOUCHPAD));
    queue(4, (uint8_t[]){ 0x07, 0x20, 2, 2, 0, 0x5B }, 6); run(30000);
    assert(pads[0].data.buttons == DS4_BUTTON_CROSS);
    bus[4].plugged = false; run(100000);

    // Xbox 360 receiver: switching the pad off releases everything, also when both packets arrive together
    uint8_t wl[24] = { 0x00, 0x01, 0x00, 0xF0, 0x00, 0x13, 0x00, 0x10 };
    plug(5, RECEIVER, 16, 0x045E, 0x0719); run(4000000);
    assert(pad_count() == 1 && s_devices[0].usb.is_wireless);
    for (int together = 0; together < 2; together++) {
        queue(5, (uint8_t[]){ 0x08, 0x80 }, 2); run(30000);
        queue(5, wl, 24);
        if (!together) { run(30000); assert(pads[0].data.buttons == DS4_BUTTON_CROSS); }
        queue(5, (uint8_t[]){ 0x08, 0x00 }, 2); run(30000);
        assert(pads[0].data.buttons == 0 && pads[0].data.leftStick.x == 128 && pads[0].data.connected);
    }
    queue(5, wl, 24); run(30000); assert(pads[0].data.buttons == DS4_BUTTON_CROSS);  // comes back

    // With a Bluetooth controller in use an idle USB one must not hold up the loop
    max_timeout = 0; run(100000); assert(max_timeout == 8);
    bt_connected = true; max_timeout = 0; run(100000); assert(max_timeout == 3); bt_connected = false;
    bus[5].plugged = false; run(100000);

    // A controller that disappears during start, or cannot be claimed, leaves nothing behind
    release_calls = 0; drop_after_claim = true; plug(0, XINPUT, 17, 0x3537, 0x1098); run(6000000); drop_after_claim = false;
    assert(release_calls == 1 && !bus[0].open && usb_active_count() == 0 && s_devices[0].claimed_interface == -1);
    assert(listed_pads() == 0);
    refuse_claim = true; plug(0, XINPUT, 18, 0x3537, 0x1098); run(6000000);
    assert(!bus[0].open && usb_active_count() == 0); refuse_claim = false;
    bus[0].plugged = false; run(100000);

    // A controller that only returns errors is left alone for 15 s, not taken again at once
    again(); always_error = true; plug(0, XINPUT, 19, 0x3537, 0x1098); run(60000000);
    assert(claimed >= 3 && claimed <= 4 && notes <= 8); always_error = false; run(16000000); assert(usb_active_count() == 1);
    // So is one that cannot be claimed, after a few attempts and without filling the log
    bus[0].plugged = false; again(); refuse_claim = true; plug(0, XI2KBD, 20, 0x3537, 0x1098); run(10000000); logs = 0; run(60000000);
    assert(logs <= 5 && !detached[1] && !detached[2]); refuse_claim = false; run(16000000);
    // All its keyboard interfaces are taken from the PS4, and given back
    assert(usb_active_count() == 1 && taken[0] == 1 && taken[1] == 1 && taken[2] == 1);
    release_calls = 0; bus[0].plugged = false; run(100000); assert(release_calls == 3);

    // The gamepad is the second HID interface: found, also while another controller is in use
    again(); plug(0, SECONDHID, 21, 0x1234, 0x5678); run(6000000);
    assert(usb_active_count() == 1 && s_devices[0].claimed_interface == 1 && !detached[0] && !taken[0]);
    bus[0].plugged = false; run(3000000); plug(1, XINPUT, 22, 0x3537, 0x1098); g_daemon_config.multi_usb = 1; run(12000000);
    plug(0, SECONDHID, 23, 0x1234, 0x5678); run(20000000); assert(usb_active_count() == 2);
    bus[0].plugged = bus[1].plugged = false; g_daemon_config.multi_usb = 0; run(3000000);
    // Keyboards keep their media keys, and are not taken for their mouse axes. Then nothing more is logged
    for (int kind = KBDMEDIA; kind <= MOUSEAXES; kind += MOUSEAXES - KBDMEDIA) {
        again(); plug(0, kind, 24, 0x1234, 0x9999); run(12000000);
        assert(!usb_active_count() && !claimed && !detached[0] && !detached[1] && !detached[2]);
        logs = 0; run(30000000); assert(!logs); bus[0].plugged = false; run(3000000);
    }
    plug(0, KEYBOARD, 25, 0x046D, 0xC31C); run(12000000); logs = 0; run(30000000); assert(!logs); bus[0].plugged = false; run(3000000);
    // No answer at first (three requests per attempt): tried again. One that never answers is left alone
    again(); desc_fail = 5; plug(0, SMALLMPS, 26, 0x1234, 0x5679); run(9000000); assert(usb_active_count() == 1);
    // Its reports are longer than one packet: the second one has the buttons
    memset(bus[0].report, 128, 4); memset(bus[0].report + 4, 0, 6); bus[0].report[8] = 2; bus[0].len = 10; run(50000);
    assert(pads[0].data.buttons == DS4_BUTTON_CROSS && !bus[0].len);

    // Push the stick: the axis that leaves the middle, not a trigger, not the one already found
    #define AXES(a, b, c, d) do { uint8_t r[10] = { a, b, c, d }; queue(0, r, 10); run(30000); } while (0)
    assert(strstr(get_status(), "\naxes = x,y,z,rz\nroles = x,y,z,rz,none,none\ndefaults = square,"));
    AXES(128, 128, 128, 0); ask("40 1 axis 0\n"); assert(app_link_is_muted(0));                         // RZ rests at 0, like a trigger
    AXES(128, 128, 128, 255); AXES(128, 128, 128, 0); AXES(128, 128, 170, 0); assert(!learned[0]);      // not far enough
    AXES(128, 128, 60, 0); assert(!strcmp(learned, "40 -3\n") && app_link_is_muted(0));                // Z goes down
    AXES(128, 128, 60, 128); run(200000); ask("41 1 axis 3\n");                                        // still held
    AXES(128, 128, 0, 140); AXES(128, 128, 255, 160); assert(!learned[0]); AXES(128, 128, 200, 250);
    assert(!strcmp(learned, "41 6\n") && app_link_is_muted(0)); AXES(128, 128, 200, 130); assert(!app_link_is_muted(0));
    ask("42 1 axis 0\n"); AXES(128, 128, 210, 130); assert(!learned[0]);                               // held since before: first back to the middle
    AXES(128, 128, 130, 130); AXES(128, 128, 220, 130); assert(!learned[0]); AXES(128, 128, 130, 130); run(100000);
    AXES(200, 128, 240, 130); assert(!strcmp(learned, "42 3\n")); now += 3100000; app_link_poll_learn(now); assert(!app_link_is_muted(0));
    AXES(128, 128, 128, 128); ask("43 1 axis 0\n"); { uint8_t r[10] = { 128, 128, 128, 128, 0, 0, 0, 0, 2 }; queue(0, r, 10); run(30000); }
    assert(!learned[0] && app_link_is_muted(0)); now += 10000000; app_link_poll_learn(now); assert(app_link_is_muted(0)); // buttons do not count
    now += 1100000; app_link_poll_learn(now); assert(!app_link_is_muted(0));
    ask("44 1\n"); AXES(0, 128, 128, 128); assert(!learned[0]); { uint8_t r[10] = { 128, 128, 128, 128, 0, 0, 0, 0, 4 }; queue(0, r, 10); run(30000); }
    assert(!strcmp(learned, "44 3\n")); AXES(128, 128, 128, 128);
    bus[0].plugged = false; run(3000000); again(); desc_fail = 1000; plug(0, SMALLMPS, 27, 0x1234, 0x5679); run(60000000);
    assert(!usb_active_count() && claimed == 3); desc_fail = 0; bus[0].plugged = false; run(3000000);

    // L2/R2 remap: the analog value follows the rule
    ButtonRemapRule swap[] = { { DS4_BUTTON_L2, DS4_BUTTON_R2 }, { DS4_BUTTON_R2, DS4_BUTTON_L2 } };
    OrbisPadData d = {0}; d.buttons = DS4_BUTTON_L2; d.analogButtons.l2 = 200; d.analogButtons.r2 = 5;
    apply_remap_rules(swap, 2, &d);
    assert(d.buttons == DS4_BUTTON_R2 && d.analogButtons.r2 == 200 && d.analogButtons.l2 == 5);
    ButtonRemapRule off[] = { { DS4_BUTTON_L2, 0 }, { DS4_BUTTON_R2, DS4_BUTTON_CROSS }, { DS4_BUTTON_L1, DS4_BUTTON_L2 } };
    memset(&d, 0, sizeof d); d.buttons = DS4_BUTTON_L2 | DS4_BUTTON_R2; d.analogButtons.l2 = d.analogButtons.r2 = 255;
    apply_remap_rules(off, 3, &d);
    assert(d.buttons == DS4_BUTTON_CROSS && d.analogButtons.l2 == 0 && d.analogButtons.r2 == 0);
    memset(&d, 0, sizeof d); d.buttons = DS4_BUTTON_L1; apply_remap_rules(off, 3, &d);
    assert(d.buttons == DS4_BUTTON_L2 && d.analogButtons.l2 == 255);

    // Rest mode: the first transfer after suspend fails and everything is released
    bus[0].plugged = bus[1].plugged = false; run(50000);
    assert(usb_active_count() == 0);
    test_ds4_charging();
    usb_driver_shutdown();
    puts("multi_usb: OK");
    return 0;
}
