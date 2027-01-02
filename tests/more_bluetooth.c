// Linux host test for the other brands over Bluetooth, next to a DualSense (Issue #154): Switch Pro Controller, Joy-Con and
// Xbox One S. /dev/bt, the kernel code and the controllers are simulated: it cannot tell whether a real console pairs with them.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
#define DUALSENSE 0xC27569F3D05ULL
#define SWITCH    0x98B6E9112233ULL
#define EDGE      0xC27569F3D06ULL
#define LEFT      0x98B6E9000001ULL
#define RIGHT     0x98B6E9000002ULL
#define XBOX      0x5CBA37000003ULL
#define SERIES    0x15CBA37000004ULL // Low Energy
#define MORE_DS(n)  (0xC27569FAA00ULL + (n))
#define MORE_JOY(n) (0x98B6E9AA0000ULL + (n)) // left, right, left, right
#define PENDING s_brands[BRAND_NINTENDO].pending
#define BLOCKED s_brands[BRAND_NINTENDO].blocked
#define PROVEN  s_brands[BRAND_NINTENDO].proven
static uint8_t kernel[AOB_SAFE_SCAN_END + 0x1000];
static uint64_t now = 1000000;
static uint8_t events[64][16];
static struct { uint64_t address; int size; uint8_t data[80]; } reports[64];
static int event_count, report_count, fd_open, ds_entries, sw_entries, slots_open, register_rc, kexec_rc, output_rc;
static OrbisPadData last_pad[4];
static uint32_t firmware, last_vid, last_pid;
static uint8_t out[64][80];
static int out_count;
static char all_log[1 << 18];

// The controller: which reports it sends, and whether the link takes the long ones
static bool full_mode, link_short, no_answers, disk_full;
static int commands[256];

// Files of the crash guard
static struct { char name[64], text[64]; } files[12];
static int file_index(const char *p, bool create) {
    for (int i = 0; i < 12; i++) if (!strcmp(files[i].name, p)) return i;
    for (int i = 0; create && i < 12; i++) if (!files[i].name[0]) { strcpy(files[i].name, p); files[i].text[0] = 0; return i; }
    return -1;
}
static bool has_file(const char *p) { return file_index(p, false) >= 0; }

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) printf("[%7.3f] %s\n", now / 1e6, t); }
static bool logged(const char *t) { return strstr(all_log, t) != NULL; }
void app_link_input(int slot, uint32_t pressed) {}
static char notified[256];
void daemon_notify(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(notified, sizeof notified, f, a); va_end(a); }
uint64_t daemon_sys_time_us(void) { return now; }
uint64_t sceKernelGetProcessTime(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { assert(!fd_open); fd_open = 1; event_count = report_count = 0; return 3; }
    int i = strstr(p, "bt_nintendo.") || strstr(p, "bt_xbox") || strstr(p, "bt_both") || strstr(p, "bt_edge") || strstr(p, "bluetooth.") || (strstr(p, "bt_output") && !(disk_full && flags)) ? file_index(p, flags != 0) : -1;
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
int daemon_sys_usleep(uint32_t us) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = firmware << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) { last_vid = vid; last_pid = pid; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return s + 1; }
int32_t vpad_get_slot_user_id(int s) { return -1; }
int daemon_sys_load_prx(const char *n, int *h) { return -1; }
int daemon_kernel_load_start_module(const char *p, int *h) { return -1; }
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) {
    for (int i = 0; i < 4; i++) if (!(slots_open >> i & 1)) { slots_open |= 1 << i; *slot = i; return 0; }
    return -1;
}
int vpad_send_data_slot(int s, const OrbisPadData *d) { assert(slots_open >> s & 1); last_pad[s] = *d; return 0; }
void vpad_slot_close(int s) { assert(slots_open >> s & 1); slots_open &= ~(1 << s); }

static bool no_ids;                     // a console that does not tell which controller it is
static uint32_t xbox_id = 0x045E02FD, series_id = 0x045E0B13;
static uint32_t identity(uint64_t a) {
    if (a >> 8 == MORE_DS(0) >> 8) return 0x054C0CE6;
    if (a >> 8 == MORE_JOY(0) >> 8) return a & 1 ? 0x057E2007 : 0x057E2006;
    return a == DUALSENSE ? 0x054C0CE6 : a == EDGE ? 0x054C0DF2 : a == SWITCH ? 0x057E2009 : a == LEFT ? 0x057E2006 : a == RIGHT ? 0x057E2007 : a == XBOX ? xbox_id : a == SERIES ? series_id : 0;
}
static void event(int type, uint64_t a) { uint8_t *e = events[event_count++]; memset(e, 0, 16); e[0] = type; memcpy(e + 8, &a, 8); if ((type == 0x18 || type == 0x19) && !no_ids) { uint32_t id = identity(a); e[4] = id; e[5] = id >> 8; e[6] = id >> 16; e[7] = id >> 24; } }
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

// Joy-Con: one of each. The left one is "side 0"
static struct { bool full; uint8_t buttons, shared; int x, y; uint8_t imu[36]; int lights, sent; uint8_t rumble[10]; } joy[2];
static uint64_t joy_address(int side) { return side ? RIGHT : LEFT; }
static void joy_full(int side, int id) {
    uint8_t r[49] = { id, counter++, 0x8E, side ? joy[1].buttons : 0, joy[side].shared, side ? 0 : joy[0].buttons };
    int x = joy[side].x + 2048, y = joy[side].y + 2048;
    uint8_t *s = r + (side ? 9 : 6); s[0] = x; s[1] = x >> 8 | (y & 15) << 4; s[2] = y >> 4;
    if (id == 0x30) memcpy(r + 13, joy[side].imu, 36);
    input(joy_address(side), r, 49);
}
static void joy_simple(int side, int b0, int b1, int hat) { uint8_t r[12] = { 0x3F, b0, b1, hat, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80 }; input(joy_address(side), r, 12); }
static void joy_output(int side, const uint8_t *d, int size) {
    joy[side].sent++;
    if (d[0] == 0x10) { assert(size == 10); memcpy(joy[side].rumble, d, 10); return; }
    assert(d[0] == 0x01 && size == 12);
    if (d[10] == 0x03) joy[side].full = d[11] == 0x30;
    if (d[10] == 0x30) joy[side].lights = d[11];
    if (link_short) return;
    uint8_t r[49] = { 0x21, counter++, 0x8E }; r[13] = 0x80; r[14] = d[10]; joy_full(side, 0x21);
    memcpy(reports[report_count - 1].data + 2 + 13, r + 13, 2);
}

static uint8_t ds_out[80];
static uint8_t xbox_out[9]; static int xbox_count;
static uint64_t xbox_address = XBOX;
static void xbox_report(const char *hex) { uint8_t r[80]; int n = 0; unsigned x; while (sscanf(hex + 2 * n, "%2x", &x) == 1) r[n++] = x; input(xbox_address, r, n); }

static uint32_t place[10]; // vendor and product of the DualSense
static uint32_t get32(uint32_t at) { return code_u32(kernel + at); }
static void put32(uint32_t at, uint32_t v) { memcpy(kernel + at, &v, 4); }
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
// The sixth place, where the keys of Low Energy are saved: vendor, product, limit, then the two errors
#define SAVE 0x5B2BF3
static void install_save(uint32_t at) {
    static const uint8_t code[] = { 0x3D, 0xF8, 0x06, 0, 0, 0x75, 0x4D, 0x0F, 0xB7, 0x43, 0x2A, 0x05, 0xAF, 0x1F, 0, 0, 0x66, 0x83, 0xF8, 0x02, 0x73, 0x3E };
    memcpy(kernel + at - 1, code, sizeof code); kernel[at + 0x33] = 0xBA; put32(at + 0x34, 0x802F3401); kernel[at + 0x56] = 0xBA; put32(at + 0x57, 0x802F3403);
}
static bool saves(uint16_t vid, uint16_t pid) { return vid == get32(SAVE) && (uint16_t)(pid + get32(SAVE + 11)) < kernel[SAVE + 18]; }
// After the product of the DualSense: the jump that refuses the others. The fourth place has "mov" before it
static const uint8_t jump_900[5][14] = { { 0x0F, 0x85, 0x62, 0x01 }, { 0x75, 0x11 }, { 0x0F, 0x85, 0x8B, 0xFB, 0xFF, 0xFF },
    { 0x66, 0x89, 0x75, 0xC0, 0x48, 0x89, 0x55, 0xB8, 0x89, 0x45, 0xA8, 0x89, 0x4D, 0xB0 }, { 0x0F, 0x85, 0x5F, 0xF4, 0xFF, 0xFF } };
static const uint32_t jump_at[5] = { 0x5A5E8B, 0x5A66FD, 0x5AB08F, 0x5AAD41, 0x5AADC3 }; // the byte that changes
static bool edge_original(void) { static const uint8_t v[5] = { 0x85, 0x75, 0x85, 0x85, 0x85 }; for (int i = 0; i < 5; i++) if (kernel[jump_at[i]] != v[i]) return false; return true; }
static bool sony(uint16_t pid) { // what the code does with a Sony product, at all five places
    for (int i = 0; i < 5; i++) { uint8_t j = kernel[jump_at[i]]; if ((j & 15) == 5 ? pid != get32(place[2 * i + 1]) : pid < get32(place[2 * i + 1])) return false; }
    return true;
}
static void install(void) {
    memset(kernel, 0xCC, sizeof kernel);
    install_save(SAVE);
    for (int i = 0; i < 5; i++) {
        for (int k = 0; k < 48; k++) { unsigned x; sscanf(code_900[i] + 2 * k, "%2x", &x); kernel[layout_900[i][2] - 3 + k] = x; }
        place[2 * i] = layout_900[i][0]; place[2 * i + 1] = layout_900[i][1];
        uint32_t p = layout_900[i][1];
        if (i == 3) { kernel[p - 2] = 0x81; kernel[p - 1] = 0xF9; } else if (i > 1) kernel[p - 1] = 0x3D;
        put32(p, 0x0CE6); memcpy(kernel + p + 4, jump_900[i], 14); if (i == 3) memcpy(kernel + p + 18, "\x0F\x85\xE1\xF4\xFF\xFF", 6);
        assert(get32(layout_900[i][2]) == 0x06F8 && get32(layout_900[i][3]) == 0x1FAF);
    }
}
static uint32_t limit_at(int i) { uint32_t c = layout_900[i][3] + 4; while (!(kernel[c] == 0x66 && kernel[c + 1] == 0x83) && !(kernel[c] == 0x0F && kernel[c + 1] == 0xB7 && kernel[c + 3] == 0x83)) c++; return c + (kernel[c] == 0x66 ? 3 : 5); }
// FW 5.05 (Issue #161) compares 32 bits: movzx r, r16 and cmp r, 2, in place of cmp r16, 2
static void install_505(void) {
    install();
    for (int i = 0; i < 5; i++) {
        uint32_t c = limit_at(i) - 3; uint8_t reg = kernel[c + 2] & 7;
        uint8_t code[6] = { 0x0F, 0xB7, 0xC0 | reg << 3 | reg, 0x83, 0xF8 | reg, 2 };
        memmove(kernel + c + 6, kernel + c + 4, 8); memcpy(kernel + c, code, 6); assert(limit_at(i) == c + 5);
    }
}
static bool original(void) { for (int i = 0; i < 5; i++) if (get32(layout_900[i][2]) != 0x06F8 || get32(layout_900[i][3]) != 0x1FAF || kernel[limit_at(i)] != 2) return false; return saves(0x06F8, 0xE051) && saves(0x06F8, 0xE052) && !saves(0x06F8, 0xE053); }
// All the brands at the same time: the changed bytes run on this computer, with the registers of 9.00, in a copy of the kernel.
// Where the five checks go when they accept and when they refuse
static const uint32_t goes_to[5][2] = { { 0x5A5E90, 0x5A5FF2 }, { 0x5A66FF, 0x5A6710 }, { 0x5AB094, 0x5AAC1F }, { 0x5AAD46, 0x5AA227 }, { 0x5AADC8, 0x5AA227 } };
#define COPY_AT 0x5A0000
static uint8_t *copy;
static uint64_t stack_of[32]; // [rbp - 8 * k] = stack_of[16 - k]
int run_check(void *code, uint64_t vid, uint64_t pid, const void *device, void *rbp);
__asm__(".text\nrun_check:\n push %rbx\n push %rbp\n push %r12\n push %r14\n mov %rdi, %r11\n mov %rdx, %r12\n mov %rcx, %rbx\n mov %rcx, %r14\n"
        " mov %r8, %rbp\n mov %esi, %eax\n mov %rcx, %rdx\n mov %esi, %ecx\n call *%r11\n pop %r14\n pop %r12\n pop %rbp\n pop %rbx\n ret\n");
static void copy_kernel(void) {
    if (!copy) copy = mmap(NULL, 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(copy != MAP_FAILED); memcpy(copy, kernel + COPY_AT, 0x10000);
    for (int i = 0; i < 5; i++) for (int k = 0; k < 2; k++) memcpy(copy + goes_to[i][k] - COPY_AT, k ? "\x31\xC0\xC3" : "\xB8\x01\x00\x00\x00\xC3", k ? 3 : 6);
    memcpy(copy + 0x5AA882 - COPY_AT, "\xE9\xBF\x04\x00\x00", 5); // the end of the jump, which code_900 does not have
}
static bool runs(int i, uint16_t vid, uint16_t pid) {
    static uint8_t device[64]; *(uint16_t *)(device + 0x28) = vid; *(uint16_t *)(device + 0x2A) = pid;
    memset(stack_of, 0, sizeof stack_of);
    uint32_t start = layout_900[i][2] - (i < 2 ? 2 : 1);
    if (!i) { // its device is in rax, and the vendor in ecx: "mov rax, rdx" first
        static uint8_t *first; if (!first) first = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        uint8_t code[] = { 0x48, 0x89, 0xD0, 0x49, 0xBB, 0, 0, 0, 0, 0, 0, 0, 0, 0x41, 0xFF, 0xE3 }; void *to = copy + start - COPY_AT; memcpy(code + 5, &to, 8); memcpy(first, code, sizeof code);
        return run_check(first, vid, pid, device, stack_of + 16);
    }
    return run_check(copy + start - COPY_AT, vid, pid, device, stack_of + 16);
}
static bool both_on(void) { return get32(layout_900[0][2]) == 0x045E && kernel[layout_900[0][2] + 4] == 0x74; }
static bool accepts(uint16_t vid, uint16_t pid) { // what the changed code does, at all five places
    if (both_on()) { copy_kernel(); for (int i = 0; i < 5; i++) if (!runs(i, vid, pid)) return false; return true; }
    for (int i = 0; i < 5; i++) if (vid != get32(layout_900[i][2]) || (uint16_t)(pid + get32(layout_900[i][3])) >= kernel[limit_at(i)]) return false;
    return true;
}

static int code_reads, code_rc, edge_entries, edge_rc, edge_kexecs;
static uint16_t registered[32]; static int register_max = 32, both_rc; static uint32_t both_late; // a byte that changes just before patch_both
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
        if (a == (long)read_code_chunk) { struct CodeReadRequest *r = (void *)b; code_reads++; if (code_rc) return code_rc; memcpy(r->data, kernel + r->offset, sizeof r->data); return 0; }
        if (a == (long)patch_second_vendor) {
            struct SecondRequest *r = (void *)b;
            if (kexec_rc) return kexec_rc;
            int rc = find_second_vendor(kernel, r);
            if (rc == 0) write_second_vendor(kernel, r);
            return rc;
        }
        if (a == (long)patch_both) {
            struct BothRequest *r = (void *)b;
            if (both_rc) return both_rc;
            if (both_late) kernel[both_late] ^= 1;
            int rc = find_both(kernel, r);
            if (rc == 0) write_both(kernel, r);
            return rc;
        }
        if (a == (long)patch_edge) {
            struct EdgeRequest *r = (void *)b; edge_kexecs++;
            int rc = find_edge_places(kernel, r);
            if (rc == 0) write_edge_places(kernel, r);
            return rc;
        }
        return a == (long)controller_capacity ? 1 : 0;
    }
    if (n != SYS_IOCTL) return 0;
    assert(a == 3 && fd_open);
    uint16_t *id = (void *)c;
    if (b == 0x8004622BL && id[0] != 0x054C) { assert(accepts(id[0], id[1])); if (register_rc || sw_entries >= register_max) return 2; registered[sw_entries++] = id[1]; return 0; }
    if (b == 0x8004622CL && id[0] != 0x054C) { assert(sw_entries && registered[sw_entries - 1] == id[1]); sw_entries--; return 0; }
    if (b == 0x8004622BL && !sony(id[1])) return 0x802F3701L;
    if (b == 0x8004622CL) assert(sony(id[1]));
    int *entries = id[1] == 0x0DF2 ? &edge_entries : &ds_entries;
    if (b == 0x8004622BL) { if (id[1] == 0x0DF2 && edge_rc) return edge_rc; ++*entries; return 0; }
    if (b == 0x8004622CL) { --*entries; return 0; }
    if (b == 0x80206232L) {
        struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
        if (r->address == SERIES) { // Low Energy: only the data, at most 20 bytes, without the number of the report
            if (output_rc) return output_rc;
            assert(r->id == 3 && r->size == 8); xbox_out[0] = 3; memcpy(xbox_out + 1, r->d, 8); xbox_count++; return 0;
        }
        assert(r->id == r->d[0]);
        if (r->address >> 8 == MORE_JOY(0) >> 8) return 5; // only its short reports
        if (r->address == DUALSENSE || r->address == EDGE || r->address >> 8 == MORE_DS(0) >> 8) { memcpy(ds_out, r->d, r->size < 80 ? r->size : 80); return 0; }
        if (output_rc) return output_rc;
        if (r->address == XBOX) { assert(r->size == 9 && r->d[0] == 3); memcpy(xbox_out, r->d, 9); xbox_count++; return 0; }
        if (r->address != SWITCH) { joy_output(r->address == RIGHT, r->d, (int)r->size); return 0; }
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

static void run(double s) {
    static uint64_t next;
    for (uint64_t end = now + (uint64_t)(s * 1e6); now < end; now += 4000) {
        if (now >= next && event_count < 56) {
            if (full_mode && s_devices[0].address) full_report();
            for (int k = 0; k < 2; k++) if (joy[k].full && bt_dev_find(joy_address(k))) joy_full(k, 0x30);
            next = now + 16000;
        }
        bt_driver_poll_step();
    }
}
static void stop(void) {
    bt_driver_shutdown();
    assert(!fd_open && !ds_entries && !sw_entries && !edge_entries && edge_original() && !slots_open && original() && !has_file(EDGE_PENDING_FILE) && !has_file(PENDING));
}
static void start(void) {
    if (fd_open) stop();
    all_log[0] = 0; full_mode = link_short = no_answers = false; out_count = 0; output_rc = 0; held0 = held1 = held2 = 0; stick_x = 2048; event_count = report_count = 0; xbox_count = 0; memset(joy, 0, sizeof joy);
    memset(commands, 0, sizeof commands);
    int rc = bt_driver_init(); assert(rc == 0 && ds_entries == 4);
}
static AppLinkPad app[4];
static int app_pads(void) { return bt_driver_app_pads(app, 0, 4); }
static int state(void) { AppLinkBluetooth b = { 0 }; bt_driver_app_state(&b); return b.more; }

#define CENTERED(p) ((p).leftStick.x >= 126 && (p).leftStick.x <= 129 && (p).leftStick.y >= 126 && (p).leftStick.y <= 129)
static void hold(int side, int buttons, int shared) { joy[side].buttons = buttons; joy[side].shared = shared; run(0.05); }
static void connect(uint64_t a) { event(0x18, a); run(0.01); }
static void test_joycon(void) {
    AppLinkPad *a = app;
    g_daemon_config.more_bluetooth = 1; g_daemon_config.touchpad_combo_modifier = CONFIG_COMBO_MOD_DISABLED;
    // Connected, and nothing more: no virtual pad, the lights are still running, and the app asks how it is held
    start(); joy[1].x = 120; joy[1].y = -150; connect(RIGHT); joy_simple(1, 0, 0, 8); run(1);
    assert(!slots_open && joy[1].full && s_devices[0].sw_full && !joy[1].lights && s_devices[0].sw_step == SW_STEP_LIGHTS && strstr(notified, "Joy-Con (right): press L + R, or SL + SR"));
    assert(app_pads() == 1 && !strcmp(a->type, "joycon_wait") && !strcmp(a->name, "Joy-Con (right)") && a->slot == -1 && a->vid == 0x057E && a->pid == 0x2006 && a->battery == 100);
    hold(1, 0x40, 0); hold(1, 0x10, 0); hold(1, 0x0F, 0x3F); assert(!slots_open); // R alone, SR alone, other buttons

    // SL + SR: the right one sideways. A, X, B, Y are bottom, right, left, top
    hold(1, 0x30, 0); run(0.3); hold(1, 0, 0);
    assert(slots_open == 1 && joy[1].lights == 1 && app_pads() == 1 && !strcmp(a->type, "joycon_right") && a->slot == 0 && a->motion && a->vibration);
    assert(last_pad[0].buttons == 0 && CENTERED(last_pad[0]) && last_vid == 0x057E && last_pid == 0x2006); // the middle was measured
    static const struct { int buttons, shared; uint32_t want; } right[] = {
        { 8, 0, DS4_BUTTON_CROSS }, { 2, 0, DS4_BUTTON_CIRCLE }, { 4, 0, DS4_BUTTON_SQUARE }, { 1, 0, DS4_BUTTON_TRIANGLE }, { 0x20, 0, DS4_BUTTON_L1 }, { 0x10, 0, DS4_BUTTON_R1 },
        { 0x40, 0, DS4_BUTTON_L2 }, { 0x80, 0, DS4_BUTTON_R2 }, { 0, 2, DS4_BUTTON_OPTIONS }, { 0, 4, DS4_BUTTON_L3 }, { 0, 0x10, DS4_BUTTON_PS } };
    static const struct { int buttons, shared; uint32_t want; } left[] = {
        { 8, 0, DS4_BUTTON_CROSS }, { 1, 0, DS4_BUTTON_CIRCLE }, { 2, 0, DS4_BUTTON_SQUARE }, { 4, 0, DS4_BUTTON_TRIANGLE }, { 0x20, 0, DS4_BUTTON_L1 }, { 0x10, 0, DS4_BUTTON_R1 },
        { 0x40, 0, DS4_BUTTON_L2 }, { 0x80, 0, DS4_BUTTON_R2 }, { 0, 1, DS4_BUTTON_OPTIONS }, { 0, 8, DS4_BUTTON_L3 }, { 0, 0x20, DS4_BUTTON_PS } };
    for (int letters = 0; letters < 2; letters++) { // the setting for the letters does not turn them
        g_daemon_config.switch_positional = !letters;
        for (int i = 0; i < 11; i++) { hold(1, right[i].buttons, right[i].shared); assert(last_pad[0].buttons == right[i].want); }
    }
    g_daemon_config.switch_positional = 1;
    hold(1, 0, 0); joy[1].y += 1300; run(0.05); assert(last_pad[0].leftStick.x == 255 && last_pad[0].leftStick.y >= 126 && last_pad[0].leftStick.y <= 129); // its up is to the right
    joy[1].y -= 1300; joy[1].x += 1300; run(0.05); assert(last_pad[0].leftStick.y == 255 && last_pad[0].leftStick.x >= 126 && last_pad[0].leftStick.x <= 129);
    joy[1].x -= 1300;
    // Lying on the table with the buttons up the right one measures -1 g: up is up. Turned around that axis: the same axis
    for (int k = 0; k < 3; k++) { joy[1].imu[12 * k + 5] = 0xF0; joy[1].imu[12 * k + 10] = 0xE8; joy[1].imu[12 * k + 11] = 3; }
    run(0.05); assert(last_pad[0].vel.y > 0.99f && last_pad[0].vel.y < 1.01f && last_pad[0].acell.y < -1 && !last_pad[0].acell.x && !last_pad[0].acell.z);
    memset(joy[1].imu, 0, 36);
    for (int k = 0; k < 3; k++) { joy[1].imu[12 * k + 1] = 0x10; } // its front goes down: held sideways that is a side
    run(0.05); assert(last_pad[0].vel.x > 0.99f || last_pad[0].vel.x < -0.99f);
    // One motor for both
    bt_driver_send_rumble_slot(0, 255, 0, NULL); assert(!memcmp(joy[1].rumble + 2, joy[1].rumble + 6, 4) && joy[1].rumble[5] > 0x40);
    // L and R in a game do not join two that play alone. It stays when it connects again, also in the 10 s of the choice
    run(10); connect(LEFT); joy_simple(0, 0, 0, 8); run(1); hold(0, 0x30, 0); hold(0, 0, 0); assert(slots_open == 3 && app_pads() == 2);
    for (int i = 0; i < 11; i++) { hold(0, left[i].buttons, left[i].shared); assert(last_pad[1].buttons == left[i].want); }
    hold(0, 0, 0); joy[0].y = 1300; run(0.05); assert(last_pad[1].leftStick.x == 0); joy[0].y = 0; joy[0].x = 1300; run(0.05); assert(last_pad[1].leftStick.y == 0 && last_pad[1].leftStick.x >= 126); joy[0].x = 0;
    run(10); joy[1].buttons = 0x40; hold(0, 0x40, 0); assert(slots_open == 3 && last_pad[0].buttons == DS4_BUTTON_L2); joy[1].buttons = 0; hold(0, 0, 0);
    joy[1].full = false; event(0x19, RIGHT); run(0.1); assert(app_pads() == 1 && slots_open == 3); connect(RIGHT); joy_simple(1, 0, 0, 8); run(0.5); hold(1, 8, 0); assert(slots_open == 3 && last_pad[0].buttons == DS4_BUTTON_CROSS && app_pads() == 2);

    // L + R: one controller. Every button of both sides, both sticks, the motion of the right one, both motors
    start(); connect(LEFT); joy_simple(0, 0, 0, 8); run(0.5); connect(RIGHT); joy_simple(1, 0, 0, 8); run(0.5); assert(app_pads() == 2 && !slots_open);
    joy[1].buttons = 0x40; hold(0, 0x40, 0); run(0.5);
    assert(slots_open == 1 && app_pads() == 1 && !strcmp(a->type, "joycon_pair") && !strcmp(a->name, "Joy-Con (left + right)") && a->pid == 0x200E && a->motion && a->vibration && joy[0].lights == 1 && joy[1].lights == 1);
    assert(last_pad[0].buttons == (DS4_BUTTON_L1 | DS4_BUTTON_R1)); joy[1].buttons = 0; hold(0, 0, 0); assert(!last_pad[0].buttons && last_pid == 0x200E);
    static const struct { int side, buttons, shared; uint32_t want; } both[] = {
        { 0, 1, 0, DS4_BUTTON_DPAD_DOWN }, { 0, 2, 0, DS4_BUTTON_DPAD_UP }, { 0, 4, 0, DS4_BUTTON_DPAD_RIGHT }, { 0, 8, 0, DS4_BUTTON_DPAD_LEFT }, { 0, 0x80, 0, DS4_BUTTON_L2 },
        { 0, 0, 1, DS4_BUTTON_SHARE }, { 0, 0, 8, DS4_BUTTON_L3 }, { 0, 0, 0x20, DS4_BUTTON_TOUCHPAD }, { 1, 8, 0, DS4_BUTTON_CIRCLE }, { 1, 4, 0, DS4_BUTTON_CROSS }, { 1, 2, 0, DS4_BUTTON_TRIANGLE },
        { 1, 1, 0, DS4_BUTTON_SQUARE }, { 1, 0x80, 0, DS4_BUTTON_R2 }, { 1, 0, 2, DS4_BUTTON_OPTIONS }, { 1, 0, 4, DS4_BUTTON_R3 }, { 1, 0, 0x10, DS4_BUTTON_PS }, { 0, 0x30, 0, 0 }, { 1, 0x30, 0, 0 } };
    run(10); // SL + SR has no meaning after the choice
    for (unsigned i = 0; i < sizeof both / sizeof both[0]; i++) { hold(both[i].side, both[i].buttons, both[i].shared); assert(last_pad[0].buttons == both[i].want); hold(both[i].side, 0, 0); }
    joy[0].buttons = 2; joy[1].buttons = 4; joy[0].y = 1300; joy[1].x = -1300; run(0.05);
    assert(last_pad[0].buttons == (DS4_BUTTON_DPAD_UP | DS4_BUTTON_CROSS) && last_pad[0].leftStick.y == 0 && last_pad[0].rightStick.x == 0); joy[0].buttons = joy[1].buttons = 0; joy[0].y = joy[1].x = 0;
    for (int k = 0; k < 3; k++) { joy[1].imu[12 * k + 5] = 0xF0; joy[0].imu[12 * k + 1] = 0x10; } run(0.05); assert(last_pad[0].vel.y > 0.99f && last_pad[0].vel.y < 1.01f && last_pad[0].vel.z < 0.01f);
    bt_driver_send_rumble_slot(0, 255, 0, NULL); assert(joy[0].rumble[5] > 0x40 && !memcmp(joy[1].rumble + 6, "\x00\x01\x40\x40", 4)); // the left one has the strong motor
    bt_driver_send_rumble_slot(0, 0, 255, NULL); assert(joy[1].rumble[7] > 0x40 && !memcmp(joy[0].rumble + 2, "\x00\x01\x40\x40", 4));
    // One goes away: nothing stays pressed, the pad waits, and it goes on when it is back
    joy[1].buttons = 4; hold(0, 2, 0); joy[1].full = false; event(0x19, RIGHT); run(0.1);
    assert(slots_open == 1 && !last_pad[0].buttons && app_pads() == 1 && !strcmp(a->type, "joycon_wait") && !strcmp(a->name, "Joy-Con (left)") && a->slot == -1);
    joy[1].buttons = 0; connect(RIGHT); joy_simple(1, 0, 0, 8); run(0.5); assert(slots_open == 1 && last_pad[0].buttons == DS4_BUTTON_DPAD_UP && app_pads() == 1 && !strcmp(a->type, "joycon_pair"));
    joy[0].buttons = 0; joy[0].full = false; event(0x19, LEFT); run(0.1); assert(app_pads() == 1 && !strcmp(a->name, "Joy-Con (right)"));
    // The one that is left can play alone, and the other one is asked again
    hold(1, 0x30, 0); run(0.3); hold(1, 8, 0); assert(slots_open == 1 && last_pad[0].buttons == DS4_BUTTON_CROSS && app_pads() == 1 && !strcmp(a->type, "joycon_right"));
    hold(1, 0, 0); connect(LEFT); joy_simple(0, 0, 0, 8); run(0.5); assert(app_pads() == 2 && slots_open == 1);
    // Just connected, both: L + R changes it
    joy[1].full = false; event(0x19, RIGHT); run(0.1); connect(RIGHT); joy_simple(1, 0, 0, 8); run(0.5); joy[1].buttons = 0x40; hold(0, 0x40, 0); assert(app_pads() == 1 && !strcmp(a->type, "joycon_pair") && a->slot >= 0);
    // and SL + SR on the left one, which has the virtual pad: the right one waits
    joy[1].buttons = 0; hold(0, 0x30, 0); assert(app_pads() == 2 && !strcmp(app[0].type[8] == 'w' ? app[1].type : app[0].type, "joycon_left"));
    // The half that has no virtual pad stays away for 10 minutes: the pad is closed and the other half is asked again
    start(); connect(LEFT); joy_simple(0, 0, 0, 8); connect(RIGHT); joy_simple(1, 0, 0, 8); run(0.5); joy[1].buttons = 0x40; hold(0, 0x40, 0); assert(slots_open == 1);
    joy[0].buttons = joy[1].buttons = 0; joy[1].full = false; event(0x19, RIGHT); run(0.1); bt_dev_find(RIGHT)->away_since = now - BT_PAD_GRACE_US - 1; run(0.05);
    assert(!slots_open && !bt_dev_find(RIGHT) && app_pads() == 1 && !strcmp(a->type, "joycon_wait") && strstr(notified, "(Player 1) Disconnected"));
    joy[0].full = false; event(0x19, LEFT); run(0.1); assert(!bt_dev_find(LEFT) && app_pads() == 0); // nothing is kept for one that waits

    // Only the short reports arrive: the stick has eight directions. Alone and together
    start(); link_short = true; connect(LEFT); joy_simple(0, 0, 0, 8); connect(RIGHT); joy_simple(1, 0, 0, 8); run(3); assert(s_devices[0].sw_basic && !slots_open);
    joy_simple(0, 0x30, 0, 8); run(0.05); joy_simple(0, 0, 0, 0); run(0.05);
    assert(slots_open == 1 && last_pad[0].leftStick.y == 0 && last_pad[0].leftStick.x >= 126 && last_pad[0].leftStick.x <= 129 && app_pads() == 2 && !strcmp(a->type, "joycon_left") && !a->motion && !a->vibration);
    static const uint32_t simple[8] = { DS4_BUTTON_CROSS, DS4_BUTTON_CIRCLE, DS4_BUTTON_SQUARE, DS4_BUTTON_TRIANGLE, DS4_BUTTON_L1, DS4_BUTTON_R1 };
    for (int i = 0; i < 6; i++) { joy_simple(0, 1 << i, 0, 8); run(0.05); assert(last_pad[0].buttons == simple[i]); }
    joy_simple(0, 0, 0x40 | 0x20 | 0x04 | 0x01, 2); run(0.05); assert(last_pad[0].buttons == (DS4_BUTTON_L2 | DS4_BUTTON_PS | DS4_BUTTON_L3 | DS4_BUTTON_OPTIONS) && last_pad[0].leftStick.x == 255);
    run(9.5); assert(last_pad[0].leftStick.x == 255); // held
    start(); link_short = true; connect(LEFT); connect(RIGHT); joy_simple(0, 0, 0x40, 8); joy_simple(1, 0, 0x40, 8); run(0.05); assert(slots_open == 1);
    joy_simple(1, 0, 0, 8); joy_simple(0, 4, 0, 6); run(0.05); // the button and the stick that point up when it is held upright
    assert(last_pad[0].buttons == DS4_BUTTON_DPAD_UP && last_pad[0].leftStick.y == 0 && last_pad[0].leftStick.x >= 126 && last_pad[0].leftStick.x <= 129);
    joy_simple(0, 0, 0, 8); joy_simple(1, 1, 0x20 & 0, 2); run(0.05); assert(last_pad[0].buttons == DS4_BUTTON_CIRCLE && last_pad[0].rightStick.y == 0 && CENTERED(last_pad[0]));
    joy_simple(1, 0, 0x12, 3); run(0.05); assert(last_pad[0].buttons == (DS4_BUTTON_OPTIONS | DS4_BUTTON_PS) && last_pad[0].rightStick.x > 200 && last_pad[0].rightStick.y < 50);

    // All virtual pads are taken: it keeps waiting
    start(); connect(LEFT); joy_simple(0, 0, 0, 8); run(0.5); slots_open = 15; hold(0, 0x30, 0); assert(app_pads() == 1 && !strcmp(a->type, "joycon_wait")); hold(0, 0, 0); slots_open = 0;
    run(3); hold(0, 0x30, 0); assert(slots_open == 1 && !strcmp((app_pads(), a->type), "joycon_left"));
    g_daemon_config.touchpad_combo_modifier = 2; stop();
}

static void test_xbox(void) {
    g_daemon_config.more_bluetooth = 3; start();
    assert(state() == MORE_ON && sw_entries == 8 && registered[0] == 0x02FD && registered[1] == 0x02E0 && accepts(0x045E, 0x02E0) && accepts(0x045E, 0x02FD) && !accepts(0x045E, 0x02DF) && !accepts(0x045E, 0x02FE) && !accepts(0x045E, 0x0B13) && !accepts(0x057E, 0x2009) && !accepts(0x06F8, 0xE051));
    connect(XBOX); xbox_report("0100800080008000800000000000000000"); run(0.05);
    assert(slots_open == 1 && app_pads() == 1 && !strcmp(app[0].type, "xboxone") && !strcmp(app[0].name, "Xbox One S Controller") && app[0].vid == 0x045E && app[0].pid == 0x02E0 && app[0].bluetooth && app[0].vibration && !app[0].motion && app[0].battery == -1);
    assert(!last_pad[0].buttons && CENTERED(last_pad[0]) && last_pad[0].rightStick.x >= 127 && last_pad[0].rightStick.x <= 128 && last_vid == 0x045E && last_pid == 0x02E0);
    static const struct { const char *report; uint32_t want; } later[] = {
        { "0100800080008000800000000000010000", DS4_BUTTON_CROSS }, { "0100800080008000800000000000020000", DS4_BUTTON_CIRCLE }, { "0100800080008000800000000000080000", DS4_BUTTON_SQUARE }, { "0100800080008000800000000000100000", DS4_BUTTON_TRIANGLE },
        { "0100800080008000800000000000400000", DS4_BUTTON_L1 }, { "0100800080008000800000000000800000", DS4_BUTTON_R1 }, { "0100800080008000800000000000000800", DS4_BUTTON_OPTIONS }, { "0100800080008000800000000000000001", DS4_BUTTON_SHARE },
        { "0100800080008000800000000000002000", DS4_BUTTON_L3 }, { "0100800080008000800000000000004000", DS4_BUTTON_R3 }, { "010080008000800080ff03000000000000", DS4_BUTTON_L2 }, { "0100800080008000800000ff0300000000", DS4_BUTTON_R2 },
        { "0100800080008000800000000001000000", DS4_BUTTON_DPAD_UP }, { "0100800080008000800000000002000000", DS4_BUTTON_DPAD_UP | DS4_BUTTON_DPAD_RIGHT }, { "0100800080008000800000000003000000", DS4_BUTTON_DPAD_RIGHT }, { "0100800080008000800000000005000000", DS4_BUTTON_DPAD_DOWN },
        { "0100800080008000800000000006000000", DS4_BUTTON_DPAD_DOWN | DS4_BUTTON_DPAD_LEFT }, { "0100800080008000800000000007000000", DS4_BUTTON_DPAD_LEFT }, { "010080008000800080000000000F000000", 0 } };
    g_daemon_config.touchpad_combo_modifier = CONFIG_COMBO_MOD_DISABLED;
    for (unsigned i = 0; i < sizeof later / sizeof later[0]; i++) { xbox_report(later[i].report); run(0.02); assert(last_pad[0].buttons == later[i].want); }
    xbox_report("010080008000800080ff03000000000000"); run(0.02); assert(last_pad[0].analogButtons.l2 == 255 && !last_pad[0].analogButtons.r2);
    xbox_report("01ffff00000000ffff0000000000000000"); run(0.02); // left stick right and up, right stick left and down
    assert(last_pad[0].leftStick.x == 255 && last_pad[0].leftStick.y == 0 && last_pad[0].rightStick.x == 0 && last_pad[0].rightStick.y == 255);
    // Quiet while something is held, the Xbox button has its own report
    run(290); assert(last_pad[0].leftStick.x == 255 && app_pads() == 1); run(15); assert(CENTERED(last_pad[0]) && app_pads() == 1);
    xbox_report("0100800080008000800000000000010000"); xbox_report("0201"); run(0.02); assert(last_pad[0].buttons == (DS4_BUTTON_CROSS | DS4_BUTTON_PS)); xbox_report("0200"); run(0.02); assert(last_pad[0].buttons == DS4_BUTTON_CROSS);
    xbox_report("0486"); run(0.02); assert(app_pads() == 1 && app[0].battery == 65 && !app[0].charging && last_pad[0].buttons == DS4_BUTTON_CROSS); xbox_report("049B"); run(0.02); assert(app_pads() == 1 && app[0].battery == 100 && app[0].charging); xbox_report("0480"); run(0.02); assert(app_pads() == 1 && app[0].battery == -1);

    // Vibration: sent when it changes, and again each second because the controller stops by itself
    xbox_count = 0; bt_driver_send_rumble_slot(0, 255, 0, NULL); assert(xbox_count == 1 && !memcmp(xbox_out, "\x03\x03\x00\x00\x64\x00\xFF\x00\x00", 9));
    for (int i = 0; i < 20; i++) { run(0.1); bt_driver_send_rumble_slot(0, 255, 0, NULL); } assert(xbox_count == 3);
    bt_driver_send_rumble_slot(0, 0, 1, NULL); assert(xbox_count == 4 && xbox_out[4] == 0 && xbox_out[5] == 1);
    output_rc = (int)BT_BUSY; bt_driver_send_rumble_slot(0, 0, 0, NULL); output_rc = 0; for (int i = 0; i < 4; i++) bt_driver_send_rumble_slot(0, 0, 0, NULL); assert(xbox_count == 5 && !xbox_out[4] && !xbox_out[5]);
    output_rc = 5; for (int i = 1; i < 5; i++) bt_driver_send_rumble_slot(0, i, 0, NULL); output_rc = 0; assert(app_pads() == 1 && !app[0].vibration && !strstr(all_log, "Switch"));

    // Next to a DualSense, away and back. The first firmware has another layout, also when the kernel fills it up
    event(0x18, DUALSENSE); uint8_t ds[10] = { 0x01, 200, 128, 128, 128, 0x28 }; input(DUALSENSE, ds, 10); run(0.05); assert(slots_open == 3 && last_pad[1].buttons == DS4_BUTTON_CROSS && app_pads() == 2);
    event(0x19, XBOX); run(0.05); assert(!last_pad[0].buttons && slots_open == 3 && app_pads() == 1); xbox_id = 0x045E02E0; connect(XBOX);
    static const uint32_t first[10] = { DS4_BUTTON_CROSS, DS4_BUTTON_CIRCLE, DS4_BUTTON_SQUARE, DS4_BUTTON_TRIANGLE, DS4_BUTTON_L1, DS4_BUTTON_R1, DS4_BUTTON_SHARE, DS4_BUTTON_OPTIONS, DS4_BUTTON_L3, DS4_BUTTON_R3 };
    for (int size = 16; size <= 78; size += 62) for (int i = 0; i < 10; i++) { uint8_t r[78] = { 1, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 3 }; r[14] = 1 << i; r[15] = (1 << i) >> 8; link_short = false; input(XBOX, r, size); run(0.02); assert(last_pad[0].buttons == (first[i] | DS4_BUTTON_DPAD_RIGHT)); }
    assert(app_pads() == 2 && app[0].vibration); xbox_id = 0x045E02FD;
    // Already connected at the start: the length of the report tells it from a DualSense
    no_ids = true; memset(s_links, 0, sizeof s_links); start(); xbox_report("0100800080008000800000000000010000"); input(DUALSENSE, ds, 10); run(0.05); assert(slots_open == 3 && last_pad[0].buttons == DS4_BUTTON_CROSS && s_devices[0].kind == KIND_XBOX && s_devices[1].kind == KIND_DUALSENSE); no_ids = false;
    // Below 9.00 nothing is sent if the kernel is not known well enough. See test_older()
    g_daemon_config.touchpad_combo_modifier = 2; stop(); firmware = 0x0505; s_search_end = 0xA00000; start(); connect(XBOX); xbox_report("0100800080008000800000000000010000"); run(0.05); xbox_count = 0; bt_driver_send_rumble_slot(0, 255, 255, NULL);
    assert(state() == MORE_ON && last_pad[0].buttons == DS4_BUTTON_CROSS && !xbox_count && app_pads() == 1 && !app[0].vibration); stop(); firmware = 0x0900;
}

// DualSense Edge: one byte in each of the five checks. The DualSense and the other brands stay as they are
static int edge(void) { AppLinkBluetooth b = { 0 }; bt_driver_app_state(&b); return b.edge; }
static void test_edge(void) {
    uint8_t ds[10] = { 0x01, 200, 128, 128, 128, 0x28 };
    memset(files, 0, sizeof files); g_daemon_config.more_bluetooth = 0;
    // Off: nothing is changed and the driver is not asked
    start(); assert(edge() == MORE_OFF && !edge_kexecs && !edge_entries && edge_original() && !logged("0DF2")); stop();

    // On: only the products of the PS5 are accepted, not the other controllers of the PS4 (DualShock 3 and 4, PS Move, Aim)
    g_daemon_config.dualsense_edge = 1; start();
    assert(edge() == MORE_ON && edge_entries == 2 && ds_entries == 4 && has_file(EDGE_PENDING_FILE) && original());
    for (int pid = 0; pid < 0x10000; pid++) assert(sony(pid) == (pid >= 0x0CE6));
    static const uint16_t PS4[] = { 0x05C4, 0x09CC, 0x0BA0, 0x0268, 0x03D5, 0x0C5E, 0x0BB2 }; for (int i = 0; i < 7; i++) assert(!sony(PS4[i]));
    event(0x18, EDGE); input(EDGE, ds, 10); run(0.05);
    assert(slots_open == 1 && last_pad[0].buttons == DS4_BUTTON_CROSS && last_pid == 0x0DF2 && app_pads() == 1 && !strcmp(app[0].name, "DualSense Edge") && app[0].pid == 0x0DF2);
    event(0x18, DUALSENSE); input(DUALSENSE, ds, 10); run(0.05); assert(slots_open == 3 && app_pads() == 2 && app[1].pid == 0x0CE6);
    run(29); assert(!has_file(EDGE_PROVEN_FILE)); input(EDGE, ds, 10); run(2); assert(has_file(EDGE_PROVEN_FILE) && !has_file(EDGE_PENDING_FILE)); // it worked for 30 s
    // Turned off while both play: only the Edge goes away. On again without a restart, and no crash guard any more
    g_daemon_config.dualsense_edge = 0; bt_driver_refresh_settings(); assert(edge() == MORE_OFF && !edge_entries && edge_original() && ds_entries == 4 && slots_open == 2 && app_pads() == 1 && app[0].pid == 0x0CE6);
    g_daemon_config.dualsense_edge = 1; bt_driver_refresh_settings(); assert(edge() == MORE_ON && edge_entries == 2 && !has_file(EDGE_PENDING_FILE)); stop();

    // Together with another brand, in any order
    g_daemon_config.more_bluetooth = 1; start(); assert(edge() == MORE_ON && state() == MORE_ON && accepts(0x057E, 0x2009) && sony(0x0DF2));
    g_daemon_config.dualsense_edge = 0; bt_driver_refresh_settings(); assert(state() == MORE_ON && accepts(0x057E, 0x2009) && edge_original());
    g_daemon_config.dualsense_edge = 1; bt_driver_refresh_settings(); g_daemon_config.more_bluetooth = 0; bt_driver_refresh_settings(); assert(edge() == MORE_ON && original() && sony(0x0DF2)); stop();

    // Any other code: nothing is changed, and the DualSense works
    memset(files, 0, sizeof files);
    for (int i = 0; i < 5; i++) for (int part = 0; part < 4; part++) {
        install();
        if (part == 0) kernel[jump_at[i]] = 0x84;                    // je
        else if (part == 1) kernel[place[2 * i + 1] + 4] = 0x3D;     // another comparison before the jump
        else if (part == 2) kernel[place[2 * i + 1] - (i == 3 || i < 2 ? 2 : 1)] = 0xB8; // not a comparison
        else kernel[jump_at[i]] = i == 1 ? 0x72 : 0x82;              // only one is changed
        uint8_t before[0x10000]; memcpy(before, kernel + 0x5A5000, sizeof before);
        all_log[0] = 0; assert(bt_driver_init() == 0 && ds_entries == 4 && !edge_entries && edge() == MORE_MISSING && !memcmp(before, kernel + 0x5A5000, sizeof before) && !has_file(EDGE_PENDING_FILE));
        install(); stop();
    }
    // The driver still refuses it: put back. Left changed by a OneFamily that was killed: it works
    edge_rc = 5; start(); assert(edge() == MORE_FAILED && edge_original()); edge_rc = 0; stop();
    for (int i = 0; i < 5; i++) kernel[jump_at[i]] = i == 1 ? 0x72 : 0x82;
    start(); assert(edge() == MORE_ON); stop();

    // FW 13.52: the products are at the usual distances, not in the table. Below 9.00: only inside the code that was read
    firmware = 0x1352; start(); assert(edge() == MORE_ON); for (int i = 0; i < 5; i++) { static const uint32_t far[5] = { 0x30, 0x33, 0xBF2, 0x4E1, 0x4F3 }; assert(s_product_sites[i] == s_allow_sites[i + 1] + far[i]); } stop();
    firmware = 0x0505; s_search_start = 0; s_search_end = 0xA00000; start(); assert(edge() == MORE_ON); stop();
    s_search_end = 0x5A8000; start(); assert(edge() == MORE_MISSING && edge_original()); stop(); s_search_end = 0xA00000; firmware = 0x0900;

    // Crash guard: armed again when an Edge connects, not for a DualSense. Off after a crash until it is turned off and on
    memset(files, 0, sizeof files); start(); run(31); assert(!has_file(EDGE_PENDING_FILE) && !has_file(EDGE_PROVEN_FILE));
    event(0x18, DUALSENSE); run(0.01); assert(!has_file(EDGE_PENDING_FILE)); event(0x18, EDGE); run(0.01); assert(has_file(EDGE_PENDING_FILE)); stop();
    write_marker(EDGE_BLOCKED_FILE, search_tag(0x0900)); start(); assert(edge() == MORE_CRASHED && edge_original()); bt_driver_refresh_settings(); assert(edge() == MORE_CRASHED);
    g_daemon_config.dualsense_edge = 0; bt_driver_refresh_settings(); assert(edge() == MORE_OFF && !has_file(EDGE_BLOCKED_FILE));
    g_daemon_config.dualsense_edge = 1; bt_driver_refresh_settings(); assert(edge() == MORE_ON); stop();
    g_daemon_config.dualsense_edge = 0;
}

static void low_energy_parts(bool on) { // what the search finds below 9.00, see allowlist_search.c
    memset(&s_le, 0, sizeof s_le); if (!on) return;
    s_le.context = 0x26E8CA0; s_le.keys = SAVE; s_le.same_commands = true; s_le.tables = 1; s_le.table[0] = 0x22AE0; s_le.table_size[0] = 0x500;
}
// Below 9.00 the other brands get reports too, where Extended mode can be tried. After a crash only their buttons are used
static void older_reset(void) { s_older_output.checked = s_older_output.off = s_older_output.works = false; s_older_output.since_us = 0; }
static void test_older(void) {
    const char *pending = s_older_output.pending, *blocked = s_older_output.blocked, *proven = s_older_output.proven;
    stop(); firmware = 0x0505; s_search_end = 0xA00000; memset(files, 0, sizeof files); s_ext_limit = true; older_reset();
    g_daemon_config.more_bluetooth = 1; start(); assert(!has_file(pending)); // nothing is sent before a controller is there
    event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(0.1); assert(has_file(pending) && out_count); full_mode = true; run(3);
    assert(s_devices[0].sw_full && s_devices[0].sw_step == SW_SETUP_STEPS && app_pads() == 1 && app[0].motion && app[0].vibration && !has_file(proven));
    run(30); assert(!has_file(pending) && has_file(proven)); stop();
    older_reset(); start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(0.1); assert(out_count && !has_file(pending)); stop(); // it has worked once
    // OneFamily is closed: not a crash. The Xbox with the older software
    memset(files, 0, sizeof files); older_reset(); g_daemon_config.more_bluetooth = 3; start(); connect(XBOX); xbox_report("0100800080008000800000000000010000"); run(0.05); xbox_count = 0;
    assert(app_pads() == 1 && app[0].vibration && !has_file(pending)); bt_driver_send_rumble_slot(0, 255, 255, NULL); assert(xbox_count == 1 && has_file(pending)); stop(); assert(!has_file(pending) && !has_file(blocked));
    // The console stops: off, then one more try, then off with this version
    g_daemon_config.more_bluetooth = 1;
    for (int crash = 0; crash < 4; crash++) {
        if (crash != 1) write_marker(pending, search_tag(0x0505));
        older_reset(); start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(3);
        assert((crash == 1 || last_pad[0].buttons == DS4_BUTTON_CROSS) && (out_count > 0) == (crash == 1) && has_file(blocked) == (crash > 1)); stop();
    }
    older_reset(); start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(1); assert(!out_count); stop();
    write_marker(blocked, "v1.0.0 0505\n"); older_reset(); start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(1); assert(out_count); stop(); // of another version
    // Extended mode is off after a crash, or the guard cannot be written: only the buttons
    memset(files, 0, sizeof files); older_reset(); s_ext_stopped = true; start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(1); assert(!out_count); stop(); s_ext_stopped = false;
    older_reset(); start(); disk_full = true; event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(1); assert(!out_count); disk_full = false; run(1); assert(out_count); stop();
    firmware = 0x0900; memset(files, 0, sizeof files); older_reset(); start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(1); assert(out_count && !has_file(pending)); stop(); // not from 9.00 on
    s_ext_limit = false;
}
static void test_low_energy(void) {
    const Brand *series = &s_brands[BRAND_XBOX_LE];
    memset(files, 0, sizeof files); code_reads = 0; s_save_place = 0; s_both_possible = 0; // the question for two brands is in test_both()
    g_daemon_config.more_bluetooth = 3; start(); assert(!code_reads && !saves(0x045E, 0x02FD) && saves(0x06F8, 0xE051) && bt_driver_low_energy_state() == -1 && !bt_driver_low_energy_guard()); stop();

    // Six places or nothing
    static const struct { uint32_t at, value; } WRONG[] = { { SAVE, 0x1234 }, { SAVE + 11, 0x1234 }, { SAVE + 16, 0x9083F802 }, { SAVE + 0x34, 0 }, { SAVE + 0x57, 0 } };
    g_daemon_config.more_bluetooth = 4;
    for (unsigned i = 0; i < sizeof WRONG / sizeof *WRONG; i++) {
        uint32_t old = get32(WRONG[i].at); put32(WRONG[i].at, WRONG[i].value); start();
        assert(state() == MORE_MISSING && !sw_entries && bt_driver_low_energy_state() == MORE_MISSING); put32(WRONG[i].at, old); assert(original()); stop();
    }
    install_save(0x5F0000); start(); assert(state() == MORE_MISSING && !sw_entries && original()); memset(kernel + 0x5EFFFF, 0xCC, 0x80); stop(); // seven
    code_rc = 5; start(); assert(state() == MORE_MISSING && original()); code_rc = 0; stop();

    start(); assert(state() == MORE_ON && bt_driver_low_energy_state() == MORE_ON && sw_entries == 8 && registered[0] == 0x0B13 && registered[1] == 0x0B20 && registered[2] == 0x0B22 && has_file(series->pending));
    for (int pid = 0; pid < 0x10000; pid++) { bool le = pid >= 0x0B13 && pid <= 0x0B22; assert(accepts(0x045E, pid) == le && saves(0x045E, pid) == le); }
    assert(!accepts(0x06F8, 0xE051) && !saves(0x06F8, 0xE051) && bt_driver_slot_of(SERIES) == -1);
    int reads = code_reads;
    xbox_address = SERIES; connect(SERIES); assert(bt_driver_slot_of(SERIES) == -1);
    xbox_report("0100800080008000800000000000000000"); run(0.05);
    assert(slots_open == 1 && bt_driver_slot_of(SERIES) == 0 && bt_driver_slot_of(SERIES & 0xFFFFFFFFFFFFULL) == -1 && app_pads() == 1 && !strcmp(app[0].name, "Xbox Series Controller") && app[0].pid == 0x0B13 && !strcmp(app[0].extras, "xbox_share") && app[0].vibration && app[0].battery == -1);
    assert(!last_pad[0].buttons && CENTERED(last_pad[0]) && last_vid == 0x045E && last_pid == 0x0B13);
    static const struct { const char *report; uint32_t want; } BUTTONS[] = {
        { "0100800080008000800000000000010000", DS4_BUTTON_CROSS }, { "0100800080008000800000000000100000", DS4_BUTTON_TRIANGLE }, { "0100800080008000800000000000000400", DS4_BUTTON_SHARE }, { "0100800080008000800000000000000800", DS4_BUTTON_OPTIONS },
        { "0100800080008000800000000000001000", DS4_BUTTON_PS }, { "0100800080008000800000000000000001", DS4_EXTRA_XBOX_SHARE }, { "0100800080008000800000000005000401", DS4_BUTTON_DPAD_DOWN | DS4_BUTTON_SHARE | DS4_EXTRA_XBOX_SHARE }, { "010080008000800080ff03ff0300000000", DS4_BUTTON_L2 | DS4_BUTTON_R2 }, { "0100800080008000800000000000000000", 0 } };
    g_daemon_config.touchpad_combo_modifier = CONFIG_COMBO_MOD_DISABLED;
    for (unsigned i = 0; i < sizeof BUTTONS / sizeof *BUTTONS; i++) { xbox_report(BUTTONS[i].report); run(0.02); assert(last_pad[0].buttons == BUTTONS[i].want); }
    uint8_t filled[78] = { 1, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 1 }; input(SERIES, filled, 78); run(0.02); assert(last_pad[0].buttons == DS4_BUTTON_CROSS);
    xbox_count = 0; bt_driver_send_rumble_slot(0, 255, 0, NULL); assert(xbox_count == 1 && !memcmp(xbox_out, "\x03\x03\x00\x00\x64\x00\xFF\x00\x00", 9));
    bt_driver_send_rumble_slot(0, 0, 255, NULL); assert(xbox_count == 2 && !memcmp(xbox_out, "\x03\x03\x00\x00\x00\x64\xFF\x00\x00", 9)); bt_driver_send_rumble_slot(0, 0, 0, NULL); assert(xbox_count == 3 && !xbox_out[4] && !xbox_out[5]);
    run(31); assert(has_file(series->proven) && !has_file(series->pending));

    // Next to a DualSense. The one of the One S has no Share button: the last bit is View on its old place
    event(0x18, DUALSENSE); uint8_t ds[10] = { 0x01, 200, 128, 128, 128, 0x28 }; input(DUALSENSE, ds, 10); run(0.05); assert(slots_open == 3 && last_pad[1].buttons == DS4_BUTTON_CROSS && app_pads() == 2);
    event(0x19, SERIES); run(0.05); assert(bt_driver_slot_of(SERIES) == -1 && app_pads() == 1); series_id = 0x045E0B20; connect(SERIES); xbox_report("0100800080008000800000000000000001"); run(0.02);
    assert(last_pad[0].buttons == DS4_BUTTON_SHARE && app_pads() == 2 && !strcmp(app[0].name, "Xbox One Controller") && !app[0].extras); series_id = 0x045E0B13;

    // Another brand puts all six places back, and its reports mean nothing then
    g_daemon_config.more_bluetooth = 3; bt_driver_refresh_settings(); assert(state() == MORE_ON && accepts(0x045E, 0x02FD) && !accepts(0x045E, 0x0B13) && saves(0x06F8, 0xE051) && bt_driver_low_energy_state() == -1 && slots_open == 2);
    connect(SERIES); xbox_report("0100800080008000800000000000010000"); run(0.1); assert(slots_open == 2);
    xbox_address = XBOX; g_daemon_config.more_bluetooth = 4; bt_driver_refresh_settings(); assert(bt_driver_low_energy_state() == MORE_ON && code_reads == reads && saves(0x045E, 0x0B13));
    connect(XBOX); xbox_report("0100800080008000800000000000010000"); run(0.1); assert(slots_open == 2); // the older one is not accepted now
    g_daemon_config.more_bluetooth = 0; bt_driver_refresh_settings(); assert(original() && bt_driver_low_energy_state() == -1); stop();

    // The guard before a new controller, and a crash
    memset(files, 0, sizeof files); g_daemon_config.more_bluetooth = 4; start(); run(31); assert(!has_file(series->pending)); assert(bt_driver_low_energy_guard() && has_file(series->pending)); run(31); assert(!has_file(series->pending) && !has_file(series->proven));
    stop(); write_marker(series->blocked, search_tag(0x0900)); start(); assert(state() == MORE_CRASHED && original() && bt_driver_low_energy_state() == MORE_CRASHED && !bt_driver_low_energy_guard()); stop();
    // OneFamily stopped without putting it back
    memset(files, 0, sizeof files); start(); ds_entries = sw_entries = 0; fd_open = 0; s_bt_registered = false; s_bt_running = false; s_bt_fd = -1; memset(s_more_registered, 0, sizeof s_more_registered); s_more_state = 0; bt_devices_reset(); slots_open = 0;
    assert(!original()); start(); assert(state() == MORE_ON); stop();
    // FW 13.52, where the first of the six places that are searched is the one for the keys
    firmware = 0x1352; start(); assert(state() == MORE_ON && saves(0x045E, 0x0B13)); stop();
    // Below 9.00 only if the kernel has the same parts. Then all six places, without reading the code again
    firmware = 0x0505; s_search_end = 0xA00000; s_save_place = 0; start(); assert(state() == MORE_MISSING && original()); stop();
    low_energy_parts(true); int before = code_reads; start(); assert(state() == MORE_ON && bt_driver_low_energy_state() == MORE_ON && accepts(0x045E, 0x0B13) && saves(0x045E, 0x0B22) && !saves(0x06F8, 0xE051) && code_reads == before);
    xbox_address = SERIES; connect(SERIES); xbox_report("0100800080008000800000000000010000"); run(0.05); assert(slots_open == 1 && last_pad[0].buttons == DS4_BUTTON_CROSS && app_pads() == 1 && !app[0].vibration);
    s_ext_limit = true; xbox_count = 0; bt_driver_send_rumble_slot(0, 255, 0, NULL); assert(xbox_count == 1 && app_pads() == 1 && app[0].vibration); s_ext_limit = false; xbox_address = XBOX;
    g_daemon_config.more_bluetooth = 1; bt_driver_refresh_settings(); assert(state() == MORE_ON && accepts(0x057E, 0x2009) && saves(0x06F8, 0xE051)); // the keys are as before
    g_daemon_config.more_bluetooth = 5; bt_driver_refresh_settings(); assert(state() == MORE_MISSING && original()); // both at the same time: no
    g_daemon_config.more_bluetooth = 4; s_le.keys = SAVE + 1; bt_driver_refresh_settings(); assert(state() == MORE_MISSING && original());
    stop(); low_energy_parts(false); s_save_place = 0; firmware = 0x0900;
    g_daemon_config.touchpad_combo_modifier = 2;
}

static void test_brands(void) {
    // From one brand to the other without a restart, with controllers connected. Each has its own crash guard
    const Brand *xbox = &s_brands[BRAND_XBOX];
    memset(files, 0, sizeof files); g_daemon_config.more_bluetooth = 1; start(); event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(1); assert(slots_open == 1 && has_file(PENDING));
    g_daemon_config.more_bluetooth = 2; bt_driver_refresh_settings(); assert(slots_open == 1 && sw_entries == 8 && accepts(0x057E, 0x2009));
    g_daemon_config.more_bluetooth = 3; full_mode = false; bt_driver_refresh_settings(); assert(state() == MORE_ON && !slots_open && registered[0] == 0x02FD && accepts(0x045E, 0x02FD) && !accepts(0x057E, 0x2009) && has_file(xbox->pending) && !has_file(PENDING));
    short_report(2, 0, 8, 0x80); run(0.1); assert(!slots_open); // its reports still arrive, and mean nothing
    g_daemon_config.more_bluetooth = 0; bt_driver_refresh_settings(); connect(XBOX); xbox_report("0100800080008000800000000000010000"); run(0.1); assert(!slots_open && original()); // neither is this one a DualSense
    g_daemon_config.more_bluetooth = 3; bt_driver_refresh_settings();
    connect(XBOX); xbox_report("0100800080008000800000000000010000"); run(31); assert(has_file(xbox->proven) && !has_file(PROVEN) && !has_file(xbox->pending));
    g_daemon_config.more_bluetooth = 1; bt_driver_refresh_settings(); assert(state() == MORE_ON && accepts(0x057E, 0x2006) && has_file(PENDING)); stop();
    // A crash with one does not turn off the other, and choosing it again is a new try
    write_marker(xbox->blocked, search_tag(0x0900)); write_marker(BLOCKED, search_tag(0x0900)); g_daemon_config.more_bluetooth = 3; start(); assert(state() == MORE_CRASHED && original() && !has_file(BLOCKED));
    g_daemon_config.more_bluetooth = 1; bt_driver_refresh_settings(); assert(state() == MORE_ON && accepts(0x057E, 0x2009) && !has_file(xbox->blocked)); stop();
    write_marker(BLOCKED, search_tag(0x0900)); start(); assert(state() == MORE_CRASHED); g_daemon_config.more_bluetooth = 2; bt_driver_refresh_settings(); assert(state() == MORE_ON); stop(); // without commands
    // The table of the driver is nearly full: the first products are there
    g_daemon_config.more_bluetooth = 1; register_max = 3; start(); assert(state() == MORE_ON && sw_entries == 3 && registered[0] == 0x2009 && registered[1] == 0x2006 && registered[2] == 0x2007); register_max = 32; stop();
    // Left on another brand by a OneFamily that was killed
    g_daemon_config.more_bluetooth = 3; start(); ds_entries = sw_entries = 0; fd_open = 0; s_bt_registered = false; s_bt_running = false; s_bt_fd = -1; memset(s_more_registered, 0, sizeof s_more_registered); s_more_state = 0; bt_devices_reset(); slots_open = 0;
    g_daemon_config.more_bluetooth = 1; start(); assert(state() == MORE_ON && accepts(0x057E, 0x2009) && !accepts(0x045E, 0x02FD)); stop();
    // One place with another limit, or of another brand: nothing is changed
    kernel[limit_at(2)] = 3; start(); assert(state() == MORE_MISSING && !sw_entries); kernel[limit_at(2)] = 2; stop();
}

static AppLinkBluetooth app_state(void) { AppLinkBluetooth b = { 0 }; bt_driver_app_state(&b); return b; }
static void choose(int setting) { g_daemon_config.more_bluetooth = setting; bt_driver_refresh_settings(); }
static void test_both(void) {
    static const uint8_t ds[10] = { 0x01, 0x80, 0x80, 0x80, 0x80, 8 }; uint8_t before[0x10000], changed[0x10000];
    const Brand *both = &s_brands[BRAND_BOTH];
    memset(files, 0, sizeof files); install(); memcpy(before, kernel + COPY_AT, sizeof before); firmware = 0x0900; g_daemon_config.dualsense_edge = 0; no_ids = false; xbox_id = 0x045E02FD;
    // Without another brand nothing is read, so it is not known. With one it is
    s_both_possible = -1; s_save_place = 0; g_daemon_config.more_bluetooth = 0; start(); assert(app_state().both == -1 && !app_state().more_setting);
    choose(1); assert(state() == MORE_ON && app_state().both == 1 && app_state().more_setting == 1 && logged("at the same time: possible") && !both_on());

    // The second one is added: the first keeps its place, and then everything goes back as it was
    event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(0.1); assert(slots_open == 1);
    choose(5); assert(state() == MORE_ON && both_on() && app_state().both == 1 && app_state().more_setting == 5 && sw_entries == 24 && ds_entries == 4 && has_file(both->pending) && !has_file(PENDING));
    memcpy(changed, kernel + COPY_AT, sizeof changed); copy_kernel();
    for (int i = 0; i < 5; i++) for (unsigned v = 0; v < 65536; v++) for (unsigned p = 0; p < 65536; p += 4099) assert(runs(i, v, p) == (v == 0x045E || v == 0x057E));
    assert(saves(0x045E, 0x0B13) && saves(0x045E, 0x0B22) && !saves(0x057E, 0x2009) && sony(0x0CE6) && !sony(0x0DF2)); // the keys of Low Energy, the DualSense
    // What the code after the fourth and the fifth check finds in the stack is there, also the vendor that the original one saved
    assert(runs(3, 0x057E, 0x2009) && (uint32_t)stack_of[16 - 0x58 / 8] == 0x057E && (uint16_t)stack_of[16 - 0x40 / 8] == 0x057E);
    // Only inside the six checks
    for (int k = 0; k < 0x10000; k++) if (before[k] != changed[k]) { uint32_t at = COPY_AT + k; bool in = false; for (int i = 0; i < 5; i++) in |= at >= layout_900[i][2] - 2 && at < layout_900[i][2] + 0x2A; assert(in); }

    // Three controllers of three brands and a DualSense, together
    full_mode = false; event(0x18, SWITCH); event(0x18, DUALSENSE); event(0x18, XBOX); event(0x18, SERIES); run(0.01);
    short_report(2, 0, 8, 0x80); input(DUALSENSE, ds, 10); xbox_address = XBOX; xbox_report("01008000800080008000000000000000"); xbox_address = SERIES; xbox_report("01008000800080008000000000000000"); xbox_address = XBOX; run(0.1);
    assert(slots_open == 15 && app_pads() == 4 && bt_dev_find(SWITCH)->kind == KIND_NINTENDO && bt_dev_find(XBOX)->kind == KIND_XBOX && bt_dev_find(SERIES)->kind == KIND_XBOX && bt_dev_find(DUALSENSE)->kind == KIND_DUALSENSE);
    assert(bt_driver_low_energy_state() == 1 && bt_driver_low_energy_guard());
    event(0x18, SWITCH); for (int k = 0; k < 40; k++) { run(1); short_report(0, 0, 8, 0x80); } assert(has_file(both->proven) && !has_file(both->pending)); // worked for 30 s
    choose(0); assert(!memcmp(before, kernel + COPY_AT, sizeof before) && !sw_entries && original() && app_state().both == 1);
    choose(5); assert(both_on() && !memcmp(changed, kernel + COPY_AT, sizeof changed)); // the same bytes again
    choose(4); assert(!both_on() && accepts(0x045E, 0x0B13) && !accepts(0x057E, 0x2009) && state() == MORE_ON); choose(5); assert(both_on());
    stop(); assert(!memcmp(before, kernel + COPY_AT, sizeof before));

    // With the Edge: two changes near each other, turned on and off in any order
    g_daemon_config.dualsense_edge = 1; start(); assert(both_on() && sony(0x0DF2) && edge_entries == 2); g_daemon_config.dualsense_edge = 0; bt_driver_refresh_settings(); assert(both_on() && edge_original());
    g_daemon_config.dualsense_edge = 1; bt_driver_refresh_settings(); choose(1); assert(!both_on() && sony(0x0DF2)); choose(0); g_daemon_config.dualsense_edge = 0; bt_driver_refresh_settings(); assert(!memcmp(before, kernel + COPY_AT, sizeof before));

    // The console stopped with all of them: off, also for the next question of the app, until the user chooses it in Settings
    choose(1); stop(); memset(files, 0, sizeof files); write_marker(both->blocked, search_tag(0x0900)); g_daemon_config.more_bluetooth = 5;
    start(); assert(state() == MORE_CRASHED && original() && !sw_entries && !app_state().both && has_file(both->blocked));
    choose(4); assert(state() == MORE_ON && !app_state().both && has_file(both->blocked)); choose(0); choose(1); assert(has_file(both->blocked) && !app_state().both);
    choose(5); assert(state() == MORE_ON && both_on() && !has_file(both->blocked) && app_state().both == 1); stop();

    // The kernel or the driver says no: nothing is left behind, and one brand still works
    start(); choose(1); both_rc = 5; choose(5); assert(state() == MORE_FAILED && !app_state().both && !memcmp(before, kernel + COPY_AT, sizeof before) && !has_file(both->pending)); both_rc = 0;
    choose(1); assert(state() == MORE_ON); register_rc = 1; choose(5); assert(state() == MORE_FAILED && !memcmp(before, kernel + COPY_AT, sizeof before) && !app_state().both); register_rc = 0; choose(3); assert(state() == MORE_ON); stop();

    // The kernel changes between the reading and the writing: nothing is written
    start(); choose(0); memcpy(before, kernel + COPY_AT, sizeof before); choose(1); both_late = layout_900[4][2] + 1; choose(5); before[both_late - COPY_AT] ^= 1;
    assert(state() == MORE_MISSING && !app_state().both && !sw_entries && !memcmp(before, kernel + COPY_AT, sizeof before)); kernel[both_late] ^= 1; both_late = 0; choose(0); stop();

    // Any other byte in one of the checks: not possible, nothing is written, and one brand works. Bytes of addresses and of the stack may differ
    int refused = 0, other = 0;
    for (int i = 0; i < 5; i++) for (uint32_t at = layout_900[i][2] + 4; at < layout_900[i][3] + 12; at++) for (int bit = 0; bit < 8; bit++) {
        install(); kernel[at] ^= 1 << bit; memcpy(changed, kernel + COPY_AT, sizeof changed);
        struct BothRequest plan; s_current_fw_bcd = 0x0900; s_save_place = SAVE;
        long rc = both_plan(&plan); assert(!memcmp(changed, kernel + COPY_AT, sizeof changed));
        if (rc) { refused++; assert(plan.wrong == (uint32_t)i + 1); } else { other++; for (int n = 0; n < 6; n++) assert(plan.edit[n].size >= 8 && plan.edit[n].size <= BOTH_BYTES); }
    }
    assert(refused > 800 && other < 120); // accepted: only where the product is read from, and where the stack is written
    for (int i = 0; i < 5; i++) {
        install(); kernel[layout_900[i][2] + 4] = 0x90; s_both_possible = -1; memcpy(before, kernel + COPY_AT, sizeof before);
        g_daemon_config.more_bluetooth = 1; start(); assert(state() == MORE_ON && !app_state().both && logged("not on this firmware"));
        choose(5); assert(state() == MORE_MISSING && !memcmp(before, kernel + COPY_AT, sizeof before) && !sw_entries); choose(4); assert(state() == MORE_ON); stop();
    }
    install(); s_both_possible = -1; s_save_place = 0; g_daemon_config.more_bluetooth = 0;
}

// Many controllers, and what happens when something has to be tried again
static void joy_short(uint64_t a, int shared) { uint8_t r[12] = { 0x3F, 0, shared, 8, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80 }; input(a, r, 12); }
static void joy_join(int n) {
    for (int k = n; k < n + 2; k++) { connect(MORE_JOY(k)); joy_short(MORE_JOY(k), 0); } run(0.1);
    for (int pressed = 0x40; pressed >= 0; pressed -= 0x40) { joy_short(MORE_JOY(n), pressed); joy_short(MORE_JOY(n + 1), pressed); run(0.1); }
}
static void ds_send(int n, int buttons) { uint8_t r[10] = { 0x01, 128, 128, 128, 128, 0x08 | buttons }; input(MORE_DS(n), r, 10); }
static void test_limits(void) {
    const Brand *nintendo = &s_brands[BRAND_NINTENDO];
    memset(files, 0, sizeof files); install(); firmware = 0x0900; g_daemon_config.dualsense_edge = 0; no_ids = false; xbox_id = 0x045E02FD; xbox_address = XBOX;
    // Three pairs of Joy-Con and a DualSense are seven controllers and four players. Real ones are fewer: two pairs are registered
    g_daemon_config.more_bluetooth = 1; start(); for (int n = 0; n < 6; n += 2) joy_join(n); assert(slots_open == 7 && app_pads() == 3);
    event(0x18, MORE_DS(1)); ds_send(1, 0x20); run(0.1); assert(slots_open == 15 && app_pads() == 4 && last_pad[3].buttons == DS4_BUTTON_CROSS && !logged("ignoring address"));
    // All virtual pads are taken: one half of a pair is not enough, then the one that is off the longest gives its pad back
    event(0x19, MORE_JOY(0)); run(0.1); assert(!bt_driver_free_away_slot() && slots_open == 15);
    event(0x19, MORE_DS(1)); run(1); event(0x19, MORE_JOY(1)); run(0.1);
    assert(bt_driver_free_away_slot() && slots_open == 7 && !bt_dev_find(MORE_DS(1)) && bt_driver_free_away_slot() && slots_open == 6 && !bt_driver_free_away_slot() && slots_open == 6);
    run(0.1); assert(!bt_dev_find(MORE_JOY(0)) && !bt_dev_find(MORE_JOY(1)) && bt_dev_find(MORE_JOY(2)) && bt_dev_find(MORE_JOY(5)));
    // Eight controllers and all there: the ninth is refused, and nobody else notices
    start(); for (int n = 0; n < 8; n += 2) joy_join(n); assert(slots_open == 15 && !bt_driver_free_away_slot()); event(0x18, MORE_DS(2)); ds_send(2, 0); run(0.1); assert(slots_open == 15 && logged("ignoring address")); stop();

    // The brand is turned off while its controller is connected: it takes no entry, and it is back when the brand is
    start(); event(0x18, SWITCH); link_short = true; short_report(0, 0, 8, 0x80); run(0.2); assert(slots_open == 1); choose(0); all_log[0] = 0;
    for (int i = 0; i < 400; i++) { short_report(i & 1, 0, 8, 0x80); run(0.1); } assert(!bt_dev_find(SWITCH) && !slots_open && !logged("new device"));
    event(0x18, SERIES); xbox_address = SERIES; xbox_report("01008000800080008000000000000000"); xbox_address = XBOX; run(0.1); assert(!bt_dev_find(SERIES));
    choose(1); short_report(2, 0, 8, 0x80); run(0.1); assert(slots_open == 1 && last_pad[0].buttons == DS4_BUTTON_CROSS);

    // The color of the game stays when a setting is saved
    g_daemon_config.more_bluetooth = 0; start(); event(0x18, MORE_DS(1)); ds_send(1, 0); run(0.3);
    uint8_t red[3] = { 255, 0, 0 }; bt_driver_send_rumble_slot(0, 0, 0, red); assert(!memcmp(ds_out + 47, red, 3)); bt_driver_refresh_settings(); assert(!memcmp(ds_out + 47, red, 3));
    for (int i = 0; i < 60; i++) { ds_send(1, 0); run(0.1); } assert(!memcmp(ds_out + 47, red, 3));

    // Share and the right stick at its end: the finger moves, also when the controller sends nothing
    g_daemon_config.more_bluetooth = 3; g_daemon_config.touchpad_combo_modifier = CONFIG_COMBO_MOD_SHARE;
    static const struct { const char *report; int x, y; } swipe[] = {
        { "0100800080FFFF00800000000000000001", 1, 0 }, { "01008000800000008000000000000000" "01", -1, 0 }, { "010080008000" "80FFFF000000000000" "0001", 0, 1 }, { "010080008000" "800000000000000000" "0001", 0, -1 } };
    for (unsigned i = 0; i < sizeof swipe / sizeof swipe[0]; i++) {
        start(); connect(XBOX); xbox_report("0100800080008000800000000000000001"); run(0.1); xbox_report(swipe[i].report); run(0.02);
        int moved = 0, turned = 0;
        for (int k = 0; k < 100; k++) {
            OrbisPadData before = last_pad[0]; run(0.008); assert(last_pad[0].touch.fingers == 1 && !last_pad[0].buttons && CENTERED(last_pad[0]));
            int dx = last_pad[0].touch.touch[0].x - before.touch.touch[0].x, dy = last_pad[0].touch.touch[0].y - before.touch.touch[0].y;
            if (dx * swipe[i].x > 0 || dy * swipe[i].y > 0) moved++; else turned++;
            assert(swipe[i].x || !dx); assert(swipe[i].y || !dy);
        }
        assert(moved > 90 && turned <= 6);
        xbox_report("0100800080008000800000000000000000"); run(0.1); assert(!last_pad[0].touch.fingers && !s_devices[0].swipe);
    }
    // Options instead of the stick: a finger that stays where it is
    start(); connect(XBOX); xbox_report("0100800080008000800000000000000801"); run(0.1); assert(last_pad[0].buttons == DS4_BUTTON_TOUCHPAD && last_pad[0].touch.touch[0].x == 960); run(0.1); assert(last_pad[0].touch.touch[0].x == 960 && last_pad[0].touch.touch[0].y == 470);
    event(0x19, XBOX); run(0.1); assert(!last_pad[0].touch.fingers); g_daemon_config.touchpad_combo_modifier = 2;

    // The link is busy when the vibration has to end, for longer than vpad.c tries
    g_daemon_config.more_bluetooth = 1; start(); event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(1); bt_driver_send_rumble_slot(0, 255, 0, NULL);
    output_rc = (int)BT_BUSY; for (int i = 0; i < 4; i++) { bt_driver_send_rumble_slot(0, 0, 0, NULL); run(0.05); } run(1); output_rc = 0; out_count = 0; run(0.1);
    assert(out_count == 1 && !memcmp(out[0] + 2, "\x00\x01\x40\x40\x00\x01\x40\x40", 8)); run(1); assert(out_count == 1);
    output_rc = (int)BT_BUSY; bt_driver_send_rumble_slot(0, 200, 0, NULL); output_rc = 0; run(0.5); assert(out_count == 1); // vpad.c repeats this one
    // A new vibration in the meantime is not stopped. After the controller is gone nothing is sent
    output_rc = (int)BT_BUSY; bt_driver_send_rumble_slot(0, 0, 0, NULL); output_rc = 0; bt_driver_send_rumble_slot(0, 255, 0, NULL); out_count = 0; run(0.5); assert(!out_count);
    output_rc = (int)BT_BUSY; bt_driver_send_rumble_slot(0, 0, 0, NULL); output_rc = 0; full_mode = false; event(0x19, SWITCH); run(0.5); assert(!out_count);
    g_daemon_config.more_bluetooth = 3; start(); connect(XBOX); xbox_report("0100800080008000800000000000000000"); run(0.1); bt_driver_send_rumble_slot(0, 255, 0, NULL);
    output_rc = (int)BT_BUSY; bt_driver_send_rumble_slot(0, 0, 0, NULL); run(0.2); output_rc = 0; xbox_count = 0; run(0.3); assert(xbox_count == 1 && !xbox_out[4] && !xbox_out[5]); stop();

    // One stop is remembered until a controller has worked for 30 s, not only until the next start went well
    memset(files, 0, sizeof files); g_daemon_config.more_bluetooth = 1; write_marker(nintendo->retry, search_tag(0x0900)); start(); run(31); assert(has_file(nintendo->retry) && !has_file(PENDING));
    event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(31); assert(has_file(PROVEN) && !has_file(nintendo->retry));
    write_marker(nintendo->retry, search_tag(0x0900)); choose(0); assert(!has_file(nintendo->retry)); stop();
    memset(files, 0, sizeof files); g_daemon_config.more_bluetooth = 0;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    g_daemon_config = (DaemonConfig){ .dualsense_bt_mode = 1, .trigger_threshold = 30, .guide_action = 2, .switch_positional = 1, .touchpad_combo_modifier = 2, .dualsense_search = 1, .enable_rumble = 1 };
    g_config = g_daemon_config;
    firmware = 0x0900; install();

    // A new process finds the file that the console left behind when it stopped. Each brand and the Edge are tried once
    // more: it may have been turned off in those seconds. The second time they stay off, also if the last one was updated
    if (argc > 1 && !strcmp(argv[1], "crash")) {
        bool again = argc > 2; const Brand *b = &s_brands[BRAND_NINTENDO];
        g_daemon_config.more_bluetooth = 1; g_daemon_config.dualsense_edge = 1; write_marker(PENDING, "x\n"); write_marker(EDGE_PENDING_FILE, "x\n");
        write_marker(b->retry, again ? search_tag(0x0900) : "v1.0.0 0900\n"); if (again) write_marker(EDGE_RETRY_FILE, search_tag(0x0900));
        start();
        if (!again) {
            assert(state() == MORE_ON && edge() == MORE_ON && has_file(PENDING) && marker_is(b->retry, search_tag(0x0900)) && !has_file(BLOCKED) && !has_file(EDGE_BLOCKED_FILE) && has_file(EDGE_RETRY_FILE) && !strstr(notified, "crash"));
            stop(); puts("more_bluetooth crash, first time: OK");
            return 0;
        }
        assert(state() == MORE_CRASHED && !sw_entries && original() && has_file(BLOCKED) && !has_file(PENDING) && !has_file(b->retry) && strstr(notified, "crash"));
        assert(edge() == MORE_CRASHED && !edge_entries && has_file(EDGE_BLOCKED_FILE) && !has_file(EDGE_RETRY_FILE) && !has_file(EDGE_PENDING_FILE));
        event(0x18, DUALSENSE); uint8_t r[10] = { 0x01, 200, 128, 128, 128, 0x28 }; input(DUALSENSE, r, 10); run(0.05); assert(last_pad[0].buttons == DS4_BUTTON_CROSS);
        stop(); puts("more_bluetooth crash, second time: OK");
        return 0;
    }

    // Off by default: nothing is changed, and the DualSense entries are the same as before
    start(); assert(state() == MORE_OFF && !sw_entries && original() && !has_file(PENDING));
    short_report(4, 0, 8, 0x80); event(0x18, SWITCH); run(0.1); assert(!slots_open); // its reports mean nothing

    // Turned on in the app, without a restart: 057E:2009 is accepted at all five places, other controllers of Nintendo and
    // of Guillemot are not. Turned off again: the kernel is as before
    g_daemon_config.more_bluetooth = 1; bt_driver_refresh_settings();
    assert(state() == MORE_ON && sw_entries == 8 && has_file(PENDING));
    assert(accepts(0x057E, 0x2009) && accepts(0x057E, 0x2006) && accepts(0x057E, 0x2007) && !accepts(0x057E, 0x2005) && !accepts(0x057E, 0x200A) && !accepts(0x057E, 0x200E) && !accepts(0x057E, 0x2017) && !accepts(0x06F8, 0xE051));
    bt_driver_refresh_settings(); assert(sw_entries == 8);
    g_daemon_config.more_bluetooth = 0; bt_driver_refresh_settings(); assert(state() == MORE_OFF && !sw_entries && original() && !has_file(PENDING));
    g_daemon_config.more_bluetooth = 1;

    // Connection: short report first, then the four commands, then full reports with the motion sensors and vibration
    start(); event(0x18, SWITCH); run(0.05); short_report(0, 0, 8, 0x80); run(0.5);
    BtDevice *d = &s_devices[0];
    assert(d->kind == KIND_NINTENDO && d->connected && d->sw_full && d->sw_step == SW_SETUP_STEPS && slots_open == 1);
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
    assert(slots_open == 3 && last_pad[1].buttons == DS4_BUTTON_CROSS && last_pad[1].leftStick.x == 200 && (last_pad[0].buttons & DS4_BUTTON_CIRCLE) && s_devices[1].kind == KIND_DUALSENSE && app_pads() == 2 && !strcmp(app[1].type, "dualsense"));

    // It worked for 30 s: the guard is not needed any more with this version
    run(31); assert(!has_file(PENDING));
    event(0x19, SWITCH); input(DUALSENSE, ds, 10); full_mode = false; held0 = 0; run(0.05); assert(!d->connected && slots_open == 3 && app_pads() == 1 && !strcmp(app[0].type, "dualsense"));
    event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(0.6); assert(d->connected && d->sw_full && slots_open == 3 && !d->output_unsupported);
    run(31); assert(has_file(PROVEN) && !has_file(PENDING));
    start(); assert(state() == MORE_ON && !has_file(PENDING)); // the next start does not write it

    // The kernel refuses the long reports: after 1.5 s back to buttons and sticks, and the short reports work
    start(); link_short = true; event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(2.5); d = &s_devices[0];
    assert(d->sw_basic && !d->sw_full && !full_mode && logged("only buttons and sticks") && app_pads() == 1 && !app[0].motion && !app[0].vibration);
    int asked = commands[0x03]; run(3); assert(commands[0x03] == asked);
    out_count = 0; bt_driver_send_rumble_slot(0, 255, 255, NULL); assert(!out_count);
    short_report(2 | 0x40, 0x02, 2, 0xFF); run(0.05); // B, ZL, Plus, D-pad right, stick right
    uint32_t want = DS4_BUTTON_CROSS | DS4_BUTTON_L2 | DS4_BUTTON_OPTIONS | DS4_BUTTON_DPAD_RIGHT;
    assert(last_pad[0].buttons == want && last_pad[0].leftStick.x == 255 && last_pad[0].analogButtons.l2 == 255);
    run(290); assert(last_pad[0].buttons == want && last_pad[0].leftStick.x == 255); // held: the controller is quiet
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
    g_daemon_config.more_bluetooth = 2; start(); event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(3); assert(!out_count && s_devices[0].connected);
    g_daemon_config.more_bluetooth = 1; start(); output_rc = 5; event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(3); assert(last_pad[0].buttons == DS4_BUTTON_CROSS && s_devices[0].sw_basic && !logged("vibration off"));
    // Full reports but no answers: the other commands are sent all the same, three times each
    start(); no_answers = true; event(0x18, SWITCH); short_report(0, 0, 8, 0x80); run(5); assert(s_devices[0].sw_full && s_devices[0].sw_step == SW_SETUP_STEPS && commands[0x30] == 3 && !s_devices[0].sw_basic);

    // After rest mode everything is made again
    now += 60000000; bt_driver_poll_step(); assert(state() == MORE_ON && sw_entries == 8 && accepts(0x057E, 0x2009) && !slots_open);

    // The place is not as expected: nothing is changed and the DualSense works
    stop();
    for (int i = 0; i < 5; i++) for (int part = 2; part < 4; part++) {
        install(); put32(layout_900[i][part], 0x1234);
        uint8_t before[0x10000]; memcpy(before, kernel + 0x5A5000, sizeof before);
        all_log[0] = 0; assert(bt_driver_init() == 0 && ds_entries == 4 && !sw_entries && state() == MORE_MISSING && !memcmp(before, kernel + 0x5A5000, sizeof before));
        install(); stop(); assert(state() == MORE_OFF);
    }
    // Refused by the kernel or by the driver
    kexec_rc = 22; assert(bt_driver_init() == 0 && state() == MORE_FAILED && !sw_entries); kexec_rc = 0; stop();
    register_rc = 2; assert(bt_driver_init() == 0 && state() == MORE_FAILED && !sw_entries && original()); register_rc = 0; stop();
    // Left changed by a OneFamily that was killed
    start(); ds_entries = sw_entries = 0; fd_open = 0; s_bt_registered = false; s_bt_running = false; s_bt_fd = -1; memset(s_more_registered, 0, sizeof s_more_registered); s_more_state = 0; bt_devices_reset(); slots_open = 0;
    assert(!original()); start(); assert(state() == MORE_ON); stop();

    // FW 13.52: six places, the first is another check. FW 10.01: places of the search. Below 9.00: the same,
    // anywhere in the code that was read, and no command is sent to the controller
    firmware = 0x1352; start(); assert(state() == MORE_ON && s_allow_site_count == 6 && logged("one more product comparison")); stop();
    firmware = 0x0505; s_search_done = true; s_search_state = SEARCH_FOUND; memcpy(s_search_places, place, sizeof place);
    s_search_start = 0; s_search_end = 0xA00000;
    start(); assert(state() == MORE_ON && sw_entries == 8 && accepts(0x057E, 0x2009));
    event(0x18, SWITCH); short_report(2, 0, 8, 0x80); run(3); assert(last_pad[0].buttons == DS4_BUTTON_CROSS && !out_count && !s_devices[0].sw_full); stop();
    s_search_end = 0x5A8000; start(); assert(state() == MORE_MISSING && !sw_entries && original()); stop(); // two places are past the end
    s_search_end = 0; start(); assert(state() == MORE_MISSING && original()); stop();
    s_search_end = 0xA00000; put32(layout_900[3][3], 0x1234); start(); assert(state() == MORE_MISSING && !sw_entries); put32(layout_900[3][3], 0x1FAF); stop();
    install_505(); assert(original()); start(); assert(state() == MORE_ON && sw_entries == 8 && accepts(0x057E, 0x2009) && accepts(0x057E, 0x2006) && !accepts(0x057E, 0x2005) && !accepts(0x057E, 0x200A));
    stop(); assert(original());
    for (int i = 0; i < 5; i++) for (int bad = 0; bad < 3; bad++) { // another register, another number, a sign extension
        install_505(); uint32_t c = limit_at(i) - 5; if (bad == 0) kernel[c + 2] ^= 8; if (bad == 1) kernel[c + 5] = 3; if (bad == 2) kernel[c + 1] = 0xBF;
        uint8_t before[0x10000]; memcpy(before, kernel + 0x5A5000, sizeof before);
        start(); assert(state() == MORE_MISSING && !sw_entries && !memcmp(before, kernel + 0x5A5000, sizeof before)); install(); stop();
    }
    firmware = 0x1001; start(); assert(state() == MORE_ON); stop(); firmware = 0x0900;

    // Crash guard, as in a new process: off after a crash, on again when the user turns it off and on
    memset(files, 0, sizeof files); start(); assert(has_file(PENDING)); run(31); assert(!has_file(PENDING) && !has_file(PROVEN));
    event(0x18, DUALSENSE); run(0.01); assert(has_file(PENDING)); input(DUALSENSE, ds, 10); run(0.05); assert(!has_file(PENDING)); // only a DualSense
    event(0x18, SWITCH); run(0.01); assert(has_file(PENDING)); stop();
    write_marker(BLOCKED, search_tag(0x0900)); start(); assert(state() == MORE_CRASHED && original() && !sw_entries);
    bt_driver_refresh_settings(); assert(state() == MORE_CRASHED);
    g_daemon_config.more_bluetooth = 0; bt_driver_refresh_settings(); assert(state() == MORE_OFF && !has_file(BLOCKED));
    g_daemon_config.more_bluetooth = 1; bt_driver_refresh_settings(); assert(state() == MORE_ON); stop();
    write_marker(BLOCKED, "v1.0.0 0900\n"); start(); assert(state() == MORE_ON); stop(); // of another version

    // FW 13.52: the product that the table does not have is changed only if that comparison is there
    assert(!extra_product_place(kernel, 0x1352, 0));
    kernel[0x5B683A - 1] = 0x3D; put32(0x5B683A, 0x1000);
    assert(extra_product_place(kernel, 0x1352, 0) == 0x5B683A && !extra_product_place(kernel, 0x1352, 1) && !extra_product_place(kernel, 0x1350, 0));
    put32(0x5B683A, 0x0CE6); assert(extra_product_place(kernel, 0x1352, 1) == 0x5B683A && !extra_product_place(kernel, 0x1352, 0));
    test_joycon(); test_xbox(); test_brands(); test_low_energy(); test_older(); test_edge(); test_both(); test_limits();
    puts("more_bluetooth: OK");
    return 0;
}
