// Linux host test for a DualSense that connects and sends nothing (Issues #120, #125, #152). /dev/bt is simulated:
// events and reports arrive as in the logs of Issue #152. It cannot tell whether a real console behaves better.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
#define PAD_A 0xC27569F3D05ULL
#define PAD_B 0xAC361B170DF5ULL
static uint64_t now = 1000000;
static uint8_t events[64][16];
static struct { uint64_t address; uint8_t data[80]; int size; } reports[64];
static int event_count, report_count, fd_open, opens, registered, slots_open, slot_opens, slot_closes, open_rc, sent;
static OrbisPadData last_pad;
static uint32_t last_input, pad_pid, out_rc, notes;
static int outputs, features, output_size;
static bool ext_ok, ext_off, long_reports, no_long_input; // files, and a controller that switches to 78-byte reports
static char all_log[1 << 18];

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); if (strlen(all_log) + strlen(t) + 2 < sizeof all_log) { strcat(all_log, t); strcat(all_log, "\n"); } if (getenv("VERBOSE")) printf("[%7.3f] %s\n", now / 1e6, t); }
void app_link_input(int slot, uint32_t pressed) { last_input = pressed; }
static int ps_notes;
void daemon_notify(const char *f, ...) { if (strstr(f, "Safe Mode")) notes++; if (strstr(f, "hold PS")) ps_notes++; }
uint64_t sceKernelGetProcessTime(void) { return 1; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
static bool ext_pending, ext_stopped, readonly_disk, off_pending, off_proven;
int daemon_sys_open(const char *p, int flags, int mode) {
    bool *file = strstr(p, "extended.ok") ? &ext_ok : strstr(p, "extended.off") ? &ext_off : strstr(p, "extended.pending") ? &ext_pending :
                 strstr(p, "extended.stopped") ? &ext_stopped : strstr(p, "bt_off.pending") ? &off_pending : strstr(p, "bt_off.ok") ? &off_proven : NULL;
    if (file && (flags & 0x0200)) { if (readonly_disk) return -1; *file = true; }
    if (file) return *file ? 7 : -1;
    if (strcmp(p, "/dev/bt")) return -1;
    opens++;
    assert(!fd_open); fd_open = 1; event_count = report_count = 0; return 3;
}
int daemon_sys_close(int fd) { if (fd == 3) { assert(fd_open && !registered); fd_open = 0; } return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { if (strstr(p, "extended.off")) ext_off = false; if (strstr(p, "extended.pending")) ext_pending = false; if (strstr(p, "extended.stopped")) ext_stopped = false; if (strstr(p, "bt_off.pending")) off_pending = false; return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { if (fd == 7) { const char *t = search_tag(s_current_fw_bcd); memcpy(b, t, strlen(t)); return (int)strlen(t); } assert(fd == 3 && fd_open); int c = event_count * 16; memcpy(b, events, c); event_count = 0; return c ? c : -35; }
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { assert(fd_open); return e ? event_count > 0 : 0; }
int daemon_sys_usleep(uint32_t us) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
static uint32_t console = 0x14020001;
static int sw_version(void *p) { ((uint32_t *)p)[9] = console; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) {}
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return s + 1; }
int32_t vpad_get_slot_user_id(int s) { (void)s; return -1; }
int daemon_sys_load_prx(const char *n, int *h) { (void)n; (void)h; return -1; }
int daemon_kernel_load_start_module(const char *p, int *h) { (void)p; (void)h; return -1; }
static int slot_calls;
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) {
    slot_calls++;
    if (open_rc) return open_rc;
    for (int i = 0; i < 4; i++) if (!(slots_open >> i & 1)) { slots_open |= 1 << i; *slot = i; slot_opens++; return 0; }
    return -1;
}
int vpad_send_data_slot(int s, const OrbisPadData *d) { assert(slots_open >> s & 1); last_pad = *d; sent++; return 0; }
void vpad_slot_close(int s) { assert(slots_open >> s & 1); slots_open &= ~(1 << s); slot_closes++; }
static uint64_t turned_off; static int offs; static long off_rc;
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC || n == SYS_FSYNC) return 0;
    if (n == SYS_KQUEUE) return 4;
    if (n == SYS_KEXEC) { assert(a != (long)controller_capacity); return 0; } // Extended mode does not touch the kernel
    assert(n == SYS_IOCTL && a == 3 && fd_open);
    if (b == 0x8004622BL) { registered++; return 0; }
    if (b == 0x8004622CL) { registered--; return 0; }
    if (b == 0x8008620BL) { assert(s_current_fw_bcd >= 0x0900 || (s_le.same_commands && s_ext_limit && off_pending)); turned_off = *(uint64_t *)c; offs++; return off_rc; }
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    if (b == 0x8010622FL) { features++; return 0; } // calibration
    if (b == 0x80206232L) { assert(s_current_fw_bcd >= 0x0900 || ext_pending || s_ext_guard_us); outputs++; output_size = (int)r->size; if (out_rc) return out_rc; long_reports = true; return 0; }
    assert(b == 0x80206233L);
    for (int i = 0; i < report_count; i++) if (reports[i].address == r->address) {
        int size = reports[i].size; memcpy(r->d, reports[i].data, size); memmove(reports + i, reports + i + 1, (--report_count - i) * sizeof *reports); return size;
    }
    return 0;
}

static void event(int type, uint64_t a) { uint8_t *e = events[event_count++]; memset(e, 0, 16); e[0] = type; memcpy(e + 8, &a, 8); if (type == 0x18 && pad_pid) { e[4] = pad_pid; e[5] = pad_pid >> 8; e[6] = 0x4C; e[7] = 0x05; long_reports = false; } }
static void input(uint64_t a, int x, int buttons) { // 0x01 report: length, 0xA1, id, four sticks, D-pad + face, shoulders, PS, L2, R2
    uint8_t d[12] = { 10, 0xA1, 0x01, x, 128, 128, 128, 8 | buttons, 0, 0, 0, 0 };
    reports[report_count].size = 12; reports[report_count].address = a; memcpy(reports[report_count++].data, d, 12); event(0x1F, a);
}
static void press_ps(uint64_t a) { input(a, 128, 0); reports[report_count - 1].data[9] = 1; }
static void run(double s) { for (uint64_t end = now + (uint64_t)(s * 1e6); now < end; now += 4000) bt_driver_poll_step(); }
static void stream(uint64_t a, double s) { for (int i = 0; i < s * 50; i++) { input(a, 120 + i % 16, 0); run(0.02); } }
static void connect_pad(uint64_t a) { event(0x18, a); run(0.19); input(a, 127, 0); run(0.02); input(a, 126, 0); event(0x1A, a); run(0.01); }
static int count(const char *t) { int n = 0; for (const char *p = all_log; (p = strstr(p, t)); p++) n++; return n; }
static void restart(void) {
    bt_driver_shutdown(); assert(!fd_open && !registered && !slots_open);
    all_log[0] = 0; opens = slot_opens = slot_closes = 0; open_rc = 0;
    assert(bt_driver_init() == 0 && registered == 4);
}

// Extended mode: the drift of the motion sensors is corrected after 2 seconds on a table, and kept after a reconnect
static void test_motion_drift(void) {
    static BtDevice d;
    OrbisPadData pad;
    uint8_t r[78] = { 0x31 };
    bt_device_init_entry(&d);
    d.address = PAD_A;
    r[19] = 50;                 // gyro Y: 50 = 3.05 deg/s
    r[26] = 0x20;               // accel Y: 8192 = 1 g
    int lines = count("motion drift corrected");
    for (int i = 0; i < 1500; i++, now += 4000) {
        d.last_input_time = now;
        extended_sample(&d, &pad, r, 0.004f);
        if (i == 400) assert(pad.acell.y > 0.05f && pad.vel.y == 1.0f);
    }
    assert(pad.acell.y < 0.0001f && pad.acell.y > -0.0001f);
    assert(count("motion drift corrected") == lines + 1 && count("(x=0 y=305"));
    now += 60000000;
    d.last_input_time = now;
    extended_sample(&d, &pad, r, 0);
    assert(pad.acell.y < 0.0001f && pad.acell.y > -0.0001f);
}

// Extended mode: Mute, and the buttons that only the Edge has. The app gets the model and its buttons
static void test_extras(void) {
    static BtDevice *d = &s_devices[0];
    AppLinkPad pad[2];
    for (int edge = 0; edge < 2; edge++) {
        restart(); s_current_fw_bcd = 0x0900; s_ext_off = false; pad_pid = edge ? 0x0DF2 : 0x0CE6;
        connect_pad(PAD_A); run(0.05); assert(d->extended_ready && d->pid == pad_pid && bt_driver_app_pads(pad, 0, 2) == 1);
        assert(pad[0].pid == pad_pid && !pad[0].model_unknown && !strcmp(pad[0].name, edge ? "DualSense Edge" : "DualSense"));
        assert(!strcmp(pad[0].extras, edge ? "mute,back_left,back_right,fn_left,fn_right" : "mute"));
        uint8_t r[78] = { 0x31, 0, 128, 128, 128, 128, 0, 0, 0, 8, 0, 0xF4 };
        uint32_t crc = bt_calc_crc32(0xA1, r, 74); memcpy(r + 74, &crc, 4);
        decode_dualsense_bt_report(d, r, sizeof r);
        assert(last_input == (edge ? DS4_EXTRA_MASK & ~DS4_EXTRA_XBOX_SHARE : DS4_EXTRA_MUTE));
    }
    // Safe mode: the simple report does not have these buttons. Without a connect event the model is not known
    restart(); g_daemon_config.dualsense_bt_mode = 0; connect_pad(PAD_A); run(0.05);
    assert(d->pid == 0x0DF2 && bt_driver_app_pads(pad, 0, 2) == 1 && !pad[0].model_unknown && !pad[0].extras);
    pad_pid = 0; restart(); s_links[0].vid = s_links[0].pid = 0; connect_pad(PAD_A);
    assert(!d->pid && bt_driver_app_pads(pad, 0, 2) == 1 && pad[0].pid == 0x0CE6 && pad[0].model_unknown && !pad[0].extras);
    g_daemon_config.dualsense_bt_mode = 1;
}

// A controller as the real one: after a 78-byte report it sends 78-byte reports only
static void live(uint64_t a, double s) {
    for (int i = 0; i < s * 50; i++) {
        if (!long_reports) input(a, 120 + i % 16, 0);
        else if (!no_long_input) {
            uint8_t d[80] = { 78, 0xA1, 0x31, 0, 120 + i % 16, 128, 128, 128, 0, 0, i, 8 }; // length and type from the kernel
            uint32_t crc = bt_calc_crc32(0xA1, d + 2, 74); memcpy(d + 76, &crc, 4);
            reports[report_count].size = 80; reports[report_count].address = a; memcpy(reports[report_count++].data, d, 80); event(0x1F, a);
        }
        run(0.02);
    }
}
static int app_state(void) { AppLinkBluetooth b; memset(&b, 0, sizeof b); bt_driver_app_state(&b); return b.extended; }
static void firmware_is(int fw) { // another console: nothing known about Extended mode
    restart(); s_current_fw_bcd = fw; ext_ok = ext_off = no_long_input = false; out_rc = 0; notes = 0;
    s_ext_proven = extended_known_firmware(); s_ext_off = s_ext_stopped = false; s_ext_silent = 0; outputs = features = 0;
    ext_pending = ext_stopped = readonly_disk = s_ext_limit = false; s_ext_guard_us = 0;
}

// Extended mode without a change of the kernel (controller_capacity() is never called, see daemon_syscall)
static void test_extended(void) {
    BtDevice *d = &s_devices[0];
    AppLinkPad pad[2];
    pad_pid = 0x0CE6; g_daemon_config.dualsense_bt_mode = 1;

    // A firmware where it was never tried: it starts, and is remembered as soon as the reports arrive
    firmware_is(0x1402); assert(app_state() == 0);
    connect_pad(PAD_A); live(PAD_A, 2);
    assert(output_size == 78 && d->extended_ready && d->extended_mode && ext_ok && app_state() == 1 && features == 1);
    assert(bt_driver_app_pads(pad, 0, 2) == 1 && pad[0].extended && pad[0].vibration && pad[0].motion && !pad[0].silent);
    // It connects again before the driver notices that it was away
    event(0x19, PAD_A); run(1); connect_pad(PAD_A); assert(!d->extended_mode); live(PAD_A, 1); assert(d->extended_mode);

    // The size is refused: one report, never sent again, no calibration (it would switch the controller), buttons go on
    firmware_is(0x1200); out_rc = EXT_REFUSED;
    connect_pad(PAD_A); live(PAD_A, 5);
    assert(outputs == 1 && !features && !d->extended_ready && d->extended_refused && !long_reports && !d->silent && !ext_off);
    assert(bt_driver_app_pads(pad, 0, 2) == 1 && !pad[0].extended && pad[0].extended_refused && !pad[0].vibration);
    event(0x19, PAD_A); run(1); out_rc = 0; connect_pad(PAD_A); live(PAD_A, 1); assert(d->extended_mode); // the next connection tries again

    // Busy for a while, then accepted. Another error: a few quick attempts, then slower ones, then no more
    firmware_is(0x1200); out_rc = BT_BUSY; connect_pad(PAD_A); live(PAD_A, 3); assert(outputs > 50 && !d->extended_refused && !features);
    out_rc = 0; live(PAD_A, 1); assert(d->extended_mode);
    firmware_is(0x1200); out_rc = 0x802F3708; connect_pad(PAD_A); live(PAD_A, 30); assert(outputs == 10 && d->extended_refused && !features);

    // The kernel takes the report, but the long reports of the controller do not come back: Safe Mode after two connections
    firmware_is(0x1200); no_long_input = true;
    for (int i = 0; i < 2; i++) { assert(!ext_off); connect_pad(PAD_A); live(PAD_A, 5); event(0x19, PAD_A); run(2); }
    assert(ext_off && notes == 1 && app_state() == 2 && !ext_ok); outputs = features = 0;
    connect_pad(PAD_A); live(PAD_A, 5); assert(!outputs && !features && !d->silent && !d->extended_ready);
    // Safe Mode, then Extended: a new try
    g_daemon_config.dualsense_bt_mode = 0; bt_driver_refresh_settings(); assert(!ext_off && app_state() == 0);
    g_daemon_config.dualsense_bt_mode = 1; bt_driver_refresh_settings(); no_long_input = false;
    live(PAD_A, 2); assert(d->extended_mode && ext_ok);
    // Where it already worked, and with the known problem after pairing (0x1A twice), silence has another reason
    for (int known = 0; known < 2; known++) {
        firmware_is(known ? 0x1352 : 0x1200); no_long_input = true;
        for (int i = 0; i < 3; i++) { connect_pad(PAD_A); if (!known) event(0x1A, PAD_A); live(PAD_A, 5); event(0x19, PAD_A); run(2); }
        assert(!ext_off && !notes && app_state() == known);
    }

    // Safe Mode by choice, and firmwares below 9.00: nothing is ever sent
    firmware_is(0x1250); g_daemon_config.dualsense_bt_mode = 0; connect_pad(PAD_A); live(PAD_A, 5); assert(!outputs && !features);
    g_daemon_config.dualsense_bt_mode = 1; live(PAD_A, 1); assert(d->extended_mode); // changed in the app
    firmware_is(0x0672); connect_pad(PAD_A); live(PAD_A, 5); bt_driver_send_rumble(9, 9, NULL); assert(!outputs && !features);

    // Below 9.00 with the code that allows it: the guard is on disk before the first report, until the reports arrive
    firmware_is(0x0672); s_ext_limit = true; assert(app_state() == 0); connect_pad(PAD_A); run(0.1); assert(outputs == 1 && ext_pending);
    live(PAD_A, 2); assert(d->extended_mode && ext_ok && !ext_pending && app_state() == 1);
    // Refused, or nothing comes back: as on the other firmwares. The guard goes after 30 seconds, or when OneFamily closes
    firmware_is(0x0672); s_ext_limit = true; out_rc = EXT_REFUSED; connect_pad(PAD_A); live(PAD_A, 5); assert(outputs == 1 && d->extended_refused && !d->silent && ext_pending);
    live(PAD_A, 31); assert(!ext_pending && !ext_off); out_rc = 0; event(0x19, PAD_A); run(1); connect_pad(PAD_A); run(0.1); assert(!ext_pending && outputs == 2);
    firmware_is(0x0672); s_ext_limit = no_long_input = true; connect_pad(PAD_A); run(0.1); assert(ext_pending); extended_guard_done(); assert(!ext_pending);
    for (int i = 0; i < 2; i++) { live(PAD_A, 5); event(0x19, PAD_A); run(2); connect_pad(PAD_A); }
    assert(ext_off && app_state() == 2);
    // No guard, no report
    firmware_is(0x0672); s_ext_limit = readonly_disk = true; connect_pad(PAD_A); live(PAD_A, 5); assert(!outputs && d->extended_refused);
    // Silent right after pairing: without the pairing fix a message says what to do, once. It is not a fault of Extended mode (Issue #161)
    for (int fw = 0; fw < 3; fw++) {
        firmware_is(fw ? 0x1200 : 0x0505); s_ext_limit = true; ps_notes = 0; s_refresh.active = fw == 2; connect_pad(PAD_A); event(0x1A, PAD_A); run(20);
        assert(ps_notes == (fw < 2) && !notes && !ext_off); event(0x19, PAD_A); run(2);
        connect_pad(PAD_A); live(PAD_A, 5); assert(ps_notes == (fw < 2) && d->extended_mode);
    }
    // Silent for another reason: no such message
    s_refresh.active = false; firmware_is(0x1200); s_ext_limit = true; ps_notes = 0; connect_pad(PAD_A); run(20); assert(d->silent && !ps_notes); event(0x19, PAD_A); run(2);
    pad_pid = 0; s_current_fw_bcd = 0x1402; no_long_input = false;
}

// The console stopped right after the first report below 9.00: Safe Mode at the next start, until the user chooses again
static void test_crash(void) {
    console = 0x06720001; s_current_fw_bcd = 0x0672; ext_pending = true;
    g_daemon_config.dualsense_bt_mode = 1; extended_refresh(); s_ext_limit = true;
    assert(ext_stopped && !ext_pending && s_ext_off && app_state() == 4 && notes == 1 && !extended_wanted());
    g_daemon_config.dualsense_bt_mode = 0; bt_driver_refresh_settings(); assert(!ext_stopped && app_state() == 0);
    g_daemon_config.dualsense_bt_mode = 1; bt_driver_refresh_settings(); assert(extended_wanted());
    puts("crash: OK");
}

int main(int argc, char **argv) {
    if (argc > 1) { test_crash(); return 0; }
    test_motion_drift();
    setvbuf(stdout, NULL, _IONBF, 0);
    g_daemon_config.dualsense_bt_mode = 1; g_daemon_config.trigger_threshold = 30; g_daemon_config.guide_action = 2;

    // Its user logs out of the PS4 (Issue #166): the virtual pad is given back at once and the controller turns off
    for (int fw = 0; fw < 3; fw++) { // it works, the kernel refuses it, and below 9.00 it is not asked
        restart(); s_current_fw_bcd = fw == 2 ? 0x0505 : 0x1250; offs = 0; off_rc = fw == 1 ? 0x802F020D : 0;
        connect_pad(PAD_A); connect_pad(PAD_B); stream(PAD_A, 2); stream(PAD_B, 1); assert(slots_open == 3 && slot_opens == 2);
        bt_driver_user_left(0); assert(slots_open == 2 && slot_closes == 1 && offs == (fw < 2) && (fw == 2 || turned_off == PAD_A));
        stream(PAD_A, 0.2); assert(slot_opens == 2); // what still arrives does not ask for a user again
        if (fw == 0) { event(0x19, PAD_A); run(5); assert(slots_open == 2 && slot_opens == 2); connect_pad(PAD_A); }
        else { press_ps(PAD_A); run(0.02); assert(slot_opens == 2); stream(PAD_A, 40); assert(slot_opens == 2); press_ps(PAD_A); run(0.02); } // it stays on until PS
        assert(slots_open == 3 && slot_opens == 3 && s_devices[0].connected && offs == (fw < 2));
        bt_driver_user_left(3); bt_driver_user_left(-1); assert(slots_open == 3);
        // Already off: only the virtual pad is released
        event(0x19, PAD_A); run(5); assert(slots_open == 3); offs = 0; bt_driver_user_left(0); assert(slots_open == 2 && !offs);
        connect_pad(PAD_A); assert(slots_open == 3);
    }
    // Below 9.00 it is asked where the commands of the driver are the same as on 9.00
    off_rc = 0; s_current_fw_bcd = 0x0505;
    for (int parts = 0; parts < 4; parts++) {
        s_ext_limit = parts & 1; s_le.same_commands = parts & 2;
        restart(); s_current_fw_bcd = 0x0505; offs = 0; connect_pad(PAD_A); stream(PAD_A, 1); assert(!off_pending);
        bt_driver_user_left(0); assert(!slots_open && offs == (parts == 3) && off_pending == (parts == 3));
    }
    run(2); assert(off_pending && !off_proven); run(2); assert(!off_pending && off_proven);
    event(0x19, PAD_A); run(1); connect_pad(PAD_A); stream(PAD_A, 1); assert(slots_open == 1); off_rc = 0x802F020D; s_older_off.works = false; readonly_disk = true;
    bt_driver_user_left(0); assert(offs == 1 && !slots_open); readonly_disk = false; // the guard cannot be written: it stays on
    run(2); press_ps(PAD_A); run(0.1); stream(PAD_A, 0.2); assert(slots_open == 1); s_ext_limit = s_le.same_commands = false; off_proven = false;
    off_rc = 0; s_current_fw_bcd = 0x1402;
    // Working controller: the virtual pad is there with the first report
    restart(); connect_pad(PAD_A); assert(slot_opens == 1); stream(PAD_A, 5);
    input(PAD_A, 127, 0x20); run(0.01); assert(last_pad.buttons == DS4_BUTTON_CROSS && s_devices[0].connected);

    // Silent after two reports, with the second 0x1A of Issue #152. After it is switched off, /dev/bt must stay open:
    // v1.2.5-beta5 opened it again, and the controller did not come back even after several minutes.
    restart(); connect_pad(PAD_A); run(0.05); event(0x1A, PAD_A); run(6);
    assert(s_devices[0].silent && count("no input for 3 s (reports=2, last_ev=0x1A") == 1 && count("event 0x1A") == 2);
    event(0x19, PAD_A); int before = sent; run(374);
    assert(opens == 1 && registered == 4 && slots_open == 1 && sent > before + 10000); // the virtual pad is held and fed
    connect_pad(PAD_A); input(PAD_A, 127, 0x20); run(0.01);
    assert(slot_opens == 1 && s_devices[0].vpad_slot == 0 && last_pad.buttons == DS4_BUTTON_CROSS);
    // Also when the driver had already given up (30 s). The held pad is released after ten minutes.
    restart(); connect_pad(PAD_A); run(40); assert(!s_devices[0].connected && slots_open == 1);
    event(0x19, PAD_A); run(601); assert(opens == 1 && !slots_open && !s_devices[0].address);

    // Reconnection fix: the reports stop for about 0.6 s after the connection, and a held button is released. Later it is not
    for (int on = 0; on < 2; on++) {
        g_daemon_config.dualsense_reconnect_fix = on; restart(); s_recon.active = on; connect_pad(PAD_A);
        for (int again = 0; again < 2; again++) {
            stream(PAD_A, 0.5); input(PAD_A, 127, 0x20); run(0.1); assert(last_pad.buttons == DS4_BUTTON_CROSS);
            run(0.1); assert(last_pad.buttons == (on ? 0 : DS4_BUTTON_CROSS));
            stream(PAD_A, 6); input(PAD_A, 127, 0x20); run(0.2); assert(last_pad.buttons == DS4_BUTTON_CROSS);
            event(0x19, PAD_A); run(35); assert(!s_devices[0].connected); connect_pad(PAD_A);
        }
        assert(slot_opens == 1); g_daemon_config.dualsense_reconnect_fix = 0;
    }

    // Two controllers: the silent one does not disturb the other
    restart(); connect_pad(PAD_B); stream(PAD_B, 3); connect_pad(PAD_A); stream(PAD_B, 6);
    event(0x19, PAD_A); stream(PAD_B, 3); assert(opens == 1 && slots_open == 3 && s_devices[0].connected && !s_devices[1].connected);

    // The PS4 is busy with another new pad (-16): the next report tries again
    restart(); open_rc = -16; connect_pad(PAD_A); assert(!slot_opens); open_rc = 0; stream(PAD_A, 0.1); assert(slot_opens == 1);

    // No virtual pad available: not at every report (it would also fill the log), and it still joins later
    restart(); open_rc = -1; connect_pad(PAD_A); slot_calls = 0; stream(PAD_A, 10); assert(slot_calls >= 3 && slot_calls <= 5);
    open_rc = 0; stream(PAD_A, 3); assert(slot_opens == 1);

    // Event log: every type but 0x1F, with a limit
    restart(); event(0x18, PAD_A); event(0x1B, PAD_A); run(0.01);
    assert(count("event 0x18 [1800000000000000053D9F56270C0000]") == 1 && count("event 0x1B") == 1);
    for (int i = 0; i < 500; i++) { event(0x1C, PAD_B); event(0x1F, PAD_B); run(0.02); }
    assert(count("event 0x1C") >= 8 && count("event 0x1C") <= 11 && !count("event 0x1F"));
    test_extras();
    test_extended();
    bt_driver_shutdown(); assert(!slots_open && !fd_open);
    puts("bt_reconnect: OK");
    return 0;
}
