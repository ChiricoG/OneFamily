// Linux host test for the search of Bluetooth Low Energy controllers (Issue #154). The kernel is an example: only the
// places, the size of the structure and the events come from the analysis of FW 9.00. The layout of the table with the
// names is not known, so two different ones are tried. It cannot tell what a real console answers.
#include <assert.h>
#include <stdarg.h>
#include <sys/mman.h>
#include "../daemon/src/ble_search.c"

static uint64_t now = 1000000;
static uint8_t *image;
static uint8_t context[BLE_TABLE + BLE_ENTRIES * BLE_ENTRY];
static char files[3][32]; // the two requests and the crash guard
static bool there[3], stuck, readonly_disk, no_bt;
static uint32_t fw = 0x0900;
static int calls[3], scan_on, scan_off, scan_rc, stop_rc, locked, opened, synced;
static bool radio;                      // the chip is searching
static uint8_t queue[64][16];
static int queued;
static uint64_t mask;
static char all_log[1 << 16];

void daemon_log(int l, const char *f, ...) { char t[1024]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void bt_driver_app_state(AppLinkBluetooth *s) { s->fw_bcd = fw; }
static int file(const char *p) { return !strcmp(p, REQUEST[0]) ? 0 : !strcmp(p, REQUEST[1]) ? 1 : !strcmp(p, BLE_PENDING) ? 2 : -1; }
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { if (no_bt) return -1; opened++; return 20; }
    int f = file(p); assert(f >= 0);
    if (flags & 0x0200) { if (readonly_disk) return -30; there[f] = true; files[f][0] = 0; }
    return there[f] ? 10 + f : -2;
}
int daemon_sys_close(int fd) { if (fd >= 20) opened--; return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { if (fd == 20) { assert(n == 8); memcpy(&mask, b, 8); } return (int)n; }
int daemon_sys_unlink(const char *p) { int f = file(p); assert(f >= 0); if (!(stuck && f < 2)) there[f] = false; return 0; }
int daemon_sys_read(int fd, void *b, size_t n) {
    if (fd != 20) { strcpy(b, files[fd - 10]); return (int)strlen(b); }
    int c = queued < (int)n / 16 ? queued : (int)n / 16;
    memcpy(b, queue, (size_t)c * 16); memmove(queue, queue + c, (size_t)(queued - c) * 16); queued -= c;
    return c * 16;
}
long daemon_sys_call6(long n, long q, long change, long c, long d, long e, long f) { assert(n == SYS_KEVENT && q == 21); return change ? 0 : queued > 0; }

// The functions of the kernel
static int k_lock(void) { assert(!locked); locked = 1; return 0; }
static int k_unlock(int rc) { assert(locked && rc == 0); locked = 0; return 0; }
static int k_scan(const struct BleScan *s) {
    assert(k_lock() == 0); k_unlock(0); // takes the lock itself: it must be free
    for (int i = 0; i < 32; i++) assert(s->answer[i] == 0);
    assert(s->own_address == 0 && s->interval >= 4 && s->interval <= 0x4000 && s->window >= 4 && s->window <= s->interval);
    if (s->type == 0xFF) { scan_off++; if (!stop_rc) radio = false; return stop_rc; }
    assert(s->type == 1 && there[2] && !there[0] && !there[1] && synced && mask == 0x10002); // guard on the disk, request gone
    scan_on++; if (!scan_rc) radio = true;
    return scan_rc;
}
static void stub(uint32_t at, void *f) { uint8_t *c = image + at; c[0] = 0x48; c[1] = 0xB8; memcpy(c + 2, &f, 8); c[10] = 0xFF; c[11] = 0xE0; }
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    if (n == SYS_KQUEUE) { opened++; return 21; }
    assert(n == SYS_KEXEC && a == (long)ble_kernel);
    struct BleRequest *r = (struct BleRequest *)b;
    calls[r->what]++;
    // The code of the search is checked with its real bytes, and called through another place
    if (r->what == BLE_SCAN) { r->result = k_scan(r->scan); return 0; }
    int rc = ble_kernel_work(image, context, r);
    assert(!locked);
    return rc;
}

static void code(uint32_t call, uint8_t size) {
    uint8_t *c = image + BLE_SCAN_OFF;
    memset(c, 0x90, BLE_CODE + 8);
    memcpy(c, "\x55\x48\x89\xE5", 4);
    uint32_t rel = call - (BLE_SCAN_OFF + 20 + 5);
    c[20] = 0xE8; memcpy(c + 21, &rel, 4);
    c[60] = 0xBA; c[61] = size; c[62] = c[63] = c[64] = 0;
}
static void event(uint8_t type, uint64_t address, int signal) {
    assert(queued < 64);
    uint8_t *e = queue[queued++];
    memset(e, 0, 16); e[0] = type; e[4] = (uint8_t)signal; memcpy(e + 8, &address, 8);
}
static int layout;
static void entry(int n, uint64_t address, const char *name, uint16_t service, uint16_t appearance) {
    uint8_t *e = context + BLE_TABLE + n * BLE_ENTRY;
    memset(e, 0, BLE_ENTRY);
    if (layout == 0) { memcpy(e, &address, 8); e[8] = 6; memcpy(e + 10, &service, 2); memcpy(e + 12, &appearance, 2); strcpy((char *)e + 16, name); }
    else { strcpy((char *)e + 1, name); memcpy(e + 0x24, &appearance, 2); memcpy(e + 0x27, &service, 2); for (int i = 0; i < 6; i++) e[0x40 + i] = (uint8_t)(address >> 8 * (5 - i)); }
}
static void run(double s) { for (uint64_t end = now + (uint64_t)(s * 1e6); now < end; now += 4000) ble_search_poll(now); }
static void ask(const char *text, int dir) { there[dir] = true; strcpy(files[dir], text); run(0.3); }
static void fresh(void) {
    memset(context, 0, sizeof context); memcpy(context + BLE_FEATURES, "\xFF\xF8\x8B\xFE\xDB\xFF\x7B\x87", 8); context[0] = 0x27;
    code(BLE_LOCK_OFF, 0x26); all_log[0] = 0; queued = 0; memset(calls, 0, sizeof calls); scan_on = scan_off = scan_rc = stop_rc = synced = 0;
    fw = 0x0900; stuck = readonly_disk = no_bt = false; run(4); assert(!opened && !radio && !there[2]);
}
static BleSearchState st(void) { BleSearchState s; ble_search_app_state(&s); return s; }

#define LE(a) (0x1000000000000ULL | (a))
#define RANDOM_LE(a) (0x3000000000000ULL | (a))

int main(int argc, char **argv) {
    image = mmap(NULL, BLE_UNLOCK_OFF + 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(image != MAP_FAILED);
    stub(BLE_LOCK_OFF, k_lock); stub(BLE_UNLOCK_OFF, k_unlock);
    if (argc > 1) { // the console stopped during the last search, and the request is still there
        there[2] = there[0] = true; strcpy(files[0], "4 start\n");
        run(10); assert(st().stopped && st().state == BLE_IDLE && !there[2] && !there[0] && !calls[0] && !calls[1]);
        fresh(); ask("5 start\n", 0); assert(!st().stopped && st().state == BLE_SEARCHING && scan_on == 1);
        puts("OK"); return 0;
    }

    // Nothing happens without a request
    fresh(); run(60); assert(!calls[0] && !calls[1] && !calls[2] && st().state == BLE_IDLE && !st().stopped);

    for (layout = 0; layout < 2; layout++) {
        fresh();
        ask("7 start\n", layout); BleSearchState s = st();
        assert(s.state == BLE_SEARCHING && s.id == 7 && s.seconds == 30 && scan_on == 1 && !scan_off && radio && opened == 2 && there[2] && s.count == 0);
        run(1); assert(st().seconds == 29);
        // An Xbox controller, one without a name, a phone, a watch, a keyboard and a mouse. The last address is not Low Energy
        const uint64_t XBOX = LE(0x5CBA37A1B2C3), NONAME = RANDOM_LE(0x45DE12345678), PHONE = RANDOM_LE(0x5A1122334455), WATCH = LE(0xA0B1C2D3E4F5), KEYS = LE(0x112233AABBCC), MOUSE = LE(0x112233AABBCD);
        entry(0, PHONE, "Gianni's phone", 0, 0); entry(3, XBOX, "", 0x1812, 0x03C4); entry(4, KEYS, "Desk of Anna", 0x1812, 0x03C1);
        entry(9, NONAME, "", 0x1812, 0); entry(15, MOUSE, "", 0x1812, 0x03C2);
        event(0x10, XBOX, -72); event(0x10, PHONE, -50); event(0x10, NONAME, -85); event(0x10, WATCH, -90); event(0x10, KEYS, -40); event(0x01, MOUSE, -40);
        event(0x01, 0xA0AB51C2D3E4, -40); event(0x18, XBOX, -10);
        run(1); s = st(); assert(s.count == 2 && s.others == 4 && !s.pads[0].name[0] && s.pads[0].signal == 2 && s.pads[1].signal == 1);
        entry(3, XBOX, "Xbox Wireless Controller", 0x1812, 0x03C4); event(0x10, XBOX, -55); event(0x10, XBOX, -80);
        run(1); s = st(); assert(!strcmp(s.pads[0].name, "Xbox Wireless Controller") && s.pads[0].signal == 3 && s.count == 2 && s.others == 4);
        entry(3, PHONE, "Gianni's phone", 0, 0); run(1); assert(!strcmp(st().pads[0].name, "Xbox Wireless Controller")); // pushed out of the table
        run(23); assert(st().state == BLE_SEARCHING && there[2]);
        run(4); s = st(); assert(s.state == BLE_DONE && s.count == 2 && s.others == 4 && scan_off == 1 && !radio && !opened && s.seconds == 0);
        assert(there[2]); run(3); assert(!there[2]); // the crash guard goes 3 s after the end
        // Nobody else is named, no address is written, and the details of the controllers are there
        static const char *const SECRET[] = { "Gianni", "Anna", "5CBA37", "C3B2A1", "45DE12", "785634", "5A1122", "554433", "A0B1C2", "F5E4D3", "112233", "CCBBAA", "A0AB51" };
        for (unsigned i = 0; i < sizeof SECRET / sizeof *SECRET; i++) assert(!strstr(all_log, SECRET[i]));
        assert(strstr(all_log, "2 controllers, 4 other devices, 8 reports, details of 5 devices") && strstr(all_log, "controller: Xbox Wireless Controller, signal -55, public address"));
        assert(strstr(all_log, "C403") && strstr(all_log, "1218") && strstr(all_log, layout ? "address at +0x40, text at +0x01, 14 characters, input device: no" : "address at +0x00, text at +0x10, 14 characters, input device: no"));

        // Again: the old list is gone. Stop from the app
        ask("8 start\n", 0); assert(st().state == BLE_SEARCHING && st().id == 8 && !st().count && !st().others && scan_on == 2);
        ask("9 start\n", 0); assert(st().id == 9 && scan_on == 2);
        ask("9 stop\n", 1); assert(st().state == BLE_DONE && scan_off == 2 && !opened && !radio);
        ask("9 stop\n", 1); assert(scan_off == 2);
    }

    // More devices than the list can hold, and more controllers than the page
    layout = 0; fresh(); ask("1 start\n", 0);
    for (int i = 0; i < 90; i++) { event(0x10, LE(0x700000000000 + i), -60); if (i < 8) entry(i, LE(0x700000000000 + i), "Gamepad", 0x1812, 0); run(0.02); }
    run(1); assert(st().count == BLE_PADS && st().others == BLE_DEVICES - 8); ask("1 stop\n", 0); assert(strstr(all_log, "more devices than"));
    // Events without details, and a signal that cannot be recognized
    fresh(); ask("1 start\n", 0); event(0x10, LE(5), 3); run(1); ask("1 stop\n", 0); assert(st().others == 1 && strstr(all_log, "not where they were expected"));

    // The signal next to the address, and an event with an unknown layout: counted, and no value in the log
    fresh(); ask("1 start\n", 0); entry(2, 0x665544332211, "Test Gamepad", 0, 0);
    { uint8_t *e = queue[queued++]; memset(e, 0, 16); e[0] = 0x10; memcpy(e + 8, "\x11\x22\x33\x44\x55\x66", 6); e[14] = (uint8_t)-60; }
    run(1); assert(st().count == 1 && !strcmp(st().pads[0].name, "Test Gamepad") && st().pads[0].signal == 2); ask("1 stop\n", 0);
    assert(strstr(all_log, "first event: x0000000xxxxxxs0") && strstr(all_log, "unknown address, event ................") && !strstr(all_log, "112233") && !strstr(all_log, "665544"));
    // The same device in both events is one, normal Bluetooth is none
    fresh(); ask("1 start\n", 0); event(0x10, RANDOM_LE(0x77), -60); event(0x01, RANDOM_LE(0x77), -60); event(0x01, 0x78, -60); run(1); assert(st().others == 1); ask("1 stop\n", 0);

    // Not possible: nothing is called
    fresh(); fw = 0x1100; ask("2 start\n", 0); assert(st().state == BLE_FIRMWARE && st().id == 2 && !calls[0] && !calls[1] && !opened);
    fresh(); code(BLE_LOCK_OFF + 16, 0x26); ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1] && !opened && !there[2]);
    fresh(); code(BLE_LOCK_OFF, 0x27); ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1]);
    fresh(); image[BLE_SCAN_OFF] = 0; ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1]);
    fresh(); context[BLE_FEATURES + 4] &= ~0x40; ask("3 start\n", 0); assert(st().state == BLE_NO_CHIP && !calls[1] && !opened);
    fresh(); no_bt = true; ask("3 start\n", 0); assert(st().state == BLE_FAILED && !calls[1] && !opened);
    fresh(); readonly_disk = true; ask("3 start\n", 0); assert(st().state == BLE_FAILED && !calls[1] && !opened);
    fresh(); stuck = true; ask("3 start\n", 0); assert(!calls[0] && !calls[1]); int length = (int)strlen(all_log); run(20); assert(strstr(all_log, "cannot be deleted") && length == (int)strlen(all_log)); // said once
    stuck = false; run(1); assert(!calls[0]); there[0] = there[1] = false; s_no_requests = false;
    fresh(); ask("half", 0); assert(there[0] && !calls[0]); there[0] = false;
    fresh(); scan_rc = 22; ask("3 start\n", 0); assert(st().state == BLE_FAILED && scan_on == 1 && !scan_off && !opened); run(4); assert(!there[2]);

    // The kernel does not end it: tried again, and no new search meanwhile
    fresh(); ask("4 start\n", 0); stop_rc = 5; ask("4 stop\n", 0); assert(st().state == BLE_DONE && radio && there[2]);
    ask("5 start\n", 0); assert(st().state == BLE_FAILED && scan_on == 1); stop_rc = 0; run(2); assert(!radio && scan_off == 2); run(4); assert(!there[2] && scan_off == 2);
    fresh(); ask("4 start\n", 0); stop_rc = 5; ask("4 stop\n", 0); run(20); assert(scan_off == 5 && !there[2]); radio = false;

    // A long pause: Rest Mode, or OneFamily was blocked and the chip still searches. Not at once, but always ended
    fresh(); ask("6 start\n", 0); now += 60000000; run(1); assert(st().state == BLE_DONE && !scan_off && !opened && there[2]); run(2); assert(!radio && scan_off == 1); run(4); assert(!there[2] && scan_off == 1);
    fresh(); ask("6 start\n", 0); stop_rc = 5; ask("6 stop\n", 0); now += 60000000; stop_rc = 0; run(4); assert(!radio && scan_off == 2 && !there[2]);
    // OneFamily is closed
    fresh(); ask("6 start\n", 0); ble_search_shutdown(); assert(!radio && scan_off == 1 && !opened && !there[2]);
    puts("OK"); return 0;
}
