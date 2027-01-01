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
#define PS4  0x409922AABBCCULL
#define PS5  0xF46412AABBCCULL
static uint64_t now = 1000000, host;
static uint8_t image[PAIR_REGISTER + 0x1000];
static uint32_t fw = 0x1250;
static bool pending, plugged, configured, ps, bt_up, usb_busy, stubborn, registered, radio, linked, off_fails;
static int devices = 1, opened, writes, registrations, turned_on, turned_off, handles, lists, kernel_rc;
static struct PairState kernel_state;
static char notes[4096], logs[1 << 16];

static void append(char *to, size_t size, const char *f, va_list a) { char t[512]; vsnprintf(t, sizeof t, f, a); assert(strlen(to) + strlen(t) + 2 < size); strcat(strcat(to, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void daemon_log(int l, const char *f, ...) { va_list a; va_start(a, f); append(logs, sizeof logs, f, a); va_end(a); }
void daemon_notify(const char *f, ...) { va_list a; va_start(a, f); append(notes, sizeof notes, f, a); va_end(a); }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_open(const char *p, int flags, int mode) { assert(strstr(p, "usbpair.pending")); if (flags) pending = true; return pending ? 5 : -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { pending = false; return 0; }
uint32_t bt_driver_firmware(void) { return fw; }
bool bt_driver_is_connected(void) { return bt_up; }
bool bt_driver_address_connected(uint64_t a) { return bt_up && a == PAD; }
bool usb_driver_is_connected(void) { return usb_busy; }

static void put(uint8_t *r, uint64_t v) { for (int i = 0; i < 6; i++) r[i] = (uint8_t)(v >> (8 * i)); }
static uint64_t get(const uint8_t *r) { uint64_t v = 0; for (int i = 5; i >= 0; i--) v = v << 8 | r[i]; return v; }
static libusb_device *fake[3];
static ssize_t f_list(libusb_device ***l) { lists++; *l = fake; for (int i = 0; i < 3; i++) fake[i] = (libusb_device *)(uintptr_t)(i + 1); return plugged ? devices : 0; }
static void f_free(libusb_device **l) {}
static int32_t f_desc(libusb_device *d, struct libusb_device_descriptor *o) { memset(o, 0, sizeof *o); o->idVendor = 0x054C; o->idProduct = 0x0CE6; o->bcdDevice = 0x0100; return 0; }
static int32_t f_open(libusb_device *d, libusb_device_handle **h) { handles++; opened++; *h = (libusb_device_handle *)8; return 0; }
static void f_close(libusb_device_handle *h) { handles--; }
static int32_t f_if(libusb_device_handle *h, int32_t i) { assert(i == 3); return 0; }
static int32_t f_int(libusb_device_handle *h, uint8_t ep, uint8_t *b, int32_t len, int32_t *n, uint32_t ms) {
    assert(ep == 0x84 && len == 64 && ms <= 10);
    if (!plugged || !configured) return -4;
    memset(b, 0, 64); b[0] = 1; b[10] = ps; *n = 64; return 0;
}
static int32_t f_ctl(libusb_device_handle *h, uint8_t t, uint8_t r, uint16_t v, uint16_t i, unsigned char *b, uint16_t n, uint32_t ms) {
    assert(i == 3);
    if (!plugged) return -4;
    if (v == 0x309) { assert(t == 0xA1 && r == 1 && n == 20); memset(b, 0, 20); b[0] = 9; put(b + 1, PAD); put(b + 10, host); return 20; }
    assert(t == 0x21 && r == 9);
    if (v == 0x30A) { assert(n == 27 && b[0] == 10 && b[7] == 0x5A && b[22] == 0x5A && !b[23]); if (!stubborn && !(linked && radio)) host = get(b + 1); writes++; return 27; }
    assert(v == 0x308 && n == 48 && b[0] == 8 && !b[2] && !b[47]);
    if (b[1] == 2) { assert(host != PS4 && !bt_up); turned_off++; if (off_fails) return -1; radio = false; return 48; }
    assert(b[1] == 1 && host == PS4); // on while it belongs to another console would wake that one
    radio = true; turned_on++; return 48;
}
void usb_driver_pair_api(UsbPairApi *a) { *a = (UsbPairApi){ f_list, f_free, f_desc, f_open, f_close, f_if, f_if, f_if, f_int, f_ctl }; }

long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n != SYS_KEXEC) return 0;
    if (a == (long)usb_patch_ring0) {
        struct UsbPatchRequest *r = (struct UsbPatchRequest *)b;
        if (r->action != PATCH_LOOK) assert(pending || r->action == PATCH_REMOVE);
        return usb_patch_run(image, r);
    }
    if (a == (long)read_pair_state_ring0) { *(struct PairState *)b = kernel_state; ((struct PairState *)b)->pad = PAD; if (registered) ((struct PairState *)b)->known = ((struct PairState *)b)->here = 1; return 0; }
    assert(a == (long)register_ring0);
    struct PairRegister *r = (struct PairRegister *)b;
    assert(get(r->pad) == PAD && r->version == 0x0100 && !strcmp(r->name, "DualSense Wireless Controller"));
    registrations++; registered = true; put(r->new_host, PS4); memset(r->key, 0x5A, 16); r->result = 1; return kernel_rc;
}

static void run(int ms) { for (int i = 0; i < ms; i += 4) { usb_pair_poll_step(); now += 4000; } }
static void press(void) { ps = true; run(80); ps = false; run(40); }
static void fresh(uint64_t owner) {
    usb_pair_shutdown(); assert(!handles);
    memset(&s_pair, 0, sizeof s_pair); memset(&s_patch, 0, sizeof s_patch);
    memcpy(image + USB_PATCH_AT, usb_patch_from, USB_PATCH_SIZE);
    memcpy(image + PAIR_REGISTER, register_code, sizeof register_code);
    kernel_state = (struct PairState){ .ctx = 0xFFFF800000001000ULL, .local = PS4, .started = 1, .flags = 0x1000, .registered = 2 };
    g_daemon_config.dualsense_usb_pair = 1; host = owner; fw = 0x1250; configured = true; devices = 1;
    pending = plugged = ps = bt_up = usb_busy = stubborn = registered = linked = off_fails = false; radio = true;
    opened = writes = registrations = turned_on = turned_off = lists = kernel_rc = 0; notes[0] = logs[0] = 0;
}
static bool original(void) { return !memcmp(image + USB_PATCH_AT, usb_patch_from, USB_PATCH_SIZE); }
static bool patched(void) { return !memcmp(image + USB_PATCH_AT, usb_patch_to, USB_PATCH_SIZE); }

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
    fresh(PS4); registered = true; run(100); plugged = ps = true; run(300); assert(!registrations && !writes && turned_on == 1);
    run(20000); assert(turned_on == 1); // still held: one press, one action
    assert(!strstr(notes, "press PS"));
    // Playing by Bluetooth while it charges: the cable is left alone
    fresh(PS4); registered = bt_up = true; plugged = true; run(10000); press(); assert(!turned_on && !handles && lists < 10);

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
    fresh(PS4); registered = true; plugged = true; run(3000); assert(!turned_off);
    fresh(PS4); registered = bt_up = true; plugged = true; run(5000); assert(!turned_off);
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
    // Two at once: neither
    fresh(PS5); devices = 2; plugged = true; run(3000); press(); assert(!opened && !registrations);

    // Other firmware, other code, turned off, crash guard
    fresh(PS5); fw = 0x1302; plugged = true; run(3000); press(); assert(original() && !lists && !registrations);
    fresh(PS5); image[USB_PATCH_AT + 50] ^= 1; plugged = true; run(3000); assert(!lists && !patched());
    fresh(PS5); image[PAIR_REGISTER + 9] ^= 1; plugged = true; run(3000); assert(original() && !lists);
    fresh(PS5); g_daemon_config.dualsense_usb_pair = 0; plugged = true; run(3000); assert(original() && !lists);
    g_daemon_config.dualsense_usb_pair = 1; run(300); assert(patched() && handles == 1);
    g_daemon_config.dualsense_usb_pair = 0; run(100); assert(original() && !handles && !pending);
    fresh(PS5); pending = true; plugged = true; run(3000); assert(original() && !lists && !pending);
    // Left by a payload that did not stop cleanly
    fresh(PS5); memcpy(image + USB_PATCH_AT, usb_patch_to, USB_PATCH_SIZE); plugged = true; run(300); press(); assert(turned_on == 1 && patched());
    puts("usb_pair: ok");
    return 0;
}
