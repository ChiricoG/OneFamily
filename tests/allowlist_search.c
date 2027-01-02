// Linux host test for the search of the allowlist on firmwares without a table: on an example kernel it finds the known
// places of every table, only them, and nothing is written to the kernel in any other case. Also the crash guard. It
// cannot tell if a kernel below 9.00 has these places: nobody has seen them.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static bool readonly_disk;
static int synced, notified;
static char last_note[256];
static char all_log[1 << 16];

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(last_note, sizeof last_note, f, a); va_end(a); notified++; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }

// A few small files, and /dev/bt that accepts everything
static struct { char name[64], text[64]; int size; } files[8];
static int bt_opens, opened;
static int file(const char *p) { for (int i = 0; i < 8; i++) if (files[i].name[0] && !strcmp(files[i].name, p)) return i; return -1; }
static bool exists(const char *n) { char p[64]; snprintf(p, sizeof p, "/data/onefamily/bluetooth.%s", n); return file(p) >= 0; }
int daemon_sys_unlink(const char *p) { int i = file(p); if (i >= 0) files[i].name[0] = 0; return 0; }
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { bt_opens++; return 3; }
    int i = file(p);
    if (flags & 0x0200) {
        if (readonly_disk) return -1;
        if (i < 0) for (i = 0; files[i].name[0]; i++) assert(i < 7);
        snprintf(files[i].name, sizeof files[i].name, "%s", p); files[i].size = 0;
    }
    return i < 0 ? -1 : 10 + (opened = i);
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { if (fd >= 10) { assert(n < 64); memcpy(files[fd - 10].text, b, n); files[fd - 10].size = (int)n; synced = 0; } return (int)n; }
int daemon_sys_read(int fd, void *b, size_t n) { if (fd < 10) return -35; memcpy(b, files[fd - 10].text, files[fd - 10].size); return files[fd - 10].size; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) {}
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { return 0; }
int daemon_sys_usleep(uint32_t us) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
int daemon_kernel_load_start_module(const char *p, int *h) { return -1; }
int daemon_sys_load_prx(const char *p, int *h) { return -1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = s_current_fw_bcd << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return 1; }
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) { return -1; }
int vpad_send_data_slot(int s, const OrbisPadData *d) { return 0; }
void vpad_slot_close(int s) {}
int32_t vpad_get_slot_user_id(int s) { return -1; }



#define TEXT 0xA3C010u // not a multiple of a block
static uint8_t kernel[TEXT];
static int entries, reads, patches, registers;
static uint32_t bad_block;
static long entry_rc, register_rc;
static int contexts; static uint32_t context_at; static long context_rc; static uint8_t context_data[LE_CONTEXT];
static bool crash; // the console stops when the kernel is changed

static uint32_t get32(uint32_t at) { uint32_t v; memcpy(&v, kernel + at, 4); return v; }
static void put32(uint32_t at, uint32_t v) { memcpy(kernel + at, &v, 4); }

long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    if (n == SYS_KQUEUE) return 4;
    if (n == SYS_IOCTL) { registers++; return register_rc; }
    if (n != SYS_KEXEC) return 0;
    // Until the console has survived it once, the guard is on disk before the kernel is touched in any way
    assert((exists("pending") && synced) || exists("ok") || allowlist_has_table(s_current_fw_bcd));
    if (a == (long)patch_allowlist) {
        struct PatchRequest *r = (struct PatchRequest *)b;
        if (allowlist_has_table(r->fw_version)) return 0;
        assert(r->is_dynamic && r->pair_count == 5);
        patches++;
        if (crash) return 5;
        for (int i = 0; i < 10; i++) {
            uint32_t old = i & 1 ? 0x1000 : 0x044F, new = i & 1 ? 0x0CE6 : 0x054C, now = get32(r->discovered_offsets[i]);
            assert(now == old || now == new); // the kernel side checks the same
            put32(r->discovered_offsets[i], r->restore ? old : new);
        }
        return 0;
    }
    if (a == (long)read_bthid_context) { assert(s_current_fw_bcd >= 0x0900); return 2; }
    if (a == (long)read_code_chunk) { assert(s_current_fw_bcd >= 0x0900); reads++; return copy_code_chunk(kernel, (struct CodeReadRequest *)b); }
    assert(s_current_fw_bcd < 0x0900);
    struct KernelReadRequest *r = (struct KernelReadRequest *)b;
    if (a == (long)read_kernel_entry) {
        entries++;
        if (entry_rc) return entry_rc;
        assert(r->copyout_off && r->copyout_off + sizeof r->entry <= TEXT);
        memcpy(r->magic, kernel, 4);
        memcpy(r->entry, kernel + r->copyout_off, sizeof r->entry);
        return 0;
    }
    if (a == (long)read_context_data) { // only reads, and only when the five places are there
        struct ContextDataRequest *d = (struct ContextDataRequest *)b;
        assert(s_search_state == SEARCH_FOUND && d->copyout_off == copyout_offset(s_current_fw_bcd) && !patches);
        contexts++; context_at = d->context;
        if (context_rc) return context_rc;
        memcpy(d->data, context_data, sizeof d->data);
        return 0;
    }
    assert(a == (long)read_kernel_chunk && entries); // no other function of the kernel, ever
    reads++;
    assert(r->size <= SEARCH_CHUNK && (uint64_t)r->offset + r->size <= TEXT);
    if (bad_block && r->offset == bad_block) return 14;
    memcpy(r->data, kernel + r->offset, r->size);
    return 0;
}

static void cmp(uint32_t at, uint32_t v) { kernel[at - 2] = 0x81; kernel[at - 1] = 0xF9; put32(at, v); }
static void segment(int i, uint32_t type, uint32_t flags, uint64_t address, uint64_t size) {
    uint8_t *p = kernel + 0x40 + i * 0x38;
    memcpy(p, &type, 4); memcpy(p + 4, &flags, 4); memcpy(p + 0x10, &address, 8); memcpy(p + 0x28, &size, 8);
}
static void fresh(uint32_t fw) {
    memset(kernel, 0x90, sizeof kernel);
    memset(kernel, 0, 0x400);
    memcpy(kernel, "\x7F" "ELF\x02\x01\x01", 7);
    kernel[0x20] = 0x40; kernel[0x36] = 0x38; kernel[0x38] = 3;
    segment(0, 6, 4, 0xFFFFFFFF82200040ULL, 0xA8);
    segment(1, 1, 5, 0xFFFFFFFF82200000ULL, TEXT);
    segment(2, 1, 6, 0xFFFFFFFF82200000ULL + 0xC00000, 0x1000000);
    for (uint32_t at = 0x8000; at + 0x8000 < TEXT; at += 0x2B35) cmp(at, 0x1000); // page sizes are everywhere
    // As many other comparisons as on real kernels: 157 and 277 on 9.00, 166 and 318 on 5.05 (Issues #160, #161)
    for (int i = 0; i < 166; ++i) { cmp(0x4E1000 + i * 0x8C5, 0x05C4); cmp(0x4E1040 + i * 0x8C5, 0x054C); cmp(0x4E1080 + i * 0x8C5, 0x054C); }
    cmp(0x59C869, 0x044F); cmp(0x59C8C0, 0x1000);                                  // the isolated one of FW 12.00 and later
    if (copyout_offset(fw)) memcpy(kernel + copyout_offset(fw), "\x55\x48\x89\xE5\x65\x48\x8B\x04\x25\x20\x00\x00\x00", 13);
    s_current_fw_bcd = fw; entry_rc = register_rc = 0; bad_block = 0; crash = false; readonly_disk = false;
}
static uint32_t want[10];
static void group(uint32_t base, int shift, int products) { // next to the comparisons with the DualShock 4
    memset(kernel + base - 0x40, 0x90, 0x5700); // no page sizes in between
    for (int i = 0; i < 5; ++i) {
        want[2 * i] = base + s_known_vid_steps[i] + (i > 1 ? shift : 0);
        want[2 * i + 1] = want[2 * i] + s_known_pid_steps[i];
        memset(kernel + want[2 * i] - 0x30, 0x90, 0x60);
        cmp(want[2 * i] - 0x1C, 0x054C); cmp(want[2 * i] - 0x12, 0x05C4); cmp(want[2 * i], 0x044F); cmp(want[2 * i] + 0xB, 0x06F8);
        if (i < products) cmp(want[2 * i + 1], 0x1000);
    }
    // The sixth place, which saves the keys of Low Energy controllers (seen on 9.00): the search must not take it
    if (base + 0xCD92 + 0x100 < TEXT) { cmp(base + 0xCD92, 0x044F); cmp(base + 0xCD92 + 0xB, 0x06F8); cmp(base + 0xCD92 + 0x58, 0x1000); }
}
// FW 5.05 (Issue #161): other distances, and jumps from the vendor to the product
static void jump(uint32_t vid, uint32_t to) {
    if (to < 0x80) { kernel[vid + 4] = 0x74; kernel[vid + 5] = (uint8_t)(to - 6); }
    else { kernel[vid + 4] = 0x0F; kernel[vid + 5] = 0x84; put32(vid + 6, to - 10); }
}
static void group_505(uint32_t base) {
    static const uint32_t vid[5] = { 0, 0x82F, 0x4728, 0x4AEF, 0x4B70 }, to[5] = { 0x5A, 0x2E, 0xB5B, 0x4E4, 0x52C }, pid[5] = { 9, 7, 5, 1, 9 };
    memset(kernel + base - 0x40, 0x90, 0x5700);
    for (int i = 0; i < 5; ++i) {
        want[2 * i] = base + vid[i]; want[2 * i + 1] = want[2 * i] + to[i] + pid[i];
        cmp(want[2 * i], 0x044F); jump(want[2 * i], to[i]); cmp(want[2 * i] + 0x10, 0x06F8);
        if (pid[i] == 1) { kernel[want[2 * i + 1] - 1] = 0x3D; put32(want[2 * i + 1], 0x1000); } else cmp(want[2 * i + 1], 0x1000);
    }
    if (base + 0x1D4E7 + 0x100 < TEXT) { cmp(base + 0x1D4E7, 0x044F); jump(base + 0x1D4E7, 0x2A); cmp(base + 0x1D4E7 + 0x31, 0x1000); }
}
// The code that sets the largest report of a connection, laid out as on 9.00 with registers and a field of its own
static void store(uint32_t at, uint32_t field, uint32_t value) { kernel[at] = 0x41; kernel[at + 1] = 0xC7; kernel[at + 2] = 0x86; put32(at + 3, field); put32(at + 7, value); }
static void limit(uint32_t field) {
    uint32_t at = want[0];
    kernel[at + 0x44] = kernel[at + 0x4C] = 0xF7; kernel[at + 0x45] = kernel[at + 0x4D] = 0xC1; put32(at + 0x46, 0x4000000); put32(at + 0x4E, 0x2000000);
    store(at + 0x58, field, 22); store(at + 0xA7, field, 78); store(at + 0xED, field, 49);
}
// The same choice as on 5.05: in a register, then stored once (Issue #161)
static void limit_register(uint32_t field) {
    static const uint8_t code[] = { 0xF7, 0xC2, 0, 0, 0, 4, 0x75, 0x13, 0xF7, 0xC2, 0, 0, 0, 2, 0xBA, 49, 0, 0, 0, 0xB9, 22, 0, 0, 0, 0x0F, 0x45, 0xCA, 0x41, 0x89, 0x8E };
    uint32_t at = want[0] + 0x79;
    kernel[at] = 0xB9; put32(at + 1, 78); memcpy(kernel + at + 5, code, sizeof code); put32(at + 5 + sizeof code, field);
}
// Signs of Low Energy, laid out as on 9.00 around the place at "base", with other distances
static const uint8_t chip[8] = { 0xFF, 0xFE, 0x8F, 0xFE, 0xD8, 0x3F, 0x5B, 0x87 };
static void mov(uint32_t at, uint32_t v) { kernel[at - 1] = 0xBE; put32(at, v); }
static void low_energy(uint32_t base) {
    for (int i = 0; i < 4; ++i) for (int n = 0; n <= i; ++n) mov(base - 0x3000 + i * 0x100 + n * 0x10, s_le_codes[i]);
    for (int i = 0; i < 9; ++i) { if (i & 1) mov(base - 0x2000 + i * 0x50, s_le_commands[i]); else cmp(base - 0x2000 + i * 0x50, s_le_commands[i]); }
    cmp(base + 0x9000, 0x80106260); // of another driver
    memcpy(kernel + base - 0x1803, "\x48\x63\x82", 3); put32(base - 0x1800, 0x21A58 + 0x500);
    memcpy(kernel + base - 0x17EC, "\x48\x8D\xBC\x0A", 4); put32(base - 0x17E8, 0x21A58);
    for (int i = 0; i < 6; ++i) { // the second vendor, as on 5.05. After the last one the two errors
        uint32_t at = (i < 5 ? want[2 * i] : base + 0x7000) + 0x10; memset(kernel + at - 2, 0x90, 0x20);
        cmp(at, 0x06F8); kernel[at + 0xC] = 0x05; put32(at + 0xD, 0x1FAF); memcpy(kernel + at + 0x11, "\x0F\xB7\xC0\x83\xF8\x02", 6);
        if (i == 5) { put32(at + 0x40, 0x802F3401); put32(at + 0x60, 0x802F3403); }
    }
    memcpy(kernel + base - 0x50, "\x48\x8D\x05", 3); put32(base - 0x4D, 0x26E8CA0 - (base - 0x49)); // lea rax, [context]
    memcpy(kernel + base - 0x40, "\x48\x8B\x38\xE8", 4); put32(base - 0x3C, 0x10);               // mov rdi, [rax] and call
    memset(context_data, 0, sizeof context_data); memcpy(context_data + 0x20, chip, 8); context_data[1] = 0xA7; // an address, never shown
}
static int ext_state(void) { AppLinkBluetooth b; memset(&b, 0, sizeof b); bt_driver_app_state(&b); return b.extended; }
static int boot(void) { // the console starts, and OneFamily with it. -1 = Bluetooth is off
    all_log[0] = 0; last_note[0] = 0; synced = notified = entries = reads = patches = registers = bt_opens = 0;
    s_search_state = SEARCH_NOT_USED; s_search_done = false; s_search_guard_us = 0; s_bt_fd = s_bt_queue = -1; s_bt_running = s_bt_registered = false;
    memset(s_search_places, 0, sizeof s_search_places); s_ext_limit = false;
    int rc = bt_driver_init();
    if (rc == -1) assert(!patches && !bt_opens && !registers);
    return rc;
}
static void wait30(void) { now += 31000000; search_guard_poll(now); }
static void clean(void) { memset(files, 0, sizeof files); }
static bool has(const char *t) { return strstr(all_log, t) != NULL; }
static void refused(int state) { // not even one byte of the kernel changes
    static uint8_t before[TEXT];
    memcpy(before, kernel, TEXT);
    clean();
    assert(boot() == -1 && s_search_state == state && !memcmp(before, kernel, TEXT));
    assert(!exists("pending"));
    int first = reads; // the same answer at the next start, without the guard
    assert(boot() == -1 && s_search_state == state && reads == first);
}
static void accepted(void) {
    clean();
    assert(boot() == 0 && s_search_state == SEARCH_FOUND && patches == 1 && registers);
    assert(!memcmp(s_search_places, want, sizeof want) && s_discovered_lock == 0);
    for (int i = 0; i < 10; ++i) assert(get32(want[i]) == (i & 1 ? 0x0CE6 : 0x054C));
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    static const struct { uint32_t fw, first; int shift; } tables[] = { // the first place of each table
        { 0x0900, 0x5A5E56, 0x10 }, { 0x1100, 0x5A4206, 0 }, { 0x1250, 0x5B0DA6, 0 }, { 0x1302, 0x5B0DD6, 0 },
        { 0x1350, 0x5B1216, 0 }, { 0x1352, 0x5B1616, 0 }, { 0x1400, 0x5B18C6, 0 }, { 0x1402, 0x5B1D46, 0 } };
    static const uint32_t places_900[10] = { 0x5A5E56, 0x5A5E86, 0x5A66C6, 0x5A66F9, 0x5AA498, 0x5AB08A, 0x5AA84D, 0x5AAD2E, 0x5AA8CB, 0x5AADBE };
    static const uint32_t places_1402[10] = { 0x5B1D46, 0x5B1D76, 0x5B25B6, 0x5B25E9, 0x5B6378, 0x5B6F6A, 0x5B672D, 0x5B6C0E, 0x5B67AB, 0x5B6C9E };
    static const uint32_t old[] = { 0x500, 0x505, 0x550, 0x553, 0x555, 0x620, 0x650, 0x672, 0x702, 0x755, 0x803, 0x852 };
    g_daemon_config.dualsense_search = 1;

    for (unsigned t = 0; t < 8; ++t) { // every known layout, on a firmware without a table and below 9.00
        assert(allowlist_has_table(tables[t].fw));
        for (int below = 0; below < 2; ++below) {
            fresh(below ? 0x0672 : 0x1001); group(tables[t].first, tables[t].shift, 5);
            if (t == 0) assert(!memcmp(want, places_900, sizeof want));
            if (t == 7) assert(!memcmp(want, places_1402, sizeof want));
            accepted();
        }
    }
    // FW 10.01: the places that z330/AnyzBluetooth found on a console
    static const uint32_t places_1001[10] = { 0x5A5C46, 0x5A5C76, 0x5A64B6, 0x5A64E9, 0x5AA278, 0x5AAE6A, 0x5AA62D, 0x5AAB0E, 0x5AA6AB, 0x5AAB9E };
    fresh(0x1001); group(0x5A5C46, 0, 5); assert(!memcmp(want, places_1001, sizeof want)); accepted();
    for (unsigned f = 0; f < sizeof old / sizeof *old; ++f) { // anywhere in the code
        fresh(old[f]); group(0x4A0000 + f * 0x51237, f & 1 ? 0x10 : -0x20, 5); accepted();
    }
    for (int d = 0; d < 12; ++d) { fresh(0x505); group(0x4A4000 - d, 0, 5); accepted(); } // across two blocks

    // Extended mode below 9.00: only if the limit of 78 bytes is there, with both data rates and all three values
    for (int bad = -1; bad < 5; ++bad) {
        fresh(0x672); group(0x4A0000, 0, 5); limit(bad == -1 ? 0x1574 : 0x13A8);
        static const uint32_t parts[5] = { 0x46, 0x4E, 0x58 + 7, 0xA7 + 7, 0xED + 7 };
        if (bad >= 0) put32(want[0] + parts[bad], 0x99);
        accepted(); assert(s_ext_limit == (bad < 0) && ext_state() == (bad < 0 ? 0 : 3) && has(bad < 0 ? "field 0x1574" : "Safe Mode only"));
    }
    fresh(0x672); group(0x4A0000, 0, 5); limit(0x13A8); put32(want[0] + 0xA7 + 3, 0x13AC); accepted(); assert(!s_ext_limit); // another field
    for (int bad = -1; bad < 10; ++bad) { // the bit of a rate, a value, a register or an instruction is another one
        fresh(0x505); group(0x5A0937, 0, 5); limit_register(0x1574);
        static const uint8_t parts[10] = { 1, 7, 10, 15, 20, 25, 0, 31, 29, 33 };
        if (bad >= 0) kernel[want[0] + 0x79 + parts[bad]] ^= bad == 7 ? 1 : bad == 9 ? 0x40 : 2;
        accepted(); assert(s_ext_limit == (bad < 0) && ext_state() == (bad < 0 ? 0 : 3) && has(bad < 0 ? "field 0x1574" : "Safe Mode only"));
    }
    fresh(0x672); group(0x4A0000, 0, 5); accepted(); assert(!s_ext_limit && ext_state() == 3);
    fresh(0x672); group(TEXT - 0x56C0, 0, 5); limit(0x1574); accepted(); assert(s_ext_limit);
    fresh(0x1001); group(0x5A0000, 0, 5); accepted(); assert(!s_ext_limit && ext_state() == 0 && !has("78-byte")); // not needed from 9.00 on

    // Low Energy below 9.00 is only looked at. The places that bt_driver.c changes are compared by accepted()
    fresh(0x672); group_505(0x4A0000); low_energy(0x4A0000); contexts = 0; accepted();
    assert(has("second vendor 6 times, 6 recognised, keys at 0x4A7010; HCI 1003: 1 (0x49D000), 200B: 2 (0x49D100), 200C: 3 (0x49D200), 200D: 4 (0x49D300)"));
    assert(has("10 commands 8004622A@49E000 80106207@49E050 80186200@49E0A0 80086201@49E0F0 80046208@49E140 20046204@49E190") && has("1 tables 0x21A58+0x500@49E818") && contexts == 1 && context_at == 0x26E8CA0);
    assert(has("context 0x26E8CA0, lookup 0x49FFD8, chip at +0x20: FF FE 8F FE D8 3F 5B 87, Low Energy yes") && !has(" A7"));
    // All the parts are there: bt_driver.c and ble_search.c can use them. Also if OneFamily was left on by a payload that was killed
    AppLinkBluetooth link; uint32_t ctx, lock;
    #define LE_READY() (memset(&link, 0, sizeof link), bt_driver_app_state(&link), bt_driver_kernel_places(&ctx, &lock), assert(link.low_energy == bt_driver_low_energy_older() && ctx == (link.low_energy ? 0x26E8CA0 : 0)), link.low_energy)
    assert(LE_READY() && s_le.keys == 0x4A7010 && bt_driver_low_energy_table() == 0x21A58 && bt_driver_kernel_copyout() == 0x3C16B0 && has("beside 5 of 5 places, keys found, table found: Xbox Series controllers can be tried"));
    for (int i = 0; i < 6; ++i) { uint32_t at = (i < 5 ? want[2 * i] : 0x4A7000) + 0x10; put32(at, 0x045E); put32(at + 0xD, 0x10000 - 0x0B13); kernel[at + 0x16] = 16; }
    cmp(0x300000, 0x045E); cmp(0x300100, 0x057E); wait30(); assert(boot() == 0 && LE_READY() && s_le.keys == 0x4A7010 && s_le.vendors == 8);
    for (int bad = 0; bad < 14; ++bad) { // one part is not as on 9.00
        fresh(0x672); group_505(0x4A0000); low_energy(0x4A0000);
        if (bad == 0) put32(0x4A0000 - 0x2000 + 5 * 0x50, 0x20046203);
        if (bad == 1) kernel[0x4A0000 - 0x2001] = 0x90;                                // it is not compared
        if (bad == 2) cmp(0x4A0000 - 0x1FE0, 0x80106260);                              // another one between them
        if (bad == 3) { kernel[0x4A0000 - 0x2001] = 0x90; cmp(0x4A0000 - 0x4000, s_le_commands[0]); } // too far away
        if (bad == 4) { memcpy(kernel + 0x490000, kernel + 0x4A0000 - 0x1803, 0x30); } // two tables
        if (bad == 5) put32(0x4A0000 - 0x1800, 0x21A58 + 0x480);
        if (bad == 6) put32(0x4A7050, 0);                                              // errors of the sixth place
        if (bad == 7) put32(0x4A7070, 0);
        if (bad == 8) { memcpy(kernel + 0x4A7800, kernel + 0x4A7000, 0x80); }          // seven places
        if (bad == 9) put32(want[4] + 0x10 + 0xD, 0x1FAE);                             // one of the five
        if (bad == 10) for (int i = 0; i < 40; ++i) cmp(0x300000 + i * 0x40, 0x06F8);  // more than it can look at
        if (bad == 11) kernel[0x4A0000 - 0x4E] = 0x0D;                                 // context
        if (bad == 12) put32(0x4A7010 + 0xD, 0x1FAE);
        if (bad == 13) { put32(want[4] + 0x10 + 0xD, 0x1FAE); memcpy(kernel + 0x300000, kernel + 0x4A7000, 0x30); } // six, but one is somewhere else
        accepted(); assert(!LE_READY() && (bad == 11 || has("need a cable")));
    }
    context_rc = 2; fresh(0x672); group_505(0x4A0000); low_energy(0x4A0000); accepted(); assert(LE_READY()); context_rc = 0; // Bluetooth starts later: ble_search.c looks at the chip
    for (int bad = 0; bad < 4; ++bad) { // no Low Energy, two candidates, no answer yet, no context
        fresh(0x672); group_505(0x4A0000); low_energy(0x4A0000); context_rc = 0;
        if (bad == 0) context_data[0x24] = 0x98;
        if (bad == 1) memcpy(context_data + 0x40, chip, 8);
        if (bad == 2) context_rc = 2;
        if (bad == 3) kernel[0x4A0000 - 0x4E] = 0x0D;
        contexts = 0; accepted(); assert(contexts == (bad < 3) && has(bad == 0 ? "Low Energy no" : bad == 1 ? "not found (0, 2)" : bad == 2 ? "not found (2, 0)" : "the context was not found (0)"));
    }
    context_rc = 0;
    fresh(0x672); low_energy(0x4A0000); contexts = 0; refused(SEARCH_MISSING); assert(!contexts); // without the five places no more is read
    fresh(0x1001); group(0x5A0000, 0, 5); accepted(); assert(!has("Low Energy check"));             // not from 9.00 on
    // FW 5.05: the distances are others, the jumps tell which product belongs to each vendor
    fresh(0x505); group_505(0x5A0937); accepted(); assert(has("by their jumps")); wait30();
    assert(boot() == 0 && has("by their jumps, already changed") && !memcmp(s_search_places, want, sizeof want));
    for (unsigned f = 0; f < sizeof old / sizeof *old; ++f) { fresh(old[f]); group_505(0x4A0000 + f * 0x51237); accepted(); }
    fresh(0x1001); group_505(0x5A0937); accepted();
    for (int i = 0; i < 5; ++i) { // one of them is something else
        fresh(0x505); group_505(0x5A0937); kernel[want[2 * i] + (i < 2 ? 4 : 5)] ^= 1; refused(SEARCH_MISSING);
        fresh(0x505); group_505(0x5A0937); put32(want[2 * i + 1], 0x1001); refused(SEARCH_MISSING);
        fresh(0x505); group_505(0x5A0937); jump(want[2 * i], i < 2 ? 0x7000000 : 0xF0000000); refused(SEARCH_MISSING); // out of the code
    }
    fresh(0x505); group_505(0x5A0000); group_505(0x6A0000); refused(SEARCH_MISSING); assert(has("more than one group"));
    fresh(0x505); group_505(0x5A0937); cmp(want[4] - 0x900, 0x044F); jump(want[4] - 0x900, 0x20); cmp(want[4] - 0x900 + 0x26, 0x1000); refused(SEARCH_MISSING);

    // Started again without a restart: the places already hold the DualSense, beside the other comparisons with Sony
    fresh(0x505); group(0x5A5E56, 0x10, 5); accepted(); wait30();
    assert(boot() == 0 && has("already changed") && !memcmp(s_search_places, want, sizeof want));
    fresh(0x1001); group(0x5A5E56, 0x10, 5); accepted(); wait30();
    assert(boot() == 0 && has("already changed") && !memcmp(s_search_places, want, sizeof want));
    bt_driver_shutdown(); // the kernel is as before
    for (int i = 0; i < 10; ++i) assert(get32(want[i]) == (i & 1 ? 0x1000 : 0x044F));
    assert(!exists("pending"));

    fresh(0x505); refused(SEARCH_MISSING); assert(has("not found") && has("044F=0x59C869"));
    fresh(0x1001); refused(SEARCH_MISSING);
    fresh(0x505); group(0x5A0000, 0x200, 5); refused(SEARCH_MISSING);
    for (int p = 0; p < 5; ++p) { fresh(0x505); group(0x5A0000, 0, p); refused(SEARCH_MISSING); }
    fresh(0x505); group(0x5A0000, 0, 5); group(0x6A0000, 0, 5); refused(SEARCH_MISSING); assert(has("more than one group"));
    fresh(0x505); group(0x5A0000, 0, 5); // two products, and neither where it should be
    memset(kernel + want[3] - 2, 0x90, 6); cmp(want[3] - 0x20, 0x1000); cmp(want[3] + 0x18, 0x1000); refused(SEARCH_MISSING);
    fresh(0x1001); group(0x4A0000, 0, 5); refused(SEARCH_MISSING); // from 9.00 on only the usual part is read
    fresh(0x505); for (int i = 0; i < 80; ++i) cmp(0x700000 + i * 0x1000, 0x044F); group(0x5A0000, 0, 5); refused(SEARCH_MISSING); assert(has("too many"));
    fresh(0x505); group(0x5A0000, 0, 5); bad_block = 0x700000; accepted(); assert(has("1 blocks could not be read"));

    fresh(0x505); group(0x5A0000, 0, 5); kernel[copyout_offset(0x505) + 4] = 0x66; refused(SEARCH_UNKNOWN);
    assert(reads == 0 && entries == 1 && has("not recognized") && has("copyout code 554889E5"));
    fresh(0x505); kernel[1] = 'X'; refused(SEARCH_UNKNOWN); assert(reads == 0);
    fresh(0x505); entry_rc = 22; refused(SEARCH_UNKNOWN); assert(reads == 0 && has("rc=22"));
    fresh(0x505); segment(1, 1, 5, 0xFFFFFFFF82200000ULL, 0x90000000ULL); refused(SEARCH_UNKNOWN); assert(reads == 1);
    fresh(0x505); kernel[0x38] = 200; refused(SEARCH_UNKNOWN); assert(reads == 1);
    fresh(0x505); segment(1, 1, 5, 0xFFFFFFFF82201000ULL, TEXT); segment(2, 1, 6, 0xFFFFFFFF82200000ULL, 0x1000); refused(SEARCH_UNKNOWN);
    fresh(0x871); refused(SEARCH_UNKNOWN); assert(entries == 0 && reads == 0);

    // The guard: off once, again, then off for this version. The file on disk is what is left when the console stops
    fresh(0x505); group(0x5A0000, 0, 5); clean(); crash = true;
    boot(); assert(patches == 1 && exists("pending"));
    assert(boot() == -1 && s_search_state == SEARCH_CRASHED && reads == 0 && notified == 1 && !exists("pending") && exists("retry"));
    boot(); assert(patches == 1 && exists("pending"));
    assert(boot() == -1 && s_search_state == SEARCH_CRASHED && reads == 0 && exists("blocked"));
    for (int i = 0; i < 3; ++i) assert(boot() == -1 && s_search_state == SEARCH_CRASHED && reads == 0 && has("stopped twice"));
    crash = false;
    snprintf(files[file(SEARCH_BLOCKED_FILE)].text, 64, "v1.0.0 0505\n"); // another version tries again
    files[file(SEARCH_BLOCKED_FILE)].size = 12;
    assert(boot() == 0 && exists("pending")); wait30(); assert(exists("ok") && !exists("pending") && !exists("retry"));
    assert(boot() == 0 && !exists("pending"));                        // proven: no more files at each start
    s_current_fw_bcd = 0x0507; assert(boot() == 0 && exists("pending")); // another firmware is not proven
    bt_driver_shutdown(); assert(!exists("pending"));                 // closed by the user, not a crash
    clean(); fresh(0x505); group(0x5A0000, 0, 5); readonly_disk = true;
    assert(boot() == -1 && s_search_state == SEARCH_NO_GUARD && reads == 0 && entries == 0);
    readonly_disk = false; clean(); g_daemon_config.dualsense_search = 0;
    assert(boot() == -1 && s_search_state == SEARCH_OFF && reads == 0 && entries == 0 && !exists("pending"));

    // Rest mode: the driver starts again, the code is not read a second time
    g_daemon_config.dualsense_search = 1; assert(boot() == 0); reads = 0;
    bt_driver_shutdown(); assert(bt_driver_init() == 0 && reads == 0 && get32(want[0]) == 0x054C);
    // The driver refuses the controller: the kernel goes back as it was
    fresh(0x505); group(0x5A0000, 0, 5); clean(); register_rc = -1; assert(boot() == -7 && get32(want[0]) == 0x044F && get32(want[1]) == 0x1000);
    // Firmwares with a table never search
    fresh(0x0900); clean(); boot(); assert(s_search_state == SEARCH_NOT_USED && reads == 0 && !exists("pending"));
    puts("search: OK");
    return 0;
}
