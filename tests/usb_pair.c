// Linux host test for the DualSense on the cable: when it is paired, when it is only turned on and when nothing is done.
// The USB bus, the controller and the registration in the kernel are simulated. The patch runs on a copy of the kernel
// bytes. It cannot tell whether a real controller answers.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/usb_pair.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
#define PAD  0x346F3F112233ULL
#define PAD2 0x346F3F445566ULL
#define PS4  0x409922AABBCCULL
#define PS5  0xF46412AABBCCULL
#define CODE_SIZE 0x600000
static struct { uint64_t address, owner; bool on_cable, ps_down, listed, radio_on, by_bt; } pads[2];
#define host       pads[0].owner
#define plugged    pads[0].on_cable
#define ps         pads[0].ps_down
#define listed_here pads[0].listed
#define radio      pads[0].radio_on
#define bt_up      pads[0].by_bt
static uint64_t now = 1000000;
static uint8_t image[CODE_SIZE];
static struct PairPlaces place;
static uint32_t fw = 0x1250, known_context;
static char files[3][64]; // pending, retry, blocked. Empty = not there
#define pending (files[0][0] != 0)
static bool configured, usb_busy, kbm_busy, stubborn, linked, off_fails, no_dualsense, read_only, silent_pad;
static int open_file;
static int longest_wait, reads, text_reads, opened, writes, registrations, turned_on, turned_off, handles, lists, kernel_rc;
static struct PairState kernel_state;
static char notes[4096], logs[1 << 16];

static void append(char *to, size_t size, const char *f, va_list a) { char t[512]; vsnprintf(t, sizeof t, f, a); assert(strlen(to) + strlen(t) + 2 < size); strcat(strcat(to, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void daemon_log(int l, const char *f, ...) { va_list a; va_start(a, f); append(logs, sizeof logs, f, a); va_end(a); }
void daemon_notify(const char *f, ...) { va_list a; va_start(a, f); append(notes, sizeof notes, f, a); va_end(a); }
uint64_t daemon_sys_time_us(void) { return now; }
static int file_of(const char *p) { const char *n[] = { "pending", "retry", "blocked" }; for (int i = 0; i < 3; i++) { char t[64]; snprintf(t, sizeof t, "/data/onefamily/usbpair.%s", n[i]); if (!strcmp(p, t)) return i; } assert(0); return 0; }
int daemon_sys_open(const char *p, int flags, int mode) { open_file = file_of(p); if (flags) return read_only ? -1 : 5; return files[open_file][0] ? 5 : -1; }
int daemon_sys_read(int fd, void *b, size_t n) { size_t l = strlen(files[open_file]); assert(l < n); memcpy(b, files[open_file], l); return (int)l; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { assert(n < 64); memset(files[open_file], 0, 64); memcpy(files[open_file], b, n); return (int)n; }
int daemon_sys_unlink(const char *p) { files[file_of(p)][0] = 0; return 0; }
uint32_t bt_driver_firmware(void) { return fw; }
bool bt_driver_is_supported(void) { return !no_dualsense; }
bool bt_driver_is_connected(void) { return pads[0].by_bt || pads[1].by_bt; }
bool bt_driver_address_connected(uint64_t a) { for (int i = 0; i < 2; i++) if (pads[i].by_bt && pads[i].address == a) return true; return false; }
bool kbm_in_use(void) { return kbm_busy; }
void bt_driver_kernel_places(uint32_t *c, uint32_t *l) { *c = known_context; *l = 0; }
uint32_t bt_driver_kernel_text(uint32_t o, uint8_t *d, uint32_t n) { assert(pending && n <= 4096); text_reads++; if (o >= CODE_SIZE) return 0; if (n > CODE_SIZE - o) n = CODE_SIZE - o; memcpy(d, image + o, n); return n; }
bool usb_driver_is_connected(void) { return usb_busy; }

static void put(uint8_t *r, uint64_t v) { for (int i = 0; i < 6; i++) r[i] = (uint8_t)(v >> (8 * i)); }
static uint64_t get(const uint8_t *r) { uint64_t v = 0; for (int i = 5; i >= 0; i--) v = v << 8 | r[i]; return v; }
static libusb_device *fake[2];
#define AT(h) pads[(uintptr_t)(h) - 8]
static ssize_t f_list(libusb_device ***l) { int n = 0; lists++; *l = fake; for (int i = 0; i < 2; i++) if (pads[i].on_cable) fake[n++] = (libusb_device *)(uintptr_t)(i + 1); return n; }
static void f_free(libusb_device **l) {}
static int32_t f_desc(libusb_device *d, struct libusb_device_descriptor *o) { memset(o, 0, sizeof *o); o->idVendor = 0x054C; o->idProduct = 0x0CE6; o->bcdDevice = 0x0100; return 0; }
static int32_t f_open(libusb_device *d, libusb_device_handle **h) { handles++; opened++; *h = (libusb_device_handle *)((uintptr_t)d + 7); return 0; }
static void f_close(libusb_device_handle *h) { handles--; }
static int32_t f_if(libusb_device_handle *h, int32_t i) { assert(i == 3); return 0; }
static int32_t f_int(libusb_device_handle *h, uint8_t ep, uint8_t *b, int32_t len, int32_t *n, uint32_t ms) {
    assert(ep == 0x84 && len == 64 && ms <= 10); reads++; if ((int)ms > longest_wait) longest_wait = (int)ms;
    if (!AT(h).on_cable || !configured) return -4;
    memset(b, 0, 64); b[0] = 1; b[10] = AT(h).ps_down; *n = 64; return 0;
}
static int32_t f_ctl(libusb_device_handle *h, uint8_t t, uint8_t r, uint16_t v, uint16_t i, unsigned char *b, uint16_t n, uint32_t ms) {
    assert(i == 3);
    if (!AT(h).on_cable || silent_pad) return -4;
    if (v == 0x309) { assert(t == 0xA1 && r == 1 && n == 20); memset(b, 0, 20); b[0] = 9; put(b + 1, AT(h).address); put(b + 10, AT(h).owner); return 20; }
    assert(t == 0x21 && r == 9);
    if (v == 0x30A) { assert(n == 27 && b[0] == 10 && b[7] == 0x5A && b[22] == 0x5A && !b[23]); if (!stubborn && !(linked && AT(h).radio_on)) AT(h).owner = get(b + 1); writes++; return 27; }
    assert(v == 0x308 && n == 48 && b[0] == 8 && !b[2] && !b[47]);
    if (b[1] == 2) { assert(AT(h).owner != PS4 && !AT(h).by_bt); turned_off++; if (off_fails) return -1; AT(h).radio_on = false; return 48; }
    assert(b[1] == 1 && AT(h).owner == PS4); // on while it belongs to another console would wake that one
    AT(h).radio_on = true; turned_on++; return 48;
}
static uint8_t f_bus(libusb_device *d) { return 1; }
static uint8_t f_addr(libusb_device *d) { return (uint8_t)(uintptr_t)d; }
void usb_driver_pair_api(UsbPairApi *a) { *a = (UsbPairApi){ f_list, f_free, f_desc, f_open, f_close, f_if, f_if, f_if, f_int, f_ctl, f_bus, f_addr }; }

long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n != SYS_KEXEC) return 0;
    if (a == (long)usb_patch_ring0) {
        struct UsbPatchRequest *r = (struct UsbPatchRequest *)b;
        if (r->action != PATCH_LOOK) assert(pending || r->action == PATCH_REMOVE);
        return usb_patch_run(image, r);
    }
    if (a == (long)read_pair_state_ring0) {
        struct PairState *s = (struct PairState *)b; uint64_t pad = s->pad;
        assert(!memcmp(&s->at, &place, sizeof place));
        *s = kernel_state; s->pad = pad; s->at = place;
        for (int i = 0; i < 2; i++) if (pads[i].address == pad && pads[i].listed) s->known = s->here = 1;
        return 0;
    }
    assert(a == (long)register_ring0);
    struct PairRegister *r = (struct PairRegister *)b;
    int who = get(r->pad) == PAD2;
    assert(pads[who].address == get(r->pad) && !memcmp(&r->at, &place, sizeof place) && files[0][strlen(files[0]) - 2] == GUARD_PRESS);
    assert(r->version == 0x0100 && !strcmp(r->name, "DualSense Wireless Controller"));
    registrations++; pads[who].listed = true; put(r->new_host, PS4); memset(r->key, 0x5A, 16); r->result = 1; return kernel_rc;
}

static void run(int ms) { for (int i = 0; i < ms; i += 4) { usb_pair_poll_step(); now += 4000; } }
static void press(void) { ps = true; run(80); ps = false; run(40); }
// The two places and what is around them: only what the search looks at
#define PUT(at, ...) memcpy(image + (at), (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))
static void put32(uint32_t at, uint32_t v) { memcpy(image + at, &v, 4); }
static void write_usb_block(uint32_t at) {
    memcpy(image + at, usb_patch_from, USB_PATCH_SIZE);
    PUT(at + USB_PATCH_SIZE, 0x66, 0x41, 0xC7, 0x84, 0x4C, 0xFE, 0x05, 0x00, 0x00, 0x41, 0x00);
    PUT(at + 0x90, 0x48, 0x8D, 0x7D, 0x90, 0xBE, 0x19, 0x00, 0x00, 0x00);
}
static void write_register(uint32_t at, uint32_t context, uint32_t mode) {
    uint32_t count = at + 0x2000;
    memcpy(image + at, register_code, sizeof register_code);
    put32(at + 20, at * 7); put32(at + 40, at * 5); // the two addresses that change
    PUT(at + 0x60, 0x41, 0x81, 0xF6, 0x4C, 0x05, 0x00, 0x00, 0x81, 0xF1, 0xCC, 0x09, 0x00, 0x00);
    PUT(at + 0x90, 0x4C, 0x8D, 0x35); put32(at + 0x93, context - (at + 0x97));
    PUT(at + 0xA0, 0x83, 0xB8, 0xC8, 0x0E, 0x02, 0x00, 0x00, 0xF6, 0x40, 0x08, 0x04, 0xF7, 0xC1, 0x00, 0x00, 0x01, 0x00, 0xF7, 0xC1, 0x00, 0x10, 0x00, 0x00);
    PUT(at + 0xC0, 0x81, 0x3D); put32(at + 0xC2, mode - (at + 0xCA)); put32(at + 0xC6, 0x80000);
    PUT(at + 0xE0, 0x48, 0x8B, 0x48, 0x10, 0xE8); put32(at + 0xE5, count - (at + 0xE9)); PUT(at + 0xE9, 0x83, 0xF8, 0x20, 0x7C);
    PUT(at + 0x100, 0x41, 0xC7, 0x45, 0x24, 0x00, 0x20, 0x00, 0x00, 0x48, 0x8B, 0x75, 0x10, 0x49, 0x8D, 0xBD, 0x80, 0x00, 0x00, 0x00, 0xBA, 0x78, 0x00, 0x00, 0x00);
    PUT(at + 0x120, 0x48, 0x8B, 0x7D, 0x18, 0x48, 0x8B, 0x7D, 0x20);
    PUT(count, 0x55, 0x48, 0x8D, 0x8F, 0xA8, 0x8D, 0x01, 0x00, 0x48, 0x81, 0xC7, 0xA8, 0x0E, 0x02, 0x00, 0x48, 0x81, 0xC1, 0x08, 0x04, 0x00, 0x00,
        0xBA, 0x0C, 0x01, 0x00, 0x00, 0xC4, 0xE2, 0x68, 0xF7, 0x71, 0x24);
}
static void kernel_at(uint32_t firmware, struct PairPlaces at) {
    if (place.usb) { memset(image + place.usb, 0, 0x200); memset(image + place.pairing, 0, 0x2100); }
    fw = firmware; place = at;
    write_usb_block(at.usb); write_register(at.pairing, at.context, at.mode);
}
static void fresh(uint64_t owner) {
    usb_pair_shutdown(); assert(!handles);
    memset(&s_pair, 0, sizeof s_pair); memset(&s_patch, 0, sizeof s_patch); memset(&s_find, 0, sizeof s_find);
    memset(pads, 0, sizeof pads); memset(files, 0, sizeof files);
    kernel_at(0x1250, (struct PairPlaces){ 0x4620F8, 0x5B2A10, 0x2612550, 0x261C4E8 }); known_context = 0;
    kernel_state = (struct PairState){ .ctx = 0xFFFF800000001000ULL, .local = PS4, .started = 1, .flags = 0x1000, .registered = 2 };
    g_daemon_config.dualsense_usb_pair = 1; pads[0].address = PAD; pads[1].address = PAD2; pads[0].owner = pads[1].owner = owner; configured = true;
    usb_busy = kbm_busy = stubborn = linked = off_fails = no_dualsense = read_only = silent_pad = false; radio = pads[1].radio_on = true;
    opened = writes = registrations = turned_on = turned_off = lists = reads = longest_wait = text_reads = kernel_rc = 0; notes[0] = logs[0] = 0;
}
static bool original(void) { return !memcmp(image + place.usb, usb_patch_from, USB_PATCH_SIZE); }
static bool patched(void) { return !memcmp(image + place.usb, usb_patch_to, USB_PATCH_SIZE); }

int main(void) {
    // From another console: nothing until PS, then one press pairs it and turns it on
    fresh(PS5); run(100); assert(patched() && pending);
    plugged = true; run(20000); assert(handles == 1 && !registrations && !writes && !turned_on && host == PS5 && strstr(notes, "press PS"));
    press(); assert(registrations == 1 && writes == 1 && turned_on == 1 && host == PS4 && !handles);
    bt_up = true; run(20000); assert(registrations == 1 && turned_on == 1 && !handles);
    assert(!strstr(logs, "5A5A") && !strstr(notes, "5A5A")); // the link key is never written anywhere
    run(20000); assert(!pending); // the console survived: crash guard removed
    // Turned off with the cable in: PS turns it on again without pairing
    bt_up = false; run(3000); press(); assert(registrations == 1 && writes == 1 && turned_on == 2);
    usb_pair_shutdown(); assert(original() && !handles);

    // Already from this console, and PS pressed right after plugging in
    fresh(PS4); listed_here = true; run(100); plugged = ps = true; run(300); assert(!registrations && !writes && turned_on == 1);
    run(20000); assert(turned_on == 1); // still held: one press, one action
    assert(!strstr(notes, "press PS"));
    // Playing by Bluetooth while it charges: the cable is left alone
    fresh(PS4); listed_here = bt_up = true; plugged = true; run(10000); press(); assert(!turned_on && !handles && lists < 10);

    // The controller keeps the old console for now: say so, do not turn it on, allow another press
    fresh(PS5); stubborn = true; plugged = true; run(200); press(); assert(writes == 1 && !turned_on && strstr(notes, "again"));
    stubborn = false; run(4000); press(); assert(turned_on == 1 && host == PS4);

    // Bluetooth off as soon as a controller of another console is seen, so PS cannot call that console. Linked to it, the
    // controller would not take the new one either
    fresh(PS5); linked = true; plugged = true; run(200); assert(turned_off == 1 && !radio && !turned_on);
    run(20000); assert(turned_off == 1); // once
    press(); assert(turned_on == 1 && radio && host == PS4 && turned_off == 1);
    run(20000); assert(turned_off == 1); // slow to connect: not turned off again
    // Only charged: nothing is written but the switch, which the controller forgets when it is unplugged; then again
    fresh(PS5); plugged = true; run(3000); plugged = false; run(3000); assert(turned_off == 1 && !writes && !turned_on);
    radio = true; plugged = true; run(300); assert(turned_off == 2 && !radio);
    // PS again after it was not paired: still off in between
    fresh(PS5); stubborn = true; plugged = true; run(200); press(); run(4000); assert(turned_off == 1 && !radio && !turned_on);
    // Not accepted: PS still works
    fresh(PS5); off_fails = true; plugged = true; run(200); press(); assert(turned_on == 1 && host == PS4);
    // Already from this console, in use, without input, or with the option off: left alone
    fresh(PS4); listed_here = true; plugged = true; run(3000); assert(!turned_off);
    fresh(PS4); listed_here = bt_up = true; plugged = true; run(5000); assert(!turned_off);
    fresh(PS5); g_daemon_config.dualsense_usb_pair = 0; plugged = true; run(3000); assert(!turned_off);
    // OneFamily stops: not turned on, or it would call the other console
    fresh(PS5); plugged = true; run(200); usb_pair_shutdown(); assert(turned_off == 1 && !turned_on);

    // Bluetooth not ready, list full, kernel error: nothing is sent to the controller
    for (int i = 0; i < 5; i++) {
        fresh(PS5); plugged = true;
        if (i == 0) kernel_state.started = 0;
        if (i == 1) kernel_state.flags |= 4;
        if (i == 2) kernel_state.registered = 32;
        if (i == 3) kernel_state.ctx = 0;
        if (i == 4) kernel_rc = 22;
        run(200); press(); assert(!writes && !turned_on && host == PS5 && registrations == (i == 4));
    }
    // Plugged in before the change, so without input: asks to plug it in again, once
    fresh(PS5); configured = false; plugged = true; run(20000); press(); assert(!registrations);
    char *first = strstr(notes, "plug it in again"); assert(first && !strstr(first + 1, "plug it in again"));
    plugged = false; run(2000); configured = true; plugged = true; run(300); press(); assert(turned_on == 1);
    // Unplugged while it waits
    fresh(PS5); plugged = true; run(200); assert(handles == 1); plugged = false; run(1000); assert(!handles); run(3000); assert(!strstr(notes, "again"));
    // Two at once: each one is paired with its own PS, and the one in use by Bluetooth is left alone
    fresh(PS5); plugged = pads[1].on_cable = true; run(200); assert(handles == 2 && turned_off == 2 && !radio && !pads[1].radio_on);
    pads[1].ps_down = true; run(80); pads[1].ps_down = false; run(40);
    assert(registrations == 1 && pads[1].owner == PS4 && host == PS5 && turned_on == 1 && pads[1].radio_on && !radio && handles == 1);
    pads[1].by_bt = true; run(5000); press(); assert(registrations == 2 && host == PS4 && turned_on == 2 && turned_off == 2);
    bt_up = true; run(10000); assert(!handles && registrations == 2);
    // One is unplugged while the other waits: the other stays as it was
    fresh(PS5); plugged = pads[1].on_cable = true; run(200); plugged = false; run(3000); assert(handles == 1 && turned_off == 2);
    pads[1].ps_down = true; run(80); assert(registrations == 1 && pads[1].owner == PS4);
    // Somebody plays with another controller: shorter and fewer reads, and a short press is still seen
    for (int i = 0; i < 30; i++) {
        fresh(PS5); run(100); usb_busy = i % 3 == 0; kbm_busy = i % 3 == 1; pads[1].by_bt = i % 3 == 2; plugged = pads[1].on_cable = true;
        run(1600); reads = lists = longest_wait = 0; run(4800); assert(longest_wait <= 5 && reads <= 210 && lists <= 4);
        run(4 * i); ps = true; run(60); ps = false; run(40); assert(registrations == 1 && turned_on == 1);
    }
    // It does not answer: tried again only now and then
    fresh(PS5); usb_busy = silent_pad = plugged = true; run(20000); assert(opened <= 5 && !handles);

    // FW 9.00, read from its kernel
    fresh(PS5); kernel_at(0x0900, (struct PairPlaces){ 0x25BBE8, 0x5A7AD0, 0x2613DB0, 0x2613098 });
    plugged = true; run(300); press(); assert(!text_reads && registrations == 1 && turned_on == 1 && patched());
    assert(usb_pair_app_state() == USB_PAIR_READY); usb_pair_shutdown(); assert(original());
    // Another firmware: searched, also across two chunks, and with the change of a payload that did not stop cleanly
    const uint32_t spots[] = { 0x1000, 0xDFF, 0xE00, 0xFC8, 0x1C00 * 9 - 20, 0x123456 };
    for (int i = 0; i < 6; i++) {
        fresh(PS5); kernel_at(0x1302, (struct PairPlaces){ spots[i], 0x3A0000 + spots[i], 0x2400000 + i * 64, 0x2400800 });
        if (i & 1) memcpy(image + place.usb, usb_patch_to, USB_PATCH_SIZE); else known_context = place.context;
        assert(usb_pair_app_state() == USB_PAIR_WAITS);
        plugged = true; run(1500); press(); assert(registrations == 1 && turned_on == 1 && patched() && usb_pair_app_state() == USB_PAIR_READY);
    }
    // Searched, but something is different, missing or there twice: nothing is changed and nothing is sent
    for (int i = 0; i < 32; i++) {
        static const uint32_t function[] = { 9, 47, 0x61, 0x67, 0x90, 0xA1, 0xA8, 0xAB, 0xB1, 0xC0, 0xC8, 0xE1, 0xE4, 0xE5, 0xEB, 0x101, 0x10A, 0x121, 0x125,
                                             0x2000, 0x2003, 0x200A, 0x2011, 0x2018, 0x201D };
        fresh(PS5); kernel_at(0x1400, (struct PairPlaces){ 0x200000, 0x400000, 0x2400000, 0x2400800 });
        if (i < 25) image[place.pairing + function[i]] ^= 0x10;
        else if (i == 25) image[place.usb + 50] ^= 1;
        else if (i == 26) image[place.usb + USB_PATCH_SIZE + 9] ^= 1;
        else if (i == 27) image[place.usb + 0x93] ^= 1;
        else if (i == 28) write_usb_block(0x300000);
        else if (i == 29) write_register(0x500000, place.context, place.mode);
        else if (i == 30) known_context = place.context + 8;
        else fw = 0x0852; // no search below 9.00
        static uint8_t before[CODE_SIZE]; memcpy(before, image, CODE_SIZE);
        plugged = true; run(1500); press();
        assert(!memcmp(before, image, CODE_SIZE) && !lists && !registrations && !pending && usb_pair_app_state() == USB_PAIR_MISSING);
        memset(image + 0x300000, 0, 0x200); memset(image + 0x500000, 0, 0x2100);
    }
    // Where a DualSense cannot be used by Bluetooth, or the crash guard cannot be written
    fresh(PS5); no_dualsense = plugged = true; run(3000); assert(original() && !lists && !files[0][0] && usb_pair_app_state() == USB_PAIR_MISSING);
    fresh(PS5); read_only = plugged = true; run(3000); assert(original() && !lists && usb_pair_app_state() == USB_PAIR_MISSING);
    fresh(PS5); plugged = true; run(31000); assert(!pending); read_only = true; press(); assert(!registrations && !turned_on && strstr(notes, "cannot pair"));

    // Other code, turned off, crash guard
    fresh(PS5); image[place.usb + 50] ^= 1; plugged = true; run(3000); assert(!lists && !patched());
    fresh(PS5); image[place.pairing + 9] ^= 1; plugged = true; run(3000); assert(original() && !lists);
    fresh(PS5); g_daemon_config.dualsense_usb_pair = 0; plugged = true; run(3000); assert(original() && !lists);
    g_daemon_config.dualsense_usb_pair = 1; run(300); assert(patched() && handles == 1);
    g_daemon_config.dualsense_usb_pair = 0; run(100); assert(original() && !handles && !pending);
    // Crash: one start without it, then again, and after a second crash off for this version
    fresh(PS5); run(100); char crash[2][64]; memcpy(crash[0], files[0], 64); run(31000); assert(!pending);
    plugged = true; run(200); press(); assert(registrations == 1); memcpy(crash[1], files[0], 64); assert(strcmp(crash[0], crash[1]));
    for (int kind = 0; kind < 2; kind++) {
        fresh(PS5); memcpy(files[0], crash[kind], 64); plugged = true; run(3000);
        assert(original() && !lists && !pending && files[1][0] && strstr(notes, "after a crash") && usb_pair_app_state() == USB_PAIR_CRASHED);
        #define RESTART() do { char keep[3][64]; memcpy(keep, files, sizeof keep); fresh(PS5); memcpy(files, keep, sizeof keep); plugged = true; } while (0)
        RESTART(); run(31500); assert(patched() && !pending && !!files[1][0] == (kind == 1)); // a good start is enough only for the first kind
        press(); run(12000); assert(registrations == 1 && !files[1][0] && !files[2][0]);
        memcpy(files[1], crash[kind], 64); RESTART(); memcpy(files[0], crash[kind], 64); run(100); assert(files[2][0]);
        RESTART(); run(3000); assert(original() && !lists && usb_pair_app_state() == USB_PAIR_CRASHED);
        g_daemon_config.dualsense_usb_pair = 0; run(20); assert(!files[1][0] && !files[2][0] && usb_pair_app_state() == USB_PAIR_OFF);
        g_daemon_config.dualsense_usb_pair = 1; run(100); assert(patched());
        RESTART(); strcpy(files[2], "v0.0.1 1\n"); files[0][0] = files[1][0] = 0; run(100); assert(patched()); // blocked by another version
    }
    // Left by a payload that did not stop cleanly
    fresh(PS5); memcpy(image + place.usb, usb_patch_to, USB_PATCH_SIZE); plugged = true; run(300); press(); assert(turned_on == 1 && patched());
    puts("usb_pair: ok");
    return 0;
}
