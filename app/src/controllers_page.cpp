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
    const bool first = view.first_time();
    rebuild_cards(native > shown && extraPads < 4 ? shown : native);
    // The first controller of OneFamily arrives: it is the selected one, not "Connect Another"
    if (first && !view.first_time() && view.page == ControllersView::LIST) view.line = ControllersView::PADS;

    // The controller of the open page went away
    bool found = view.page == ControllersView::LIST || view.page == ControllersView::CONNECT || is_kbm();
    for (size_t i = 0; i < view.cards.size() && !found; i++) {
        const PadCard& card = view.cards[i];
        if (view.page == ControllersView::DUALSHOCK || is_ds4_buttons()) found = card.native;
        else if ((found = !card.native && card.pad.same_as(view.pad)) && view.page != ControllersView::BUTTONS) view.pad = card.pad; // battery, mode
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

void ControllersPage::leave() {
    if (!is_open()) return;
    close_page();
    settleFrames = 0;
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
    else if (view.page >= ControllersView::PAD && view.page <= ControllersView::SOUND) result = update_pad(pressed, config);
    else if (view.page == ControllersView::DUALSHOCK) result = view.dialog != ControllersView::NO_DIALOG ? update_ds4_dialog(pressed) : update_dualshock(pressed);
    else if (view.dialog == ControllersView::STICK || view.dialog == ControllersView::KEEP_STICK) result = update_stick(pressed);
    else if (view.dialog != ControllersView::NO_DIALOG) result = update_dialog(pressed);
    else result = update_buttons(pressed, input, leaveFrames);
    return result.empty() ? message : result;
}

// The controller shows which one it is
std::string ControllersPage::find(const PadStatus& pad, const AppConfig& cfg) {
    if (cfg.rumble_index == 1) return "First turn on Vibration in Settings";
    if (pad.is_dualsense() && cfg.ds_vibration == 0) return "The vibration of the DualSense is off";
    if (pad.slot == 0 || !pad.vibration) return "This controller cannot vibrate now";
    if (findFrames > 0) vibrate(0, false);
    vibrate(pad.slot, true);
    return "";
}

std::string ControllersPage::update_list(uint32_t pressed, const AppConfig& cfg) {
    static const ControllersView::Line LINES[] = { ControllersView::CONNECT_LINE, ControllersView::KBM_LINE, ControllersView::DS4_LINE, ControllersView::HELP_LINE };
    const bool first = view.first_time();
    view.line = view.shown_line();
    const int pads = first ? 0 : (int)view.cards.size(), lines = pads + (first ? 4 : 2);
    int line = view.selected;
    for (int i = 0; i < 4; i++) if (LINES[i] == view.line) line = pads + i;
    if (pressed & ORBIS_PAD_BUTTON_UP) line = (line + lines - 1) % lines;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) line = (line + 1) % lines;
    view.line = line < pads ? ControllersView::PADS : LINES[line - pads];
    if (line < pads) view.selected = line;

    const PadCard* card = view.line == ControllersView::PADS ? view.current() : NULL;
    if (card && !card->native && (pressed & ORBIS_PAD_BUTTON_SQUARE)) return find(card->pad, cfg);
    if (!(pressed & ORBIS_PAD_BUTTON_CROSS)) return "";
    if (view.line == ControllersView::CONNECT_LINE) {
        open_connect(cfg);
    } else if (view.line == ControllersView::KBM_LINE) {
        load_kbm();
        view.kbm.card = 0;
        view.testMode = false;
        view.page = ControllersView::KBM;
    } else if (view.line == ControllersView::HELP_LINE) {
        wantsTab = TAB_DIAGNOSTICS;
    } else if (view.line == ControllersView::DS4_LINE || (card && card->native)) {
        load_ds4();
        view.ds4Card = 0;
        view.page = ControllersView::DUALSHOCK;
    } else if (card) {
        if (card->pad.waits_for_grip()) return "First choose how to hold it: L + R, or SL + SR";
        view.pad = card->pad;
        view.padRow = view.subRow = 0;
        view.page = ControllersView::PAD;
    }
    return "";
}

void ControllersPage::open_buttons() {
    view.profile = ButtonProfile();
    view.profile.load(view.pad, view.status);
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
            view.page = ControllersView::PAD;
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
    view.dialog = ControllersView::NO_DIALOG;
    view.page = ControllersView::PAD;
    reloadCards = true;
    settleFrames = keep ? SETTLE_FRAMES / 2 : SETTLE_FRAMES;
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

// The page of one controller, and Lights, Adaptive Triggers and Sound of a DualSense
std::string ControllersPage::update_pad(uint32_t pressed, ConfigManager& config) {
    const bool sub = view.page != ControllersView::PAD;
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        if (sub) view.page = ControllersView::PAD;
        else close_page();
        return "";
    }
    const std::vector<PadRow> rows = view.rows(config.getConfig());
    const int count = (int)rows.size();
    int& selected = sub ? view.subRow : view.padRow;
    if (selected >= count) selected = count - 1; // one row less after a change of the settings
    if (pressed & ORBIS_PAD_BUTTON_UP) selected = (selected + count - 1) % count;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) selected = (selected + 1) % count;

    const PadRow row = rows[selected];
    const int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_LEFT) ? 1 : 0);
    if (!sub && (pressed & ORBIS_PAD_BUTTON_SQUARE)) return find(view.pad, config.getConfig());
    if ((pressed & ORBIS_PAD_BUTTON_CROSS) || step > 0) {
        view.subRow = sub ? view.subRow : 0;
        if (row == ROW_BUTTONS) { open_buttons(); return ""; }
        if (row == ROW_LIGHTS) { view.page = ControllersView::LIGHTS; return ""; }
        if (row == ROW_TRIGGERS) { view.page = ControllersView::TRIGGERS; return ""; }
        if (row == ROW_SOUND) { view.page = ControllersView::SOUND; return ""; }
        if (row == ROW_TRY) {
            if (view.pad.slot == 0) return "This controller is not used by a player yet";
            wantsTab = TAB_TESTER;
            return "";
        }
    }
    const bool mute = row == ROW_VOLUME && (pressed & ORBIS_PAD_BUTTON_SQUARE);
    return step || mute ? change_row(row, step, mute, config) : std::string();
}

std::string ControllersPage::change_row(PadRow row, int step, bool mute, ConfigManager& config) {
    static const int STRENGTHS[] = { 0, 25, 50, 75, 100 };
    AppConfig& cfg = config.getConfig();
    int* option = NULL;
    int count = 2;
    #define CHOICE(field, list) option = &cfg.field; count = (int)ConfigManager::list.size()
    switch (row) {
        case ROW_LIGHTBAR:       CHOICE(ds_lightbar_mode, DS_LIGHTBAR_OPTIONS); break;
        case ROW_COLOR:          CHOICE(ds_lightbar_color, DS_COLOR_OPTIONS); break;
        case ROW_BRIGHTNESS:     CHOICE(ds_brightness, DS_BRIGHTNESS_OPTIONS); break;
        case ROW_PLAYER_LIGHTS:  CHOICE(ds_player_leds, DS_PLAYER_LEDS_OPTIONS); break;
        case ROW_TRIGGER_EFFECT: CHOICE(ds_trigger_mode, DS_TRIGGER_OPTIONS); break;
        case ROW_TRIGGER_TARGET: CHOICE(ds_trigger_target, DS_TRIGGER_TARGET_OPTIONS); break;
        case ROW_MUTE_BUTTON:    CHOICE(ds_mute_action, DS_MUTE_OPTIONS); break;
        case ROW_BT_MODE:        CHOICE(ds_bt_mode, DS_BT_MODE_OPTIONS); break;
        case ROW_LAYOUT:         CHOICE(switch_index, SWITCH_OPTIONS); break;
        case ROW_BACK_BUTTON:    CHOICE(back_button_index, BACK_BUTTON_OPTIONS); break;
        case ROW_SHORTCUT:       CHOICE(combo_modifier_index, COMBO_MODIFIER_OPTIONS); break;
        case ROW_VIBRATION:      option = &cfg.ds_vibration; break;
        case ROW_VOLUME:         option = &cfg.ds_speaker_volume; break;
        case ROW_GAME_AUDIO:     option = &cfg.ds_game_audio; break;
        case ROW_SIMPLE:         option = &cfg.more_bluetooth; break;
        default:                 return ""; // it opens a page
    }
    #undef CHOICE
    int& value = *option;
    const int old = value;
    std::string message;
    if (row == ROW_GAME_AUDIO) {
        uint32_t fw = view.status.fw_bcd;
        if (!value && fw != 0 && fw < 0x0900) return "Game Audio needs firmware 9.00 or later";
        if (!value && !Installer::setAudioPluginEnabled(true)) return "The game audio plugin could not be installed";
        if (value) Installer::setAudioPluginEnabled(false);
        value ^= 1;
        message = value ? "On. Restart the game. Plugins must be on in the GoldHEN settings" : "Game Audio is off";
    } else if (row == ROW_SIMPLE) {
        value = value == 2 ? 1 : 2;
    } else if (row == ROW_VIBRATION) {
        value = next_value(STRENGTHS, 5, value, step);
    } else if (row == ROW_VOLUME) {
        value = mute ? (value > 0 ? 0 : 80) : value + step * 5;
        if (value < 0) value = 0;
        if (value > 100) value = 100;
    } else if (count == 2) {
        value ^= 1;
    } else {
        value += step;
        if (value < 0) value = 0;
        if (value > count - 1) value = count - 1;
    }
    if (value == old) return "";
    config.save();
    notify_daemon_reload();
    return message;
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
    view.page = ControllersView::DUALSHOCK;
    settleFrames = SETTLE_FRAMES / 4;
    if (edited && !view.ds4.enabled && !view.ds4Conflict) view.dialog = ControllersView::TURN_ON;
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
