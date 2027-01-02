// Renders every screen of the Companion App to a PPM image on Linux, with the real UI code, and reports texts
// that overlap, are cut or leave the screen. See tests/README.md.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#define private public
#include "pkg_updater.h"
#include "diagnostics_page.cpp"
#include "connect_page.cpp"
#undef private
#include "i18n.h"
#include "ui.h"

std::string g_root;
bool g_fail_write = false;

// The updater without its network code
PkgUpdater::PkgUpdater() : m_state(UPDATER_IDLE), m_progress(), m_statusMessage("Offline (no internet connection)") {}
PkgUpdater::~PkgUpdater() {}
UpdaterState PkgUpdater::get_state() const { return m_state; }
UpdaterProgress PkgUpdater::get_progress() const { return m_progress; }
std::string PkgUpdater::get_latest_version() const { return m_latestVersion; }
std::string PkgUpdater::get_status_message() const { return m_statusMessage; }

void ControllersPage::close_page() {}

int32_t sceSystemServiceParamGetInt(int32_t, int32_t*) { return -1; }

// The console around the Diagnostics page
static long long s_uptime = -1;
void HealthCheck::start() {}
bool HealthCheck::step() { return true; }
long long HealthCheck::payload_uptime() { return s_uptime; }
long long HealthCheck::clock() { return -1; }
bool Installer::isAutorunOn() { return true; }
bool Installer::isAudioPluginOn() { return false; }
bool Installer::isDs4PluginOn() { return false; }
bool Installer::isGamepadHelperOn() { return false; }
uint32_t Installer::firmware() { return 0; }

// Text boxes of the current screen, recorded through -Wl,--wrap of Scene2D::DrawText
struct Box { std::string text; int x0, y0, x1, y1, size; };
static std::vector<Box> s_boxes;
extern "C" void __real__ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_(Scene2D*, char*, FT_Face, int, int, Color, Color);
extern "C" void __wrap__ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_(Scene2D* s, char* txt, FT_Face face, int x, int y, Color bg, Color fg) {
    int size = face->size->metrics.y_ppem;
    if (txt[0]) s_boxes.push_back(Box{ txt, x, y - size * 7 / 10, x + s->GetTextWidth(txt, face), y + size / 5, size });
    __real__ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_(s, txt, face, x, y, bg, fg);
}

// The cards of the current screen, recorded in the same way
struct Card { int x0, y0, x1, y1; };
static std::vector<Card> s_cards;
extern "C" void __real__ZN7Scene2D13DrawRectangleEiiii5Color(Scene2D*, int, int, int, int, Color);
extern "C" void __wrap__ZN7Scene2D13DrawRectangleEiiii5Color(Scene2D* s, int x, int y, int w, int h, Color color) {
    if (w > 200 && h > 100 && h < 900) s_cards.push_back(Card{ x, y, x + w, y + h });
    __real__ZN7Scene2D13DrawRectangleEiiii5Color(s, x, y, w, h, color);
}

static int s_problems = 0;
static std::string s_out;

static void finish(Scene2D* scene, const char* name) {
    // A dialog covers the page: only its own texts count, from the title on
    if (strncmp(name, "dialog_", 7) == 0) {
        size_t title = 0; // the big text in the middle
        while (title < s_boxes.size() && (s_boxes[title].size != 36 || s_boxes[title].y0 < 300)) title++;
        assert(title < s_boxes.size());
        s_boxes.erase(s_boxes.begin(), s_boxes.begin() + title);
        if (!s_cards.empty()) s_cards.erase(s_cards.begin(), s_cards.end() - 1);
    }
    for (size_t i = 0; i < s_boxes.size(); i++) {
        const Box& a = s_boxes[i];
        if (a.x0 < 48 || a.x1 > 1872 || a.y0 < 27 || a.y1 > 1053) { // 2.5 % TV overscan
            printf("%s: outside the safe area: \"%s\" (%d..%d, %d..%d)\n", name, a.text.c_str(), a.x0, a.x1, a.y0, a.y1);
            s_problems++;
        }
        if (a.text.size() > 3 && a.text.compare(a.text.size() - 3, 3, "...") == 0) {
            printf("%s: does not fit: \"%s\"\n", name, a.text.c_str());
            s_problems++;
        }
        // Diagnostics: the explanation ends above its line, the help above the end of the card
        if (strncmp(name, "diagnostics", 11) == 0 && a.x0 > 1300 && ((a.y0 < 404 && a.y1 > 400) || (a.y0 < 614 && a.y1 > 590))) {
            printf("%s: too many lines: \"%s\"\n", name, a.text.c_str());
            s_problems++;
        }
        for (const Card& c : s_cards) {
            if (a.x0 < c.x1 && c.x0 < a.x1 && a.y0 < c.y1 + 4 && c.y1 - 4 < a.y1) {
                printf("%s: leaves its card: \"%s\"\n", name, a.text.c_str());
                s_problems++;
            }
        }
        for (size_t j = i + 1; j < s_boxes.size(); j++) {
            const Box& b = s_boxes[j];
            if (a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 + 4 && b.y0 < a.y1 + 4) {
                printf("%s: overlap: \"%s\" / \"%s\"\n", name, a.text.c_str(), b.text.c_str());
                s_problems++;
            }
        }
    }
    s_boxes.clear();
    s_cards.clear();
    FILE* f = fopen((s_out + "/" + name + ".ppm").c_str(), "wb");
    assert(f);
    fprintf(f, "P6\n1920 1080\n255\n");
    const uint32_t* px = scene->GetActiveFrameBuffer();
    std::vector<uint8_t> rgb(1920 * 1080 * 3);
    for (int i = 0; i < 1920 * 1080; i++) {
        rgb[3 * i] = px[i] >> 16; rgb[3 * i + 1] = px[i] >> 8; rgb[3 * i + 2] = px[i];
    }
    fwrite(rgb.data(), 1, rgb.size(), f);
    fclose(f);
}

static HealthReport running() { HealthReport r; r.state = HEALTH_RUNNING; return r; }

int main(int argc, char** argv) {
    s_out = argc > 1 ? argv[1] : ".";
    if (argc > 2) I18n::use(argv[2]); // "it", "de"...
    assert(argc < 3 || I18n::current() == argv[2]);
    Scene2D* scene = new Scene2D(1920, 1080, 4);
    assert(scene->Init(0x2000000, 2));
    scene->SetActiveFrameBuffer(0);
    UI ui;
    assert(ui.init(scene));

    AppConfig cfg;
    OrbisPadData none = OrbisPadData();
    OrbisPadData pad = OrbisPadData();
    pad.connected = 1;
    pad.leftStick.x = 60; pad.leftStick.y = 200; pad.rightStick.x = 130; pad.rightStick.y = 127;
    pad.analogButtons.l2 = 180; pad.analogButtons.r2 = 12;
    pad.buttons = ORBIS_PAD_BUTTON_L2 | ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_L3;
    TesterState tester;
    tester.slotConnected[0] = tester.slotConnected[1] = true;
    PkgUpdater up;
    up.m_latestVersion = "v1.3.3-beta12";

    // Controllers: long names, four pads, a DualSense that sends nothing
    PadStatus twin;
    twin.slot = twin.player = 1; twin.user = "Player_Name_16ch"; twin.type = "generic_hid"; twin.vid = 0x0810; twin.pid = 0x0001;
    twin.name = "Twin USB Joystick (PS2 dual adapter)"; twin.vibration = true; twin.nbuttons = 16; twin.axes = "x,y,z,rz"; twin.roles = "x,y,z,rz,none,none";
    twin.defaults = "triangle,circle,cross,square,l2,r2,l1,r1,create,options,l3,r3,none,none,none,none";
    PadStatus ds;
    ds.slot = ds.player = 2; ds.user = "User 2"; ds.type = "dualsense"; ds.vid = 0x054C; ds.pid = 0x0CE6; ds.name = "DualSense";
    ds.bluetooth = ds.motion = ds.vibration = ds.extended = ds.charging = true; ds.battery = 70;
    PadStatus xbox;
    xbox.slot = xbox.player = 3; xbox.user = "Player_Name_16ch"; xbox.type = "xboxone"; xbox.vid = 0x045E; xbox.pid = 0x0B12;
    xbox.name = "Xbox Wireless Controller (Series X|S)"; xbox.vibration = true;
    PadStatus silent = ds;
    silent.slot = silent.player = 4; silent.battery = -1; silent.silent = 1; silent.vibration = false;
    ControllersView empty, view;
    DiagnosticsView diag;
    #define ADD(p, n) do { PadCard c; c.pad = p; c.changes = n; view.cards.push_back(c); view.status.pads.push_back(p); } while (0)
    #define SHOW(tab, card, toastFrames, data, toast, v, name) \
        do { ui.render(scene, cfg, tab, card, toastFrames, data, tester, toast, v, diag, &up); finish(scene, name); } while (0)
    ui.set_health(running());

    // Settings
    SHOW(TAB_SETTINGS, 0, 0, pad, NULL, empty, "settings_top");
    up.m_state = UPDATER_UPDATE_AVAILABLE;
    SHOW(TAB_SETTINGS, 5, 100, pad, NULL, empty, "settings_bottom_toast_update");
    up.m_state = UPDATER_IDLE;

    // Tester
    SHOW(TAB_TESTER, 0, 0, pad, NULL, empty, "tester");
    tester.calib.active = true; tester.calib.currentFrame = 120; tester.calib.maxNoise = 14;
    SHOW(TAB_TESTER, 0, 0, pad, NULL, empty, "tester_drift");
    tester.calib.active = false; tester.rumblePhase = 3;
    SHOW(TAB_TESTER, 0, 0, pad, NULL, empty, "tester_vibration");
    tester.rumblePhase = 0; tester.testMode = true; tester.leaveFrames = 40;
    up.m_state = UPDATER_UPDATE_AVAILABLE;
    SHOW(TAB_TESTER, 0, 0, pad, NULL, empty, "tester_testmode_update");
    up.m_state = UPDATER_IDLE;
    tester.testMode = false; tester.leaveFrames = 0; tester.calib.completed = true;
    SHOW(TAB_TESTER, 0, 100, pad, "Deadzone auto-calibrated & saved!", empty, "tester_calibrated_toast");
    tester.selectedSlot = 2;
    SHOW(TAB_TESTER, 0, 0, none, NULL, empty, "tester_disconnected");
    tester.testMode = true;
    SHOW(TAB_TESTER, 0, 0, none, NULL, empty, "tester_testmode_disconnected");
    tester.testMode = false;
    tester.selectedSlot = 0; tester.fromPage = true; SHOW(TAB_TESTER, 0, 0, pad, NULL, empty, "tester_from_controller"); SHOW(TAB_TESTER, 0, 0, none, NULL, empty, "tester_from_controller_gone"); tester.fromPage = false;

    // Controllers
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, empty, "controllers_empty");
    for (ControllersView::Line line : { ControllersView::CONNECT_LINE, ControllersView::KBM_LINE, ControllersView::DS4_LINE, ControllersView::HELP_LINE }) {
        ControllersView v; v.line = line; PadCard c; c.native = true; v.cards.push_back(c); v.ds4.enabled = line == ControllersView::DS4_LINE;
        SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, ("controllers_first" + std::to_string(line)).c_str());
    }
    HealthReport stopped; stopped.state = HEALTH_STOPPED; ui.set_health(stopped);
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, empty, "controllers_not_running");
    ui.set_health(running());
    ADD(twin, 3); ADD(ds, 0); ADD(xbox, 12); ADD(silent, 0);
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "controllers_generic");
    view.selected = 1; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "controllers_dualsense");
    view.selected = 2; SHOW(TAB_CONTROLLERS, 0, 100, pad, "OneFamily does not control this controller", view, "controllers_xbox_toast");
    view.selected = 3; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "controllers_silent");
    view.cards[3].pad.silent = 2; view.cards[3].pad.extended = false; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "controllers_silent_safe");
    view.cards[1].pad.extended = false; view.cards[1].pad.battery = 8; view.cards[1].pad.charging = false;
    view.cards[0].pad.slot = 0; view.cards[2].pad.wait_cross = true; view.cards[3].native = true; view.cards[3].pad = PadStatus();
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "controllers_native");
    view.selected = 1; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "controllers_waiting");

    // Buttons
    view.page = ControllersView::BUTTONS; view.pad = twin; view.row = 4;
    view.profile.load(twin, view.status);
    SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, view, "buttons_generic");
    {   // Sticks of a generic controller: the row, the two movements, the try and the result
        ControllersView v = view;
        v.row = ACT_COUNT + 1; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, v, "sticks");
        v.dialog = ControllersView::STICK; v.dialogFrames = 430; v.dialogTotal = 600; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, v, "dialog_stick_up");
        v.row = ACT_COUNT; v.dialogFrames = 40; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, v, "dialog_stick_left"); v.row++;
        v.stickStep = 1; v.dialogFrames = 500; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, v, "dialog_stick_right");
        const int before = v.profile.changes(); v.profile.set_stick(1, 3, -6); assert(v.profile.stick_changed(1) && !v.profile.stick_changed(0) && v.profile.changes() == before + 1);
        OrbisPadData live = none; live.leftStick.x = 0; live.rightStick.x = 70; live.rightStick.y = 60;
        v.dialog = ControllersView::KEEP_STICK; v.dialogFrames = 800; v.dialogTotal = 900; SHOW(TAB_CONTROLLERS, 0, 0, live, NULL, v, "dialog_stick_try");
        v.dialog = ControllersView::NO_DIALOG; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, v, "sticks_changed");
        PadStatus arcade = twin; arcade.axes = "x,y"; arcade.roles = "x,y,none,none,none,none"; v.profile.load(arcade, v.status); v.row = ACT_COUNT;
        assert(v.profile.stick_count() == 1); SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, v, "sticks_arcade");
    }
    view.testMode = true; tester.leaveFrames = 30; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "buttons_testmode"); view.testMode = false; tester.leaveFrames = 0;
    view.pad = xbox; view.profile.load(xbox, view.status); view.profile.assign(ACT_TOUCHPAD, 2);
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "buttons_xbox");
    {   // Buttons that a DualShock 4 does not have
        ControllersView v = view;
        PadStatus x = xbox; x.extras = "xbox_share"; v.pad = x; v.profile.load(x, v.status); v.row = ACT_COUNT;
        v.profile.copy_to_extra(0, 7); v.profile.cycle_extra(0, 8);
        SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, "extra_xbox");
        PadStatus e = ds; e.name = "DualSense Edge"; e.pid = 0x0DF2; e.extras = "mute,back_left,back_right,fn_left,fn_right"; v.pad = e; v.profile.load(e, v.status);
        v.profile.assign(ACT_CROSS, 22); v.profile.assign(ACT_TOUCHPAD, 23); v.profile.assign(ACT_TOUCHPAD, 24); v.profile.copy_to_extra(4, 2); v.row = ACT_COUNT + 1;
        SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, "extra_edge");
        v.testMode = true; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, "extra_edge_test"); v.testMode = false;
        for (int i = 0; i < 19; i++) { for (int n = 0; n < 5; n++) v.profile.cycle_extra(n, 1); v.row = i; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, ("extra_all" + std::to_string(i)).c_str()); }
        v.row = ACT_COUNT + 2; v.dialog = ControllersView::ASSIGN; v.dialogTotal = 300; v.dialogFrames = 240; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, "dialog_extra");
    }
    PadStatus sw = xbox; sw.type = "switch_pro"; sw.name = "Nintendo Switch Pro Controller";
    {
        ControllersView v; v.selected = 0;
        PadStatus s = sw, d = ds; s.name = "Switch Pro Controller"; s.vid = 0x057E; s.pid = 0x2009; s.bluetooth = s.motion = s.vibration = true; s.battery = 75; s.slot = s.player = 1; d.slot = d.player = 2;
        PadCard c; c.pad = s; v.cards.push_back(c); c.pad = d; v.cards.push_back(c);
        SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, "controllers_switch_bluetooth");
        // Joy-Con: together, sideways, and not chosen yet. Xbox One S
        PadStatus pair = s, one = s, wait = s, x = xbox; ControllersView j; HidStatus normal;
        pair.type = "joycon_pair"; pair.name = "Joy-Con (left + right)"; pair.pid = 0x200E; pair.slot = pair.player = 2; pair.user = "User 2";
        one.type = "joycon_left"; one.name = "Joy-Con (left), sideways"; one.pid = 0x2006; one.slot = one.player = 3; one.user = "User 3"; one.battery = 50;
        wait.type = "joycon_wait"; wait.name = "Joy-Con (right)"; wait.pid = 0x2006; wait.slot = wait.player = 0; wait.user = "";
        d.slot = d.player = 1;
        for (const PadStatus& p : { d, pair, one, wait }) { c.pad = p; j.cards.push_back(c); }
        for (j.selected = 1; j.selected < 4; j.selected++) SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, j, ("controllers_joycon" + std::to_string(j.selected)).c_str());
        x.name = "Xbox One S Controller"; x.vid = 0x045E; x.pid = 0x02E0; x.bluetooth = x.vibration = true; x.battery = 65; x.slot = x.player = 2; x.user = "User 2"; x.extras = "";
        ControllersView e; e.selected = 1; c.pad = d; e.cards.push_back(c); c.pad = x; e.cards.push_back(c);
        SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, e, "controllers_xbox_bluetooth");
        ControllersView b; b.page = ControllersView::BUTTONS;
        for (const char* type : { "joycon_left", "joycon_right", "joycon_pair" }) {
            one.type = type; one.name = !strcmp(type, "joycon_pair") ? "Joy-Con (left + right)" : !strcmp(type, "joycon_left") ? "Joy-Con (left), sideways" : "Joy-Con (right), sideways";
            b.pad = one; b.profile = ButtonProfile(); b.profile.load(one, normal); SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, b, (std::string("buttons_") + type).c_str());
        }
    }
    HidStatus crowded; crowded.guide_action = 0; crowded.back_touchpad = true;
    view.pad = sw; view.profile.load(sw, crowded); view.row = 11; // three buttons click the touchpad
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "buttons_switch_capture");
    crowded = HidStatus(); crowded.guide_action = 1; crowded.swap_triggers = true;
    view.pad = sw; view.profile.load(sw, crowded); view.profile.assign(ACT_TOUCHPAD, 2); view.row = 13;
    SHOW(TAB_CONTROLLERS, 0, 100, pad, "Save first: go back with Circle, then try the buttons", view, "buttons_switch_toast");
    view.dialog = ControllersView::ASSIGN; view.dialogTotal = 300; view.dialogFrames = 240; view.row = ACT_TOUCHPAD;
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "dialog_assign");
    view.dialog = ControllersView::KEEP; view.dialogFrames = 40;
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "dialog_keep");
    view.dialog = ControllersView::NO_DIALOG;

    // The original DualShock 4, which the PS4 reads without OneFamily
    ControllersView own; own.selected = 1;
    { PadCard c; c.pad = xbox; c.pad.slot = c.pad.player = 1; own.cards.push_back(c); c = PadCard(); c.native = true; own.cards.push_back(c); }
    Ds4User users[3] = { { 0, "All users" }, { 0x10000001, "Player_Name_16ch" }, { 0x10000002, "Player 2" } };
    own.ds4Users.assign(users, users + 3);
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "controllers_ds4_off");
    own.page = ControllersView::DUALSHOCK; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "ds4_off");
    own.dialog = ControllersView::TURN_ON; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "dialog_turn_on"); own.dialog = ControllersView::NO_DIALOG;
    own.ds4.enabled = 1; own.ds4.s[0].left = 12; own.ds4.s[0].vibration = 70; own.ds4.s[0].to[of_ds4_button("r2")] = 0; own.ds4Card = 2;
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "ds4_all_users");
    own.ds4User = 1; own.ds4Card = 1; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "ds4_user_same");
    of_ds4_add(&own.ds4, 0x10000001)->r2 = 20; of_ds4_own(&own.ds4, 0x10000001)->to[of_ds4_button("l3")] = 0; own.ds4Card = 2;
    SHOW(TAB_CONTROLLERS, 0, 100, pad, "On. Restart the game. Plugins must be on in the GoldHEN settings", own, "ds4_user_own_toast");
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "ds4_user_own");
    own.ds4Conflict = true; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "ds4_conflict");
    own.page = ControllersView::LIST; own.cards[1].changes = 1; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "controllers_ds4_on");
    own.page = ControllersView::BUTTONS; own.pad = PadStatus(); own.pad.type = "ds4"; own.pad.name = "DualShock 4"; own.row = ACT_R2;
    own.profile.load(own.ds4_settings()); SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "buttons_ds4");
    own.dialog = ControllersView::ASSIGN; own.dialogTotal = 300; own.dialogFrames = 240; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, own, "dialog_assign_ds4");

    // Mouse and keyboard
    {
    ControllersView m; { PadCard c; c.pad = xbox; c.pad.slot = c.pad.player = 1; m.cards.push_back(c); c = PadCard(); c.native = true; m.cards.push_back(c); }
    KbmStatus& s = m.status.kbm; s.keyboard = s.mouse = true; m.line = ControllersView::KBM_LINE;
    SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_list_off");
    m.page = ControllersView::KBM; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_off");
    m.dialog = ControllersView::TURN_ON; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "dialog_kbm_on"); m.dialog = ControllersView::NO_DIALOG;
    m.kbm.cfg.enabled = 1; s.slot = 3; s.player = 3; m.page = ControllersView::LIST; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_list_on");
    s.paused = true; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_list_paused"); s.paused = false;
    for (int i = 0; i < 3; i++) { s.slot = 0; s.ready = i == 0; s.failed = i == 1; m.page = ControllersView::LIST; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, ("kbm_list_wait" + std::to_string(i)).c_str());
        m.page = ControllersView::KBM; SHOW(TAB_CONTROLLERS, 0, 100, none, "Press a key: mouse and keyboard join as a player", m, ("kbm_wait" + std::to_string(i)).c_str()); } s.slot = 3; s.ready = true;
    m.page = ControllersView::KBM; m.kbm.card = 2; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_on");
    m.testMode = true; m.kbm.hits = 12; m.kbm.yaw = 33; m.kbm.pitch = -4; m.kbm.targetYaw = 46; m.kbm.targetPitch = 3; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_test");
    m.testMode = false; for (int i = 0; i < 6; i++) { m.kbm.card = i; s.paused = i == 1; s.driving = i == 2; s.mouse = i != 3; s.keyboard = i != 4; if (i == 5) { s.slot = 0; s.mouse = s.keyboard = false; }
        m.kbm.cfg.key[KBM_PAUSE] = m.kbm.cfg.key[KBM_DRIVE] = 0x64; m.kbm.cfg.speed = 20; m.kbm.cfg.aim = 100; m.kbm.cfg.deadzone = 40;
        SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, ("kbm_texts" + std::to_string(i)).c_str()); }
    m.kbm.cfg.enabled = 0; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_off_none");
    m.page = ControllersView::LIST; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "kbm_list_none");
    m.page = ControllersView::KEYS; m.kbm = KbmView(); m.kbm.cfg.enabled = 1; s.keyboard = s.mouse = true; s.slot = s.player = 3; m.kbm.row = KBM_SQUARE;
    SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "keys");
    m.testMode = true; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, m, "keys_test"); m.testMode = false;
    m.dialog = ControllersView::ASSIGN; m.dialogTotal = 480; m.dialogFrames = 400; m.kbm.row = KBM_DRIGHT; m.kbm.cfg.key[KBM_DRIGHT] = 0x64; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "dialog_kbm_assign"); m.dialog = ControllersView::NO_DIALOG;
    m.kbm.row = 24; for (int i = 0; i < KBM_ACTIONS; i++) m.kbm.cfg.key[i] = OF_KEYS[i + 16].key; SHOW(TAB_CONTROLLERS, 0, 100, none, "Next to Shift is Move forward, Walk slowly is now Next to Shift", m, "keys_long");
    for (int i = 0; i < KBM_ACTIONS; i++) m.kbm.cfg.key[i] = i < 12 ? OF_KEYS[i + 5].key : i < 15 ? 0 : 0x5B; m.kbm.cfg.key[13] = 0x35; m.kbm.cfg.key[21] = 0x64; m.kbm.cfg.key[20] = OF_MOUSE_FORWARD; SHOW(TAB_CONTROLLERS, 0, 0, none, NULL, m, "keys_long2");
    }

    // The page of a controller: every row with its explanation, for every kind and state
    {
        ControllersView v; const AppConfig keep = cfg;
        #define PAGE(p, where, name) do { v.pad = p; v.page = ControllersView::where; v.cards.clear(); v.status.pads.clear(); { PadCard c; c.pad = v.pad; c.changes = 2; v.cards.push_back(c); } v.status.pads.push_back(v.pad); \
            const int rows = (int)v.rows(cfg).size(); for (int r = 0; r < rows; r++) { (v.page == ControllersView::PAD ? v.padRow : v.subRow) = r; \
            SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, (std::string(name) + std::to_string(r)).c_str()); } v.padRow = v.subRow = 0; } while (0)
        PadStatus safe = ds; safe.extended = false; safe.charging = false; safe.battery = 15; safe.user = "Player_Name_16ch";
        cfg.ds_bt_mode = 1;
        PAGE(ds, PAD, "pad_dualsense");
        PadStatus edge = ds; edge.name = "DualSense Edge"; edge.pid = 0x0DF2; PAGE(edge, PAD, "pad_edge");
        cfg.ds_bt_mode = 0; PAGE(safe, PAD, "pad_dualsense_safe");
        v.padRow = 2; for (int i = 0; i <= 100; i += 25) { cfg.ds_vibration = i; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, ("pad_vibration" + std::to_string(i)).c_str()); }
        cfg.rumble_index = 1; SHOW(TAB_CONTROLLERS, 0, 100, pad, "First turn on Vibration in Settings", v, "pad_vibration_off"); cfg.rumble_index = 0; v.padRow = 0;
        cfg.ds_bt_mode = 1; v.pad = safe; v.status.fw_bcd = 0x1402;
        for (int state = 0; state <= 5; state++) { v.status.extended_state = state; v.pad.extended_refused = state == 5; if (state == 5) v.status.extended_state = 1; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, v, ("pad_dualsense_why" + std::to_string(state)).c_str()); }
        v.status = HidStatus();
        PadStatus quiet = safe; for (quiet.silent = 1; quiet.silent <= 2; quiet.silent++) PAGE(quiet, PAD, "pad_silent" + std::to_string(quiet.silent) + "_");
        PAGE(twin, PAD, "pad_generic");
        PadStatus s = xbox; s.bluetooth = true; s.battery = 60;
        for (cfg.back_button_index = 0; cfg.back_button_index < 2; cfg.back_button_index++) PAGE(s, PAD, "pad_xbox" + std::to_string(cfg.back_button_index) + "_");
        cfg.back_button_index = 0; s.type = "switch_pro"; s.name = "Switch Pro Controller"; s.vid = 0x057E; s.pid = 0x2009; s.motion = true;
        v.status.fw_bcd = 0x0900; for (cfg.more_bluetooth = 1; cfg.more_bluetooth <= 2; cfg.more_bluetooth++) PAGE(s, PAD, "pad_switch" + std::to_string(cfg.more_bluetooth) + "_");
        cfg.more_bluetooth = 0; s.type = "joycon_pair"; s.name = "Joy-Con (left + right)"; cfg.combo_modifier_index = 2; PAGE(s, PAD, "pad_joycon"); cfg.combo_modifier_index = 0;
        for (const char* type : { "ds3", "stadia", "wheel" }) { PadStatus o = twin; o.type = type; PAGE(o, PAD, std::string("pad_") + type); }
        // Lights, triggers and sound
        for (cfg.ds_lightbar_mode = 0; cfg.ds_lightbar_mode < 4; cfg.ds_lightbar_mode++) {
            cfg.ds_lightbar_color = cfg.ds_lightbar_mode + 2; cfg.ds_brightness = cfg.ds_player_leds = cfg.ds_lightbar_mode % 3;
            PAGE(cfg.ds_lightbar_mode == 2 ? safe : ds, LIGHTS, "lights" + std::to_string(cfg.ds_lightbar_mode) + "_");
        }
        cfg.ds_lightbar_mode = 0;
        for (cfg.ds_trigger_mode = 0; cfg.ds_trigger_mode < 5; cfg.ds_trigger_mode++) { cfg.ds_trigger_target = cfg.ds_trigger_mode % 3; PAGE(cfg.ds_trigger_mode == 2 ? safe : ds, TRIGGERS, "triggers" + std::to_string(cfg.ds_trigger_mode) + "_"); }
        for (int audio = 0; audio <= 5; audio++) { v.status.fw_bcd = 0x1100; v.status.audio_state = audio; cfg.ds_game_audio = audio & 1; cfg.ds_mute_action = audio & 1; cfg.ds_speaker_volume = audio * 20; PAGE(ds, SOUND, "sound" + std::to_string(audio) + "_"); }
        v.status.fw_bcd = 0x0850; PAGE(ds, SOUND, "sound_old");
        SHOW(TAB_CONTROLLERS, 0, 100, pad, "On. Restart the game. Plugins must be on in the GoldHEN settings", v, "sound_toast");
        SHOW(TAB_CONTROLLERS, 0, 100, pad, "Game Audio needs firmware 9.00 or later", v, "sound_toast_old");
        cfg = keep;
        #undef PAGE
    }

    // Info
    struct { UpdaterState st; const char* name; } states[] = {
        { UPDATER_IDLE, "info_offline" }, { UPDATER_CHECKING, "info_checking" }, { UPDATER_UP_TO_DATE, "info_uptodate" },
        { UPDATER_UPDATE_AVAILABLE, "info_update" }, { UPDATER_DOWNLOADING, "info_downloading" }, { UPDATER_DOWNLOAD_SUCCESS, "info_downloaded" } };
    up.m_progress.percent = 63; up.m_progress.bytesReceived = 5400000; up.m_progress.totalBytes = 8912896;
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        up.m_state = states[i].st;
        SHOW(TAB_INFO, 0, 0, pad, NULL, empty, states[i].name);
    }

    // OneFamily does not answer
    struct { HealthState st; bool restartKnown, autorunOn; const char* version; const char* name; } health[] = {
        { HEALTH_RESTART, true, true, "", "health_restart" }, { HEALTH_OLD_RUNNING, true, true, "v1.2.4", "health_old_running" },
        { HEALTH_NOT_STARTED, true, true, "", "health_not_started" }, { HEALTH_NOT_STARTED, false, false, "", "health_autorun_off" },
        { HEALTH_STOPPED, true, true, "", "health_stopped" } };
    HealthReport report;
    for (size_t i = 0; i < sizeof(health) / sizeof(health[0]); i++) {
        report.state = health[i].st; report.restartKnown = health[i].restartKnown; report.autorunOn = health[i].autorunOn;
        report.runningVersion = health[i].version;
        ui.render_health(scene, report);
        finish(scene, health[i].name);
    }
    ui.set_health(report); up.m_state = UPDATER_UPDATE_AVAILABLE;
    SHOW(TAB_INFO, 0, 0, pad, NULL, empty, "info_not_running_update");
    report.state = HEALTH_RESTART; ui.set_health(report); up.m_state = UPDATER_IDLE;
    SHOW(TAB_SETTINGS, 0, 0, pad, NULL, empty, "settings_restart_needed");
    ui.render_checking(scene, 60);
    finish(scene, "health_checking");
    ui.set_health(running());

    // First start and update
    InstallResult res;
    res.payloadCopied = res.configCreated = res.autobootConfigured = true;
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_install");
    res.isUpdate = true;
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_update");
    res.ds4PluginWanted = true; ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_ds4_error");
    res.ds4PluginInstalled = res.audioPluginWanted = res.audioPluginInstalled = true; ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_two_plugins");
    res.ds4PluginWanted = res.audioPluginWanted = false;
    res.autobootConfigured = false; res.detailMessage = "Failed to configure /data/GoldHEN/payloads.ini";
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_autorun_error");
    res.payloadCopied = res.configCreated = false; res.detailMessage = "Could not locate bundled onefamily.bin in /app0/assets/payload/";
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_payload_error");

    {
    // Diagnostics: every text the page can show, from the real checks, with and without the report. All have to fit.
    g_root = s_out + "/console";
    (void)!system(("rm -rf '" + g_root + "'; mkdir -p '" + g_root + "/data/onefamily'").c_str());
    #define DSHOW(name) do { ui.render(scene, cfg, TAB_DIAGNOSTICS, 0, 0, pad, tester, NULL, empty, page.view, &up); finish(scene, name); } while (0)
    DiagnosticsPage page;
    ControllersView pads;
    HealthReport hr = running();
    page.shownFrames = 100;
    page.firmware = 0x0900;
    pads.status.fw_bcd = 0x0900; pads.status.bluetooth_ready = pads.status.extended_state = pads.status.pairing_fix = 1;
    #define PADS(...) do { const PadStatus list[] = { __VA_ARGS__ }; pads.cards.clear(); pads.status.pads.clear(); \
        for (const PadStatus& p : list) { PadCard c; c.pad = p; pads.cards.push_back(c); pads.status.pads.push_back(p); } } while (0)
    auto log = [&](const std::string& text) {
        assert(write_all("/data/onefamily/onefamily.log", text.data(), text.size(), 0666));
        page.read_log(); page.show_lines(1 << 30);
    };
    std::string start = "[INFO] [0.000] === OneFamily Daemon " ONEFAMILY_VERSION_STRING " (Native) Starting ===\n[INFO] [0.412] resolve_version: rc=0, firmware=0x09008031\n";
    for (int i = 0; i < 40; i++) start += "[INFO] [" + std::to_string(14 + i) + ".220] USB 0x045E:0x0B12 IF 0 alt 0: class=FF/47/D0 endpoints=2\n";
    log(start);
    PADS(ds, xbox);
    page.build(pads, cfg, hr); DSHOW("diagnostics");

    PadStatus quiet = ds, first, safe = ds;
    quiet.silent = 1; quiet.battery = -1; first = quiet; first.silent = 2; safe.extended = false;
    page.firmware = 0x1100; pads.status.extended_state = 0; pads.status.pairing_fix = 0;
    page.ds4On = page.gamepadHelper = true;
    s_uptime = 215;
    log(start + "[WARN] [61.102] Xbox EP_IN error 0x802400FF \xE2\x80\x94 attempting ClearHalt recovery (count=1)\n[INFO] [61.300] Virtual DS4 Slot 2 (DualSense) registered with handle=0x2010500\n"
        "[ERROR] [80.000] Failed to load libSceUsbd.sprx\n[WARN] [94.455] DualSense BT (0xA0AB51C2D3E4): no input for 3 s (reports=2, last_ev=0x13, read_rc=0x0, ext=1)\n");
    PADS(quiet, xbox);
    page.build(pads, cfg, hr); page.view.row = 3; DSHOW("diagnostics_problems");
    page.view.log = true; DSHOW("diagnostics_log");
    page.view.problemsOnly = true; page.show_lines(0); DSHOW("diagnostics_log_problems");
    log(start); DSHOW("diagnostics_log_no_problems");
    page.view.problemsOnly = page.view.log = false;
    page.view.reportKb = 1024; page.view.reportPath = "/user/data/onefamily/report.txt"; page.view.row = 6; DSHOW("diagnostics_report");
    page.view.reportKb = 0;

    #define ALL_ROWS() do { page.build(pads, cfg, hr); for (page.view.row = 0; page.view.row < DiagnosticsView::CHECKS; page.view.row++) DSHOW("diagnostics_texts"); page.view.row = 0; } while (0)
    static const char* const MESSAGES[] = { "DualSense BT (0x1): no input for 3 s", "Pairing fix: the console stopped right after", "Pairing fix not started", "DualSense BT: no reports in Extended mode, Safe Mode", "Safe Mode, the kernel does not take 78-byte reports", "the code for 78-byte reports was not recognised", "the console stopped right after the first try",
        "EP_IN error", "interrupt transfer returned", "entered 15s cooldown", "0 buttons and 0 axes", "report descriptor", "recognized but", "detached during", "no virtual pad slot",
        "libSceUsbd", "Failed to initialize USB Driver", "DualSense Edge: OneFamily or the console stopped with it", "/dev/bt", "Bluetooth search: OneFamily or the console", "Bluetooth search: failed", "allowlist patch failed", "DualSense search: the five places were not found", "DualSense audio",
        "An unknown message that is much longer than the box of the page and has to be cut somewhere, because five lines are all the space there is" };
    for (const char* text : MESSAGES) {
        s_uptime = 59 * 60;
        log("[WARN] [0.100] " + std::string(text) + "\n");
        page.build(pads, cfg, hr); page.view.row = 6; DSHOW("diagnostics_texts");
    }
    const PadStatus states[] = { quiet, first, safe, ds };
    const HealthState healths[] = { HEALTH_RUNNING, HEALTH_OLD_RUNNING, HEALTH_RESTART, HEALTH_NOT_STARTED, HEALTH_STOPPED };
    for (int fix = 0; fix <= 5; fix++) {
        for (const PadStatus& p : states) { PADS(p, p, p, twin); pads.status.pairing_fix = fix; ALL_ROWS(); }
        pads.cards.clear(); pads.status.pads.clear(); pads.status.cable_pairing = fix - 1; ALL_ROWS();
        // The other choices of each check, a different one in each round
        hr.state = healths[fix % 5]; hr.runningVersion = "v1.4.0-beta12"; hr.restartKnown = false; ALL_ROWS();
        hr = running();
        PADS(safe); cfg.ds_bt_mode = fix != 1; pads.status.extended_state = fix == 2 ? 2 : 0; pads.cards[0].pad.extended_refused = pads.status.pads[0].extended_refused = fix == 3; ALL_ROWS();
        cfg.ds_bt_mode = 1; pads.status.extended_state = 0;
        page.autorunOn = fix & 1; page.ds4On = fix & 1; page.gamepadHelper = fix == 0; page.ds4Plugin = fix >= 3; page.audioPlugin = fix == 4; cfg.ds_game_audio = fix >= 2;
        page.firmware = pads.status.fw_bcd = fix == 0 ? 0 : fix == 1 ? 0x0505 : 0x0900;
        pads.status.bluetooth_ready = fix == 3 ? 0 : 1; pads.status.extended_state = fix == 4; ALL_ROWS();
        cfg.ds_game_audio = 0; page.firmware = pads.status.fw_bcd = 0x1402; pads.status.bluetooth_ready = 1; pads.status.extended_state = 0; page.autorunOn = true;
    }
    cfg.ds_game_audio = 1; page.audioPlugin = true; page.ds4On = page.gamepadHelper = false; page.firmware = pads.status.fw_bcd = 0x1100;
    for (int audio = -1; audio <= 5; audio++) { pads.status.audio_state = audio; page.build(pads, cfg, hr); page.view.row = 5; DSHOW(audio == 2 ? "diagnostics_audio" : "diagnostics_texts"); page.view.row = 0; }
    cfg.ds_game_audio = 0; pads.status.audio_state = -1;
    for (int search = 1; search <= 6; search++) { // firmwares without a table
        pads.status.bluetooth_ready = search == 1; pads.status.bluetooth_search = search;
        page.firmware = pads.status.fw_bcd = 0x1001; ALL_ROWS();
        for (int state = 1; state <= 4; state++) {
            page.firmware = pads.status.fw_bcd = 0x0505; pads.status.extended_state = state; ALL_ROWS();
            PADS(safe); ALL_ROWS(); pads.cards.clear(); pads.status.pads.clear();
        }
        pads.status.extended_state = 0; ALL_ROWS();
        if (search == 4) { page.view.row = 2; DSHOW("diagnostics_search"); page.view.row = 0; }
    }
    pads.status.bluetooth_ready = 1; pads.status.bluetooth_search = 0;
    cfg.more_bluetooth = 1; page.firmware = pads.status.fw_bcd = 0x0900; pads.status.extended_state = 1;
    for (int state = -1; state <= 19; state++) { // another brand by Bluetooth: Nintendo, Xbox One, Xbox Series, all of them
        cfg.more_bluetooth = state < 5 ? 1 : state < 10 ? 3 : state < 15 ? 4 : 5;
        pads.status.more_bluetooth = state < 5 ? state : state % 5;
        PADS(ds, xbox); ALL_ROWS();
        pads.cards.clear(); pads.status.pads.clear(); ALL_ROWS();
        if (state == 1 || state == 3 || state == 7 || state == 11) { page.view.row = 4; DSHOW(state == 1 ? "diagnostics_nintendo_ready" : state == 3 ? "diagnostics_nintendo_crash" : state == 7 ? "diagnostics_xbox_missing" : "diagnostics_series_ready"); page.view.row = 0; }
    }
    cfg.more_bluetooth = 0;
    cfg.dualsense_edge = 1;
    for (int state = -1; state <= 4; state++) {
        pads.status.edge_state = state;
        PADS(ds, ds, ds, ds); ALL_ROWS();
        pads.cards.clear(); pads.status.pads.clear(); ALL_ROWS();
        if (state == 1 || state == 3) { page.view.row = 3; DSHOW(state == 1 ? "diagnostics_edge_ready" : "diagnostics_edge_crash"); page.view.row = 0; }
    }
    cfg.dualsense_edge = 0;
    // Connect by Bluetooth: every text of the page logic has to fit
    {
        ControllersView v; SearchView& s = v.search;
        #define SSHOW(name) do { ui.render(scene, cfg, TAB_CONTROLLERS, 0, 0, pad, tester, NULL, v, page.view, &up); finish(scene, name); } while (0)
        v.line = ControllersView::CONNECT_LINE; { PadCard c; c.pad = xbox; v.cards.push_back(c); } SSHOW("connect_line"); v.status.bluetooth_ready = v.status.edge_state = v.status.more_bluetooth = 1;
        for (v.status.more_setting = 1; v.status.more_setting <= 5; v.status.more_setting++) { v.status.bluetooth_both = v.status.more_setting & 1; SSHOW(("connect_line" + std::to_string(v.status.more_setting)).c_str()); }
        v.page = ControllersView::CONNECT;
        static const char* const OTHER[] = { "", "Nintendo", "Older Xbox One", "Xbox" };
        s.page = SearchView::CHOOSE;
        for (int i = 0; i < 24; i++) { // every state of every kind
            s.kind = i % SearchView::KINDS; s.cablePairs = i % 2; for (int k = 0; k < SearchView::KINDS; k++) { s.set[k] = i >= 5; s.trouble[k] = i >= 15 && k > 0; s.used[k] = i >= 5 && !s.trouble[k]; }
            if (i >= 10 && i < 15) s.set[SearchView::SWITCH] = s.used[SearchView::SWITCH] = false;
            SSHOW(("choose_state" + std::to_string(i)).c_str());
        }
        for (int i = 0; i < SearchView::KINDS; i++) { s.trouble[i] = false; s.set[i] = s.used[i] = i % 2 || i == 4; }
        for (s.kind = 0; s.kind < SearchView::KINDS; s.kind++) {
            SSHOW(("choose" + std::to_string(s.kind)).c_str());
            for (int o = 1; o < 4 && s.kind >= SearchView::XBOX; o++) {
                s.otherBrand = OTHER[o]; SSHOW(("choose" + std::to_string(s.kind) + "_replaces" + std::to_string(o)).c_str()); s.otherBrand.clear();
                s.addsTo = OTHER[o]; SSHOW(("choose" + std::to_string(s.kind) + "_adds" + std::to_string(o)).c_str()); s.addsTo.clear();
            }
            if (s.kind == SearchView::XBOX) continue;
            s.page = SearchView::GUIDE; GuideView& g = s.guide; const std::string name = "guide" + std::to_string(s.kind) + "_";
            for (int cable = s.kind == SearchView::DUALSENSE; cable >= 0; cable--) { g.cable = cable; for (g.step = 1; g.step <= 2; g.step++) SSHOW((name + std::to_string(g.step) + (cable ? "_cable" : "")).c_str()); }
            g.step = 3; g.name = s.kind == SearchView::SWITCH ? "Joy-Con (left + right)" : "Xbox One S Controller"; SSHOW((name + "3").c_str()); g.silent = true; SSHOW((name + "silent").c_str()); g.silent = false; g.grip = true; SSHOW((name + "grip").c_str()); g.grip = false;
            g.step = 4; g.player = 2; SSHOW((name + "done").c_str()); g.step = 1;
            for (int e = 1; e <= 5; e++) { g.error = (GuideView::Error)e; SSHOW((name + "error" + std::to_string(e)).c_str()); } g.together = true; SSHOW((name + "together").c_str());
            g = GuideView(); s.page = SearchView::CHOOSE;
        }
        s.kind = SearchView::XBOX;
        s.page = SearchView::READY; SSHOW("search"); s.stopped = true; SSHOW("search_stopped"); s.stopped = false;
        s.page = SearchView::SEARCHING; SSHOW("search_waiting"); s.seconds = 18;
        s.pads.push_back(NearbyPad{ "Xbox Wireless Controller", "Ready to connect", 1, 3 }); SSHOW("search_running");
        s.otherBrand = "Older Xbox One"; SSHOW("search_running_brand"); s.otherBrand.clear();
        s.pads.push_back(NearbyPad{ "Unknown controller", "Cannot be connected by Bluetooth", 0, 1 }); s.page = SearchView::FINISHED; s.others = 6; SSHOW("search_found");
        s.otherBrand = "Nintendo"; SSHOW("search_other_brand"); s.otherBrand = "Older Xbox One"; SSHOW("search_other_brand2"); s.otherBrand.clear(); s.row = 1; SSHOW("search_not_xbox"); s.row = 0;
        LinkView& l = s.link; l.name = "Xbox Wireless Controller"; l.seconds = 28;
        for (l.step = 1; l.step <= 4; l.step++) SSHOW(("link_step" + std::to_string(l.step)).c_str());
        l.step = 4; l.player = 2; SSHOW("link_done"); l.unsaved = true; SSHOW("link_done_unsaved");
        for (int i = 1; i <= 10; i++) { l.step = i == 7 || i == 8 ? 3 : 1; l.error = i == 10 ? (int)LinkView::NO_PAYLOAD : i; SSHOW(("link_failed" + std::to_string(i)).c_str()); }
        l.step = l.error = 1; l.alone = true; SSHOW("link_failed_together");
        s.link = LinkView();
        s.others = 1; for (int i = 0; i < 3; i++) s.pads.push_back(NearbyPad{ "8BitDo Ultimate Wireless Gamepad", "Cannot be connected by Bluetooth", 0, i }); SSHOW("search_full");
        s.pads.clear(); SSHOW("search_nothing"); s.others = 0; SSHOW("search_nobody");
        ConfigManager config;
        for (int i = 0; i < 9; i++) {
            ControllersPage p; HidStatus& st = p.view.status; p.payloadRuns = i != 0;
            st.fw_bcd = i == 1 ? 0x0852 : 0x0900; st.low_energy = i != 1; st.ble_state = i == 2 ? -1 : 0; st.ble_id = 0;
            st.more_setting = 0; p.open_connect(cfg); p.view.search.kind = SearchView::XBOX; p.update_connect(ORBIS_PAD_BUTTON_CROSS, config);
            if (i <= 2) { assert(p.view.search.page == SearchView::CANNOT); s = p.view.search; SSHOW(("choose_cannot" + std::to_string(i)).c_str()); continue; }
            { p.update_connect(ORBIS_PAD_BUTTON_CROSS, config); st.ble_state = i; st.ble_id = i < 7 ? 1 : 0; for (int f = 0; f < 302; f++) p.update_connect(0, config); }
            assert(p.view.search.page == SearchView::NOT_POSSIBLE && p.view.search.report == (i == 3 || i == 5 || i == 6)); s = p.view.search; SSHOW("search_not_possible");
        }
    }
    page.checking = true; page.view.logPath.clear(); ALL_ROWS(); page.shownFrames = 1; ALL_ROWS();
    (void)!system(("rm -rf '" + g_root + "'").c_str());
    }

    printf("ui_preview: %d layout problems\n", s_problems);
    return s_problems != 0;
}
