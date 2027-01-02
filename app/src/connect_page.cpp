#include "controllers_page.h"
#include "i18n.h"

#include <stdio.h>

// Connect by Bluetooth: the user says which controller it is, and the app turns on what the PS4 needs for it.
// - Xbox with Bluetooth Low Energy: the payload searches for them and connects the one that the user chooses, only when it
//   is asked. States and steps: daemon/include/ble_search.h
// - The others are paired in the PS4 settings: a guide follows what happens.

static const int ANSWER_FRAMES = 300;
static const int CONFIRM_FRAMES = 240;
enum { NINTENDO = 1, NINTENDO_SIMPLE, OLD_XBOX, XBOX_LE, BOTH }; // more_bluetooth
enum { MORE_ON = 1, MORE_MISSING, MORE_CRASHED, MORE_FAILED };   // status.more_bluetooth

static void not_possible(SearchView& v, const std::string& title, const std::string& text, bool report = false) {
    v.page = SearchView::NOT_POSSIBLE;
    v.title = title;
    v.text = text;
    v.report = report;
}

// All of them together did not work on this PS4
static bool both_failed(const AppConfig& cfg, const HidStatus& st) {
    return cfg.more_bluetooth == BOTH && st.more_setting == BOTH && st.more_bluetooth != MORE_ON;
}

// The setting for this kind of controller. One that is on already stays on, if this PS4 can
static int brand_for(int kind, const AppConfig& cfg, const HidStatus& st) {
    const int now = both_failed(cfg, st) ? 0 : cfg.more_bluetooth, own = kind == SearchView::XBOX ? XBOX_LE : kind == SearchView::SWITCH ? NINTENDO : OLD_XBOX;
    if (now == BOTH || now == own || (now == NINTENDO_SIMPLE && own == NINTENDO)) return now;
    return now && now != NINTENDO_SIMPLE && st.bluetooth_both == 1 ? (int)BOTH : own; // Simple was chosen because something did not work
}

static const char* brand_name(int brand) {
    return brand == NINTENDO || brand == NINTENDO_SIMPLE ? "Nintendo" : brand == OLD_XBOX ? "Older Xbox One" : brand == XBOX_LE ? "Xbox" : "";
}

void ControllersPage::show_choices(const AppConfig& cfg) {
    const HidStatus& st = view.status;
    SearchView& v = view.search;
    const int now = cfg.more_bluetooth;
    const bool on = st.more_bluetooth == MORE_ON, brand = v.kind >= SearchView::XBOX;
    v.used[SearchView::EDGE] = cfg.dualsense_edge && st.edge_state == MORE_ON;
    v.used[SearchView::XBOX] = on && (now == XBOX_LE || now == BOTH);
    v.used[SearchView::SWITCH] = on && (now == NINTENDO || now == NINTENDO_SIMPLE || now == BOTH);
    v.used[SearchView::OLD_XBOX] = on && (now == OLD_XBOX || now == BOTH);
    const int state = st.more_setting == now ? st.more_bluetooth : 0;
    v.set[SearchView::EDGE] = cfg.dualsense_edge != 0;
    v.set[SearchView::XBOX] = now == XBOX_LE || now == BOTH;
    v.set[SearchView::SWITCH] = now == NINTENDO || now == NINTENDO_SIMPLE || now == BOTH;
    v.set[SearchView::OLD_XBOX] = now == OLD_XBOX || now == BOTH;
    for (int i = SearchView::EDGE; i < SearchView::KINDS; i++) v.trouble[i] = v.set[i] && (i == SearchView::EDGE ? st.edge_state : state) > MORE_ON;
    v.cablePairs = cfg.ds_usb_pair != 0;
    const int next = brand ? brand_for(v.kind, cfg, st) : now;
    v.otherBrand = next != now && next != BOTH ? brand_name(now) : "";
    v.addsTo = next != now && next == BOTH ? brand_name(now) : "";
}

void ControllersPage::set_brand(ConfigManager& config, int brand) {
    AppConfig& cfg = config.getConfig();
    if (cfg.more_bluetooth == brand) return;
    cfg.more_bluetooth = brand;
    config.save();
    notify_daemon_reload();
}

static bool is_kind(const PadStatus& p, int kind) {
    if (!p.bluetooth) return false;
    if (kind == SearchView::DUALSENSE) return p.is_dualsense() && p.pid != 0x0DF2;
    if (kind == SearchView::EDGE) return p.is_dualsense() && (p.pid == 0x0DF2 || p.model_unknown);
    return p.vid == (kind == SearchView::SWITCH ? 0x057E : 0x045E);
}

static int count_kind(const HidStatus& st, int kind) {
    int n = 0;
    for (size_t i = 0; i < st.pads.size(); i++) n += is_kind(st.pads[i], kind) ? 1 : 0;
    return n;
}

// Square in the list. A DualSense is always possible: for it the button is about the cable
void ControllersPage::turn_off(ConfigManager& config) {
    SearchView& v = view.search;
    AppConfig& cfg = config.getConfig();
    if (v.kind == SearchView::DUALSENSE) {
        cfg.ds_usb_pair ^= 1;
        config.save();
        notify_daemon_reload();
        return;
    }
    if (!v.set[v.kind]) return;
    const bool both = cfg.more_bluetooth == BOTH;
    if (confirmKind != v.kind && (count_kind(view.status, v.kind) || (both && count_kind(view.status, SearchView::XBOX) && v.kind != SearchView::SWITCH))) {
        confirmKind = v.kind;
        confirmFrames = CONFIRM_FRAMES;
        pending = "Press Square again: the connected ones turn off";
        return;
    }
    confirmKind = -1;
    if (v.kind == SearchView::EDGE) {
        cfg.dualsense_edge = 0;
        config.save();
        notify_daemon_reload();
    } else {
        set_brand(config, !both ? 0 : v.kind == SearchView::SWITCH ? (int)XBOX_LE : (int)NINTENDO);
    }
    pending = "Turned off";
}

void ControllersPage::open_connect(const AppConfig& cfg) {
    const int kind = view.search.kind; // the one of the last time
    view.search = SearchView();
    view.search.kind = kind;
    view.search.page = SearchView::CHOOSE;
    searchId = 0;
    view.page = ControllersView::CONNECT;
    show_choices(cfg);
}

void ControllersPage::start_kind(ConfigManager& config) {
    const HidStatus& st = view.status;
    SearchView& v = view.search;
    AppConfig& cfg = config.getConfig();
    const char* title = NULL;
    std::string text;
    if (!payloadRuns) {
        title = "OneFamily is not running";
        text = "The Info page says what to do.";
    } else if (v.kind == SearchView::XBOX && st.fw_bcd && st.fw_bcd < 0x0900) {
        char fw[16];
        snprintf(fw, sizeof(fw), "%x.%02x", st.fw_bcd >> 8, st.fw_bcd & 0xFF);
        title = "Not on this PS4";
        text = format("These controllers need firmware 9.00 or later. This PS4 has %s. Use a cable.", fw);
    } else if (v.kind == SearchView::XBOX ? st.ble_state < 0 || st.more_setting < 0 : v.kind == SearchView::EDGE ? st.edge_state < 0 : v.kind != SearchView::DUALSENSE && st.more_setting < 0) {
        title = "Restart the PS4";
        text = "The old version of OneFamily is still running. The new one starts after a restart.";
    }
    if (title) {
        v.page = SearchView::CANNOT;
        v.title = title;
        v.text = text;
        return;
    }
    if (v.kind == SearchView::XBOX) { // the setting changes with the connection, not with the search
        v.page = SearchView::READY;
        v.stopped = st.ble_stopped;
        return;
    }
    v.page = SearchView::GUIDE;
    v.guide = GuideView();
    v.guide.step = 1;
    v.guide.cable = v.kind == SearchView::DUALSENSE && st.cable_pairing == 1;
    searchFrames = 0;
    guideBefore = cfg.more_bluetooth;
    guideCount = count_kind(st, v.kind);
    guideSlots = 0;
    for (size_t i = 0; i < st.pads.size(); i++) if (is_kind(st.pads[i], v.kind) && st.pads[i].slot > 0) guideSlots |= 1u << st.pads[i].slot;
    if (v.kind == SearchView::EDGE && !cfg.dualsense_edge) {
        cfg.dualsense_edge = 1;
        config.save();
        notify_daemon_reload();
    } else if (v.kind == SearchView::SWITCH || v.kind == SearchView::OLD_XBOX) {
        set_brand(config, brand_for(v.kind, cfg, st));
    }
}

void ControllersPage::update_guide(uint32_t pressed, ConfigManager& config) {
    const HidStatus& st = view.status;
    SearchView& v = view.search;
    GuideView& g = v.guide;
    const AppConfig& cfg = config.getConfig();
    if (g.step == 1 && !g.error) {
        int state = 0; // as status.more_bluetooth, 0 = not yet
        if (v.kind == SearchView::DUALSENSE) state = st.bluetooth_ready > 0 ? (int)MORE_ON : 0;
        else if (v.kind == SearchView::EDGE) state = st.edge_state;
        else if (st.more_setting == cfg.more_bluetooth) state = st.more_bluetooth;
        searchFrames++;
        if (state == MORE_ON) g.step = 2;
        else if (state == MORE_MISSING) g.error = GuideView::MISSING;
        else if (state == MORE_CRASHED) g.error = GuideView::CRASHED;
        else if (state == MORE_FAILED) g.error = GuideView::FAILED;
        else if (v.kind == SearchView::DUALSENSE && payloadRuns && st.bluetooth_ready == 0) g.error = GuideView::NO_BLUETOOTH;
        else if (!payloadRuns || searchFrames > ANSWER_FRAMES) g.error = GuideView::NO_PAYLOAD;
        g.together = g.error && g.error != GuideView::NO_PAYLOAD && cfg.more_bluetooth == BOTH && v.kind >= SearchView::XBOX;
    }
    if ((g.step == 2 || g.step == 3) && !g.error) {
        // The new one: its virtual pad was not there at the start. After a change of brand the others come back in any order
        const PadStatus* pad = NULL;
        for (size_t i = 0; i < st.pads.size() && count_kind(st, v.kind) > guideCount; i++) {
            const PadStatus& p = st.pads[i];
            if (is_kind(p, v.kind) && (!pad || p.slot <= 0 || !(guideSlots >> p.slot & 1))) pad = &p;
        }
        g.step = pad ? 3 : 2;
        g.grip = pad && pad->waits_for_grip();
        g.silent = pad && pad->silent != 0;
        if (pad) g.name = pad->name;
        if (pad && pad->slot > 0 && !pad->silent && !g.grip) {
            g.step = GuideView::DONE;
            g.player = pad->player;
        }
    }
    if ((pressed & ORBIS_PAD_BUTTON_CROSS) && (g.together || g.error == GuideView::NO_PAYLOAD)) {
        const int before = guideBefore;
        start_kind(config); // together it did not work: this time only the new one
        guideBefore = before;
    } else if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && g.error && g.error != GuideView::NO_PAYLOAD) {
        wantsReport = true;
    } else if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        const bool done = g.step == GuideView::DONE;
        const int player = g.player;
        if (g.error && v.kind >= SearchView::XBOX) set_brand(config, guideBefore); // nothing was gained: what worked before is on again
        g = GuideView();
        v.page = SearchView::CHOOSE;
        if (!done) return;
        v.page = SearchView::CLOSED;
        show_player(player);
    }
}

// It is connected: back to the list, where the new one is selected
void ControllersPage::show_player(int player) {
    for (size_t i = 0; i < view.cards.size(); i++) if (!view.cards[i].native && view.cards[i].pad.slot > 0 && view.cards[i].pad.player == player) view.selected = (int)i;
    view.line = ControllersView::PADS;
    close_page();
}

void ControllersPage::show_nearby() {
    const HidStatus& st = view.status;
    SearchView& v = view.search;
    v.pads.clear();
    v.row = chosen < 0 && -chosen <= (int)st.ble_pads.size() ? -chosen - 1 : 0;
    for (size_t i = 0; i < st.ble_pads.size(); i++) {
        const std::string& name = st.ble_pads[i].name;
        const int pick = st.ble_pads[i].pick;
        NearbyPad pad = { name.empty() ? "Unknown controller" : name, pick ? "Ready to connect" : "Cannot be connected by Bluetooth", pick, st.ble_pads[i].signal };
        v.pads.push_back(pad);
        // The list can grow above the one that the user selected. Before that: the first one that can be connected
        if (pick && (chosen ? pick == chosen : !v.can_connect())) v.row = (int)i;
    }
}

void ControllersPage::connect(ConfigManager& config) {
    SearchView& v = view.search;
    if (!v.can_connect()) return;
    chosen = v.pads[v.row].pick;
    v.link = LinkView();
    v.link.step = 1;
    v.link.name = v.pads[v.row].name;
    v.page = SearchView::FINISHED; // the payload ends the search
    set_brand(config, brand_for(SearchView::XBOX, config.getConfig(), view.status)); // before the payload starts
    v.otherBrand.clear();
    v.addsTo.clear();
    searchId = view.status.ble_id + 1;
    searchFrames = 0;
    ask_for_connection(searchId, chosen);
}

void ControllersPage::update_link(uint32_t pressed, ConfigManager& config) {
    const HidStatus& st = view.status;
    LinkView& v = view.search.link;
    if (v.runs()) {
        searchFrames++;
        if (st.ble_id == searchId && st.ble_link > 0) {
            v.step = st.ble_link > LinkView::DONE ? (int)LinkView::DONE : st.ble_link;
            v.error = st.ble_link_error;
            v.unsaved = st.ble_unsaved;
            v.seconds = st.ble_seconds;
            v.player = st.ble_player;
            v.alone = v.error == 1 && both_failed(config.getConfig(), st);
        } else if (!payloadRuns || searchFrames > ANSWER_FRAMES) {
            v.error = LinkView::NO_PAYLOAD;
        }
    }
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        const bool done = v.step == LinkView::DONE;
        const int player = v.player;
        if (v.runs()) ask_for_search(searchId, false);
        v = LinkView();
        searchId = 0;
        if (!done) return;
        view.search.page = SearchView::CLOSED;
        show_player(player);
    } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && v.error) {
        connect(config);
    } else if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && v.needs_report()) {
        wantsReport = true;
    }
}

void ControllersPage::update_connect(uint32_t pressed, ConfigManager& config) {
    const HidStatus& st = view.status;
    SearchView& v = view.search;
    if (v.link.step) return update_link(pressed, config);
    if (v.page == SearchView::GUIDE) return update_guide(pressed, config);
    if (v.page != SearchView::SEARCHING) show_choices(config.getConfig());
    if (v.page == SearchView::CHOOSE || v.page == SearchView::CANNOT) {
        const int move = ((pressed & ORBIS_PAD_BUTTON_DOWN) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_UP) ? 1 : 0);
        if (confirmFrames <= 0 || --confirmFrames == 0 || move || (pressed & (ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_CROSS))) confirmKind = -1;
        if (move) {
            v.kind = (v.kind + move + SearchView::KINDS) % SearchView::KINDS;
            v.page = SearchView::CHOOSE;
            show_choices(config.getConfig());
        } else if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
            if (v.page == SearchView::CANNOT) {
                v.page = SearchView::CHOOSE;
                return;
            }
            v.page = SearchView::CLOSED;
            close_page();
        } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && v.page == SearchView::CHOOSE) {
            start_kind(config);
        } else if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && v.page == SearchView::CHOOSE) {
            turn_off(config);
            show_choices(config.getConfig());
        }
        return;
    }

    if (v.page == SearchView::SEARCHING && searchId) {
        searchFrames++;
        if (st.ble_id == searchId) {
            v.seconds = st.ble_state == 1 ? st.ble_seconds : 0;
            v.others = st.ble_others;
            show_nearby();
            if (st.ble_state == 2) v.page = SearchView::FINISHED;
            else if (st.ble_state == 3) not_possible(v, "Not on this PS4", "These controllers need firmware 9.00 or later. Use a cable.");
            else if (st.ble_state == 4) not_possible(v, "Not on this PS4", "The Bluetooth chip of this PS4 has no Low Energy, so it cannot find these controllers. Use a cable.");
            else if (st.ble_state == 5) not_possible(v, "Not on this PS4", "OneFamily did not find what it needs in the system of this PS4. Nothing was changed. Use a cable.", true);
            else if (st.ble_state != 1) not_possible(v, "It did not start", "Restart the PS4 and try again.", true);
        } else if (!payloadRuns || searchFrames > ANSWER_FRAMES) {
            not_possible(v, "No answer", "OneFamily did not answer. Open Diagnostics and press Square to check it.");
        }
        if (v.page != SearchView::SEARCHING) searchId = 0;
    }

    const bool searching = v.page == SearchView::SEARCHING, pick = v.can_connect();
    pickFrames = pick ? pickFrames + 1 : 0;
    const int step = ((pressed & ORBIS_PAD_BUTTON_DOWN) ? 1 : 0) - ((pressed & ORBIS_PAD_BUTTON_UP) ? 1 : 0);
    if (step && v.row + step >= 0 && v.row + step < (int)v.pads.size()) {
        v.row += step;
        chosen = v.pads[v.row].pick ? v.pads[v.row].pick : -v.row - 1;
        return;
    }
    // Who wanted to press "Stop" when the controller appeared does not connect it
    if ((pressed & ORBIS_PAD_BUTTON_CROSS) && pick) {
        if (!searching || pickFrames > 45) connect(config);
        return;
    }
    if (pick && (pressed & ORBIS_PAD_BUTTON_TRIANGLE)) pressed = ORBIS_PAD_BUTTON_CROSS;
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        if (searching) ask_for_search(searchId, false);
        searchId = 0;
        open_connect(config.getConfig()); // back to the list of controllers
    } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && searching) {
        ask_for_search(searchId, false);
        if (st.ble_id != searchId) { // not even started
            v.page = SearchView::READY;
            searchId = 0;
        }
    } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && v.page != SearchView::NOT_POSSIBLE) {
        v = SearchView();
        v.kind = SearchView::XBOX;
        show_choices(config.getConfig());
        v.page = SearchView::SEARCHING;
        searchId = st.ble_id + 1;
        searchFrames = pickFrames = chosen = 0;
        ask_for_search(searchId, true);
    } else if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && v.report) {
        wantsReport = true;
    }
}
