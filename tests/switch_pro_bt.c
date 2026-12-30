// Linux host test for the Switch Pro Controller over Bluetooth, next to a DualSense (Issue #154). /dev/bt, the kernel code
// and both controllers are simulated: it cannot tell whether a real console pairs with the controller.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
#define DUALSENSE 0xC27569F3D05ULL
#define SWITCH    0x98B6E9112233ULL
static uint8_t kernel[AOB_SAFE_SCAN_END + 0x1000];
static uint64_t now = 1000000;
static uint8_t events[64][16];
static struct { uint64_t address; int size; uint8_t data[80]; } reports[64];
static int event_count, report_count, fd_open, ds_entries, sw_entries, slots_open, register_rc, kexec_rc, output_rc;
static OrbisPadData last_pad[4];
static uint32_t firmware, last_pid;
static uint8_t out[64][80];
static int out_count;
static char all_log[1 << 18];

// The controller: which reports it sends, and whether the link takes the long ones
static bool full_mode, link_short, no_answers;
static int commands[256];

// Files of the crash guard
static struct { char name[64], text[64]; } files[8];
static int file_index(const char *p, bool create) {
    for (int i = 0; i < 8; i++) if (!strcmp(files[i].name, p)) return i;
    for (int i = 0; create && i < 8; i++) if (!files[i].name[0]) { strcpy(files[i].name, p); files[i].text[0] = 0; return i; }
    return -1;
}
static bool has_file(const char *p) { return file_index(p, false) >= 0; }

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) printf("[%7.3f] %s\n", now / 1e6, t); }
static bool logged(const char *t) { return strstr(all_log, t) != NULL; }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
uint64_t sceKernelGetProcessTime(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { assert(!fd_open); fd_open = 1; event_count = report_count = 0; return 3; }
    int i = strstr(p, "switchpro.") || strstr(p, "bluetooth.") ? file_index(p, flags != 0) : -1;
    if (i >= 0 && flags) files[i].text[0] = 0;
    return i < 0 ? -1 : 100 + i;
}
int daemon_sys_close(int fd) { if (fd == 3) { assert(fd_open && !ds_entries && !sw_entries); fd_open = 0; } return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { if (fd >= 100) { memcpy(files[fd - 100].text, b, n); files[fd - 100].text[n] = 0; } return (int)n; }
int daemon_sys_unlink(const char *p) { int i = file_index(p, false); if (i >= 0) files[i].name[0] = 0; return 0; }
int daemon_sys_read(int fd, void *b, size_t n) {
    if (fd >= 100) { size_t s = strlen(files[fd - 100].text); assert(s <= n); memcpy(b, files[fd - 100].text, s); return (int)s; }
    int c = event_count * 16; memcpy(b, events, c); event_count = 0; return c ? c : -35;
}
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { return e ? event_count > 0 : 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = firmware << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t pid) { last_pid = pid; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return s + 1; }
int32_t vpad_get_slot_user_id(int s) { return -1; }
int daemon_sys_load_prx(const char *n, int *h) { return -1; }
int daemon_kernel_load_start_module(const char *p, int *h) { return -1; }
void vpad_reactivate_slot(int s) { assert(slots_open >> s & 1); }
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) {
    for (int i = 0; i < 4; i++) if (!(slots_open >> i & 1)) { slots_open |= 1 << i; *slot = i; return 0; }
    return -1;
}
int vpad_send_data_slot(int s, const OrbisPadData *d) { assert(slots_open >> s & 1); last_pad[s] = *d; return 0; }
void vpad_slot_close(int s) { assert(slots_open >> s & 1); slots_open &= ~(1 << s); }

static void event(int type, uint64_t a) { uint8_t *e = events[event_count++]; memset(e, 0, 16); e[0] = type; memcpy(e + 8, &a, 8); }
static void input(uint64_t a, const uint8_t *hid, int size) {
    if (link_short && size > 22) return; // dropped by the kernel
    assert(report_count < 64);
    reports[report_count].address = a; reports[report_count].size = size + 2;
    uint8_t *d = reports[report_count++].data; memset(d, 0, 80); d[0] = size; d[1] = 0xA1; memcpy(d + 2, hid, size); event(0x1F, a);
}
static uint8_t held0, held1, held2;     // buttons in the layout of the full report
static uint16_t stick_x = 2048;
static uint8_t counter;
static void sticks(uint8_t *r) { r[6] = stick_x & 255; r[7] = stick_x >> 8; r[8] = 0x80; r[9] = 0; r[10] = 8; r[11] = 0x80; }
static void full_report(void) {
    uint8_t r[49] = { 0x30, counter++, 0x60, held0, held1, held2 }; sticks(r);
    for (int k = 0; k < 3; k++) { r[13 + 12 * k + 5] = 0x10; r[13 + 12 * k + 10] = 100; } // 1 g, and a gyroscope that is not at zero
    input(SWITCH, r, 49);
}
static void short_report(int b0, int b1, int hat, int lx) {
    uint8_t r[12] = { 0x3F, b0, b1, hat, 0, lx, 0, 0x80, 0, 0x80, 0, 0x80 }; input(SWITCH, r, 12);
}
static void on_output(const uint8_t *d, int size) {
    assert(out_count < 64); memcpy(out[out_count++], d, size);
    assert(size <= 22);
    if (d[0] == 0x10) { assert(size == 10); return; }
    assert(d[0] == 0x01 && size == 12); commands[d[10]]++;
    if (d[10] == 0x03) full_mode = d[11] == 0x30;
    if (no_answers) return;
    uint8_t r[49] = { 0x21, counter++, 0x60, 0, 0, 0 }; sticks(r); r[13] = 0x80; r[14] = d[10]; input(SWITCH, r, 49);
}

static uint32_t place[10]; // vendor and product of the DualSense
static uint32_t get32(uint32_t at) { return code_u32(kernel + at); }
static void put32(uint32_t at, uint32_t v) { memcpy(kernel + at, &v, 4); }
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == SYS_KQUEUE) return 4;
    if (n == SYS_KEXEC) {
        if (a == (long)patch_allowlist) {
            struct PatchRequest *r = (void *)b;
            r->pair_count = firmware == 0x1352 ? 6 : 5;
            int skip = r->pair_count - 5;
            if (skip) { r->discovered_offsets[0] = 0x59C869; r->discovered_offsets[1] = 0x59C8C0; }
            memcpy(r->discovered_offsets + 2 * skip, place, sizeof place);
        }
        if (a == (long)patch_second_vendor) {
            struct SecondRequest *r = (void *)b;
            if (kexec_rc) return kexec_rc;
            int rc = find_second_vendor(kernel, r);
            if (rc == 0) write_second_vendor(kernel, r);
            return rc;
        }
        return a == (long)controller_capacity ? 1 : 0;
    }
    if (n != SYS_IOCTL) return 0;
    assert(a == 3 && fd_open);
    uint16_t *id = (void *)c;
    if (b == 0x8004622BL && id[0] == 0x057E) { assert(id[1] == 0x2009 && get32(place[0] + 0xB) == 0x057E); if (register_rc) return register_rc; sw_entries++; return 0; }
    if (b == 0x8004622CL && id[0] == 0x057E) { sw_entries--; return 0; }
    if (b == 0x8004622BL) { ds_entries++; return 0; }
    if (b == 0x8004622CL) { ds_entries--; return 0; }
    if (b == 0x80206232L) {
        struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
        if (r->address != SWITCH) return 0;
        assert(r->id == r->d[0]);
        if (output_rc) return output_rc;
        on_output(r->d, (int)r->size); return 0;
    }
    if (b != 0x80206233L) return 0;
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    for (int i = 0; i < report_count; i++) if (reports[i].address == r->address) {
        int size = reports[i].size; memcpy(r->d, reports[i].data, size);
        memmove(reports + i, reports + i + 1, (--report_count - i) * sizeof *reports); return size;
    }
    return 0;
}

// Real distances on 9.00, from the check of Issue #154: vendor of the DualSense -> second vendor -> its product
static const uint32_t layout_900[5][4] = {
    { 0x5A5E56, 0x5A5E86, 0x5A5E61, 0x5A5E71 }, { 0x5A66C6, 0x5A66F9, 0x5A66D1, 0x5A66DE }, { 0x5AA498, 0x5AB08A, 0x5AA4A6, 0x5AA4B5 },
    { 0x5AA84D, 0x5AAD2E, 0x5AA858, 0x5AA869 }, { 0x5AA8CB, 0x5AADBE, 0x5AA8D6, 0x5AA8E4 } };
static const char *const code_900[5] = { // from 3 bytes before the second vendor
    "C981F9F80600000F85870100000FB7482A81C1AF1F00006683F9027215E9720100000FB7482A81F9E60C00000F856201",
    "F681FEF80600007539410FB7762A81C6AF1F00006683FE027217EB264531EDE9FE000000410FB7762A81FEE60C000075",
    "B7C03DF80600000F856F0700000FB7432A05AF1F00006683F8020F835C070000E9CC0B0000488D7DC84889D3E8DC6BBB",
    "00003DF80600000F85C5F9FFFF8945A8418D8424AF1F0000668975C0488955B8894DB06683F8020F83A5F9FFFFE9BF04",
    "00003DF80600000F8547F9FFFF418D8424AF1F000066894DC06683F8020F8331F9FFFFE9CD04000048833A0041BF0132" };
static void install(void) {
    memset(kernel, 0xCC, sizeof kernel);
    for (int i = 0; i < 5; i++) {
        for (int k = 0; k < 48; k++) { unsigned x; sscanf(code_900[i] + 2 * k, "%2x", &x); kernel[layout_900[i][2] - 3 + k] = x; }
        place[2 * i] = layout_900[i][0]; place[2 * i + 1] = layout_900[i][1];
        assert(get32(layout_900[i][2]) == 0x06F8 && get32(layout_900[i][3]) == 0x1FAF);
    }
}
static bool original(void) { for (int i = 0; i < 5; i++) if (get32(layout_900[i][2]) != 0x06F8 || get32(layout_900[i][3]) != 0x1FAF) return false; return true; }
static bool accepts(uint16_t vid, uint16_t pid) { // what the changed code does, at all five places
    for (int i = 0; i < 5; i++) if (vid != get32(layout_900[i][2]) || (uint16_t)(pid + get32(layout_900[i][3])) >= 2) return false;
    return true;
}

static void run(double s) {
    static uint64_t next;
    for (uint64_t end = now + (uint64_t)(s * 1e6); now < end; now += 4000) {
        if (full_mode && s_devices[0].address && now >= next && event_count < 60) { full_report(); next = now + 16000; }
        bt_driver_poll_step();
    }
}
static void stop(void) {
    bt_driver_shutdown();
    assert(!fd_open && !ds_entries && !sw_entries && !slots_open && original() && !has_file(SWITCH_PENDING_FILE));
}
static void start(void) {
    if (fd_open) stop();
    all_log[0] = 0; full_mode = link_short = no_answers = false; out_count = 0; output_rc = 0; held0 = held1 = held2 = 0; stick_x = 2048; event_count = report_count = 0;
    memset(commands, 0, sizeof commands);
    int rc = bt_driver_init(); assert(rc == 0 && ds_entries == 5);
}
static AppLinkPad app[4];
static int app_pads(void) { return bt_driver_app_pads(app, 0, 4); }
static int state(void) { AppLinkBluetooth b = { 0 }; bt_driver_app_state(&b); return b.switch_pro; }

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    g_daemon_config = (DaemonConfig){ .dualsense_bt_mode = 1, .trigger_threshold = 30, .guide_action = 2, .switch_positional = 1, .touchpad_combo_modifier = 2, .dualsense_search = 1, .enable_rumble = 1 };
    g_config = g_daemon_config;
    firmware = 0x0900; install();

    // A new process finds the file that the console left behind when it stopped
    if (argc > 1 && !strcmp(argv[1], "crash")) {
        g_daemon_config.switch_pro_bluetooth = 1; write_marker(SWITCH_PENDING_FILE, "x\n");
        start(); assert(state() == SWITCH_CRASHED && !sw_entries && original() && has_file(SWITCH_BLOCKED_FILE) && !has_file(SWITCH_PENDING_FILE));
        event(0x18, DUALSENSE); uint8_t r[10] = { 0x01, 200, 128, 128, 128, 0x28 }; input(DUALSENSE, r, 10); run(0.05); assert(last_pad[0].buttons == DS4_BUTTON_CROSS);
        stop(); puts("switch_pro_bt crash: OK");
        return 0;
    }

    // Off by default: nothing is changed, and the DualSense entries are the same as before
    start(); assert(state() == SWITCH_OFF && !sw_entries && original() && !has_file(SWITCH_PENDING_FILE));
    short_report(4, 0, 8, 0x80); event(0x18, SWITCH); run(0.1); assert(!slots_open); // its reports mean nothing

    // Turned on in the app, without a restart: 057E:2009 is accepted at all five places, other controllers of Nintendo and
    // of Guillemot are not. Turned off again: the kernel is as before
    g_daemon_config.switch_pro_bluetooth = 1; bt_driver_refresh_settings();
    assert(state() == SWITCH_ON && sw_entries == 4 && has_file(SWITCH_PENDING_FILE));
    assert(accepts(0x057E, 0x2009) && !accepts(0x057E, 0x2006) && !accepts(0x057E, 0x2007) && !accepts(0x057E, 0x200E) && !accepts(0x057E, 0x2017) && !accepts(0x06F8, 0xE051));
    bt_driver_refresh_settings(); assert(sw_entries == 4);
    g_daemon_config.switch_pro_bluetooth = 0; bt_driver_refresh_settings(); assert(state() == SWITCH_OFF && !sw_entries && original() && !has_file(SWITCH_PENDING_FILE));
    g_daemon_config.switch_pro_bluetooth = 1;

    // Connection: short report first, then the four commands, then full reports with the motion sensors and vibration
    start(); event(0x18, SWITCH); run(0.05); short_report(0, 0, 8, 0x80); run(0.5);
    BtDevice *d = &s_devices[0];
    assert(d->is_switch && d->connected && d->sw_full && d->sw_step == SW_SETUP_STEPS && slots_open == 1);
    assert(commands[0x03] == 1 && commands[0x40] == 1 && commands[0x48] == 1 && commands[0x30] == 1 && out[3][11] == 1);
    assert(app_pads() == 1 && !strcmp(app[0].type, "switch_pro") && app[0].bluetooth && app[0].motion && app[0].vibration && app[0].battery == 75 && app[0].vid == 0x057E && app[0].pid == 0x2009);
    held0 = 0x04; held2 = 0x80; stick_x = 4095; run(0.05); // B, ZL, stick to the right
    assert((last_pad[0].buttons & (DS4_BUTTON_CROSS | DS4_BUTTON_L2)) == (DS4_BUTTON_CROSS | DS4_BUTTON_L2) && last_pad[0].leftStick.x == 255 && last_pad[0].leftStick.y == 127 && last_pid == 0x2009);
    assert(last_pad[0].vel.y > 0.9f && last_pad[0].quat.w != 0);
    held0 = held2 = 0; stick_x = 2048; run(0.05); assert(last_pad[0].buttons == 0);

    // Vibration: 10 bytes, strong motor on the left
    out_count = 0; bt_driver_send_rumble_slot(0, 255, 0, NULL); assert(out_count == 1 && out[0][0] == 0x10 && !memcmp(out[0] + 2, "\x74\xC8\x3D\x72\x00\x01\x40\x40", 8));
    bt_driver_send_rumble_slot(0, 0, 0, NULL); assert(out_count == 2 && !memcmp(out[1] + 2, "\x00\x01\x40\x40\x00\x01\x40\x40", 8));
    output_rc = (int)BT_BUSY; for (int i = 0; i < 9; i++) bt_driver_send_rumble_slot(0, 9, 9, NULL); assert(!d->output_unsupported);
    output_rc = 5; for (int i = 0; i < 3; i++) bt_driver_send_rumble_slot(0, 9, 9, NULL); assert(d->output_unsupported && app_pads() == 1 && !app[0].vibration); output_rc = 0;

    // A DualSense plays at the same time, with its own virtual pad
    event(0x18, DUALSENSE); uint8_t ds[10] = { 0x01, 200, 128, 128, 128, 0x28, 0, 0, 0, 0 }; input(DUALSENSE, ds, 10); run(0.05);
    held0 = 0x08; run(0.05); // A = Circle
    assert(slots_open == 3 && last_pad[1].buttons == DS4_BUTTON_CROSS && last_pad[1].leftStick.x == 200 && (last_pad[0].buttons & DS4_BUTTON_CIRCLE) && !s_devices[1].is_switch && app_pads() == 2 && !strcmp(app[1].type, "dualsense"));

    // It worked for 30 s: the guard is not needed any more with this version
    run(31); assert(!has_file(SWITCH_PENDING_FILE)); 
    event(0x19, SWITCH); input(DUALSENSE, ds, 10); full_mode = false; held0 = 0; run(0.05); assert(!d->connected && slots_open == 3 && app_pads() == 1 && !strcmp(app[0].type, "dualsense"));
    event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(0.6); assert(d->connected && d->sw_full && slots_open == 3 && !d->output_unsupported);
    run(31); assert(has_file(SWITCH_PROVEN_FILE) && !has_file(SWITCH_PENDING_FILE));
    start(); assert(state() == SWITCH_ON && !has_file(SWITCH_PENDING_FILE)); // the next start does not write it

    // The kernel refuses the long reports: after 1.5 s back to buttons and sticks, and the short reports work
    start(); link_short = true; event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(2.5); d = &s_devices[0];
    assert(d->sw_basic && !d->sw_full && !full_mode && logged("only buttons and sticks") && app_pads() == 1 && !app[0].motion && !app[0].vibration);
    int asked = commands[0x03]; run(3); assert(commands[0x03] == asked);
    out_count = 0; bt_driver_send_rumble_slot(0, 255, 255, NULL); assert(!out_count);
    short_report(2 | 0x40, 0x02, 2, 0xFF); run(0.05); // B, ZL, Plus, D-pad right, stick right
    uint32_t want = DS4_BUTTON_CROSS | DS4_BUTTON_L2 | DS4_BUTTON_OPTIONS | DS4_BUTTON_DPAD_RIGHT;
    assert(last_pad[0].buttons == want && last_pad[0].leftStick.x == 255 && last_pad[0].analogButtons.l2 == 255);
    run(20); assert(last_pad[0].buttons == want && last_pad[0].leftStick.x == 255); // held: the controller is quiet
    run(15); assert(!last_pad[0].buttons && last_pad[0].leftStick.x == 128 && d->connected && app_pads() == 1);
    short_report(0, 0x10, 8, 0x80); run(0.05); assert(last_pad[0].buttons == DS4_BUTTON_PS);
    short_report(0, 0x20, 8, 0x80); run(0.05); assert(last_pad[0].buttons == DS4_BUTTON_TOUCHPAD);
    event(0x19, SWITCH); run(0.05); assert(!d->connected && !last_pad[0].buttons && app_pads() == 0);
    asked = commands[0x03]; event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(2); assert(d->connected && commands[0x03] <= asked + 3 && !full_mode); // not tried again

    // One short report in the middle of the full ones does not end them
    start(); event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(5); short_report(0, 0, 8, 0x80); run(1); assert(s_devices[0].sw_full && !s_devices[0].sw_basic);
    // A short press of Minus is Share, also when no other report follows
    g_daemon_config.touchpad_combo_modifier = CONFIG_COMBO_MOD_SHARE; start(); link_short = true; event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(3); short_report(0, 1, 8, 0x80); run(0.1); assert(!last_pad[0].buttons);
    short_report(0, 0, 8, 0x80); run(0.02); assert(last_pad[0].buttons == DS4_BUTTON_SHARE); run(0.1); assert(!last_pad[0].buttons);

    // Buttons and sticks only (2): no command is sent. The driver refuses everything: the short reports still work
    g_daemon_config.switch_pro_bluetooth = 2; start(); event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(3); assert(!out_count && s_devices[0].connected);
    g_daemon_config.switch_pro_bluetooth = 1; start(); output_rc = 5; event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(3); assert(last_pad[0].buttons == DS4_BUTTON_CROSS && s_devices[0].sw_basic && !logged("vibration off"));
    // Full reports but no answers: the other commands are sent all the same, three times each
    start(); no_answers = true; event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(5); assert(s_devices[0].sw_full && s_devices[0].sw_step == SW_SETUP_STEPS && commands[0x30] == 3 && !s_devices[0].sw_basic);

    // After rest mode everything is made again
    now += 60000000; bt_driver_poll_step(); assert(state() == SWITCH_ON && sw_entries == 4 && accepts(0x057E, 0x2009) && !slots_open);

    // The place is not as expected: nothing is changed and the DualSense works
    stop();
    for (int i = 0; i < 5; i++) for (int part = 2; part < 4; part++) {
        install(); put32(layout_900[i][part], 0x1234);
        uint8_t before[0x10000]; memcpy(before, kernel + 0x5A5000, sizeof before);
        all_log[0] = 0; assert(bt_driver_init() == 0 && ds_entries == 5 && !sw_entries && state() == SWITCH_MISSING && !memcmp(before, kernel + 0x5A5000, sizeof before));
        install(); stop(); assert(state() == SWITCH_OFF);
    }
    // Refused by the kernel or by the driver
    kexec_rc = 22; assert(bt_driver_init() == 0 && state() == SWITCH_FAILED && !sw_entries); kexec_rc = 0; stop();
    register_rc = 2; assert(bt_driver_init() == 0 && state() == SWITCH_FAILED && !sw_entries && original()); register_rc = 0; stop();
    // Left changed by a OneFamily that was killed
    start(); ds_entries = sw_entries = 0; fd_open = 0; s_bt_registered = false; s_bt_running = false; s_bt_fd = -1; s_switch_reg_count = 0; s_switch_state = 0; bt_devices_reset(); slots_open = 0;
    assert(!original()); start(); assert(state() == SWITCH_ON); stop();

    // FW 13.52: six places, the first is another check. FW 10.01: places of the search. Below 9.00: the same,
    // anywhere in the code that was read, and no command is sent to the controller
    firmware = 0x1352; start(); assert(state() == SWITCH_ON && s_allow_site_count == 6 && logged("one more product comparison")); stop();
    firmware = 0x0505; s_search_done = true; s_search_state = SEARCH_FOUND; memcpy(s_search_places, place, sizeof place);
    s_search_start = 0; s_search_end = 0xA00000;
    start(); assert(state() == SWITCH_ON && sw_entries == 4 && accepts(0x057E, 0x2009));
    event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(3); assert(last_pad[0].buttons == DS4_BUTTON_CROSS && !out_count && !s_devices[0].sw_full); stop();
    s_search_end = 0x5A8000; start(); assert(state() == SWITCH_MISSING && !sw_entries && original()); stop(); // two places are past the end
    s_search_end = 0; start(); assert(state() == SWITCH_MISSING && original()); stop();
    s_search_end = 0xA00000; put32(layout_900[3][3], 0x1234); start(); assert(state() == SWITCH_MISSING && !sw_entries); put32(layout_900[3][3], 0x1FAF); stop();
    firmware = 0x1001; start(); assert(state() == SWITCH_ON); stop(); firmware = 0x0900;

    // Crash guard, as in a new process: off after a crash, on again when the user turns it off and on
    memset(files, 0, sizeof files); start(); assert(has_file(SWITCH_PENDING_FILE)); run(31); assert(!has_file(SWITCH_PENDING_FILE) && !has_file(SWITCH_PROVEN_FILE));
    event(0x18, DUALSENSE); run(0.01); assert(has_file(SWITCH_PENDING_FILE)); input(DUALSENSE, ds, 10); run(0.05); assert(!has_file(SWITCH_PENDING_FILE)); // only a DualSense
    event(0x18, SWITCH); run(0.01); assert(has_file(SWITCH_PENDING_FILE)); stop();
    write_marker(SWITCH_BLOCKED_FILE, search_tag(0x0900)); start(); assert(state() == SWITCH_CRASHED && original() && !sw_entries);
    bt_driver_refresh_settings(); assert(state() == SWITCH_CRASHED);
    g_daemon_config.switch_pro_bluetooth = 0; bt_driver_refresh_settings(); assert(state() == SWITCH_OFF && !has_file(SWITCH_BLOCKED_FILE));
    g_daemon_config.switch_pro_bluetooth = 1; bt_driver_refresh_settings(); assert(state() == SWITCH_ON); stop();
    write_marker(SWITCH_BLOCKED_FILE, "v1.0.0 0900\n"); start(); assert(state() == SWITCH_ON); stop(); // of another version

    // FW 13.52: the product that the table does not have is changed only if that comparison is there
    assert(!extra_product_place(kernel, 0x1352, 0));
    kernel[0x5B683A - 1] = 0x3D; put32(0x5B683A, 0x1000);
    assert(extra_product_place(kernel, 0x1352, 0) == 0x5B683A && !extra_product_place(kernel, 0x1352, 1) && !extra_product_place(kernel, 0x1350, 0));
    put32(0x5B683A, 0x0CE6); assert(extra_product_place(kernel, 0x1352, 1) == 0x5B683A && !extra_product_place(kernel, 0x1352, 0));
    puts("switch_pro_bt: OK");
    return 0;
}

