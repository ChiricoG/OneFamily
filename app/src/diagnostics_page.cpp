#include "diagnostics_page.h"
#include "ds4_config.h"
#include "file_util.h"
#include "i18n.h"
#include "installer.h"
#include "onefamily_version.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char* const DIRS[2] = { "/data/onefamily/", "/user/data/onefamily/" };
static const size_t LOG_LIMIT = 1100 * 1024;    // the payload starts a new file at 1 MB
static const int LOG_DELAY = 6;                 // frames: L1 / R1 can pass this tab without reading the log

static std::string number(long long n) {
    char text[24];
    snprintf(text, sizeof(text), "%lld", n);
    return text;
}

static std::string firmware_name(uint32_t bcd) {
    char text[16];
    snprintf(text, sizeof(text), "%X.%02X", (bcd >> 8) & 0xFF, bcd & 0xFF);
    return bcd ? std::string(text) : tr(std::string("Not known"));
}

// From /data/onefamily, or from the place that the payload uses when it cannot write there
static bool read_data(const char* name, std::string& out, size_t limit, std::string* path = NULL) {
    for (int i = 0; i < 2; i++) {
        std::string p = std::string(DIRS[i]) + name;
        if (!read_all(p.c_str(), out, limit)) continue;
        if (path) *path = p;
        return true;
    }
    return false;
}

// =============================================================================
// Private data
// =============================================================================

// The same controller keeps its number
std::string DiagnosticsPage::address_name(const std::string& address) {
    size_t n = 0;
    while (n < addresses.size() && addresses[n] != address) n++;
    if (n == addresses.size()) addresses.push_back(address);
    return "address " + number((long long)n + 1);
}

// The report is made to be published. The log contains the name of the PS4 user (name='...', User='...' in older
// versions), the status file "user = ...", and both can contain Bluetooth addresses: 0x and 9 to 13 digits, or the last
// 8 bytes of a Bluetooth event, "event 0x18 [...]", which begin with the last part of the address.
std::string DiagnosticsPage::hide_private(const std::string& text) {
    static const char* const NAMES[2] = { " name='", " User='" };
    std::string out;
    out.reserve(text.size());
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        end = end == std::string::npos ? text.size() : end + 1;
        std::string line = text.substr(pos, end - pos);
        pos = end;

        for (int i = 0; i < 2; i++) {
            size_t at = line.find(NAMES[i]);
            if (at == std::string::npos) continue;
            at += strlen(NAMES[i]);
            size_t last = line.rfind('\''); // the name itself may contain one
            line.replace(at, last > at ? last - at : last == at ? 0 : line.size() - at, "hidden");
        }
        if (line.compare(0, 7, "user = ") == 0) line = "user = hidden\n";

        size_t event = line.find(": event 0x"), open = event == std::string::npos ? event : line.find('[', event);
        if (open != std::string::npos && line.size() > open + 17) {
            size_t stop = line.find_first_not_of("0123456789abcdefABCDEF", open + 17);
            std::string bytes = line.substr(open + 17, stop == std::string::npos ? stop : stop - open - 17);
            unsigned long long address = 0;
            for (int i = (int)bytes.size() / 2 - 1; i >= 0; i--) address = address << 8 | strtoul(bytes.substr(2 * i, 2).c_str(), NULL, 16);
            char text[24];
            snprintf(text, sizeof(text), "0x%llX", address);
            line.replace(open + 17, bytes.size(), address ? " " + address_name(text) : "");
        }

        for (size_t at = 0; (at = line.find("0x", at)) != std::string::npos;) {
            size_t stop = line.find_first_not_of("0123456789abcdefABCDEF", at + 2);
            if (stop == std::string::npos) stop = line.size();
            size_t digits = stop - at - 2;
            bool time = at >= 5 && line.compare(at - 5, 5, "time=") == 0;
            if (digits < 9 || digits > 13 || time) {
                at = stop;
                continue;
            }
            std::string shown = address_name(line.substr(at, stop - at));
            line.replace(at, stop - at, shown);
            at += shown.size();
        }
        out += line;
    }
    return out;
}

// =============================================================================
// Log
// =============================================================================
static char level_of(const std::string& text, size_t start) {
    return text.compare(start, 7, "[ERROR]") == 0 ? 'E' : text.compare(start, 6, "[WARN]") == 0 ? 'W' : 'I';
}

void DiagnosticsPage::read_log() {
    std::string raw;
    view.logPath.clear();
    if (read_data("onefamily.log", raw, LOG_LIMIT, &view.logPath)) {
        size_t last = raw.rfind('\n'); // the last line may still be on its way
        raw.erase(last == std::string::npos ? 0 : last + 1);
    }
    logText = hide_private(raw);
    allLines.clear();
    problems.clear();
    for (size_t pos = 0; pos < logText.size(); pos = logText.find('\n', pos) + 1) {
        if (logText[pos] == '\n') continue;
        allLines.push_back((uint32_t)pos);
        if (level_of(logText, pos) != 'I') problems.push_back((uint32_t)pos);
    }
}

// "[WARN] [12.345] text"
DiagLine DiagnosticsPage::line_at(uint32_t start) const {
    DiagLine line;
    line.level = level_of(logText, start);
    line.text = logText.substr(start, logText.find('\n', start) - start);
    size_t open = line.text.find("] ["), close = open == std::string::npos ? open : line.text.find("] ", open + 3);
    if (line.text[0] == '[' && close != std::string::npos) {
        line.time = line.text.substr(open + 3, close - open - 3);
        line.text.erase(0, close + 2);
    }
    for (size_t at; (at = line.text.find("\xE2\x80\x94")) != std::string::npos;) line.text.replace(at, 3, "-"); // not in the font
    return line;
}

void DiagnosticsPage::show_lines(int first) {
    const std::vector<uint32_t>& list = view.problemsOnly ? problems : allLines;
    int last = (int)list.size() - DiagnosticsView::LOG_ROWS;
    if (first > last) first = last;
    if (first < 0) first = 0;
    view.logFirst = first;
    view.logTotal = (int)list.size();
    view.lines.clear();
    for (int i = first; i < view.logTotal && i < first + DiagnosticsView::LOG_ROWS; i++) {
        DiagLine line = line_at(list[i]);
        size_t cut = (size_t)logShift < line.text.size() ? (size_t)logShift : line.text.size();
        while (cut < line.text.size() && ((unsigned char)line.text[cut] & 0xC0) == 0x80) cut++; // not inside a UTF-8 character
        line.text.erase(0, cut);
        view.lines.push_back(line);
    }
}

void DiagnosticsPage::update_log(uint32_t pressed, uint32_t held) {
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        view.log = false;
        view.lines.clear();
        return;
    }
    const int page = DiagnosticsView::LOG_ROWS - 1;
    int first = view.logFirst, shift = logShift;
    if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        view.problemsOnly = !view.problemsOnly;
        logShift = 0;
        show_lines((int)allLines.size()); // the newest ones
        return;
    }
    if (pressed & ORBIS_PAD_BUTTON_L1) first -= page;
    if (pressed & ORBIS_PAD_BUTTON_R1) first += page;
    if (pressed & ORBIS_PAD_BUTTON_UP) first -= 3;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) first += 3;
    if (pressed & ORBIS_PAD_BUTTON_LEFT) shift -= 40; // the rest of long lines
    if (pressed & ORBIS_PAD_BUTTON_RIGHT) shift += 40;

    // Up or down held: faster and faster
    uint32_t hold = held & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN);
    heldFrames = hold && !(pressed & hold) ? heldFrames + 1 : 0;
    if (heldFrames > 20) first += (hold & ORBIS_PAD_BUTTON_UP ? -1 : 1) * (heldFrames > 180 ? 12 : heldFrames > 80 ? 3 : 1);

    if (shift < 0) shift = 0;
    if (shift > 480) shift = 480;
    if (first == view.logFirst && shift == logShift) return;
    logShift = shift;
    show_lines(first);
}

// =============================================================================
// Checks
// =============================================================================
void DiagnosticsPage::read_files() {
    autorunOn = Installer::isAutorunOn();
    audioPlugin = Installer::isAudioPluginOn();
    ds4Plugin = Installer::isDs4PluginOn();
    gamepadHelper = Installer::isGamepadHelperOn();
    firmware = Installer::firmware();
    OfDs4Config ds4;
    load_ds4_config(ds4);
    ds4On = ds4.enabled != 0;
    std::string text;
    ds4Loaded = read_data("ds4_plugin.log", text, 1);
}

// What a warning of the log means. Others are shown as they are.
static std::string explain(const std::string& text) {
    static const struct { const char* part; const char* meaning; } KNOWN[] = {
        { "no input for", "a DualSense was connected, but no buttons arrived." },
        { "Pairing fix: the console stopped", "the console stopped with the pairing fix. It is off until the next restart." },
        { "Pairing fix", "the pairing fix could not be turned on." },
        { "USB pairing: the console stopped", "the PS4 stopped with the pairing by cable, so it is off." },
        { "USB pairing", "a DualSense could not be paired by cable." },
        { "no reports in Extended mode", "no buttons arrived in Extended mode. The DualSense uses Safe Mode." },
        { "does not take 78-byte reports", "the PS4 did not accept Extended mode. The DualSense uses Safe Mode." },
        { "code for 78-byte reports was not", "the PS4 did not accept Extended mode. The DualSense uses Safe Mode." },
        { "stopped right after the first try", "the PS4 stopped after the last try of Extended mode. The DualSense uses Safe Mode." },
        { "EP_IN error", "a USB controller stopped answering for a moment." },
        { "interrupt transfer returned", "a USB controller stopped answering for a moment." },
        { "15s cooldown", "a USB controller had many errors and was left alone for 15 seconds." },
        { "0 buttons and 0 axes", "a USB device without buttons was ignored." },
        { "report descriptor", "a USB controller did not describe its buttons." },
        { "recognized but", "a USB controller was found, but it could not be started." },
        { "detached during", "a USB controller was unplugged while it was starting." },
        { "no virtual pad slot", "there was no free place for one more controller." },
        { "libSceUsbd", "the USB part did not start." },
        { "initialize USB", "the USB part did not start." },
        { "Bluetooth search: OneFamily or", "the PS4 or OneFamily stopped during the search for newer Xbox controllers." },
        { "Bluetooth search", "the search for newer Xbox controllers had a problem." },
        { "DualSense Edge:", "the DualSense Edge could not be turned on. The DualSense works as before." },
        { "/dev/bt", "the Bluetooth part had to stop or to start again." },
        { "allowlist patch failed", "a DualSense cannot connect on this firmware." },
        { "DualSense search", "Bluetooth is off for the DualSense on this firmware. See PS4 firmware on this page." },
        { "is off after a crash", "Xbox or Switch controllers by Bluetooth are off, because the PS4 stopped with them." },
        { "More Bluetooth: OneFamily or", "Xbox or Switch controllers by Bluetooth are off, because the PS4 stopped with them." },
        { "no full reports", "a Nintendo controller by Bluetooth has no motion sensors and vibration." },
        { "More Bluetooth", "Xbox or Switch controllers by Bluetooth had a problem." },
        { "DualSense audio", "Game Audio had a problem." }
    };
    for (size_t i = 0; i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++) {
        if (text.find(KNOWN[i].part) != std::string::npos) return tr(KNOWN[i].meaning);
    }
    size_t cut = text.size() > 110 ? text.rfind(' ', 107) : std::string::npos;
    return cut == std::string::npos ? text : text.substr(0, cut) + " (...)";
}

// "seconds" ago, -1 = not known
static std::string last_message(long long seconds, const std::string& text) {
    const int minutes = (int)(seconds / 60), hours = minutes / 60;
    if (seconds < 0) return format("The last one: %s", text.c_str());
    if (minutes < 1) return format("The last one, less than a minute ago: %s", text.c_str());
    if (hours < 1) return format(minutes == 1 ? "The last one, %d minute ago: %s" : "The last one, %d minutes ago: %s", minutes, text.c_str());
    return format(hours == 1 ? "The last one, %d hour ago: %s" : "The last one, %d hours ago: %s", hours, text.c_str());
}

// After a crash a kind of controller stays off until the user turns it off and on
static const char TRY_AGAIN[] = "Create a report. To try again: Controllers > Connect by Bluetooth, turn it off with Square and connect it again.";

static DiagItem item(const char* title, DiagState state, const std::string& value, const std::string& found, const std::string& todo = "") {
    DiagItem i = { title, state, value, found, todo };
    return i;
}

static const char* const RESTART = "Turn the PS4 off and on again, then start GoldHEN.";

static DiagItem check_payload(const HealthReport& health, bool checking) {
    static const char* const T = "OneFamily";
    if (checking) return item(T, DIAG_OFF, "Checking", "Waiting for the answer of the payload.");
    switch (health.state) {
        case HEALTH_RUNNING:
            return item(T, DIAG_OK, format("Running, %s", ONEFAMILY_VERSION_STRING), "The payload answers, and it has the same version as this app.");
        case HEALTH_OLD_RUNNING:
            return item(T, DIAG_NOTE, "Restart needed", health.runningVersion.empty() ?
                        format("An older version is still running. %s starts after a restart.", ONEFAMILY_VERSION_STRING) :
                        format("%s is still running. %s starts after a restart.", health.runningVersion.c_str(), ONEFAMILY_VERSION_STRING), RESTART);
        case HEALTH_RESTART:
            return item(T, DIAG_NOTE, "Restart needed", "OneFamily is installed. It starts after a restart.", RESTART);
        case HEALTH_STOPPED:
            return item(T, DIAG_BAD, "Stopped", "It started after the last restart, but it does not answer any more.",
                        "Create a report now: a restart begins a new log. Then turn the PS4 off and on again.");
        default:
            return item(T, DIAG_BAD, "Not running", health.restartKnown ? "The PS4 was restarted, but GoldHEN did not start OneFamily." :
                        "It must be started by GoldHEN after each restart.",
                        "Use GoldHEN 2.4b18.10 or newer, turn on Settings > GoldHEN > PayLoader > Enable AutoRun, then restart the PS4.");
    }
}

static DiagItem check_firmware(uint32_t fw, const HidStatus& st, bool running) {
    static const char* const T = "PS4 firmware";
    std::string name = firmware_name(fw);
    if (!fw) return item(T, DIAG_OFF, name, "The PS4 did not tell its firmware.");
    if (!running || st.bluetooth_ready < 0) return item(T, DIAG_OK, name, "OneFamily must run to tell what works on this firmware.");
    switch (st.bluetooth_ready ? 0 : st.bluetooth_search) {
        case 2: case 5:
            return item(T, DIAG_OK, format("%s, only USB", name.c_str()), "USB controllers work. A DualSense cannot connect: OneFamily did not find what it needs for Bluetooth.");
        case 3:
            return item(T, DIAG_NOTE, format("%s, only USB", name.c_str()), "USB controllers work. The search for Bluetooth is off in onefamily.ini (dualsense_search).",
                        "Take the line dualsense_search out of onefamily.ini, then restart the PS4.");
        case 4:
            return item(T, DIAG_NOTE, format("%s, only USB", name.c_str()), "USB controllers work. Bluetooth is off for the DualSense, because the PS4 stopped after the last try.",
                        "Restart the PS4 to try once more. If it stops again, Bluetooth stays off. Please create a report.");
        case 6:
            return item(T, DIAG_NOTE, format("%s, only USB", name.c_str()), "USB controllers work. OneFamily could not write a file it needs to try Bluetooth safely.",
                        "Free some space on the PS4, then restart it.");
        default: break;
    }
    if (!st.bluetooth_ready) {
        return item(T, DIAG_BAD, format("%s, no Bluetooth", name.c_str()), "The Bluetooth part of OneFamily did not start, so a DualSense cannot connect. USB controllers are not affected.",
                    "Restart the PS4. If it stays like this, create a report.");
    }
    if (fw < 0x0900 && (st.extended_state < 0 || st.extended_state == 3)) return item(T, DIAG_OK, name, "USB controllers work. A DualSense by Bluetooth is experimental below 9.00: buttons, sticks and triggers.");
    if (st.extended_state == 4) return item(T, DIAG_NOTE, name, "USB controllers work. By Bluetooth a DualSense uses Safe Mode, because the PS4 stopped after the last try of Extended mode.",
                                            "Create a report. To try again, open the DualSense in Controllers: Bluetooth Mode, Safe and then Extended.");
    if (st.extended_state == 2) return item(T, DIAG_OK, name, "USB controllers work. By Bluetooth a DualSense uses Safe Mode, without vibration: no buttons arrived with Extended mode.");
    if (st.extended_state == 1) return item(T, DIAG_OK, name, "USB controllers work. Extended mode works on this firmware: a DualSense by Bluetooth has vibration and motion sensors.");
    return item(T, DIAG_OK, name, "USB controllers work. Extended mode for a DualSense by Bluetooth is new on this firmware. If no buttons arrive, Safe Mode is used.");
}

static DiagItem check_dualsense(uint32_t fw, const HidStatus& st, int mode, bool edge, bool running) {
    static const char* const T = "DualSense";
    if (!running) return item(T, DIAG_OFF, "Not known", "OneFamily must run to check it.");
    int count = 0, silent = 0, waiting = 0, safe = 0;
    bool refused = false;
    for (size_t i = 0; i < st.pads.size(); i++) {
        const PadStatus& pad = st.pads[i];
        if (!pad.is_dualsense() || !pad.bluetooth) continue;
        count++;
        if (pad.silent == 1) silent++;
        else if (pad.silent == 2) waiting++;
        else if (!pad.extended) { safe++; refused |= pad.extended_refused; }
    }
    const std::string fix = st.pairing_fix == 1 ? "The fix for a DualSense that sends nothing after pairing is on." :
                            st.pairing_fix == 2 ? "The pairing fix is off in onefamily.ini (dualsense_pairing_fix)." :
                            st.pairing_fix == 3 ? "The pairing fix is off until the next restart: the console stopped while it was starting." :
                            st.pairing_fix == 4 ? "The pairing fix could not be turned on." :
                            st.pairing_fix == 5 ? "The pairing fix is off: the console stopped twice while it was starting." : "";
    // The Edge is off until the user turns it on: only then its state matters
    const int edgeState = edge && st.bluetooth_ready == 1 ? st.edge_state : -1;
    const std::string noEdge = count ? format("%d connected, no Edge", count) : tr(std::string("No Edge"));
    if (edgeState >= 0 && edgeState != 1 && !silent && !waiting) {
        if (edgeState == 2) return item(T, DIAG_NOTE, noEdge, "This PS4 does not have what the DualSense Edge needs for Bluetooth. Nothing was changed: the DualSense works as before.",
                                        "Turn it off with Square in Controllers > Connect by Bluetooth. Please create a report.");
        if (edgeState == 3) return item(T, DIAG_NOTE, noEdge, "The DualSense Edge is off, because the PS4 stopped after the last try. The DualSense works as before.",
                                        TRY_AGAIN);
        return item(T, DIAG_NOTE, noEdge, "The DualSense Edge could not be turned on. The DualSense works as before.", "Restart the PS4. If it stays like this, create a report.");
    }
    if (count == 0 && edgeState == 1) {
        return item(T, DIAG_OFF, "None by Bluetooth", "The DualSense Edge is ready to connect, and so is the DualSense.",
                    "To pair it, hold Create and PS until the light blinks, then choose it in the PS4: Settings > Devices > Bluetooth Devices.");
    }
    if (count == 0 && st.cable_pairing == 4) {
        return item(T, DIAG_NOTE, "None by Bluetooth", "Pairing by cable is off, because the PS4 stopped with it. In the PS4 settings a DualSense can still be paired.",
                    "Create a report. To try again, turn it off and on in Controllers > Connect by Bluetooth, with Square.");
    }
    if (count == 0) {
        return item(T, DIAG_OFF, "None by Bluetooth", sentences("A DualSense without a cable is checked here.", fix),
                    st.cable_pairing == 1 ? "To pair one, connect its cable to the PS4 and press PS." :
                    st.cable_pairing == 3 ? "To pair one, use the PS4: Settings > Devices > Bluetooth Devices. Pairing by cable is not possible on this PS4." : "");
    }
    const std::string inSafeMode = format("%d connected, Safe Mode", count);
    if (silent || waiting) {
        const char* todo = st.pairing_fix == 0 ? "This happens right after pairing. Hold PS for 10 seconds until its light turns off, then press PS once. If it stays like this, create a report." :
                           st.pairing_fix == 2 ? "Take the line dualsense_pairing_fix out of onefamily.ini, then restart the PS4." :
                           st.pairing_fix == 3 ? "Restart the PS4: the pairing fix is tried again." :
                           st.pairing_fix == 5 ? "Please create a report. The pairing fix is tried again with the next version." :
                           "Hold PS for 10 seconds until its light turns off, do not touch it for 6 minutes, then press PS once.";
        return silent ? item(T, DIAG_BAD, "Connected, no buttons", "The PS4 and the DualSense are connected, but no buttons arrive.", todo)
                      : item(T, DIAG_NOTE, "Press a button on it", "Nothing arrived yet. Press a button on the DualSense: if this does not change, there is a problem.", todo);
    }
    if (!safe) return item(T, DIAG_OK, format("%d connected, Extended", count), sentences("Vibration, motion sensors, touchpad, lights and triggers work.", fix));
    if (mode == 0) return item(T, DIAG_OK, inSafeMode, "Safe mode is chosen in its settings: no vibration, motion sensors or touchpad.");
    if (fw && fw < 0x0900 && (st.extended_state < 0 || st.extended_state == 3)) {
        return item(T, DIAG_OK, inSafeMode, "Buttons, sticks and triggers. OneFamily did not find what Extended mode needs on this firmware.");
    }
    if (st.extended_state == 4) {
        return item(T, DIAG_NOTE, inSafeMode, "The PS4 stopped after the last try of Extended mode, so OneFamily uses Safe mode.",
                    "Create a report. To try again, open the DualSense in Controllers: Bluetooth Mode, Safe and then Extended.");
    }
    if (st.extended_state == 2) {
        return item(T, DIAG_NOTE, inSafeMode, "With Extended mode no buttons arrived on this PS4, so OneFamily uses Safe mode.",
                    "Create a report. To try again, open the DualSense in Controllers: Bluetooth Mode, Safe and then Extended.");
    }
    if (refused) {
        return item(T, DIAG_NOTE, inSafeMode, "The PS4 did not accept Extended mode for this controller: no vibration, motion sensors or touchpad.",
                    "Turn the DualSense off and on again. If it stays like this, create a report.");
    }
    return item(T, DIAG_NOTE, inSafeMode, "Extended mode did not start: no vibration, motion sensors or touchpad.",
                "Wait a few seconds after connecting. If it stays like this, create a report.");
}

static DiagItem check_controllers(const ControllersView& view, int moreBluetooth, bool running) {
    static const char* const T = "Controllers";
    if (!running) return item(T, DIAG_OFF, "Not known", "OneFamily must run to check them.");
    std::string names;
    bool waiting = false;
    for (size_t i = 0; i < view.cards.size(); i++) {
        const PadCard& card = view.cards[i];
        if (!names.empty()) names += ", ";
        names += card.native ? tr("DualShock 4 (without OneFamily)") : card.pad.name;
        if (!card.native && !card.pad.bluetooth && card.pad.silent == 2) waiting = true;
    }
    // The other brands are off by Bluetooth until the user turns one on: only then the state matters
    const bool both = moreBluetooth == 5;
    static const char ONLY_ONE[] = "Choose only one of them in Controllers > Connect by Bluetooth.";
    const std::string brand = both ? "Nintendo and Xbox" : moreBluetooth == 4 ? "Xbox Series" : moreBluetooth == 3 ? "Xbox One" : "Nintendo";
    const std::string onlyUsb = names.empty() ? format("%s only by USB", brand.c_str()) : both ? format("%d connected", (int)view.cards.size()) : format("%d connected, %s only by USB", (int)view.cards.size(), brand.c_str());
    switch (moreBluetooth ? view.status.more_bluetooth : -1) {
        case 2: if (both) return item(T, DIAG_NOTE, onlyUsb, "This PS4 cannot use Nintendo and Xbox at the same time. Nothing was changed.", ONLY_ONE);
                return item(T, DIAG_NOTE, onlyUsb, format("This PS4 does not have what %s controllers need for Bluetooth. Nothing was changed.", brand.c_str()),
                            "Turn it off with Square in Controllers > Connect by Bluetooth, and use a cable. Please create a report.");
        case 3: return item(T, DIAG_NOTE, onlyUsb, format("%s by Bluetooth is off, because the PS4 stopped after the last try.", brand.c_str()),
                            both ? ONLY_ONE : TRY_AGAIN);
        case 0: case 4: return item(T, DIAG_NOTE, onlyUsb, format("%s by Bluetooth could not be turned on.", brand.c_str()), "Restart the PS4. If it stays like this, create a report.");
        case 1: if (names.empty() && moreBluetooth == 4) return item(T, DIAG_OFF, "None", format("%s by Bluetooth is ready. A controller that was connected before needs only the Xbox button.", brand.c_str()),
                            "The first time: Controllers > Connect by Bluetooth.");
                if (names.empty()) return item(T, DIAG_OFF, "None", format("%s by Bluetooth is ready.", brand.c_str()),
                            both ? "The first time: Controllers > Connect by Bluetooth." : "Hold the pairing button of the controller, then choose it in the PS4: Settings > Devices > Bluetooth Devices.");
        default: break;
    }
    if (names.empty()) {
        return item(T, DIAG_OFF, "None", "No controller was found.", "Connect one by USB. If it does not appear, create a report: the log shows how it answers.");
    }
    return item(T, DIAG_OK, format("%d connected", (int)view.cards.size()), waiting ? format("%s. Press a button on each one to check it.", names.c_str()) : names + ".");
}

void DiagnosticsPage::build(const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health) {
    const bool running = health.state == HEALTH_RUNNING;
    const HidStatus& st = controllers.status;
    const uint32_t fw = firmware ? firmware : st.fw_bcd;
    view.items.clear();
    view.items.push_back(check_payload(health, checking));

    view.items.push_back(autorunOn ?
        item("Automatic start", DIAG_OK, "On", "OneFamily is in the AutoRun list of GoldHEN. The app cannot read the switch of GoldHEN itself: Settings > GoldHEN > PayLoader > Enable AutoRun.") :
        item("Automatic start", DIAG_BAD, "Off", "The line of OneFamily is switched off in /data/GoldHEN/payloads.ini.",
             "Write this line below [AutoRun]: /data/payloads/onefamily.bin = 1"));

    view.items.push_back(check_firmware(fw, st, running));
    view.items.push_back(check_dualsense(fw, st, cfg.ds_bt_mode, cfg.dualsense_edge != 0, running));
    view.items.push_back(check_controllers(controllers, cfg.more_bluetooth, running));

    static const char* const PLUGINS = "Game plugins";
    const bool audioOn = cfg.ds_game_audio && fw >= 0x0900;
    const int audioState = running ? st.audio_state : -1;
    if (ds4On && gamepadHelper) {
        view.items.push_back(item(PLUGINS, DIAG_NOTE, "gamepad_helper is on", "The changes for the DualShock 4 are on, and gamepad_helper changes the same buttons.",
                                  "Use only one: turn off Changes in Games for the DualShock 4, or take gamepad_helper out of plugins.ini."));
    } else if ((ds4On && !ds4Plugin) || (audioOn && !audioPlugin)) {
        view.items.push_back(item(PLUGINS, DIAG_BAD, "Not installed", ds4On && !ds4Plugin ?
                                  "The changes for the DualShock 4 are on, but the plugin is missing or not in /data/GoldHEN/plugins.ini." :
                                  "Game Audio is on, but the plugin is missing or not in /data/GoldHEN/plugins.ini.", "Turn the setting off and on again, then restart the game."));
    } else if (audioOn && audioState >= 2 && audioState <= 4) {
        view.items.push_back(audioState == 2 ?
            item(PLUGINS, DIAG_NOTE, "No Game Audio", "OneFamily does not recognise a part of the system on this firmware, so games have no sound on the controller. Nothing was changed.",
                 "Turn Game Audio off and create a report, so that this firmware can be added.") :
            audioState == 3 ?
            item(PLUGINS, DIAG_NOTE, "Game Audio is off", "The PS4 stopped shortly after the last use of Game Audio, so OneFamily does not use it now.",
                 "Create a report. If it happens again, turn Game Audio off.") :
            item(PLUGINS, DIAG_BAD, "Game Audio is off", "OneFamily cannot write its protection file, so it does not use Game Audio.", "Free some space on the PS4, then restart it."));
    } else if (ds4On || audioOn) {
        view.items.push_back(item(PLUGINS, DIAG_OK, ds4On && audioOn ? "DualShock 4, Game Audio" : ds4On ? "DualShock 4" : "Game Audio",
                                  sentences("Installed. Plugins must be on in the GoldHEN settings.",
                                  ds4On && !ds4Loaded ? "No game has loaded the DualShock 4 one yet: restart the game after you turn it on." : "")));
    } else {
        view.items.push_back(item(PLUGINS, DIAG_OFF, "Off", "Game Audio and the changes for the DualShock 4 are off. Controllers do not need them."));
    }

    static const char* const MESSAGES = "Messages";
    const bool current = health.state != HEALTH_NOT_STARTED && health.state != HEALTH_RESTART; // is the log of this start of the PS4?
    if (shownFrames < LOG_DELAY) {
        view.items.push_back(item(MESSAGES, DIAG_OFF, "Reading the log", ""));
    } else if (view.logPath.empty()) {
        view.items.push_back(item(MESSAGES, DIAG_OFF, "No log", "OneFamily has not written its log yet."));
    } else if (!current) {
        view.items.push_back(item(MESSAGES, DIAG_OFF, "From an earlier start", "OneFamily did not write a log this time. Triangle shows the last one."));
    } else if (problems.empty()) {
        view.items.push_back(item(MESSAGES, DIAG_OK, "No problems in the log", "Nothing went wrong since OneFamily started."));
    } else {
        int errors = 0;
        for (size_t i = 0; i < problems.size(); i++) errors += level_of(logText, problems[i]) == 'E';
        int warnings = (int)problems.size() - errors;
        std::string value = errors ? format(errors == 1 ? "%d error" : "%d errors", errors) : "";
        if (warnings) value += (errors ? ", " : "") + format(warnings == 1 ? "%d warning" : "%d warnings", warnings);
        DiagLine last = line_at(problems.back());
        long long up = running && !last.time.empty() ? HealthCheck::payload_uptime() : -1;
        view.items.push_back(item(MESSAGES, errors ? DIAG_BAD : DIAG_NOTE, value,
                                  last_message(up < 0 ? -1 : up - strtoll(last.time.c_str(), NULL, 10), explain(last.text)),
                                  "Press Triangle to read the log. If something does not work, create a report: the log is inside."));
    }
}

// =============================================================================
// Report
// =============================================================================
static void add_section(std::string& out, const std::string& title, const std::string& text) {
    out += "\n========== " + title + " ==========\n" + text;
    if (!text.empty() && text[text.size() - 1] != '\n') out += "\n";
}

// The start and the end of a long log
static std::string shorten(const std::string& text, size_t head, size_t tail) {
    if (text.size() <= head + tail) return text;
    size_t a = text.rfind('\n', head), b = text.find('\n', text.size() - tail);
    if (a == std::string::npos || b == std::string::npos) return text.substr(text.size() - tail);
    return text.substr(0, a + 1) + "[... " + number((long long)(b - a) / 1024) + " KB left out ...]" + text.substr(b);
}

bool DiagnosticsPage::write_report(const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health) {
    EnglishTexts english;               // the developers read it, whatever the language of the app
    const std::vector<DiagItem> shown = view.items;
    build(controllers, cfg, health);
    const std::vector<DiagItem> items = view.items;
    view.items = shown;
    static const char* const STATES[] = { "OK", "NOTE", "PROBLEM", "-" };
    std::string out = "OneFamily report\n"
                      "Attach this file to an issue on https://github.com/ChiricoG/OneFamily/issues\n"
                      "Please write there: what happens, the name of your controller, and your GoldHEN version (the app cannot read it).\n"
                      "The names of the PS4 users and the Bluetooth addresses are hidden.\n\n"
                      "Companion App: " ONEFAMILY_VERSION_STRING "\n";
    char line[160];
    time_t clock = (time_t)HealthCheck::clock();
    struct tm* utc = clock > 0 ? gmtime(&clock) : NULL;
    if (utc && strftime(line, sizeof(line), "Created: %Y-%m-%d %H:%M UTC\n", utc) > 0) out += line;
    snprintf(line, sizeof(line), "Health: state=%d, restart known=%d, answered version=%s\nFirmware: %s\nOneFamily runs since: %lld s\n", (int)health.state,
             health.restartKnown, health.runningVersion.empty() ? "none" : health.runningVersion.c_str(), firmware_name(firmware).c_str(), HealthCheck::payload_uptime());
    out += line;

    std::string text;
    for (size_t i = 0; i < items.size(); i++) {
        const DiagItem& it = items[i];
        text += std::string("[") + STATES[it.state] + "] " + it.title + ": " + it.value + "\n    " + it.found + "\n";
    }
    add_section(out, "Checks", text);

    static const char* const SETTINGS[] = { "onefamily.status", "onefamily.ini", "dualshock4.ini", "kbm.ini", "controllers/default.ini" };
    std::vector<std::string> names(SETTINGS, SETTINGS + sizeof(SETTINGS) / sizeof(SETTINGS[0]));
    for (size_t i = 0; i < controllers.status.pads.size(); i++) {
        snprintf(line, sizeof(line), "controllers/%04X_%04X.ini", controllers.status.pads[i].vid, controllers.status.pads[i].pid);
        bool known = false;
        for (size_t n = 0; n < names.size(); n++) known |= names[n] == line;
        if (!known) names.push_back(line);
    }
    for (size_t i = 0; i < names.size(); i++) {
        if (read_data(names[i].c_str(), text, 32768)) add_section(out, names[i], hide_private(text));
    }

    static const char* const GOLDHEN[] = { "payloads.ini", "plugins.ini" };
    for (int i = 0; i < 2; i++) {
        if (!read_all((std::string("/data/GoldHEN/") + GOLDHEN[i]).c_str(), text, 32768) &&
            !read_all((std::string("/user/data/GoldHEN/") + GOLDHEN[i]).c_str(), text, 32768)) continue;
        // Which games have own plugins does not matter here
        for (size_t at = 0; (at = text.find("[CUSA", at)) != std::string::npos; at++) text.replace(at + 5, text.find_first_of("]\n", at) - at - 5, "...");
        add_section(out, std::string("GoldHEN ") + GOLDHEN[i], text);
    }

    static const char* const MARKERS[] = {
        "bluetooth.pending", "bluetooth.retry", "bluetooth.blocked", "pairing.pending", "pairing.retry", "pairing.blocked",
        "reconnect.pending", "reconnect.retry", "reconnect.blocked", "extended.pending", "extended.blocked", "extended.off", "extended.stopped",
        "bt_edge.pending", "bt_edge.retry", "bt_edge.blocked", "bt_nintendo.pending", "bt_nintendo.retry", "bt_nintendo.blocked",
        "bt_xbox.pending", "bt_xbox.retry", "bt_xbox.blocked", "bt_xbox_le.pending", "bt_xbox_le.retry", "bt_xbox_le.blocked",
        "bt_both.pending", "bt_both.retry", "bt_both.blocked", "ble_search.pending", "usbpair.pending", "usbpair.retry", "usbpair.blocked", "audio.pending", "audio.retry", "audio.blocked"
    };
    std::string markers;
    for (size_t i = 0; i < sizeof(MARKERS) / sizeof(MARKERS[0]); i++) if (read_data(MARKERS[i], text, 1)) markers += std::string(MARKERS[i]) + "\n";
    if (!markers.empty()) add_section(out, "Crash guards", markers);

    static const struct { const char* name; size_t head, tail; } LOGS[] = {
        { "ds4_plugin.log", 16384, 16384 }, { "audio_plugin.log", 16384, 16384 }, { "updater.log", 0, 16384 },
        { "onefamily.log", 131072, 393216 }, { "onefamily.prev.log", 65536, 131072 }
    };
    for (size_t i = 0; i < sizeof(LOGS) / sizeof(LOGS[0]); i++) {
        if (read_data(LOGS[i].name, text, LOG_LIMIT)) add_section(out, LOGS[i].name, hide_private(shorten(text, LOGS[i].head, LOGS[i].tail)));
        else if (i == 3) add_section(out, LOGS[i].name, "There is no log.\n");
    }

    for (int i = 0; i < 2; i++) {
        std::string path = std::string(DIRS[i]) + "report.txt";
        if (!replace_file(path.c_str(), out.data(), out.size())) continue;
        view.reportPath = path;
        view.reportKb = (int)((out.size() + 1023) / 1024);
        return true;
    }
    return false;
}

// =============================================================================
// Page
// =============================================================================
std::string DiagnosticsPage::create_report(const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health) {
    read_files();
    read_log();
    build(controllers, cfg, health);
    const bool ok = write_report(controllers, cfg, health);
    const std::string text = ok ? format("Report ready: %s", view.reportPath.c_str()) : std::string("The report could not be saved in /data/onefamily");
    shownFrames = 1;
    stop();
    return text;
}

bool DiagnosticsPage::step(HealthReport& health) {
    if (!checking || !check.step()) return false;
    checking = false;
    health = check.report;
    shownFrames = 0; // read the files again
    return true;
}

void DiagnosticsPage::stop() {
    if (shownFrames == 0) return;
    int row = view.row;
    view = DiagnosticsView();
    view.row = row;
    shownFrames = 0;
    std::string().swap(logText);
    std::vector<uint32_t>().swap(allLines);
    std::vector<uint32_t>().swap(problems);
}

std::string DiagnosticsPage::update(uint32_t pressed, uint32_t held, const ControllersView& controllers, const AppConfig& cfg, const HealthReport& health) {
    if (view.log) {
        update_log(pressed, held);
        return "";
    }
    if (shownFrames == 0) read_files();
    if (++shownFrames == LOG_DELAY) read_log();
    // The controllers can change while the page is open
    if (view.items.empty() || shownFrames <= LOG_DELAY || shownFrames % 20 == 0) build(controllers, cfg, health);

    const int count = (int)view.items.size();
    if (pressed & ORBIS_PAD_BUTTON_UP) view.row = (view.row + count - 1) % count;
    if (pressed & ORBIS_PAD_BUTTON_DOWN) view.row = (view.row + 1) % count;

    if ((pressed & ORBIS_PAD_BUTTON_SQUARE) && !checking) {
        check.start();
        checking = true;
        shownFrames = 0;
        view.reportKb = 0;
        build(controllers, cfg, health);
    } else if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
        read_log();
        view.log = true;
        view.problemsOnly = false;
        logShift = heldFrames = 0;
        show_lines((int)allLines.size());
    } else if ((pressed & ORBIS_PAD_BUTTON_CROSS) && !checking) {
        read_files();
        read_log();
        if (shownFrames < LOG_DELAY) shownFrames = LOG_DELAY;
        build(controllers, cfg, health);
        if (!write_report(controllers, cfg, health)) return "The report could not be saved in /data/onefamily";
    }
    return "";
}
