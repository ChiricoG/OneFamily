// Linux host test for the Bluetooth check on firmwares below 9.00: it finds the comparisons with Thrustmaster anywhere in
// the code by the distances known from FW 9.00 to 14.02, never asks for memory outside the code, and stops at the first
// thing it does not recognize. The code is an example: nobody has seen these places on a kernel below 9.00.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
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
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t pid) {}
int daemon_sys_read(int fd, void *b, size_t n) { return -35; }
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
int daemon_kernel_load_start_module(const char *p, int *h) { return -1; }
int daemon_sys_load_prx(const char *p, int *h) { return -1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = s_current_fw_bcd << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return 1; }
void vpad_reactivate_slot(int s) {}
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) { return -1; }
int vpad_send_data_slot(int s, const OrbisPadData *d) { return 0; }
void vpad_slot_close(int s) {}
int32_t vpad_get_slot_user_id(int s) { return -1; }


#define TEXT 0xA3C010u // not a multiple of a block
static uint8_t kernel[TEXT];
static int entries, chunks, bad_block;
static long entry_rc;
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC) { synced++; return 0; }
    if (n != SYS_KEXEC) return -1;
    struct KernelReadRequest *r = (struct KernelReadRequest *)b;
    assert(!requested && synced); // the request is gone and the log is on disk before the kernel is read
    if (a == (long)read_kernel_entry) {
        entries++;
        if (entry_rc) return entry_rc;
        assert(r->copyout_off && r->copyout_off + sizeof r->entry <= TEXT);
        memcpy(r->magic, kernel, 4);
        memcpy(r->entry, kernel + r->copyout_off, sizeof r->entry);
        return 0;
    }
    assert(a == (long)read_kernel_chunk && entries); // no patch, no lock, no other function of the kernel
    chunks++;
    assert(r->size <= LEGACY_CHUNK && (uint64_t)r->offset + r->size <= TEXT);
    if (bad_block && r->offset == (uint32_t)bad_block) return 14;
    memcpy(r->data + LEGACY_OVERLAP, kernel + r->offset, r->size);
    return 0;
}

static void put32(uint32_t at, uint32_t v) { memcpy(kernel + at, &v, 4); }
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
    if (copyout_offset(fw)) memcpy(kernel + copyout_offset(fw), "\x55\x48\x89\xE5\x65\x48\x8B\x04\x25\x20\x00\x00\x00", 13);
    cmp(0x300100, 0x054C); cmp(0x300120, 0x05C4);
    s_current_fw_bcd = fw; entry_rc = 0; bad_block = 0;
}
static void group(uint32_t base, int shift, int products) {
    for (int i = 0; i < 5; ++i) {
        uint32_t vid = base + s_known_vid_steps[i] + (i > 1 ? shift : 0);
        cmp(vid, 0x044F); cmp(vid + 0xB, 0x06F8);
        if (i < products) cmp(vid + s_known_pid_steps[i], 0x1000);
    }
}
static void run(void) {
    all_log[0] = 0; last_note[0] = 0; synced = notified = entries = chunks = 0;
    requested = true;
    for (int i = 0; i < 20; ++i) { now += 1000000; bt_driver_poll_step(); }
    assert(!requested && notified == 1 && bt_opens == 0 && entries <= 1); // once, and the driver never started
}
static bool has(const char *t) { return strstr(all_log, t) != NULL; }

int main(void) {
    static const uint32_t fws[] = { 0x500, 0x505, 0x550, 0x553, 0x555, 0x620, 0x650, 0x672, 0x702, 0x755, 0x803, 0x852 };
    s_bt_running = false;
    for (unsigned f = 0; f < sizeof fws / sizeof *fws; ++f) { // the known layout, anywhere in the code
        fresh(fws[f]); group(0x4A0000 + f * 0x51237, f & 1 ? 0x10 : 0, 5); run();
        assert(has("044F: 5 (16-bit: 0), 06F8: 5, 054C: 1, 05C4: 1. Blocks not readable: 0"));
        assert(has("same layout as on 9.00 and later") && strstr(last_note, "looks possible") && has("05C4 at 0x300120"));
    }
    for (int d = 0; d < 12; ++d) { // a comparison across two blocks is found once
        fresh(0x505); group(0x4A4000 - d, 0, 5); run();
        assert(has("044F: 5 (") && has("same layout as on 9.00 and later"));
    }
    fresh(0x505); cmp(TEXT - 5, 0x044F); run(); // near the end of the code
    assert(has("044F: 1 (") && has("not in the known form") && strstr(last_note, "not clear"));
    fresh(0x505); group(0x5A0000, 0x200, 5); run();
    assert(has("five places, but not the known layout") && strstr(last_note, "not clear"));
    fresh(0x505); group(0x5A0000, 0, 3); run();
    assert(has("five places, but not the known layout"));
    fresh(0x505); memcpy(kernel + 0x5A0000, "\x66\x81\xF9\x4F\x04", 5); memcpy(kernel + 0x5A1000, "\x66\x3D\x4F\x04", 4); run();
    assert(has("044F: 0 (16-bit: 2)") && has("not in the known form"));
    fresh(0x505); for (int i = 0; i < 60; ++i) { cmp(0x400000 + i * 0x2000, 0x044F); cmp(0x401000 + i * 0x2000, 0x05C4); } run();
    assert(has("044F: 60 (") && has("05C4: 61."));
    fresh(0x505); run();
    assert(has("no comparison with 044F") && strstr(last_note, "entry not found"));
    fresh(0x505); group(0x5A0000, 0, 5); bad_block = 0x700000; run(); // copyout answers with an error: go on
    assert(has("not readable: 1") && has("same layout"));

    fresh(0x505); kernel[copyout_offset(0x505) + 4] = 0x66; run(); // another function there: it is never called
    assert(chunks == 0 && entries == 1 && has("not recognized") && has("copyout code 554889E5"));
    fresh(0x505); kernel[1] = 'X'; run();
    assert(chunks == 0 && has("header not found"));
    fresh(0x505); entry_rc = 22; run();
    assert(chunks == 0 && has("rc=22") && !has("copyout code"));
    fresh(0x505); segment(1, 1, 5, 0xFFFFFFFF82200000ULL, 0x90000000ULL); run(); // a size that makes no sense
    assert(chunks == 1 && has("step 2, kernel code 0x0 bytes") && strstr(last_note, "step 2"));
    fresh(0x505); kernel[0x38] = 200; run();
    assert(chunks == 1 && strstr(last_note, "step 2"));
    fresh(0x505); segment(1, 1, 5, 0xFFFFFFFF82201000ULL, TEXT); segment(2, 1, 6, 0xFFFFFFFF82200000ULL, 0x1000); run();
    assert(chunks == 1 && strstr(last_note, "step 2"));
    fresh(0x871); run(); // not in the list: the kernel is not read at all
    assert(entries == 0 && chunks == 0 && strstr(last_note, "does not know"));

    fresh(0x505); requested = false; all_log[0] = 0; entries = chunks = 0; // nothing without a request
    for (int i = 0; i < 20; ++i) { now += 1000000; bt_driver_poll_step(); }
    assert(entries == 0 && chunks == 0 && !all_log[0]);
    fresh(0x505); requested = true; stuck = true; notified = 0; // a file that cannot be deleted would repeat forever
    for (int i = 0; i < 20; ++i) { now += 1000000; bt_driver_poll_step(); }
    assert(entries == 0 && chunks == 0);
    puts("legacy Bluetooth check: OK");
    return 0;
}
