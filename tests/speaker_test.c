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
static bool requested, undeletable, shrunk, disc_requested;
static uint64_t disc_address;
static int disc_calls;
static long disc_rc;
static uint32_t cap, error, max_cap, cap_error, restore_error;
static uint64_t busy_us, busy_until;             // how long the link stays busy after a report
static int snapshots, kexecs, sent[4], state, vibrating, last_seq;
static char last_log[512], all_log[65536];

void daemon_log(int l, const char *f, ...) { va_list a; va_start(a, f); vsnprintf(last_log, sizeof last_log, f, a); va_end(a); if (strlen(all_log) + strlen(last_log) + 2 < sizeof all_log) { strcat(all_log, last_log); strcat(all_log, "\n"); } if (getenv("VERBOSE")) puts(last_log); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
int daemon_sys_open(const char *p, int flags, int mode) { return (strstr(p, "speaker.test") && requested) || (strstr(p, "disconnect.test") && disc_requested) ? 5 : -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { if (strstr(p, "disconnect.test") && !undeletable) disc_requested = false; if (strstr(p, "speaker.test") && !undeletable) requested = false; return 0; }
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
        if (a == (long)read_link_state) { // two entries for the same address, one of another controller
            static uint8_t ctx[0x185A0]; struct LinkStateRequest *q = (struct LinkStateRequest *)b;
            assert(q->ctx_off == 0x2613DB0 && q->lock_off && q->unlock_off);
            memset(ctx, 0, sizeof ctx);
            for (int i = 0; i < 3; i++) {
                uint8_t *l = ctx + 0x42A8 + (i == 2 ? 13 : i) * 0x1588; uint64_t addr = i == 1 ? 5 : q->address;
                memcpy(l + 0x30, &addr, 8); uint32_t v = 0x800000 + i; memcpy(l + 0x18, &v, 4);
                v = 0x0201; memcpy(l + 0x121C, &v, 4); v = 78; memcpy(l + 0x1574, &v, 4);
            }
            copy_link_state(ctx, q); snapshots++;
            return q->count ? 0 : 2;
        }
        assert(a == (long)controller_capacity);
        struct CapacityRequest *r = (struct CapacityRequest *)b;
        assert(r->ctx_off == 0x2613DB0 && !requested && (r->target == 78 || r->target == 398));
        if (cap_error && r->target == 398) return cap_error;
        if (restore_error && r->target == 78) { uint32_t e = restore_error; restore_error = 0; return e; }
        kexecs++; cap = shrunk ? 78 : r->target; if (cap > max_cap) max_cap = cap;
        return 0;
    }
    if (n == SYS_IOCTL && b == 0x8008620BL) { assert(!disc_requested && a == 3); disc_address = *(uint64_t *)c; disc_calls++; return disc_rc; }
    assert(n == SYS_IOCTL && b == 0x80206232L);
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    uint8_t *d = r->d;
    // The large limit also applies to input reports, so it may only be there while a large report is sent
    assert((cap == 398) == (r->size > 78 && !shrunk));
    if (r->size > cap || error || now < busy_until) { // a refused report uses up its sequence number
        last_seq = d[1] >> 4;
        return r->size > cap ? 0x802F3709L : error ? (long)error : 0x802F3707L;
    }
    uint32_t crc; memcpy(&crc, d + r->size - 4, 4);
    assert(d[0] == r->id && !(d[1] & 0x0F) && crc == crc_reference(d, r->size - 4));
    assert(last_seq < 0 || (d[1] >> 4) == ((last_seq + 1) & 15)); last_seq = d[1] >> 4;
    busy_until = now + busy_us;
    int part = (int)s_spk.part;
    if (d[0] == 0x31) { assert(r->size == 78 && d[2] == 0x10); state++; if (s_spk_address && !part) sent[0]++; return 0; }
    // Blocks are contiguous: header, length, data; the rest up to the CRC is zero
    static const uint8_t ids[2][4] = { { 0x91, 0x92 }, { 0x91, 0x90, 0x92, 0x93 } }, len[2][4] = { { 7, 64 }, { 7, 63, 64, 200 } };
    int audio = d[0] == 0x36, at = 2, vib_at = audio ? 78 : 13;
    assert(audio ? r->size == 398 && part >= 2 : d[0] == 0x32 && r->size == 142 && part == 1);
    for (int i = 0; i < (audio ? 4 : 2); i++) { assert(d[at] == ids[audio][i] && d[at + 1] == len[audio][i]); at += 2 + len[audio][i]; }
    for (; at < (int)r->size - 4; at++) assert(!d[at]);
    if (audio) {
        assert(d[13 + 7] == 0x30 && d[13 + 5] == 0x64);
        assert(!memcmp(d + 144, speaker_test_tone[sent[part] % SPEAKER_TONE_FRAMES], 200) && d[144] == 0xF4); // none skipped
    }
    bool vib = false; for (int i = vib_at; i < vib_at + 64; i++) vib |= d[i] != 0;
    if (vib) { assert(part != 2); vibrating++; }
    sent[part]++;
    return 0;
}

static BtDevice *dev;
static void reset(uint32_t fw) {
    s_current_fw_bcd = fw; s_bt_fd = 3; g_daemon_config.dualsense_bt_mode = 1;
    dev = &s_devices[0]; bt_device_init_entry(dev);
    dev->address = 0x112233445566; dev->connected = dev->capacity_patched = dev->initialized_output = true;
    dev->original_capacity = 78; cap = 78; error = cap_error = restore_error = 0; shrunk = undeletable = false;
    max_cap = 0; kexecs = state = vibrating = 0; last_seq = -1; memset(sent, 0, sizeof sent); busy_us = busy_until = 0;
    all_log[0] = 0;
}
static void run(uint64_t us) { for (uint64_t end = now + us; now < end; now += 4000) { speaker_test_poll(now); assert(cap == 78); } }
static void start(void) { requested = true; while (!s_spk_address) run(4000); sent[0] = 0; }

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    // Not requested: nothing is sent and the capacity never changes
    reset(0x0900); run(10000000); assert(!kexecs && !state);

    // Free link: every part is complete, in real time, and the capacity is restored
    uint64_t t0; reset(0x0900); start(); t0 = now; while (s_spk_address) run(4000);
    assert(sent[0] == 100 && sent[1] == 200 && sent[2] == 280 && sent[3] == 280 && !requested);
    assert(vibrating == 10 * 12 + 14 * 12 && max_cap == 398 && cap == 78);
    assert(now - t0 < 12500000 && strstr(all_log, "sent=280/280") && strstr(all_log, "gap avg=10.6 ms max=12 ms"));
    int k = kexecs; run(10000000); assert(kexecs == k);

    // Link busy for 60 ms after each report, as in the first console test: nothing is skipped, only slower
    reset(0x0900); busy_us = 58000; start(); t0 = now; while (s_spk_address) run(4000);
    printf("busy link: %d %d %d %d reports in %.1f s\n", sent[0], sent[1], sent[2], sent[3], (now - t0) / 1e6);
    assert(sent[2] > 75 && sent[3] > 75 && now - t0 < 24000000);
    assert(strstr(all_log, "gap avg=60.0 ms max=60 ms") && strstr(last_log, "finished"));

    // Rumble is held back during the test and works again afterwards
    reset(0x0900); start(); run(400000); int s = state; bt_send_rumble_dev(dev, 9, 9, NULL); assert(state == s);
    // Controller lost in the middle: stops and restores
    dev->connected = false; run(8000); assert(!s_spk_address && cap == 78);
    dev->connected = true; bt_send_rumble_dev(dev, 9, 9, NULL); assert(state == s + 1);

    // Any error other than "busy" ends the test at once and restores the capacity
    reset(0x0900); start(); run(400000); error = 0x802F3708; run(40000);
    assert(!s_spk_address && cap == 78 && strstr(last_log, "failed") && strstr(last_log, "0x802F3708"));
    reset(0x0900); start(); run(5000000); shrunk = true; run(20000); assert(!s_spk_address && strstr(last_log, "0x802F3709"));
    reset(0x0900); start(); run(5000000); cap_error = 2; run(20000); assert(!s_spk_address && strstr(last_log, "0xCA000002"));
    reset(0x0900); start(); run(5000000); restore_error = 5; run(20000);
    assert(!s_spk_address && cap == 78 && strstr(last_log, "0xCB000005"));

    // Two reports, then silence (#120, #125): logged once, with a single new calibration request
    reset(0x0900); dev->diag_start_us = now; s_discovered_lock = 0x5A3000; s_discovered_unlock = 0x5A3080; snapshots = 0; dev->last_input_time = now; dev->reports_seen = 2; dev->calibration_requested = dev->calibration_valid = true;
    bt_check_silence(dev, now + 2900000); assert(!strstr(all_log, "no input") && dev->calibration_requested);
    bt_note_output(dev, 0x802F3707); bt_note_output(dev, 0x802F3707); assert(strstr(last_log, "0x802F3707 (ok=0, busy=1"));
    bt_check_silence(dev, now + 3100000);
    assert(snapshots == 2 && strstr(last_log, "(silent) 2/2: flags=0x00800002, state=0x00000201") && strstr(last_log, "capacity=78"));
    assert(strstr(all_log, "no input for 3 s (reports=2") && strstr(all_log, "busy=2") && !dev->calibration_requested);
    dev->calibration_requested = true; all_log[0] = 0;
    bt_check_silence(dev, now + 3200000); assert(!all_log[0]);
    dev->last_input_time = now + 4000000; bt_check_silence(dev, now + 4000000);           // input again, then silent again
    bt_check_silence(dev, now + 7100000); assert(all_log[0] && dev->calibration_requested);

    // What the Companion App shows: silent in Extended mode, also after the driver gave up, not after a disconnection
    AppLinkPad pads[APP_LINK_MAX_PADS]; uint64_t before = now;
    reset(0x0900); dev->last_input_time = now; dev->reports_seen = 2;
    assert(bt_driver_app_pads(pads, 1, APP_LINK_MAX_PADS) == 2 && pads[1].bluetooth && pads[1].extended && !pads[1].silent);
    now += 3000000; assert(bt_driver_app_pads(pads, 0, APP_LINK_MAX_PADS) == 1 && pads[0].silent == 1);
    dev->connected = false; dev->away_since = now; assert(bt_driver_app_pads(pads, 0, APP_LINK_MAX_PADS) == 1 && pads[0].silent == 1);
    dev->last_ev_type = 0x19; assert(bt_driver_app_pads(pads, 0, APP_LINK_MAX_PADS) == 0);
    dev->connected = true; dev->reports_seen = 500; assert(bt_driver_app_pads(pads, 0, APP_LINK_MAX_PADS) == 1 && !pads[0].silent);
    dev->capacity_patched = false; dev->reports_seen = 0; assert(bt_driver_app_pads(pads, 0, APP_LINK_MAX_PADS) == 1 && pads[0].silent == 2 && !pads[0].vibration);
    now = before;

    // Disconnect test (#120, #125): once per request, silent controller first, only on FW 9.00
    reset(0x0900); BtDevice *other = &s_devices[1]; bt_device_init_entry(other); other->address = 0xABC; other->connected = other->silent = true;
    disconnect_test_poll(now); assert(!disc_calls);
    disc_requested = true; now += 3000000; disconnect_test_poll(now);
    assert(disc_calls == 1 && disc_address == 0xABC && !disc_requested && strstr(last_log, "0x00000000"));
    now += 200000; disconnect_test_poll(now); other->last_ev_type = 0x19; disconnect_test_poll(now);
    assert(strstr(last_log, "controller disconnected after 200 ms"));
    now += 9000000; disconnect_test_poll(now); assert(disc_calls == 1);
    disc_requested = true; now += 3000000; disconnect_test_poll(now); assert(disc_calls == 2 && disc_address == dev->address);
    now += 5000000; disconnect_test_poll(now); assert(strstr(last_log, "still connected after 5000 ms"));
    disc_requested = true; disc_rc = 0x802F3701; now += 3000000; disconnect_test_poll(now); assert(disc_calls == 3 && !s_disc_address && strstr(last_log, "0x802F3701"));
    dev->last_ev_type = 0x19; disc_requested = true; now += 3000000; disconnect_test_poll(now); assert(disc_calls == 3 && disc_requested); // nothing linked
    dev->last_ev_type = 0; s_current_fw_bcd = 0x1402; now += 3000000; disconnect_test_poll(now); assert(disc_calls == 3 && !disc_requested);
    s_current_fw_bcd = 0x0900; disc_requested = undeletable = true; now += 3000000; disconnect_test_poll(now); assert(disc_calls == 3);
    disc_requested = undeletable = false; bt_device_init_entry(other);

    // Kernel memory is not read on firmwares without a verified offset
    s_current_fw_bcd = 0x1402; snapshots = 0; bt_log_link_state(dev, "x"); assert(!snapshots);

    // Other firmwares and Safe Mode: the request is removed and nothing is written
    reset(0x1250); requested = true; run(5000000); assert(!kexecs && !state && !requested);
    reset(0x0900); dev->capacity_patched = false; requested = true; run(5000000); assert(!kexecs && !state && !requested);
    // A request file that cannot be deleted never starts the test (last: it turns the check off)
    reset(0x0900); requested = undeletable = true; run(9000000); assert(!kexecs && !state);
    puts("speaker_test: OK");
    return 0;
}
