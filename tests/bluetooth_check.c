// Linux host test for the read-only Bluetooth check (Issue #154): Low Energy support of the chip and the second entry of
// the allowlist. The places are the ones published for FW 9.00; the instructions between them are an example, because
// only the values and their distance are known. It cannot tell what a real console answers.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static uint8_t image[AOB_SAFE_SCAN_END + 0x1000];
static bool readonly_disk, stuck;
static int synced, notified, kexecs;
static char last_note[256];
static char all_log[1 << 16];

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(last_note, sizeof last_note, f, a); va_end(a); notified++; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
static bool requested;
static bool *marker(const char *p) { return strstr(p, "bluetooth.check") ? &requested : NULL; }
static int bt_opens;
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { bt_opens++; return -1; }
    bool *m = marker(p);
    if (!m) return -1;
    if (flags & 0x0200) { if (readonly_disk) return -1; *m = true; return 5; }
    return *m ? 5 : -1;
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { bool *m = marker(p); if (m && !stuck) *m = false; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) {}
int daemon_sys_read(int fd, void *b, size_t n) { return -35; }
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = s_current_fw_bcd << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return 1; }
void vpad_reactivate_slot(int s) {}
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) { return -1; }
int vpad_send_data_slot(int s, const OrbisPadData *d) { return 0; }
void vpad_slot_close(int s) {}

static uint8_t chip[8];
static bool has_context;
static uint32_t asked_ctx;
static long kexec_rc;
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    assert(n == SYS_KEXEC && a == (long)read_bluetooth_check); // nothing else reaches the kernel
    assert(!requested && synced >= 2);                         // the request is gone and the log is on disk
    struct BtCheckRequest *r = (struct BtCheckRequest *)b;
    kexecs++; asked_ctx = r->ctx_off;
    if (kexec_rc) return kexec_rc;
    if (r->ctx_off && has_context) { memcpy(r->features, chip, 8); r->have_features = 1; }
    return find_second_entry(image, r);
}

static void put(uint32_t at, const char *bytes, int n) { memcpy(image + at, bytes, n); }
static const uint32_t sites[5][3] = { // FW 9.00: 044F, 06F8, 1FAF
    { 0x5A5E56, 0x5A5E61, 0x5A5E71 }, { 0x5A66C6, 0x5A66D1, 0x5A66DE }, { 0x5AA498, 0x5AA4A6, 0x5AA4B5 },
    { 0x5AA84D, 0x5AA858, 0x5AA869 }, { 0x5AA8CB, 0x5AA8D6, 0x5AA8E4 } };
static void entry(uint32_t vid, uint32_t second, uint32_t pid) {
    put(vid - 2, "\x81\xF9\x4C\x05\x00\x00", 6);
    put(second - 2, "\x81\xF9\xF8\x06\x00\x00", 6);
    put(pid - 2, "\x81\xC2\xAF\x1F\x00\x00\x66\x83\xFA\x02\x72\x10", 12);
}
static void build(void) {
    memset(image, 0x90, sizeof image);
    s_allow_site_count = 5;
    for (int i = 0; i < 5; i++) { entry(sites[i][0], sites[i][1], sites[i][2]); s_allow_sites[i] = sites[i][0]; }
}
static int count(const char *t) { int n = 0; for (const char *p = all_log; (p = strstr(p, t)); p++) n++; return n; }
static uint8_t before[sizeof image];
static void ask(uint32_t fw, const char *features) {
    s_current_fw_bcd = fw; has_context = features != NULL; if (features) memcpy(chip, features, 8);
    requested = true; all_log[0] = 0; synced = notified = kexecs = 0; memcpy(before, image, sizeof image);
    for (int i = 0; i < 5; i++) bluetooth_check_poll(now += 3000000);
    assert(!memcmp(before, image, sizeof image));
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    build();
    for (int i = 0; i < 5; i++) bluetooth_check_poll(now += 3000000);
    assert(!kexecs && !notified);                                                 // no file, nothing happens

    // Low Energy chip, and one without it
    ask(0x0900, "\xBF\xFE\x8D\xFE\xDB\xFF\x7B\x87");
    assert(kexecs == 1 && notified == 1 && asked_ctx == 0x2613DB0);               // once for each file
    assert(count("Low Energy = yes, together with normal Bluetooth = yes") == 1 && count("BF FE 8D FE DB FF 7B 87"));
    assert(count("second entry in 5 of 5 places (06F8 compared 5 times, 5 with 1FAF)") == 1);
    assert(count("06F8=0x5A5E61, 1FAF=0x5A5E71, code[-3] ") == 1 && count("06F8=0x5AA8D6, 1FAF=0x5AA8E4") == 1);
    assert(strstr(last_note, "Low Energy: yes. Second entry: 5 of 5"));
    ask(0x0900, "\xBF\xFE\x8D\xFE\x9B\xFF\x79\x83");
    assert(count("Low Energy = no, together with normal Bluetooth = no") == 1 && strstr(last_note, "Low Energy: no."));

    // Another firmware: bytes that are not the features of a chip are never shown
    ask(0x1402, NULL); assert(!asked_ctx && count("context 0x0000000 (not known)") && count("not known (no context)") == 1);
    s_derived_ctx_off = 0x2612550;
    ask(0x1402, "\x12\x34\x56\x78\x9A\xBC\xDE\xF0");
    assert(asked_ctx == 0x2612550 && count("(derived)") && count("another place on this firmware") == 1);
    assert(!count("features=") && !count("12 34") && !count("123456") && strstr(last_note, "not known"));
    s_derived_ctx_off = 0;

    // A place without the second entry, other comparisons, and more matches than the list can hold
    build(); memset(image + sites[2][1] - 2, 0x90, 6); ask(0x0900, NULL);
    assert(count("second entry in 4 of 5 places (06F8 compared 4 times, 4 with 1FAF)") == 1);
    build(); put(0x500000, "\x81\xF9\xF8\x06\x00\x00", 6); put(0x510000, "\xF8\x06\x00\x00\xAF\x1F", 6); ask(0x0900, NULL);
    assert(count("second entry in 5 of 5 places (06F8 compared 6 times, 5 with 1FAF)") == 1);
    for (int i = 0; i < 10; i++) entry(0x500000 + i * 0x100, 0x50000B + i * 0x100, 0x50001B + i * 0x100);
    ask(0x0900, NULL); assert(count("compared 15 times, 15 with 1FAF)") == 1 && count("code[-3]") == BTCHECK_SITES);
    build(); put(AOB_SAFE_SCAN_END - 0x101, "\x81\xF9\xF8\x06\xAF\x1F", 6); ask(0x0900, NULL); // last bytes of the window

    // The kernel refuses, or the file cannot be deleted
    build(); kexec_rc = 22; ask(0x0900, NULL); assert(count("failed (rc=22)") == 1 && notified == 1); kexec_rc = 0;
    stuck = true; ask(0x0900, NULL); assert(!kexecs && count("cannot delete") == 1);
    puts("bluetooth_check: OK");
    return 0;
}
