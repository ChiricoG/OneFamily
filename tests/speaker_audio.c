// Linux host test for the game audio on the DualSense speaker (Issue #154). The network, the Opus encoder and the
// Bluetooth link are simulated: it checks when OneFamily sends, what it sends and that everything is put back.
// After FW 9.00 the kernel is an image with only the parts that OneFamily compares. It cannot tell how it sounds on a
// console, or whether another firmware has these parts.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000, busy_until, busy_us;
static bool marker, no_net, no_opus, encoder;
static uint32_t cap = 78, error;
static int fast, modes, audio, state, sockets, port_open;
static uint8_t last_state[63], last_opus[200], last_motor[2];
static char all_log[1 << 16];
static uint8_t box[64][16 + 480 * 4];   // UDP packets that wait to be read
static int box_head, box_tail;

void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
// The crash guard: pending, retry, blocked, ok
static bool there[4], readonly_disk; static char text_of[4][64];
static int guard_file(const char *p) {
    static const char *names[] = { "/data/onefamily/audio.pending", "/data/onefamily/audio.retry", "/data/onefamily/audio.blocked", "/data/onefamily/audio.ok" };
    for (int i = 0; i < 4; i++) if (!strcmp(p, names[i])) return i;
    return -1;
}
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, OF_AUDIO_MARKER_FILE)) { assert(flags & 0x0200); marker = true; return 5; }
    int g = guard_file(p); if (g < 0) return -1;
    if (flags & 0x0200) { if (readonly_disk) return -1; there[g] = true; text_of[g][0] = 0; return 10 + g; }
    return there[g] ? 10 + g : -1;
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { if (fd < 10) return -1; int l = (int)strlen(text_of[fd - 10]); assert((size_t)l <= n); memcpy(b, text_of[fd - 10], l); return l; }
void vpad_slot_close(int slot) {}
int daemon_sys_write(int fd, const void *b, size_t n) { if (fd >= 10) { assert(n < 64); memcpy(text_of[fd - 10], b, n); text_of[fd - 10][n] = 0; } return (int)n; }
int daemon_sys_unlink(const char *p) { if (!strcmp(p, OF_AUDIO_MARKER_FILE)) marker = false; int g = guard_file(p); if (g >= 0) there[g] = false; return 0; }
void usb_driver_load_remap_for_bt(void) {}
int vpad_get_assigned_slot_num(int s) { return s + 1; }
int32_t vpad_get_slot_user_id(int s) { return 100 + s; }

static int32_t net_socket(const char *n, int32_t a, int32_t b, int32_t c) { sockets++; return 7; }
static int32_t net_option(int32_t s, int32_t l, int32_t o, const void *v, uint32_t n) { return 0; }
static int32_t net_bind(int32_t s, const void *a, uint32_t n) { assert(!memcmp((const uint8_t *)a + 2, "\x1D\x6A\x7F\0\0\1", 6)); port_open = 1; return 0; } // only this console
static int32_t net_recv(int32_t s, void *b, size_t n, int32_t f, void *from, uint32_t *l) { if (box_tail == box_head) return -1; assert(n >= sizeof box[0]); memcpy(b, box[box_tail++ % 64], sizeof box[0]); return sizeof box[0]; }
static int32_t net_close(int32_t s) { port_open = 0; return 0; }
static int opus_size(int32_t c) { return 1500; }
static int opus_create(void *s, int32_t r, int32_t c, int32_t a) { assert(!encoder && r == 48000 && c == 2); encoder = true; return 0; }
static int opus_ctl(void *s, int32_t r, ...) { return 0; }
static int opus_encode(void *s, const int16_t *p, int32_t n, uint8_t *d, int32_t m) { assert(encoder && n == 480 && m == 200); memset(d, p[0] & 0xFF, 200); return 200; }
static int opus_destroy(void *s) { encoder = false; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) {
    static const struct { const char *n; void *f; } list[] = {
        { "sceNetSocket", net_socket }, { "sceNetSetsockopt", net_option }, { "sceNetBind", net_bind }, { "sceNetRecvfrom", net_recv }, { "sceNetSocketClose", net_close },
        { "sceOpusCeltEncGetSize", opus_size }, { "sceOpusCeltEncCreate", opus_create }, { "sceOpusCeltEncCtl", opus_ctl }, { "sceOpusCeltEncEncode", opus_encode }, { "sceOpusCeltEncDestroy", opus_destroy } };
    if (strstr(n, "sceNet") && no_net) return -1;
    if (strstr(n, "sceOpus") && no_opus) return -1;
    for (unsigned i = 0; i < sizeof list / sizeof *list; i++) if (!strcmp(n, list[i].n)) { *o = list[i].f; return 0; }
    return -1;
}
int daemon_kernel_load_start_module(const char *p, int *h) { return -1; }
int daemon_sys_load_prx(const char *p, int *h) { return -1; }

// The parts of the kernel that the search checks, with the distances of FW 9.00. Nothing is copied from a console but
// the instructions that OneFamily compares
static uint8_t image[0xCF1000], original[0xCF1000];
static struct { uint32_t ctx, lookup, send, lock, unlock, mode, hci, text; } K;
static int searches;
static void put(uint32_t at, const char *b, int n) { memcpy(image + at, b, n); }
#define PUT(at, text) put(at, text, sizeof(text) - 1)
static void rel(uint32_t at, uint32_t dest) { uint32_t v = dest - (at + 4); memcpy(image + at, &v, 4); }
static void build(uint32_t by) {
    memset(image, 0xCC, sizeof image);
    K.ctx = 0x2613DB0 - by; K.lookup = 0x5AB840 - by; K.send = 0x5BE463 - 2 * by; K.lock = 0x5AFF70 - 3 * by; K.unlock = K.lock + 0x80; K.mode = 0x5B6620 - by; K.hci = 0x5AB4D0 + by; K.text = 0xAD5CC0 - 16 * by;
    uint32_t c = K.send, m = K.mode, mutex = K.ctx - 0x768;
    PUT(c - 0x15C, "\xE8"); rel(c - 0x15B, K.lock); PUT(c - 0x157, "\x85\xC0\x0F\x85");
    PUT(c - 0x140, "\xE8"); rel(c - 0x13F, K.lookup); PUT(c - 0x13B, "\x48\x85\xC0\x0F\x84");
    PUT(c - 0x2B, "\x44\x89\xFF\xE8"); rel(c - 0x27, K.unlock);
    PUT(c, "\x48\x63\x89\x74\x15\x00\x00\x41\xBF\x09\x37\x2F\x80\x48\x3B\x4D\xC0\x72\xC2\x49\x81\xC5\xCC\x0E\x02\x00\x48\x89\xDF\xB9\x01\x00\x00\x00\x48\x8B\x55\xC0");
    PUT(K.lock, "\x55\x48\x89\xE5\x48\x8D\x3D"); rel(K.lock + 7, mutex); PUT(K.lock + 11, "\xE8"); rel(K.lock + 12, K.lock + 0x20); PUT(K.lock + 16, "\x31\xC0\x5D\xC3"); PUT(K.lock + 0x20, "\x55\x48\x89\xE5");
    PUT(K.unlock, "\x55\x48\x89\xE5\x53\x50\x89\xFB\x48\x8D\x3D"); rel(K.unlock + 11, mutex); PUT(K.unlock + 15, "\xE8"); rel(K.unlock + 16, K.unlock + 0x20); PUT(K.unlock + 20, "\x89\xD8\x48\x83\xC4\x08\x5B\x5D\xC3"); PUT(K.unlock + 0x20, "\x55\x48\x89\xE5");
    PUT(m, "\x55\x48\x89\xE5\x48\x8B\x8F\x38\x06\x00\x00\x80\x79\x2F\x02\x0F\x85"); PUT(m + 0x15, "\x0F\xB7\x51\x28\x81\xFA\x4C\x05\x00\x00\x0F\x85"); PUT(m + 0x25, "\x0F\xB7\x49\x2A\x81\xF9\xC4\x05\x00\x00\x0F\x85");
    PUT(m + 0x35, "\x48\x89\xF8\x48\x8B\x3F\x83\x78\x1C\x02");
    PUT(m + 0x74, "\x48\x8D\x15"); rel(m + 0x77, K.text); PUT(m + 0x7B, "\xBE\x04\x08\x00\x00\x89\x48\x18\x0F\xB7\x48\x48\x31\xC0\x5D\xE9"); rel(m + 0x8B, K.hci);
    PUT(m + 0xD7, "\x0F\xB7\x48\x48\xC7\x80\x64\x15\x00\x00\x18\x3C\x00\x00\x48\x8D\x15"); rel(m + 0xE8, K.text + 2); PUT(m + 0xEC, "\xBE\x0F\x04\x00\x00\x41\xB8\x18\x3C\x00\x00\xEB\x2C");
    PUT(m + 0x105, "\x0F\xB7\x48\x48\x48\x8D\x15"); rel(m + 0x10C, K.text + 2); PUT(m + 0x110, "\xBE\x0F\x04\x00\x00\x41\xB8\x18\x33\x00\x00\xC7\x80\x64\x15\x00\x00\x18\x33\x00\x00\x31\xC0\x5D\xE9"); rel(m + 0x129, K.hci);
    PUT(m + 0x144, "\x48\x8D\x15"); rel(m + 0x147, K.text + 5); PUT(m + 0x14B, "\xBE\x03\x08\x00\x00\x41\xB8\x12\x00\x00\x00\x41\xB9\x12\x00\x00\x00\x89\x48\x18\x0F\xB7\x48\x48\x31\xC0\x6A\x00\x6A\x01\xE8"); rel(m + 0x16A, K.hci);
    PUT(K.hci, "\x55\x48\x89\xE5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xEC\x68"); put(K.text, "2\0" "22\0" "22222", 11);
    memcpy(original, image, sizeof image);
}

static int stuck; // the kernel refuses to put the limit back, so many times
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == 592) { ((int *)a)[0] = 1; *(int *)c = 1; return 0; } // one loaded module
    if (n == SYS_SYNC || n == SYS_FSYNC) return 0;
    if (n == SYS_KEXEC) {
        if (a == (long)dualsense_audio_mode_ring0) { struct AudioLinkModeRequest *r = (void *)b;
            if (s_current_fw_bcd == 0x0900) assert(r->ctx_off == 0x2613DB0 && r->lock_off == 0x5AFF70 && r->unlock_off == 0x5AFFF0 && r->hci_off == 0x5AB4D0 && r->tpl2_off == 0xAD5CC0 && r->tpl22_off == 0xAD5CC2 && r->tpl22222_off == 0xAD5CC5);
            else assert((there[0] || there[3] || r->mode == 1) && r->ctx_off == K.ctx && r->lock_off == K.lock && r->unlock_off == K.unlock && r->hci_off == K.hci && r->tpl2_off == K.text && r->tpl22_off == K.text + 2 && r->tpl22222_off == K.text + 5);
            fast = r->mode == 0; modes++; r->rc = 0; return 0; }
        if (a == (long)read_audio_places) { assert(s_current_fw_bcd > 0x0900); searches++; return find_audio_places(image, (struct AudioPlaces *)b); }
        assert(a == (long)controller_capacity);
        { struct CapacityRequest *q = (void *)b; bool old = s_current_fw_bcd == 0x0900;
          assert(q->ctx_off == (old ? 0x2613DB0 : K.ctx) && q->lock_off == (old ? s_discovered_lock : K.lock) && q->unlock_off == (old ? s_discovered_unlock : K.unlock)); }
        if (((struct CapacityRequest *)b)->target == 78 && stuck) { stuck--; return 5; }
        cap = ((struct CapacityRequest *)b)->target;
        return 0;
    }
    assert(n == SYS_IOCTL && b == 0x80206232L);
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    assert((cap == 398) == (r->size > 78) || (cap == 398 && s_raised_address));                       // large only while a large report is sent
    if (error && r->size > 78) return error;
    if (now < busy_until) return 0x802F3707L;
    busy_until = now + busy_us;
    if (r->d[0] == 0x31) { assert(r->size == 78 && r->d[2] == 0x10); last_motor[0] = r->d[6]; last_motor[1] = r->d[5]; state++; return 0; }
    uint8_t *d = r->d;
    assert(d[0] == 0x36 && r->size == 398 && fast && d[2] == 0x91 && d[11] == 0x90 && d[12] == 63 && d[76] == 0x92 && d[142] == 0x93 && d[143] == 200);
    memcpy(last_state, d + 13, 63); memcpy(last_opus, d + 144, 200); audio++;
    return 0;
}

static BtDevice *dev;
static void packet(uint32_t user, int16_t value) {
    uint8_t *p = box[box_head++ % 64]; OneFamilyAudioHeader h = { OF_AUDIO_PACKET_MAGIC, 1, 480, user, 0, 0 };
    memcpy(p, &h, 16); for (int i = 0; i < 960; i++) memcpy(p + 16 + 2 * i, &value, 2);
}
// One millisecond at a time; the game writes a frame every 10 ms (value < 0: it writes nothing)
static void play(int ms, uint32_t user, int value) {
    for (int i = 0; i < ms; i++, now += 1000) { if (value >= 0 && i % 10 == 0) packet(user, (int16_t)value); dualsense_audio_poll(now); assert(cap == 78); }
}
static int count(const char *t) { int n = 0; for (const char *p = all_log; (p = strstr(p, t)); p++) n++; return n; }
static void reset(uint32_t fw, int option) { // OneFamily starts again
    dualsense_audio_shutdown(); box_head = box_tail = 0;
    s_current_fw_bcd = fw; s_bt_fd = 3; g_daemon_config.dualsense_bt_mode = 1; g_daemon_config.dualsense_speaker_volume = 80; g_daemon_config.dualsense_game_audio = option; g_daemon_config.dualsense_vibration = 100; g_daemon_config.enable_rumble = 1;
    dev = &s_devices[0]; bt_device_init_entry(dev);
    dev->address = 0x112233445566; dev->connected = dev->extended_ready = dev->initialized_output = true; dev->vpad_slot = 0;
    s_discovered_lock = s_discovered_unlock = 0; s_derived_ctx_off = K.ctx; s_derived_lookup = K.lookup; searches = 0;
    memset(&s_audio_kernel, 0, sizeof s_audio_kernel);
    cap = 78; error = 0; busy_us = busy_until = 0; no_net = no_opus = false; audio = state = modes = sockets = 0; all_log[0] = 0;
    s_audio.start_retry_us = s_audio.net_retry_us = s_audio.marker_retry_us = 0; s_audio.net_failed = s_audio.opus_lib = false;
}
static void no_files(void) { memset(there, 0, sizeof there); }
static int app_state(void) { AppLinkBluetooth b; bt_driver_app_state(&b); return b.audio; }
static void untouched(void) { play(2000, 100, 7); assert(!marker && !sockets && !modes && !audio && !state && !bt_driver_audio_active()); }

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    build(0);
    // Off, muted, or a firmware without Extended mode: no file for the plugin, no socket, nothing sent, nothing read
    reset(0x0900, 0); untouched();
    reset(0x1100, 0); untouched(); assert(!searches && app_state() == 0);
    reset(0x0850, 1); untouched(); assert(!searches && app_state() == 0);
    reset(0x0900, 1); g_daemon_config.dualsense_speaker_volume = 0; untouched();
    reset(0x0900, 1); dev->extended_ready = false; untouched();                  // Safe Mode

    // On: the plugin gets its file, silence does not start anything, sound does, 100 reports a second
    reset(0x0900, 1); play(500, 100, 0); assert(marker && port_open && !bt_driver_audio_active() && !modes);
    play(2000, 100, 7); assert(bt_driver_audio_active() && fast && encoder && audio >= 195 && audio <= 201 && last_opus[0] == 7);
    assert(last_state[5] == 0x3D + 80 * (0x64 - 0x3D) / 100 && last_state[7] == 0x30);
    // Rumble travels with the sound, at full strength
    int before = state; bt_send_rumble_dev(dev, 200, 90, NULL); play(50, 100, 7);
    assert(state == before && last_state[3] == 200 && last_state[2] == 90 && (last_state[1] & 0x40) && !last_state[36]);
    // The strength of the settings, also while it vibrates. The triggers keep theirs, and a light vibration is still felt
    g_daemon_config.dualsense_vibration = 50; play(50, 100, 7); assert(last_state[3] == 100 && last_state[2] == 45 && !last_state[36]);
    g_daemon_config.dualsense_vibration = 25; bt_send_rumble_dev(dev, 1, 0, NULL); play(50, 100, 7); assert(last_state[3] == 1 && last_state[2] == 0);
    g_daemon_config.dualsense_vibration = 0; bt_send_rumble_dev(dev, 200, 90, NULL); play(50, 100, 7); assert(last_state[3] == 0 && last_state[2] == 0);
    g_daemon_config.dualsense_vibration = 100;
    // Silence for five seconds: stops, the normal link is back, and the rumble goes on without the stream
    play(5200, 100, 0); assert(!bt_driver_audio_active() && !fast && !encoder && state > before && last_motor[0] == 200 && last_motor[1] == 90);
    // Without sound: a new setting reaches the controller at once and does not stop the vibration
    g_daemon_config.dualsense_vibration = 75; before = state; bt_driver_refresh_settings(); assert(state == before + 1 && last_motor[0] == 150 && last_motor[1] == 67);
    g_daemon_config.enable_rumble = 0; bt_driver_refresh_settings(); assert(!last_motor[0] && !last_motor[1]);
    g_daemon_config.enable_rumble = 1; g_daemon_config.dualsense_vibration = 100;
    // A rumble that ended while no sound was playing does not come back with the next sound
    bt_send_rumble_dev(dev, 0, 0, NULL); play(300, 100, 9); assert(bt_driver_audio_active() && last_state[3] == 0 && last_state[2] == 0);
    // ... and one that is already on when the sound starts is not cut
    play(2000, 0, -1); assert(!bt_driver_audio_active());                           // the game closed the port
    bt_send_rumble_dev(dev, 50, 60, NULL); play(300, 100, 9); assert(last_state[3] == 50 && last_state[2] == 60);
    // Switched off, or muted, while it plays
    g_daemon_config.dualsense_game_audio = 0; play(20, 100, 9); assert(!bt_driver_audio_active() && !marker && !fast);
    int sent = audio; play(1000, 100, 9); assert(audio == sent);
    g_daemon_config.dualsense_game_audio = 1; play(3000, 100, 9); assert(bt_driver_audio_active() && marker);
    g_daemon_config.dualsense_speaker_volume = 0; play(20, 100, 9); assert(!bt_driver_audio_active() && !marker && !fast);

    // Busy link, as in the console logs: slower, never an error, capacity always restored
    reset(0x0900, 1); busy_us = 15000; play(3000, 100, 7); assert(bt_driver_audio_active() && audio > 150 && s_audio.busy && s_audio.dropped && !s_audio.errors);
    // Refused report: stops at once, without filling the log
    reset(0x0900, 1); play(300, 100, 7); error = 0x802F3708; play(4000, 100, 7); assert(!bt_driver_audio_active() && !fast && count("send failed") == 1);
    error = 0; play(3000, 100, 7); assert(bt_driver_audio_active());

    // The limit could not be put back: the sound stops, and it is tried again until it works, the controller leaves or OneFamily closes
    for (int how = 0; how < 3; how++) {
        reset(0x0900, 1); play(300, 100, 7); stuck = how ? 1000 : 4; packet(100, 7); for (int i = 0; i < 30; i++, now += 1000) dualsense_audio_poll(now);
        assert(!bt_driver_audio_active() && cap == 398 && s_raised_address == dev->address && count("send failed") == 1);
        for (int i = 0; i < 1000; i++, now += 4000) link_capacity_poll(now);
        if (how == 0) { assert(cap == 78 && !s_raised_address && count("report limit restored") == 1); continue; }
        assert(cap == 398 && stuck > 950 && s_raised_address);
        if (how == 1) { dev->connected = false; now += 200000; link_capacity_poll(now); assert(!s_raised_address && count("gone with the connection") == 1); }
        stuck = 0; if (how == 2) { link_capacity_poll(~0ULL >> 1); assert(cap == 78 && !s_raised_address); } // as in bt_driver_shutdown()
    }

    // The sound goes to the controller of the user who plays, and stops with that controller
    reset(0x0900, 1); BtDevice *two = &s_devices[1]; bt_device_init_entry(two); two->address = 0xABC;
    two->connected = two->extended_ready = two->initialized_output = true; two->vpad_slot = 1;
    play(300, 101, 7); assert(s_audio_address == 0xABC);
    play(300, 100, 9); assert(s_audio_address == 0xABC && last_opus[0] == 7);
    two->connected = false; now += 1000; dualsense_audio_poll(now); assert(!bt_driver_audio_active() && !s_audio_address);
    play(300, 100, 9); assert(s_audio_address == dev->address); bt_device_init_entry(two);

    // Modules missing on the console: one warning, no attempt at every frame
    reset(0x0900, 1); no_net = true; play(5000, 100, 7); assert(!bt_driver_audio_active() && count("libSceNet") == 1);
    reset(0x0900, 1); no_opus = true; play(9000, 100, 7); assert(!bt_driver_audio_active() && !fast && count("Opus") <= 3 + count("libSceOpus"));
    // OneFamily stops: file, socket and link are cleaned up
    reset(0x0900, 1); play(300, 100, 7); assert(bt_driver_audio_active()); dualsense_audio_shutdown();
    assert(!marker && !port_open && !fast && !encoder && !bt_driver_audio_active());
    assert(!there[0] && !there[1] && !there[2] && !there[3]);                         // no crash guard on 9.00

    // The later firmwares: found when they are asked for, wherever they are. The table of 12.50 has the same lock
    static const uint32_t firmwares[] = { 0x1001, 0x1100, 0x1200, 0x1250, 0x1352, 0x1402 };
    for (int i = 0; i < 6; i++) {
        dualsense_audio_shutdown(); build(0x10 * (uint32_t)i); no_files(); reset(firmwares[i], 1);
        if (verified_ctx_off(firmwares[i])) { K.ctx = 0x2612550; rel(K.lock + 7, K.ctx - 0x768); rel(K.unlock + 11, K.ctx - 0x768); s_derived_ctx_off = K.ctx; }
        if (firmwares[i] == 0x1250) s_discovered_lock = K.lock;
        dev->extended_ready = false; play(500, 100, -1); assert(!searches); dev->extended_ready = true;
        play(500, 100, 0); assert(searches == 1 && marker && !modes && !there[0] && app_state() == 1);
        play(2000, 100, 7); assert(bt_driver_audio_active() && fast && audio >= 195 && there[0] && !there[3]);
        play(31000, 100, 7); assert(!there[0] && !there[3] && app_state() == 1);       // the way back was not tried yet
        play(5200, 100, 0); assert(!fast && !bt_driver_audio_active() && there[0]);
        play(31000, 100, 0); assert(!there[0] && there[3] && app_state() == 5 && !strcmp(text_of[3], search_tag(firmwares[i])));
        play(500, 100, 7); assert(fast && !there[0]);                                  // from now on without it
        reset(firmwares[i], 1); if (firmwares[i] == 0x1250) s_discovered_lock = K.lock;
        play(500, 100, 7); assert(fast && !there[0] && app_state() == 5 && searches == 1);
    }

    // Any other byte in the parts that are compared, and a second place like them: nothing is used
    dualsense_audio_shutdown(); build(0x20); no_files();
    static const struct { int32_t from; uint16_t size; uint8_t base; } parts[] = { // base: 0 send, 1 lock, 2 unlock, 3 mode, 4 hci, 5 text
        { -0x15C, 9, 0 }, { -0x140, 10, 0 }, { -0x2B, 8, 0 }, { 0, 18, 0 }, { 19, 19, 0 }, { 0, 20, 1 }, { 0x20, 4, 1 }, { 0, 29, 2 }, { 0x20, 4, 2 },
        { 0, 17, 3 }, { 0x15, 12, 3 }, { 0x25, 12, 3 }, { 0x35, 10, 3 }, { 0x74, 27, 3 }, { 0xD7, 34, 3 }, { 0x105, 40, 3 }, { 0x144, 42, 3 }, { 0, 16, 4 }, { 0, 11, 5 } };
    int tried = 0;
    for (unsigned i = 0; i < sizeof parts / sizeof *parts; i++) for (int k = 0; k < parts[i].size; k++) {
        uint32_t where[] = { K.send, K.lock, K.unlock, K.mode, K.hci, K.text }, at = where[parts[i].base] + parts[i].from + k;
        struct AudioPlaces a = { .ctx_off = K.ctx, .lookup = K.lookup };
        image[at] ^= 0x01; assert(find_audio_places(image, &a) != 0 && a.detail && !a.hci_off); image[at] ^= 0x01; tried++;
    }
    struct AudioPlaces a = { .ctx_off = K.ctx, .lookup = K.lookup }; assert(tried > 330 && find_audio_places(image, &a) == 0 && !a.detail && !memcmp(image, original, sizeof image));
    memcpy(image + 0x600000, image + K.mode, 0x170); assert(find_audio_places(image, &a) && a.modes == 2); memset(image + 0x600000, 0xCC, 0x170);
    memcpy(image + 0x600000, image + K.send, 40); assert(find_audio_places(image, &a) && a.sends == 2); memset(image + 0x600000, 0xCC, 40);
    a.known_lock = K.lock + 0x10; assert(find_audio_places(image, &a) && a.detail == 5); a.known_lock = 0;
    a.ctx_off = 0; assert(find_audio_places(image, &a) && a.detail == 1); a.ctx_off = K.ctx; a.lookup = 0; assert(find_audio_places(image, &a) && a.detail == 1);

    // Not recognised: said once, and nothing else happens. The same when the context is not the verified one
    image[K.mode + 0x7B] ^= 1; reset(0x1100, 1); untouched(); assert(searches == 1 && count("not recognised") == 1 && app_state() == 2 && !there[0]); image[K.mode + 0x7B] ^= 1;
    reset(0x1100, 1); s_derived_ctx_off = 0; untouched(); assert(app_state() == 2);
    reset(0x1250, 1); assert(s_derived_ctx_off != verified_ctx_off(0x1250)); untouched(); assert(app_state() == 2);

    // The console stops while it plays: off until the next start, and after a second time in a row off with this version
    for (int time = 1; time <= 2; time++) {
        reset(0x1100, 1); play(1000, 100, 7); assert(fast && there[0]);
        s_audio.active = false; s_audio.marker_on = marker = false; s_audio_kernel.pending = false; encoder = s_audio.opus_created = false; fast = 0; s_audio_address = 0; // it stopped here
        reset(0x1100, 1); untouched(); assert(app_state() == 3 && !searches && !there[0] && there[1] == (time == 1) && there[2] == (time == 2) && count("console stopped") == 1);
    }
    reset(0x1100, 1); untouched(); assert(app_state() == 3 && !searches && count("twice") == 1);
    strcpy(text_of[2], "v0.0.1 1100\n"); reset(0x1100, 1); play(500, 100, 7); assert(fast);                 // another version tries again
    // OneFamily is closed while it plays: this is not a crash
    dualsense_audio_shutdown(); assert(!there[0] && !fast); reset(0x1100, 1); play(500, 100, 7); assert(fast);
    // No crash guard: the link is not changed
    no_files(); reset(0x1100, 1); readonly_disk = true; play(3000, 100, 7); assert(!modes && !audio && !there[0] && count("not writable") == 1 && app_state() == 4 && !marker);
    // ... but the way back is always made
    readonly_disk = false; reset(0x1100, 1); play(31500, 100, 7); assert(fast && !there[0]); readonly_disk = true; play(5200, 100, 0); assert(!fast && !there[0]); readonly_disk = false;
    puts("speaker_audio: OK");
    return 0;
}
