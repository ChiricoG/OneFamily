#pragma once

#include "health.h"
#include "ui.h"

// The Diagnostics tab: what works, what does not, the log, and one file with everything a bug report needs
class DiagnosticsPage {
public:
    DiagnosticsView view;

    DiagnosticsPage() : checking(false), shownFrames(0), heldFrames(0), logShift(0), autorunOn(true), audioPlugin(false), ds4Plugin(false),
                        gamepadHelper(false), ds4On(false), ds4Loaded(false), firmware(0), searchId(0), searchFrames(0), pickFrames(0), chosen(0), wantsXbox(false) {}

    // The log or the search is open: L1 / R1 turn the pages of the log, OPTIONS and CIRCLE do not leave the app
    bool is_open() const { return view.log || view.search.page != SearchView::CLOSED; }

    // Every frame, on every tab: "Check again". True = "health" has a new result
    bool step(HealthReport& health);
    void cancel_check() { checking = false; }

    // Once per frame while the tab is shown. Returns a message for the user, empty = none
    std::string update(uint32_t pressed, uint32_t held, const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health);

    // A connection needs "Xbox Series" in More Bluetooth Controllers. True once: save it, before the payload starts
    bool take_wants_xbox() { bool wants = wantsXbox; wantsXbox = false; return wants; }

    // Another tab
    void stop();

private:
    bool checking;
    HealthCheck check;
    int shownFrames, heldFrames;

    // The log without private data, and where its lines start
    std::string logText;
    std::vector<uint32_t> allLines, problems;
    int logShift;
    std::vector<std::string> addresses; // Bluetooth addresses found: number n is shown as "address n + 1"

    // Read when the tab is opened and with "Check again", not in every frame
    bool autorunOn, audioPlugin, ds4Plugin, gamepadHelper, ds4On, ds4Loaded;
    uint32_t firmware;

    int searchId, searchFrames;         // request to the payload, 0 = none, and how long ago
    int pickFrames, chosen;             // how long a controller can be connected, and the one that the user selected:
                                        // its pick, or its row as a negative number, 0 = none
    bool wantsXbox;

    std::string address_name(const std::string& address);
    std::string hide_private(const std::string& text);
    void read_files();
    void read_log();
    DiagLine line_at(uint32_t start) const;
    void show_lines(int first);
    void update_log(uint32_t pressed, uint32_t held);
    void build(const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health);
    void show_nearby(const HidStatus& st);
    void connect(const HidStatus& st, int moreBluetooth);
    std::string update_link(uint32_t pressed, const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health);
    std::string update_search(uint32_t pressed, const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health);
    bool write_report(const ControllersView& controllers, const HealthReport& health);
};
