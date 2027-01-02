// Linux host test for the buttons of the Companion App: runs its real main loop with simulated controllers and
// checks that testing a button never triggers a command by accident. See tests/README.md.
#include <algorithm>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>
#define private public
#include "i18n.h"
#include "../app/src/pkg_updater.h"
#undef private
#define main app_main
#include "../app/src/main.cpp"
#include "../app/src/file_util.h"
#include "../app/src/ds4_config.h"
#undef main

std::string g_root;
bool g_fail_write = false;

// Controllers
static OrbisPadData s_pad[4];
static OrbisPadVibeParam s_vibe[4];
int scePadInit() { return 0; }
int scePadOpen(int user, int, int, void*) { return s_pad[user].connected ? user : -1; }
int scePadClose(int) { return 0; }
int scePadRead(int h, OrbisPadData* d, int) { *d = s_pad[h]; return 1; }
int scePadReadState(int h, OrbisPadData* d) { *d = s_pad[h]; return 0; }
int scePadSetVibration(int h, const OrbisPadVibeParam* v) { s_vibe[h] = *v; return 0; }
int sceUserServiceInitialize(OrbisUserServiceInitializeParams*) { return 0; }
int sceUserServiceGetUserName(int user, char* name, size_t size) { if (user == 2) return -1; snprintf(name, size, "Name%d", user); return 0; }
int sceUserServiceGetInitialUser(int* user) { *user = 0; return 0; }
int sceUserServiceGetLoginUserIdList(OrbisUserServiceLoginUserIdList* l) { for (int i = 0; i < 4; i++) l->userId[i] = i; return 0; }

// The rest of the app, without screen, network and installation
Scene2D::Scene2D(int, int, int) {}
bool Scene2D::Init(size_t, int) { return true; }
void Scene2D::SubmitFlip(int) {}
void Scene2D::FrameWait(int) {}
PkgUpdater::PkgUpdater() : m_state(UPDATER_IDLE), m_progress() {}
PkgUpdater::~PkgUpdater() {}
PkgUpdater& PkgUpdater::instance() { static PkgUpdater u; return u; }
void PkgUpdater::start_check() {}
void PkgUpdater::start_download() {}
UpdaterState PkgUpdater::get_state() const { return m_state; }
std::string PkgUpdater::get_latest_version() const { return ""; }
static bool s_installed;
static int s_reinstalls;
bool Installer::isInstalled() { return s_installed; }
bool Installer::isPayloadUpToDate() { return s_installed; }
InstallResult Installer::runInstallation(bool) { s_reinstalls++; return InstallResult(); }
static int s_plugin = -1; static bool s_plugin_fails;
bool Installer::setAudioPluginEnabled(bool on) { if (s_plugin_fails) return false; s_plugin = on; return true; }

static int s_ds4_plugin = -1; static bool s_helper;
bool Installer::setDs4PluginEnabled(bool on) { if (s_plugin_fails) return false; s_ds4_plugin = on; return true; }
bool Installer::isGamepadHelperOn() { return s_helper; }
static bool s_autorun = true;
bool Installer::isAutorunOn() { return s_autorun; }
bool Installer::isAudioPluginOn() { return s_plugin == 1; }
bool Installer::isDs4PluginOn() { return s_ds4_plugin == 1; }
uint32_t Installer::firmware() { return 0x0900; }

// The payload: does it run?
static HealthState s_health;
static int s_checks;
void HealthCheck::start() { s_checks++; frame = 0; }
bool HealthCheck::step() { report.state = s_health; return ++frame > 5; }
long long HealthCheck::payload_uptime() { return 200; }
long long HealthCheck::clock() { return 1798700000; }

// The app runs as a coroutine: one step for each frame
static ucontext_t s_test, s_app;
static bool s_exited;
static struct { int tab, card; std::string toast; ControllersView view; DiagnosticsView diag; TesterState tester; AppConfig cfg; OrbisPadData pad; } ui;
static AppConfig* s_cfg;             // the one of the app
void Scene2D::FrameBufferSwap() { swapcontext(&s_app, &s_test); }
static int32_t s_console_language = 1;   // English
int32_t sceSystemServiceParamGetInt(int32_t, int32_t* value) { *value = s_console_language; return 0; }
int sceSystemServiceLoadExec(const char*, const char* const*) { s_exited = true; for (;;) swapcontext(&s_app, &s_test); }
PSBackground::PSBackground() {}
PSBackground::~PSBackground() {}
UI::UI() {}
bool UI::init(Scene2D*) { return true; }
void UI::render_wizard(Scene2D*, const InstallResult&, int) {}
enum { PAGE_CHECKING = -2, PAGE_HEALTH = -1 };
void UI::render_checking(Scene2D*, int) { ui.tab = PAGE_CHECKING; }
void UI::render_health(Scene2D*, const HealthReport& r) { assert(r.state != HEALTH_RUNNING); ui.tab = PAGE_HEALTH; }
void UI::render(Scene2D*, const AppConfig& cfg, int tab, int card, int toastFrames, const OrbisPadData& pad, const TesterState& tester,
                const char* toast, const ControllersView& view, const DiagnosticsView& diag, const PkgUpdater*) {
    ui.diag = diag; s_cfg = const_cast<AppConfig*>(&cfg);
    ui.tab = tab; ui.card = card; ui.toast = toastFrames > 0 ? toast : ""; ui.view = view; ui.tester = tester; ui.cfg = cfg; ui.pad = pad;
}
static void frames(int n) { while (n-- > 0 && !s_exited) swapcontext(&s_test, &s_app); }
static void app_entry() { app_main(); }
static void start(bool installed = true) {
    static char stacks[32][1 << 20];
    static int runs = 0;
    s_exited = false; s_installed = installed; s_reinstalls = 0;
    getcontext(&s_app);
    s_app.uc_stack.ss_sp = stacks[runs]; s_app.uc_stack.ss_size = sizeof stacks[0]; s_app.uc_link = NULL;
    assert(++runs <= 32);
    makecontext(&s_app, app_entry, 0);
    frames(10);
}
static void rest(int i) {
    s_pad[i] = OrbisPadData();
    s_pad[i].connected = 1;
    s_pad[i].leftStick.x = s_pad[i].leftStick.y = s_pad[i].rightStick.x = s_pad[i].rightStick.y = 128;
}
static void tap(uint32_t b, int i = 0, int n = 3) { s_pad[i].buttons |= b; frames(n); s_pad[i].buttons &= ~b; frames(3); }
static void put(const char* path, const std::string& text) { assert(write_all(path, text.data(), text.size(), 0666)); }
static std::string get(const char* path) {
    char buf[4096]; int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd < 0) return "<none>";
    ssize_t n = sceKernelRead(fd, buf, sizeof buf); sceKernelClose(fd);
    return std::string(buf, n > 0 ? n : 0);
}

// What the payload writes
static void status(const std::string& pads) { put("/data/onefamily/onefamily.status", "format = 2\nswitch_positional = 1\nguide_action = 2\n" + pads + "end = 1\n"); }
static std::string xbox(int slot) {
    return "[pad]\nslot = " + std::to_string(slot) + "\nplayer = " + std::to_string(slot) + "\nuser = User 1\ntype = xboxone\nname = Xbox\nvid = 0x045E\npid = 0x0B12\nbattery = -1\nvibration = 1\n";
}
static const char SENSE[] = "[pad]\nslot = 2\nplayer = 2\ntype = dualsense\nname = DualSense\nvid = 0x054C\npid = 0x0CE6\nbluetooth = 1\nbattery = 50\nextended = 1\n";
static const char XBOX_INI[] = "/data/onefamily/controllers/045E_0B12.ini", LEARN[] = "/data/onefamily/onefamily.learn", VIBE[] = "/data/onefamily/onefamily.vibe";
static void press_for_app(int button) {    // the payload answers the request that is open
    int id = 0, slot = 0;
    assert(sscanf(get(LEARN).c_str(), "%d %d", &id, &slot) == 2 && slot == 1);
    sceKernelUnlink(LEARN);
    put("/data/onefamily/onefamily.learned", std::to_string(id) + " " + std::to_string(button) + "\n");
}

enum { UP = ORBIS_PAD_BUTTON_UP, DOWN = ORBIS_PAD_BUTTON_DOWN, LEFT = ORBIS_PAD_BUTTON_LEFT, RIGHT = ORBIS_PAD_BUTTON_RIGHT,
       CROSS = ORBIS_PAD_BUTTON_CROSS, CIRCLE = ORBIS_PAD_BUTTON_CIRCLE, SQUARE = ORBIS_PAD_BUTTON_SQUARE,
       TRIANGLE = ORBIS_PAD_BUTTON_TRIANGLE, L1 = ORBIS_PAD_BUTTON_L1, R1 = ORBIS_PAD_BUTTON_R1, L3 = ORBIS_PAD_BUTTON_L3,
       R3 = ORBIS_PAD_BUTTON_R3, OPTIONS = ORBIS_PAD_BUTTON_OPTIONS };
static const uint32_t EVERY_BUTTON[] = { UP, DOWN, LEFT, RIGHT, CROSS, CIRCLE, SQUARE, TRIANGLE, L1, R1, L3, R3, OPTIONS, 1, 0x100, 0x200,
                                         0x100000, 0x10000, L1 | R1, UP | LEFT, 1 | OPTIONS };

static void go(int tab) { while (ui.tab != tab) tap(R1); }
static void line(ControllersView::Line wanted) { for (int i = 0; ui.view.line != wanted; i++) { assert(i < 8); tap(DOWN); } }
static PadRow row() { return ui.view.rows(ui.cfg)[ui.view.selected_row()]; }
static void row(PadRow wanted) { for (int i = 0; row() != wanted; i++) { assert(i < 8); tap(DOWN); } }
static bool saved(const std::string& text) { return get(INI_FILE_PATH).find("\n" + text + "\n") != std::string::npos; }

// The original DualShock 4: the settings go to the plugin in the games, the payload is never asked
static const char DS4_INI[] = "/data/onefamily/dualshock4.ini", RELOAD[] = "/data/onefamily/onefamily.reload";
static OfDs4Config ds4_file() { OfDs4Config c; load_ds4_config(c); return c; }
#define TO(settings, name) (settings).to[of_ds4_button(name)]
static void test_dualshock() {
    sceKernelUnlink(RELOAD); sceKernelUnlink(LEARN);
    tap(SQUARE); assert(ui.view.page == ControllersView::LIST);

    // Buttons from its page. PS and Share belong to the PS4: the selection skips them
    line(ControllersView::DS4_LINE); tap(CROSS); assert(ui.view.page == ControllersView::DUALSHOCK && ui.view.ds4Card == 0); tap(DOWN); tap(DOWN);
    tap(CROSS); assert(ui.view.page == ControllersView::BUTTONS && ui.view.pad.type == "ds4" && ui.view.profile.changes() == 0);
    for (int i = 0; i < ACT_COUNT; i++) { tap(DOWN); assert(ui.view.row != ACT_PS && ui.view.row != ACT_SHARE); }
    for (int i = 0; i < ACT_COUNT; i++) { tap(UP); assert(ui.view.row != ACT_PS && ui.view.row != ACT_SHARE); }
    while (ui.view.row != ACT_R2) tap(DOWN);
    // Press the button you want: the app reads it. Every button is only an answer, the one that is still held too
    tap(CROSS); assert(ui.view.dialog == ControllersView::ASSIGN); frames(20); assert(ui.view.dialog == ControllersView::ASSIGN);
    s_pad[0].buttons = CIRCLE; frames(90); assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.page == ControllersView::BUTTONS);
    s_pad[0].buttons = 0; frames(5); assert(ui.view.page == ControllersView::BUTTONS && ui.view.profile.value(ACT_R2) == "Circle" && ui.view.profile.value(ACT_CIRCLE) == "R2");
    tap(CROSS); tap(UP); assert(ui.view.dialog == ControllersView::NO_DIALOG && !ui.toast.empty() && ui.view.profile.value(ACT_R2) == "Circle"); frames(20);
    tap(CROSS); frames(320); assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.profile.value(ACT_R2) == "Circle"); frames(20);
    tap(TRIANGLE); assert(!ui.view.profile.edited()); tap(CIRCLE); frames(40); assert(ui.view.page == ControllersView::DUALSHOCK && get(DS4_INI) == "<none>");

    // A broken R2: off with Left or Right. Saving offers to turn the changes on, "Not now" keeps the buttons
    tap(CROSS); while (ui.view.row != ACT_R2) tap(DOWN);
    while (ui.view.profile.value(ACT_R2) != "None") tap(RIGHT);
    tap(CIRCLE); assert(ui.view.page == ControllersView::DUALSHOCK && ui.view.dialog == ControllersView::TURN_ON); frames(30);
    tap(LEFT); tap(L1); tap(OPTIONS); assert(!s_exited && ui.view.dialog == ControllersView::TURN_ON);
    tap(CIRCLE); frames(30); assert(ui.view.page == ControllersView::DUALSHOCK && ui.view.dialog == ControllersView::NO_DIALOG);
    OfDs4Config c = ds4_file(); assert(!c.enabled && s_ds4_plugin == -1 && TO(c.s[0], "r2") == 0 && TO(c.s[0], "l2") == 0x100 && c.count == 1);

    // Turn on: not with gamepad_helper, and only when the plugin is in place
    tap(UP); tap(UP); s_helper = true; tap(RIGHT); assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.ds4Conflict); s_helper = false;
    tap(RIGHT); assert(ui.view.dialog == ControllersView::TURN_ON && !ui.view.ds4Conflict);
    s_plugin_fails = true; tap(CROSS); frames(30); assert(!ui.view.ds4.enabled && !ds4_file().enabled); s_plugin_fails = false;
    tap(RIGHT); tap(CROSS); frames(30); assert(ui.view.ds4.enabled && ds4_file().enabled && s_ds4_plugin == 1);

    // All users first. Then one user: the same values, and the first change makes them its own
    for (int i = 0; i < 3; i++) tap(DOWN);
    tap(LEFT); assert(ds4_file().s[0].left == 0); tap(RIGHT); tap(RIGHT); assert(ds4_file().s[0].left == 8);
    tap(UP); tap(UP); assert(ui.view.ds4Card == 1 && ui.view.ds4Users.size() == 4);
    tap(RIGHT); assert(ui.view.ds4_user_name() == "Name1" && !ui.view.ds4_own() && ui.view.ds4_settings().left == 8 && ds4_file().count == 1);
    tap(SQUARE); assert(ds4_file().count == 1);
    tap(RIGHT); assert(ui.view.ds4_user_name() == "User 3"); tap(RIGHT); tap(RIGHT); assert(ui.view.ds4_user_name() == "Name3"); tap(LEFT); tap(LEFT);
    for (int i = 0; i < 6; i++) tap(DOWN);
    assert(ui.view.ds4Card == 7); tap(LEFT); c = ds4_file();
    assert(c.count == 2 && c.s[1].user_id == 1 && c.s[1].vibration == 70 && c.s[1].left == 8 && TO(c.s[1], "r2") == 0 && c.s[0].vibration == 100);
    // Its buttons, opened from this page, go back to this page. All users does not change
    for (int i = 0; i < 5; i++) tap(UP);
    tap(CROSS); assert(ui.view.page == ControllersView::BUTTONS && ui.view.profile.value(ACT_R2) == "None");
    tap(SQUARE); tap(RIGHT); std::string cross = ui.view.profile.value(ACT_CROSS); assert(cross == "Circle" || cross != "Cross");
    tap(CIRCLE); frames(30); assert(ui.view.page == ControllersView::DUALSHOCK && ui.view.dialog == ControllersView::NO_DIALOG);
    c = ds4_file(); assert(TO(c.s[1], "r2") == 0x200 && TO(c.s[1], "cross") != CROSS && TO(c.s[0], "r2") == 0 && TO(c.s[0], "cross") == CROSS);

    // Test mode shows what a game gets, and the app still reads the real buttons
    tap(CROSS); tap(R3); assert(ui.view.testMode);
    s_pad[0].buttons = CROSS; frames(5); assert(ui.pad.buttons == TO(c.s[1], "cross")); s_pad[0].buttons = 0;
    s_pad[0].leftStick.x = 134; frames(3); assert(ui.pad.leftStick.x == 128); rest(0); frames(3);
    tap(R3, 0, 80); assert(!ui.view.testMode); s_pad[0].buttons = R1; frames(3); assert(ui.pad.buttons == R1); s_pad[0].buttons = 0; frames(3);
    tap(CIRCLE); frames(30);

    // Back to All users. A full disk changes nothing
    g_fail_write = true; tap(SQUARE); assert(ui.view.ds4_own()); tap(DOWN); tap(RIGHT); assert(ui.view.ds4_settings().left == 8); g_fail_write = false;
    tap(SQUARE); assert(!ui.view.ds4_own() && ds4_file().count == 1 && !ui.toast.empty());
    tap(CIRCLE); frames(40); assert(ui.view.page == ControllersView::LIST && ui.tab == TAB_CONTROLLERS && ui.view.cards[0].changes == 1);

    // Turn off: the settings stay. A controller that goes away closes the page
    tap(CROSS); assert(ui.view.page == ControllersView::DUALSHOCK && ui.view.ds4Card == 0);
    tap(LEFT); c = ds4_file(); assert(!c.enabled && s_ds4_plugin == 0 && c.s[0].left == 8);
    s_pad[0].connected = 0; frames(100); assert(ui.view.page == ControllersView::LIST && ui.view.cards.empty()); rest(0); frames(100);
    assert(ui.view.cards.size() == 1);
    // The payload was never involved
    assert(get(RELOAD) == "<none>" && get(LEARN) == "<none>");
}

// The Diagnostics tab: real checks, log and report. Starts and ends in the Controllers tab
static const DiagItem& check(int i) { return ui.diag.items[i]; }
static std::string report() {
    std::string text;
    assert(read_all("/data/onefamily/report.txt", text, 1 << 23));
    return text;
}
static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
// Mouse and keyboard: the settings go to the payload, which also answers which key was pressed
static const char KBM_INI[] = "/data/onefamily/kbm.ini";
static OfKbmConfig kbm_file() { OfKbmConfig c; of_kbm_parse(&c, get(KBM_INI).c_str()); return c; }
static void kbm_status(const char* more) { status(std::string("kbm_keyboard = 1\nkbm_mouse = 1\n") + more); frames(80); }
static void press_key(int key) {
    int id = 0, slot = 0;
    assert(sscanf(get(LEARN).c_str(), "%d %d", &id, &slot) == 2 && slot == OF_KBM_LEARN_SLOT);
    sceKernelUnlink(LEARN);
    put("/data/onefamily/onefamily.learned", std::to_string(id) + " " + std::to_string(key) + "\n");
    frames(30);
}
static void test_kbm() {
    const std::string old = get("/data/onefamily/onefamily.status");
    kbm_status("");
    // No controller of OneFamily: four lines. With one it comes first, and the lines for the beginning are gone
    line(ControllersView::CONNECT_LINE); for (int i : { ControllersView::KBM_LINE, ControllersView::DS4_LINE, ControllersView::HELP_LINE, ControllersView::CONNECT_LINE }) { tap(DOWN); assert(ui.view.line == i); }
    tap(UP); assert(ui.view.line == ControllersView::HELP_LINE && ui.view.first_time());
    tap(DOWN); assert(ui.view.line == ControllersView::CONNECT_LINE);
    status(xbox(1)); frames(80); assert(ui.view.line == ControllersView::PADS && !ui.view.first_time() && !ui.view.cards.back().native);
    tap(UP); assert(ui.view.line == ControllersView::KBM_LINE); tap(UP); assert(ui.view.line == ControllersView::CONNECT_LINE); tap(UP); assert(ui.view.line == ControllersView::PADS);
    kbm_status(""); assert(ui.view.first_time() && ui.view.line == ControllersView::CONNECT_LINE);
    // "It does not connect?" opens Diagnostics, and the next tab is the one after it
    line(ControllersView::HELP_LINE); tap(CROSS); assert(ui.tab == TAB_DIAGNOSTICS && !ui.tester.fromPage); go(TAB_CONTROLLERS);
    line(ControllersView::KBM_LINE); tap(SQUARE); tap(TRIANGLE); assert(ui.view.line == ControllersView::KBM_LINE && ui.view.page == ControllersView::LIST && get(VIBE) == "<none>");
    tap(CROSS); assert(ui.view.page == ControllersView::KBM && !ui.view.kbm.cfg.enabled);

    // On only after the question
    tap(RIGHT); assert(ui.view.dialog == ControllersView::TURN_ON); frames(30); tap(CIRCLE); frames(30);
    assert(ui.view.page == ControllersView::KBM && ui.view.dialog == ControllersView::NO_DIALOG && get(KBM_INI) == "<none>");
    sceKernelUnlink(RELOAD); tap(RIGHT); frames(30); tap(CROSS); frames(30);
    assert(ui.view.kbm.cfg.enabled && kbm_file().enabled && get(RELOAD) != "<none>" && !ui.toast.empty());

    // Every setting changes, stays within its limits and is in the file
    tap(DOWN); tap(DOWN); for (int i = 0; i < 15; i++) tap(RIGHT); assert(kbm_file().speed == 20); for (int i = 0; i < 25; i++) tap(LEFT); assert(kbm_file().speed == 1); tap(RIGHT);
    tap(DOWN); for (int i = 0; i < 20; i++) tap(LEFT); assert(kbm_file().aim == 25);
    tap(DOWN); tap(RIGHT); assert(kbm_file().invert == 1); tap(DOWN); for (int i = 0; i < 10; i++) tap(RIGHT); assert(kbm_file().deadzone == 40);
    tap(DOWN); tap(RIGHT); assert(kbm_file().smoothing == 1); tap(DOWN); tap(LEFT); assert(kbm_file().aim_toggle == 1 && kbm_file().speed == 2);
    tap(DOWN); tap(DOWN);

    // Keys: only with a keyboard that OneFamily reads, no player is needed
    tap(CROSS); assert(ui.view.page == ControllersView::KEYS); tap(CROSS); frames(5); assert(ui.view.dialog == ControllersView::NO_DIALOG && !ui.toast.empty());
    kbm_status("kbm_ready = 1\n");
    for (int i = 0; i < 9; i++) tap(DOWN); assert(ui.view.kbm.row == KBM_CROSS);
    tap(CROSS); assert(ui.view.dialog == ControllersView::ASSIGN); frames(30); press_key(0x08);     // E: R1 gets the old key
    assert(ui.view.dialog == ControllersView::NO_DIALOG && kbm_file().key[KBM_CROSS] == 0x08 && kbm_file().key[KBM_R1] == 0x2C);
    tap(CROSS); frames(30); press_key(0x65); assert(kbm_file().key[KBM_CROSS] == 0x08 && !ui.toast.empty());                     // a key without a name
    tap(CROSS); frames(30); tap(CIRCLE); frames(30); assert(ui.view.page == ControllersView::KEYS && ui.view.dialog == ControllersView::NO_DIALOG);
    int id = 0, slot = -1; assert(sscanf(get(LEARN).c_str(), "%d %d", &id, &slot) == 2 && slot == 0); sceKernelUnlink(LEARN);
    tap(CROSS); frames(520); assert(ui.view.dialog == ControllersView::NO_DIALOG && kbm_file().key[KBM_CROSS] == 0x08); sceKernelUnlink(LEARN);
    tap(TRIANGLE); assert(kbm_file().key[KBM_CROSS] == 0); tap(SQUARE); assert(kbm_file().key[KBM_CROSS] == 0x2C && kbm_file().key[KBM_R1] == 0x08 && kbm_file().aim == 25);
    for (int i = 0; i < 3; i++) tap(RIGHT); assert(ui.view.kbm.row == KBM_ACTIONS - 1 || ui.view.kbm.row / 9 == 2); tap(LEFT); tap(LEFT); tap(LEFT); assert(ui.view.kbm.row < 9);
    tap(CIRCLE); assert(ui.view.page == ControllersView::KBM);

    // Try the aim: no button does anything else, the right stick aims
    tap(R3); assert(ui.view.testMode); const std::string before = get(KBM_INI);
    for (size_t i = 0; i < sizeof(EVERY_BUTTON) / sizeof(EVERY_BUTTON[0]); i++) if (!(EVERY_BUTTON[i] & R3)) tap(EVERY_BUTTON[i]);
    assert(ui.view.testMode && ui.tab == TAB_CONTROLLERS && ui.view.page == ControllersView::KBM && get(KBM_INI) == before && !s_exited);
    float yaw = ui.view.kbm.yaw; s_pad[0].rightStick.x = 255; frames(30); rest(0); frames(3); assert(ui.view.kbm.yaw > yaw + 100);
    while (ui.view.kbm.yaw > ui.view.kbm.targetYaw + 1) { s_pad[0].rightStick.x = 60; frames(1); } rest(0); frames(2);
    while (ui.view.kbm.pitch < ui.view.kbm.targetPitch - 1) { s_pad[0].rightStick.y = 190; frames(1); } rest(0); frames(2);
    s_pad[0].analogButtons.r2 = 255; frames(20); assert(ui.view.kbm.hits == 1); rest(0); frames(5);
    s_pad[0].buttons = R3; frames(80); s_pad[0].buttons = 0; frames(5); assert(!ui.view.testMode && ui.view.page == ControllersView::KBM);

    // The keyboard goes away: the page stays. Off again, without a question
    kbm_status("kbm_ready = 1\nkbm_slot = 3\nkbm_player = 3\n"); assert(ui.view.status.kbm.slot == 3); status(""); frames(80); assert(ui.view.page == ControllersView::KBM);
    while (ui.view.kbm.card) tap(UP); tap(LEFT); assert(!kbm_file().enabled && ui.view.dialog == ControllersView::NO_DIALOG);
    tap(CIRCLE); assert(ui.view.page == ControllersView::LIST && ui.view.line == ControllersView::KBM_LINE && !s_exited); tap(DOWN);
    sceKernelUnlink(KBM_INI); sceKernelUnlink(OF_KBM_USER_FILE); sceKernelUnlink("/data/onefamily/onefamily.learned"); sceKernelUnlink(RELOAD);
    put("/data/onefamily/onefamily.status", old == "<none>" ? "" : old); frames(80);
}

// Connect by Bluetooth, from its line in the Controllers page. The payload answers in its status file
static const char SEARCH[] = "/data/onefamily/onefamily.blesearch";
static const char REPORT[] = "/data/onefamily/report.txt";
static int s_both, s_more = 1;      // what the payload says about the brands
static std::string brands(int more) { return "more_setting = " + std::to_string(more) + "\nmore_bluetooth = " + std::to_string(more ? s_more : 0) + "\nbluetooth_both = " + std::to_string(s_both) + "\n"; }
static void ble(const char* fields) { put("/data/onefamily/onefamily.status", "format = 2\nfw_bcd = 0x0900\nbluetooth_ready = 1\nble_stopped = 0\n" + brands(ui.cfg.more_bluetooth) + fields + xbox(1) + "end = 1\n"); frames(25); }
static bool shown(SearchView::Page page) { return ui.view.page == ControllersView::CONNECT && ui.view.search.page == page; }
static bool in_list() { return ui.view.page == ControllersView::LIST && ui.view.line == ControllersView::CONNECT_LINE && ui.view.search.page == SearchView::CLOSED && !s_exited; }
static void choose(int kind) { line(ControllersView::CONNECT_LINE); tap(CROSS); assert(shown(SearchView::CHOOSE)); while (ui.view.search.kind != kind) tap(DOWN); }
static void enter() { choose(SearchView::XBOX); tap(CROSS); }
static void leave() { tap(CIRCLE); assert(in_list()); frames(35); } // for a moment no button is a command
static void back() { tap(CIRCLE); assert(shown(SearchView::CHOOSE)); leave(); }

static void set_brand(int more) { // from an earlier day
    ConfigManager file; file.load(); file.getConfig().more_bluetooth = more; file.save();
    s_cfg->more_bluetooth = more; frames(2); assert(ui.cfg.more_bluetooth == more && in_list());
}

// Connection of a controller that the search found
static void test_connection(const SearchView& v) {
    #define FOUND "ble_seconds = 9\nble_pad = 1 Gamepad\nble_pick = 0\nble_pad = 3 Xbox Wireless Controller\nble_pick = 7\n"
    #define LINK(step, error) ble("ble_state = 2\nble_id = 7\nble_pad = 3 Xbox Wireless Controller\nble_pick = 7\nble_link = " #step "\nble_link_error = " #error "\nble_seconds = 21\n")
    assert(in_list() && ui.cfg.more_bluetooth == 0);
    ble("ble_state = 0\nble_id = 5\n"); enter(); assert(shown(SearchView::READY)); tap(CROSS); assert(get(SEARCH) == "6 start\n");

    // Found while it searches: the Xbox is selected, but a Cross meant for "Stop" in that moment does nothing
    put("/data/onefamily/onefamily.status", std::string("format = 2\nfw_bcd = 0x0900\nble_state = 1\nble_id = 6\n" FOUND) + xbox(1) + "end = 1\n");
    for (int i = 0; i < 60 && v.pads.empty(); i++) frames(1); assert(v.row == 1 && v.can_connect()); sceKernelUnlink(SEARCH); tap(CROSS); assert(shown(SearchView::SEARCHING) && !v.link.step && get(SEARCH) == "<none>");
    tap(UP); frames(30); assert(v.row == 0 && !v.can_connect()); tap(UP); assert(v.row == 0); tap(DOWN); tap(DOWN); assert(v.row == 1);
    ble("ble_state = 1\nble_id = 6\nble_pad = 1 Gamepad\nble_pick = 0\nble_pad = 2 Xbox Wireless Controller\nble_pick = 3\nble_pad = 3 Xbox Wireless Controller\nble_pick = 7\n"); assert(v.row == 2 && v.pads[2].pick == 7); // the same one
    tap(TRIANGLE); assert(get(SEARCH) == "6 stop\n" && !v.link.step); frames(60);

    // The setting is saved before the payload is asked
    sceKernelUnlink(RELOAD); tap(CROSS); assert(v.link.step == 1 && v.link.runs() && v.link.name == "Xbox Wireless Controller" && get(SEARCH) == "7 connect 7\n");
    assert(ui.cfg.more_bluetooth == 4 && get(INI_FILE_PATH).find("more_bluetooth = 4\n") != std::string::npos && get(RELOAD) != "<none>");
    sceKernelUnlink(SEARCH); tap(CROSS); tap(TRIANGLE); tap(SQUARE); tap(DOWN); tap(OPTIONS); tap(R1); tap(L1); assert(!s_exited && ui.tab == TAB_CONTROLLERS && v.link.step == 1 && get(SEARCH) == "<none>");
    LINK(1, 0); assert(v.link.seconds == 21); LINK(2, 0); assert(v.link.step == 2); LINK(3, 0); assert(v.link.step == 3 && v.link.runs()); frames(400); assert(v.link.runs());
    ble(("ble_state = 2\nble_id = 7\nble_link = 4\nble_link_error = 0\nble_player = 2\nble_unsaved = 1\n" + xbox(4) + xbox(2)).c_str()); assert(v.link.step == LinkView::DONE && v.link.player == 2 && v.link.unsaved && !v.link.runs());
    // It worked: no report, and Circle shows the controllers
    sceKernelUnlink(REPORT); tap(CROSS); tap(SQUARE); assert(v.link.step == LinkView::DONE && get(SEARCH) == "<none>" && get(REPORT) == "<none>");
    tap(CIRCLE); assert(ui.view.page == ControllersView::LIST && ui.view.line == ControllersView::PADS && ui.view.selected == 1 && !v.link.step && get(SEARCH) == "<none>"); frames(35); line(ControllersView::CONNECT_LINE);

    // Try again after an error, cancel, no answer. A report only for what the user cannot solve
    #define SEARCH_AGAIN() do { ble("ble_state = 0\nble_id = 5\n"); enter(); tap(CROSS); ble("ble_state = 2\nble_id = 6\n" FOUND); assert(shown(SearchView::FINISHED) && v.can_connect()); } while (0)
    SEARCH_AGAIN(); tap(CROSS); assert(v.link.step == 1 && get(SEARCH) == "7 connect 7\n"); tap(CIRCLE); assert(!v.link.step && shown(SearchView::FINISHED) && get(SEARCH) == "7 stop\n");
    ble("ble_state = 2\nble_id = 6\n"); tap(CROSS); assert(get(SEARCH) == "7 connect 7\n"); LINK(1, 3); assert(v.link.error == 3 && !v.link.runs()); tap(SQUARE); assert(get(REPORT) == "<none>");
    LINK(1, 5); sceKernelUnlink(SEARCH); tap(CROSS); assert(v.link.step == 1 && !v.link.error && get(SEARCH) == "8 connect 7\n"); frames(320); assert(v.link.error == LinkView::NO_PAYLOAD); tap(CIRCLE); assert(shown(SearchView::FINISHED));
    ble("ble_state = 2\nble_id = 6\n"); tap(CROSS); LINK(1, 5); assert(v.link.error == 5); tap(SQUARE); assert(has(ui.toast, "Report ready") && has(report(), "ble_link_error = 5") && v.link.error == 5 && ui.tab == TAB_CONTROLLERS); tap(CIRCLE);
    tap(TRIANGLE); assert(shown(SearchView::SEARCHING) && v.pads.empty()); back();
    // Another brand is on: the page says that it stops
    static const char* const BRANDS[] = { "", "Nintendo", "Nintendo", "Older Xbox One" };
    for (int more = 3; more >= 0; more--) {
        set_brand(more);
        ble("ble_state = 0\nble_id = 0\n"); enter(); frames(2); assert(shown(SearchView::READY) && v.otherBrand == BRANDS[more]); tap(CROSS); assert(v.otherBrand == BRANDS[more]); back();
    }
}
// Which controller do you want to connect? The brand is set by the page
static std::string switch_pad(const char* type, int slot) { return std::string("[pad]\nslot = ") + std::to_string(slot) + "\nplayer = 2\ntype = " + type + "\nname = Switch Pro Controller\nvid = 0x057E\npid = 0x2009\nbluetooth = 1\n"; }
static std::string dualsense_pad(int pid, int silent) { char t[200]; snprintf(t, sizeof(t), "[pad]\nslot = 3\nplayer = 3\ntype = dualsense\nname = DualSense\nvid = 0x054C\npid = 0x%04X\nbluetooth = 1\nsilent = %d\n", pid, silent); return t; }
static void test_choose(const SearchView& v) {
    const GuideView& g = v.guide;
    #define IDLE "ble_state = 0\nble_id = 0\n"
    // Every kind, from every setting: what is set then, what the page says before. Simple is a choice of the user, it is not lost in the other mode
    static const int OWN[] = { 0, 0, 4, 1, 3 };
    static const char* const NAME[] = { "", "Nintendo", "Nintendo", "Older Xbox One", "Xbox", "" };
    for (s_both = -1; s_both <= 1; s_both++) for (int kind = SearchView::XBOX; kind < SearchView::KINDS; kind++) for (int now = 0; now <= 5; now++) {
        set_brand(now); ble(IDLE); choose(kind); frames(2);
        const bool same = now == 5 || now == OWN[kind] || (now == 2 && OWN[kind] == 1), add = !same && now && now != 2 && s_both == 1;
        const int want = same ? now : add ? 5 : OWN[kind];
        assert(v.otherBrand == (same || add ? "" : NAME[now]) && v.addsTo == (add ? NAME[now] : "") && v.used[kind] == same && !v.used[SearchView::EDGE]);
        sceKernelUnlink(RELOAD); tap(CROSS);
        if (kind == SearchView::XBOX) { assert(shown(SearchView::READY) && ui.cfg.more_bluetooth == now && get(RELOAD) == "<none>"); back(); continue; } // only with the connection
        assert(shown(SearchView::GUIDE) && g.step == (same ? 2 : 1) && ui.cfg.more_bluetooth == want && (get(RELOAD) != "<none>") == (want != now) && get(INI_FILE_PATH).find("more_bluetooth = " + std::to_string(want) + "\n") != std::string::npos);
        ble(IDLE); assert(g.step == 2 && !g.error); back(); assert(ui.cfg.more_bluetooth == want);
    }
    // The state of the setting before does not count. Then pairing, one Joy-Con that waits, buttons
    s_both = 1; set_brand(4); ble(IDLE); choose(SearchView::SWITCH); tap(CROSS); frames(60); assert(ui.cfg.more_bluetooth == 5 && g.step == 1 && !g.error); // the file still says 4
    ble(IDLE); assert(g.step == 2); frames(700); assert(g.step == 2 && !g.error); tap(CROSS); tap(SQUARE); tap(TRIANGLE); tap(OPTIONS); tap(R1); tap(L1); tap(DOWN); assert(g.step == 2 && !s_exited && ui.tab == TAB_CONTROLLERS);
    ble((IDLE + switch_pad("joycon_wait", 0)).c_str()); assert(g.step == 3 && g.grip); ble((IDLE + switch_pad("switch_pro", 2)).c_str()); assert(g.step == GuideView::DONE && g.player == 2 && g.name == "Switch Pro Controller");
    sceKernelUnlink(REPORT); tap(CROSS); tap(SQUARE); assert(g.step == GuideView::DONE && get(REPORT) == "<none>");
    tap(CIRCLE); assert(ui.view.page == ControllersView::LIST && ui.view.line == ControllersView::PADS && v.page == SearchView::CLOSED && ui.cfg.more_bluetooth == 5); frames(35); while (!in_list()) tap(DOWN);
    // One that is already there is not the new one
    ble((IDLE + switch_pad("switch_pro", 2)).c_str()); choose(SearchView::SWITCH); tap(CROSS); frames(60); assert(g.step == 2);
    ble((IDLE + switch_pad("switch_pro", 2) + switch_pad("switch_pro", 4)).c_str()); assert(g.step == GuideView::DONE); tap(CIRCLE); frames(35); while (!in_list()) tap(DOWN);

    // Together it does not work: Cross uses only the new one, Circle brings back the one before
    for (int again = 0; again < 2; again++) {
        s_both = 1; s_more = 1; set_brand(1); ble(IDLE); choose(SearchView::OLD_XBOX); tap(CROSS); assert(ui.cfg.more_bluetooth == 5);
        s_both = 0; s_more = 4; ble(IDLE); assert(g.error == GuideView::FAILED && g.together && g.step == 1); sceKernelUnlink(RELOAD);
        if (again) { tap(CROSS); assert(ui.cfg.more_bluetooth == 3 && g.step == 1 && !g.error && get(RELOAD) != "<none>"); s_more = 1; ble(IDLE); assert(g.step == 2); back(); assert(ui.cfg.more_bluetooth == 3); }
        else { tap(CIRCLE); assert(ui.cfg.more_bluetooth == 1 && get(RELOAD) != "<none>" && shown(SearchView::CHOOSE)); leave(); }
    }
    // The same while an Xbox connects
    s_both = s_more = 1; set_brand(1); ble(IDLE); enter(); tap(CROSS); ble("ble_state = 2\nble_id = 1\nble_pad = 3 Xbox Wireless Controller\nble_pick = 7\n"); assert(v.can_connect() && v.addsTo == "Nintendo" && v.otherBrand.empty());
    tap(CROSS); assert(ui.cfg.more_bluetooth == 5 && v.link.step == 1); s_both = 0; s_more = 2;
    ble("ble_state = 2\nble_id = 2\nble_pad = 3 Xbox Wireless Controller\nble_pick = 7\nble_link = 1\nble_link_error = 1\n"); assert(v.link.error == 1 && v.link.alone);
    tap(CROSS); assert(ui.cfg.more_bluetooth == 4 && v.link.step == 1 && !v.link.error && !v.link.alone); tap(CIRCLE); back(); s_more = 1;

    // Not on this PS4, off after a crash, no answer, an older payload, firmware 8.52, no payload
    for (int state = 2; state <= 4; state++) {
        set_brand(0); s_more = 1; s_both = 0; ble(IDLE); choose(SearchView::SWITCH); tap(CROSS); s_more = state; ble(IDLE); assert((int)g.error == state - 1 && !g.together && ui.cfg.more_bluetooth == 1);
        sceKernelUnlink(REPORT); tap(CROSS); assert(g.error); tap(SQUARE); assert(get(REPORT) != "<none>"); back(); assert(ui.cfg.more_bluetooth == 0);
    }
    s_more = 1; ble(IDLE); choose(SearchView::SWITCH); tap(CROSS); frames(320); assert(g.error == GuideView::NO_PAYLOAD); tap(CROSS); assert(!g.error && g.step == 1); ble(IDLE); assert(g.step == 2); back();
    status(xbox(1)); frames(25); for (int kind = SearchView::XBOX; kind < SearchView::KINDS; kind++) { choose(kind); tap(CROSS); assert(shown(SearchView::CANNOT)); tap(DOWN); assert(shown(SearchView::CHOOSE)); leave(); }
    // Below 9.00: only if the payload found what it needs. An older payload does not say it
    ble("fw_bcd = 0x0505\nble_state = 0\nlow_energy = 1\n"); enter(); assert(shown(SearchView::READY)); back();
    ble("fw_bcd = 0x0852\nble_state = 0\n"); enter(); assert(shown(SearchView::CANNOT) && has(v.title, "Restart")); back();
    ble("fw_bcd = 0x0852\nble_state = 0\nlow_energy = 0\n"); enter(); assert(shown(SearchView::CANNOT) && has(v.text, "did not find")); tap(CROSS); assert(shown(SearchView::CANNOT)); back();

    // The DualSense needs no setting. The Edge turns its own on
    ble(IDLE); choose(SearchView::DUALSENSE); sceKernelUnlink(RELOAD); tap(CROSS); frames(3); assert(g.step == 2 && !g.cable && get(RELOAD) == "<none>"); ble((IDLE + dualsense_pad(0x0DF2, 0)).c_str()); assert(g.step == 2);
    ble((IDLE + dualsense_pad(0x0CE6, 2)).c_str()); assert(g.step == 3 && g.silent); ble(IDLE); assert(g.step == 2); ble((IDLE + switch_pad("switch_pro", 2) + dualsense_pad(0x0CE6, 0)).c_str()); assert(g.step == GuideView::DONE && g.player == 3); tap(CIRCLE); frames(35); assert(ui.view.line == ControllersView::PADS && ui.view.selected == 1); while (!in_list()) tap(DOWN);
    ble(IDLE "cable_pairing = 1\n"); choose(SearchView::DUALSENSE); tap(CROSS); frames(3); assert(g.cable); back(); ble(IDLE "bluetooth_ready = 0\n"); choose(SearchView::DUALSENSE); tap(CROSS); frames(3); assert(g.error == GuideView::NO_BLUETOOTH); back();
    const int edge = ui.cfg.dualsense_edge; ui.cfg.dualsense_edge = 0;
    ble(IDLE "dualsense_edge = 0\n"); choose(SearchView::EDGE); tap(CROSS); frames(3); assert(ui.cfg.dualsense_edge == 1 && get(RELOAD) != "<none>" && g.step == 1); ble(IDLE "dualsense_edge = 1\n"); assert(g.step == 2);
    ble((IDLE "dualsense_edge = 1\n" + dualsense_pad(0x0DF2, 0)).c_str()); assert(g.step == GuideView::DONE); tap(CIRCLE); frames(35); while (!in_list()) tap(DOWN); ui.cfg.dualsense_edge = edge;

    // Square turns a kind off. What is set is off at once, but the ones that are connected need a second Square
    static const int AFTER[] = { 0, 0, 1, 4, 1 };                                      // from both brands: what stays on
    for (int kind = SearchView::XBOX; kind < SearchView::KINDS; kind++) for (int now = 0; now <= 5; now++) {
        const bool on = now == 5 || now == OWN[kind] || (now == 2 && OWN[kind] == 1);
        set_brand(now); ble(IDLE); choose(kind); assert(v.set[kind] == on); sceKernelUnlink(RELOAD); ui.toast.clear(); tap(SQUARE);
        const int left = !on ? now : now == 5 ? AFTER[kind] : 0;
        assert(ui.cfg.more_bluetooth == left && (get(RELOAD) != "<none>") == on && saved("more_bluetooth = " + std::to_string(left)) && !v.set[kind] && (!on || has(ui.toast, "Turned off")) && shown(SearchView::CHOOSE));
        leave();
    }
    const std::string one = IDLE + switch_pad("switch_pro", 2);
    set_brand(1); ble(one.c_str()); choose(SearchView::SWITCH); tap(SQUARE); assert(ui.cfg.more_bluetooth == 1 && has(ui.toast, "again"));
    tap(DOWN); tap(UP); tap(SQUARE); assert(ui.cfg.more_bluetooth == 1); frames(260); tap(SQUARE); assert(ui.cfg.more_bluetooth == 1);      // another row, or too late: asks again
    tap(CROSS); frames(3); tap(CIRCLE); assert(shown(SearchView::CHOOSE)); tap(SQUARE); assert(ui.cfg.more_bluetooth == 1); tap(SQUARE); assert(ui.cfg.more_bluetooth == 0 && !v.set[SearchView::SWITCH]); leave();
    // Does not work on this PS4: said in the list, and it can be turned off
    set_brand(4); s_more = 2; ble(IDLE); choose(SearchView::XBOX); assert(v.trouble[SearchView::XBOX] && !v.trouble[SearchView::SWITCH] && !v.used[SearchView::XBOX]); tap(SQUARE); assert(ui.cfg.more_bluetooth == 0 && !v.trouble[SearchView::XBOX]); leave(); s_more = 1;
    // The Edge has its own setting. For a DualSense it is about the cable
    s_cfg->dualsense_edge = 1; ble(IDLE "dualsense_edge = 1\n"); choose(SearchView::EDGE); assert(v.set[SearchView::EDGE]); tap(SQUARE); assert(ui.cfg.dualsense_edge == 0 && saved("dualsense_edge = 0") && !v.set[SearchView::EDGE]);
    tap(SQUARE); assert(ui.cfg.dualsense_edge == 0); tap(UP); assert(v.kind == SearchView::DUALSENSE && v.cablePairs);
    tap(SQUARE); assert(ui.cfg.ds_usb_pair == 0 && saved("dualsense_usb_pair = 0") && !v.cablePairs); tap(SQUARE); assert(ui.cfg.ds_usb_pair == 1 && v.cablePairs); leave();
    set_brand(0); s_both = 0;
}
static void test_search() {
    const std::string old = get("/data/onefamily/onefamily.status");
    const SearchView& v = ui.view.search;
    sceKernelUnlink(SEARCH); sceKernelUnlink(REPORT);
    // Without the payload, then with an older one that does not know it
    while (ui.view.line != ControllersView::CONNECT_LINE) tap(DOWN); assert(in_list());
    ble(""); enter(); assert(shown(SearchView::CANNOT) && v.title == "Restart the PS4"); tap(CROSS); tap(SQUARE); assert(shown(SearchView::CANNOT) && get(SEARCH) == "<none>" && get(REPORT) == "<none>");
    tap(OPTIONS); tap(R1); tap(L1); assert(!s_exited && ui.tab == TAB_CONTROLLERS); back();

    // Nothing is asked until Cross. Circle leaves
    ble("ble_state = 0\nble_id = 0\n"); enter(); assert(shown(SearchView::READY) && !v.stopped && get(SEARCH) == "<none>");
    tap(TRIANGLE); tap(SQUARE); tap(DOWN); assert(shown(SearchView::READY) && get(SEARCH) == "<none>"); back(); assert(get(SEARCH) == "<none>");

    enter(); tap(CROSS); assert(shown(SearchView::SEARCHING) && get(SEARCH) == "1 start\n" && v.seconds == 30); sceKernelUnlink(SEARCH);
    ble("ble_state = 1\nble_id = 1\nble_seconds = 18\nble_others = 6\nble_pad = 3 Xbox Wireless Controller\nble_pick = 0\nble_pad = 0\nble_pad = 1 Gamepad = X\n");
    assert(shown(SearchView::SEARCHING) && v.seconds == 18 && v.pads.size() == 3 && v.pads[0].name == "Xbox Wireless Controller" && v.pads[0].signal == 3 && !v.can_connect());
    assert(v.pads[1].name == "Unknown controller" && v.pads[1].signal == 0 && v.pads[2].name == "Gamepad = X" && v.others == 6);
    tap(CROSS); assert(get(SEARCH) == "1 stop\n" && shown(SearchView::SEARCHING));
    ble("ble_state = 2\nble_id = 1\nble_seconds = 0\nble_others = 1\nble_pad = 3 Xbox Wireless Controller\n");
    assert(shown(SearchView::FINISHED) && v.pads.size() == 1 && v.others == 1);
    frames(400); assert(shown(SearchView::FINISHED)); tap(SQUARE); assert(get(REPORT) == "<none>");

    // Again: the old result does not count. Circle also stops it
    sceKernelUnlink(SEARCH); tap(CROSS); assert(shown(SearchView::SEARCHING) && v.pads.empty() && get(SEARCH) == "2 start\n"); frames(30); assert(shown(SearchView::SEARCHING));
    tap(CROSS); assert(shown(SearchView::READY) && get(SEARCH) == "2 stop\n"); tap(CROSS); assert(get(SEARCH) == "2 start\n");
    ble("ble_state = 1\nble_id = 2\nble_seconds = 29\n"); back(); assert(get(SEARCH) == "2 stop\n");

    // Every other answer. A report only when it should have worked
    for (int state = 3; state <= 6; state++) {
        ble("ble_state = 0\nble_id = 5\n"); enter(); tap(CROSS); assert(get(SEARCH) == "6 start\n");
        ble(("ble_state = " + std::to_string(state) + "\nble_id = 6\n").c_str()); assert(shown(SearchView::NOT_POSSIBLE) && !v.title.empty() && !v.text.empty() && v.report == (state != 4));
        sceKernelUnlink(REPORT); tap(SQUARE); assert((get(REPORT) != "<none>") == (state != 4) && (state == 4 || has(ui.toast, "Report ready"))); back();
    }
    ble("ble_state = 0\nble_id = 5\n"); enter(); tap(CROSS); frames(320); assert(shown(SearchView::NOT_POSSIBLE) && v.title == "No answer"); back();
    ble("ble_state = 0\nble_id = 0\nble_stopped = 1\n"); enter(); assert(shown(SearchView::READY) && v.stopped); back();
    test_connection(v);
    test_choose(v);
    sceKernelUnlink(SEARCH); put("/data/onefamily/onefamily.status", old); frames(40);
}

static void test_diagnostics() {
    static const char LOG[] = "/data/onefamily/onefamily.log";
    const std::string old = get("/data/onefamily/onefamily.status");
    sceKernelUnlink(LOG);
    status(xbox(1)); frames(30);
    go(TAB_DIAGNOSTICS); frames(10); assert(ui.tab == TAB_DIAGNOSTICS && ui.diag.items.size() == DiagnosticsView::CHECKS && ui.diag.row == 0);
    assert(check(0).state == DIAG_OK && check(1).state == DIAG_OK && check(3).state == DIAG_OFF && check(4).state == DIAG_OK && check(6).value == "No log");
    tap(CIRCLE); assert(!s_exited && ui.tab == TAB_DIAGNOSTICS);
    tap(UP); assert(ui.diag.row == 6); tap(DOWN); assert(ui.diag.row == 0);
    tap(TRIANGLE); assert(ui.diag.log && ui.diag.lines.empty()); tap(DOWN); tap(R1); tap(SQUARE); assert(ui.diag.lines.empty()); tap(CIRCLE); assert(!ui.diag.log);

    // The names of the users and the Bluetooth addresses never reach the screen or the report. Other numbers do.
    std::string log = "[INFO] [0.000] === OneFamily Daemon ===\n";
    for (int i = 1; i < 300; i++) log += "[INFO] [" + std::to_string(i / 10) + ".000] line " + std::to_string(i) + "\n";
    log += "[INFO] [29.950] DualSense BT: event 0x18 [18000000E60C4C05E4D3C251ABA00000]\n[INFO] [29.960] DualSense BT: event 0x10 [10000000C40000006655443322110300]\n";
    log += "[INFO] [30.000] sceMbusBindDeviceWithUserId(slot=0, handle=0x2010500, user=0x10000001, player=1, name='Secret'Name') = 0x00000000\n"
           "[INFO] [30.100] Virtual DS4 left for native shell assignment (mode=1, slot=1, active User='SecretOld', id=0x10000001)\n"
           "[INFO] [30.200] controller_connected: DualSense BT 0xA0AB51C2D3E4 (Slot 2, Player 2)\n"
           "[INFO] [30.300] DualSense BT (0x1FE2AABBCC): link state: flags=0x00000001, time=0x1234567890A, request=0x1\n"
           "[INFO] [30.400] Device 0x045E:0x0B12 iManufacturer='Microsoft'\n"
           "[WARN] [100.500] DualSense BT (0xA0AB51C2D3E4): no input for 3 s (reports=2) \xE2\x80\x94 end\n"
           "[WARN] half a li";
    put(LOG, log);
    status(xbox(1) + "[pad]\nslot = 2\nplayer = 2\nuser_id = 0x10000002\nuser = SecretUser\ntype = dualsense\nname = DualSense\nvid = 0x054C\npid = 0x0CE6\nbluetooth = 1\nsilent = 1\nextended = 1\n");
    put("/data/onefamily/onefamily.prev.log", "[INFO] [1.000] name='SecretPrev') and 0xA0AB51C2D3E4\n");
    mkdir("/data/onefamily/controllers", 0777); put(XBOX_INI, "[remap]\ncross = circle\n");
    mkdir("/data/GoldHEN", 0777); put("/data/GoldHEN/plugins.ini", "[default]\n/data/GoldHEN/plugins/a.prx\n[CUSA12345]\n/data/GoldHEN/plugins/b.prx\n");
    s_checks = 0; tap(SQUARE); assert(s_checks == 1); frames(60);
    assert(check(3).state == DIAG_BAD && check(3).value == "Connected, no buttons" && !check(3).todo.empty() && check(4).value == "2 connected");
    assert(check(6).state == DIAG_NOTE && check(6).value == "1 warning" && has(check(6).found, "1 minute ago: a DualSense"));

    tap(TRIANGLE); assert(ui.diag.log && ui.diag.logTotal == 308 && ui.diag.logFirst == 290 && ui.diag.lines.size() == 18);
    assert(has(ui.diag.lines[10].text, "event 0x18 [18000000E60C4C05 address 1]") && has(ui.diag.lines[11].text, "event 0x10 [10000000C4000000 address 2]")); // the same as in the lines below
    assert(ui.diag.lines[17].level == 'W' && ui.diag.lines[17].time == "100.500" && ui.diag.lines[17].text == "DualSense BT (address 1): no input for 3 s (reports=2) - end");
    assert(has(ui.diag.lines[12].text, "name='hidden') = 0x00000000") && has(ui.diag.lines[13].text, "User='hidden'") && has(ui.diag.lines[14].text, "BT address 1 (Slot"));
    assert(has(ui.diag.lines[15].text, "(address 3): link state: flags=0x00000001, time=0x1234567890A") && has(ui.diag.lines[16].text, "'Microsoft'"));
    tap(OPTIONS); tap(DOWN); assert(!s_exited && ui.tab == TAB_DIAGNOSTICS && ui.diag.logFirst == 290);
    tap(UP); assert(ui.diag.logFirst == 287); tap(L1); assert(ui.diag.logFirst == 270 && ui.tab == TAB_DIAGNOSTICS); tap(R1); assert(ui.diag.logFirst == 287); tap(R1);
    for (int i = 0; i < 20; i++) tap(RIGHT);
    assert(ui.diag.lines[17].text.empty()); for (int i = 0; i < 20; i++) tap(LEFT); assert(ui.diag.lines[17].text.size() > 40);
    s_pad[0].buttons = UP; frames(300); assert(ui.diag.logFirst == 0 && ui.diag.lines[1].text == "line 1"); s_pad[0].buttons = 0; frames(3);
    tap(SQUARE); assert(ui.diag.problemsOnly && ui.diag.logTotal == 1 && ui.diag.lines.size() == 1); tap(SQUARE); assert(ui.diag.logFirst == 290);
    tap(CIRCLE); assert(!ui.diag.log && !s_exited);

    while (ui.diag.row) tap(UP);

    // Report: the checks of this moment, the settings and the logs
    I18n::use("it");                                                // the report stays in English
    tap(CROSS); assert(ui.diag.reportKb > 0 && ui.diag.reportPath == "/data/onefamily/report.txt" && ui.toast.empty());
    assert(I18n::current() == "it" && format("%d changes", 2) == "2 modifiche"); I18n::use("en");
    std::string text = report();
    assert(!has(text, "Secret") && !has(text, "A0AB51") && !has(text, "E4D3C2") && !has(text, "665544") && !has(text, "112233") && !has(text, "1FE2AA") && !has(text, "CUSA12345") && has(text, "[CUSA...]") && has(text, "plugins/b.prx"));
    assert(has(text, "[PROBLEM] DualSense: Connected, no buttons") && has(text, "Firmware: 9.00") && has(text, "Created: 2026-") && has(text, "user = hidden\n"));
    assert(has(text, "controllers/045E_0B12.ini") && has(text, "cross = circle") && has(text, "onefamily.prev.log") && has(text, "line 299") && has(text, "half a li"));
    // A log of 1 MB: its start and its end
    std::string big = "[INFO] [0.000] first line\n";
    while (big.size() < 1100000) big += "[INFO] [5.000] 0123456789 0123456789 0123456789 0123456789 0123456789\n";
    put(LOG, big + "[ERROR] [199.000] last line\n");
    tap(CROSS); text = report(); assert(text.size() < 700000 && has(text, "first line") && has(text, "KB left out"));
    // Not saved: the user is told, and no green card
    s_pad[0].buttons = 0; frames(200); tap(L1); tap(R1); frames(20); assert(ui.diag.reportKb == 0);
    g_fail_write = true; tap(CROSS); g_fail_write = false; assert(ui.diag.reportKb == 0 && has(ui.toast, "could not be saved"));

    // "Check again" also finds a payload that has stopped, and one that starts
    put(LOG, "[ERROR] [12.000] Failed to load libSceUsbd.sprx\n");
    s_health = HEALTH_STOPPED; tap(SQUARE); assert(check(0).value == "Checking"); frames(60);
    assert(check(0).state == DIAG_BAD && check(0).value == "Stopped" && check(3).state == DIAG_OFF && check(4).state == DIAG_OFF && check(6).state == DIAG_BAD);
    s_health = HEALTH_NOT_STARTED; s_autorun = false; tap(SQUARE); frames(60); assert(check(0).value == "Not running" && check(1).state == DIAG_BAD && check(6).state == DIAG_OFF);
    s_health = HEALTH_RUNNING; s_autorun = true; tap(SQUARE); tap(R1); assert(ui.tab == TAB_INFO); frames(30); tap(CROSS); assert(ui.tab == TAB_CONTROLLERS); // the check went on
    s_health = HEALTH_RUNNING; tap(L1); tap(L1); frames(20); assert(ui.tab == TAB_DIAGNOSTICS && check(0).state == DIAG_OK && check(1).state == DIAG_OK);
    tap(OPTIONS); assert(s_exited);

    sceKernelUnlink(XBOX_INI); sceKernelUnlink(LOG); put("/data/onefamily/onefamily.status", old);
    start(); frames(100); assert(ui.tab == TAB_CONTROLLERS);
}

// Extra buttons of the Edge: rows below the others, chosen with Left and Right or copied from a button
static void test_extras() {
    std::string old = get("/data/onefamily/onefamily.status");
    const char EDGE_INI[] = "/data/onefamily/controllers/054C_0DF2.ini";
    status("[pad]\nslot = 1\nplayer = 1\ntype = dualsense\nname = DualSense Edge\nvid = 0x054C\npid = 0x0DF2\nbluetooth = 1\nextended = 1\nextras = mute,back_left,back_right,fn_left,fn_right\n");
    start(); frames(100); tap(CROSS); tap(CROSS); assert(ui.view.page == ControllersView::BUTTONS && ui.view.row == 0 && ui.view.profile.extra_count() == 5);
    tap(UP); assert(ui.view.row == ACT_COUNT + 4); tap(DOWN); assert(ui.view.row == 0); tap(UP); tap(UP); tap(UP); tap(UP); assert(ui.view.row == ACT_COUNT + 1);
    tap(RIGHT); assert(ui.view.profile.extra_value(1) == "Cross"); tap(LEFT); tap(LEFT); assert(ui.view.profile.extra_value(1) == "PS");
    tap(CROSS); assert(ui.view.dialog == ControllersView::ASSIGN); press_for_app(14); frames(20);
    assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.profile.extra_value(1) == "Circle");
    tap(CROSS); press_for_app(24); frames(20); assert(has(ui.toast, "normal buttons") && ui.view.profile.extra_value(1) == "Circle");
    tap(TRIANGLE); assert(!ui.view.profile.edited()); tap(RIGHT);
    while (ui.view.row != 0) tap(DOWN);
    tap(CROSS); press_for_app(25); frames(20); assert(ui.view.profile.extra_value(4) == "Cross" && ui.view.profile.value(ACT_CROSS) == "Cross +2");
    tap(CIRCLE); frames(5); assert(ui.view.dialog == ControllersView::KEEP); s_pad[0].buttons = 0; frames(100); tap(CROSS); frames(20);
    assert(ui.view.page == ControllersView::PAD && has(get(EDGE_INI), "back_left = cross\n") && has(get(EDGE_INI), "fn_right = cross\n"));
    // Not after the page of a controller without them
    sceKernelUnlink(EDGE_INI); status(xbox(1)); start(); frames(100); tap(CROSS); tap(CROSS); tap(UP); assert(ui.view.row == ACT_COUNT - 1); tap(CIRCLE); frames(30);
    put("/data/onefamily/onefamily.status", old); start(); frames(100);
}

// Sticks of a generic controller: two movements, a try, and the way back
static const char GENERIC[] = "[pad]\nslot = 1\nplayer = 1\ntype = generic_hid\nname = Pad\nvid = 0x1234\npid = 0x5678\nbattery = -1\nvibration = 1\nnbuttons = 12\n"
    "builtin = 0\naxes = x,y,z,rz\nroles = x,y,z,rz,none,none\ndefaults = cross,circle,square,triangle,l1,r1,l2,r2,create,options,l3,r3\n";
static void push_for_app(int axis, int found) {
    int id = 0, slot = 0, skip = -1;
    assert(sscanf(get(LEARN).c_str(), "%d %d axis %d", &id, &slot, &skip) == 3 && slot == 1 && skip == found);
    sceKernelUnlink(LEARN);
    put("/data/onefamily/onefamily.learned", std::to_string(id) + " " + std::to_string(axis) + "\n"); frames(5);
}
static void test_sticks() {
    const char* INI = "/data/onefamily/controllers/1234_5678.ini";
    status(GENERIC); frames(100); assert(ui.view.cards.size() == 1);
    tap(CROSS); tap(CROSS); assert(ui.view.page == ControllersView::BUTTONS && ui.view.profile.stick_count() == 2);
    tap(UP); assert(ui.view.row == ACT_COUNT + 1); tap(LEFT); tap(RIGHT); assert(!ui.view.profile.edited());
    #define STICK() do { tap(CROSS); assert(ui.view.dialog == ControllersView::STICK && ui.view.stickStep == 0); } while (0)
    // Nothing moved, in the first step and in the second: closes, and no button is a command meanwhile
    STICK(); for (uint32_t b : EVERY_BUTTON) tap(b); assert(ui.view.dialog == ControllersView::STICK);
    frames(620); assert(ui.view.dialog == ControllersView::NO_DIALOG && get(INI) == "<none>" && !ui.toast.empty() && get(LEARN).find(" 0\n") != std::string::npos);
    STICK(); push_for_app(3, 0); assert(ui.view.stickStep == 1); frames(620);
    assert(ui.view.dialog == ControllersView::NO_DIALOG && get(INI) == "<none>" && !ui.view.profile.edited()); frames(40);
    // Already right: nothing is written
    STICK(); push_for_app(-6, 0); push_for_app(3, 6); assert(ui.view.dialog == ControllersView::NO_DIALOG && get(INI) == "<none>"); frames(40);
    // Swapped and inverted. Without an answer for 15 s, and with Circle, the old setting comes back and the page stays
    #define SWAPPED() do { STICK(); push_for_app(3, 0); push_for_app(6, 3); \
        assert(ui.view.dialog == ControllersView::KEEP_STICK && get(INI).find("rx = rz\nry = z\n") != std::string::npos && get(INI).find("invert_ry = 1\n") != std::string::npos); } while (0)
    SWAPPED(); frames(860); assert(ui.view.dialog == ControllersView::KEEP_STICK); frames(60);
    assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.page == ControllersView::BUTTONS && get(INI) == "<none>" && ui.view.profile.changes() == 0); frames(80);
    SWAPPED(); s_pad[0].buttons = CROSS; frames(70); assert(ui.view.dialog == ControllersView::KEEP_STICK); s_pad[0].buttons = 0; frames(5); // held since before
    tap(CIRCLE); frames(80); assert(ui.view.page == ControllersView::BUTTONS && get(INI) == "<none>" && !ui.view.profile.edited());
    SWAPPED(); s_pad[0].connected = 0; status(""); frames(100); rest(0); assert(get(INI) == "<none>" && ui.view.page == ControllersView::LIST);
    status(GENERIC); frames(100); tap(CROSS); tap(CROSS); tap(UP);
    // The controller leaves in the first step: the request is taken back
    STICK(); s_pad[0].connected = 0; status(""); frames(100); rest(0); assert(ui.view.page == ControllersView::LIST && get(LEARN).find(" 0\n") != std::string::npos);
    status(GENERIC); frames(100); tap(CROSS); tap(CROSS); tap(UP);
    // Kept: shown as a change, the other stick stays. Square and Triangle work for it
    SWAPPED(); frames(70); tap(CROSS); assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.page == ControllersView::BUTTONS && !ui.view.profile.edited());
    assert(ui.view.profile.stick_changed(1) && !ui.view.profile.stick_changed(0) && ui.view.profile.changes() == 1);
    tap(SQUARE); assert(ui.view.profile.changes() == 0 && ui.view.profile.edited());
    tap(CROSS); assert(ui.view.dialog == ControllersView::NO_DIALOG && !ui.toast.empty());               // not saved yet
    tap(TRIANGLE); assert(ui.view.profile.changes() == 1 && !ui.view.profile.edited());
    tap(SQUARE); tap(CIRCLE); frames(80); assert(ui.view.dialog == ControllersView::KEEP && get(INI).find("rx = z\nry = rz\n") != std::string::npos);
    tap(CROSS); frames(60); assert(ui.view.page == ControllersView::PAD && ui.view.cards[0].changes == 0 && ui.view.pad_changes() == 0); tap(CIRCLE); frames(40); assert(ui.view.page == ControllersView::LIST);
    sceKernelUnlink(INI); sceKernelUnlink("/user/data/onefamily/controllers/1234_5678.ini"); status(xbox(1)); frames(100);
}

int main() {
    char dir[] = "/tmp/onefamily-input-XXXXXX";
    assert(mkdtemp(dir)); g_root = dir;
    mkdir("/data", 0777); mkdir("/data/onefamily", 0777);
    status("");
    rest(0);

    // OneFamily does not run: the page stays until the user decides, and the app can be used anyway
    s_health = HEALTH_NOT_STARTED; s_pad[0].buttons = CROSS;            // CROSS still held from the home screen
    start(); frames(50); assert(ui.tab == PAGE_HEALTH && s_checks == 1);
    s_pad[0].buttons = 0; frames(3); tap(L1); tap(R1); tap(SQUARE); assert(ui.tab == PAGE_HEALTH && s_reinstalls == 0);
    tap(TRIANGLE); frames(10); assert(ui.tab == PAGE_HEALTH && s_checks == 2);
    s_pad[0].buttons = CROSS; frames(30); assert(ui.tab == TAB_CONTROLLERS); s_pad[0].buttons = 0; frames(3);
    tap(L1); assert(ui.tab == TAB_INFO);
    tap(CROSS); assert(ui.tab == PAGE_HEALTH && s_checks == 2);         // shows the result again, without a new check
    tap(CROSS); assert(ui.tab == TAB_INFO);
    tap(CROSS); s_health = HEALTH_RUNNING; tap(TRIANGLE); frames(10); assert(ui.tab == TAB_INFO);
    tap(CROSS); assert(ui.tab == TAB_CONTROLLERS);                      // it runs now: CROSS is the old command again
    s_health = HEALTH_STOPPED; start(); tap(OPTIONS); assert(s_exited);
    s_health = HEALTH_STOPPED; start(); tap(CROSS); tap(L1); tap(CROSS); assert(ui.tab == PAGE_HEALTH); tap(OPTIONS); assert(s_exited);
    s_health = HEALTH_RUNNING;

    // Input Tester, test mode: no button and no stick does anything, only a long press of R3 leaves
    start(); assert(ui.tab == TAB_CONTROLLERS);
    tap(R1); assert(ui.tab == TAB_TESTER && !ui.tester.testMode);
    s_pad[0].buttons = R3; frames(200); s_pad[0].buttons = 0; frames(2);   // the press that enters never leaves
    assert(ui.tester.testMode);
    for (uint32_t b : EVERY_BUTTON) {
        s_pad[0].buttons = b; frames(2); assert(ui.pad.buttons == b);      // and it is shown
        frames(20); s_pad[0].buttons = 0; frames(2);
        assert(!s_exited && ui.tab == TAB_TESTER && ui.tester.testMode && ui.tester.rumblePhase == 0 && !ui.tester.calib.active);
    }
    s_pad[0].leftStick.x = 0; frames(100); assert(ui.tab == TAB_TESTER);
    tap(R3, 0, 80); assert(!ui.tester.testMode && ui.tab == TAB_TESTER);
    rest(0); frames(3);

    // Without the test mode: CIRCLE does not close the app here, L1 / R1 change page, OPTIONS exits
    tap(CIRCLE); assert(!s_exited && ui.tab == TAB_TESTER);
    tap(L1); assert(ui.tab == TAB_CONTROLLERS); tap(L1); assert(ui.tab == TAB_INFO); tap(R1); tap(R1); assert(ui.tab == TAB_TESTER);
    tap(L1 | R1); assert(ui.tab == TAB_TESTER);

    // Vibration and drift check never run together. Leaving the page or entering the test mode stops both
    tap(SQUARE); assert(ui.tester.rumblePhase == 1 && s_vibe[0].lgMotor == 255);
    tap(TRIANGLE); assert(ui.tester.calib.active && ui.tester.rumblePhase == 0 && s_vibe[0].lgMotor == 0);
    tap(SQUARE); assert(ui.tester.calib.active && ui.tester.rumblePhase == 0);
    tap(R3); assert(ui.tester.testMode && !ui.tester.calib.active); tap(R3, 0, 80);
    tap(TRIANGLE); tap(R1); tap(L1); assert(ui.tab == TAB_TESTER && !ui.tester.calib.active);
    tap(SQUARE); tap(R1); assert(s_vibe[0].lgMotor == 0 && s_vibe[0].smMotor == 0); tap(L1);
    tap(TRIANGLE); frames(200); assert(ui.tester.calib.completed);
    tap(CROSS); assert(!ui.tester.calib.completed);

    // Two controllers: the D-pad of the first one selects the second, which stays selected for the vibration test
    rest(1); frames(40);
    tap(RIGHT); assert(ui.tester.selectedSlot == 1);
    tap(SQUARE); assert(ui.tester.selectedSlot == 1 && s_vibe[1].lgMotor == 255 && s_vibe[0].lgMotor == 0);
    tap(LEFT); assert(ui.tester.selectedSlot == 0 && s_vibe[1].lgMotor == 0);
    tap(SQUARE, 1); assert(ui.tester.selectedSlot == 1 && s_vibe[1].lgMotor == 255);   // whoever presses is shown
    // The payload does not know who is who: with two controllers only the PS4 is asked, also when both are its own (#132)
    assert(get(VIBE) == "<none>"); frames(200);
    status(xbox(1) + SENSE); frames(25); tap(SQUARE, 1); assert(s_vibe[1].lgMotor == 255 && s_vibe[0].lgMotor == 0 && get(VIBE) == "<none>");
    frames(200); assert(s_vibe[1].lgMotor == 0);
    // Only one: also through the payload, to the controller of its virtual pad
    s_pad[1].connected = 0; status(xbox(3)); frames(60); tap(SQUARE); assert(get(VIBE) == std::string("\xFF\x00\x03", 3) && s_vibe[0].lgMotor == 255);
    rest(1); frames(40); assert(get(VIBE) == "<none>" && s_vibe[0].lgMotor == 255);   // a second one connects during the test
    frames(200); status(xbox(1) + SENSE); tap(R1); assert(ui.tab == TAB_SETTINGS);
    for (int i = 0; i < 3; i++) tap(DOWN);
    tap(RIGHT); assert(ui.card == 3 && ui.cfg.rumble_index == 1); tap(L1); ui.toast.clear();
    tap(SQUARE); assert(ui.tester.rumblePhase == 0 && !ui.toast.empty());               // vibration is off in Settings
    tap(R1); tap(RIGHT); assert(ui.cfg.rumble_index == 0); for (int i = 0; i < 3; i++) tap(UP);
    tap(L1); assert(ui.tab == TAB_TESTER);
    put("/data/onefamily/onefamily.status", ""); frames(80);
    tap(L3, 1); tap(L3); assert(ui.tester.selectedSlot == 0);
    s_pad[0].leftStick.x = 100; frames(5);                                              // drift does not steal the page
    tap(L3, 1); frames(20); assert(ui.tester.selectedSlot == 1);
    rest(0); frames(3);

    // The tested controller goes away: the test mode ends by itself, not at a short interruption
    tap(R3, 1); assert(ui.tester.testMode && ui.tester.selectedSlot == 1);
    s_pad[1].connected = 0; frames(60); assert(ui.tester.testMode && ui.tester.selectedSlot == 1);
    frames(100); assert(!ui.tester.testMode && ui.tester.selectedSlot == 0);

    // Settings: a diagonal moves to another row without changing a value, a held stick does not turn the corner
    tap(R1); assert(ui.tab == TAB_SETTINGS && ui.card == 0);
    int value = ui.cfg.deadzone_index, trigger = ui.cfg.trigger_index;
    tap(DOWN | RIGHT); assert(ui.card == 1 && ui.cfg.trigger_index == trigger);
    s_pad[0].buttons = UP; frames(2); tap(LEFT); s_pad[0].buttons = 0; frames(2);
    assert(ui.card == 0 && ui.cfg.deadzone_index == value);
    s_pad[0].leftStick.x = 210; s_pad[0].leftStick.y = 255; frames(5);
    s_pad[0].leftStick.x = 255; s_pad[0].leftStick.y = 210; frames(5);
    s_pad[0].leftStick.y = 128; frames(5); rest(0); frames(3);
    assert(ui.card == 1 && ui.cfg.trigger_index == trigger);
    s_pad[0].leftStick.x = 255; frames(60); rest(0); frames(3); assert(ui.cfg.trigger_index > trigger); // still repeats
    // Every row changes its own value, and it is written at once. Cross does nothing
    tap(DOWN); tap(RIGHT); assert(ui.cfg.swap_index == 1 && saved("swap_triggers_bumpers = 1")); tap(RIGHT); assert(ui.cfg.swap_index == 0); tap(DOWN); tap(DOWN);
    tap(RIGHT); assert(ui.card == 4 && ui.cfg.notifications_index == 1); tap(LEFT); assert(ui.cfg.notifications_index == 0);
    sceKernelUnlink(RELOAD); ui.toast.clear(); tap(CROSS); assert(ui.cfg.notifications_index == 0 && ui.toast.empty() && get(RELOAD) == "<none>");
    // Language: written and used at once. "Automatic" is the language of the console
    s_console_language = 4;
    tap(DOWN); assert(ui.card == 5 && ui.cfg.language == 0 && I18n::current() == "en"); tap(LEFT); assert(ui.cfg.language == 0);
    tap(RIGHT); assert(I18n::current() == "en" && get(INI_FILE_PATH).find("\nlanguage = en\n") != std::string::npos);
    tap(RIGHT); assert(ui.cfg.language == 2 && I18n::current() == "it" && get(INI_FILE_PATH).find("\nlanguage = it\n") != std::string::npos);
    for (int i = 0; i < 9; i++) tap(RIGHT); assert(I18n::current() == "zh_Hant" && ui.cfg.language == (int)I18n::LANGUAGES.size() - 1);
    for (int i = 0; i < 9; i++) tap(LEFT); assert(ui.cfg.language == 0 && I18n::current() == "de"); s_console_language = 1;
    tap(RIGHT); tap(LEFT); assert(I18n::current() == "en");
    tap(DOWN); assert(ui.card == 0); tap(DOWN);

    // A PS4 menu that closes with CIRCLE does not close the app too
    s_pad[0].buttons = PAD_INTERCEPTED | CIRCLE; frames(5); s_pad[0].buttons = CIRCLE; frames(5); s_pad[0].buttons = 0; frames(3);
    assert(!s_exited);

    // Controllers: the tab is always there. Here only the PS4's own controller
    tap(R1); assert(ui.tab == TAB_DIAGNOSTICS); tap(R1); assert(ui.tab == TAB_INFO); tap(R1); frames(100); assert(ui.tab == TAB_CONTROLLERS);
    assert(ui.view.cards.size() == 1 && ui.view.cards[0].native && ui.view.page == ControllersView::LIST);
    tap(CIRCLE); assert(!s_exited && ui.tab == TAB_CONTROLLERS);
    test_dualshock();
    test_kbm();
    test_search();
    test_extras();
    test_diagnostics();
    rest(1); status(xbox(1) + SENSE); frames(120);
    assert(ui.view.cards.size() == 2 && !ui.view.cards[0].native && !ui.view.cards[1].native);
    put("/data/onefamily/onefamily.status", ""); frames(25); status(xbox(1) + SENSE); frames(25);   // read while written
    assert(ui.view.cards.size() == 2);

    // Find: only this controller, and it stops by itself or with the page
    line(ControllersView::PADS); while (ui.view.selected) tap(UP); tap(DOWN); assert(ui.view.selected == 1); tap(SQUARE); assert(!ui.toast.empty()); tap(UP); assert(ui.view.selected == 0);
    tap(SQUARE); assert(get(VIBE) == std::string("\xFF\xFF\x01", 3)); frames(60); assert(get(VIBE) == "<none>");
    tap(SQUARE); tap(R1); assert(get(VIBE) == "<none>"); tap(L1);

    // The page of a controller: its own rows, only CIRCLE leaves it, and every value is written at once
    const std::string XBOX_BT = xbox(1) + "bluetooth = 1\n", SWITCH = "[pad]\nslot = 1\nplayer = 1\ntype = switch_pro\nname = Switch Pro Controller\nvid = 0x057E\npid = 0x2009\nbluetooth = 1\nvibration = 1\n";
    tap(TRIANGLE); assert(ui.view.page == ControllersView::LIST); tap(CROSS); assert(ui.view.page == ControllersView::PAD && ui.view.pad.type == "xboxone" && row() == ROW_BUTTONS);
    assert((ui.view.rows(ui.cfg) == std::vector<PadRow>{ ROW_BUTTONS, ROW_BACK_BUTTON, ROW_SHORTCUT, ROW_TRY }));
    row(ROW_BACK_BUTTON); tap(RIGHT); assert(ui.cfg.back_button_index == 1); tap(LEFT); assert(ui.cfg.back_button_index == 0);
    row(ROW_SHORTCUT); tap(RIGHT); assert(ui.cfg.combo_modifier_index == 1); tap(LEFT); tap(LEFT); assert(ui.cfg.combo_modifier_index == 0);
    tap(SQUARE); assert(get(VIBE) == std::string("\xFF\xFF\x01", 3)); frames(60); assert(get(VIBE) == "<none>");
    tap(L1); tap(R1); tap(OPTIONS); assert(!s_exited && ui.tab == TAB_CONTROLLERS && ui.view.page == ControllersView::PAD);
    // Try It: the tester shows this controller, and CIRCLE comes back to the same row. L1 and R1 leave for good
    row(ROW_TRY); tap(CROSS); assert(ui.tab == TAB_TESTER && ui.tester.fromPage && ui.tester.selectedSlot == 0);
    tap(R3); assert(ui.tester.testMode); tap(CIRCLE); assert(ui.tab == TAB_TESTER && ui.tester.testMode); tap(R3, 0, 80); assert(!ui.tester.testMode && ui.tab == TAB_TESTER);
    tap(CIRCLE); assert(ui.tab == TAB_CONTROLLERS && ui.view.page == ControllersView::PAD && row() == ROW_TRY && !ui.tester.fromPage);
    tap(CROSS); tap(R1); assert(ui.tab == TAB_SETTINGS); tap(L1); assert(ui.tab == TAB_TESTER && !ui.tester.fromPage); tap(CIRCLE); assert(ui.tab == TAB_TESTER); tap(L1); assert(ui.tab == TAB_CONTROLLERS && ui.view.page == ControllersView::LIST);
    // A Nintendo controller: the layout, and Simple Mode only by Bluetooth and only where it changes something
    status(SWITCH + SENSE); frames(80); assert(ui.view.selected == 0); tap(CROSS); assert(ui.view.pad.is_nintendo()); row(ROW_LAYOUT); tap(RIGHT); assert(ui.cfg.switch_index == 1); tap(RIGHT); assert(ui.cfg.switch_index == 0);
    for (int more = 0; more <= 5; more++) { s_cfg->more_bluetooth = more; frames(2); const std::vector<PadRow> r = ui.view.rows(ui.cfg); assert((std::find(r.begin(), r.end(), ROW_SIMPLE) != r.end()) == (more == 1 || more == 2)); }
    for (int ext = 0; ext <= 4; ext++) { // below 9.00 only where OneFamily sends something: otherwise it listens anyway
        s_cfg->more_bluetooth = 1; status("fw_bcd = 0x0505\nextended_state = " + std::to_string(ext) + "\n" + SWITCH + SENSE); frames(25);
        const std::vector<PadRow> r = ui.view.rows(ui.cfg); assert((std::find(r.begin(), r.end(), ROW_SIMPLE) != r.end()) == (ext < 3));
    }
    status(SWITCH + SENSE); frames(25);
    s_cfg->more_bluetooth = 1; frames(2); row(ROW_SIMPLE); tap(RIGHT); assert(ui.cfg.more_bluetooth == 2 && saved("more_bluetooth = 2")); tap(RIGHT); assert(ui.cfg.more_bluetooth == 1); row(ROW_TRY); s_cfg->more_bluetooth = 0;
    frames(2); assert(ui.view.padRow == 4 && row() == ROW_TRY);              // one row less: the selection stays in the list
    tap(CIRCLE); frames(40); assert(ui.view.page == ControllersView::LIST); status(xbox(1) + SENSE); frames(80);

    // DualSense: eight rows, and the pages that they open. CIRCLE goes back one page at a time
    tap(DOWN); assert(ui.view.selected == 1); tap(CROSS); assert(ui.view.page == ControllersView::PAD && ui.view.pad.is_dualsense() && ui.view.rows(ui.cfg).size() == 8);
    const int volume = ui.cfg.ds_speaker_volume;
    row(ROW_LIGHTS); tap(CROSS); assert(ui.view.page == ControllersView::LIGHTS && row() == ROW_LIGHTBAR);
    tap(RIGHT); assert(ui.cfg.ds_lightbar_mode == 1 && saved("dualsense_lightbar_mode = 1")); tap(DOWN); tap(RIGHT); assert(ui.cfg.ds_lightbar_color == 1); tap(DOWN); tap(RIGHT); assert(ui.cfg.ds_brightness == 1); tap(DOWN); tap(RIGHT); assert(ui.cfg.ds_player_leds == 1);
    tap(LEFT); tap(UP); tap(LEFT); tap(UP); tap(LEFT); tap(UP); tap(LEFT); tap(LEFT); assert(!ui.cfg.ds_lightbar_mode && !ui.cfg.ds_lightbar_color && !ui.cfg.ds_brightness && !ui.cfg.ds_player_leds);
    tap(SQUARE); tap(OPTIONS); tap(R1); assert(!s_exited && ui.view.page == ControllersView::LIGHTS); tap(CIRCLE); assert(ui.view.page == ControllersView::PAD && row() == ROW_LIGHTS);
    row(ROW_TRIGGERS); tap(RIGHT); assert(ui.view.page == ControllersView::TRIGGERS && row() == ROW_TRIGGER_EFFECT && ui.cfg.ds_trigger_mode == 0);
    for (int i = 0; i < 6; i++) tap(RIGHT); assert(ui.cfg.ds_trigger_mode == 4); for (int i = 0; i < 6; i++) tap(LEFT); assert(ui.cfg.ds_trigger_mode == 0); tap(DOWN); tap(RIGHT); assert(ui.cfg.ds_trigger_target == 1); tap(LEFT); tap(CIRCLE);
    row(ROW_BT_MODE); const int mode = ui.cfg.ds_bt_mode; tap(RIGHT); assert(ui.cfg.ds_bt_mode == !mode); tap(RIGHT); assert(ui.cfg.ds_bt_mode == mode);
    // Vibration: five steps, and Find vibrates only this controller, for a moment. Not when it cannot vibrate
    row(ROW_VIBRATION); assert(ui.cfg.ds_vibration == 100); tap(RIGHT); assert(ui.cfg.ds_vibration == 100);
    tap(LEFT); assert(ui.cfg.ds_vibration == 75); tap(LEFT); assert(ui.cfg.ds_vibration == 50 && saved("dualsense_vibration = 50"));
    int slot = ui.view.pad.slot; assert(slot > 0);
    ui.toast.clear(); tap(SQUARE); assert(get(VIBE) == "<none>" && !ui.toast.empty());                              // no vibration in Safe Mode
    status(xbox(1) + SENSE + "vibration = 1\n"); frames(25); assert(ui.view.pad.vibration);                          // the page follows the controller
    tap(SQUARE); assert(get(VIBE) == std::string("\xFF\xFF") + (char)slot); frames(60); assert(get(VIBE) == "<none>");
    tap(SQUARE); tap(CIRCLE); frames(60); assert(get(VIBE) == "<none>" && ui.view.page == ControllersView::LIST);
    for (int off = 1; off >= 0; off--) {                                                                              // vibration of all controllers off
        go(TAB_SETTINGS); while (ui.card != 3) tap(DOWN); tap(RIGHT); assert(ui.cfg.rumble_index == off);
        while (ui.card != 0) tap(UP); go(TAB_CONTROLLERS); tap(CROSS); assert(ui.view.page == ControllersView::PAD); row(ROW_VIBRATION);
        frames(200); ui.toast.clear(); tap(SQUARE); assert((get(VIBE) == "<none>") == (off == 1) && ui.toast.empty() != (off == 1)); frames(60); if (off) { tap(CIRCLE); frames(40); }
    }
    tap(LEFT); tap(LEFT); tap(LEFT); assert(ui.cfg.ds_vibration == 0); ui.toast.clear(); tap(SQUARE); assert(get(VIBE) == "<none>" && !ui.toast.empty());
    tap(RIGHT); assert(ui.cfg.ds_vibration == 25); for (int i = 0; i < 3; i++) tap(RIGHT); assert(ui.cfg.ds_vibration == 100);
    // Game Audio: off at first, only from FW 9.00 on, and only when the plugin is in place. The volume never touches the plugin
    row(ROW_SOUND); tap(CROSS); assert(ui.view.page == ControllersView::SOUND && row() == ROW_GAME_AUDIO && !ui.cfg.ds_game_audio); ui.toast.clear();
    status("fw_bcd = 0x0850\n" + xbox(1) + SENSE); frames(25); tap(RIGHT); assert(!ui.cfg.ds_game_audio && s_plugin == -1 && !ui.toast.empty());
    status("fw_bcd = 0x1100\naudio_state = 0\n" + xbox(1) + SENSE); frames(25); s_plugin_fails = true; tap(RIGHT); assert(!ui.cfg.ds_game_audio); s_plugin_fails = false;
    tap(RIGHT); assert(ui.cfg.ds_game_audio == 1 && s_plugin == 1);
    tap(LEFT); assert(ui.cfg.ds_game_audio == 0 && s_plugin == 0); s_plugin = -1; tap(SQUARE); assert(ui.cfg.ds_speaker_volume == volume); tap(DOWN);
    tap(LEFT); assert(row() == ROW_VOLUME && ui.cfg.ds_speaker_volume == (volume >= 5 ? volume - 5 : 0));
    tap(SQUARE); assert(ui.cfg.ds_speaker_volume == (volume > 5 ? 0 : 80) && s_plugin == -1);
    tap(DOWN); tap(RIGHT); assert(row() == ROW_MUTE_BUTTON && ui.cfg.ds_mute_action == 1); tap(LEFT); assert(ui.cfg.ds_mute_action == 0);
    // It goes away, from its page and from one that it opened: back to the list, and the message says why
    s_pad[1].connected = 0; status(xbox(1)); frames(80); assert(ui.view.page == ControllersView::LIST && ui.view.selected == 0 && !ui.toast.empty()); frames(40);
    status(xbox(1) + SENSE); rest(1); frames(80); tap(DOWN); tap(CROSS); assert(ui.view.page == ControllersView::PAD); ui.toast.clear(); s_pad[1].connected = 0; status(xbox(1)); frames(80); assert(ui.view.page == ControllersView::LIST && !ui.toast.empty()); frames(40);

    // Buttons: test mode like in the Input Tester
    assert(ui.view.cards.size() == 1); tap(CROSS); tap(CROSS); assert(ui.view.page == ControllersView::BUTTONS);
    tap(R3); assert(ui.view.testMode);
    for (uint32_t b : EVERY_BUTTON) tap(b, 0, 20);
    assert(!s_exited && ui.view.page == ControllersView::BUTTONS && ui.view.testMode && ui.view.row == 0 && !ui.view.profile.edited());
    tap(R3, 0, 80); assert(!ui.view.testMode);
    tap(L1); tap(R1); tap(OPTIONS); assert(!s_exited && ui.view.page == ControllersView::BUTTONS);

    // Assign: every button can be chosen, also the ones that are commands. No answer = nothing changes
    for (int i = 0; i < ACT_TOUCHPAD; i++) tap(DOWN);
    assert(ui.view.row == ACT_TOUCHPAD); tap(CROSS);
    assert(ui.view.dialog == ControllersView::ASSIGN);
    s_pad[0].buttons = CIRCLE; frames(20); press_for_app(14); frames(10);           // CIRCLE of the DualShock 4
    assert(ui.view.dialog == ControllersView::NO_DIALOG && ui.view.profile.value(ACT_TOUCHPAD) == "B");
    frames(60); s_pad[0].buttons = 0; frames(5); assert(ui.view.page == ControllersView::BUTTONS);     // held longer: still no command
    tap(R3); assert(!ui.view.testMode && !ui.toast.empty());                        // not saved yet
    tap(TRIANGLE); assert(!ui.view.profile.edited());
    tap(CROSS); for (uint32_t b : EVERY_BUTTON) { s_pad[0].buttons = b; frames(8); s_pad[0].buttons = 0; frames(2); }
    assert(ui.view.dialog == ControllersView::ASSIGN); frames(150);
    assert(ui.view.dialog == ControllersView::NO_DIALOG && !ui.view.profile.edited() && get(LEARN).find(" 0\n") != std::string::npos);
    frames(30); tap(CIRCLE); frames(40); assert(ui.view.page == ControllersView::PAD && row() == ROW_BUTTONS && get(XBOX_INI) == "<none>");   // nothing to save

    // Save: the button that was pressed may be another one now. Holding it answers nothing
    #define CHANGE_AND_SAVE() do { \
        tap(CROSS); tap(DOWN); tap(RIGHT); assert(ui.view.profile.edited()); \
        s_pad[0].buttons = CIRCLE; frames(5); assert(ui.view.dialog == ControllersView::KEEP && get(XBOX_INI) != "<none>"); \
        s_pad[0].buttons = CROSS; frames(80); assert(ui.view.dialog == ControllersView::KEEP); s_pad[0].buttons = 0; frames(5); } while (0)
    CHANGE_AND_SAVE(); frames(600);                                                 // no answer
    assert(ui.view.page == ControllersView::PAD && get(XBOX_INI) == "<none>" && ui.view.cards[0].changes == 0);
    CHANGE_AND_SAVE(); tap(CIRCLE); frames(80); assert(ui.view.page == ControllersView::PAD && get(XBOX_INI) == "<none>" && !s_exited);
    CHANGE_AND_SAVE(); s_pad[0].connected = 0; status(""); frames(100); rest(0);    // it went away: old buttons
    assert(get(XBOX_INI) == "<none>" && ui.view.page == ControllersView::LIST); status(xbox(1)); frames(100); tap(CROSS);
    CHANGE_AND_SAVE(); std::string kept = get(XBOX_INI); tap(CROSS); frames(60);
    assert(ui.view.page == ControllersView::PAD && get(XBOX_INI) == kept && ui.view.cards[0].changes > 0 && ui.view.pad_changes() > 0); tap(CIRCLE); frames(40);

    test_sticks();

    // The payload stops while the app is open: no list from an old file
    s_health = HEALTH_STOPPED; start(); tap(CROSS); frames(100); assert(ui.tab == TAB_CONTROLLERS);
    assert(ui.view.cards.size() == 1 && ui.view.cards[0].native); s_health = HEALTH_RUNNING;
    tap(OPTIONS); assert(s_exited); start();

    go(TAB_SETTINGS); tap(CIRCLE); assert(s_exited);
    start(); tap(OPTIONS); assert(s_exited);

    // The CROSS that opens the app is not a command: the first-start page stays until a new press
    s_pad[0].buttons = CROSS; start(false); frames(30); assert(!s_exited);
    s_pad[0].buttons = 0; frames(3); tap(CROSS); assert(s_exited);

    puts("app_input: OK");
    return system(("rm -r " + g_root).c_str());
}
