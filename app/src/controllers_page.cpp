#include "controllers_page.h"
#include "i18n.h"
#include "installer.h"
#include "ds4_config.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

static const int ASSIGN_FRAMES = 300;   // 5 s
static const int KEEP_FRAMES = 600;     // 10 s
static const int STICK_FRAMES = 600;    // for each of the two movements
static const int KEEP_STICK_FRAMES = 900;
static const int FIND_FRAMES = 40;
static const int SETTLE_FRAMES = 60;    // the payload needs up to half a second to use a new profile

void send_vibe_to_daemon(uint8_t large, uint8_t small, uint8_t slot) {
    static uint8_t last[3] = { 0, 0, 0 };
    uint8_t data[3] = { large, small, slot };
    if (large == 0 && small == 0) data[2] = 0;
    if (memcmp(data, last, sizeof(data)) == 0) return; // no file access in every frame
    memcpy(last, data, sizeof(data));

    if (large == 0 && small == 0) {
        sceKernelUnlink("/data/onefamily/onefamily.vibe");
        sceKernelUnlink("/user/data/onefamily/onefamily.vibe");
        sceKernelUnlink("/data/GoldHEN/onefamily.vibe");
        return;
    }
    int fd = sceKernelOpen("/data/onefamily/onefamily.vibe", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) fd = sceKernelOpen("/user/data/onefamily/onefamily.vibe", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return;
    sceKernelWrite(fd, data, sizeof(data));
    sceKernelClose(fd);
}

// =============================================================================
// Status
// =============================================================================
void ControllersPage::poll(int connectedPads, bool running) {
    HidStatus fresh;
    payloadRuns = running;
    if (!running) {
        view.status = HidStatus(); // the file of an earlier start
    } else if (HidStatus::read(fresh)) {
        view.status = fresh;
        missedReads = 0;
    } else if (++missedReads >= 3) {
        view.status = HidStatus();
    }

    // What the PS4 has and OneFamily does not know is one of its own controllers. A new controller of OneFamily can
    // reach the PS4 before the status file: wait a moment.
    int used = 0;
    for (size_t i = 0; i < view.status.pads.size(); i++) used += view.status.pads[i].slot > 0 ? 1 : 0;
    used += view.status.kbm.slot > 0 ? 1 : 0;
    int native = connectedPads > used ? connectedPads - used : 0, shown = 0;
    for (size_t i = 0; i < view.cards.size(); i++) shown += view.cards[i].native ? 1 : 0;
    extraPads = native > shown ? extraPads + 1 : 0;
    rebuild_cards(native > shown && extraPads < 4 ? shown : native);

    // The controller of the open page went away
    bool found = view.page == ControllersView::LIST || view.page == ControllersView::CONNECT || is_kbm();
    for (size_t i = 0; i < view.cards.size() && !found; i++) {
        const PadCard& card = view.cards[i];
        if (view.page == ControllersView::DUALSHOCK || is_ds4_buttons()) found = card.native;
        else if (view.page == ControllersView::BUTTONS) found = !card.native && card.pad.same_as(view.pad);
        else found = card.pad.is_dualsense() && card.pad.bluetooth;
    }
    goneReads = found ? 0 : goneReads + 1;
    if (goneReads < 3) return;
    if (view.page == ControllersView::BUTTONS) {
        if (view.dialog == ControllersView::KEEP || view.dialog == ControllersView::KEEP_STICK) {
            view.profile.restore();
            pending = view.dialog == ControllersView::KEEP ? "Controller disconnected, the old buttons are back" : "Controller disconnected, the old setting is back";
        } else {
            pending = view.profile.edited() ? "Controller disconnected, changes not saved" : "Controller disconnected";
        }
    } else {
        pending = "Controller disconnected";
    }
    close_page();
}

void ControllersPage::rebuild_cards(int nativePads) {
    std::vector<PadCard> old;
    old.swap(view.cards);
    int selected = 0;
    for (size_t i = 0; i < view.status.pads.size() && view.cards.size() < 4; i++) {
        PadCard card;
        card.pad = view.status.pads[i];
        bool known = false;
        for (size_t o = 0; o < old.size(); o++) {
            if (old[o].native || !old[o].pad.same_as(card.pad)) continue;
            known = true;
            card.changes = old[o].changes;
            if ((int)o == view.selected) selected = (int)view.cards.size();
        }
        if (!known || (reloadCards && shown)) {
            ButtonProfile profile;
            profile.load(card.pad, view.status);
            card.changes = profile.changes();
        }
        view.cards.push_back(card);
    }
    if (nativePads > 0 && shown && reloadCards) load_ds4();
    if (shown && reloadCards && !is_kbm()) load_kbm();
    if (shown) reloadCards = false;
    ButtonProfile ds4;
    ds4.load(view.ds4.s[0]);
    int firstNative = (int)view.cards.size(), oldNative = -1;
    for (size_t o = 0; o < old.size(); o++) {
        if (old[o].native && oldNative < 0) oldNative = (int)o;
    }
    for (int i = 0; i < nativePads && view.cards.size() < 4; i++) {
        PadCard card;
        card.native = true;
        card.changes = ds4.changes();
        if (oldNative >= 0 && view.selected == oldNative + i) selected = firstNative + i;
        view.cards.push_back(card);
    }
    view.selected = selected;
}

void ControllersPage::close_page() {
    if ((view.dialog == ControllersView::ASSIGN || view.dialog == ControllersView::STICK) && !is_ds4_buttons()) ask_for_button(askId, 0);
    view.dialog = ControllersView::NO_DIALOG;
    view.page = ControllersView::LIST;
    view.testMode = false;
    goneReads = 0;
    reloadCards = true;
    settleFrames = SETTLE_FRAMES / 2;
}

void ControllersPage::vibrate(int slot, bool on) {
    findFrames = on ? FIND_FRAMES : 0;
    send_vibe_to_daemon(on ? 255 : 0, on ? 255 : 0, (uint8_t)slot);
}

void ControllersPage::stop() {
    shown = false;
    reloadCards = true; // a setting may change what the buttons are called
    if (findFrames > 0) vibrate(0, false);
}

void ControllersPage::filter(PadInput& input) {
    // While the app waits for a button or a stick, nothing is a command
    if (settleFrames <= 0 && view.dialog != ControllersView::ASSIGN && view.dialog != ControllersView::STICK) return;
    if (settleFrames <= 0 && is_ds4_buttons()) {
        assignPressed |= input.pressed;
        input.pressed = input.nav = input.held = 0;
        return;
    }
    if (settleFrames <= 0 && is_kbm()) return; // Circle of a controller cancels
    if (settleFrames > 0) settleFrames--;
    int slot = input.activeSlot;
    input = PadInput();
    input.activeSlot = slot;
}

// =============================================================================
// Commands
// =============================================================================
std::string ControllersPage::update(uint32_t pressed, PadInput& input, int& leaveFrames, ConfigManager& config) {
    shown = true;
    std::string message = pending;
    pending.clear();
    if (findFrames > 0 && --findFrames == 0) vibrate(0, false);

    std::string result;
    if (view.page == ControllersView::LIST) result = update_list(pressed, config.getConfig());
    else if (view.page == ControllersView::CONNECT) update_connect(pressed, config);
    else if (is_kbm()) result = view.dialog != ControllersView::NO_DIALOG ? update_kbm_dialog(pressed) : update_kbm(pressed, input, leaveFrames);
    else if (view.page == ControllersView::DUALSENSE) result = update_dualsense(pressed, config);
    else if (view.page == ControllersView::DUALSHOCK) result = view.dialog != ControllersView::NO_DIALOG ? update_ds4_dialog(pressed) : update_dualshock(pressed);
    else if (view.dialog == ControllersView::STICK || view.dialog == ControllersView::KEEP_STICK) result = update_stick(pressed);
    else if (view.dialog != ControllersView::NO_DIALOG) result = update_dialog(pressed);
    else result = update_buttons(pressed, input, leaveFrames);
    return result.empty() ? message : result;
}

std::string ControllersPage::update_list(uint32_t pressed, const AppConfig& cfg) {
    int count = (int)view.cards.size(), lines = count + 2, line = view.line == ControllersView::PADS && count ? view.selected : count + (view.line == ControllersView::KBM_LINE);
    if (pressed & ORBIS_PAD_BUTTON_UP) line = (line + lines - 1) % lines;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) line = (line + 1) % lines;
    if (pressed & PAD_VERTICAL) {
        view.line = line < count ? ControllersView::PADS : line == count ? ControllersView::CONNECT_LINE : ControllersView::KBM_LINE;
        if (line < count) view.selected = line;
    }
    if (view.line == ControllersView::CONNECT_LINE && (pressed & ORBIS_PAD_BUTTON_CROSS)) {
        open_connect(cfg);
    } else if (view.line == ControllersView::KBM_LINE && (pressed & ORBIS_PAD_BUTTON_CROSS)) {
        load_kbm();
        view.kbm.card = 0;
        view.testMode = false;
        view.page = ControllersView::KBM;
    }
    if (view.line != ControllersView::PADS || count == 0) return "";

    const PadCard card = *view.current();
    if (card.native) {
        if (pressed & ORBIS_PAD_BUTTON_CROSS) {
            load_ds4();
            ds4Back = ControllersView::LIST;
            open_ds4_buttons();
        } else if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
            load_ds4();
            view.ds4Card = 0;
            view.page = ControllersView::DUALSHOCK;
        }
        return "";
    }
    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
        if (card.pad.waits_for_grip()) return "First choose how to hold it: L + R, or SL + SR";
        open_buttons(card);
    } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        if (card.pad.slot == 0 || !card.pad.vibration) return "This controller cannot vibrate now";
        if (findFrames > 0) vibrate(0, false);
        vibrate(card.pad.slot, true);
    } else if ((pressed & ORBIS_PAD_BUTTON_TRIANGLE) && card.pad.is_dualsense() && card.pad.bluetooth) {
        view.page = ControllersView::DUALSENSE;
    }
    return "";
}

void ControllersPage::open_buttons(const PadCard& card) {
    view.pad = card.pad;
    view.profile = ButtonProfile();
    view.profile.load(card.pad, view.status);
    view.row = 0;
    view.testMode = false;
    view.dialog = ControllersView::NO_DIALOG;
    view.page = ControllersView::BUTTONS;
}

std::string ControllersPage::update_buttons(uint32_t pressed, PadInput& input, int& leaveFrames) {
    if (pressed != 0 || view.testMode) {
        if (!view.testMode && (pressed & ORBIS_PAD_BUTTON_R3) && view.profile.edited()) return "Save first: go back with Circle, then try the buttons";
        if (update_test_mode(view.testMode, leaveFrames, input) || view.testMode) return "";
    }
    int move = ((pressed & ORBIS_PAD_BUTTON_DOWN) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_UP) ? 1 : 0);
    if (move != 0) {
        int rows = ACT_COUNT + view.profile.extra_count() + view.profile.stick_count();
        do view.row = (view.row + rows + move) % rows;
        while (is_ds4_buttons() && (view.row == ACT_PS || view.row == ACT_SHARE)); // the PS4 keeps these two
    }
    int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_LEFT) ? 1 : 0);
    const bool stick = view.row >= ACT_COUNT + view.profile.extra_count();
    if (stick) step = 0;
    if (step != 0 && view.row >= ACT_COUNT) view.profile.cycle_extra(view.row - ACT_COUNT, step);
    else if (step != 0) view.profile.cycle(view.row, step);

    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        if (is_ds4_buttons()) return save_ds4_buttons();
        if (!view.profile.edited()) {
            close_page();
            return "";
        }
        if (!view.profile.save()) return "The buttons could not be saved";
        view.dialog = ControllersView::KEEP;
        view.dialogFrames = view.dialogTotal = KEEP_FRAMES;
        settleFrames = SETTLE_FRAMES;
    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
        if (view.pad.slot == 0 && !is_ds4_buttons()) return "This controller is not used by a player yet";
        if (stick) return start_stick();
        view.dialog = ControllersView::ASSIGN;
        view.dialogFrames = view.dialogTotal = ASSIGN_FRAMES;
        assignPressed = 0;
        if (!is_ds4_buttons()) ask_for_button(++askId, view.pad.slot);
    } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        view.profile.reset_defaults();
        return view.profile.stick_count() ? "Default buttons and sticks. Go back to save them" : "Default buttons. Go back to save them";
    } else if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
        view.profile.undo();
        return "Changes undone";
    }
    return "";
}

std::string ControllersPage::update_dialog(uint32_t pressed) {
    view.dialogFrames--;
    if (view.dialog == ControllersView::ASSIGN) {
        int source = 0;
        bool ds4 = is_ds4_buttons();
        bool answered = ds4 ? assignPressed != 0 : view.dialogFrames % 3 == 0 && get_asked_button(askId, source);
        if (ds4 && answered) while (!(assignPressed >> source++ & 1)) {} // the lowest bit, counted from 1
        if (!answered && view.dialogFrames > 0) return "";
        view.dialog = ControllersView::NO_DIALOG;
        settleFrames = SETTLE_FRAMES / 4;
        if (!answered) {
            if (!ds4) ask_for_button(askId, 0);
            return "No button was pressed, nothing changed";
        }
        if (!view.profile.has_source(source)) return "This button cannot be changed";
        if (view.row >= ACT_COUNT) return view.profile.copy_to_extra(view.row - ACT_COUNT, source) ? "" : "Press one of the normal buttons";
        view.profile.assign(view.row, source);
        return "";
    }

    bool keep = (pressed & ORBIS_PAD_BUTTON_CROSS) != 0;
    if (!keep && !(pressed & ORBIS_PAD_BUTTON_CIRCLE) && view.dialogFrames > 0) return "";
    if (!keep) view.profile.restore();
    close_page();
    if (!keep) settleFrames = SETTLE_FRAMES;
    return keep ? "New buttons saved" : "The old buttons are back";
}

// Sticks of a generic controller: push up, push right, then try it
std::string ControllersPage::start_stick() {
    // The new setting is saved to be tried, and buttons that nobody confirmed must not be saved with it
    if (view.profile.edited()) return "Save first: go back with Circle, then set the stick";
    view.dialog = ControllersView::STICK;
    view.stickStep = 0;
    view.dialogFrames = view.dialogTotal = STICK_FRAMES;
    ask_for_axis(++askId, view.pad.slot, 0);
    return "";
}

std::string ControllersPage::update_stick(uint32_t pressed) {
    view.dialogFrames--;
    if (view.dialog == ControllersView::STICK) {
        int found = 0;
        bool answered = view.dialogFrames % 3 == 0 && get_asked_button(askId, found) && found != 0;
        if (!answered && view.dialogFrames > 0) return "";
        if (answered && view.stickStep == 0) {
            stickUp = found;
            view.stickStep = 1;
            view.dialogFrames = STICK_FRAMES;
            ask_for_axis(++askId, view.pad.slot, abs(stickUp));
            return "";
        }
        view.dialog = ControllersView::NO_DIALOG;
        settleFrames = SETTLE_FRAMES / 4;
        if (!answered) {
            ask_for_button(askId, 0);
            return "The stick was not moved, nothing changed";
        }
        view.profile.set_stick(view.row - ACT_COUNT, stickUp, found);
        if (!view.profile.edited()) return "This stick is already set like that";
        if (!view.profile.save()) {
            view.profile.undo();
            return "The setting could not be saved";
        }
        view.dialog = ControllersView::KEEP_STICK;
        view.dialogFrames = view.dialogTotal = KEEP_STICK_FRAMES;
        settleFrames = SETTLE_FRAMES;
        return "";
    }

    bool keep = (pressed & ORBIS_PAD_BUTTON_CROSS) != 0;
    if (!keep && !(pressed & ORBIS_PAD_BUTTON_CIRCLE) && view.dialogFrames > 0) return "";
    view.dialog = ControllersView::NO_DIALOG;
    if (keep) return "Stick saved";
    view.profile.restore();
    view.profile.load(view.pad, view.status);
    settleFrames = SETTLE_FRAMES;
    return "The old setting is back";
}

// The next value of the list, also from a value that somebody wrote by hand
static uint8_t next_value(const int* list, int count, int value, int step) {
    if (step > 0) {
        for (int i = 0; i < count; i++) if (list[i] > value) return (uint8_t)list[i];
    } else {
        for (int i = count - 1; i >= 0; i--) if (list[i] < value) return (uint8_t)list[i];
    }
    return (uint8_t)value;
}

std::string ControllersPage::update_dualsense(uint32_t pressed, ConfigManager& config) {
    AppConfig& cfg = config.getConfig();
    enum { VIBRATION = 3, GAME_AUDIO = 7, VOLUME = 8, MUTE_BUTTON = 9, CARDS = 11 };
    static const int STRENGTHS[] = { 0, 25, 50, 75, 100 };
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        close_page();
        return "";
    }
    if (pressed & ORBIS_PAD_BUTTON_UP) view.dsCard = (view.dsCard + CARDS - 1) % CARDS;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) view.dsCard = (view.dsCard + 1) % CARDS;

    int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_LEFT) ? 1 : 0);
    if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && view.dsCard == VIBRATION) {
        // The controller that opened this page
        const PadCard* card = view.selected >= 0 && view.selected < (int)view.cards.size() ? &view.cards[view.selected] : NULL;
        if (cfg.rumble_index == 1) return "First turn on Controller Vibration in Settings";
        if (cfg.ds_vibration == 0) return "The vibration of the DualSense is off";
        if (!card || !card->pad.is_dualsense() || card->pad.slot == 0 || !card->pad.vibration) return "This controller cannot vibrate now";
        if (findFrames > 0) vibrate(0, false);
        vibrate(card->pad.slot, true);
        return "";
    }
    bool mute = (pressed & ORBIS_PAD_BUTTON_SQUARE) && view.dsCard == VOLUME;
    if (step == 0 && !mute) return "";

    struct { int* value; int count; } options[CARDS] = { // same order as UI::render_dualsense
        { &cfg.ds_lightbar_mode, (int)ConfigManager::DS_LIGHTBAR_OPTIONS.size() },
        { &cfg.ds_lightbar_color, (int)ConfigManager::DS_COLOR_OPTIONS.size() },
        { &cfg.ds_brightness, (int)ConfigManager::DS_BRIGHTNESS_OPTIONS.size() },
        { &cfg.ds_vibration, 101 },
        { &cfg.ds_trigger_mode, (int)ConfigManager::DS_TRIGGER_OPTIONS.size() },
        { &cfg.ds_trigger_target, (int)ConfigManager::DS_TRIGGER_TARGET_OPTIONS.size() },
        { &cfg.ds_player_leds, (int)ConfigManager::DS_PLAYER_LEDS_OPTIONS.size() },
        { &cfg.ds_game_audio, 0 },
        { &cfg.ds_speaker_volume, 101 },
        { &cfg.ds_mute_action, 0 },
        { &cfg.ds_bt_mode, (int)ConfigManager::DS_BT_MODE_OPTIONS.size() }
    };
    int& value = *options[view.dsCard].value;
    int old = value;
    if (view.dsCard == GAME_AUDIO) {
        uint32_t fw = view.status.fw_bcd;
        if (!value && fw != 0 && fw != 0x0900) return "Game Audio works only on PS4 firmware 9.00";
        if (!value && !Installer::setAudioPluginEnabled(true)) return "The game audio plugin could not be installed";
        if (value) Installer::setAudioPluginEnabled(false);
        value ^= 1;
        config.save();
        notify_daemon_reload();
        return value ? "On. Restart the game. Plugins must be on in the GoldHEN settings" : "Game Audio is off";
    }
    if (mute) {
        value = value > 0 ? 0 : 80;
    } else if (view.dsCard == VIBRATION) {
        value = next_value(STRENGTHS, 5, value, step);
    } else if (view.dsCard == MUTE_BUTTON) {
        value ^= 1;
    } else {
        value += view.dsCard == VOLUME ? step * 5 : step;
        if (value < 0) value = 0;
        if (value > options[view.dsCard].count - 1) value = options[view.dsCard].count - 1;
    }
    if (value == old) return "";
    config.save();
    notify_daemon_reload();
    return "";
}

// =============================================================================
// Original DualShock 4. OneFamily does not read it: the plugin in the game uses these settings
// =============================================================================
static const int PERCENTS[] = { 0, 5, 8, 10, 12, 15, 20, 25, 30, 40, 50 };
static const int VIBRATIONS[] = { 0, 35, 70, 100 };

void ControllersPage::show_as_game(OrbisPadData& data) const {
    if (is_ds4_buttons() && view.testMode) of_ds4_apply(&view.ds4_settings(), &data);
}

void ControllersPage::load_ds4() {
    load_ds4_config(view.ds4);
    view.ds4Conflict = Installer::isGamepadHelperOn();
    int32_t selected = view.ds4User > 0 ? view.ds4Users[view.ds4User].id : 0;
    view.ds4User = 0;
    view.ds4Users.assign(1, Ds4User());
    view.ds4Users[0].id = 0;
    view.ds4Users[0].name = "All users";
    OrbisUserServiceLoginUserIdList list;
    if (sceUserServiceGetLoginUserIdList(&list) != 0) return;
    for (int i = 0; i < 4; i++) {
        if (list.userId[i] == ORBIS_USER_SERVICE_USER_ID_INVALID || list.userId[i] == 0) continue;
        Ds4User user;
        char name[32] = { 0 };
        user.id = list.userId[i];
        user.name = sceUserServiceGetUserName(user.id, name, sizeof(name) - 1) == 0 && name[0] ? std::string(name) : format("User %d", i + 1);
        if (user.id == selected) view.ds4User = (int)view.ds4Users.size();
        view.ds4Users.push_back(user);
    }
}

void ControllersPage::open_ds4_buttons() {
    view.pad = PadStatus();
    view.pad.type = "ds4";
    view.pad.name = "DualShock 4";
    view.profile = ButtonProfile();
    view.profile.load(view.ds4_settings());
    view.row = 0;
    view.testMode = false;
    view.dialog = ControllersView::NO_DIALOG;
    view.page = ControllersView::BUTTONS;
}

std::string ControllersPage::save_ds4_buttons() {
    bool edited = view.profile.edited();
    if (edited) {
        OfDs4Config before = view.ds4;
        OfDs4Settings* settings = of_ds4_add(&view.ds4, view.ds4Users[view.ds4User].id);
        if (settings) view.profile.store(*settings);
        if (!settings || !save_ds4_config(view.ds4)) {
            view.ds4 = before;
            return "The buttons could not be saved";
        }
    }
    if (ds4Back == ControllersView::LIST && (!edited || view.ds4.enabled)) {
        close_page();
    } else {
        view.page = ControllersView::DUALSHOCK;
        settleFrames = SETTLE_FRAMES / 4;
        if (edited && !view.ds4.enabled && !view.ds4Conflict) view.dialog = ControllersView::TURN_ON;
    }
    reloadCards = true;
    return !edited ? "" : view.ds4.enabled ? "Saved. Restart the game to use the new buttons" : "Saved. They work when the changes in games are on";
}

std::string ControllersPage::update_ds4_dialog(uint32_t pressed) {
    if (!(pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE))) return "";
    view.dialog = ControllersView::NO_DIALOG;
    settleFrames = SETTLE_FRAMES / 4;
    if (!(pressed & ORBIS_PAD_BUTTON_CROSS)) return "";
    if (!Installer::setDs4PluginEnabled(true)) return "The plugin could not be installed";
    view.ds4.enabled = 1;
    if (!save_ds4_config(view.ds4)) {
        view.ds4.enabled = 0;
        Installer::setDs4PluginEnabled(false);
        return "The settings could not be saved";
    }
    return "On. Restart the game. Plugins must be on in the GoldHEN settings";
}

std::string ControllersPage::update_dualshock(uint32_t pressed) {
    enum { TURN = 0, USER, BUTTONS, LEFT, RIGHT, L2, R2, VIBRATION, CARDS }; // same order as UI::render_dualshock
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        close_page();
        return "";
    }
    if (pressed & ORBIS_PAD_BUTTON_UP) view.ds4Card = (view.ds4Card + CARDS - 1) % CARDS;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) view.ds4Card = (view.ds4Card + 1) % CARDS;

    int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_LEFT) ? 1 : 0);
    if (view.ds4Card == BUTTONS && ((pressed & ORBIS_PAD_BUTTON_CROSS) || step > 0)) {
        ds4Back = ControllersView::DUALSHOCK;
        open_ds4_buttons();
        return "";
    }
    OfDs4Config before = view.ds4;
    if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && view.ds4_own()) {
        of_ds4_remove(&view.ds4, view.ds4Users[view.ds4User].id);
        if (save_ds4_config(view.ds4)) return format("%s uses the settings of All users again", view.ds4_user_name().c_str());
        view.ds4 = before;
        return "The settings could not be saved";
    }
    if (step == 0) return "";

    if (view.ds4Card == TURN) {
        if (!view.ds4.enabled) {
            view.ds4Conflict = Installer::isGamepadHelperOn();
            if (view.ds4Conflict) return "Take gamepad_helper out of plugins.ini first";
            view.dialog = ControllersView::TURN_ON;
            return "";
        }
        view.ds4.enabled = 0;
        bool saved = save_ds4_config(view.ds4), removed = Installer::setDs4PluginEnabled(false);
        if (!saved && !removed) view.ds4 = before; // one of the two is enough
        return saved || removed ? "Off. Restart the game" : "The settings could not be saved";
    }
    if (view.ds4Card == USER) {
        int next = view.ds4User + step;
        if (next >= 0 && next < (int)view.ds4Users.size()) view.ds4User = next;
        return "";
    }
    if (view.ds4Card == BUTTONS) return "";

    OfDs4Settings changed = view.ds4_settings();
    uint8_t* values[CARDS] = { NULL, NULL, NULL, &changed.left, &changed.right, &changed.l2, &changed.r2, &changed.vibration };
    uint8_t& value = *values[view.ds4Card];
    uint8_t old = value;
    if (view.ds4Card == VIBRATION) value = next_value(VIBRATIONS, 4, value, step);
    else value = next_value(PERCENTS, sizeof(PERCENTS) / sizeof(PERCENTS[0]), value, step);
    if (value == old) return "";
    OfDs4Settings* settings = of_ds4_add(&view.ds4, view.ds4Users[view.ds4User].id); // the first change makes them its own
    if (settings) {
        changed.user_id = settings->user_id;
        *settings = changed;
    }
    if (settings && save_ds4_config(view.ds4)) return "";
    view.ds4 = before;
    return "The settings could not be saved";
}
