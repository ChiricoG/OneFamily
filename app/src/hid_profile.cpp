#include "hid_profile.h"
#include "file_util.h"
#include "i18n.h"
#include "factory_profiles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>

static const char* const DATA_DIRS[2] = { "/data/onefamily/", "/user/data/onefamily/" };

static const uint32_t DS4_SHARE = 0x00000001, DS4_PS = 0x00010000;

const Ds4ActionMeta ButtonProfile::ACTIONS[ACT_COUNT] = {
    { ACT_CROSS,    "cross",    "Cross",          ORBIS_PAD_BUTTON_CROSS },
    { ACT_CIRCLE,   "circle",   "Circle",         ORBIS_PAD_BUTTON_CIRCLE },
    { ACT_SQUARE,   "square",   "Square",         ORBIS_PAD_BUTTON_SQUARE },
    { ACT_TRIANGLE, "triangle", "Triangle",       ORBIS_PAD_BUTTON_TRIANGLE },
    { ACT_L1,       "l1",       "L1 Bumper",      ORBIS_PAD_BUTTON_L1 },
    { ACT_R1,       "r1",       "R1 Bumper",      ORBIS_PAD_BUTTON_R1 },
    { ACT_L2,       "l2",       "L2 Trigger",     ORBIS_PAD_BUTTON_L2 },
    { ACT_R2,       "r2",       "R2 Trigger",     ORBIS_PAD_BUTTON_R2 },
    { ACT_SHARE,    "create",   "Share / Create", DS4_SHARE },
    { ACT_OPTIONS,  "options",  "Options",        ORBIS_PAD_BUTTON_OPTIONS },
    { ACT_PS,       "ps",       "PS Button",      DS4_PS },
    { ACT_TOUCHPAD, "touchpad", "Touchpad Click", ORBIS_PAD_BUTTON_TOUCH_PAD },
    { ACT_L3,       "l3",       "L3 Click",       ORBIS_PAD_BUTTON_L3 },
    { ACT_R3,       "r3",       "R3 Click",       ORBIS_PAD_BUTTON_R3 }
};

// All names accepted by the payload. "aliases" are only valid in the rules (parse_remap_btn_name in usb_driver.c).
static const struct { const char* name; uint32_t bit; bool alias; } BUTTON_NAMES[] = {
    { "cross", ORBIS_PAD_BUTTON_CROSS, false }, { "circle", ORBIS_PAD_BUTTON_CIRCLE, false },
    { "square", ORBIS_PAD_BUTTON_SQUARE, false }, { "triangle", ORBIS_PAD_BUTTON_TRIANGLE, false },
    { "l1", ORBIS_PAD_BUTTON_L1, false }, { "r1", ORBIS_PAD_BUTTON_R1, false },
    { "l2", ORBIS_PAD_BUTTON_L2, false }, { "r2", ORBIS_PAD_BUTTON_R2, false },
    { "l3", ORBIS_PAD_BUTTON_L3, false }, { "r3", ORBIS_PAD_BUTTON_R3, false },
    { "create", DS4_SHARE, false }, { "share", DS4_SHARE, false }, { "options", ORBIS_PAD_BUTTON_OPTIONS, false },
    { "ps", DS4_PS, false }, { "touchpad", ORBIS_PAD_BUTTON_TOUCH_PAD, false },
    { "up", ORBIS_PAD_BUTTON_UP, false }, { "down", ORBIS_PAD_BUTTON_DOWN, false },
    { "left", ORBIS_PAD_BUTTON_LEFT, false }, { "right", ORBIS_PAD_BUTTON_RIGHT, false }, { "none", 0, false },
    { "disabled", 0, true }, { "dpad_up", ORBIS_PAD_BUTTON_UP, true }, { "dpad_down", ORBIS_PAD_BUTTON_DOWN, true },
    { "dpad_left", ORBIS_PAD_BUTTON_LEFT, true }, { "dpad_right", ORBIS_PAD_BUTTON_RIGHT, true },
    { "a", ORBIS_PAD_BUTTON_CROSS, true }, { "b", ORBIS_PAD_BUTTON_CIRCLE, true },
    { "x", ORBIS_PAD_BUTTON_SQUARE, true }, { "y", ORBIS_PAD_BUTTON_TRIANGLE, true },
    { "lb", ORBIS_PAD_BUTTON_L1, true }, { "l", ORBIS_PAD_BUTTON_L1, true },
    { "rb", ORBIS_PAD_BUTTON_R1, true }, { "r", ORBIS_PAD_BUTTON_R1, true },
    { "lt", ORBIS_PAD_BUTTON_L2, true }, { "zl", ORBIS_PAD_BUTTON_L2, true },
    { "rt", ORBIS_PAD_BUTTON_R2, true }, { "zr", ORBIS_PAD_BUTTON_R2, true },
    { "ls", ORBIS_PAD_BUTTON_L3, true }, { "rs", ORBIS_PAD_BUTTON_R3, true },
    { "view", DS4_SHARE, true }, { "back", DS4_SHARE, true }, { "select", DS4_SHARE, true }, { "minus", DS4_SHARE, true },
    { "menu", ORBIS_PAD_BUTTON_OPTIONS, true }, { "start", ORBIS_PAD_BUTTON_OPTIONS, true }, { "plus", ORBIS_PAD_BUTTON_OPTIONS, true },
    { "home", DS4_PS, true }, { "guide", DS4_PS, true }
};

// Only the left side of a rule: "back_left = cross". The payload uses bits that a DualShock 4 never sends
static const struct { const char* key; const char* name; uint32_t bit; } EXTRAS[] = {
    { "xbox_share", "Share", 0x00020000 }, { "mute", "Mute", 0x00040000 },
    { "back_left", "Back left", 0x00200000 }, { "back_right", "Back right", 0x00400000 },
    { "fn_left", "Fn left", 0x00800000 }, { "fn_right", "Fn right", 0x01000000 }
};
// The names of the payload, in the order of its numbers
static const char* const AXES[] = { "x", "y", "z", "rx", "ry", "rz", "slider", "dial", "brake", "accel" };
static const char* const ROLE_NAMES[ButtonProfile::ROLES] = { "lx", "ly", "rx", "ry", "l2", "r2" };
static const int AXIS_COUNT = sizeof(AXES) / sizeof(AXES[0]);

static int find_axis(const std::string& name) {     // 0 = none
    for (int i = 0; i < AXIS_COUNT; i++) if (strcasecmp(name.c_str(), AXES[i]) == 0) return i + 1;
    return 0;
}

static const size_t EXTRA_BUTTONS = sizeof(EXTRAS) / sizeof(EXTRAS[0]);
static const uint32_t EXTRA_BITS = 0x01E60000;
static bool is_extra(int source) { return (EXTRA_BITS >> (source - 1) & 1) != 0; }

static bool find_button(const std::string& name, bool aliases, uint32_t& bit) {
    for (size_t i = 0; i < sizeof(BUTTON_NAMES) / sizeof(BUTTON_NAMES[0]); i++) {
        if (BUTTON_NAMES[i].alias && !aliases) continue;
        if (strcasecmp(name.c_str(), BUTTON_NAMES[i].name) == 0) {
            bit = BUTTON_NAMES[i].bit;
            return true;
        }
    }
    return false;
}

static const char* button_key(uint32_t bit) {
    for (size_t i = 0; i < EXTRA_BUTTONS; i++) if (EXTRAS[i].bit == bit) return EXTRAS[i].key;
    for (size_t i = 0; i < sizeof(BUTTON_NAMES) / sizeof(BUTTON_NAMES[0]); i++) {
        if (BUTTON_NAMES[i].bit == bit) return BUTTON_NAMES[i].name;
    }
    return "none";
}

static std::string trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, (last - first + 1));
}

static std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find(separator, start);
        if (end == std::string::npos) end = text.size();
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

static bool read_file(const std::string& path, std::string& out) {
    out.clear();
    int fd = sceKernelOpen(path.c_str(), O_RDONLY, 0);
    if (fd < 0) return false;
    char buf[1024];
    ssize_t n;
    while (out.size() < 16384 && (n = sceKernelRead(fd, buf, sizeof(buf))) > 0) out.append(buf, (size_t)n);
    sceKernelClose(fd);
    return true;
}

static void write_app_file(const char* name, const std::string& text) {
    for (int i = 0; i < 2; i++) write_all((std::string(DATA_DIRS[i]) + name).c_str(), text.data(), text.size(), 0666);
}

void notify_daemon_reload() {
    write_app_file("onefamily.reload", "1\n");
}

void ask_for_search(int id, bool start) {
    char text[32];
    snprintf(text, sizeof(text), "%d %s\n", id, start ? "start" : "stop");
    write_app_file("onefamily.blesearch", text);
}

void ask_for_connection(int id, int pick) {
    char text[48];
    snprintf(text, sizeof(text), "%d connect %d\n", id, pick);
    write_app_file("onefamily.blesearch", text);
}

static void ask(const char* text) {
    for (int i = 0; i < 2; i++) sceKernelUnlink((std::string(DATA_DIRS[i]) + "onefamily.learned").c_str());
    write_app_file("onefamily.learn", text);
}

void ask_for_button(int id, int slot) {
    char text[32];
    snprintf(text, sizeof(text), "%d %d\n", id, slot);
    ask(text);
}

void ask_for_axis(int id, int slot, int found) {
    char text[48];
    snprintf(text, sizeof(text), "%d %d axis %d\n", id, slot, found);
    ask(text);
}

bool get_asked_button(int id, int& source) {
    std::string text;
    for (int i = 0; i < 2; i++) {
        int answerId = 0, value = 0;
        if (read_file(std::string(DATA_DIRS[i]) + "onefamily.learned", text) && !text.empty() && text[text.size() - 1] == '\n' &&
            sscanf(text.c_str(), "%d %d", &answerId, &value) == 2 && answerId == id) {
            source = value;
            return true;
        }
    }
    return false;
}

// =============================================================================
// Status
// =============================================================================
bool HidStatus::read(HidStatus& out) {
    for (int i = 0; i < 2; i++) {
        std::string text;
        if (!read_file(std::string(DATA_DIRS[i]) + "onefamily.status", text)) continue;

        HidStatus st;
        PadStatus* pad = NULL;
        int format = 0;
        bool complete = false;
        std::vector<std::string> lines = split(text, '\n');
        for (size_t l = 0; l < lines.size(); l++) {
            if (lines[l] == "[pad]") {
                st.pads.push_back(PadStatus());
                pad = &st.pads.back();
                continue;
            }
            size_t eq = lines[l].find('=');
            if (eq == std::string::npos) continue;
            std::string k = trim(lines[l].substr(0, eq)), v = trim(lines[l].substr(eq + 1));
            int n = (int)strtol(v.c_str(), NULL, 0);
            if (k == "end") complete = true;
            else if (!pad) {
                if (k == "format") format = n;
                else if (k == "kbm_keyboard") st.kbm.keyboard = n != 0;
                else if (k == "kbm_mouse") st.kbm.mouse = n != 0;
                else if (k == "kbm_ready") st.kbm.ready = n != 0;
                else if (k == "kbm_failed") st.kbm.failed = n != 0;
                else if (k == "kbm_slot") st.kbm.slot = n;
                else if (k == "kbm_player") st.kbm.player = n;
                else if (k == "kbm_paused") st.kbm.paused = n != 0;
                else if (k == "kbm_driving") st.kbm.driving = n != 0;
                else if (k == "fw_bcd") st.fw_bcd = (uint32_t)n;
                else if (k == "bluetooth_ready") st.bluetooth_ready = n;
                else if (k == "bluetooth_search") st.bluetooth_search = n;
                else if (k == "more_bluetooth") st.more_bluetooth = n;
                else if (k == "more_setting") st.more_setting = n;
                else if (k == "bluetooth_both") st.bluetooth_both = n;
                else if (k == "low_energy") st.low_energy = n;
                else if (k == "dualsense_edge") st.edge_state = n;
                else if (k == "extended_state") st.extended_state = n;
                else if (k == "pairing_fix") st.pairing_fix = n;
                else if (k == "audio_state") st.audio_state = n;
                else if (k == "cable_pairing") st.cable_pairing = n;
                else if (k == "ble_state") st.ble_state = n;
                else if (k == "ble_id") st.ble_id = n;
                else if (k == "ble_seconds") st.ble_seconds = n;
                else if (k == "ble_others") st.ble_others = n;
                else if (k == "ble_stopped") st.ble_stopped = n != 0;
                else if (k == "ble_pad") {
                    size_t space = v.find(' '); // "<signal> <name>", the name can be missing
                    HidStatus::Nearby pad = { n, space == std::string::npos ? "" : v.substr(space + 1), 0 };
                    st.ble_pads.push_back(pad);
                }
                else if (k == "ble_pick") { if (!st.ble_pads.empty()) st.ble_pads.back().pick = n; }
                else if (k == "ble_link") st.ble_link = n;
                else if (k == "ble_link_error") st.ble_link_error = n;
                else if (k == "ble_unsaved") st.ble_unsaved = n != 0;
                else if (k == "ble_player") st.ble_player = n;
                else if (k == "guide_action") st.guide_action = n;
                else if (k == "back_action") st.back_touchpad = n == 1;
                else if (k == "swap_triggers") st.swap_triggers = n != 0;
                else if (k == "switch_positional") st.switch_positional = n != 0;
                else if (k == "mute_touchpad") st.mute_touchpad = n != 0;
            }
            else if (k == "slot") pad->slot = n;
            else if (k == "player") pad->player = n;
            else if (k == "user") pad->user = v;
            else if (k == "type") pad->type = v;
            else if (k == "name") pad->name = v;
            else if (k == "vid") pad->vid = (uint16_t)n;
            else if (k == "pid") pad->pid = (uint16_t)n;
            else if (k == "bluetooth") pad->bluetooth = n != 0;
            else if (k == "battery") pad->battery = n < 0 ? -1 : n > 100 ? 100 : n;
            else if (k == "charging") pad->charging = n != 0;
            else if (k == "extended") pad->extended = n != 0;
            else if (k == "extended_refused") pad->extended_refused = n != 0;
            else if (k == "silent") pad->silent = n;
            else if (k == "wait_cross") pad->wait_cross = n != 0;
            else if (k == "motion") pad->motion = n != 0;
            else if (k == "model_unknown") pad->model_unknown = n != 0;
            else if (k == "vibration") pad->vibration = n != 0;
            else if (k == "nbuttons") pad->nbuttons = n < 0 ? 0 : n > ButtonProfile::MAX_SOURCES ? ButtonProfile::MAX_SOURCES : n;
            else if (k == "builtin") pad->builtin = n != 0;
            else if (k == "axis_l2") pad->axis_l2 = n != 0;
            else if (k == "axis_r2") pad->axis_r2 = n != 0;
            else if (k == "defaults") pad->defaults = v;
            else if (k == "extras") pad->extras = v;
            else if (k == "axes") pad->axes = v;
            else if (k == "roles") pad->roles = v;
        }
        if (!complete || format != 2) return false;
        out = st;
        return true;
    }
    return false;
}

const PadStatus* HidStatus::first_dualsense() const {
    for (size_t i = 0; i < pads.size(); i++) {
        if (pads[i].is_dualsense() && pads[i].bluetooth) return &pads[i];
    }
    return NULL;
}

// =============================================================================
// Buttons
// =============================================================================
ButtonProfile::ButtonProfile() : generic(false), swapped(false), analog_left(-1), analog_right(-1), file_vid(0), file_pid(0),
                                 from_template(false), cycle_action(-1), axes(0) {
    for (int i = 0; i < ROLES; i++) axis[i] = axis_defaults[i] = axis_loaded[i] = 0;
    for (int i = 0; i < MAX_SOURCES; i++) target[i] = defaults[i] = loaded[i] = cycle_start[i] = 0;
    backup_exists[0] = backup_exists[1] = false;
}

void ButtonProfile::copy(uint32_t* to, const uint32_t* from) {
    memcpy(to, from, sizeof(uint32_t) * MAX_SOURCES);
}

// "Swap triggers and bumpers" acts after the mapping of a generic controller: show and assign what really happens
uint32_t ButtonProfile::swap(uint32_t bits) const {
    if (!generic || !swapped) return bits;
    uint32_t out = bits & ~(ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_L2 | ORBIS_PAD_BUTTON_R2);
    if (bits & ORBIS_PAD_BUTTON_L1) out |= ORBIS_PAD_BUTTON_L2;
    if (bits & ORBIS_PAD_BUTTON_R1) out |= ORBIS_PAD_BUTTON_R2;
    if (bits & ORBIS_PAD_BUTTON_L2) out |= ORBIS_PAD_BUTTON_L1;
    if (bits & ORBIS_PAD_BUTTON_R2) out |= ORBIS_PAD_BUTTON_R1;
    return out;
}

static int bit_source(uint32_t bit) {
    int source = 1;
    while (bit > 1) { bit >>= 1; source++; }
    return source;
}

// The words printed on the controller, for the DualShock 4 button each one becomes with the current settings
void ButtonProfile::set_names(const PadStatus& pad, const HidStatus& settings) {
    for (int i = 0; i < MAX_SOURCES; i++) names[i].clear();
    if (generic) {
        for (int i = 0; i < pad.nbuttons; i++) {
            names[i] = format("Button %d", i + 1);
        }
        return;
    }

    static const struct { const char* type; const char* labels[ACT_COUNT]; } MODELS[] = {
        { "xbox360",    { "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Back", "Start", "Guide", "", "LS", "RS" } },
        { "xboxone",    { "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "View", "Menu", "Guide", "", "LS", "RS" } },
        { "switch",     { "B", "A", "Y", "X", "L", "R", "ZL", "ZR", "Minus", "Plus", "Home", "Capture", "Left stick", "Right stick" } },
        { "joycon_left",  { "Left", "Down", "Up", "Right", "SL", "SR", "L", "ZL", "", "Minus", "Capture", "", "Stick", "" } }, // sideways
        { "joycon_right", { "A", "X", "B", "Y", "SL", "SR", "R", "ZR", "", "Plus", "Home", "", "Stick", "" } },
        { "joycon_pair",  { "B", "A", "Y", "X", "L", "R", "ZL", "ZR", "Minus", "Plus", "Home", "Capture", "Left stick", "Right stick" } },
        { "switch_pro", { "B", "A", "Y", "X", "L", "R", "ZL", "ZR", "Minus", "Plus", "Home", "Capture", "Left stick", "Right stick" } },
        { "ds3",        { "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Select", "Start", "PS", "", "L3", "R3" } },
        { "stadia",     { "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "Options", "Menu", "Stadia", "", "L3", "R3" } },
        { "dualsense",  { "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Create", "Options", "PS", "Touchpad", "L3", "R3" } },
        { "ds4",        { "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Share", "Options", "PS", "Touchpad", "L3", "R3" } }
    };
    size_t model = 0, last = sizeof(MODELS) / sizeof(MODELS[0]) - 1;
    while (model < last && pad.type != MODELS[model].type) model++;
    bool isSwitch = pad.type == "switch" || pad.type == "switch_pro" || pad.type == "joycon_pair";
    bool isXbox = pad.type == "xbox360" || pad.type == "xboxone";

    for (int i = 0; i < ACT_COUNT; i++) {
        if (!MODELS[model].labels[i][0]) continue;
        int becomes = i;
        if (isSwitch && !settings.switch_positional && i <= ACT_TRIANGLE) becomes = i ^ 1; // A is Cross, X is Square
        if (settings.swap_triggers && i >= ACT_L1 && i <= ACT_R2) becomes = i < ACT_L2 ? i + 2 : i - 2;
        if (settings.back_touchpad && (isSwitch || isXbox) && i == ACT_SHARE) becomes = ACT_TOUCHPAD;
        if (i == ACT_PS) becomes = settings.guide_action == 0 ? ACT_TOUCHPAD : settings.guide_action == 1 ? ACT_SHARE : ACT_PS;
        std::string& name = names[bit_source(ACTIONS[becomes].ds4_bit) - 1];
        if (name.find(" / ") != std::string::npos) name += " +"; // a third one does not fit
        else name += (name.empty() ? "" : " / ") + std::string(isXbox ? MODELS[model].labels[i] : tr(MODELS[model].labels[i])); // on Xbox "Back" is a name
    }
    std::vector<std::string> extras = split(pad.extras, ',');
    for (size_t i = 0; i < extras.size(); i++) {
        for (size_t e = 0; e < EXTRA_BUTTONS; e++) if (extras[i] == EXTRAS[e].key) names[bit_source(EXTRAS[e].bit) - 1] = tr(EXTRAS[e].name);
    }
}

// "button5 = l1 # comment"
bool ButtonProfile::parse_button_line(const std::string& line, int& button, uint32_t& bit) const {
    std::string s = trim(line);
    size_t eq = s.find('=');
    if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[' || eq == std::string::npos) return false;
    std::string value = s.substr(eq + 1);
    unsigned n = 0;
    if (sscanf(trim(s.substr(0, eq)).c_str(), "button%u", &n) != 1 || n < 1 || n > MAX_SOURCES) return false;
    if (!find_button(trim(value.substr(0, value.find_first_of("#;"))), false, bit)) return false;
    button = (int)n;
    return true;
}

// "l3 = touchpad", also written as "remap_l3 = touchpad"
bool ButtonProfile::parse_rule_line(const std::string& line, int& source, uint32_t& bit) const {
    std::string s = trim(line);
    size_t eq = s.find('=');
    if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[' || eq == std::string::npos) return false;
    std::string key = trim(s.substr(0, eq));
    if (key.compare(0, 6, "remap_") == 0 || key.compare(0, 6, "REMAP_") == 0) key = key.substr(6);
    uint32_t from = 0;
    for (size_t i = 0; i < EXTRA_BUTTONS; i++) if (strcasecmp(key.c_str(), EXTRAS[i].key) == 0) from = EXTRAS[i].bit;
    if ((from == 0 && !find_button(key, true, from)) || from == 0 || !find_button(trim(s.substr(eq + 1)), true, bit)) return false;
    source = bit_source(from);
    return has_source(source); // rules for the D-pad, or for a button this controller does not have, stay as they are
}

void ButtonProfile::apply_buttons(const std::string& content, uint32_t* map) const {
    std::vector<std::string> lines = split(content, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        int button;
        uint32_t bit;
        if (parse_button_line(lines[i], button, bit)) map[button - 1] = swap(bit);
    }
}

// "rx = rz", "invert_ry = 1" or the older "invert ry". Returns 0 = something else, 1 = axis, 2 = inversion (value 0 or 1)
int ButtonProfile::parse_axis_line(const std::string& line, int& role, int& value) const {
    std::string s = trim(line);
    if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') return 0;
    size_t eq = s.find('=');
    std::string key = trim(s.substr(0, eq)), text = eq == std::string::npos ? "" : s.substr(eq + 1);
    text = trim(text.substr(0, text.find_first_of("#;")));
    bool older = key.compare(0, 7, "invert ") == 0 && eq == std::string::npos;
    bool invert = older || key.compare(0, 7, "invert_") == 0 || key.compare(0, 7, "INVERT_") == 0;
    if (invert) key = trim(key.substr(7));
    for (role = 0; role < ROLES && strcasecmp(key.c_str(), ROLE_NAMES[role]) != 0; role++) {}
    if (role == ROLES || (!older && text.empty())) return 0;
    if (invert) {
        value = older || text == "1" || strcasecmp(text.c_str(), "true") == 0 || strcasecmp(text.c_str(), "yes") == 0;
        return 2;
    }
    value = find_axis(text);
    return value || strcasecmp(text.c_str(), "none") == 0 ? 1 : 0;
}

void ButtonProfile::apply_axes(const std::string& content, int* map) const {
    std::vector<std::string> lines = split(content, '\n');
    bool inverted[ROLES], missing[ROLES] = { false };
    int given[ROLES];
    for (int i = 0; i < ROLES; i++) { inverted[i] = map[i] < 0; given[i] = map[i] = abs(map[i]); }
    for (size_t i = 0; i < lines.size(); i++) {
        int role, value;
        int kind = parse_axis_line(lines[i], role, value);
        if (kind == 2) inverted[role] = value != 0;
        if (kind != 1) continue;
        missing[role] = value != 0 && !(axes & (1u << (value - 1)));
        if (!missing[role]) map[role] = value;
    }
    // The payload ignores an axis that is not there, and then the other half of the right stick too: load_mapping()
    if (missing[2] || missing[3]) {
        map[2] = given[2];
        map[3] = given[3];
        for (int i = 4; i < ROLES; i++) if (map[i] != 0 && (map[i] == given[2] || map[i] == given[3])) map[i] = given[i];
    }
    for (int i = 0; i < ROLES; i++) if (inverted[i]) map[i] = -map[i];
}

bool ButtonProfile::apply_rules(const std::string& content, uint32_t* map) const {
    uint32_t seen = 0;
    std::vector<std::string> lines = split(content, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        int source;
        uint32_t bit;
        if (!parse_rule_line(lines[i], source, bit)) continue;
        if (!(seen & (1u << (source - 1)))) map[source - 1] = 0;
        seen |= 1u << (source - 1);
        map[source - 1] |= bit;
    }
    return seen != 0;
}

static const uint16_t DUALSENSE_VID = 0x054C, DUALSENSE_PID = 0x0CE6, DUALSENSE_EDGE_PID = 0x0DF2;
bool ButtonProfile::is_edge() const { return file_vid == DUALSENSE_VID && file_pid == DUALSENSE_EDGE_PID; }

static std::string profile_name(uint16_t vid, uint16_t pid, bool lower = false) {
    char name[32];
    snprintf(name, sizeof(name), lower ? "controllers/%04x_%04x.ini" : "controllers/%04X_%04X.ini", vid, pid);
    return name;
}

static bool read_profile(const std::string& name, std::string& out) {
    return read_file(DATA_DIRS[0] + name, out) || read_file(DATA_DIRS[1] + name, out);
}

static const char* factory_profile(const std::string& filename) {
    for (size_t i = 0; i < sizeof(k_factory_profiles) / sizeof(k_factory_profiles[0]); i++) {
        if (strcasecmp(filename.c_str(), k_factory_profiles[i].filename) == 0) return k_factory_profiles[i].content;
    }
    return NULL;
}

void ButtonProfile::load(const PadStatus& pad, const HidStatus& settings) {
    generic = pad.is_generic();
    swapped = settings.swap_triggers;
    // Triggers that are an axis work without a button. They are swapped too.
    analog_left = !pad.axis_l2 ? -1 : swapped ? ACT_L1 : ACT_L2;
    analog_right = !pad.axis_r2 ? -1 : swapped ? ACT_R1 : ACT_R2;
    file_vid = pad.vid;
    file_pid = pad.pid;
    pad_name = pad.name;
    from_template = false;
    text.clear();
    set_names(pad, settings);

    for (int i = 0; i < MAX_SOURCES; i++) defaults[i] = generic || is_extra(i + 1) ? 0 : has_source(i + 1) ? 1u << i : 0;
    if (settings.mute_touchpad && !names[bit_source(EXTRAS[1].bit) - 1].empty()) defaults[bit_source(EXTRAS[1].bit) - 1] = ORBIS_PAD_BUTTON_TOUCH_PAD;
    if (generic) {
        std::vector<std::string> given = split(pad.defaults, ',');
        for (size_t i = 0; i < given.size() && i < (size_t)MAX_SOURCES; i++) {
            uint32_t bit = 0;
            if (find_button(given[i], false, bit)) defaults[i] = swap(bit);
        }
        std::vector<std::string> names = split(pad.axes, ','), roles = split(pad.roles, ',');
        axes = 0;
        for (size_t i = 0; i < names.size(); i++) if (find_axis(names[i])) axes |= 1u << (find_axis(names[i]) - 1);
        for (int i = 0; i < ROLES; i++) axis[i] = axis_defaults[i] = i < (int)roles.size() ? find_axis(roles[i]) : 0;
        copy(target, defaults);
        const char* factory = factory_profile(profile_name(pad.vid, pad.pid).substr(strlen("controllers/")));
        if (!factory && !pad.builtin) factory = factory_profile("default.ini");
        if (factory) {
            apply_buttons(factory, defaults);
            apply_axes(factory, axis_defaults);
        }

        // The same files as the payload, in the same order
        if (!read_profile(profile_name(pad.vid, pad.pid), text) && !read_profile(profile_name(pad.vid, pad.pid, true), text) && !pad.builtin) {
            from_template = read_profile("controllers/default.ini", text);
        }
        apply_buttons(text, target);
        apply_axes(text, axis);
        memcpy(axis_loaded, axis, sizeof(axis));
    } else {
        axes = 0;
        copy(target, defaults);
        read_profile(profile_name(file_vid, file_pid), text);
        // The same choice as the payload, usb_driver_apply_bt_remap()
        if (is_edge() && text.empty()) read_profile(profile_name(DUALSENSE_VID, DUALSENSE_PID), text); // before, both models had one file
        if (!apply_rules(text, target) && pad.is_dualsense() && pad.bluetooth && pad.model_unknown) {
            std::string edge;
            if (read_profile(profile_name(DUALSENSE_VID, DUALSENSE_EDGE_PID), edge) && apply_rules(edge, target)) {
                file_pid = DUALSENSE_EDGE_PID;
                text = edge;
            }
        }
    }
    copy(loaded, target);
    cycle_action = -1;
}

void ButtonProfile::load(const OfDs4Settings& settings) {
    PadStatus pad;
    pad.type = "ds4";
    generic = from_template = false;
    analog_left = analog_right = -1;
    set_names(pad, HidStatus()); // the settings of the payload do not reach this controller
    names[bit_source(ACTIONS[ACT_PS].ds4_bit) - 1].clear();
    names[bit_source(ACTIONS[ACT_SHARE].ds4_bit) - 1].clear();
    for (int i = 0; i < MAX_SOURCES; i++) target[i] = defaults[i] = has_source(i + 1) ? 1u << i : 0;
    for (int i = 0; i < OF_DS4_BUTTONS; i++) {
        int source = bit_source(OF_DS4_NAMES[i].bit);
        if (has_source(source)) target[source - 1] = settings.to[i];
    }
    copy(loaded, target);
    cycle_action = -1;
}

void ButtonProfile::store(OfDs4Settings& settings) const {
    for (int i = 0; i < OF_DS4_BUTTONS; i++) {
        int source = bit_source(OF_DS4_NAMES[i].bit);
        if (has_source(source)) settings.to[i] = target[source - 1];
    }
}

int ButtonProfile::first_source(int action) const {
    for (int i = 0; i < MAX_SOURCES; i++) {
        if (has_source(i + 1) && (generic || !is_extra(i + 1)) && (target[i] & ACTIONS[action].ds4_bit)) return i + 1;
    }
    return 0;
}

std::string ButtonProfile::value(int action) const {
    std::string text;
    int count = 0, added = 0;
    for (int n = 0; n < 2 * MAX_SOURCES; n++) { // the extra buttons last
        int i = n % MAX_SOURCES;
        if ((!generic && is_extra(i + 1)) != (n >= MAX_SOURCES)) continue;
        if (!has_source(i + 1) || !(target[i] & ACTIONS[action].ds4_bit)) continue;
        if (n >= MAX_SOURCES && count > 0) { added++; continue; }
        if (++count == 1) text = names[i];
        else if (count == 2) text += ", " + (generic ? std::to_string(i + 1) : names[i]);
    }
    if (count > 2) text += " +";
    if (added) text += " +" + std::to_string(added);           // their rows show which ones
    if (count == 0) text = tr(action == analog_left || action == analog_right ? "Trigger" : "None");
    return text;
}

bool ButtonProfile::is_changed(int action) const {
    for (int i = 0; i < MAX_SOURCES; i++) {
        if (has_source(i + 1) && (generic || !is_extra(i + 1)) && ((target[i] ^ defaults[i]) & ACTIONS[action].ds4_bit)) return true;
    }
    return false;
}

int ButtonProfile::changes() const {
    int count = 0;
    for (int a = 0; a < ACT_COUNT; a++) count += is_changed(a) ? 1 : 0;
    for (int n = 0; n < extra_count(); n++) count += extra_changed(n) ? 1 : 0;
    for (int n = 0; n < stick_count(); n++) count += stick_changed(n) ? 1 : 0;
    return count;
}

bool ButtonProfile::edited() const {
    return memcmp(target, loaded, sizeof(target)) != 0 || memcmp(axis, axis_loaded, sizeof(axis)) != 0;
}

void ButtonProfile::assign(int action, int source) {
    uint32_t bit = ACTIONS[action].ds4_bit, taken = 0;
    cycle_action = -1;
    if (source != 0) {
        if (!has_source(source)) return;
        if (!generic && is_extra(source)) {
            target[source - 1] = bit;
            return;
        }
        taken = target[source - 1] & ~bit;
        target[source - 1] = bit;
    }
    for (int i = 0; i < MAX_SOURCES; i++) {
        if (i == source - 1 || !(target[i] & bit) || (!generic && is_extra(i + 1))) continue;
        target[i] = (target[i] & ~bit) | taken;
        taken = 0;
    }
}

// Trying one button after another must not disturb the actions on the way: every step starts from the same mapping
void ButtonProfile::cycle(int action, int dir) {
    if (cycle_action != action) copy(cycle_start, target);
    int source = first_source(action);
    do {
        source = (source + dir + MAX_SOURCES + 1) % (MAX_SOURCES + 1);
    } while (source != 0 && (!has_source(source) || (!generic && is_extra(source))));
    copy(target, cycle_start);
    if (source != first_source(action)) assign(action, source);
    cycle_action = action;
}

int ButtonProfile::extra_source(int n) const {
    for (size_t e = 0; !generic && e < EXTRA_BUTTONS; e++) {
        int source = bit_source(EXTRAS[e].bit);
        if (has_source(source) && n-- == 0) return source;
    }
    return 0;
}

int ButtonProfile::extra_count() const {
    int n = 0;
    while (extra_source(n)) n++;
    return n;
}

static const struct { uint32_t bit; const char* name; } CHOICES[] = {
    { 0, "None" }, { ORBIS_PAD_BUTTON_CROSS, "Cross" }, { ORBIS_PAD_BUTTON_CIRCLE, "Circle" }, { ORBIS_PAD_BUTTON_SQUARE, "Square" },
    { ORBIS_PAD_BUTTON_TRIANGLE, "Triangle" }, { ORBIS_PAD_BUTTON_L1, "L1" }, { ORBIS_PAD_BUTTON_R1, "R1" }, { ORBIS_PAD_BUTTON_L2, "L2" },
    { ORBIS_PAD_BUTTON_R2, "R2" }, { ORBIS_PAD_BUTTON_L3, "L3" }, { ORBIS_PAD_BUTTON_R3, "R3" }, { ORBIS_PAD_BUTTON_UP, "D-pad up" },
    { ORBIS_PAD_BUTTON_DOWN, "D-pad down" }, { ORBIS_PAD_BUTTON_LEFT, "D-pad left" }, { ORBIS_PAD_BUTTON_RIGHT, "D-pad right" },
    { ORBIS_PAD_BUTTON_TOUCH_PAD, "Touchpad" }, { DS4_SHARE, "Share" }, { ORBIS_PAD_BUTTON_OPTIONS, "Options" }, { DS4_PS, "PS" }
};
static const int CHOICE_COUNT = sizeof(CHOICES) / sizeof(CHOICES[0]);

static int choice_of(uint32_t bits) {
    for (int i = 1; i < CHOICE_COUNT; i++) if (bits & CHOICES[i].bit) return i;
    return 0;
}

std::string ButtonProfile::extra_name(int n) const { return names[extra_source(n) - 1]; }
std::string ButtonProfile::extra_value(int n) const { return tr(CHOICES[choice_of(target[extra_source(n) - 1])].name); }
bool ButtonProfile::extra_changed(int n) const { int i = extra_source(n) - 1; return target[i] != defaults[i]; }

void ButtonProfile::cycle_extra(int n, int dir) {
    uint32_t& bits = target[extra_source(n) - 1];
    bits = CHOICES[(choice_of(bits) + dir + CHOICE_COUNT) % CHOICE_COUNT].bit;
    cycle_action = -1;
}

bool ButtonProfile::copy_to_extra(int n, int source) {
    if (!has_source(source) || is_extra(source) || target[source - 1] == 0) return false;
    target[extra_source(n) - 1] = target[source - 1];
    return true;
}

int ButtonProfile::stick_count() const {
    int count = 0;
    for (int i = 0; i < AXIS_COUNT; i++) count += axes >> i & 1;
    return !generic || count < 2 ? 0 : count < 4 ? 1 : 2; // an arcade stick has only two axes
}

bool ButtonProfile::stick_changed(int stick) const {
    return axis[2 * stick] != axis_defaults[2 * stick] || axis[2 * stick + 1] != axis_defaults[2 * stick + 1];
}

// The other stick, or the trigger, that had this axis gets the old one: the controller may have them exchanged
void ButtonProfile::use_axis(int role, int value) {
    int old = axis[role];
    axis[role] = value;
    for (int i = 0; i < ROLES; i++) {
        if (i == role || abs(axis[i]) != abs(value)) continue;
        axis[i] = old;
        old = 0;
    }
}

void ButtonProfile::set_stick(int stick, int up, int right) {
    use_axis(2 * stick + 1, -up);   // up is the low end, like on the DualShock 4
    use_axis(2 * stick, right);
}

void ButtonProfile::reset_defaults() {
    memcpy(axis, axis_defaults, sizeof(axis));
    copy(target, defaults);
    cycle_action = -1;
}

void ButtonProfile::undo() {
    memcpy(axis, axis_loaded, sizeof(axis));
    copy(target, loaded);
    cycle_action = -1;
}

// Everything else in the file stays: vibration, comments, axes that were not changed here
static std::string axis_line(int role, int axis) { return std::string(ROLE_NAMES[role]) + " = " + (axis ? AXES[abs(axis) - 1] : "none") + "\n"; }
static std::string invert_line(int role, int axis) { return std::string("invert_") + ROLE_NAMES[role] + (axis < 0 ? " = 1\n" : " = 0\n"); }

std::string ButtonProfile::make_button_file() const {
    std::string out;
    uint32_t written = 0;
    const bool moved = memcmp(axis, axis_loaded, sizeof(axis)) != 0;
    bool axis_done[ROLES] = { false }, invert_done[ROLES] = { false };
    if (text.empty() || from_template) {
        char ids[64];
        snprintf(ids, sizeof(ids), "vendor_id = 0x%04X\nproduct_id = 0x%04X\n", file_vid, file_pid);
        out = "# OneFamily Generic Controller Profile\n[Info]\nname = " + pad_name + "\n" + ids;
    }
    std::vector<std::string> lines = split(text, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        int button, role, value;
        uint32_t bit;
        std::string s = trim(lines[i]);
        int kind = parse_axis_line(s, role, value);
        if (kind != 0 && moved) {
            // Every line must say what happens now, also one that had no effect until now
            bool& done = kind == 1 ? axis_done[role] : invert_done[role];
            bool right = kind == 1 ? value == abs(axis[role]) : (value != 0) == (axis[role] < 0);
            if (!done) out += right ? s + "\n" : kind == 1 ? axis_line(role, axis[role]) : invert_line(role, axis[role]);
            done = true;
        } else if (parse_button_line(s, button, bit)) {
            if (written & (1u << (button - 1))) continue;
            written |= 1u << (button - 1);
            char line[48];
            snprintf(line, sizeof(line), "button%d = %s\n", button, button_key(swap(target[button - 1])));
            out += line;
        } else if (!from_template || (s != "[Info]" && s.compare(0, 4, "name") != 0 && (s.empty() || s[0] != '#' || i > 0))) {
            out += s + "\n";
        }
    }
    std::string more;
    for (int i = 0; i < MAX_SOURCES; i++) {
        if (!has_source(i + 1) || (written & (1u << i))) continue;
        char line[48];
        snprintf(line, sizeof(line), "button%d = %s\n", i + 1, button_key(swap(target[i])));
        more += line;
    }
    if (!more.empty()) out += "\n[Buttons]\n" + more;
    std::string placed, inverted;
    for (int i = 0; i < ROLES && moved; i++) {
        if (!axis_done[i] && axis[i] != axis_loaded[i]) placed += axis_line(i, axis[i]);
        if (!invert_done[i] && axis[i] < 0) inverted += invert_line(i, axis[i]);
    }
    if (!placed.empty()) out += "\n[Axes]\n" + placed;
    if (!inverted.empty()) out += "\n[Invert]\n" + inverted;
    return out;
}

static const char* const RULES_COMMENT = "# Changed in the OneFamily app: button = what it does";

std::string ButtonProfile::make_rule_file() const {
    std::string rules, rest;
    for (int i = 0; i < MAX_SOURCES; i++) {
        if (!has_source(i + 1) || target[i] == defaults[i]) continue;
        std::string key = std::string(button_key(1u << i)) + " = ";
        if (target[i] == 0) rules += key + "none\n";
        for (int b = 0; b < MAX_SOURCES; b++) {
            if (target[i] & (1u << b)) rules += key + button_key(1u << b) + "\n";
        }
    }
    std::vector<std::string> lines = split(text, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        int source;
        uint32_t bit;
        std::string s = trim(lines[i]);
        if (s != RULES_COMMENT && !parse_rule_line(s, source, bit)) rest += s + "\n";
    }
    if (trim(rest).empty()) rest.clear();
    // First: the payload only reads the first 2 KB
    return rules.empty() ? rest : std::string(RULES_COMMENT) + "\n" + rules + rest;
}

static bool write_profile(const std::string& path, const std::string& content) {
    if (content.empty()) {
        sceKernelUnlink(path.c_str());
        return true;
    }
    return replace_file(path.c_str(), content.data(), content.size());
}

bool ButtonProfile::save() {
    std::string content = generic ? make_button_file() : make_rule_file();
    // Without a file, the Edge would use the one of the DualSense again
    std::string dualsense;
    if (content.empty() && is_edge() && read_profile(profile_name(DUALSENSE_VID, DUALSENSE_PID), dualsense)) content = std::string(RULES_COMMENT) + "\n";
    if (content.size() >= (generic ? 4096u : 2048u)) return false; // more than the payload reads

    std::string name = profile_name(file_vid, file_pid);
    bool written = false;
    for (int i = 0; i < 2; i++) {
        backup_exists[i] = read_file(DATA_DIRS[i] + name, backup[i]);
        mkdir((std::string(DATA_DIRS[i]) + "controllers").c_str(), 0777);
        written |= write_profile(DATA_DIRS[i] + name, content);
    }
    if (!written) return false;
    text = content;
    from_template = false;
    copy(loaded, target);
    memcpy(axis_loaded, axis, sizeof(axis));
    cycle_action = -1;
    notify_daemon_reload();
    return true;
}

void ButtonProfile::restore() {
    std::string name = profile_name(file_vid, file_pid);
    for (int i = 0; i < 2; i++) write_profile(DATA_DIRS[i] + name, backup_exists[i] ? backup[i] : std::string());
    notify_daemon_reload();
}
