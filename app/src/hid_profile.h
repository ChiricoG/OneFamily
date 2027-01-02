#pragma once

#include <stdint.h>
#include <string>
#include <vector>
#include "onefamily_ds4.h"

// One controller, as the payload describes it in onefamily.status (daemon/src/app_link.c)
struct PadStatus {
    int slot;                 // virtual pad 1..4, 0 = not used yet
    int player;
    std::string user, type, name;
    uint16_t vid, pid;
    bool bluetooth;
    int battery;              // -1 = unknown
    bool charging, extended, extended_refused;
    int silent;               // 1 = nothing arrives, 2 = nothing arrived yet, maybe nobody pressed a button
    bool wait_cross;          // PS2 adapter: a pad joins when Cross is held
    bool motion, vibration;
    int nbuttons;             // generic controllers only, like the following ones
    bool builtin, axis_l2, axis_r2;
    bool model_unknown;       // DualSense in Safe mode: it may be an Edge
    std::string extras;       // buttons that a DualShock 4 does not have: "mute,back_left,back_right,..."
    std::string defaults;     // mapping before the profile file: "cross,circle,none,..."
    std::string axes;         // the ones it has: "x,y,z,rz"
    std::string roles;        // axis of lx, ly, rx, ry, l2, r2 before the profile file: "x,y,z,rz,none,none"

    PadStatus() : slot(0), player(0), vid(0), pid(0), bluetooth(false), battery(-1), charging(false), extended(false),
                  extended_refused(false), silent(0), wait_cross(false), motion(false), vibration(false), nbuttons(0),
                  builtin(false), axis_l2(false), axis_r2(false), model_unknown(false) {}
    bool is_generic() const { return type == "generic_hid"; }
    bool is_dualsense() const { return type == "dualsense"; }
    bool is_xbox() const { return type == "xbox360" || type == "xboxone"; }
    bool is_nintendo() const { return type.compare(0, 6, "switch") == 0 || type.compare(0, 6, "joycon") == 0; }
    bool waits_for_grip() const { return type == "joycon_wait"; } // one Joy-Con: nobody chose yet how to hold it
    bool same_as(const PadStatus& o) const { return slot == o.slot && vid == o.vid && pid == o.pid && type == o.type && name == o.name && bluetooth == o.bluetooth; }
};

// Mouse and keyboard, together one player
struct KbmStatus {
    bool keyboard, mouse;       // connected by USB, also while the PS4 uses them
    bool ready;                 // OneFamily reads them
    bool failed;                // turned on, but the PS4 did not give them
    int slot, player;           // 0 = nobody pressed a key yet
    bool paused, driving;
    KbmStatus() : keyboard(false), mouse(false), ready(false), failed(false), slot(0), player(0), paused(false), driving(false) {}
};

struct HidStatus {
    std::vector<PadStatus> pads;
    KbmStatus kbm;
    uint32_t fw_bcd;
    // Settings that change what a button of the controller becomes
    int guide_action;            // 0 = touchpad, 1 = share, others = PS button
    bool back_touchpad, swap_triggers, switch_positional, mute_touchpad;
    // For the Diagnostics page, -1 = not known (no payload, or an older one)
    int bluetooth_ready;
    int extended_state;          // Extended mode on this firmware: 0 = nobody confirmed it yet, 1 = it works, 2 = off, no buttons arrived with it,
                                 // 3 = not on this firmware (below 9.00), 4 = off after a crash (below 9.00)
    int bluetooth_search;        // firmwares without a table: 1 = found, 2 = not found, 3 = off in the INI file, 4 = off after a crash,
                                 // 5 = the kernel cannot be read, 6 = no crash guard. 0 = not used
    int more_bluetooth;        // Another brand over Bluetooth: 0 = off, 1 = on, 2 = place not found, 3 = off after a crash, 4 = failed
    int more_setting;          // the setting that it is about, -1 = older payload
    int bluetooth_both;        // Nintendo and Xbox at the same time: 1 = possible, 0 = not here, -1 = not known yet
    int low_energy;            // Xbox controllers with Low Energy: 1 = this firmware can use them, 0 = it cannot, -1 = older payload
    int edge_state;            // DualSense Edge, the same values
    // Search for Bluetooth Low Energy controllers. ble_state: BLE_* in daemon/include/ble_search.h, -1 = older payload
    int ble_state, ble_id, ble_seconds, ble_others;
    bool ble_stopped;
    struct Nearby { int signal; std::string name; int pick; };
    std::vector<Nearby> ble_pads;
    int ble_link, ble_link_error, ble_player; // step of the connection, why it stopped, and who plays
    bool ble_unsaved;
    int pairing_fix;             // 0 = not used on this firmware, 1 = on, 2 = off in the INI file, 3 = off after a crash, 4 = failed,
                                 // 5 = off after two crashes
    int audio_state;             // Game Audio: 0 = not used yet, 1 = ready, 2 = kernel code not recognised, 3 = off after a crash,
                                 // 4 = no crash guard, 5 = it works on this firmware
    int cable_pairing;           // USB_PAIR_* in daemon/include/usb_pair.h, -1 = older payload

    HidStatus() : fw_bcd(0), guide_action(2), back_touchpad(false), swap_triggers(false), switch_positional(true), mute_touchpad(false),
                  bluetooth_ready(-1), extended_state(-1), bluetooth_search(-1), more_bluetooth(-1), more_setting(-1), bluetooth_both(-1), low_energy(-1), edge_state(-1), ble_state(-1), ble_id(0), ble_seconds(0), ble_others(0), ble_stopped(false), ble_link(0), ble_link_error(0), ble_player(0), ble_unsaved(false), pairing_fix(-1), audio_state(-1), cable_pairing(-1) {}

    // False when the file is missing, of an older payload or still being written: "out" does not change
    static bool read(HidStatus& out);
    const PadStatus* first_dualsense() const;
};

enum Ds4ActionId {
    ACT_CROSS = 0,
    ACT_CIRCLE,
    ACT_SQUARE,
    ACT_TRIANGLE,
    ACT_L1,
    ACT_R1,
    ACT_L2,
    ACT_R2,
    ACT_SHARE,
    ACT_OPTIONS,
    ACT_PS,
    ACT_TOUCHPAD,
    ACT_L3,
    ACT_R3,
    ACT_COUNT
};

struct Ds4ActionMeta {
    Ds4ActionId id;
    const char* key_name;      // "cross", "circle", etc.
    const char* display_name;
    uint32_t ds4_bit;
};

// What every button of a controller model does: /data/onefamily/controllers/VVVV_PPPP.ini
//
// The buttons of the controller are numbered from 1. Generic controllers: "button5 = l1". The others already have
// a DualShock 4 button each, and the file only has the differences: "l3 = touchpad". Their number is the position
// of the DualShock 4 bit plus 1. These are also the numbers the payload answers when the app asks for a button.
//
// Generic controllers have the axes of the sticks there too: "rx = rz", "invert_ry = 1".
class ButtonProfile {
public:
    static const Ds4ActionMeta ACTIONS[ACT_COUNT];
    static const int MAX_SOURCES = 32;

    ButtonProfile();
    void load(const PadStatus& pad, const HidStatus& settings);
    void load(const OfDs4Settings& settings);       // the original DualShock 4: other file, no payload
    void store(OfDs4Settings& settings) const;

    // Writes the file and tells the payload. The old file can be brought back with restore().
    bool save();
    void restore();

    std::string value(int action) const;            // name of the button, "None", "Trigger"
    bool is_changed(int action) const;              // not the default one
    int  changes() const;
    bool edited() const;                            // not saved yet

    // Buttons that a DualShock 4 does not have. They do something in addition to the others: nothing is taken away
    int  extra_count() const;
    std::string extra_name(int n) const;
    std::string extra_value(int n) const;
    bool extra_changed(int n) const;
    void cycle_extra(int n, int dir);
    bool copy_to_extra(int n, int source);          // does the same as this button. False = not possible

    // Sticks of generic controllers, 0 = left, 1 = right. An axis is its number from 1, negative when it is inverted
    int  stick_count() const;
    bool stick_changed(int stick) const;            // not the default one
    void set_stick(int stick, int up, int right);   // the axes that the payload found for the two movements
    static const int ROLES = 6;                     // lx, ly, rx, ry, l2, r2

    bool has_source(int source) const { return source >= 1 && source <= MAX_SOURCES && !names[source - 1].empty(); }
    void assign(int action, int source);            // source 0 = None. The action that loses the button gets the old one
    void cycle(int action, int dir);
    void reset_defaults();
    void undo();

private:
    bool generic, swapped;
    int analog_left, analog_right;                  // actions of the analog triggers, -1 = no such axis
    uint16_t file_vid, file_pid;
    std::string pad_name, text;                     // content of the file, empty when there is none
    bool from_template;                             // the text is the one of default.ini
    std::string names[MAX_SOURCES];                 // empty = the controller does not have it
    uint32_t target[MAX_SOURCES], defaults[MAX_SOURCES], loaded[MAX_SOURCES];
    uint32_t cycle_start[MAX_SOURCES];
    int cycle_action;
    int axis[ROLES], axis_defaults[ROLES], axis_loaded[ROLES];
    uint32_t axes;                                  // bit n - 1: the controller has axis n
    std::string backup[2];
    bool backup_exists[2];

    void copy(uint32_t* to, const uint32_t* from);
    uint32_t swap(uint32_t bits) const;
    int  first_source(int action) const;
    int  extra_source(int n) const;
    void set_names(const PadStatus& pad, const HidStatus& settings);
    bool parse_button_line(const std::string& line, int& button, uint32_t& bit) const;
    bool parse_rule_line(const std::string& line, int& source, uint32_t& bit) const;
    int  parse_axis_line(const std::string& line, int& role, int& value) const;
    void apply_axes(const std::string& content, int* map) const;
    void use_axis(int role, int value);
    void apply_buttons(const std::string& content, uint32_t* map) const;
    bool apply_rules(const std::string& content, uint32_t* map) const;
    std::string make_button_file() const;
    bool is_edge() const;
    std::string make_rule_file() const;
};

// Asks the payload to read settings and profiles again
void notify_daemon_reload();

// Search for Bluetooth Low Energy controllers. The answer is in HidStatus: ble_id is the number of the request
void ask_for_search(int id, bool start);
// Connects a controller that the search found. more_bluetooth has to be 4 or 5
void ask_for_connection(int id, int pick);

// "Press the button you want": the payload answers with the number of the button. Slot 0 cancels the request.
void ask_for_button(int id, int slot);
bool get_asked_button(int id, int& source);

// "Push the stick": the answer is the axis that moved, from 1, negative when its value goes down. The axis "found"
// is not looked at, 0 = none.
void ask_for_axis(int id, int slot, int found);
