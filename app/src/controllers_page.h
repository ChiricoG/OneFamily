#pragma once

#include "config_manager.h"
#include "pad_input.h"
#include "ui.h"

// The Controllers tab: list of controllers, their buttons and the DualSense settings
class ControllersPage {
public:
    ControllersView view;

    ControllersPage() : missedReads(0), extraPads(0), goneReads(0), shown(false), reloadCards(true), findFrames(0), askId(0), settleFrames(0) {}

    // About 3 times per second. connectedPads = controllers that the PS4 reports, running = the payload answers
    void poll(int connectedPads, bool running);

    // A page or a dialog is open: L1 / R1, OPTIONS and CIRCLE do not leave the tab
    bool is_open() const { return view.page != ControllersView::LIST; }

    // Once per frame while the tab is shown. Returns a message for the user, empty = none
    std::string update(uint32_t pressed, PadInput& input, int& leaveFrames, ConfigManager& config);

    // Another tab, or the end of the app
    void stop();

    // Call after every PadInput::update. The meaning of a button that is still held may have just changed, so for a
    // moment no button is a command.
    void filter(PadInput& input);

private:
    int missedReads, extraPads, goneReads;
    bool shown, reloadCards;    // the profiles are only read again while the tab is shown
    int findFrames;
    int askId;
    int settleFrames;
    std::string pending;    // message of poll()

    void rebuild_cards(int nativePads);
    void close_page();
    void open_buttons(const PadCard& card);
    void vibrate(int slot, bool on);
    std::string update_list(uint32_t pressed);
    std::string update_buttons(uint32_t pressed, PadInput& input, int& leaveFrames);
    std::string update_dialog(uint32_t pressed);
    std::string update_dualsense(uint32_t pressed, ConfigManager& config);
};

// Vibration through the payload. Slot 1..4 = only the controller of that virtual pad, 0 = the first one on USB
void send_vibe_to_daemon(uint8_t large, uint8_t small, uint8_t slot = 0);
