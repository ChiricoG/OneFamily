// Linux host test for the DualSense speaker test (Issue #154). The Bluetooth driver is simulated from
// the FW 9.00 analysis in Issue #99: a report larger than the link capacity returns 0x802F3709.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static bool requested, undeletable, shrunk;
static uint32_t cap, error, kexecs, max_cap, cap_error, restore_error;
static int audio, state, vibrating, last_seq;
static uint64_t first_us, last_us, max_gap;
static char last_log[512];

void daemon_log(int l, const char *f, ...) { va_list a; va_start(a, f); vsnprintf(last_log, sizeof last_log, f, a); va_end(a); if (getenv("VERBOSE")) puts(last_log); }
void daemon_notify(const char *f, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
int daemon_sys_open(const char *p, int flags, int mode) { return strstr(p, "speaker.test") && requested ? 5 : -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { if (strstr(p, "speaker.test") && !undeletable) requested = false; return 0; }
void usb_driver_load_remap_for_bt(void) {}
int vpad_get_assigned_slot_num(int s) { return 1; }

static uint32_t crc_reference(const uint8_t *d, size_t n) { // CRC-32 of 0xA2 followed by the report
    uint32_t c = 0xFFFFFFFF;
    for (size_t i = 0; i <= n; i++) {
        c ^= i ? d[i - 1] : 0xA2;
        for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320 & -(c & 1));
    }
    return ~c;
}

long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC || n == SYS_FSYNC) return 0;
    if (n == SYS_KEXEC) {
        assert(a == (long)controller_capacity);
        struct CapacityRequest *r = (struct CapacityRequest *)b;
        assert(r->ctx_off == 0x2613DB0 && !requested && (r->target == 78 || r->target == 398));
        if (cap_error && r->target == 398) return cap_error;
        if (restore_error && r->target == 78) { uint32_t e = restore_error; restore_error = 0; return e; }
        kexecs++; cap = shrunk ? 78 : r->target; if (cap > max_cap) max_cap = cap;
        return 0;
    }
    assert(n == SYS_IOCTL && b == 0x80206232L);
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    uint8_t *d = r->d;
    // The large limit also applies to input reports, so it may only be there while an audio report is sent
    assert((cap == 398) == (r->size == 398 && !shrunk));
    if (r->size > cap || error) { // a refused report uses up its sequence number
        last_seq = d[1] >> 4;
        return r->size > cap ? 0x802F3709L : (long)error;
    }
    uint32_t crc; memcpy(&crc, d + r->size - 4, 4);
    assert(d[0] == r->id && !(d[1] & 0x0F) && crc == crc_reference(d, r->size - 4));
    assert(last_seq < 0 || (d[1] >> 4) == ((last_seq + 1) & 15)); last_seq = d[1] >> 4;
    if (d[0] == 0x31) { assert(r->size == 78 && d[2] == 0x10); state++; return 0; }
    assert(d[0] == 0x36 && r->size == 398);
    // Blocks are contiguous: header, length, data; the rest up to the CRC is zero
    static const uint8_t ids[4] = { 0x91, 0x90, 0x92, 0x93 }, len[4] = { 7, 63, 64, 200 };
    int at = 2;
    for (int i = 0; i < 4; i++) { assert(d[at] == ids[i] && d[at + 1] == len[i]); at += 2 + len[i]; }
    for (; at < 394; at++) assert(!d[at]);
    assert(d[10] == (uint8_t)audio && d[13 + 7] == 0x30 && d[13 + 5] == 0x64);
    assert(!memcmp(d + 144, speaker_test_tone[audio % SPEAKER_TONE_FRAMES], 200) && d[144] == 0xF4);
    bool vib = false; for (int i = 78; i < 142; i++) vib |= d[i] != 0;
    if (vib) { assert(audio >= SPK_PART_FRAMES); vibrating++; }
    if (!audio) first_us = now; else if (audio != SPK_PART_FRAMES && now - last_us > max_gap) max_gap = now - last_us;
    last_us = now; audio++;
    return 0;
}

static BtDevice *dev;
static void reset(uint32_t fw) {
    s_current_fw_bcd = fw; s_bt_fd = 3; g_daemon_config.dualsense_bt_mode = 1;
    dev = &s_devices[0]; bt_device_init_entry(dev);
    dev->address = 0x112233445566; dev->connected = dev->capacity_patched = dev->initialized_output = true;
    dev->original_capacity = 78; cap = 78; error = cap_error = 0; shrunk = false; max_cap = kexecs = 0; undeletable = false;
    audio = state = vibrating = 0; last_seq = -1; max_gap = 0;
}
static void run(uint64_t us) { for (uint64_t end = now + us; now < end; now += 4000) { speaker_test_poll(now); assert(cap == 78); } }

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    // Not requested: nothing is sent and the capacity never changes
    reset(0x0900); run(10000000); assert(!kexecs && !audio && !state);

    // Requested: runs once, in real time, and restores the capacity
    requested = true; run(12000000);
    assert(audio == 2 * SPK_PART_FRAMES && state == 2 && vibrating == 14 * 12);
    assert(max_cap == 398 && cap == 78 && kexecs == 2 * (uint32_t)audio + 1 && !s_spk_address && !requested);
    double period = (double)(last_us - first_us - SPK_PAUSE_US) / (audio - 1);
    printf("reports=%d, average period %.1f us, longest gap %llu us\n", audio, period, (unsigned long long)max_gap);
    assert(period > 10640 && period < 10700 && max_gap <= 16000);
    run(10000000); assert(audio == 2 * SPK_PART_FRAMES);

    // Rumble is held back during the test and works again afterwards
    reset(0x0900); requested = true; run(2000000); assert(s_spk_address);
    int s = state; bt_send_rumble_dev(dev, 9, 9, NULL); assert(state == s);
    // Controller lost in the middle: stops and restores
    dev->connected = false; run(8000); assert(!s_spk_address && cap == 78);
    dev->connected = true; bt_send_rumble_dev(dev, 9, 9, NULL); assert(state == s + 1);

    // A busy link is retried, a permanent error ends the test, a refused size ends it at once
    reset(0x0900); requested = true; run(2000000); error = 0x802F3707; run(100000); assert(s_spk_address);
    s_spk.counter = (uint8_t)audio; s_spk.frame = audio; error = 0; run(100000); assert(s_spk_address);
    error = 0x802F3707; run(400000); assert(!s_spk_address && cap == 78 && strstr(last_log, "failed") && strstr(last_log, "0x802F3707"));
    reset(0x0900); requested = true; run(2000000); shrunk = true; run(20000); assert(!s_spk_address && strstr(last_log, "0x802F3709"));
    // The link is gone from the kernel table: nothing large is sent, the test ends
    reset(0x0900); requested = true; run(2000000); cap_error = 2; int a = audio; run(400000);
    assert(!s_spk_address && audio == a && strstr(last_log, "0xCA000002"));

    // The normal limit could not be restored: ends at once and restores it on the way out
    reset(0x0900); requested = true; run(2000000); restore_error = 5; run(100000);
    assert(!s_spk_address && cap == 78 && strstr(last_log, "failed=1,") && strstr(last_log, "0xCB000005"));

    // Other firmwares and Safe Mode: the request is removed and nothing is written
    reset(0x1250); requested = true; run(5000000); assert(!kexecs && !audio && !requested);
    reset(0x0900); dev->capacity_patched = false; requested = true; run(5000000); assert(!kexecs && !audio && !requested);
    // A request file that cannot be deleted never starts the test (last: it turns the check off)
    reset(0x0900); requested = undeletable = true; run(9000000); assert(!kexecs && !audio);
    puts("speaker_test: OK");
    return 0;
}
