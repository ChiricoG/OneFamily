#pragma once

#include "common/graphics.h"
#include "config_manager.h"
#include "installer.h"
#include "hid_profile.h"
#include "onefamily_ds4.h"
#include "onefamily_kbm.h"
#include "pkg_updater.h"
#include "health.h"
#include "ps_background.h"
#include <orbis/Pad.h>
#include <string>

struct ImageRGBA {
    int width;
    int height;
    uint32_t* pixels;
    ImageRGBA() : width(0), height(0), pixels(NULL) {}
};

struct CalibrationState {
    bool active;
    bool completed;
    int currentFrame;
    int totalFrames;
    int maxNoise;
    int suggestedIndex;

    CalibrationState() : active(false), completed(false), currentFrame(0),
                         totalFrames(180), maxNoise(0), suggestedIndex(4) {}
};

struct TesterState {
    int rumbleFrames;       // countdown for active rumble test (e.g. 180 frames = 3s)
    int rumblePhase;        // 0 = none, 1 = left (heavy), 2 = right (light), 3 = both
    int selectedSlot;       // 0..3 (Player 1..4)
    bool slotConnected[4];  // whether each slot is currently active/connected
    bool testMode;          // true when inputs are isolated for testing
    int leaveFrames;        // how long R3 has been held to leave a test mode (also of the Buttons page)
    bool fromPage;          // opened with "Try It": Circle goes back to the page of the controller
    CalibrationState calib;

    TesterState() : rumbleFrames(0), rumblePhase(0), selectedSlot(0), testMode(false), leaveFrames(0), fromPage(false) {
        for (int i = 0; i < 4; i++) slotConnected[i] = false;
    }
};

enum AppTabId {
    TAB_CONTROLLERS = 0,
    TAB_TESTER = 1,
    TAB_SETTINGS = 2,
    TAB_DIAGNOSTICS = 3,
    TAB_INFO = 4
};
const int TAB_COUNT = 5;
const int SETTINGS_ROWS = 6;

// One line of the Controllers page
struct PadCard {
    PadStatus pad;
    bool native;        // a controller of the PS4, without OneFamily: nothing to configure
    int changes;        // buttons that are not the default ones

    PadCard() : native(false), changes(0) {}
};

// The rows of the page of one controller, and of the pages that it opens for a DualSense
enum PadRow {
    ROW_BUTTONS, ROW_LIGHTS, ROW_VIBRATION, ROW_TRIGGERS, ROW_SOUND, ROW_BT_MODE,       // DualSense
    ROW_LAYOUT, ROW_BACK_BUTTON, ROW_SHORTCUT, ROW_SIMPLE, ROW_TRY,
    ROW_LIGHTBAR, ROW_COLOR, ROW_BRIGHTNESS, ROW_PLAYER_LIGHTS,                         // Lights
    ROW_TRIGGER_EFFECT, ROW_TRIGGER_TARGET,                                             // Adaptive Triggers
    ROW_GAME_AUDIO, ROW_VOLUME, ROW_MUTE_BUTTON                                         // Sound
};

// The Controllers page and the pages it opens
struct Ds4User {
    int32_t id;     // 0 = all users
    std::string name;
};

// The mouse and keyboard pages
struct KbmView {
    OfKbmConfig cfg;
    int card, row;
    // "Try the aim": a small game that turns like most games do
    float yaw, pitch;               // degrees
    float targetYaw, targetPitch;
    int hits, hitFrames;
    bool firing;

    KbmView() : card(0), row(0), yaw(0), pitch(0), targetYaw(8), targetPitch(4), hits(0), hitFrames(0), firing(false) { of_kbm_defaults(&cfg); }
    int changes() const {
        int n = 0;
        for (int i = 0; i < KBM_ACTIONS; i++) n += cfg.key[i] != OF_KBM_ACTIONS[i].key ? 1 : 0;
        return n;
    }
};

// Search for Bluetooth Low Energy controllers, the page "Connect by Bluetooth"
struct NearbyPad {
    std::string name, note;
    int pick;               // for the connection, 0 = OneFamily cannot connect it
    int signal;             // 1 = weak, 2 = good, 3 = strong, 0 = not known
};

// Connection of one of them. Steps and errors: BLE_LINK_* and BLE_ERROR_* in daemon/include/ble_search.h
struct LinkView {
    enum { STEPS = 3, DONE = 4, NO_PAYLOAD = 100 };
    int step;               // 0 = nothing, 1 to 3 = the one that runs
    int error;              // 0 = none
    bool unsaved;
    bool alone;             // two brands at the same time did not work: the next try is only with this one
    int seconds, player;
    std::string name;
    LinkView() : step(0), error(0), unsaved(false), alone(false), seconds(0), player(0) {}
    bool needs_report() const { return error == 1 || error == 4 || error == 5 || error == 7; } // not explained by the controller or the user
    bool runs() const { return step > 0 && step < DONE && !error; }
};

// The controllers that the user pairs in the PS4 settings: what to do, step by step
struct GuideView {
    enum { STEPS = 3, DONE = 4 };
    enum Error { NO_ERROR, MISSING, CRASHED, FAILED, NO_PAYLOAD, NO_BLUETOOTH };
    int step;               // 0 = closed, 1 to 3 = the one that runs
    Error error;
    bool together;          // the error is only for two brands at the same time
    bool cable;             // a DualSense can be paired with its cable
    bool grip, silent;      // a Joy-Con that waits for L + R or SL + SR, a controller that sends nothing
    int player;
    std::string name;
    GuideView() : step(0), error(NO_ERROR), together(false), cable(false), grip(false), silent(false), player(0) {}
};

struct SearchView {
    enum Page { CLOSED, CHOOSE, CANNOT, GUIDE, READY, SEARCHING, FINISHED, NOT_POSSIBLE }; // CANNOT = CHOOSE, and why the selected one is not possible
    enum Kind { DUALSENSE, EDGE, XBOX, SWITCH, OLD_XBOX, KINDS };
    int kind;                       // selected kind of controller
    bool used[KINDS];               // the PS4 accepts it now
    bool set[KINDS];                // it is turned on in the settings
    bool trouble[KINDS];            // turned on, but it does not work on this PS4
    bool cablePairs;                // PS on the cable pairs a DualSense
    std::string addsTo;             // brand that stays on next to the new one
    GuideView guide;
    enum { SECONDS = 30 };
    Page page;
    int seconds, others;
    std::vector<NearbyPad> pads;
    int row;                        // selected controller
    std::string otherBrand;         // has to be turned off for the connection
    LinkView link;
    std::string title, text;        // why it is not possible
    bool report;                    // it should have worked: ask for a report
    bool stopped;                   // the last search stopped the PS4

    SearchView() : kind(DUALSENSE), cablePairs(true), page(CLOSED), seconds(SECONDS), others(0), row(0), report(false), stopped(false) { for (int i = 0; i < KINDS; i++) used[i] = set[i] = trouble[i] = false; }
    bool can_connect() const { return row < (int)pads.size() && pads[row].pick > 0; }
};

struct ControllersView {
    enum Page { LIST, PAD, LIGHTS, TRIGGERS, SOUND, BUTTONS, DUALSHOCK, KBM, KEYS, CONNECT }; // PAD = one controller
    enum Line { PADS, CONNECT_LINE, KBM_LINE, DS4_LINE, HELP_LINE }; // the last two only while OneFamily has no controller
    enum Dialog { NO_DIALOG, ASSIGN, KEEP, TURN_ON, STICK, KEEP_STICK };

    HidStatus status;
    std::vector<PadCard> cards;
    int selected;
    Page page;
    // Buttons
    PadStatus pad;              // the controller whose page or buttons are shown
    ButtonProfile profile;
    int row;
    bool testMode;
    Dialog dialog;
    int dialogFrames, dialogTotal;  // countdown
    int stickStep;              // 0 = up, 1 = right
    // The page of a controller, and the one that it opened
    int padRow, subRow;
    // Settings of the original DualShock 4
    OfDs4Config ds4;
    std::vector<Ds4User> ds4Users;  // the first one is "All users"
    int ds4User;
    bool ds4Conflict;               // another plugin changes the same buttons
    int ds4Card;
    // The lines below the controllers
    Line line;
    KbmView kbm;
    SearchView search;

    ControllersView() : selected(0), page(LIST), row(0), testMode(false), dialog(NO_DIALOG), dialogFrames(0), dialogTotal(1), stickStep(0), padRow(0), subRow(0),
                        ds4User(0), ds4Conflict(false), ds4Card(0), line(PADS) { memset(&ds4, 0, sizeof(ds4)); of_ds4_defaults(&ds4.s[0], 0); ds4.count = 1; }
    const OfDs4Settings* ds4_own() const { return ds4User > 0 ? of_ds4_own(&ds4, ds4Users[ds4User].id) : NULL; }
    const OfDs4Settings& ds4_settings() const { return ds4_own() ? *ds4_own() : ds4.s[0]; }
    std::string ds4_user_name() const { return ds4User > 0 ? ds4Users[ds4User].name : std::string("All users"); }
    // Only controllers of the PS4, or none: the page shows how to connect one
    bool first_time() const {
        for (size_t i = 0; i < cards.size(); i++) if (!cards[i].native) return false;
        return true;
    }
    // The selected line. The two kinds of page do not have the same ones
    Line shown_line() const { return first_time() ? (line == PADS ? CONNECT_LINE : line) : line >= DS4_LINE ? PADS : line; }
    std::vector<PadRow> rows(const AppConfig& cfg) const;
    int selected_row() const { return page == PAD ? padRow : subRow; }
    int pad_changes() const {
        for (size_t i = 0; i < cards.size(); i++) if (!cards[i].native && cards[i].pad.same_as(pad)) return cards[i].changes;
        return 0;
    }
    const PadCard* current() const { return selected >= 0 && selected < (int)cards.size() ? &cards[selected] : NULL; }
};

inline std::vector<PadRow> ControllersView::rows(const AppConfig& cfg) const {
    static const PadRow LIGHT[] = { ROW_LIGHTBAR, ROW_COLOR, ROW_BRIGHTNESS, ROW_PLAYER_LIGHTS };
    static const PadRow TRIGGER[] = { ROW_TRIGGER_EFFECT, ROW_TRIGGER_TARGET };
    static const PadRow AUDIO[] = { ROW_GAME_AUDIO, ROW_VOLUME, ROW_MUTE_BUTTON };
    static const PadRow SENSE[] = { ROW_BUTTONS, ROW_LIGHTS, ROW_VIBRATION, ROW_TRIGGERS, ROW_SOUND, ROW_BT_MODE, ROW_SHORTCUT, ROW_TRY };
    if (page == LIGHTS) return std::vector<PadRow>(LIGHT, LIGHT + 4);
    if (page == TRIGGERS) return std::vector<PadRow>(TRIGGER, TRIGGER + 2);
    if (page == SOUND) return std::vector<PadRow>(AUDIO, AUDIO + 3);
    if (pad.is_dualsense() && pad.bluetooth) return std::vector<PadRow>(SENSE, SENSE + 8);
    std::vector<PadRow> rows(1, ROW_BUTTONS);
    if (pad.is_nintendo()) rows.push_back(ROW_LAYOUT);
    if (pad.is_nintendo() || pad.is_xbox() || pad.is_generic()) rows.push_back(ROW_BACK_BUTTON);
    rows.push_back(ROW_SHORTCUT);
    // Next to Xbox controllers it is always the normal mode, and below 9.00 always the simple one
    if (pad.is_nintendo() && pad.bluetooth && !(status.fw_bcd && status.fw_bcd < 0x0900 && status.extended_state >= 3) && (cfg.more_bluetooth == 1 || cfg.more_bluetooth == 2)) rows.push_back(ROW_SIMPLE);
    rows.push_back(ROW_TRY);
    return rows;
}

// The Diagnostics page and its log
enum DiagState { DIAG_OK, DIAG_NOTE, DIAG_BAD, DIAG_OFF }; // OFF = not used or not known

struct DiagItem {
    const char* title;
    DiagState state;
    std::string value, found, todo;
};

struct DiagLine {
    char level;             // 'E' = error, 'W' = warning, others = nothing special
    std::string time, text;
};

struct DiagnosticsView {
    enum { CHECKS = 7, LOG_ROWS = 18 };
    std::vector<DiagItem> items;    // empty = not ready
    int row;
    int reportKb;                   // size of the report just written, 0 = none
    std::string reportPath;
    // Log
    bool log, problemsOnly;
    std::vector<DiagLine> lines;    // the ones on the screen
    int logFirst, logTotal;
    std::string logPath;            // empty = no log

    DiagnosticsView() : row(0), reportKb(0), log(false), problemsOnly(false), logFirst(0), logTotal(0) {}
};

class UI {
public:
    UI();
    ~UI();

    bool init(Scene2D* scene);
    void render(Scene2D* scene, const AppConfig& cfg, int currentTabId, int selectedCard,
                int toastFrames, const OrbisPadData& padData, const TesterState& tester,
                const char* toastMsg, const ControllersView& controllers, const DiagnosticsView& diagnostics,
                const PkgUpdater* updater);
    void render_health(Scene2D* scene, const HealthReport& report);
    void render_checking(Scene2D* scene, int frame);
    void set_health(const HealthReport& report) { health = report; }
    void render_wizard(Scene2D* scene, const InstallResult& res, int frameID);

private:
    FT_Face fontBrand;
    FT_Face fontTitle;
    FT_Face fontSubtitle;
    FT_Face fontCardTitle;
    FT_Face fontCardDesc;
    FT_Face fontValue;
    FT_Face fontFooter;
    FT_Face smallSubtitle, smallCardTitle, smallCardDesc, smallValue, smallFooter; // for texts that are too long, mostly translations

    uint32_t* cached_bg;
    int bg_width;
    int bg_height;
    PSBackground psBg;
    HealthReport health;

    // Icons: white shapes, tinted when drawn
    enum IconId {
        ICON_SETTINGS, ICON_TESTER, ICON_DUALSENSE, ICON_REMAP, ICON_INFO, ICON_DEADZONE, ICON_TRIGGER, ICON_SWAP,
        ICON_VIBRATION, ICON_LAYOUT, ICON_BELL, ICON_BACK, ICON_TOUCHPAD, ICON_LIGHTBAR, ICON_COLOR, ICON_BRIGHTNESS,
        ICON_EFFECT, ICON_TARGET, ICON_PLAYERS, ICON_SPEAKER, ICON_MUTE, ICON_BLUETOOTH, ICON_DOWNLOAD, ICON_OK,
        ICON_FAIL, ICON_REFRESH, ICON_USB, ICON_BUTTONS, ICON_OFFLINE, ICON_PREV, ICON_NEXT, ICON_KEYBOARD, ICON_MOUSE, ICON_HEART, ICON_LANGUAGE, ICON_COUNT
    };
    // Controller buttons, in their own colors
    enum ButtonId {
        BTN_CROSS, BTN_CIRCLE, BTN_SQUARE, BTN_TRIANGLE, BTN_L1, BTN_R1, BTN_L2, BTN_R2, BTN_L3, BTN_R3, BTN_OPTIONS,
        BTN_SHARE, BTN_PS, BTN_TOUCHPAD, BTN_ARROWS, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_COUNT, BTN_NONE = BTN_COUNT
    };
    ImageRGBA logo;
    ImageRGBA icons[ICON_COUNT];
    ImageRGBA buttons[BTN_COUNT];

    const char* toast;      // message shown in the footer, NULL = none

    // One line of a settings list
    struct SettingRow {
        IconId icon;
        const char* title;
        const char* desc;
        std::string value;
        bool canPrev, canNext;
        const Color* dot;   // color sample beside the value, or NULL
        int bar;            // 0..100 = level below the value, -1 = none
        bool translated;    // the value already is in the language of the app
        bool page;          // it opens a page, and the value only says what is set there
    };
    struct Hint {
        ButtonId button, button2;
        const char* label;
        bool highlight;
    };

    ImageRGBA load_icon(const char* path);
    void free_icon(ImageRGBA& img);
    void draw_image(Scene2D* scene, const ImageRGBA& img, int startX, int startY, const Color* tint = NULL, int opacity = 255);
    void draw_icon(Scene2D* scene, IconId id, int centerX, int centerY, Color color);
    void draw_button(Scene2D* scene, ButtonId id, int centerX, int centerY, int opacity = 255);

    void draw_panel(Scene2D* scene, int x, int y, int w, int h, int r, Color fill, Color border, int thickness);
    void draw_card(Scene2D* scene, int x, int y, int w, int h, bool selected = false);
    void draw_circle(Scene2D* scene, int centerX, int centerY, int radius, Color color);
    void draw_ring(Scene2D* scene, int centerX, int centerY, int radius, int thickness, Color color);
    void draw_bar(Scene2D* scene, int x, int y, int w, int h, int percent, Color color);

    // Texts are vertically centered on centerY and never wider than maxW
    void draw_exact(Scene2D* scene, const std::string& text, FT_Face face, int x, int centerY, Color color);
    int  draw_text(Scene2D* scene, const std::string& text, FT_Face face, int x, int centerY, int maxW, Color color);
    void draw_text_centered(Scene2D* scene, const std::string& text, FT_Face face, int centerX, int centerY, int maxW, Color color);
    // Breaks the lines. From the center of the first line to the bottom of the last one; draw_note: above the bottom, returns its top.
    // A text that is too long uses the smaller size of its font, like the single lines above
    void draw_paragraph(Scene2D* scene, const std::string& text, FT_Face face, int x, int centerY, int maxW, int bottom, Color color);
    int  draw_note(Scene2D* scene, const std::string& text, int x, int bottom, int maxW, Color color);
    FT_Face smaller(FT_Face face) const;
    FT_Face fitting(Scene2D* scene, const std::string& text, FT_Face face, int maxW) const;
    void draw_text_right(Scene2D* scene, const std::string& text, FT_Face face, int right, int centerY, int maxW, Color color);

    void draw_brand(Scene2D* scene);
    void draw_page_title(Scene2D* scene, const char* title, const std::string& desc, int maxW);
    void draw_test_mode(Scene2D* scene, bool active, int leaveFrames, const char* hint);
    void draw_card_title(Scene2D* scene, IconId icon, const std::string& title, int x, int y, int w);
    void draw_donate_card(Scene2D* scene, int x, int y, int w, int h);
    void draw_stepper(Scene2D* scene, int x, int y, int w, int h, const SettingRow& row, bool selected);
    void draw_rows(Scene2D* scene, const SettingRow* rows, int count, int selected, int x, int w, int rowH, int gap, int stepperW);
    struct Fact { const char* label; std::string value; Color color; };
    int  draw_facts(Scene2D* scene, IconId icon, const std::string& title, const Fact* facts, int count, int x, int y, int w);
    void draw_action(Scene2D* scene, ButtonId button, const char* title, const char* desc, int x, int y, int w);
    void draw_text_card(Scene2D* scene, IconId icon, const std::string& title, const std::string& text, const std::string& note, int x, int y, int w, int h);
    struct PadState { IconId icon; Color color; const char* text; };
    PadState pad_state(const PadCard& card, const ControllersView& view) const;
    void draw_footer(Scene2D* scene, IconId icon, const std::string& title, const std::string& desc, Color descColor,
                     const Hint* hints, int hintCount);

    void render_sidebar(Scene2D* scene, int currentTabId, const PkgUpdater* updater);
    void render_settings(Scene2D* scene, const AppConfig& cfg, int selectedCard);
    void render_stick(Scene2D* scene, int x, int y, int w, int h, const char* title, const char* click, int rawX, int rawY,
                      bool pressed, int deadzone);
    void render_tester(Scene2D* scene, const AppConfig& cfg, const OrbisPadData& padData, const TesterState& tester);
    void render_first_time(Scene2D* scene, const ControllersView& view);
    void render_controllers(Scene2D* scene, const ControllersView& view);
    void render_kbm(Scene2D* scene, const ControllersView& view, int leaveFrames);
    void render_keys(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData, int leaveFrames);
    void render_grip_help(Scene2D* scene, int x, int y, int w);
    void render_silent_help(Scene2D* scene, int x, int y, int w, bool certain);
    void render_buttons(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData, int leaveFrames);
    void render_dialog(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData);
    void render_dualshock(Scene2D* scene, const ControllersView& view);
    SettingRow pad_row(PadRow row, const AppConfig& cfg, const ControllersView& view, const char** help) const;
    void render_pad(Scene2D* scene, const AppConfig& cfg, const ControllersView& view);
    void render_lights(Scene2D* scene, const AppConfig& cfg, const ControllersView& view, int x, int y, int w, int h);
    void render_diagnostics(Scene2D* scene, const DiagnosticsView& view);
    void render_link(Scene2D* scene, const LinkView& v);
    void render_search(Scene2D* scene, const SearchView& v);
    void render_choose(Scene2D* scene, const SearchView& v);
    void render_guide(Scene2D* scene, const SearchView& v);
    void render_log(Scene2D* scene, const DiagnosticsView& view);
    void render_info(Scene2D* scene, const PkgUpdater* updater);
};
