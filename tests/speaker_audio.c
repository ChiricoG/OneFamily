// Linux host test for the game audio on the DualSense speaker (Issue #154). The network, the Opus encoder and the
// Bluetooth link are simulated: it checks when OneFamily sends, what it sends and that everything is put back.
// It cannot tell how it sounds on a console.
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
int daemon_sys_open(const char *p, int flags, int mode) { if (!strcmp(p, OF_AUDIO_MARKER_FILE)) { assert(flags & 0x0200); marker = true; return 5; } return -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { return -1; }
void vpad_slot_close(int slot) {}
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_unlink(const char *p) { if (!strcmp(p, OF_AUDIO_MARKER_FILE)) marker = false; return 0; }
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

long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long), c = va_arg(v, long); va_end(v);
    if (n == 592) { ((int *)a)[0] = 1; *(int *)c = 1; return 0; } // one loaded module
    if (n == SYS_SYNC || n == SYS_FSYNC) return 0;
    if (n == SYS_KEXEC) {
        if (a == (long)dualsense_audio_mode_ring0) { struct AudioLinkModeRequest *r = (void *)b; assert(s_current_fw_bcd == 0x0900 && r->ctx_off == 0x2613DB0); fast = r->mode == 0; modes++; r->rc = 0; return 0; }
        assert(a == (long)controller_capacity);
        cap = ((struct CapacityRequest *)b)->target;
        return 0;
    }
    assert(n == SYS_IOCTL && b == 0x80206232L);
    struct { uint64_t address; uint8_t *d; uint64_t size, id; } *r = (void *)c;
    assert((cap == 398) == (r->size > 78));                       // large only while a large report is sent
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
static void reset(uint32_t fw, int option) {
    dualsense_audio_shutdown(); box_head = box_tail = 0;
    s_current_fw_bcd = fw; s_bt_fd = 3; g_daemon_config.dualsense_bt_mode = 1; g_daemon_config.dualsense_speaker_volume = 80; g_daemon_config.dualsense_game_audio = option; g_daemon_config.dualsense_vibration = 100; g_daemon_config.enable_rumble = 1;
    dev = &s_devices[0]; bt_device_init_entry(dev);
    dev->address = 0x112233445566; dev->connected = dev->extended_ready = dev->initialized_output = true; dev->vpad_slot = 0;
    s_discovered_lock = 0x5A3000; s_discovered_unlock = 0x5A3080;
    cap = 78; error = 0; busy_us = busy_until = 0; no_net = no_opus = false; audio = state = modes = sockets = 0; all_log[0] = 0;
    s_audio.start_retry_us = s_audio.net_retry_us = s_audio.marker_retry_us = 0; s_audio.net_failed = s_audio.opus_lib = false;
}
static void untouched(void) { play(2000, 100, 7); assert(!marker && !sockets && !modes && !audio && !state && !bt_driver_audio_active()); }

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    // Off, muted, or another firmware: no file for the plugin, no socket, nothing sent
    reset(0x0900, 0); untouched();
    reset(0x1250, 1); untouched();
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
    puts("speaker_audio: OK");
    return 0;
}
