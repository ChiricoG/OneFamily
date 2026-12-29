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
static uint64_t now = 1000000, opened_at;
static uint8_t events[64][16];
static struct { uint64_t address; uint8_t data[12]; } reports[64];
static int event_count, report_count, fd_open, opens, registered, slots_open, slot_opens, slot_closes, open_rc, bt_fail, sent;
static OrbisPadData last_pad;
static char all_log[1 << 18];

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); if (strlen(all_log) + strlen(t) + 2 < sizeof all_log) { strcat(all_log, t); strcat(all_log, "\n"); } if (getenv("VERBOSE")) printf("[%7.3f] %s\n", now / 1e6, t); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
int daemon_sys_open(const char *p, int flags, int mode) {
    if (strcmp(p, "/dev/bt")) return -1;
    opens++; if (bt_fail) return -1;
    assert(!fd_open); fd_open = 1; event_count = report_count = 0; return 3;
}
int daemon_sys_close(int fd) { if (fd == 3) { assert(fd_open && !registered); fd_open = 0; } return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { assert(fd == 3 && fd_open); int c = event_count * 16; memcpy(b, events, c); event_count = 0; return c ? c : -35; }
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { assert(fd_open); return e ? event_count > 0 : 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = 0x14020001; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d) {}
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return s + 1; }
void vpad_reactivate_slot(int s) { assert(slots_open >> s & 1); }
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) {
    if (open_rc) return open_rc;
    for (int i = 0; i < 4; i++) if (!(slots_open >> i & 1)) { slots_open |= 1 << i; *slot = i; slot_opens++; opened_at = now; return 0; }
    return -1;
}
int vpad_send_data_slot(int s, const OrbisPadData *d) { assert(slots_open >> s & 1); last_pad = *d; sent++; return 0; }
void vpad_slot_close(int s) { assert(slots_open >> s & 1); slots_open &= ~(1 << s); slot_closes++; }
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC || n == SYS_FSYNC) return 0;
    if (n == SYS_KQUEUE) return 4;
    if (n == SYS_KEXEC) return 0;
    assert(n == SYS_IOCTL && a == 3 && fd_open);
    if (b == 0x8004622BL) { registered++; return 0; }
    if (b == 0x8004622CL) { registered--; return 0; }
    assert(b == 0x80206233L);
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    for (int i = 0; i < report_count; i++) if (reports[i].address == r->address) {
        memcpy(r->d, reports[i].data, 12); memmove(reports + i, reports + i + 1, (--report_count - i) * sizeof *reports); return 12;
    }
    return 0;
}

static void event(int type, uint64_t a) { uint8_t *e = events[event_count++]; memset(e, 0, 16); e[0] = type; memcpy(e + 8, &a, 8); }
static void input(uint64_t a, int x, int buttons) { // 0x01 report: length, 0xA1, id, four sticks, D-pad + face, shoulders, PS, L2, R2
    uint8_t d[12] = { 10, 0xA1, 0x01, x, 128, 128, 128, 8 | buttons, 0, 0, 0, 0 };
    reports[report_count].address = a; memcpy(reports[report_count++].data, d, 12); event(0x1F, a);
}
static void run(double s) { for (uint64_t end = now + (uint64_t)(s * 1e6); now < end; now += 4000) bt_driver_poll_step(); }
static void stream(uint64_t a, double s) { for (int i = 0; i < s * 50; i++) { input(a, 120 + i % 16, 0); run(0.02); } }
static void connect_pad(uint64_t a) { event(0x18, a); run(0.19); input(a, 127, 0); run(0.02); input(a, 126, 0); event(0x1A, a); run(0.01); }
static int count(const char *t) { int n = 0; for (const char *p = all_log; (p = strstr(p, t)); p++) n++; return n; }
static void restart(void) {
    bt_driver_shutdown(); assert(!fd_open && !registered && !slots_open);
    all_log[0] = 0; opens = slot_opens = slot_closes = 0; open_rc = bt_fail = 0;
    assert(bt_driver_init() == 0 && registered == 5);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    g_daemon_config.dualsense_bt_mode = 1; g_daemon_config.trigger_threshold = 30; g_daemon_config.guide_action = 2;

    // New controller: the virtual pad waits for one second after the kernel has finished, then the buttons work
    restart(); connect_pad(PAD_A); uint64_t ready = now;
    stream(PAD_A, 0.9); assert(!slot_opens && !sent);
    stream(PAD_A, 0.3); assert(slot_opens == 1 && opened_at - ready > 900000 && opened_at - ready < 1100000);
    input(PAD_A, 127, 0x20); run(0.01); assert(last_pad.buttons == DS4_BUTTON_CROSS);
    stream(PAD_A, 5); assert(opens == 1 && s_devices[0].connected);
    // A working controller that is switched off never reopens /dev/bt
    event(0x19, PAD_A); run(30); assert(opens == 1 && slots_open == 1);
    // Back again: same virtual pad, without waiting
    connect_pad(PAD_A); assert(s_devices[0].connected && slot_opens == 1);

    // Silent after two reports (Issue #152): the pad is still created, so the app can show the problem
    restart(); connect_pad(PAD_A); run(2); assert(slot_opens == 1 && s_devices[0].connected);
    run(4); assert(s_devices[0].silent && count("no input for 3 s (reports=2") == 1);
    // Switched off: reopened once, the virtual pad is kept and fed, and the next connection uses it
    event(0x19, PAD_A); run(0.4); assert(opens == 1);
    run(0.2); assert(opens == 2 && registered == 5 && slots_open == 1 && !slot_closes);
    int before = sent; run(20); assert(opens == 2 && sent > before + 1000);
    connect_pad(PAD_A); input(PAD_A, 127, 0x20); run(0.01);
    assert(slot_opens == 1 && s_devices[0].connected && s_devices[0].vpad_slot == 0 && last_pad.buttons == DS4_BUTTON_CROSS);
    // Also when the driver had already given up (30 s), and more than once
    restart(); connect_pad(PAD_A); run(40); assert(!s_devices[0].connected);
    event(0x19, PAD_A); run(1); assert(opens == 2 && slots_open == 1);
    connect_pad(PAD_A); run(5); event(0x19, PAD_A); run(1); assert(opens == 3 && slots_open == 1);
    // The held pad is released after the usual ten minutes
    run(601); assert(!slots_open && !s_devices[0].address);

    // Reconnected before the reopening: it is cancelled
    restart(); connect_pad(PAD_A); run(5); event(0x19, PAD_A); run(0.2); connect_pad(PAD_A); stream(PAD_A, 3); assert(opens == 1 && s_devices[0].connected);
    // Another DualSense is in use: nothing may disturb it
    restart(); connect_pad(PAD_B); stream(PAD_B, 2); connect_pad(PAD_A); stream(PAD_B, 6);
    assert(slots_open == 3); event(0x19, PAD_A); stream(PAD_B, 3); assert(opens == 1 && s_devices[0].connected);
    // Another DualSense is switched off and holds its slot: both are kept
    event(0x19, PAD_B); run(1); connect_pad(PAD_A); run(5); event(0x19, PAD_A); run(1);
    assert(opens == 2 && slots_open == 3 && s_devices[0].address == PAD_B && s_devices[1].address == PAD_A);

    // Switched off while waiting: no virtual pad, and a clean start the next time
    restart(); connect_pad(PAD_A); run(0.3); event(0x19, PAD_A); run(3); assert(!slot_opens && opens == 1);
    connect_pad(PAD_A); stream(PAD_A, 1.2); assert(slot_opens == 1);
    // The PS4 is busy with another new pad (-16): tried again without another report
    restart(); open_rc = -16; connect_pad(PAD_A); run(3); assert(!slot_opens); open_rc = 0; run(0.6); assert(slot_opens == 1);
    // All pads taken: tried twice a second, not at every step
    restart(); open_rc = -1; connect_pad(PAD_A); run(11); assert(count("no virtual pad slot") >= 15 && count("no virtual pad slot") <= 25);

    // /dev/bt does not open again: the pad is released, then the usual retries
    restart(); connect_pad(PAD_A); run(5); event(0x19, PAD_A); bt_fail = 1; run(1); assert(opens == 2 && !slots_open && slot_closes == 1);
    bt_fail = 0; run(4); assert(opens == 3 && s_bt_running); connect_pad(PAD_A); stream(PAD_A, 2); assert(slot_opens == 2);

    // Event log: every type but 0x1F, with a limit
    restart(); event(0x18, PAD_A); event(0x1B, PAD_A); run(0.01);
    assert(count("event 0x18 [1800000000000000053D9F56270C0000]") == 1 && count("event 0x1B") == 1);
    for (int i = 0; i < 500; i++) { event(0x1C, PAD_B); event(0x1F, PAD_B); run(0.02); }
    assert(count("event 0x1C") >= 8 && count("event 0x1C") <= 11 && !count("event 0x1F"));
    bt_driver_shutdown(); assert(!slots_open && !fd_open);
    puts("bt_reconnect: OK");
    return 0;
}
