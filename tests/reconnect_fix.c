// Linux host test for the reconnection fix (Issue #120): which kernel bytes change, that nothing else does, that they
// come back, and the crash guard. The code image has only the parts that OneFamily checks, at the distances of FW 9.00.
// It does not run the new code and cannot tell whether a DualSense reconnects on a console.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static uint8_t image[AOB_SAFE_SCAN_END + 0x1000];
static bool pending, worked, retry, blocked, readonly_disk;
static char contents[4][64]; // of the four files above
static int synced, notified, writes;
static char all_log[1 << 16];

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) { notified++; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
static bool *const marks[] = { &pending, &worked, &retry, &blocked };
static int marker(const char *p) {
    static const char *names[] = { "/data/onefamily/reconnect.pending", "/data/onefamily/reconnect.ok", "/data/onefamily/reconnect.retry", "/data/onefamily/reconnect.blocked" };
    for (int i = 0; i < 4; i++) if (!strcmp(p, names[i])) return i;
    return -1;
}
static int bt_opens;
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { bt_opens++; return -1; }
    int m = marker(p);
    if (m < 0) return -1;
    if (flags & 0x0200) { if (readonly_disk) return -1; *marks[m] = true; contents[m][0] = 0; return 5 + m; }
    return *marks[m] ? 5 + m : -1;
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { assert(fd >= 5 && n < 64); memcpy(contents[fd - 5], b, n); contents[fd - 5][n] = 0; return (int)n; }
int daemon_sys_unlink(const char *p) { int m = marker(p); if (m >= 0) *marks[m] = false; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) {}
int daemon_sys_read(int fd, void *b, size_t n) { if (fd < 5) return -35; int l = (int)strlen(contents[fd - 5]); memcpy(b, contents[fd - 5], l); return l; }
static uint8_t *memory; static int maps;
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) {
    if (n != SYS_MMAP) return 0;
    if (maps < 0) return -12;
    assert(!memory); maps++; return (long)(memory = malloc(b)); // the address sanitizer sees a read outside the copy
}
int daemon_sys_usleep(uint32_t us) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = s_current_fw_bcd << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return 1; }
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) { return -1; }
int vpad_send_data_slot(int s, const OrbisPadData *d) { return 0; }
void vpad_slot_close(int s) {}
// A kernel below 9.00: the same code at another place
static uint8_t *old_kernel; static uint32_t old_size, old_bad;
static int old_read(struct KernelReadRequest *r) {
    assert(old_kernel && r->size <= SEARCH_CHUNK && (uint64_t)r->offset + r->size <= old_size);
    if (old_bad && r->offset <= old_bad && old_bad < r->offset + r->size) return 14;
    memcpy(r->data, old_kernel + r->offset, r->size); return 0;
}
static int refuse; // the write that fails, 0 = none
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    if (n == SYS_FSYNC) return 0;
    if (n == SYS_MUNMAP) { assert(a == (long)memory); free(memory); memory = NULL; return 0; }
    assert(n == SYS_KEXEC);
    if (a == (long)read_kernel_chunk) return old_read((struct KernelReadRequest *)b);
    if (a == (long)read_reconnect_places) return find_reconnect_places(image, (struct ReconRequest *)b);
    assert(a == (long)write_reconnect_pieces);
    if (++writes == refuse) return 14;
    assert(synced && (pending || s_recon.active)); // the crash guard is on disk before the change
    if (!recon_write_allowed(image, (struct ReconWrite *)b)) return 2;
    recon_apply(image, (struct ReconWrite *)b); return 0;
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

#define PUT(at, text) put(at, text, sizeof(text) - 1)
static uint8_t before[sizeof image];
static uint32_t shift; // distance from FW 9.00
static uint32_t sniff;
static void build(uint32_t by, uint32_t sniff_at, int gaps) {
    memset(image, 0xCC, sizeof image); shift = by; sniff = sniff_at; all_log[0] = 0; writes = synced = 0;
    sequence(0x5A2E81 - by, 0x5A3608 - by, 0x5A538F - by);
    PUT(0x5A44AC - by, "\x41\xF6\x46\x26\x44\x0F\x85"); PUT(0x5A5211 - by, "\x80\x4B\x19\x02\x49\x89\x98\xD0\xB9\x04\x00");
    PUT(0x5A5255 - by, "\x48\x89\xDF\xBE\x09\x04\x00\x00\x45\x31\xC0\x31\xC0\xE8"); rel(0x5A5263 - by, 0x5AB4D0);
    PUT(0x5A3541 - by, "\x81\xE1\xFF\xFD\xFF\xFF\xA9\x00\x40\x00\x00\x41\x89\x4E\x18\x74\x6F");
    PUT(0x5A35C1 - by, "\x48\x8B\xBD\x68\xFF\xFF\xFF\x48\x8D\x15"); PUT(0x5A35CF - by, "\x4C\x3B\xB7\xD0\xB9\x04\x00\x0F\x85");
    PUT(0x5A35DC - by, "\x48\xC7\x87\xD0\xB9\x04\x00\x00\x00\x00\x00");
    PUT(0x5A287D - by, "\x81\xC9\x00\x02\x00\x00\xA9\x00\x40\x00\x00\x41\x89\x4E\x18\x0F\x84\x04\x2B\x00\x00\x41\x8B\x46\x24\xFF\xC0\x83\xF8\x09\x41\x89\x46\x24\x0F\x8F");
    PUT(0x5A28A5 - by, "\x4C\x89\xF7\x48\x8D\x35"); rel(0x5A28AB - by, 0x5A5670 - by);
    PUT(0x5A28AF - by, "\xB9\xA0\x86\x01\x00\x4C\x89\xF2\x48\x83\xC7\x28\xE8"); rel(0x5A28BC - by, 0x5B9BB0);
    PUT(0x5A5670 - by, "\x55\x48\x89\xE5\x48\x85\xFF\x74"); PUT(0x5A5691 - by, "\xBE\x0B\x08\x00\x00\x45\x31\xC0\x48\x8B\x07\x48\x8B\x4F\x30");
    PUT(sniff - 0x1A2, "\x0F\xB7\x48\x28\x81\xF9\x4C\x05\x00\x00\x0F\x85");
    PUT(sniff, "\x0F\xB7\x4B\x48\x48\x8B\x3B\x48\x8D\x15"); rel(sniff + 10, 0x657000);
    PUT(sniff + 14, "\xBE\x03\x08\x00\x00\x45\x89\xC1\x31\xC0\x6A\x00\x41\x57\xE8"); rel(sniff + 29, 0x5AB4D0);
    PUT(sniff + 33, "\x48\x83\xC4\x10\x45\x84\xE4\x75\x27"); PUT(0x657000, "22222\0");
    for (int i = 0; i < gaps; i++) { // between two functions; every fourth one is too small
        int size = i % 4 == 3 ? 12 : 13 + i % 4; uint32_t end = 0x500000 + 0x40 * i;
        memset(image + end - size, 0x90, size); PUT(end - size - 2, "\x5D\xC3"); PUT(end, "\x55\x48\x89\xE5");
    }
    memset(image + 0x540000, 0x90, 64); // padding inside a function: never used
    memcpy(before, image, sizeof image);
}
static int count(const char *t) { int n = 0; for (const char *p = all_log; (p = strstr(p, t)); p++) n++; return n; }
static uint32_t dest(uint32_t field) { return field + 4 + code_u32(image + field); }
static void fresh(uint32_t fw) { memset(&s_recon, 0, sizeof s_recon); s_current_fw_bcd = fw; g_daemon_config.dualsense_reconnect_fix = 1; pending = worked = retry = blocked = false; }
static bool same(void) { return !memcmp(image, before, sizeof image); }

// Follows the jumps of the new code from "at" until the first instruction that is not one
static uint32_t follow(uint32_t at) { while (image[at] == 0xE9) at = dest(at + 1); return at; }

static void changed(void) {
    assert(s_recon.active && writes == 2 && count("Reconnect fix: on") == 1);
    uint32_t accept = 0x5A525D - shift, event = 0x5A354C - shift, failed = 0x5A288C - shift;
    for (uint32_t i = 0; i < sizeof image; i++) { // only padding between functions and the four places
        if (image[i] == before[i]) continue;
        bool place = (i >= accept && i < accept + 5) || (i >= event && i < event + 6) || (i >= failed + 2 && i < failed + 6) || (i >= sniff && i < sniff + 5);
        assert(place || (before[i] == 0x90 && i >= 0x500000 - 16 && i < 0x540000));
    }
    assert(image[accept] == 0xE8 && image[sniff] == 0xE9 && image[event] == 0x0F && image[event + 1] == 0x84 && image[failed] == 0x0F && image[failed + 1] == 0x84);
    assert(!memcmp(image + follow(dest(accept + 1)), "\x45\x31\xC0", 3) && !memcmp(image + follow(dest(sniff + 1)), "\x48\x8B\x3B", 3));
    assert(!memcmp(image + follow(dest(event + 2)), "\x41\x89\x4E\x18", 4) && !memcmp(image + follow(dest(failed + 2)), "\xF6\xC4\x02", 3));
}

// Below 9.00 the code is copied with safe reads and compared. "at": where the code of the window is in the old kernel
static void old_check(uint32_t at, uint32_t size) {
    old_size = size; old_kernel = calloc(1, size); s_kernel_read.copyout_off = 1; s_search_start = 0; s_search_end = size; s_check_count = 0; all_log[0] = 0;
    for (uint32_t i = 0; i < AOB_SAFE_SCAN_END - AOB_SAFE_SCAN_START && at + i < size; i++) old_kernel[at + i] = image[AOB_SAFE_SCAN_START + i];
    search_scan(NULL, 0); fresh(0x0672); reconnect_fix_poll(now); check_older_firmware(0x0672);
    assert(!memory && !writes && !pending && !s_recon.active && !notified); // nothing is written, the memory is given back
    free(old_kernel); s_kernel_read.copyout_off = 0;
}
static void old_firmwares(void) {
    static const uint32_t places[] = { 0x4E0000, 0x100000, 0x800010, 0x2340, 0x9FFFF0 };
    for (int i = 0; i < 5; i++) {
        build(0, 0x5BF53B, 64); old_check(places[i], 0xC00000);
        char t[128]; snprintf(t, sizeof t, "0x%06X, pairing fix recognised (matches=1), reconnect fix recognised (detail=0", places[i] + 0x5A2E81 - 0x4E0000);
        assert(count(t) == 1 && count("1 places") == 1 && maps == i + 1);
    }
    for (int d = 0; d < 48; d++) { sequence(0x5A2E81, 0x5A3608, 0x5A538F); old_check(0x20000 + d, 0x200000); assert(count("1 places") == 1); } // across two blocks
    build(0, 0x5BF53B, 64); image[0x5A525E] ^= 1; old_check(0x100000, 0xC00000); assert(count("pairing fix recognised") == 1 && count("reconnect fix not recognised (detail=2") == 1);
    build(0, 0x5BF53B, 64); image[0x657002] ^= 1; old_check(0x100000, 0xC00000); assert(count("reconnect fix not recognised (detail=7") == 1);
    build(0, 0x5BF53B, 64); rel(0x5BF53B + 10, 0xCF0000); old_check(0x100000, 0x300000); assert(count("reconnect fix not recognised (detail=7") == 1); // outside the code
    build(0, 0x5BF53B, 20); old_check(0x100000, 0xC00000); assert(count("reconnect fix not recognised (detail=9") == 1);
    build(0, 0x5BF53B, 64); image[0x5A3608] ^= 1; old_check(0x100000, 0xC00000); assert(count("pairing fix not recognised") == 1);
    build(0, 0x5BF53B, 64); image[0x5A2E81 - 7] ^= 1; old_check(0x100000, 0xC00000); assert(count("0 places") == 1 && !count("recognised"));
    build(0, 0x5BF53B, 64); old_check(0x100000, 0x100000 + 0xC2F00); assert(count("not recognised") == 2);                       // the code ends in the middle
    build(0, 0x5BF53B, 64); for (int i = 1; i < 8; i++) sequence(0x5E0000 + 0x800 * i, 0x5F0000, 0x5F8000);
    old_check(0x100000, 0xC00000); assert(count("8 places") == 1 && count("Fixes check: 0x") == 4 && count("matches=8") == 4);
    build(0, 0x5BF53B, 64); old_bad = 0x120000; old_check(0x100000, 0xC00000); old_bad = 0; assert(count("could not be read") >= 1 && !count("recognised"));
    maps = -1; build(0, 0x5BF53B, 64); old_check(0x100000, 0xC00000); maps = 0; assert(count("no memory") == 1);
}

// The console stopped. argv: the files on disk, then what must happen. A new process each time, like the payload
static int after_a_crash(const char *disk) {
    build(0, 0x5BF53B, 64); fresh(0x1200); const char *tag = search_tag(0x1200);
    pending = strchr(disk, 'p') || strchr(disk, 'c'); strcpy(contents[0], strchr(disk, 'c') ? "2\n" : "1\n");
    worked = strchr(disk, 'o'); retry = strchr(disk, 'r'); blocked = strchr(disk, 'b');
    strcpy(contents[2], strchr(disk, 'x') ? "v1.0.0 1200\n" : tag); strcpy(contents[3], contents[2]);
    bool was_retry = retry && !strchr(disk, 'x'), was_blocked = blocked && !strchr(disk, 'x'), crash = pending;
    for (int i = 0; i < 20; i++) reconnect_fix_poll(now += 3000000);
    if (crash) {                       // this start goes without it
        assert(same() && !writes && !pending && !worked);
        bool connected = strchr(disk, 'c');
        assert(blocked == (connected && was_retry) && retry == (connected ? !was_retry : was_retry));
        if (blocked) assert(!strcmp(contents[3], tag) && count("off with this version"));
    } else if (was_blocked) assert(same() && !writes && blocked && count("stopped twice"));
    else {
        changed(); assert(pending && !strcmp(contents[0], "1\n"));
        BtDevice pad = { .address = 1, .kind = KIND_DUALSENSE }; reconnect_fix_connected(&pad, now); assert(!strcmp(contents[0], RECON_CONNECTED));
        reconnect_fix_poll(now += 31000000); assert(!pending && worked && !retry);
    }
    printf("reconnect_fix after a crash (%s): OK\n", disk);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return after_a_crash(argv[1]);
    // FW 9.00, 12.50 (0x1340 lower), 14.02 (0x3A0 lower, places of the log in Issue #152): on by itself, and everything comes back
    struct { uint32_t fw, by, sniff; } known[] = { { 0x0900, 0, 0x5BF53B }, { 0x1250, 0x1340, 0x5ABDEB }, { 0x1402, 0x3A0, 0x5ACD8B } };
    for (int i = 0; i < 3; i++) {
        build(known[i].by, known[i].sniff, 64); fresh(known[i].fw); s_refresh.jump = 0;
        reconnect_fix_poll(now); changed(); assert(pending && !notified);
        reconnect_fix_poll(now += 1000000); assert(writes == 2);
        reconnect_fix_restore(); assert(same() && writes == 4 && !pending && !s_recon.active); reconnect_fix_restore(); assert(writes == 4);
        // together with the pairing fix, which has changed the jump used as reference
        s_refresh.active = true; s_refresh.jump = 0x5A2E81 - shift; image[0x5A2E83 - shift] ^= 1; memcpy(before, image, sizeof image); all_log[0] = 0; writes = 0;
        reconnect_fix_poll(now); changed(); reconnect_fix_restore(); assert(same()); memset(&s_refresh, 0, sizeof s_refresh);
    }

    // Turned off in the INI file, and on again
    build(0, 0x5BF53B, 64); fresh(0x0900); g_daemon_config.dualsense_reconnect_fix = 0; reconnect_fix_poll(now); assert(!writes);
    g_daemon_config.dualsense_reconnect_fix = 1; reconnect_fix_poll(now); changed();
    g_daemon_config.dualsense_reconnect_fix = 0; reconnect_fix_poll(now); assert(same() && !s_recon.active);

    // Any other byte in a checked place, two equal places, or no room: nothing changes
    static const uint32_t checked[] = { 0x5A44AF, 0x5A5214, 0x5A5259, 0x5A525E, 0x5A3543, 0x5A35C3, 0x5A35D2, 0x5A35E0, 0x5A287F, 0x5A2890, 0x5A2898, 0x5A28A6, 0x5A28B1, 0x5A5675, 0x5A5692,
                                        0x5BF53D, 0x5BF54B, 0x5BF55E, 0x5BF39A, 0x657002, 0x5BF559 };
    for (unsigned i = 0; i < sizeof checked / sizeof *checked; i++) {
        build(0, 0x5BF53B, 64); image[checked[i]] ^= 1; memcpy(before, image, sizeof image); fresh(0x0900); reconnect_fix_poll(now);
        assert(!s_recon.active && !writes && !pending && same() && count("nothing was changed") == 1);
        reconnect_fix_poll(now += 5000000); assert(count("nothing was changed") == 1);
    }
    build(0, 0x5BF53B, 64); memcpy(image + 0x5C0000, image + 0x5BF53B, 42); memcpy(before, image, sizeof image); fresh(0x0900); reconnect_fix_poll(now); assert(same() && !writes);
    build(0, 0x5BF53B, 20); fresh(0x0900); reconnect_fix_poll(now); assert(same() && !writes && count("no room") == 1);
    build(0, 0x5BF53B, 64); fresh(0x0900); readonly_disk = true; reconnect_fix_poll(now); readonly_disk = false; assert(same() && !writes && count("crash guard not writable") == 1);
    build(0, 0x5BF53B, 64); fresh(0x0900); refuse = 2; reconnect_fix_poll(now); refuse = 0; assert(same() && !s_recon.active && !pending && count("FAILED") == 1);

    // Left by a payload that did not stop cleanly: used as it is
    build(0, 0x5BF53B, 64); fresh(0x0900); reconnect_fix_poll(now); memcpy(before, image, sizeof image); all_log[0] = 0; writes = 0;
    fresh(0x0900); reconnect_fix_poll(now); assert(s_recon.active && !writes && count("already on") == 1); reconnect_fix_restore(); assert(same() && !writes && !s_recon.active);

    // The guard stays until a DualSense has been connected for 30 seconds; once that worked, 30 seconds are enough
    build(0, 0x5BF53B, 64); fresh(0x0900); reconnect_fix_poll(now); reconnect_fix_poll(now += 100000000); assert(pending && !worked);
    BtDevice pad = { .address = 1, .kind = KIND_XBOX }; reconnect_fix_connected(&pad, now); assert(!s_recon.guard_us && !pad.pause_until_us);
    pad.kind = KIND_DUALSENSE; reconnect_fix_connected(&pad, now); pad.last_input_time = now;
    assert(!reconnect_fix_pause(&pad, now + 100000) && reconnect_fix_pause(&pad, now + 200000)); // released during the pause
    pad.last_input_time = now + 5000000; assert(!reconnect_fix_pause(&pad, now + 5200000));       // but not later in the game
    reconnect_fix_poll(now += 29000000); assert(pending); reconnect_fix_poll(now += 1000000); assert(!pending && worked);
    reconnect_fix_restore(); assert(same()); all_log[0] = 0; writes = 0; reconnect_fix_poll(now); assert(pending && s_recon.guard_us);
    reconnect_fix_poll(now += 30000000); assert(!pending && worked); reconnect_fix_restore(); assert(same());

    // Every other firmware from 9.00 on: the same, if the code is recognised
    static const uint32_t others[] = { 0x0903, 0x1001, 0x1100, 0x1200, 0x1352, 0x1400 };
    for (int i = 0; i < 6; i++) {
        build(0x3A0 + 0x10 * i, 0x5B0000, 64); fresh(others[i]); reconnect_fix_poll(now += 3000000); changed(); assert(pending && !notified);
        reconnect_fix_restore(); assert(same() && !pending);
        build(0x3A0, 0x5B0000, 64); image[0x5A525E - 0x3A0] ^= 1; memcpy(before, image, sizeof image); fresh(others[i]); reconnect_fix_poll(now += 3000000);
        assert(same() && !writes && !pending && !notified && count("nothing was changed") == 1);
    }
    old_firmwares();
    puts("reconnect_fix: OK");
    return 0;
}
