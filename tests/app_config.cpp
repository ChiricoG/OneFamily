// Linux host test for the files the Companion App writes: settings and Generic HID profiles.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../app/src/config_manager.cpp"
#define trim trim_hid
#define private public
#include "../app/src/hid_profile.cpp"
#undef private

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

static int32_t s_console_language = -1;
int32_t sceSystemServiceParamGetInt(int32_t id, int32_t* value) {
    assert(id == 1);
    if (s_console_language < 0) return -1;
    *value = s_console_language;
    return 0;
}

static void test_languages() {
    static const struct { int32_t value; const char* code; } CONSOLE[] = {
        { 0, "en" }, { 1, "en" }, { 2, "fr" }, { 3, "es" }, { 4, "de" }, { 5, "it" }, { 7, "pt" }, { 10, "zh_Hant" }, { 11, "en" },
        { 17, "pt" }, { 18, "en" }, { 20, "es" }, { 22, "fr" }, { 99, "en" }, { -1, "en" }
    };
    for (const auto& c : CONSOLE) { s_console_language = c.value; I18n::use("auto"); assert(I18n::current() == c.code); }
    assert(tr(std::string("Settings")) == "Settings" && format("%d changes", 3) == "3 changes");
    s_console_language = 4; I18n::use("auto"); assert(tr(std::string("Settings")) == "Einstellungen");
    I18n::use("it");                                                // the choice wins over the console
    assert(tr(std::string("Settings")) == "Impostazioni" && tr(std::string("No such text")) == "No such text" && tr(std::string()).empty());
    assert(format("%d changes", 3) == "3 modifiche" && format("No such text %d", 3) == "No such text 3");
    assert(tr(std::string("The message \"OneFamily Daemon Active\" shows that it works.")) == "Il messaggio \"OneFamily Daemon Active\" indica che funziona.");
    assert(sentences("On", "Off") == "Attivo Spento");
    { EnglishTexts english; assert(tr(std::string("Settings")) == "Settings"); }
    assert(tr(std::string("Settings")) == "Impostazioni");
    I18n::use("zh_Hant"); assert(sentences("OneFamily was not installed.", "It works") == "OneFamily \u6C92\u6709\u5B89\u88DD\u3002\u904B\u4F5C\u6B63\u5E38");
    I18n::use("xx"); assert(I18n::current() == "en");               // unknown code
    for (size_t i = 0; i < I18n::LANGUAGES.size(); i++) {           // saved with its code, "auto" when the file has another one
        ConfigManager m; m.getConfig().language = i; assert(m.save());
        assert(has(get("/data/onefamily/onefamily.ini"), (std::string("\nlanguage = ") + I18n::LANGUAGES[i].code + "\n").c_str()));
        ConfigManager n; assert(n.load() && n.getConfig().language == (int)i);
    }
    I18n::use("en");
}

int main() {
    char dir[] = "/tmp/onefamily-app-XXXXXX";
    assert(mkdtemp(dir)); g_root = dir;

    ConfigManager m;
    assert(m.load() && has(get(INI_FILE_PATH), "stick_deadzone = 15\n") && !has(get(INI_FILE_PATH), "[Advanced]"));

    // What the app does at every update: hand-made settings survive, also twice
    put(INI_FILE_PATH, "[General]\nmode = merge\nguide_action = touchpad # mine\nstick_deadzone = 8\ntrigger_threshold = 5\ndualsense_bt_mode = 0\ndualsense_vibration = 60\n");
    for (int i = 0; i < 2; i++) { ConfigManager u; assert(u.load() && u.save()); }
    std::string ini = get(INI_FILE_PATH);
    assert(has(ini, "\nmode = merge\n") && has(ini, "\nguide_action = touchpad # mine\n") && has(ini, "\nstick_deadzone = 8\n"));
    assert(has(ini, "trigger_threshold = 5\n") && has(ini, "dualsense_bt_mode = 0\n") && has(ini, "dualsense_vibration = 60\n") && ini.find("mode = merge") == ini.rfind("mode = merge"));
    assert(m.load()); m.getConfig().deadzone_index = 7; assert(m.save() && has(get(INI_FILE_PATH), "stick_deadzone = 32\n"));
    assert(get(INI_FILE_PATH) == get(INI_FILE_PATH_USER) && get("/data/onefamily/onefamily.ini.tmp") == "<none>");

    // Disk full: the old file stays complete
    ini = get(INI_FILE_PATH); g_fail_write = true; assert(!m.save()); g_fail_write = false;
    assert(get(INI_FILE_PATH) == ini);

    // The list of controllers that the payload writes. A half-written file, or the one of an old payload, changes nothing
    mkdir("/data/onefamily/controllers", 0777); mkdir("/user/data/onefamily/controllers", 0777);
    const char* STATUS = "/data/onefamily/onefamily.status";
    std::string list = "format = 2\nfw_bcd = 0x0900\nextended_state = 1\ndualsense_edge = 3\nguide_action = 2\nback_action = 0\nswap_triggers = 0\nswitch_positional = 1\n"
        "[pad]\nslot = 2\nplayer = 3\nuser = Anna = B\ntype = generic_hid\nname = Pad\nvid = 0x1234\npid = 0xABCD\nbluetooth = 0\nbattery = -1\nsilent = 0\n"
        "vibration = 1\nnbuttons = 12\nbuiltin = 0\naxis_l2 = 1\naxis_r2 = 0\ndefaults = square,cross,circle,triangle,l1,r1,none,r2,create,options,l3,r3\n"
        "[pad]\nslot = 0\nplayer = 0\nuser = \ntype = dualsense\nname = DualSense\nvid = 0x054C\npid = 0x0CE6\nbluetooth = 1\nbattery = 70\ncharging = 1\nextended = 1\nsilent = 1\n";
    HidStatus st;
    put(STATUS, list.c_str()); assert(!HidStatus::read(st) && st.pads.empty());
    put(STATUS, "connected=1\ntype=generic_hid\nvid=0810\nend = 1\n"); assert(!HidStatus::read(st));
    put(STATUS, (list + "end = 1\n").c_str()); assert(HidStatus::read(st) && st.pads.size() == 2 && st.fw_bcd == 0x900 && st.extended_state == 1 && st.edge_state == 3);
    PadStatus pad = st.pads[0];
    assert(pad.slot == 2 && pad.player == 3 && pad.user == "Anna = B" && pad.vid == 0x1234 && pad.pid == 0xABCD && pad.battery == -1 && pad.nbuttons == 12);
    assert(st.pads[1].silent == 1 && st.pads[1].battery == 70 && st.pads[1].charging && st.first_dualsense() == &st.pads[1]);

    // Generic controller: a new profile, then one with axes, inversion and gain that must stay
    const char* INI = "/data/onefamily/controllers/1234_ABCD.ini";
    ButtonProfile p; p.load(pad, st);
    assert(p.value(ACT_CROSS) == "Button 2" && p.value(ACT_L2) == "Trigger" && p.value(ACT_PS) == "None" && !p.edited());
    p.assign(ACT_CROSS, 1);                                         // swap: the old button goes to Square
    assert(p.value(ACT_CROSS) == "Button 1" && p.value(ACT_SQUARE) == "Button 2" && p.edited());
    assert(p.save() && !p.edited() && get("/data/onefamily/onefamily.reload") != "<none>");
    std::string h = get(INI);
    assert(has(h, "vendor_id = 0x1234\nproduct_id = 0xABCD\n") && has(h, "\nbutton1 = cross\nbutton2 = square\n") && !has(h, "l2 = "));
    assert(h == get("/user/data/onefamily/controllers/1234_ABCD.ini"));
    p.restore(); assert(get(INI) == "<none>" && get("/user/data/onefamily/controllers/1234_ABCD.ini") == "<none>");

    const char* MINE = "[Info]\nname = Pad\nvendor_id = 0x1234\n[Buttons]\nbutton1 = circle # mine\nbutton11 = none\nbutton20 = ps\nbutton5 = up\n[Axes]\nlx = z\nl2 = none\n"
        "[Invert]\ninvert_ly = 1\ninvert rx\n[Rumble]\nrumble = logitech\nrumble_gain = 150\n";
    put(INI, MINE); p.load(pad, st);
    assert(p.value(ACT_CIRCLE) == "Button 1, 3" && p.value(ACT_L3) == "None" && p.value(ACT_L1) == "None");
    p.assign(ACT_L3, 11);
    for (int i = 0; i < 2; i++) { assert(p.save()); p.load(pad, st); }
    h = get(INI);
    assert(has(h, "\nlx = z\n") && has(h, "\nl2 = none\n") && has(h, "\ninvert_ly = 1\n") && has(h, "\ninvert rx\n") && has(h, "\nbutton20 = ps\n"));
    assert(has(h, "\nrumble_gain = 150\n") && has(h, "\nrumble = logitech\n") && has(h, "\nbutton1 = circle\n") && has(h, "\nbutton5 = up\n"));
    assert(has(h, "\nbutton11 = l3\n") && h.find("button11") == h.rfind("button11") && h.find("name = ") == h.rfind("name = "));

    // Sticks: what the user wrote by hand is what the app writes, and the page shows it
    assert(p.stick_count() == 0);                                   // an older payload does not say which axes there are
    PadStatus sp = pad; sp.axes = "x,y,z,rx,ry,rz"; sp.roles = "x,y,z,rz,rx,ry";
    p.load(sp, st); assert(p.stick_count() == 2 && p.axis[0] == 3 && p.stick_changed(0) && p.stick_changed(1));
    put(INI, "# mine\n[Axes]\nrx = rz\nry = z\n[Invert]\ninvert_ry = 1\n"); p.load(sp, st);
    assert(p.axis[2] == 6 && p.axis[3] == -3 && p.stick_changed(1) && !p.stick_changed(0) && !p.edited());
    p.set_stick(1, 3, 6); assert(!p.edited());                      // the same movements: nothing to save
    p.assign(ACT_L3, 0); assert(p.save()); h = get(INI);
    assert(has(h, "# mine\n[Axes]\nrx = rz\nry = z\n[Invert]\ninvert_ry = 1\n") && h.find("rx = ") == h.rfind("rx = "));
    p.set_stick(1, -6, 3); assert(!p.stick_changed(1) && p.edited() && p.save()); h = get(INI);          // back to normal by hand
    assert(has(h, "\nrx = z\nry = rz\n") && has(h, "\ninvert_ry = 0\n") && !has(h, "invert_rx"));
    p.load(sp, st); p.reset_defaults(); assert(p.save() && p.changes() == 0);
    sceKernelUnlink(INI); sceKernelUnlink("/user/data/onefamily/controllers/1234_ABCD.ini"); p.load(sp, st); const int plain = p.changes();
    p.set_stick(1, 3, 6); assert(p.save()); h = get(INI);           // no file: the lines of the README
    assert(has(h, "\n[Axes]\nrx = rz\nry = z\n") && has(h, "\n[Invert]\ninvert_ry = 1\n") && !has(h, "lx = ") && !has(h, "l2 = "));
    p.restore(); p.load(sp, st); assert(get(INI) == "<none>" && p.changes() == plain);
    p.set_stick(1, -5, 4); assert(p.axis[2] == 4 && p.axis[3] == 5 && p.axis[4] == 3 && p.axis[5] == 6);  // triggers and stick exchanged
    p.undo(); assert(!p.edited() && p.axis[4] == 4);
    p.set_stick(0, -6, 3); assert(p.axis[0] == 3 && p.axis[1] == 6 && p.axis[2] == 1 && p.axis[3] == 2);  // the two sticks exchanged
    assert(p.changes() == plain + 2 && p.save() && has(get(INI), "\nlx = z\nly = rz\nrx = x\nry = y\n") && !has(get(INI), "[Invert]"));
    // An axis that is not there is ignored, as in the payload. Older inversion, comments, capital letters, a line twice
    put(INI, "lx = X ; same\nLY = slider\nrx = z\nry = RY\ninvert ly\ninvert_ry = yes # up\nl2 = none\nry = z\n"); p.load(sp, st);
    assert(p.axis[0] == 1 && p.axis[1] == -2 && p.axis[2] == 3 && p.axis[3] == -3 && p.axis[4] == 0);
    p.set_stick(0, -2, 1); p.set_stick(1, -6, 3); assert(p.save()); h = get(INI);
    assert(has(h, "lx = X ; same\nly = y\nrx = z\nry = rz\ninvert_ly = 0\ninvert_ry = 0\nl2 = none\n") && !has(h, "ry = z") && !has(h, "invert ly"));
    p.load(sp, st); assert(p.axis[2] == 3 && p.axis[3] == 6 && p.axis[1] == 2 && !p.stick_changed(0) && !p.stick_changed(1));
    // No Rz: the shipped lines have no effect in the payload. When the stick is changed, they must not come alive
    PadStatus five = sp; five.axes = "x,y,z,rx,ry"; five.roles = "x,y,rx,ry,z,none";
    put(INI, "lx = x\nly = y\nrx = z\nry = rz\nl2 = rx\nr2 = ry\ninvert_ry = 0\n"); p.load(five, st);
    assert(p.axis[2] == 4 && p.axis[3] == 5 && p.axis[4] == 3 && p.axis[5] == 0 && !p.stick_changed(1));
    p.set_stick(1, 4, 5); assert(p.save()); h = get(INI);
    assert(has(h, "rx = ry\nry = rx\nl2 = z\nr2 = none\ninvert_ry = 1\n")); p.load(five, st); assert(p.axis[2] == 5 && p.axis[3] == -4 && p.axis[4] == 3 && p.axis[5] == 0);
    h = get(INI);
    sp.axes = "x,y"; sp.roles = "x,y,none,none,none,none"; p.load(sp, st); assert(p.stick_count() == 1);
    put(INI, h.c_str()); ask_for_axis(7, 2, 3); assert(get("/data/onefamily/onefamily.learn") == "7 2 axis 3\n");
    put(INI, MINE); p.load(pad, st); p.assign(ACT_L3, 11); assert(p.save());

    // Trying buttons with the arrows: only the final choice counts
    p.load(pad, st); uint32_t before[ButtonProfile::MAX_SOURCES]; memcpy(before, p.target, sizeof before);
    for (int i = 0; i < 5; i++) p.cycle(ACT_R1, 1);
    for (int i = 0; i < 5; i++) p.cycle(ACT_R1, -1);
    assert(!p.edited() && !memcmp(before, p.target, sizeof before));
    p.cycle(ACT_TOUCHPAD, -1); assert(p.value(ACT_TOUCHPAD) == "Button 12" && p.value(ACT_R3) == "None");
    p.cycle(ACT_TOUCHPAD, -1); assert(p.value(ACT_TOUCHPAD) == "Button 11" && p.value(ACT_R3) == "Button 12");
    p.undo(); assert(!p.edited()); p.assign(ACT_CROSS, 0); assert(p.value(ACT_CROSS) == "None" && p.is_changed(ACT_CROSS));
    p.assign(ACT_CROSS, 13); assert(p.value(ACT_CROSS) == "None");  // the controller has 12 buttons

    // Bumpers and triggers swapped in the settings: shown as they act, saved as the payload wants them
    HidStatus swapped = st; swapped.swap_triggers = true;
    put(INI, "button5 = l1\n"); p.load(pad, swapped);
    assert(p.value(ACT_L2) == "Button 5" && p.value(ACT_L1) == "Trigger" && p.value(ACT_R1) == "Button 8");
    p.assign(ACT_R3, 7); assert(p.save() && has(get(INI), "button5 = l1\n") && has(get(INI), "\nbutton8 = r2\n"));

    // default.ini is a template: its name and IDs must not go into the new file
    sceKernelUnlink(INI); sceKernelUnlink("/user/data/onefamily/controllers/1234_ABCD.ini");
    put("/data/onefamily/controllers/default.ini", "# Default\n[Info]\nname = Default\n[Buttons]\nbutton1 = ps\n[Axes]\nl2 = rx\n");
    p.load(pad, st); assert(p.value(ACT_PS) == "Button 1");
    p.assign(ACT_L3, 11); assert(p.save()); h = get(INI);
    assert(has(h, "name = Pad\n") && !has(h, "name = Default") && has(h, "button1 = ps\n") && has(h, "l2 = rx\n"));
    pad.builtin = true; sceKernelUnlink(INI); sceKernelUnlink("/user/data/onefamily/controllers/1234_ABCD.ini");
    p.load(pad, st); assert(p.value(ACT_PS) == "None");             // the payload does not use default.ini either

    // The others: only the differences, first in the file, D-pad rules and comments stay
    PadStatus xbox; xbox.slot = 1; xbox.type = "xboxone"; xbox.name = "Xbox"; xbox.vid = 0x045E; xbox.pid = 0x0B12;
    const char* XINI = "/data/onefamily/controllers/045E_0B12.ini";
    p.load(xbox, st);
    assert(p.value(ACT_CROSS) == "A" && p.value(ACT_SHARE) == "View" && p.value(ACT_TOUCHPAD) == "None" && p.changes() == 0);
    p.assign(ACT_TOUCHPAD, bit_source(ORBIS_PAD_BUTTON_L3));
    assert(p.value(ACT_TOUCHPAD) == "LS" && p.value(ACT_L3) == "None" && p.changes() == 2 && p.save());
    assert(has(get(XINI), "\nl3 = touchpad\n") && !has(get(XINI), "cross"));
    p.load(xbox, st); assert(p.value(ACT_TOUCHPAD) == "LS" && p.changes() == 2);
    p.reset_defaults(); assert(p.save() && get(XINI) == "<none>"); p.restore(); assert(has(get(XINI), "l3 = touchpad"));
    put(XINI, "# mine\nremap_ls = dpad_up\nup = l1\nA = b\na = x\nview = none\n"); p.load(xbox, st);
    assert(p.value(ACT_CROSS) == "None" && p.value(ACT_CIRCLE) == "B, A" && p.value(ACT_SQUARE) == "A, X" && p.value(ACT_SHARE) == "None" && p.value(ACT_L3) == "None");
    p.assign(ACT_SHARE, bit_source(ORBIS_PAD_BUTTON_R3)); assert(p.save()); h = get(XINI);
    assert(has(h, "\n# mine\n") && has(h, "\nup = l1\n") && has(h, "\nl3 = up\n") && has(h, "\ncross = circle\n") && has(h, "\ncross = square\n") && has(h, "\nr3 = create\n") && has(h, "\ncreate = none\n"));
    assert(h.find("r3 = create") < h.find("# mine") && !has(h, "remap_ls"));
    for (int i = 0; i < 2; i++) { p.load(xbox, st); assert(p.save()); } assert(get(XINI) == h);

    // Names follow the settings
    HidStatus other = st; other.guide_action = 1; other.back_touchpad = other.swap_triggers = true; other.switch_positional = false;
    PadStatus sw = xbox; sw.type = "switch_pro"; sw.pid = 1; p.load(sw, other);
    assert(p.value(ACT_CROSS) == "A" && p.value(ACT_SQUARE) == "X" && p.value(ACT_L1) == "ZL" && p.value(ACT_TOUCHPAD) == "Minus / Capture" && p.value(ACT_SHARE) == "Home" && p.value(ACT_PS) == "None");
    for (const char* type : { "switch", "switch_pro" }) { // Capture is a button like the others: it can be moved
        sw.type = type; p.load(sw, st); assert(p.value(ACT_TOUCHPAD) == "Capture");
        p.assign(ACT_L3, bit_source(ORBIS_PAD_BUTTON_TOUCH_PAD)); assert(p.value(ACT_L3) == "Capture" && p.value(ACT_TOUCHPAD) == "Left stick" && p.changes() == 2);
    }
    other.guide_action = 0; p.load(sw, other); assert(p.value(ACT_TOUCHPAD) == "Minus / Home +");
    // One Joy-Con sideways has the names of its own buttons, and the letters setting does not turn them. A pair is like a Switch Pro
    sw.type = "joycon_left"; p.load(sw, st); assert(p.value(ACT_CROSS) == "Left" && p.value(ACT_TRIANGLE) == "Right" && p.value(ACT_L1) == "SL" && p.value(ACT_R2) == "ZL" && p.value(ACT_OPTIONS) == "Minus" && p.value(ACT_PS) == "Capture" && p.value(ACT_SHARE) == "None" && p.value(ACT_R3) == "None");
    HidStatus letters = st; letters.switch_positional = false;
    sw.type = "joycon_right"; p.load(sw, letters); assert(p.value(ACT_CROSS) == "A" && p.value(ACT_CIRCLE) == "X" && p.value(ACT_SQUARE) == "B" && p.value(ACT_TRIANGLE) == "Y" && p.value(ACT_L2) == "R" && p.value(ACT_PS) == "Home");
    sw.type = "joycon_pair"; p.load(sw, letters); assert(p.value(ACT_CROSS) == "A" && p.value(ACT_TOUCHPAD) == "Capture"); sw.type = "switch_pro";
    p.load(xbox, st); assert(p.value(ACT_TOUCHPAD) != "Capture");

    // Safe mode, the model is not known: the payload uses the file of the DualSense Edge when the first one has no rules
    put("/data/onefamily/controllers/054C_0DF2.ini", "mute = x\nl3 = ps\n");
    p.load(st.pads[1], st); assert(p.value(ACT_PS) == "PS" && !p.extra_count());
    st.pads[1].model_unknown = true;
    p.load(st.pads[1], st); assert(p.value(ACT_PS) == "L3, PS");
    p.assign(ACT_R3, 0); assert(p.save() && has(get("/data/onefamily/controllers/054C_0DF2.ini"), "r3 = none\n") && get("/data/onefamily/controllers/054C_0CE6.ini") == "<none>");

    // Extra buttons: they do something in addition to the others, and nothing by themselves
    const char *SINI = "/data/onefamily/controllers/054C_0CE6.ini", *EINI = "/data/onefamily/controllers/054C_0DF2.ini";
    put(STATUS, (list + "extras = mute\nmodel_unknown = 1\nend = 1\n").c_str()); assert(HidStatus::read(st) && st.pads[1].extras == "mute" && st.pads[1].model_unknown && !st.pads[0].model_unknown && !st.mute_touchpad);
    put(STATUS, ("mute_touchpad = 1\n" + list + "end = 1\n").c_str());
    PadStatus edge = st.pads[1]; edge.pid = 0x0DF2; edge.model_unknown = false; edge.extras = "mute,back_left,back_right,fn_left,fn_right,new_one";
    put(SINI, "circle = r1\n"); sceKernelUnlink(EINI); sceKernelUnlink("/user/data/onefamily/controllers/054C_0DF2.ini");
    p.load(edge, st);                                               // no file of its own yet: the one of the DualSense
    assert(p.extra_count() == 5 && p.extra_name(0) == "Mute" && p.extra_name(1) == "Back left" && p.extra_name(4) == "Fn right" && p.extra_value(1) == "None");
    assert(p.value(ACT_R1) == "R1, Circle" && p.changes() == 2);
    p.assign(ACT_CROSS, 22);                                        // the number that the payload sends for "Back left"
    assert(p.value(ACT_CROSS) == "Cross +1" && p.extra_value(1) == "Cross" && p.extra_changed(1) && !p.is_changed(ACT_CROSS) && p.changes() == 3);
    p.cycle(ACT_CROSS, 1); assert(p.extra_value(1) == "Cross"); p.cycle(ACT_CROSS, -1); assert(p.value(ACT_CROSS) == "Cross +1");
    assert(p.copy_to_extra(2, bit_source(ORBIS_PAD_BUTTON_CIRCLE)) && p.extra_value(2) == "R1" && !p.copy_to_extra(2, 19) && !p.copy_to_extra(2, 9 + 20));
    p.cycle_extra(3, -1); assert(p.extra_value(3) == "PS"); p.cycle_extra(3, 1); assert(p.extra_value(3) == "None");
    while (p.extra_value(4) != "D-pad left") p.cycle_extra(4, 1);
    assert(p.save()); h = get(EINI);
    assert(has(h, "\nback_left = cross\n") && has(h, "\nback_right = r1\n") && has(h, "\nfn_right = left\n") && has(h, "\ncircle = r1\n") && !has(h, "mute") && !has(h, "fn_left"));
    assert(get(SINI) == "circle = r1\n");
    p.load(edge, st); assert(p.extra_value(4) == "D-pad left" && p.value(ACT_CROSS) == "Cross +1" && p.changes() == 5);
    p.reset_defaults(); assert(p.changes() == 0 && p.save() && !get(EINI).empty() && get(EINI) != "<none>");
    p.load(edge, st); assert(p.changes() == 0 && p.value(ACT_R1) == "R1"); // not the file of the DualSense again
    // Mute as the touchpad, the setting that was there before, is the default. None is a choice then
    HidStatus mute = st; mute.mute_touchpad = true; p.load(edge, mute);
    assert(p.extra_value(0) == "Touchpad" && p.value(ACT_TOUCHPAD) == "Touchpad +1" && p.changes() == 0);
    while (p.extra_value(0) != "None") p.cycle_extra(0, 1);
    assert(p.save() && has(get(EINI), "\nmute = none\n"));
    p.load(edge, mute); assert(p.extra_value(0) == "None" && p.changes() == 1);
    // A rule for a button that is not there now stays in the file
    PadStatus safe = edge; safe.extras = ""; put(EINI, "fn_left = l2\nl3 = r3\n"); p.load(safe, st); assert(p.extra_count() == 0);
    p.assign(ACT_SHARE, bit_source(ORBIS_PAD_BUTTON_L1)); assert(p.save() && has(get(EINI), "\nfn_left = l2\n") && has(get(EINI), "\nl1 = create\n"));
    PadStatus series = xbox; series.extras = "xbox_share"; put(XINI, ""); p.load(series, st);
    assert(p.extra_count() == 1 && p.extra_name(0) == "Share" && p.value(ACT_SHARE) == "View"); put(XINI, h.c_str());

    // Disk full: the old file stays, and the app is told
    h = get(XINI); p.load(xbox, st); p.assign(ACT_PS, 0); g_fail_write = true; assert(!p.save()); g_fail_write = false; assert(get(XINI) == h && p.edited());

    // Press the button you want
    int source = 0;
    put("/data/onefamily/onefamily.learned", "7 3\n"); ask_for_button(8, 2);
    assert(get("/data/onefamily/onefamily.learn") == "8 2\n" && !get_asked_button(8, source));
    put("/data/onefamily/onefamily.learned", "7 3\n"); assert(!get_asked_button(8, source));
    put("/data/onefamily/onefamily.learned", "8 1"); assert(!get_asked_button(8, source));
    put("/data/onefamily/onefamily.learned", "8 12\n"); assert(get_asked_button(8, source) && source == 12);
    test_languages();
    puts("app_config: OK");
    return system(("rm -r " + g_root).c_str());
}
