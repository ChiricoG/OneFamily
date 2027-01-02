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
    CalibrationState calib;

    TesterState() : rumbleFrames(0), rumblePhase(0), selectedSlot(0), testMode(false), leaveFrames(0) {
        for (int i = 0; i < 4; i++) slotConnected[i] = false;
    }
};

enum AppTabId {
    TAB_SETTINGS = 0,
    TAB_TESTER = 1,
    TAB_CONTROLLERS = 2,
    TAB_DIAGNOSTICS = 3,
    TAB_INFO = 4
};
const int TAB_COUNT = 5;

// One line of the Controllers page
struct PadCard {
    PadStatus pad;
    bool native;        // a controller of the PS4, without OneFamily: nothing to configure
    int changes;        // buttons that are not the default ones

    PadCard() : native(false), changes(0) {}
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

    SearchView() : kind(DUALSENSE), page(CLOSED), seconds(SECONDS), others(0), row(0), report(false), stopped(false) { for (int i = 0; i < KINDS; i++) used[i] = false; }
    bool can_connect() const { return row < (int)pads.size() && pads[row].pick > 0; }
};

struct ControllersView {
    enum Page { LIST, BUTTONS, DUALSENSE, DUALSHOCK, KBM, KEYS, CONNECT };
    enum Line { PADS, CONNECT_LINE, KBM_LINE };
    enum Dialog { NO_DIALOG, ASSIGN, KEEP, TURN_ON, STICK, KEEP_STICK };

    HidStatus status;
    std::vector<PadCard> cards;
    int selected;
    Page page;
    // Buttons
    PadStatus pad;              // the controller whose buttons are shown
    ButtonProfile profile;
    int row;
    bool testMode;
    Dialog dialog;
    int dialogFrames, dialogTotal;  // countdown
    int stickStep;              // 0 = up, 1 = right
    // DualSense settings
    int dsCard;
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

    ControllersView() : selected(0), page(LIST), row(0), testMode(false), dialog(NO_DIALOG), dialogFrames(0), dialogTotal(1), stickStep(0), dsCard(0),
                        ds4User(0), ds4Conflict(false), ds4Card(0), line(PADS) { memset(&ds4, 0, sizeof(ds4)); of_ds4_defaults(&ds4.s[0], 0); ds4.count = 1; }
    const OfDs4Settings* ds4_own() const { return ds4User > 0 ? of_ds4_own(&ds4, ds4Users[ds4User].id) : NULL; }
    const OfDs4Settings& ds4_settings() const { return ds4_own() ? *ds4_own() : ds4.s[0]; }
    std::string ds4_user_name() const { return ds4User > 0 ? ds4Users[ds4User].name : std::string("All users"); }
    const PadCard* current() const { return selected >= 0 && selected < (int)cards.size() ? &cards[selected] : NULL; }
};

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
    void draw_paragraph(Scene2D* scene, const std::string& text, FT_Face face, int x, int centerY, int maxW, int lineH, Color color);
    void draw_text_right(Scene2D* scene, const std::string& text, FT_Face face, int right, int centerY, int maxW, Color color);

    void draw_brand(Scene2D* scene);
    void draw_page_title(Scene2D* scene, const char* title, const std::string& desc, int maxW);
    void draw_test_mode(Scene2D* scene, bool active, int leaveFrames, const char* hint);
    void draw_card_title(Scene2D* scene, IconId icon, const std::string& title, int x, int y, int w);
    void draw_donate_card(Scene2D* scene, int x, int y, int w, int h);
    void draw_stepper(Scene2D* scene, int x, int y, int w, int h, const SettingRow& row, bool selected);
    void draw_rows(Scene2D* scene, const SettingRow* rows, int count, int selected, int x, int w, int rowH, int stepperW);
    void draw_footer(Scene2D* scene, IconId icon, const std::string& title, const std::string& desc, Color descColor,
                     const Hint* hints, int hintCount);

    void render_sidebar(Scene2D* scene, int currentTabId, const PkgUpdater* updater);
    void render_settings(Scene2D* scene, const AppConfig& cfg, int selectedCard);
    void render_stick(Scene2D* scene, int x, int y, int w, int h, const char* title, const char* click, int rawX, int rawY,
                      bool pressed, int deadzone);
    void render_tester(Scene2D* scene, const AppConfig& cfg, const OrbisPadData& padData, const TesterState& tester);
    void render_controllers(Scene2D* scene, const ControllersView& view);
    void render_kbm(Scene2D* scene, const ControllersView& view, int leaveFrames);
    void render_keys(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData, int leaveFrames);
    void render_grip_help(Scene2D* scene, int x, int y, int w);
    void render_silent_help(Scene2D* scene, int x, int y, int w, bool certain);
    void render_buttons(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData, int leaveFrames);
    void render_dialog(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData);
    void render_dualshock(Scene2D* scene, const ControllersView& view);
    void render_dualsense(Scene2D* scene, const AppConfig& cfg, int selectedCard, const HidStatus& status);
    void render_diagnostics(Scene2D* scene, const DiagnosticsView& view);
    void render_link(Scene2D* scene, const LinkView& v);
    void render_search(Scene2D* scene, const SearchView& v);
    void render_choose(Scene2D* scene, const SearchView& v);
    void render_guide(Scene2D* scene, const SearchView& v);
    void render_log(Scene2D* scene, const DiagnosticsView& view);
    void render_info(Scene2D* scene, const PkgUpdater* updater);
};
