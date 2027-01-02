// Linux host test for the "is OneFamily running?" check of the Companion App: the real installer, the real check and
// the real main loop of the payload, on simulated consoles. See tests/README.md.
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "../app/src/installer.cpp"
#include "../app/src/health.cpp"

std::string g_root;
bool g_fail_write = false;
uint32_t g_host_sw_version = 0x09008031u;

// The console: a clock and an uptime, in microseconds
static uint64_t s_boot, s_uptime;
static bool s_clock_fails;
int sceKernelClockGettime(int id, void* out) {
    int64_t* t = (int64_t*)out;
    uint64_t us = id == 0 ? s_boot + s_uptime : s_uptime;
    assert(id == 0 || id == 4);
    if (s_clock_fails) return -1;
    t[0] = us / 1000000; t[1] = us % 1000000 * 1000;
    return 0;
}

// The payload: daemon/src/main.c without controllers, as a coroutine that runs until it sleeps
extern "C" {
int daemon_main(int, char**);
char g_daemon_config[4096];
static ucontext_t s_test, s_daemon;
static bool s_running;
static int s_reloads;
long daemon_syscall(long num, ...) {
    va_list ap; va_start(ap, num); int id = va_arg(ap, int); void* out = va_arg(ap, void*); va_end(ap);
    assert(num == 232); return sceKernelClockGettime(id, out);
}
int daemon_sys_open(const char* p, int f, int m) {
    return sceKernelOpen(p, (f & 3) | (f & 0x200 ? O_CREAT : 0) | (f & 0x400 ? O_TRUNC : 0), m);
}
int daemon_sys_read(int fd, void* b, size_t n) { return (int)read(fd, b, n); }
int daemon_sys_write(int fd, const void* b, size_t n) { return (int)write(fd, b, n); }
int daemon_sys_close(int fd) { return close(fd); }
int daemon_sys_unlink(const char* p) { return sceKernelUnlink(p); }
int daemon_sys_mkdir(const char* p, int m) { return mkdir(p, m); }
uint64_t daemon_sys_time_us() { return s_uptime; }
int daemon_sys_usleep(uint32_t) { swapcontext(&s_daemon, &s_test); return 0; }
void daemon_config_load(void*) { s_reloads++; }
bool daemon_config_check_reload(void*) { return false; }
void daemon_kernel_init() {} void daemon_log(int, const char*, ...) {} void daemon_log_init() {} void daemon_log_close() {}
void daemon_notify(const char*, ...) {}
int bt_driver_init() { return 0; } int bt_driver_poll_step() { return 0; } bool bt_driver_audio_active() { return false; } void bt_driver_refresh_settings() {} void bt_driver_shutdown() {}
int usb_driver_init() { return 0; } int usb_driver_poll_step() { return 0; } void usb_driver_shutdown() {}
void kbm_poll() {} void kbm_reload() {} void kbm_shutdown() {} bool kbm_in_use() { return false; }
bool usb_driver_has_high_polling() { return false; } bool usb_driver_reload_hid_profiles() { return false; }
void usb_driver_reload_remap() {}
static char s_vibes[256]; // what the motors get: "pad:large,small "
static void vibe(int pad, int large, int small) { sprintf(s_vibes + strlen(s_vibes), "%d:%d,%d ", pad, large, small); }
void usb_driver_send_rumble(uint8_t l, uint8_t s) { vibe(0, l, s); }
void usb_driver_send_rumble_slot(int slot, uint8_t l, uint8_t s) { vibe(slot + 1, l, s); }
void bt_driver_send_rumble_slot(int slot, uint8_t l, uint8_t s, const uint8_t*) { vibe(slot + 11, l, s); }
void ble_search_poll(uint64_t) {} void ble_search_shutdown() {}
void usb_pair_poll_step() {} void usb_pair_shutdown() {}
void app_link_poll_learn(uint64_t) {} void app_link_write_status() {}
void vpad_check_user_rebind(int) {} unsigned vpad_poll_logout(uint64_t) { return 0; } void bt_driver_user_left(int) {} void vpad_poll_rumble() {} void vpad_shutdown() {}
}
static void daemon_entry() { daemon_main(0, NULL); }
static void start_daemon() {
    static char stack[1 << 20];
    getcontext(&s_daemon);
    s_daemon.uc_stack.ss_sp = stack; s_daemon.uc_stack.ss_size = sizeof stack; s_daemon.uc_link = NULL;
    makecontext(&s_daemon, daemon_entry, 0);
    s_running = true;
    swapcontext(&s_test, &s_daemon);
}

static std::string get(const char* path) { std::string s; return read_text_file(path, s) ? s : "<none>"; }
static void put(const char* path, const std::string& text) { assert(write_all(path, text.data(), text.size(), 0666)); }
static bool there(const char* path) { return access(host_path(path).c_str(), F_OK) == 0; }

static const uint64_t SEC = 1000000;
static void pass(uint64_t sec) { s_uptime += sec * SEC; }
static void power_on(uint64_t off_sec, uint64_t uptime_sec) { s_boot += s_uptime + off_sec * SEC; s_uptime = uptime_sec * SEC; s_running = false; }
static bool s_old_daemon; // before v1.2.5-beta5: only knows onefamily.reload
static int s_frames;
static HealthReport check() {
    HealthCheck c; c.start();
    for (s_frames = 0; !c.step(); s_frames++) {
        assert(s_frames < 1000);
        s_uptime += 16667;
        if (s_running) swapcontext(&s_test, &s_daemon);
        if (s_old_daemon) delete_file("onefamily.reload");
    }
    assert(!there("/data/onefamily/onefamily.pong") && !there("/data/onefamily/onefamily.ping") && !there("/data/onefamily/onefamily.reload"));
    return c.report;
}
static void install() { InstallResult r = Installer::runInstallation(false); assert(r.payloadCopied && r.autobootConfigured); }
static void clean() { delete_file("onefamily.started"); delete_file("onefamily.installed"); s_running = s_old_daemon = false; }

int32_t sceSystemServiceParamGetInt(int32_t, int32_t*) { return -1; }

int main() {
    char dir[] = "/tmp/onefamily-health-XXXXXX";
    assert(mkdtemp(dir)); g_root = dir;
    mkdir("/app0", 0777); mkdir("/app0/assets", 0777); mkdir("/app0/assets/payload", 0777);
    put(BUNDLED_PAYLOAD_PATH, "payload");
    s_boot = 1798000000ULL * SEC; s_uptime = 600 * SEC;
    HealthReport r;

    // Installed, not restarted
    install(); pass(60);
    r = check(); assert(r.state == HEALTH_RESTART && r.autorunOn && s_frames < 200);
    // Restarted, but GoldHEN does not start it
    power_on(30, 120);
    r = check(); assert(r.state == HEALTH_NOT_STARTED && r.restartKnown);
    // The app is opened long after the restart: it cannot be sure, and says so
    pass(3600);
    r = check(); assert(r.state == HEALTH_NOT_STARTED && !r.restartKnown);
    assert(HealthCheck::payload_uptime() == -1);

    // Now GoldHEN starts it: the answer comes within half a second, and settings are not reloaded for it
    power_on(30, 60); start_daemon(); pass(60);
    int reloads = s_reloads;
    assert(HealthCheck::payload_uptime() == 60 && HealthCheck::clock() == (long long)((s_boot + s_uptime) / SEC));
    r = check(); assert(r.state == HEALTH_RUNNING && s_frames < 30 && s_reloads == reloads);
    for (int i = 0; i < 20; i++) { pass(1); assert(check().state == HEALTH_RUNNING); }
    // Vibration asked by the app: the first USB controller, or only the one of a virtual pad. Without the file it stops
    const char* VIBE = "/data/onefamily/onefamily.vibe";
    auto ticks = [] { for (int i = 0; i < 20; i++) { s_uptime += 16667; swapcontext(&s_test, &s_daemon); } };
    s_vibes[0] = 0; put(VIBE, "\x02"); ticks(); assert(!s_vibes[0]);
    put(VIBE, "\x02\x01"); ticks(); put(VIBE, "\x05\x05\x03"); ticks(); sceKernelUnlink(VIBE); ticks();
    assert(!strcmp(s_vibes, "0:2,1 0:0,0 3:5,5 13:5,5 3:0,0 13:0,0 0:0,0 "));
    // It stops
    s_running = false; pass(3600);
    r = check(); assert(r.state == HEALTH_STOPPED);
    // It started before the last restart, not after
    power_on(30, 40);
    r = check(); assert(r.state == HEALTH_NOT_STARTED && r.restartKnown);

    // Opened while the payload is starting: waits for it
    power_on(30, 50); start_daemon(); pass(1); s_running = false;
    { HealthCheck c; c.start(); int f = 0;
      for (; !c.step(); f++) { s_uptime += 16667; if (f == 300) s_running = true; if (s_running) swapcontext(&s_test, &s_daemon); }
      assert(c.report.state == HEALTH_RUNNING && f > 300 && f < 340); }

    // Update: the old version still runs. With beta5 or later it tells its version, before it only takes the reload
    { HealthCheck c; c.start(); s_running = false; put("/data/onefamily/onefamily.pong", "v1.0.0\n"); while (!c.step()) {}
      assert(c.report.state == HEALTH_OLD_RUNNING && c.report.runningVersion == "v1.0.0"); }
    clean(); s_old_daemon = true; install();
    r = check(); assert(r.state == HEALTH_OLD_RUNNING && r.runningVersion.empty());
    clean();

    // Rest Mode, if the uptime does not count it: never a wrong "restarted" or "not started by GoldHEN"
    install(); s_boot += 7200 * SEC; pass(10);
    r = check(); assert(r.state == HEALTH_NOT_STARTED && !r.restartKnown);
    // Empty clock battery: every start has the same wrong time
    clean(); uint64_t boot = s_boot; s_boot = 1356998400ULL * SEC; s_uptime = 60 * SEC; install(); start_daemon(); s_running = false; s_uptime = 300 * SEC;
    r = check(); assert(r.state == HEALTH_NOT_STARTED && !r.restartKnown);
    s_boot = boot;
    // No clock, no installation time (installed with an older version), damaged files
    clean(); install(); s_clock_fails = true; r = check(); assert(r.state == HEALTH_NOT_STARTED && !r.restartKnown); s_clock_fails = false;
    clean(); r = check(); assert(r.state == HEALTH_NOT_STARTED && !r.restartKnown);
    const char* damaged[] = { "", "v1", "v1 1 1", "\n", " \n", "v1 x y\n", "\xff\xff\xff\n" };
    for (const char* d : damaged) {
        put("/data/onefamily/onefamily.started", d); put("/data/onefamily/onefamily.installed", d);
        assert(check().state == HEALTH_NOT_STARTED);
    }
    // Disk full: no message at all
    g_fail_write = true; assert(check().state == HEALTH_RUNNING); g_fail_write = false;

    // payloads.ini
    struct { const char* text; bool on; } ini[] = {
        { "[AutoRun]\n/data/payloads/onefamily.bin = 1\n", true }, { "[AutoRun]\n/data/payloads/onefamily.bin=1", true },
        { "[AutoRun]\r\n/data/payloads/onefamily.bin = 0\r\n", false }, { "[AutoRun]\n; /data/payloads/onefamily.bin = 1\n", false },
        { "[AutoRun]\n/data/payloads/onefamily.bin = 0\n/data/payloads/onefamily.bin = 1\n", true }, { "[AutoRun]\n/data/payloads/onefamily.bin\n", true } };
    for (auto& i : ini) {
        put(PAYLOADS_INI_PATH, i.text); assert(Installer::isAutorunOn() == i.on && check().autorunOn == i.on);
        assert(get(PAYLOADS_INI_PATH) == i.text);
    }

    // Game audio plugin: off by default, and then plugins.ini is never touched
    #define P "/data/GoldHEN/plugins/onefamily_audio_tap.prx"
    const char *LIST = "/data/GoldHEN/plugins.ini", *PRX = P, *BUNDLED = BUNDLED_PLUGIN_DIR AUDIO_PLUGIN;
    auto set_audio = [](int on) { ConfigManager c; c.load(); c.getConfig().ds_game_audio = on; c.save(); };
    auto run = [] { return Installer::runInstallation(true); };
    put(BUNDLED, "plugin1"); put(LIST, "[default]\n/data/GoldHEN/plugins/other.prx\n");
    InstallResult a = run(); assert(!a.audioPluginWanted && a.isSuccess() && !there(PRX) && get(LIST) == "[default]\n/data/GoldHEN/plugins/other.prx\n");
    // Switched on: copied and listed once, the other lines stay
    assert(Installer::setAudioPluginEnabled(true) && get(PRX) == "plugin1" && get(LIST) == "[default]\n" P "\n/data/GoldHEN/plugins/other.prx\n");
    assert(Installer::setAudioPluginEnabled(true) && get(LIST) == "[default]\n" P "\n/data/GoldHEN/plugins/other.prx\n");
    // An update of the app replaces the plugin, and respects a line commented out by hand
    set_audio(1); put(BUNDLED, "plugin2"); put(LIST, "[default]\n;" P "\n");
    a = run(); assert(a.audioPluginWanted && a.audioPluginInstalled && get(PRX) == "plugin2" && get(LIST) == "[default]\n;" P "\n");
    assert(Installer::setAudioPluginEnabled(true) && get(LIST) == "[default]\n" P "\n");      // asked by the user
    // Switched off: only our line goes
    struct { const char *before, *off, *on; } lists[] = {
        { "[DEFAULT]\r\n" P "\r\n/x.prx\r\n", "[DEFAULT]\r\n/x.prx\r\n", "[DEFAULT]\r\n" P "\n/x.prx\r\n" },
        { "[CUSA00419]\n/x.prx\n" P, "[CUSA00419]\n/x.prx\n", "[CUSA00419]\n/x.prx\n[default]\n" P "\n" },
        { "; [default] is not here\n/x.prx", "; [default] is not here\n/x.prx", "; [default] is not here\n/x.prx\n[default]\n" P "\n" },
        { "[default]", "[default]", "[default]\n" P "\n" }, { "", "<none>", "[default]\n" P "\n" } };
    for (auto& l : lists) {
        put(LIST, l.before); put("/user/data/GoldHEN/plugins.ini", l.before);
        assert(Installer::setAudioPluginEnabled(false) && get(LIST) == l.off && !Installer::isAudioPluginOn());
        assert(Installer::setAudioPluginEnabled(true) && get(LIST) == l.on && Installer::isAudioPluginOn());
    }
    // Other firmware, or no plugin in the package
    g_host_sw_version = 0x08508001u; put(LIST, "[default]\n"); assert(!Installer::setAudioPluginEnabled(true) && get(LIST) == "[default]\n");
    a = run(); assert(!a.audioPluginWanted && get(LIST) == "[default]\n");
    g_host_sw_version = 0x11008001u; a = run(); assert(a.audioPluginWanted && a.audioPluginInstalled && Installer::setAudioPluginEnabled(true)); put(LIST, "[default]\n"); g_host_sw_version = 0x09008031u;
    sceKernelUnlink(BUNDLED); a = run(); assert(a.audioPluginWanted && !a.audioPluginInstalled && a.isSuccess());
    assert(!Installer::setAudioPluginEnabled(true) && get(LIST) == "[default]\n");

    // Plugin of the original DualShock 4: the same, on every firmware, next to the other one
    #define Q "/data/GoldHEN/plugins/onefamily_dualshock4.prx"
    auto set_ds4 = [](int on) { OfDs4Config c; load_ds4_config(c); c.enabled = on; assert(save_ds4_config(c)); };
    put(BUNDLED_PLUGIN_DIR DS4_PLUGIN, "ds4-1"); g_host_sw_version = 0x12508001u; set_audio(0); put(LIST, "[default]\n" P "\n/x.prx\n");
    assert(Installer::setDs4PluginEnabled(true) && get(Q) == "ds4-1" && get(LIST) == "[default]\n" Q "\n" P "\n/x.prx\n");
    a = run(); assert(!a.ds4PluginWanted && get(LIST) == "[default]\n/x.prx\n");                  // both are off in the settings
    set_ds4(1); put(BUNDLED_PLUGIN_DIR DS4_PLUGIN, "ds4-2"); a = run();
    assert(a.ds4PluginWanted && a.ds4PluginInstalled && a.isSuccess() && get(Q) == "ds4-2" && get(LIST) == "[default]\n" Q "\n/x.prx\n");
    put(LIST, "[default]\n;" Q "\n"); a = run(); assert(a.ds4PluginInstalled && !Installer::isDs4PluginOn() && get(LIST) == "[default]\n;" Q "\n");
    put(LIST, "[default]\n" Q "\n/x.prx\n"); assert(Installer::isDs4PluginOn() && Installer::setDs4PluginEnabled(false) && get(LIST) == "[default]\n/x.prx\n");
    sceKernelUnlink(BUNDLED_PLUGIN_DIR DS4_PLUGIN); assert(!Installer::setDs4PluginEnabled(true) && get(LIST) == "[default]\n/x.prx\n");
    struct { const char* text; bool on; } helper[] = { { "[default]\n/data/GoldHEN/plugins/gamepad_helper.prx\n", true }, { "[CUSA00419]\r\n  /user/data/gamepad_helper.prx", true },
        { "[default]\n; /data/GoldHEN/plugins/gamepad_helper.prx\n#gamepad_helper\n", false }, { "[default]\n" Q "\n", false }, { "", false } };
    for (auto& h : helper) { put(LIST, h.text); put("/user/data/GoldHEN/plugins.ini", h.text); assert(Installer::isGamepadHelperOn() == h.on); }
    puts("app_health: OK");
    return 0;
}
