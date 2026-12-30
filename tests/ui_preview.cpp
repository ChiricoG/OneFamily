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
#undef private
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

// Text boxes of the current screen, recorded through -Wl,--wrap of Scene2D::DrawText
struct Box { std::string text; int x0, y0, x1, y1; };
static std::vector<Box> s_boxes;
extern "C" void __real__ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_(Scene2D*, char*, FT_Face, int, int, Color, Color);
extern "C" void __wrap__ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_(Scene2D* s, char* txt, FT_Face face, int x, int y, Color bg, Color fg) {
    int size = face->size->metrics.y_ppem;
    if (txt[0]) s_boxes.push_back(Box{ txt, x, y - size * 7 / 10, x + s->GetTextWidth(txt, face), y + size / 5 });
    __real__ZN7Scene2D8DrawTextEPcP11FT_FaceRec_ii5ColorS3_(s, txt, face, x, y, bg, fg);
}

static int s_problems = 0;
static std::string s_out;

static void finish(Scene2D* scene, const char* name) {
    // A dialog covers the page: only its own texts count, from the title on
    if (strncmp(name, "dialog_", 7) == 0) {
        size_t title = 0;
        while (title < s_boxes.size() && s_boxes[title].text.compare(0, 9, "Press the") != 0 && s_boxes[title].text.compare(0, 8, "Keep the") != 0 &&
               s_boxes[title].text.compare(0, 11, "Turn on the") != 0) title++;
        assert(title < s_boxes.size());
        s_boxes.erase(s_boxes.begin(), s_boxes.begin() + title);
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
        for (size_t j = i + 1; j < s_boxes.size(); j++) {
            const Box& b = s_boxes[j];
            if (a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1) {
                printf("%s: overlap: \"%s\" / \"%s\"\n", name, a.text.c_str(), b.text.c_str());
                s_problems++;
            }
        }
    }
    s_boxes.clear();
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
    twin.name = "Twin USB Joystick (PS2 dual adapter)"; twin.vibration = true; twin.nbuttons = 16;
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
    #define ADD(p, n) do { PadCard c; c.pad = p; c.changes = n; view.cards.push_back(c); view.status.pads.push_back(p); } while (0)
    #define SHOW(tab, card, toastFrames, data, toast, v, name) \
        do { ui.render(scene, cfg, tab, card, toastFrames, data, tester, toast, v, &up); finish(scene, name); } while (0)
    ui.set_health(running());

    // Settings
    SHOW(TAB_SETTINGS, 0, 0, pad, NULL, empty, "settings_top");
    cfg.back_button_index = 1; up.m_state = UPDATER_UPDATE_AVAILABLE;
    SHOW(TAB_SETTINGS, 7, 100, pad, "Settings saved & active!", empty, "settings_bottom_toast_update");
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
    tester.selectedSlot = 0;

    // Controllers
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, empty, "controllers_empty");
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
    view.testMode = true; tester.leaveFrames = 30; SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "buttons_testmode"); view.testMode = false; tester.leaveFrames = 0;
    view.pad = xbox; view.profile.load(xbox, view.status); view.profile.assign(ACT_TOUCHPAD, 2);
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "buttons_xbox");
    PadStatus sw = xbox; sw.type = "switch_pro"; sw.name = "Nintendo Switch Pro Controller";
    HidStatus crowded; crowded.guide_action = 1; crowded.swap_triggers = true;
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

    // DualSense
    view.page = ControllersView::DUALSENSE; view.status = HidStatus(); view.status.pads.push_back(ds); view.dsCard = 1;
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "dualsense_single");
    cfg.ds_trigger_mode = 2; cfg.ds_bt_mode = 2; cfg.ds_speaker_volume = 0;
    PadStatus safe = ds; safe.extended = false; safe.capacity_unsupported = true; safe.charging = false; safe.battery = 15; safe.user = "Player_Name_16ch";
    view.status.pads[0] = safe; view.status.fw_bcd = 0x1402; view.status.experimental_extended = 1; view.dsCard = 9;
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "dualsense_safe_bottom");
    view.status.pads.clear(); view.dsCard = 7;
    for (int i = 0; i < 4; i++) {
        PadStatus d = safe;
        d.slot = d.player = i + 1; d.battery = i == 3 ? -1 : 100 - 28 * i; d.charging = i == 1; d.extended = i < 2;
        view.status.pads.push_back(d);
    }
    SHOW(TAB_CONTROLLERS, 0, 0, pad, NULL, view, "dualsense_four");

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

    printf("ui_preview: %d layout problems\n", s_problems);
    return s_problems != 0;
}
