// Linux host test for the search and the connection of Bluetooth Low Energy controllers (Issue #154). The Bluetooth driver
// is an example: its commands, events, errors and the table come from the analysis of FW 9.00. It cannot tell what a real
// console and a real controller answer.
#include <assert.h>
#include <stdarg.h>
#include "../daemon/src/ble_search.c"

static uint64_t now = 1000000;
static uint8_t context[BLE_TABLE + BLE_WINDOW];
static uint32_t table_at, ctx_place;
static char files[3][32]; // the two requests and the crash guard
static bool there[3], stuck, readonly_disk, no_bt;
static uint32_t fw = 0x0900, older_table; // older_table: what bt_driver.c found below 9.00, 0 = not as on 9.00
static int copies, copy_rc; static bool no_context;
static int calls[2], scan_on, scan_off, scan_rc, stop_rc, opened, synced;
static int brand = -1, slot = -1, asks, forgets, cuts, busy, connect_rc[2];
static bool guard_ok = true, guarded;
#define SERIES 0x15CBA37A1B2C3ULL
static bool radio;                      // the chip is searching
static uint8_t queue[64][16];
static int queued;
static uint64_t mask;
static char all_log[1 << 16];

void daemon_log(int l, const char *f, ...) { char t[1024]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void bt_driver_kernel_places(uint32_t *c, uint32_t *l) { *c = ctx_place; *l = 0; }
bool bt_driver_low_energy_older(void) { return fw < 0x0900 && older_table; }
uint32_t bt_driver_low_energy_table(void) { return older_table; }
uint32_t bt_driver_kernel_copyout(void) { return fw < 0x0900 ? 0x1EA630 : 0; }
// copyout(): the context is at this address of the kernel, and nothing after the table can be read
#define KERNEL_AT 0xFFFF9A0012345000ULL
static int kernel_copy(const void *from, void *to, uint64_t size) {
    uint64_t at = (uint64_t)from, value = no_context ? 0 : KERNEL_AT;
    copies++; if (copy_rc) return copy_rc;
    if (at == 0xFFFFFFFF80000000ULL + ctx_place) { assert(size == 8); memcpy(to, &value, 8); return 0; }
    assert(at >= KERNEL_AT); at -= KERNEL_AT;
    if (at + size > older_table + 16 * 0x50 + 4) return 14;
    memcpy(to, context + at, size); return 0;
}
int bt_driver_low_energy_state(void) { return brand; }
bool bt_driver_low_energy_guard(void) { if (guard_ok) guarded = true; return guard_ok; }
int bt_driver_slot_of(uint64_t address) { assert(address == SERIES); return slot; }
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

// The Bluetooth driver
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    if (n == SYS_KQUEUE) { opened++; return 21; }
    if (n == SYS_KEXEC) {
        assert(a == (long)ble_kernel && there[2]);
        struct BleRequest *r = (struct BleRequest *)b;
        assert(r->context == ctx_place && r->table_at + r->table_size <= sizeof context && (fw > 0x0900 || (r->table_at == (fw < 0x0900 ? older_table : BLE_TABLE) && r->table_size == 16 * 0x50 + 4)) && !!r->copyout == (fw < 0x0900));
        calls[r->what]++;
        return r->copyout ? ble_kernel_copy(kernel_copy, (const uint8_t *)(0xFFFFFFFF80000000ULL + r->context), r) : ble_kernel_work(context, r);
    }
    assert(n == SYS_IOCTL && a == 20 && opened == 2);
    if (b == 0x20046205) { scan_off++; assert(!c); if (!stop_rc) radio = false; return stop_rc; }
    assert(there[2] && !there[0] && !there[1] && synced); // guard on the disk, request gone
    if (b == 0x20046204) { scan_on++; assert(!c && mask == 0x10006); if (!scan_rc) radio = true; return scan_rc; }
    uint64_t address; memcpy(&address, (void *)c, 8);
    assert(address == SERIES && mask == 0x4060 && !radio);
    if (b == 0x80086202) { forgets++; return 0; }
    if (b == 0x8008620B) { cuts++; return 0; }
    assert(b == 0x8008620A && brand == 1 && guarded);
    if (busy) { busy--; return (int)0x802F0204; }
    return connect_rc[asks++ > 0];
}

static void event(uint8_t type, uint64_t address, int signal) {
    assert(queued < 64);
    uint8_t *e = queue[queued++];
    memset(e, 0, 16); e[0] = type; e[1] = (uint8_t)signal; memcpy(e + 8, &address, 8);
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
    fw = 0x0900; ctx_place = 0x2613DB0; table_at = BLE_TABLE; older_table = 0; copies = copy_rc = 0; no_context = false;
    all_log[0] = 0; queued = 0; memset(calls, 0, sizeof calls); scan_on = scan_off = scan_rc = stop_rc = synced = 0;
    brand = slot = -1; asks = forgets = cuts = busy = connect_rc[0] = connect_rc[1] = 0; guard_ok = true; guarded = false;
    stuck = readonly_disk = no_bt = false; run(4); assert(!opened && !radio && !there[2]);
}
static BleSearchState st(void) { BleSearchState s; ble_search_app_state(&s); return s; }

#define LE(a) (0x1000000000000ULL | (a))
#define RANDOM_LE(a) (0x3000000000000ULL | (a))

// What the driver tells about a connection: number, status, value
static void answer(int type, int status, uint32_t value) { event((uint8_t)type, SERIES, status); memcpy(queue[queued - 1] + 4, &value, 4); }
static void found(void) {
    fresh(); ask("1 start\n", 0); event(0x10, RANDOM_LE(0x5A1122334455), -50); event(0x10, SERIES, -50); entry(0, SERIES, "Xbox Wireless Controller", 0x1812, 0x03C4); run(0.5);
    assert(st().count == 1 && st().pads[0].can_connect && st().pads[0].pick == 2);
}
static void connect(void) { found(); brand = 1; ask("2 connect 2\n", 0); assert(st().link == BLE_LINK_CONNECT && !st().link_error && asks == 1 && st().state == BLE_DONE && !radio && there[2] && st().id == 2); }
static void failed(int step, int error) {
    BleSearchState s = st(); assert(s.link == step && s.link_error == error && !opened && s.seconds == 0 && s.slot == -1);
    run(4); assert(!there[2] && !strstr(all_log, "5CBA37") && !strstr(all_log, "C3B2A1")); // the guard is gone, and no address in the log
}

static void test_connection(void) {
    // Everything works. The brand is turned on a moment later, and the driver is busy with the end of the search
    found(); busy = 3; ask("2 connect 2\n", 0); assert(st().link == BLE_LINK_CONNECT && !asks && st().state == BLE_DONE && scan_off == 1); run(2); assert(!asks && st().seconds == 8);
    brand = 1; run(1.5); assert(asks == 1 && !busy && guarded && there[2]);
    event(0x05, LE(0x99), 0); answer(0x06, 0, 0); queue[1][8] ^= 1; run(3); assert(st().link == BLE_LINK_CONNECT && st().seconds > 20); // of others
    answer(0x05, 0, 0x508); run(0.1); assert(st().link == BLE_LINK_SAVE && !st().link_error); answer(0x0E, 0, 0); run(0.1); assert(st().link == BLE_LINK_BUTTONS && !st().unsaved);
    run(20); assert(st().link == BLE_LINK_BUTTONS && there[2] && opened == 2); slot = 1; run(0.1);
    assert(st().link == BLE_LINK_DONE && !st().link_error && st().slot == 1 && !st().unsaved && !opened && !cuts && !forgets && there[2]); run(4); assert(!there[2] && !strstr(all_log, "5CBA37"));
    ask("2 stop\n", 0); assert(st().link == BLE_LINK_DONE && !cuts); // it stays connected
    ask("3 start\n", 0); assert(st().state == BLE_SEARCHING && !st().link); ask("3 stop\n", 0);
    // The keys are not saved: it works anyway, and the app says it
    connect(); answer(0x05, 0, 0x508); slot = 0; run(1); assert(st().link == BLE_LINK_SAVE); run(5); assert(st().link == BLE_LINK_DONE && st().unsaved && st().slot == 0);
    // Connected by the PS4 itself, without the events
    found(); slot = 2; ask("2 connect 2\n", 0); run(0.1); assert(st().link == BLE_LINK_DONE && st().slot == 2 && !asks);

    connect(); answer(0x05, 4, 0); run(0.1); assert(!forgets && cuts == 1); failed(BLE_LINK_CONNECT, BLE_ERROR_NO_ANSWER);
    connect(); run(31); failed(BLE_LINK_CONNECT, BLE_ERROR_NO_ANSWER); assert(cuts == 1);
    connect(); answer(0x05, 0xFF, 0x802F3403); run(0.1); assert(!forgets); failed(BLE_LINK_CONNECT, BLE_ERROR_MODEL);
    connect(); answer(0x05, 0xFF, 0x802F3401); run(0.1); failed(BLE_LINK_CONNECT, BLE_ERROR_FULL);
    connect(); answer(0x05, 0, 1); answer(0x0E, 0, 0); run(1); run(61); failed(BLE_LINK_BUTTONS, BLE_ERROR_NO_BUTTON); assert(cuts == 1);
    connect(); answer(0x05, 0, 1); answer(0x0E, 0, 0); run(1); answer(0x06, 0, 0); run(1); failed(BLE_LINK_BUTTONS, BLE_ERROR_LOST);
    // An old pairing: forgotten, and tried once more. The events of the first try do not count for the second
    connect(); answer(0x05, 0xFF, 0x802F3105); answer(0x06, 0, 0); run(0.5); assert(asks == 1 && !forgets && !st().link_error); answer(0x06, 0, 0); run(1.5); assert(asks == 2 && forgets == 1 && !st().link_error);
    answer(0x05, 0, 1); answer(0x0E, 0, 0); slot = 0; run(1); assert(st().link == BLE_LINK_DONE && forgets == 1);
    connect(); answer(0x06, 0, 0); run(2); assert(asks == 2 && forgets == 1); answer(0x05, 0xFF, 0x802F3105); run(1); failed(BLE_LINK_CONNECT, BLE_ERROR_REFUSED); assert(asks == 2 && forgets == 1);
    found(); brand = 1; connect_rc[0] = (int)0x802F0203; ask("2 connect 2\n", 0); run(2); assert(asks == 2 && forgets == 1 && !st().link_error); ask("2 stop\n", 0); assert(cuts == 1); failed(BLE_LINK_CONNECT, BLE_ERROR_CANCELLED);
    found(); brand = 1; connect_rc[0] = connect_rc[1] = (int)0x802F0203; ask("2 connect 2\n", 0); run(3); assert(asks == 2 && !cuts); failed(BLE_LINK_CONNECT, BLE_ERROR_REFUSED);
    found(); brand = 1; connect_rc[0] = (int)0x802F0209; ask("2 connect 2\n", 0); assert(asks == 1); failed(BLE_LINK_CONNECT, BLE_ERROR_FULL);
    // Not possible: no command
    found(); brand = 1; busy = 1000; ask("2 connect 2\n", 0); run(11); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_BUSY);
    found(); ask("2 connect 2\n", 0); run(11); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_KERNEL);
    for (int state = 0; state < 5; state++) if (state != 1) { found(); brand = state; ask("2 connect 2\n", 0); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_KERNEL); }
    found(); brand = 1; guard_ok = false; ask("2 connect 2\n", 0); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_KERNEL);
    found(); brand = 1; ask("1 stop\n", 0); run(4); readonly_disk = true; ask("2 connect 2\n", 0); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_KERNEL);
    static const char *const NO[] = { "2 connect 0\n", "2 connect 1\n", "2 connect 3\n", "2 connect -1\n", "2 connect 99999\n", "2 connect\n" };
    for (int i = 0; i < 6; i++) { found(); brand = 1; ask(NO[i], 0); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_REFUSED); }
    // Only public addresses and Xbox controllers
    fresh(); ask("1 start\n", 0); event(0x10, SERIES | 2ULL << 48, -50); entry(0, SERIES | 2ULL << 48, "Xbox Wireless Controller", 0x1812, 0x03C4); event(0x10, LE(7), -50); entry(1, LE(7), "Gamepad", 0x1812, 0x03C4); run(1);
    assert(st().count == 2 && !st().pads[0].can_connect && !st().pads[1].can_connect); brand = 1; ask("2 connect 1\n", 0); assert(!asks); failed(BLE_LINK_CONNECT, BLE_ERROR_REFUSED);
    // Rest Mode, a new search, and the end of OneFamily
    connect(); now += 60000000; run(1); assert(st().link_error == BLE_ERROR_LOST && !opened); run(4); assert(!there[2]);
    connect(); ask("5 start\n", 0); assert(st().state == BLE_SEARCHING && !st().link && !st().link_error && cuts == 1 && opened == 2 && mask == 0x10006); ask("5 stop\n", 0);
    connect(); ble_search_shutdown(); assert(!opened && cuts == 1 && !there[2]);
}

int main(int argc, char **argv) {
    if (argc > 1) { // the console stopped during the last search, and the request is still there
        there[2] = there[0] = true; strcpy(files[0], "4 start\n");
        run(10); assert(st().stopped && st().state == BLE_IDLE && !there[2] && !there[0] && !calls[0] && !scan_on);
        fresh(); ask("5 start\n", 0); assert(!st().stopped && st().state == BLE_SEARCHING && scan_on == 1);
        puts("OK"); return 0;
    }

    // Nothing happens without a request
    fresh(); run(60); assert(!calls[0] && !calls[1] && !scan_on && st().state == BLE_IDLE && !st().stopped);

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
        assert(strstr(all_log, "C403") && strstr(all_log, "1218") && !strstr(all_log, "other device:"));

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

    // The same device in both events is one, normal Bluetooth is none
    fresh(); ask("1 start\n", 0); event(0x10, RANDOM_LE(0x77), -60); event(0x01, RANDOM_LE(0x77), -60); event(0x01, 0x78, -60); run(1); assert(st().others == 1); ask("1 stop\n", 0);

    // Not possible: nothing is called
    fresh(); fw = 0x0852; ask("2 start\n", 0); assert(st().state == BLE_FIRMWARE && st().id == 2 && !calls[0] && !scan_on && !opened && !there[2]);
    fresh(); ctx_place = 0; ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !calls[0] && !opened && !there[2] && strstr(all_log, "nothing was called"));
    fresh(); context[BLE_FEATURES + 4] &= ~0x40; ask("3 start\n", 0); assert(st().state == BLE_NO_CHIP && !scan_on && !opened);
    fresh(); context[BLE_FEATURES] = 0; context[BLE_FEATURES + 1] = 0xAB; ask("3 start\n", 0); assert(st().state == BLE_OTHER_CODE && !scan_on && !strstr(all_log, "AB"));
    fresh(); no_bt = true; ask("3 start\n", 0); assert(st().state == BLE_FAILED && !scan_on && !opened);
    fresh(); readonly_disk = true; ask("3 start\n", 0); assert(st().state == BLE_FAILED && !scan_on && !opened);
    fresh(); stuck = true; ask("3 start\n", 0); assert(!calls[0] && !scan_on); int length = (int)strlen(all_log); run(20); assert(strstr(all_log, "cannot be deleted") && length == (int)strlen(all_log)); // said once
    stuck = false; run(1); assert(!calls[0]); there[0] = there[1] = false; s_no_requests = false;
    fresh(); ask("half", 0); assert(there[0] && !calls[0]); there[0] = false; ask("3 startstartstartstart\n", 0); assert(!calls[0]);
    fresh(); scan_rc = (int)0x802F1503; ask("3 start\n", 0); assert(st().state == BLE_FAILED && scan_on == 1 && !scan_off && !opened && strstr(all_log, "0x802F1503")); run(4); assert(!there[2]);
    // Somebody else ends the search: it goes on, but not forever
    fresh(); ask("3 start\n", 0); event(0x02, 0, 0); run(1); assert(scan_on == 2 && st().state == BLE_SEARCHING); for (int i = 0; i < 9; i++) { event(0x02, 0, 0); run(0.1); } assert(scan_on == 5); ask("3 stop\n", 0);

    // The kernel does not end it: tried again, and no new search meanwhile
    fresh(); ask("4 start\n", 0); stop_rc = 5; ask("4 stop\n", 0); assert(st().state == BLE_DONE && radio && there[2]);
    ask("5 start\n", 0); assert(st().state == BLE_FAILED && scan_on == 1); stop_rc = 0; run(2); assert(!radio && scan_off == 2 && !opened); run(4); assert(!there[2] && scan_off == 2);
    fresh(); ask("4 start\n", 0); stop_rc = 5; ask("4 stop\n", 0); run(20); assert(scan_off == 5 && !there[2] && !opened); radio = false;

    // A long pause: Rest Mode, or OneFamily was blocked and the chip still searches. Not at once, but always ended
    fresh(); ask("6 start\n", 0); now += 60000000; run(1); assert(st().state == BLE_DONE && !scan_off && there[2]); run(2); assert(!radio && scan_off == 1 && !opened); run(4); assert(!there[2] && scan_off == 1);
    fresh(); ask("6 start\n", 0); stop_rc = 5; ask("6 stop\n", 0); now += 60000000; stop_rc = 0; run(4); assert(!radio && scan_off == 2 && !there[2]);
    // OneFamily is closed
    fresh(); ask("6 start\n", 0); ble_search_shutdown(); assert(!radio && scan_off == 1 && !opened && !there[2]);

    // Other firmwares: the table is somewhere else
    static const uint32_t MOVED[][2] = { { 0x1250, BLE_TABLE }, { 0x1001, BLE_TABLE + 0x20 }, { 0x1352, BLE_TABLE - 0x7F0 }, { 0x1402, BLE_TABLE + 0x7F0 } };
    for (unsigned m = 0; m < 4; m++) {
        fresh(); fw = MOVED[m][0]; ctx_place = 0x2612550; table_at = MOVED[m][1];
        ask("1 start\n", 0); assert(st().state == BLE_SEARCHING && scan_on == 1);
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
    // Below 9.00, with the numbers of 5.05 (Issue #161): the context is read with copyout()
    #define OLDER() (fresh(), fw = 0x0505, ctx_place = 0x26E8CA0, table_at = older_table = 0x22AE0)
    OLDER(); ask("1 start\n", 0); assert(st().state == BLE_SEARCHING && scan_on == 1 && copies >= 3 && strstr(all_log, "state 0x27, features FF F8 8B FE DB FF 7B 87"));
    event(0x10, RANDOM_LE(0x5A1122334455), -50); entry(0, RANDOM_LE(0x5A1122334455), "Gianni", 0, 0); event(0x10, SERIES, -50); entry(1, SERIES, "Xbox Wireless Controller", 0x1812, 0x03C4); next(2); run(1);
    assert(st().count == 1 && st().pads[0].can_connect && st().others == 1);
    brand = 1; ask("2 connect 2\n", 0); assert(asks == 1 && guarded); answer(0x05, 0, 0x508); answer(0x0E, 0, 0); run(0.1); slot = 0; run(0.1); assert(st().link == BLE_LINK_DONE && !st().unsaved); run(4); assert(!there[2]);
    OLDER(); no_context = true; ask("1 start\n", 0); assert(st().state == BLE_OTHER_CODE && !scan_on && !opened && !there[2] && copies == 1); // Bluetooth has not started
    OLDER(); copy_rc = 14; ask("1 start\n", 0); assert(st().state == BLE_OTHER_CODE && !scan_on && !opened);
    OLDER(); context[BLE_FEATURES + 4] &= ~0x40; ask("1 start\n", 0); assert(st().state == BLE_NO_CHIP && !scan_on);
    OLDER(); ask("1 start\n", 0); copy_rc = 14; event(0x10, SERIES, -50); run(1); ask("1 stop\n", 0); assert(!st().count && strstr(all_log, "reading failed, table 14"));
    // Something that is not a table: no details
    for (int wrong = 0; wrong < 7; wrong++) {
        fresh(); fw = 0x1100; table_at = wrong & 1 ? BLE_TABLE : BLE_TABLE - 0x400; ask("1 start\n", 0); event(0x10, LE(9), -50);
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
    fresh(); fw = 0x1100; table_at = BLE_TABLE - 0x7F0; ask("1 start\n", 0); event(0x10, LE(9), -50); entry(0, LE(9), "Gamepad", 0, 0); next(1);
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

    test_connection();
    puts("OK"); return 0;
}
