// Linux host test for the pairing test (Issues #120, #125, #152, #154): it finds the kernel jump, changes only its
// displacement and restores it. The code image follows the FW 9.00 disassembly by @MaCHeaMaRoBi in Issue #154.
// It cannot tell whether the DualSense works afterwards on a console.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static uint8_t image[AOB_SAFE_SCAN_END + 0x1000];
static bool pair_pending, pending, blocked, readonly_disk, stuck;
static int synced, notified, writes;
static char all_log[1 << 16];

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) { notified++; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
static bool requested;
static bool pair_retry, pair_blocked; static char marks[4][64]; // content: pending, retry, blocked, the rest
static bool *marker(const char *p) { return strstr(p, "pairing.retry") ? &pair_retry : strstr(p, "pairing.blocked") ? &pair_blocked : strstr(p, "pairing.pending") ? &pair_pending : strstr(p, "pending") ? &pending : strstr(p, "blocked") ? &blocked : strstr(p, "pairing.test") ? &requested : NULL; }
static int mark(const char *p) { return strstr(p, "pairing.pending") ? 0 : strstr(p, "pairing.retry") ? 1 : strstr(p, "pairing.blocked") ? 2 : 3; }
static int bt_opens;
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { bt_opens++; return -1; }
    bool *m = marker(p);
    if (!m) return -1;
    if (flags & 0x0200) { if (readonly_disk) return -1; *m = true; return 5 + mark(p); }
    return *m ? 5 + mark(p) : -1;
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { if (fd >= 5) { assert(n < 64); memcpy(marks[fd - 5], b, n); marks[fd - 5][n] = 0; } return (int)n; }
int daemon_sys_unlink(const char *p) { bool *m = marker(p); if (m && !stuck) *m = false; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) {}
int daemon_sys_read(int fd, void *b, size_t n) { if (fd < 5) return -35; int l = (int)strlen(marks[fd - 5]); memcpy(b, marks[fd - 5], l); return l; }
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { return 0; }
int daemon_sys_usleep(uint32_t us) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = s_current_fw_bcd << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return 1; }
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) { return -1; }
int vpad_send_data_slot(int s, const OrbisPadData *d) { return 0; }
void vpad_slot_close(int s) {}
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    if (n == SYS_FSYNC) return 0;
    assert(n == SYS_KEXEC);
    if (a == (long)read_refresh_jump) return find_refresh_jump(image, (struct RefreshRequest *)b);
    if (a == (long)write_refresh_jump) {
        struct RefreshWrite *w = (struct RefreshWrite *)b;
        assert(!requested && synced); // the request file is gone before the kernel is changed
        assert(pair_pending || (int32_t)w->to == 0x781 || !strstr(all_log, "Pairing fix: FW")); // the crash guard is on disk
        if (!refresh_write_allowed(image, w)) return 2;
        memcpy(image + w->jump + 2, &w->to, 4); writes++; return 0;
    }
    assert(!"unexpected kexec"); return -1;
}

static void put(uint32_t at, const char *bytes, int n) { memcpy(image + at, bytes, n); }
static void rel(uint32_t at, uint32_t dest) { uint32_t v = dest - (at + 4); memcpy(image + at, &v, 4); }
static void sequence(uint32_t jump, uint32_t target, uint32_t out) {
    put(jump - 7, "\xF6\x40\x36\x01\x8B\x4D\x90\x0F\x84", 9); rel(jump + 2, target);
    put(jump + 6, "\x48\x89\xC7\x85\xC9\x0F\x85", 7); rel(jump + 13, out - 5);
    image[jump + 17] = 0xE8; rel(jump + 18, jump + 0x10A0F); image[jump + 22] = 0xE9; rel(jump + 23, out);
    image[out - 5] = 0xE8; rel(out - 4, 0x5A6390);
    put(target, "\x0F\xB6\xF1\x48\x89\xC7\x31\xD2\xE8", 9); rel(target + 9, 0x5A8260); image[target + 13] = 0xE9; rel(target + 14, out);
}
static void build(uint32_t jump, uint32_t target, uint32_t out) {
    memset(image, 0x90, sizeof image);
    put(0x520000, "\x0F\x84\x81\x07\x00\x00", 6);                                       // unrelated jump
    sequence(jump, target, out);
}
static int count(const char *t) { int n = 0; for (const char *p = all_log; (p = strstr(p, t)); p++) n++; return n; }
static uint8_t before[sizeof image];
static void ask(uint32_t fw) {
    s_current_fw_bcd = fw; requested = true; all_log[0] = 0; synced = writes = 0;
    memcpy(before, image, sizeof image); now += 3000000; pairing_test_poll(now); now += 3000000; pairing_test_poll(now);
}
static void changed(uint32_t jump, const char *bytes) { // only these six bytes, and back again
    assert(s_refresh.active && writes == 1 && !requested && !memcmp(image + jump, bytes, 6));
    assert(!memcmp(image, before, jump + 2) && !memcmp(image + jump + 6, before + jump + 6, sizeof image - jump - 6));
    pairing_test_restore(); assert(!s_refresh.active && writes == 2 && !memcmp(image, before, sizeof image));
    pairing_test_restore(); assert(writes == 2);
}
static void refused(void) { assert(!s_refresh.active && !writes && !requested && !memcmp(image, before, sizeof image) && count("nothing was changed") == 1); }

static int shown(void) { AppLinkBluetooth b; bt_driver_app_state(&b); return b.pairing_fix; } // on the Diagnostics page

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) { // the console stopped during the last start: this one goes without the fix, the next one has it again
        g_daemon_config.dualsense_pairing_fix = 1; s_current_fw_bcd = 0x1100; build(0x5A2E90, 0x5A3617, 0x5A539E); memcpy(before, image, sizeof image);
        bool stopped = !strcmp(argv[1], "crash") || !strcmp(argv[1], "twice"), twice = !strcmp(argv[1], "twice"), off = !strcmp(argv[1], "blocked"), old = !strcmp(argv[1], "update");
        pair_pending = stopped; pair_retry = twice || !strcmp(argv[1], "after"); pair_blocked = off || old;
        strcpy(marks[1], search_tag(0x1100)); strcpy(marks[2], old ? "v1.0.0 1100\n" : marks[1]);
        for (int i = 0; i < 20; i++) pairing_test_poll(now += 3000000);
        assert(!pair_pending && notified == stopped);
        if (stopped || off) { // twice in a row, or before with this version: off
            assert(!s_refresh.active && !writes && !memcmp(image, before, sizeof image) && shown() == (stopped && !twice ? 3 : 5));
            assert(pair_blocked == (twice || off) && pair_retry == (stopped && !twice) && !strcmp(marks[pair_blocked ? 2 : 1], search_tag(0x1100)));
            ask(0x1100); assert(s_refresh.active && shown() == 1); // the file still works
        } else assert(s_refresh.active && s_refresh.automatic && writes == 1 && shown() == 1 && !pair_retry); // it survived: forgotten
        printf("pairing_test after a crash (%s): OK\n", argv[1]);
        return 0;
    }
    // The published places: old and new bytes as written by the testers
    build(0x5A2E81, 0x5A3608, 0x5A538F); assert(!memcmp(image + 0x5A2E81, "\x0F\x84\x81\x07\x00\x00", 6));
    pairing_test_poll(now += 3000000); assert(!s_refresh.active && !writes);              // no file, no change
    ask(0x0900); assert(count("matches=1, jump=0x5A2E81")); changed(0x5A2E81, "\x0F\x84\x08\x25\x00\x00");
    build(0x5A1B41, 0x5A22C8, 0x5A404F); ask(0x1250); changed(0x5A1B41, "\x0F\x84\x08\x25\x00\x00");
    build(0x5A2AE1, 0x5A3268, 0x5A4FEF); ask(0x1402); changed(0x5A2AE1, "\x0F\x84\x08\x25\x00\x00");   // log in Issue #152
    build(0x5A2AE1, 0x5A3268, 0x5A4FF6); ask(0x1402); refused(); assert(count("detail=2"));
    build(0x5A2E81, 0x5A3608, 0x5A538F); ask(0x1402); refused();

    // Known firmware with other code around the jump: allowed, but never with another jump, exit or place
    build(0x5A2E81, 0x5A3608, 0x5A538F); image[0x5A2E81 - 1] = 0x88; image[0x5A2E81 + 7] = 0x8B; ask(0x0900);
    assert(count("matches=0")); changed(0x5A2E81, "\x0F\x84\x08\x25\x00\x00");
    build(0x5A2E81, 0x5A3608, 0x5A538F); image[0x5A2E83] ^= 1; ask(0x0900); refused(); assert(count("detail=1"));
    build(0x5A2E81, 0x5A3608, 0x5A5396); ask(0x0900); refused(); assert(count("detail=2"));
    build(0x5A2E81, 0x5A3608, 0x5A538F); sequence(0x5C0000, 0x5C0800, 0x5C2000); ask(0x0900); refused(); assert(count("detail=3"));
    build(0x5A1B41, 0x5A22C8, 0x5A404F); ask(0x0900); refused();

    // Other firmwares: the whole sequence, exactly once
    build(0x5A2F13, 0x5A3700, 0x5A5480); ask(0x1352); assert(count("jump=0x5A2F13") && s_refresh.active);
    assert(code_dest(image, 0x5A2F15) == 0x5A5480);
    pairing_test_restore(); assert(!memcmp(image, before, sizeof image));
    sequence(0x5C0000, 0x5C0800, 0x5C2000); ask(0x1352); refused(); assert(count("matches=2"));
    static const int at[] = { -7, -6, -5, -4, -3, -2, 0, 1, 6, 7, 8, 9, 10, 11, 12, 17, 22 };
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++) { build(0x5A2F13, 0x5A3700, 0x5A5480); image[0x5A2F13 + at[i]] ^= 0x10; ask(0x1352); refused(); }
    for (int i = 0; i < 9; i++) { build(0x5A2F13, 0x5A3700, 0x5A5480); image[0x5A3700 + i] ^= 0x10; ask(0x1352); refused(); }
    build(0x5A2F13, 0x5A3700, 0x5A5480); rel(0x5A2F13 + 23, 0x5A5481); ask(0x1352); refused();  // two different exits
    build(0x5A2F13, 0x5A3700, 0x5A5480); rel(0x5A2F13 + 2, 0x100000); ask(0x1352); refused();   // leaves the window

    // Already changed (payload loaded again after a crash): never changed twice
    build(0x5A2E81, 0x5A3608, 0x5A538F); rel(0x5A2E83, 0x5A538F); ask(0x0900);
    assert(s_refresh.active && !writes && !requested && count("already on") == 1);
    pairing_test_restore(); assert(!memcmp(image + 0x5A2E81, "\x0F\x84\x81\x07\x00\x00", 6));
    // The kernel code changed in the meantime: the restore refuses
    build(0x5A2E81, 0x5A3608, 0x5A538F); ask(0x0900); image[0x5A2E84] = 0; pairing_test_restore(); assert(writes == 1 && count("rc=2"));
    // Rest Mode opens /dev/bt again: original code meanwhile, then the test continues without a new file
    build(0x5A2E81, 0x5A3608, 0x5A538F); ask(0x0900); bt_driver_reinit();
    assert(!s_refresh.active && writes == 2 && !memcmp(image, before, sizeof image));
    s_current_fw_bcd = 0x0900; pairing_test_poll(now); assert(s_refresh.active && writes == 3);
    pairing_test_restore(); pairing_test_poll(now += 3000000); assert(!s_refresh.active && writes == 4);

    // "Controller ready" is counted for each controller and connection
    all_log[0] = 0;
    pairing_test_event(0x18, 1); pairing_test_event(0x1A, 1); pairing_test_event(0x18, 2); pairing_test_event(0x1A, 2); pairing_test_event(0x1A, 1);
    assert(count("ready #1") == 2 && count("(0x1): controller ready #2 in this connection (pairing fix off)") == 1);
    pairing_test_event(0x18, 1); pairing_test_event(0x1A, 1); pairing_test_event(0x20, 1); assert(count("ready #1") == 3 && count("ready") == 4);

    // Automatic on FW 9.00: at the first start, without messages, and the guard file goes away after 30 seconds
    #define START(fw) do { s_current_fw_bcd = fw; all_log[0] = 0; synced = writes = notified = 0; stuck = requested = false; memcpy(before, image, sizeof image); } while (0)
    g_daemon_config.dualsense_pairing_fix = 1;
    build(0x5A2E81, 0x5A3608, 0x5A538F); START(0x0900); s_refresh.tried = false; pairing_test_poll(now);
    assert(s_refresh.active && s_refresh.automatic && writes == 1 && !notified && pair_pending && count("Pairing fix: on") == 1 && shown() == 1);
    pairing_test_poll(now += 29000000); assert(pair_pending); pairing_test_poll(now += 1000000); assert(!pair_pending && writes == 1);
    // Rest Mode: off and on again
    bt_driver_reinit(); assert(!s_refresh.active && !s_refresh.again && !memcmp(image, before, sizeof image));
    s_current_fw_bcd = 0x0900; pairing_test_poll(now); assert(s_refresh.active && s_refresh.automatic && writes == 3 && pair_pending);
    // A clean stop also removes the guard file
    pairing_test_restore(); assert(!pair_pending && !memcmp(image, before, sizeof image));
    // Setting: off and on while it runs
    pairing_test_poll(now); assert(s_refresh.active); g_daemon_config.dualsense_pairing_fix = 0; pairing_test_poll(now); assert(shown() == 2); pairing_test_poll(now += 3000000);
    assert(!s_refresh.active && !pair_pending && !memcmp(image, before, sizeof image));
    ask(0x0900); assert(s_refresh.active && !s_refresh.automatic); pairing_test_restore();                   // the file still works
    g_daemon_config.dualsense_pairing_fix = 1; pairing_test_poll(now); assert(s_refresh.active && s_refresh.automatic);
    // Payload loaded again without a clean stop: recognised, and the original code can still be restored
    memset(&s_refresh, 0, sizeof s_refresh); START(0x0900); pair_pending = false; pairing_test_poll(now);
    assert(s_refresh.active && !writes && !pair_pending && count("already on") == 1);
    synced = 1; pairing_test_restore(); build(0x5A2E81, 0x5A3608, 0x5A538F); memcpy(before, image, sizeof image);
    // Unknown code, or no crash guard: one attempt, nothing changed, no message on the screen
    image[0x5A2E83] ^= 1; START(0x0900); for (int i = 0; i < 5; i++) pairing_test_poll(now += 3000000);
    assert(!s_refresh.active && !writes && !notified && shown() == 4 && count("nothing was changed") == 1 && !memcmp(image, before, sizeof image));
    build(0x5A2E81, 0x5A3608, 0x5A538F); START(0x0900); s_refresh.tried = false; readonly_disk = true; pairing_test_poll(now); readonly_disk = false;
    assert(!s_refresh.active && !writes && count("crash guard") == 1);
    // FW 14.02: by itself too, with the crash guard, and off again
    build(0x5A2AE1, 0x5A3268, 0x5A4FEF); START(0x1402); s_refresh.tried = false; pairing_test_poll(now += 3000000);
    assert(s_refresh.active && s_refresh.automatic && writes == 1 && pair_pending && !notified);
    pairing_test_poll(now += 30000000); assert(!pair_pending); pairing_test_restore(); assert(!memcmp(image, before, sizeof image));
    image[0x5A2AE3] ^= 1; START(0x1402); pairing_test_poll(now += 3000000); assert(!s_refresh.active && !writes);
    // FW 12.50: the same (Issue #120)
    build(0x5A1B41, 0x5A22C8, 0x5A404F); START(0x1250); s_refresh.tried = false; pairing_test_poll(now += 3000000); assert(s_refresh.active && s_refresh.automatic && writes == 1 && pair_pending && !notified);
    pairing_test_restore(); assert(!s_refresh.active && !pair_pending && !memcmp(image + 0x5A1B41, "\x0F\x84\x81\x07\x00\x00", 6));
    // Every other firmware from 9.00 on: the same, where the whole sequence is there exactly once
    static const uint32_t others[] = { 0x0903, 0x0960, 0x1001, 0x1100, 0x1200, 0x1352, 0x1400 };
    for (int i = 0; i < 7; i++) {
        uint32_t jump = 0x5A2F13 + 0x1230 * i, out = jump + 6 + 0x2508;
        build(jump, jump + 6 + 0x781, out); START(others[i]); s_refresh.tried = false; pairing_test_poll(now += 3000000);
        assert(s_refresh.active && s_refresh.automatic && writes == 1 && pair_pending && !notified && shown() == 1 && code_dest(image, jump + 2) == out);
        // Loaded again without a clean stop: recognised, and the original code comes back at the end
        memset(&s_refresh, 0, sizeof s_refresh); pair_pending = false; all_log[0] = 0; writes = 0; pairing_test_poll(now);
        assert(s_refresh.active && !writes && !pair_pending && count("already on") == 1 && shown() == 1);
        pairing_test_restore(); assert(writes == 1 && !memcmp(image, before, sizeof image));
        // One more, or the exit where the target was: refused
        sequence(0x5E0000, 0x5E0787, 0x5E2508); START(others[i]); pairing_test_poll(now += 3000000); assert(!s_refresh.active && !writes && count("nothing was changed") == 1 && shown() == 4);
        build(jump, jump + 6 + 0x781, out); rel(jump + 2, out); image[jump + 6 + 0x781] ^= 1; START(others[i]); s_refresh.tried = false; pairing_test_poll(now += 3000000);
        assert(!s_refresh.active && !writes && !memcmp(image, before, sizeof image));
        build(jump, jump + 6 + 0x781, out); sequence(0x5E0000, 0x5E0787, 0x5E2508); rel(jump + 2, out); START(others[i]); s_refresh.tried = false; pairing_test_poll(now += 3000000);
        assert(!s_refresh.active && !writes); // one changed and one not
    }
    // Below 9.00 never, not even with the file
    build(0x5A1B41, 0x5A22C8, 0x5A404F); START(0x0852); s_refresh.tried = false; pairing_test_poll(now += 3000000); assert(!s_refresh.active && !writes && shown() == 0);
    ask(0x0852); assert(!s_refresh.active && !writes && count("only for FW 9.00"));
    // File that cannot be deleted (last: it turns the check off)
    g_daemon_config.dualsense_pairing_fix = 0; build(0x5A2E81, 0x5A3608, 0x5A538F); stuck = true; ask(0x0900); assert(!s_refresh.active && !writes && count("cannot delete") == 1);
    puts("pairing_test: OK");
    return 0;
}
