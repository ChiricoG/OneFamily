#include "controllers_page.h"
#include "installer.h"

#include <fcntl.h>
#include <string.h>
#include <orbis/libkernel.h>

static const int ASSIGN_FRAMES = 300;   // 5 s
static const int KEEP_FRAMES = 600;     // 10 s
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
    int native = connectedPads > used ? connectedPads - used : 0, shown = 0;
    for (size_t i = 0; i < view.cards.size(); i++) shown += view.cards[i].native ? 1 : 0;
    extraPads = native > shown ? extraPads + 1 : 0;
    rebuild_cards(native > shown && extraPads < 4 ? shown : native);

    // The controller of the open page went away
    bool found = view.page == ControllersView::LIST;
    for (size_t i = 0; i < view.cards.size() && !found; i++) {
        const PadCard& card = view.cards[i];
        if (view.page == ControllersView::BUTTONS) found = card.pad.same_as(view.pad);
        else found = card.pad.is_dualsense() && card.pad.bluetooth;
    }
    goneReads = found ? 0 : goneReads + 1;
    if (goneReads < 3) return;
    if (view.page == ControllersView::BUTTONS) {
        if (view.dialog == ControllersView::KEEP) {
            view.profile.restore();
            pending = "Controller disconnected, the old buttons are back";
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
    if (shown) reloadCards = false;
    int firstNative = (int)view.cards.size(), oldNative = -1;
    for (size_t o = 0; o < old.size(); o++) {
        if (old[o].native && oldNative < 0) oldNative = (int)o;
    }
    for (int i = 0; i < nativePads && view.cards.size() < 4; i++) {
        PadCard card;
        card.native = true;
        if (oldNative >= 0 && view.selected == oldNative + i) selected = firstNative + i;
        view.cards.push_back(card);
    }
    view.selected = selected;
}

void ControllersPage::close_page() {
    if (view.dialog == ControllersView::ASSIGN) ask_for_button(askId, 0);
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
    // While the app waits for a button, nothing is a command
    if (settleFrames <= 0 && view.dialog != ControllersView::ASSIGN) return;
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
    if (view.page == ControllersView::LIST) result = update_list(pressed);
    else if (view.page == ControllersView::DUALSENSE) result = update_dualsense(pressed, config);
    else if (view.dialog != ControllersView::NO_DIALOG) result = update_dialog(pressed);
    else result = update_buttons(pressed, input, leaveFrames);
    return result.empty() ? message : result;
}

std::string ControllersPage::update_list(uint32_t pressed) {
    int count = (int)view.cards.size();
    if (count == 0) return "";
    if (pressed & ORBIS_PAD_BUTTON_UP) view.selected = (view.selected + count - 1) % count;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) view.selected = (view.selected + 1) % count;

    const PadCard card = *view.current();
    if (card.native) {
        return (pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_SQUARE)) ? "OneFamily does not control this controller" : "";
    }
    if (pressed & ORBIS_PAD_BUTTON_CROSS) {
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
    if (pressed & ORBIS_PAD_BUTTON_UP) view.row = (view.row + ACT_COUNT - 1) % ACT_COUNT;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) view.row = (view.row + 1) % ACT_COUNT;
    if (pressed & ORBIS_PAD_BUTTON_LEFT) view.profile.cycle(view.row, -1);
    if (pressed & ORBIS_PAD_BUTTON_RIGHT) view.profile.cycle(view.row, 1);

    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        if (!view.profile.edited()) {
            close_page();
            return "";
        }
        if (!view.profile.save()) return "The buttons could not be saved";
        view.dialog = ControllersView::KEEP;
        view.dialogFrames = view.dialogTotal = KEEP_FRAMES;
        settleFrames = SETTLE_FRAMES;
    } else if (pressed & ORBIS_PAD_BUTTON_CROSS) {
        if (view.pad.slot == 0) return "This controller is not used by a player yet";
        view.dialog = ControllersView::ASSIGN;
        view.dialogFrames = view.dialogTotal = ASSIGN_FRAMES;
        ask_for_button(++askId, view.pad.slot);
    } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        view.profile.reset_defaults();
        return "Default buttons. Go back to save them";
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
        bool answered = view.dialogFrames % 3 == 0 && get_asked_button(askId, source);
        if (!answered && view.dialogFrames > 0) return "";
        view.dialog = ControllersView::NO_DIALOG;
        settleFrames = SETTLE_FRAMES / 4;
        if (!answered) {
            ask_for_button(askId, 0);
            return "No button was pressed, nothing changed";
        }
        if (!view.profile.has_source(source)) return "This button cannot be changed";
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

std::string ControllersPage::update_dualsense(uint32_t pressed, ConfigManager& config) {
    AppConfig& cfg = config.getConfig();
    enum { GAME_AUDIO = 6, VOLUME = 7, MUTE_BUTTON = 8, CARDS = 10 };
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        close_page();
        return "";
    }
    if (pressed & ORBIS_PAD_BUTTON_UP) view.dsCard = (view.dsCard + CARDS - 1) % CARDS;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) view.dsCard = (view.dsCard + 1) % CARDS;

    int step = ((pressed & ORBIS_PAD_BUTTON_RIGHT) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_LEFT) ? 1 : 0);
    bool mute = (pressed & ORBIS_PAD_BUTTON_SQUARE) && view.dsCard == VOLUME;
    if (step == 0 && !mute) return "";

    struct { int* value; int count; } options[CARDS] = { // same order as UI::render_dualsense
        { &cfg.ds_lightbar_mode, (int)ConfigManager::DS_LIGHTBAR_OPTIONS.size() },
        { &cfg.ds_lightbar_color, (int)ConfigManager::DS_COLOR_OPTIONS.size() },
        { &cfg.ds_brightness, (int)ConfigManager::DS_BRIGHTNESS_OPTIONS.size() },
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
