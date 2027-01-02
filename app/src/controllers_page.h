#pragma once

#include "config_manager.h"
#include "pad_input.h"
#include "ui.h"

// The Controllers tab: the list of controllers and the page of each one
class ControllersPage {
public:
    ControllersView view;

    ControllersPage() : missedReads(0), extraPads(0), goneReads(0), shown(false), reloadCards(true), findFrames(0), askId(0), stickUp(0), settleFrames(0), assignPressed(0), wantsTab(-1), payloadRuns(false), searchId(0), searchFrames(0), pickFrames(0), chosen(0), wantsReport(false), confirmKind(-1), confirmFrames(0), guideBefore(0), guideCount(0), guideSlots(0) {}

    // About 3 times per second. connectedPads = controllers that the PS4 reports, running = the payload answers
    void poll(int connectedPads, bool running);

    // A page or a dialog is open: L1 / R1, OPTIONS and CIRCLE do not leave the tab
    bool is_open() const { return view.page != ControllersView::LIST; }

    // Once per frame while the tab is shown. Returns a message for the user, empty = none
    std::string update(uint32_t pressed, PadInput& input, int& leaveFrames, ConfigManager& config);

    // The user wants a report about a connection that failed. True once
    bool take_wants_report() { bool wants = wantsReport; wantsReport = false; return wants; }

    // "Try It" and "It does not connect?" are in other tabs. -1 = no, otherwise once the tab
    int take_wants_tab() { int tab = wantsTab; wantsTab = -1; return tab; }

    // The user goes to another tab: the page of the controller is closed
    void leave();

    // Another tab, or the end of the app
    void stop();

    // Call after every PadInput::update. The meaning of a button that is still held may have just changed, so for a
    // moment no button is a command.
    void filter(PadInput& input);

    // The buttons of an original DualShock 4 are changed only in games: its test mode shows what a game would get
    void show_as_game(OrbisPadData& data) const;

    // "Try the aim" of the mouse and keyboard page, once per frame
    void move_aim(const OrbisPadData& data);

private:
    int missedReads, extraPads, goneReads;
    bool shown, reloadCards;    // the profiles are only read again while the tab is shown
    int findFrames;
    int askId;
    int stickUp;            // axis of the first movement
    int settleFrames;
    std::string pending;    // message of poll()
    uint32_t assignPressed; // DualShock 4: the payload does not see its buttons, the app reads them
    int wantsTab;

    void rebuild_cards(int nativePads);
    void close_page();
    void open_buttons();
    void vibrate(int slot, bool on);
    std::string find(const PadStatus& pad, const AppConfig& cfg);
    std::string update_list(uint32_t pressed, const AppConfig& cfg);
    std::string update_pad(uint32_t pressed, ConfigManager& config);
    std::string change_row(PadRow row, int step, bool mute, ConfigManager& config);
    std::string update_buttons(uint32_t pressed, PadInput& input, int& leaveFrames);
    std::string update_dialog(uint32_t pressed);
    std::string start_stick();
    std::string update_stick(uint32_t pressed);

    bool is_ds4_buttons() const { return view.page == ControllersView::BUTTONS && view.pad.type == "ds4"; }
    void load_ds4();
    void open_ds4_buttons();
    std::string save_ds4_buttons();
    std::string update_ds4_dialog(uint32_t pressed);
    std::string update_dualshock(uint32_t pressed);

    // kbm_page.cpp
    bool is_kbm() const { return view.page == ControllersView::KBM || view.page == ControllersView::KEYS; }
    void load_kbm();
    std::string save_kbm(const OfKbmConfig& before);
    std::string update_kbm(uint32_t pressed, PadInput& input, int& leaveFrames);
    std::string update_kbm_dialog(uint32_t pressed);
    std::string update_keys(uint32_t pressed);

    // connect_page.cpp
    bool payloadRuns;
    int searchId, searchFrames;         // request to the payload, 0 = none, and how long ago
    int pickFrames, chosen;             // how long a controller can be connected, and the one that the user selected:
                                        // its pick, or its row as a negative number, 0 = none
    bool wantsReport;
    int confirmKind, confirmFrames;     // "Turn off" disconnects controllers: it is asked twice
    int guideBefore, guideCount;        // the brand before the guide, and how many controllers of this kind were connected
    unsigned guideSlots;                // and their virtual pads
    void open_connect(const AppConfig& cfg);
    void show_choices(const AppConfig& cfg);
    void start_kind(ConfigManager& config);
    void set_brand(ConfigManager& config, int brand);
    void turn_off(ConfigManager& config);
    void update_guide(uint32_t pressed, ConfigManager& config);
    void show_nearby();
    void show_player(int player);
    void connect(ConfigManager& config);
    void update_link(uint32_t pressed, ConfigManager& config);
    void update_connect(uint32_t pressed, ConfigManager& config);
};

// Vibration through the payload. Slot 1..4 = only the controller of that virtual pad, 0 = the first one on USB
void send_vibe_to_daemon(uint8_t large, uint8_t small, uint8_t slot = 0);
