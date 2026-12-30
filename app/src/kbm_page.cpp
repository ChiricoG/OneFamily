#include "controllers_page.h"
#include "file_util.h"

#include <math.h>
#include <string.h>

// Mouse and keyboard: the settings, the keys and "Try the aim"

static const int ASSIGN_FRAMES = 480;   // 8 s, the hands have to move to the keyboard
static const int SETTLE_FRAMES = 15;

void ControllersPage::load_kbm() {
    std::string text;
    if (!read_all(OF_KBM_FILE, text, OF_KBM_MAX_FILE)) read_all(OF_KBM_USER_FILE, text, OF_KBM_MAX_FILE);
    of_kbm_parse(&view.kbm.cfg, text.c_str());
}

std::string ControllersPage::save_kbm(const OfKbmConfig& before) {
    char text[OF_KBM_MAX_FILE];
    int size = of_kbm_print(&view.kbm.cfg, text, sizeof(text));
    bool a = size > 0 && replace_file(OF_KBM_FILE, text, (size_t)size), b = size > 0 && replace_file(OF_KBM_USER_FILE, text, (size_t)size);
    if (a || b) {
        notify_daemon_reload();
        return "";
    }
    view.kbm.cfg = before;
    return "The settings could not be saved";
}

std::string ControllersPage::update_kbm(uint32_t pressed, PadInput& input, int& leaveFrames) {
    if (pressed != 0 || view.testMode) {
        if (update_test_mode(view.testMode, leaveFrames, input)) {
            view.kbm.hits = 0;
            if (view.testMode && view.status.kbm.slot == 0) return view.status.kbm.ready ? "Press a key: mouse and keyboard join as a player" : "Mouse and keyboard are not in use: a controller works here too";
        }
        if (view.testMode) return "";
    }
    if (view.page == ControllersView::KEYS) return update_keys(pressed);

    enum { TURN, KEYS_ROW, SPEED, AIM, UP_DOWN, DEADZONE, SMOOTHING, AIM_KEY, CARDS }; // same order as UI::render_kbm
    KbmView& k = view.kbm;
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        close_page();
        return "";
    }
    if (pressed & ORBIS_PAD_BUTTON_UP) k.card = (k.card + CARDS - 1) % CARDS;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) k.card = (k.card + 1) % CARDS;
    int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_LEFT) ? 1 : 0);
    if (k.card == KEYS_ROW && ((pressed & ORBIS_PAD_BUTTON_CROSS) || step > 0)) {
        k.row = KBM_FORWARD;
        view.page = ControllersView::KEYS;
        return "";
    }
    if (step == 0 || k.card == KEYS_ROW) return "";

    OfKbmConfig before = k.cfg;
    OfKbmConfig& c = k.cfg;
    struct { int* value; int step, min, max; } options[CARDS] = {
        { &c.enabled, 0, 0, 1 }, { NULL, 0, 0, 0 }, { &c.speed, 1, 1, 20 }, { &c.aim, 5, 25, 100 }, { &c.invert, 0, 0, 1 },
        { &c.deadzone, 5, 0, 40 }, { &c.smoothing, 1, 0, 3 }, { &c.aim_toggle, 0, 0, 1 }
    };
    if (k.card == TURN && !c.enabled) {
        view.dialog = ControllersView::TURN_ON;
        return "";
    }
    int& value = *options[k.card].value;
    if (options[k.card].step == 0) value ^= 1;
    else value += step * options[k.card].step;
    if (value < options[k.card].min) value = options[k.card].min;
    if (value > options[k.card].max) value = options[k.card].max;
    if (memcmp(&before, &c, sizeof(c)) == 0) return "";
    std::string error = save_kbm(before);
    if (!error.empty() || k.card != TURN) return error;
    return "Off. To type on the PS4, plug mouse and keyboard in again";
}

std::string ControllersPage::update_keys(uint32_t pressed) {
    KbmView& k = view.kbm;
    const int ROWS = 9;
    if (pressed & ORBIS_PAD_BUTTON_UP) k.row = (k.row + KBM_ACTIONS - 1) % KBM_ACTIONS;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) k.row = (k.row + 1) % KBM_ACTIONS;
    if ((pressed & ORBIS_PAD_BUTTON_LEFT) && k.row >= ROWS) k.row -= ROWS;
    if ((pressed & ORBIS_PAD_BUTTON_RIGHT) && k.row / ROWS < (KBM_ACTIONS - 1) / ROWS) k.row = k.row + ROWS < KBM_ACTIONS ? k.row + ROWS : KBM_ACTIONS - 1;

    OfKbmConfig before = k.cfg;
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        view.page = ControllersView::KBM;
    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
        if (!view.status.kbm.ready) return k.cfg.enabled ? "Connect the keyboard or the mouse first" : "Turn on mouse and keyboard first";
        view.dialog = ControllersView::ASSIGN;
        view.dialogFrames = view.dialogTotal = ASSIGN_FRAMES;
        ask_for_button(++askId, OF_KBM_LEARN_SLOT);
    } else if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
        if (k.cfg.key[k.row] == OF_KEY_NONE) return "";
        k.cfg.key[k.row] = OF_KEY_NONE;
        return save_kbm(before);
    } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        for (int i = 0; i < KBM_ACTIONS; i++) k.cfg.key[i] = OF_KBM_ACTIONS[i].key;
        std::string error = save_kbm(before);
        return error.empty() ? "Default keys" : error;
    }
    return "";
}

std::string ControllersPage::update_kbm_dialog(uint32_t pressed) {
    KbmView& k = view.kbm;
    OfKbmConfig before = k.cfg;
    if (view.dialog == ControllersView::TURN_ON) {
        if (!(pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE))) return "";
        view.dialog = ControllersView::NO_DIALOG;
        settleFrames = SETTLE_FRAMES;
        if (!(pressed & ORBIS_PAD_BUTTON_CROSS)) return "";
        k.cfg.enabled = 1;
        std::string error = save_kbm(before);
        return error.empty() ? "On. Press a key or click to join" : error;
    }

    view.dialogFrames--;
    int key = 0;
    bool answered = view.dialogFrames % 3 == 0 && get_asked_button(askId, key), cancel = (pressed & ORBIS_PAD_BUTTON_CIRCLE) != 0;
    if (!answered && !cancel && view.dialogFrames > 0) return "";
    view.dialog = ControllersView::NO_DIALOG;
    settleFrames = SETTLE_FRAMES;
    if (!answered) {
        ask_for_button(askId, 0);
        return cancel ? "Nothing changed" : "No key was pressed, nothing changed";
    }
    char name[24];
    if (key <= OF_KEY_NONE || key >= OF_KEY_COUNT || !of_kbm_key_text(key, 1, name)) return "This key cannot be used";
    if (k.cfg.key[k.row] == key) return "";
    std::string message = std::string(name) + " is " + OF_KBM_ACTIONS[k.row].title;
    for (int i = 0; i < KBM_ACTIONS; i++) {
        if (k.cfg.key[i] != key) continue;
        k.cfg.key[i] = k.cfg.key[k.row]; // a key does one thing: the other action gets the old one
        char old[24];
        of_kbm_key_text(k.cfg.key[i], 1, old);
        message += std::string(", ") + OF_KBM_ACTIONS[i].title + (k.cfg.key[i] ? std::string(" is now ") + old : std::string(" has no key"));
    }
    k.cfg.key[k.row] = (uint16_t)key;
    std::string error = save_kbm(before);
    return error.empty() ? message : error;
}

// Turns like most games: 15 % deadzone, up to 240 degrees per second
void ControllersPage::move_aim(const OrbisPadData& data) {
    KbmView& k = view.kbm;
    if (k.hitFrames > 0) k.hitFrames--;
    bool fire = view.page == ControllersView::KBM && view.testMode && data.analogButtons.r2 > 100, shot = fire && !k.firing;
    k.firing = fire;
    if (view.page != ControllersView::KBM || !view.testMode) return;
    float x = ((int)data.rightStick.x - 128) / 127.0f, y = ((int)data.rightStick.y - 128) / 127.0f, size = sqrtf(x * x + y * y);
    if (size > 0.15f) {
        float speed = ((size > 1 ? 1 : size) - 0.15f) / 0.85f * 240.0f / 60.0f / size;
        k.yaw += x * speed;
        k.pitch += y * speed;
        if (k.pitch > 45) k.pitch = 45;
        if (k.pitch < -45) k.pitch = -45;
    }
    float dx = k.targetYaw - k.yaw, dy = k.targetPitch - k.pitch;
    if (!shot || dx * dx + dy * dy > 2.4f * 2.4f) return;
    k.hits++;
    k.hitFrames = 12;
    static const int8_t NEXT[8][2] = { { -18, -6 }, { 14, 9 }, { 24, -8 }, { -9, 10 }, { -26, 2 }, { 7, -9 }, { 21, 5 }, { -14, -3 } };
    k.targetYaw = k.yaw + NEXT[k.hits & 7][0];
    k.targetPitch = (float)NEXT[k.hits & 7][1];
}
