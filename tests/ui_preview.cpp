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
    up.m_latestVersion = "v1.2.6-beta12";

    HidStatus hid;
    hid.connected = true; hid.type = "generic_hid"; hid.vid = 0x0810; hid.pid = 0x0001;
    hid.name = "Twin USB Joystick (PS2 dual adapter)"; hid.user_name = "Player_Name_16ch"; hid.player_slot = 1;
    HidProfile prof;
    prof.reset_defaults(16);

    HidStatus ds;
    ds.connected = true; ds.type = "dualsense_bt"; ds.vid = 0x054C; ds.pid = 0x0CE6; ds.name = "DualSense";
    ds.user_name = "Player_Name_16ch"; ds.battery_pct = 70; ds.battery_charging = true;

    // Settings
    ui.render(scene, cfg, TAB_SETTINGS, 0, 0, pad, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "settings_top");
    cfg.back_button_index = 1; up.m_state = UPDATER_UPDATE_AVAILABLE;
    ui.render(scene, cfg, TAB_SETTINGS, 7, 100, pad, tester, "Settings saved & active!", true, &hid, &prof, 0, false, &up, true, 0);
    finish(scene, "settings_bottom_toast_update");
    up.m_state = UPDATER_IDLE;

    // Tester
    ui.render(scene, cfg, TAB_TESTER, 0, 0, pad, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "tester");
    tester.calib.active = true; tester.calib.currentFrame = 120; tester.calib.maxNoise = 14;
    ui.render(scene, cfg, TAB_TESTER, 0, 0, pad, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "tester_drift");
    tester.calib.active = false; tester.rumblePhase = 3;
    ui.render(scene, cfg, TAB_TESTER, 0, 0, pad, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "tester_vibration");
    tester.rumblePhase = 0; tester.testMode = true; tester.leaveFrames = 40;
    up.m_state = UPDATER_UPDATE_AVAILABLE;
    ui.render(scene, cfg, TAB_TESTER, 0, 0, pad, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "tester_testmode_update");
    up.m_state = UPDATER_IDLE;
    tester.testMode = false; tester.leaveFrames = 0; tester.calib.completed = true;
    ui.render(scene, cfg, TAB_TESTER, 0, 100, pad, tester, "Deadzone auto-calibrated & saved!", false, NULL, NULL, 0, false, &up);
    finish(scene, "tester_calibrated_toast");
    tester.selectedSlot = 2;
    ui.render(scene, cfg, TAB_TESTER, 0, 0, none, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "tester_disconnected");
    tester.testMode = true;
    ui.render(scene, cfg, TAB_TESTER, 0, 0, none, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "tester_testmode_disconnected");
    tester.testMode = false;
    tester.selectedSlot = 0;

    // Remap
    ui.render(scene, cfg, TAB_REMAP_HID, 0, 0, none, tester, NULL, true, &hid, &prof, 4, false, &up);
    finish(scene, "remap");
    prof.set_assigned_button(ACT_PS, 0);
    ui.render(scene, cfg, TAB_REMAP_HID, 0, 0, pad, tester, NULL, true, &hid, &prof, 4, true, &up);
    finish(scene, "remap_testmode");

    // DualSense
    ui.render(scene, cfg, TAB_DUALSENSE, 0, 0, pad, tester, NULL, false, &ds, NULL, 0, false, &up, true, 1);
    finish(scene, "dualsense_single");
    cfg.ds_trigger_mode = 2; cfg.ds_bt_mode = 2; cfg.ds_speaker_volume = 0;
    ds.extended_mode = false; ds.capacity_unsupported = true; ds.fw_bcd = 0x1402; ds.experimental_extended = 1;
    ds.battery_charging = false; ds.battery_pct = 15;
    ui.render(scene, cfg, TAB_DUALSENSE, 0, 0, pad, tester, NULL, false, &ds, NULL, 0, false, &up, true, 8);
    finish(scene, "dualsense_safe_bottom");
    for (int i = 0; i < 4; i++) {
        DualSenseDeviceInfo d;
        d.slot = d.player_slot = i + 1; d.mac = "00:11:22:33:44:55"; d.battery_pct = 100 - 28 * i; d.battery_charging = i == 1;
        d.user_name = i == 3 ? "" : "Player_Name_16ch"; d.extended_mode = i < 2;
        ds.devices.push_back(d);
    }
    ui.render(scene, cfg, TAB_DUALSENSE, 0, 0, pad, tester, NULL, true, &ds, &prof, 0, false, &up, true, 5);
    finish(scene, "dualsense_four");

    // Info
    struct { UpdaterState st; const char* name; } states[] = {
        { UPDATER_IDLE, "info_offline" }, { UPDATER_CHECKING, "info_checking" }, { UPDATER_UP_TO_DATE, "info_uptodate" },
        { UPDATER_UPDATE_AVAILABLE, "info_update" }, { UPDATER_DOWNLOADING, "info_downloading" }, { UPDATER_DOWNLOAD_SUCCESS, "info_downloaded" } };
    up.m_progress.percent = 63; up.m_progress.bytesReceived = 5400000; up.m_progress.totalBytes = 8912896;
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        up.m_state = states[i].st;
        ui.render(scene, cfg, TAB_INFO, 0, 0, pad, tester, NULL, true, &hid, &prof, 0, false, &up, true, 0);
        finish(scene, states[i].name);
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
    ui.render(scene, cfg, TAB_INFO, 0, 0, pad, tester, NULL, true, &hid, &prof, 0, false, &up, true, 0);
    finish(scene, "info_not_running_update");
    report.state = HEALTH_RESTART; ui.set_health(report); up.m_state = UPDATER_IDLE;
    ui.render(scene, cfg, TAB_SETTINGS, 0, 0, pad, tester, NULL, false, NULL, NULL, 0, false, &up);
    finish(scene, "settings_restart_needed");
    ui.render_checking(scene, 60);
    finish(scene, "health_checking");
    ui.set_health(HealthReport());

    // First start and update
    InstallResult res;
    res.payloadCopied = res.configCreated = res.autobootConfigured = true;
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_install");
    res.isUpdate = true;
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_update");
    res.autobootConfigured = false; res.detailMessage = "Failed to configure /data/GoldHEN/payloads.ini";
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_autorun_error");
    res.payloadCopied = res.configCreated = false; res.detailMessage = "Could not locate bundled onefamily.bin in /app0/assets/payload/";
    ui.render_wizard(scene, res, 0);
    finish(scene, "wizard_payload_error");

    printf("ui_preview: %d layout problems\n", s_problems);
    return s_problems != 0;
}
