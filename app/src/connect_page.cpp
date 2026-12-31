#include "controllers_page.h"
#include "i18n.h"

#include <stdio.h>

// Connect by Bluetooth: the payload searches for Bluetooth Low Energy controllers and connects the one that the user
// chooses, only when it is asked. States and steps: daemon/include/ble_search.h

static const int ANSWER_FRAMES = 300;
static const int XBOX_LE = 4; // more_bluetooth

static void not_possible(SearchView& v, const std::string& title, const std::string& text, bool report = false) {
    v.page = SearchView::NOT_POSSIBLE;
    v.title = title;
    v.text = text;
    v.report = report;
}

void ControllersPage::open_connect(const AppConfig& cfg) {
    const HidStatus& st = view.status;
    SearchView& v = view.search;
    v = SearchView();
    v.page = SearchView::READY;
    v.stopped = st.ble_stopped;
    v.otherBrand = cfg.more_bluetooth == 1 || cfg.more_bluetooth == 2 ? "Nintendo" : cfg.more_bluetooth == 3 ? "Older Xbox One" : "";
    searchId = 0;
    view.page = ControllersView::CONNECT;
    char fw[16];
    snprintf(fw, sizeof(fw), "%x.%02x", st.fw_bcd >> 8, st.fw_bcd & 0xFF);
    if (!payloadRuns) not_possible(v, "OneFamily is not running", "The Info page says what to do.");
    else if (st.fw_bcd && st.fw_bcd < 0x0900) not_possible(v, "Not on this PS4", format("These controllers need firmware 9.00 or later. This PS4 has %s. Use a cable.", fw));
    else if (st.ble_state < 0) not_possible(v, "Restart the PS4", "The old version of OneFamily is still running. The new one starts after a restart.");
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
    AppConfig& cfg = config.getConfig();
    if (cfg.more_bluetooth != XBOX_LE) { // before the payload starts
        cfg.more_bluetooth = XBOX_LE;
        config.save();
        notify_daemon_reload();
        v.otherBrand.clear();
    }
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
        } else if (!payloadRuns || searchFrames > ANSWER_FRAMES) {
            v.error = LinkView::NO_PAYLOAD;
        }
    }
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        const bool done = v.step == LinkView::DONE;
        if (v.runs()) ask_for_search(searchId, false);
        v = LinkView();
        searchId = 0;
        if (!done) return;
        view.search = SearchView();
        view.line = ControllersView::PADS;
        close_page();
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
        v = SearchView();
        searchId = 0;
        close_page();
    } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && searching) {
        ask_for_search(searchId, false);
        if (st.ble_id != searchId) { // not even started
            v.page = SearchView::READY;
            searchId = 0;
        }
    } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && v.page != SearchView::NOT_POSSIBLE) {
        const std::string brand = v.otherBrand;
        v = SearchView();
        v.otherBrand = brand;
        v.page = SearchView::SEARCHING;
        searchId = st.ble_id + 1;
        searchFrames = pickFrames = chosen = 0;
        ask_for_search(searchId, true);
    } else if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && v.report) {
        wantsReport = true;
    }
}
