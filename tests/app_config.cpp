// Linux host test for the files the Companion App writes: settings and Generic HID profiles.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../app/src/config_manager.cpp"
#define trim trim_hid
#include "../app/src/hid_profile.cpp"

std::string g_root;
bool g_fail_write = false;

static std::string get(const char* path) {
    std::string out; char buf[8192];
    int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd < 0) return "<none>";
    ssize_t n = sceKernelRead(fd, buf, sizeof buf); sceKernelClose(fd);
    return std::string(buf, n > 0 ? n : 0);
}
static void put(const char* path, const char* text) { assert(write_all(path, text, strlen(text), 0666)); }
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

int main() {
    char dir[] = "/tmp/onefamily-app-XXXXXX";
    assert(mkdtemp(dir)); g_root = dir;

    ConfigManager m;
    assert(m.load() && has(get(INI_FILE_PATH), "stick_deadzone = 15\n") && !has(get(INI_FILE_PATH), "[Advanced]"));

    // What the app does at every update: hand-made settings survive, also twice
    put(INI_FILE_PATH, "[General]\nmode = merge\nguide_action = touchpad # mine\nstick_deadzone = 8\ntrigger_threshold = 5\ndualsense_bt_mode = 0\n");
    for (int i = 0; i < 2; i++) { ConfigManager u; assert(u.load() && u.save()); }
    std::string ini = get(INI_FILE_PATH);
    assert(has(ini, "\nmode = merge\n") && has(ini, "\nguide_action = touchpad # mine\n") && has(ini, "\nstick_deadzone = 8\n"));
    assert(has(ini, "trigger_threshold = 5\n") && has(ini, "dualsense_bt_mode = 0\n") && ini.find("mode = merge") == ini.rfind("mode = merge"));
    assert(m.load()); m.getConfig().deadzone_index = 7; assert(m.save() && has(get(INI_FILE_PATH), "stick_deadzone = 32\n"));
    assert(get(INI_FILE_PATH) == get(INI_FILE_PATH_USER) && get("/data/onefamily/onefamily.ini.tmp") == "<none>");

    // Disk full: the old file stays complete
    ini = get(INI_FILE_PATH); g_fail_write = true; assert(!m.save()); g_fail_write = false;
    assert(get(INI_FILE_PATH) == ini);

    // Profile: remapping a button keeps axes, inversion and gain
    mkdir("/data/onefamily/controllers", 0777); mkdir("/user/data/onefamily/controllers", 0777);
    put("/data/onefamily/controllers/1234_5678.ini", "[Info]\nname = Pad\nvendor_id = 0x1234\n[Buttons]\nbutton1 = circle\nbutton11 = none\n[Axes]\nlx = z\nl2 = none\n"
        "[Invert]\ninvert_ly = 1\ninvert rx\n[Rumble]\nrumble = logitech\nrumble_gain = 150\n");
    HidProfile p; assert(p.load(0x1234, 0x5678, 16)); p.cycle_button(ACT_L3, 1);
    for (int i = 0; i < 2; i++) assert(p.save(0x1234, 0x5678, "Pad") && p.load(0x1234, 0x5678, 16));
    std::string h = get("/data/onefamily/controllers/1234_5678.ini");
    assert(has(h, "\nlx = z\n") && has(h, "\nl2 = none\n") && has(h, "\ninvert_ly = 1\n") && has(h, "\ninvert rx\n"));
    assert(has(h, "\nrumble_gain = 150\n") && has(h, "\nrumble = logitech\n") && has(h, "button1 = circle\n") && !has(h, "l2 = rx"));
    assert(has(h, "\nbutton11 = none\n"));    // a disabled button does not return to its default
    assert(h.find("name = ") == h.rfind("name = "));
    HidProfile q; q.load(0x1111, 0x2222, 16); assert(q.save(0x1111, 0x2222, "New"));   // no profile: default axes
    assert(has(get("/data/onefamily/controllers/1111_2222.ini"), "\nl2 = rx\n"));
    puts("app_config: OK");
    return system(("rm -r " + g_root).c_str());
}
