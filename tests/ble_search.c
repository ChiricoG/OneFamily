// Linux host test for the search of Bluetooth Low Energy controllers (Issue #154). The kernel is an example: only the
// places, the size of the structure and the events come from the analysis of FW 9.00. On the other firmwares everything is moved, as it is between the
// firmwares that were compared. It cannot tell what a real console answers.
#include <assert.h>
#include <stdarg.h>
#include <sys/mman.h>
#include "../daemon/src/ble_search.c"

static uint64_t now = 1000000;
static uint8_t *image;
static uint8_t context[BLE_TABLE + BLE_WINDOW];
static uint32_t scan_at, lock_at, table_at, ctx_place, known_lock, unread_at;
static int code_reads;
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
bool bt_driver_kernel_code(uint32_t offset, uint8_t *data, uint32_t size) {
    assert(fw >= 0x0900 && offset >= BT_CODE_START && size <= 4096 && offset + size <= BT_CODE_END && there[2]); // with the crash guard
    code_reads++;
    if (unread_at >= offset && unread_at < offset + size) return false;
    memcpy(data, image + offset, size); return true;
}
void bt_driver_kernel_places(uint32_t *c, uint32_t *l) { *c = ctx_place; *l = known_lock; }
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
    assert(r->context == ctx_place && r->function == scan_at && r->lock == lock_at);
    assert(r->table_at + r->table_size <= sizeof context && (fw != 0x0900 || (r->table_at == BLE_TABLE && r->table_size == 16 * 0x50 + 4)));
    calls[r->what]++;
    // The code of the search is checked with its real bytes, and called through another place
    if (r->what == BLE_SCAN) { r->result = k_scan(r->scan); return 0; }
    int rc = ble_kernel_work(image, context, r);
    assert(!locked);
    return rc;
}

static void put32(uint8_t *c, uint8_t op, uint32_t value) { c[0] = op; memcpy(c + 1, &value, 4); }
static void jump(uint32_t from, uint8_t op, uint32_t to) { put32(image + from, op, to - (from + 5)); }
// The function that turns the search on, as described for FW 9.00: lock, copy, four commands, unlock
static void function(uint32_t at, uint32_t lock) {
    uint8_t *c = image + at;
    memset(c, 0x90, 0x1A0);
    memcpy(c, "\x55\x48\x89\xE5", 4);
    jump(at + 20, 0xE8, lock);
    put32(c + 60, 0xBA, 0x26); jump(at + 67, 0xE8, 0x5FFB30);
    put32(c + 0xEA, 0xBE, 0x200C); put32(c + 0x10F, 0xBE, 0x2009); put32(c + 0x149, 0xBE, 0x200B); put32(c + 0x16C, 0xBE, 0x200C);
    for (uint32_t i = 0xEA; i <= 0x16C; i += i == 0xEA ? 0x25 : i == 0x10F ? 0x3A : 0x23) jump(at + i + 0x10, 0xE8, lock - 0x4AA0);
    jump(at + 0x188, 0xE8, lock + BLE_UNLOCK);
}
// The other functions with the same commands, at the distances of FW 9.00
static void others(uint32_t at) {
    static const uint32_t PLACES[][2] = { { 0x5A3054, 0x200B }, { 0x5A4952, 0x200B }, { 0x5A3E46, 0x200C }, { 0x5A48DC, 0x200C }, { 0x5A5124, 0x200C }, { 0x5A898C, 0x200A }, { 0x5A8A21, 0x200A }, { 0x5A9051, 0x200D } };
    for (unsigned i = 0; i < sizeof PLACES / sizeof *PLACES; i++) put32(image + PLACES[i][0] - BLE_SCAN_OFF + at, 0xBE, PLACES[i][1]);
}
static void kernel(uint32_t firmware, uint32_t scan, uint32_t lock, uint32_t table) {
    memset(image + BT_CODE_START, 0x90, BT_CODE_END - BT_CODE_START);
    fw = firmware; scan_at = scan; lock_at = lock; table_at = table; ctx_place = 0x2612550; known_lock = 0; unread_at = 0;
    function(scan, lock); others(scan);
    stub(lock, k_lock); stub(lock + BLE_UNLOCK, k_unlock);
    memset(&s_places, 0, sizeof s_places); // as after a restart
}
static void event(uint8_t type, uint64_t address, int signal) {
    assert(queued < 64);
    uint8_t *e = queue[queued++];
    memset(e, 0, 16); e[0] = type; e[4] = (uint8_t)signal; memcpy(e + 8, &address, 8);
}
// An entry of the table, as the kernel writes it. The name comes in the answer, the rest in the data
static void raw(int n, uint64_t address, const char *data, int length, const char *answer, int answer_length) {
    struct BleEntry *e = (struct BleEntry *)(context + table_at) + n;
    memset(e, 0, sizeof *e); e->address = address; e->length = (uint8_t)length; e->answer_length = (uint8_t)answer_length;
    memcpy(e->data, data, length > 31 ? 31 : (size_t)length); memcpy(e->answer, answer, answer_length > 31 ? 31 : (size_t)answer_length);
}
static void next(uint32_t n) { memcpy(context + table_at + 16 * 0x50, &n, 4); }
static void entry(int n, uint64_t address, const char *name, uint16_t service, uint16_t appearance) {
    char data[31] = "\x02\x01\x06", answer[31]; int at = 3;
    if (appearance) { data[at] = 3; data[at + 1] = 0x19; memcpy(data + at + 2, &appearance, 2); at += 4; }
    if (service) { data[at] = 5; data[at + 1] = 3; data[at + 2] = 0x0A; data[at + 3] = 0x18; memcpy(data + at + 4, &service, 2); at += 6; }
    data[at] = 5; data[at + 1] = (char)0xFF; data[at + 2] = 6; at += 6;
    int length = (int)strlen(name); answer[0] = (char)(length + 1); answer[1] = 9; memcpy(answer + 2, name, (size_t)length);
    raw(n, address, data, at, answer, length ? length + 2 : 0);
}
static void run(double s) { for (uint64_t end = now + (uint64_t)(s * 1e6); now < end; now += 4000) ble_search_poll(now); }
static void ask(const char *text, int dir) { there[dir] = true; strcpy(files[dir], text); run(0.3); }
static void fresh(void) {
    memset(context, 0, sizeof context); memcpy(context + BLE_FEATURES, "\xFF\xF8\x8B\xFE\xDB\xFF\x7B\x87", 8); context[0] = 0x27;
    kernel(0x0900, BLE_SCAN_OFF, BLE_LOCK_OFF, BLE_TABLE); code_reads = 0; all_log[0] = 0; queued = 0; memset(calls, 0, sizeof calls); scan_on = scan_off = scan_rc = stop_rc = synced = 0;
    stuck = readonly_disk = no_bt = false; run(4); assert(!opened && !radio && !there[2]);
}
static BleSearchState st(void) { BleSearchState s; ble_search_app_state(&s); return s; }

#define LE(a) (0x1000000000000ULL | (a))
#define RANDOM_LE(a) (0x3000000000000ULL | (a))

int main(int argc, char **argv) {
    image = mmap(NULL, BT_CODE_END + 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(image != MAP_FAILED);
    if (argc > 1) { // the console stopped during the last search, and the request is still there
        there[2] = there[0] = true; strcpy(files[0], "4 start\n");
        run(10); assert(st().stopped && st().state == BLE_IDLE && !there[2] && !there[0] && !calls[0] && !calls[1]);
        fresh(); ask("5 start\n", 0); assert(!st().stopped && st().state == BLE_SEARCHING && scan_on == 1);
        puts("OK"); return 0;
    }

    // Nothing happens without a request
    fresh(); run(60); assert(!calls[0] && !calls[1] && !calls[2] && st().state == BLE_IDLE && !st().stopped);

    for (int dir = 0; dir < 2; dir++) {
        fresh();
        ask("7 start\n", dir); BleSearchState s = st();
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
        assert(strstr(all_log, "C403") && strstr(all_log, "1218") && strstr(all_log, "other device: 9 and 16 bytes, name of 14 characters, input device: no"));

        // Again: the old list is gone. Stop from the app
        ask("8 start\n", 0); assert(st().state == BLE_SEARCHING && st().id == 8 && !st().count && !st().others && scan_on == 2);
        ask("9 start\n", 0); assert(st().id == 9 && scan_on == 2);
        ask("9 stop\n", 1); assert(st().state == BLE_DONE && scan_off == 2 && !opened && !radio);
        ask("9 stop\n", 1); assert(scan_off == 2);
    }

    // More devices than the list can hold, and more controllers than the page
    fresh(); ask("1 start\n", 0);
    for (int i = 0; i < 90; i++) { event(0x10, LE(0x700000000000 + i), -60); if (i < 8) entry(i, LE(0x700000000000 + i), "Gamepad", 0x1812, 0); run(0.02); }
    run(1); assert(st().count == BLE_PADS && st().others == BLE_DEVICES - 8); ask("1 stop\n", 0); assert(strstr(all_log, "more devices than"));
    // Events without details, and a signal that cannot be recognized
    fresh(); ask("1 start\n", 0); event(0x10, LE(5), 3); run(1); ask("1 stop\n", 0); assert(st().others == 1 && strstr(all_log, "not where they were expected"));

    // The signal next to the address, and an event with an unknown layout: counted, and no value in the log
    fresh(); ask("1 start\n", 0); entry(2, LE(0x665544332211), "Test Gamepad", 0, 0);
    { uint8_t *e = queue[queued++]; memset(e, 0, 16); e[0] = 0x10; memcpy(e + 8, "\x11\x22\x33\x44\x55\x66", 6); e[14] = (uint8_t)-60; }
    run(1); assert(st().count == 1 && !strcmp(st().pads[0].name, "Test Gamepad") && st().pads[0].signal == 2); ask("1 stop\n", 0);
    assert(strstr(all_log, "first event: x0000000xxxxxxs0") && strstr(all_log, "unknown address, event ................") && !strstr(all_log, "112233") && !strstr(all_log, "665544"));
    // The same device in both events is one, normal Bluetooth is none
    fresh(); ask("1 start\n", 0); event(0x10, RANDOM_LE(0x77), -60); event(0x01, RANDOM_LE(0x77), -60); event(0x01, 0x78, -60); run(1); assert(st().others == 1); ask("1 stop\n", 0);

    // Not possible: nothing is called
    fresh(); fw = 0x0852; ask("2 start\n", 0); assert(st().state == BLE_FIRMWARE && st().id == 2 && !calls[0] && !calls[1] && !opened && !code_reads && !there[2]);
    fresh(); jump(scan_at + 20, 0xE8, lock_at + 16); ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1] && !opened && !there[2]);
    fresh(); image[scan_at + 61] = 0x27; ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1]);
    fresh(); image[scan_at] = 0; ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1]);
    fresh(); context[BLE_FEATURES + 4] &= ~0x40; ask("3 start\n", 0); assert(st().state == BLE_NO_CHIP && !calls[1] && !opened);
    fresh(); context[BLE_FEATURES] = 0; context[BLE_FEATURES + 1] = 0xAB; ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[1] && !strstr(all_log, "AB"));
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

    // FW 9.00: the known place is used, and the log says if the search finds the same
    fresh(); ask("1 start\n", 0); assert(st().state == BLE_SEARCHING && strstr(all_log, "this is the known place") && strstr(all_log, "function 0x5A8A50, lock 0x5AFF70, size +0x3C, commands +0xEA +0x10F +0x149 +0x16C") && strstr(all_log, "1 functions match, 3 uses"));
    int reads = code_reads; ask("1 stop\n", 0); ask("2 start\n", 0); assert(code_reads == reads); ask("2 stop\n", 0); // searched once
    fresh(); image[scan_at + 0x110] = 0; ask("1 start\n", 0); assert(st().state == BLE_SEARCHING && strstr(all_log, "not the known place")); ask("1 stop\n", 0);

    // Other firmwares: everything is somewhere else, also across the parts that are read
    static const uint32_t MOVED[][4] = { { 0x1250, 0x5A7710, 0x5A6B80, BLE_TABLE }, { 0x1001, 0x4E0800, 0x65F000, BLE_TABLE + 0x20 }, { 0x1352, 0x5B0F40, 0x5A6FF0, BLE_TABLE - 0x7F0 }, { 0x1402, 0x65FD00, 0x5A7B20, BLE_TABLE + 0x7F0 } };
    for (unsigned m = 0; m < 4; m++) for (int known = 0; known < 2; known++) {
        fresh(); kernel(MOVED[m][0], MOVED[m][1], MOVED[m][2], MOVED[m][3]); known_lock = known ? lock_at : 0;
        ask("1 start\n", 0); assert(st().state == BLE_SEARCHING && scan_on == 1 && !strstr(all_log, "known place"));
        assert(!strstr(all_log, "table at"));
        event(0x10, LE(0x5CBA37A1B2C3), -50); entry(0, LE(0x5CBA37A1B2C3), "Xbox Wireless Controller", 0x1812, 0x03C4); next(1); run(1);
        assert(st().count == 1 && !st().others);
        event(0x10, RANDOM_LE(0x5A1122334455), -50); entry(1, RANDOM_LE(0x5A1122334455), "Gianni", 0, 0); next(2); run(1);
        assert(st().count == 1 && !strcmp(st().pads[0].name, "Xbox Wireless Controller") && st().others == 1);
        event(0x10, LE(0x5CBA37A1B2C4), -50); entry(2, LE(0x5CBA37A1B2C4), "Gamepad", 0x1812, 0x03C4); next(3); run(1); assert(st().count == 2);
        for (int i = 0; i < 40; i++) { entry((3 + i) % 16, LE(0x100 + i), "Gianni", 0, 0); next((uint32_t)(4 + i) % 16); run(0.05); } // full, and the oldest are replaced
        assert(st().count == 2 && st().others == 1 && s_table == table_at);
        ask("1 stop\n", 0); assert(st().state == BLE_DONE && scan_off == 1 && !radio && !strstr(all_log, "Gianni") && !strstr(all_log, "5CBA37") && !strstr(all_log, "C3B2A1"));
        assert(!!strstr(all_log, "not the place of FW 9.00") == (table_at != BLE_TABLE));
    }
    // Each block of the search can cut the command in two
    for (uint32_t i = 0; i < 8; i++) { fresh(); kernel(0x1100, 0x5A5000, 0x5A6B80, BLE_TABLE); uint32_t cut = BT_CODE_START + 4092 * 200 - i; cut -= 0x149; scan_at = cut & ~15u; memset(image + 0x5A5000, 0x90, 0x1A0); function(scan_at, lock_at); memset(image + scan_at + 0x149, 0x90, 5); put32(image + cut + 0x149, 0xBE, 0x200B); ask("1 start\n", 0); assert(st().state == BLE_SEARCHING); ask("1 stop\n", 0); }
    // Something that is not a table: no details
    for (int wrong = 0; wrong < 7; wrong++) {
        fresh(); kernel(0x1100, 0x5A7710, 0x5A6B80, wrong & 1 ? BLE_TABLE : BLE_TABLE - 0x400); ask("1 start\n", 0); event(0x10, LE(9), -50);
        entry(0, LE(9), "Gamepad", 0, 0); entry(1, LE(10), "Gamepad", 0, 0); next(2);
        struct BleEntry *e = (struct BleEntry *)(context + table_at);
        switch (wrong) {
            case 0: next(3); break;
            case 1: next(0x12345); break;
            case 2: e[1].length = 32; break;
            case 3: e[1].answer_length = 200; break;
            case 4: e[1].address = 10; break;
            case 5: e[0].address = LE(11); break;
            case 6: e[4].address = LE(12); break;
        }
        run(1); assert(!st().count && st().others == 1); ask("1 stop\n", 0); assert(strstr(all_log, "not where they were expected"));
    }
    // Two places that can both be the table
    fresh(); kernel(0x1100, 0x5A7710, 0x5A6B80, BLE_TABLE - 0x7F0); ask("1 start\n", 0); event(0x10, LE(9), -50); entry(0, LE(9), "Gamepad", 0, 0); next(1);
    table_at = BLE_TABLE + 0x100; entry(0, LE(9), "Gamepad", 0, 0); next(1); run(1); assert(!st().count); ask("1 stop\n", 0);

    // What the parts say. Only the right type counts, and broken lengths end the reading
    static const struct { char data[40]; int length; char answer[40]; int answer_length; const char *name; } PARTS[] = {
        { "\x03\x03\x12\x18", 4, "", 0, "" }, { "\x03\x02\x12\x18\x03\x19\xC4\x03", 8, "", 0, "" },
        { "", 0, "\x08\x08" "Gamepad", 9, "Gamepad" }, { "\x08\x09" "Gamepad", 9, "\x05\x08" "Game", 6, "Gamepad" }, { "\x05\x08" "Game", 6, "\x08\x09" "GamePad", 9, "GamePad" },
        { "\x1E\x09" "Xbox Wireless Controller 12345", 31, "", 0, "Xbox Wireless Controller 1234" }, { "\x09\x09" "Gamepad\n", 10, "", 0, "Gamepad?" },
        // Not a controller
        { "\x03\xFF\x12\x18", 4, "", 0, NULL }, { "\x03\x16\x12\x18", 4, "", 0, NULL }, { "\x04\x03\x00\x12\x18", 5, "", 0, NULL }, { "\x08\xFF" "Gamepad", 9, "", 0, NULL },
        { "\x03\x03\x12\x18\x03\x19\xC2\x03", 8, "", 0, NULL }, { "\x03\x03\x12\x18", 4, "\x05\x09" "Anna", 6, NULL },
        { "\x09\x09" "Gamepad", 9, "", 0, NULL }, { "\x00\x03\x03\x12\x18", 5, "", 0, NULL }, { "\x03", 1, "\xFF", 1, NULL }, { "\x03\x03\x12\x18", 40, "", 0, NULL },
    };
    for (unsigned i = 0; i < sizeof PARTS / sizeof *PARTS; i++) {
        fresh(); ask("1 start\n", 0); event(0x10, LE(7), -50); raw(6, LE(7), PARTS[i].data, PARTS[i].length, PARTS[i].answer, PARTS[i].answer_length); run(1);
        assert(st().count == (PARTS[i].name != NULL) && st().count + st().others == 1 && (!PARTS[i].name || !strcmp(st().pads[0].name, PARTS[i].name)));
        ask("1 stop\n", 0); assert(!strstr(all_log, "Anna"));
    }

    // Anything different: nothing is called
    for (int wrong = 0; wrong < 14; wrong++) {
        fresh(); kernel(0x1300, 0x5A7710, 0x5A6B80, BLE_TABLE); known_lock = 0x5A6B80;
        uint8_t *c = image + scan_at;
        switch (wrong) {
            case 0: c[1] = 0x90; break;                                          // start
            case 1: c[60] = 0xB9; break;                                         // size
            case 2: c[61] = 0x27; break;
            case 3: c[0xEB] = 0x0D; break;                                       // commands
            case 4: c[0x110] = 0x0A; break;
            case 5: c[0x14A] = 0x0D; break;
            case 6: c[0x16D] = 0x0D; break;
            case 7: put32(c + 0x160, 0xBE, 0x200C); break;                       // twice
            case 8: jump(scan_at + 0x188, 0xE8, lock_at + 0x90); break;          // no unlock
            case 9: known_lock = 0x5A6BB0; break;                                // another lock
            case 10: function(0x5B7710, lock_at); break;                         // two functions
            case 11: ctx_place = 0; break;
            case 12: unread_at = 0x600000; break;
            case 13: jump(scan_at + 30, 0xE8, 0x5A0000); jump(scan_at + 0x180, 0xE9, 0x5A0080); known_lock = 0; break; // two locks
        }
        ask("1 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[0] && !calls[1] && !calls[2] && !opened && !there[2] && strstr(all_log, "nothing was called"));
        ask("2 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[0]);
    }
    puts("OK"); return 0;
}
