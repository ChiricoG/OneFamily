#include "config_manager.h"
#include "file_util.h"
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>

const std::vector<std::string> ConfigManager::DEADZONE_OPTIONS = {
    "0%", "5%", "8%", "10%", "12%", "15%", "20%", "25%"
};

const std::vector<int> ConfigManager::DEADZONE_VALUES = {
    0, 6, 10, 13, 15, 19, 25, 32
};

const std::vector<std::string> ConfigManager::SWAP_OPTIONS = {
    "Disabled", "Enabled"
};

const std::vector<std::string> ConfigManager::RUMBLE_OPTIONS = {
    "Enabled", "Disabled"
};

const std::vector<std::string> ConfigManager::TRIGGER_OPTIONS = {
    "15 (6%)", "30 (12%)", "45 (18%)", "60 (24%)", "80 (31%)"
};

const std::vector<int> ConfigManager::TRIGGER_VALUES = {
    15, 30, 45, 60, 80
};

const std::vector<std::string> ConfigManager::SWITCH_OPTIONS = {
    "Positional", "By Letter"
};

const std::vector<std::string> ConfigManager::MORE_BT_OPTIONS = {
    "Off", "Nintendo", "Nintendo, Simple", "Xbox One", "Xbox Series", "Nintendo and Xbox"
};

const std::vector<std::string> ConfigManager::EDGE_OPTIONS = {
    "Off", "On"
};

const std::vector<std::string> ConfigManager::NOTIFICATIONS_OPTIONS = {
    "Enabled", "Disabled"
};

const std::vector<std::string> ConfigManager::BACK_BUTTON_OPTIONS = {
    "Share", "Touchpad Click"
};

const std::vector<std::string> ConfigManager::COMBO_MODIFIER_OPTIONS = {
    "Share (Deferred)", "L3 Click", "Disabled"
};

const std::vector<std::string> ConfigManager::DS_BT_MODE_OPTIONS = {
    "Safe Mode (10-Byte)", "Extended (78-Byte)"
};

const std::vector<std::string> ConfigManager::DS_LIGHTBAR_OPTIONS = {
    "Game Sync", "Static Color", "Battery Status", "Off"
};

const std::vector<std::string> ConfigManager::DS_COLOR_OPTIONS = {
    "PlayStation Blue", "Red", "Green", "Purple", "Cyan", "White"
};

const std::vector<std::string> ConfigManager::DS_BRIGHTNESS_OPTIONS = {
    "High", "Medium", "Low"
};

const std::vector<std::string> ConfigManager::DS_TRIGGER_OPTIONS = {
    "Standard / Off", "Hair Trigger (Click)", "Continuous Resistance", "Vibration / Bow", "End-Stop Resistance"
};

const std::vector<std::string> ConfigManager::DS_TRIGGER_TARGET_OPTIONS = {
    "Both (L2 + R2)", "R2 Only", "L2 Only"
};

const std::vector<std::string> ConfigManager::DS_PLAYER_LEDS_OPTIONS = {
    "Player Slot", "All On", "Off"
};

const std::vector<std::string> ConfigManager::DS_GAME_AUDIO_OPTIONS = { "Off", "On" };

const std::vector<std::string> ConfigManager::DS_MUTE_OPTIONS = {
    "Default", "Touchpad Click"
};

ConfigManager::ConfigManager() {
    config.set_defaults();
}

bool ConfigManager::file_exists(const char* path) {
    int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd >= 0) {
        sceKernelClose(fd);
        return true;
    }
    return false;
}

static std::string trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, (last - first + 1));
}

// Index of the option closest to a value from the INI file; raw keeps the value if it is not an option
static int nearest_option(const std::vector<int>& values, int value, int& raw) {
    int best = 0;
    for (size_t i = 1; i < values.size(); i++) {
        if (abs(values[i] - value) < abs(values[best] - value)) best = (int)i;
    }
    raw = (values[best] == value) ? -1 : value;
    return best;
}

// The value typed by hand stays valid until another option is chosen
static int option_value(const std::vector<int>& values, int index, int raw) {
    int unused;
    if (raw >= 0 && nearest_option(values, raw, unused) == index) return raw;
    return values[index];
}

bool ConfigManager::load() {
    const char* path_to_load = INI_FILE_PATH;
    if (!file_exists(INI_FILE_PATH)) {
        if (file_exists(INI_FILE_PATH_USER)) {
            path_to_load = INI_FILE_PATH_USER;
        } else if (file_exists(LEGACY_INI_FILE_PATH)) {
            path_to_load = LEGACY_INI_FILE_PATH;
        } else if (file_exists(LEGACY_INI_FILE_PATH_USER)) {
            path_to_load = LEGACY_INI_FILE_PATH_USER;
        } else if (file_exists(OLD_LEGACY_INI_FILE_PATH)) {
            path_to_load = OLD_LEGACY_INI_FILE_PATH;
        } else if (file_exists(OLD_LEGACY_INI_PATH_USER)) {
            path_to_load = OLD_LEGACY_INI_PATH_USER;
        } else {
            // First run: file does not exist yet! Create it with defaults.
            config.set_defaults();
            save();
            return true;
        }
    }

    // File exists: load and parse current values
    config.set_defaults();

    int fd = sceKernelOpen(path_to_load, O_RDONLY, 0);
    if (fd < 0) {
        return false;
    }

    char buf[4096];
    memset(buf, 0, sizeof(buf));
    ssize_t bytes_read = (ssize_t)sceKernelRead(fd, buf, sizeof(buf) - 1);
    sceKernelClose(fd);

    if (bytes_read <= 0) {
        return false;
    }
    buf[bytes_read] = '\0';

    char* line = strtok(buf, "\r\n");
    while (line != NULL) {
        std::string s = trim(line);
        if (!s.empty() && s[0] != '#' && s[0] != ';' && s[0] != '[') {
            size_t eq = s.find('=');
            if (eq != std::string::npos) {
                std::string key = trim(s.substr(0, eq));
                std::string val = trim(s.substr(eq + 1));

                size_t cpos = val.find('#');
                if (cpos == std::string::npos) cpos = val.find(';');
                if (cpos != std::string::npos) val = trim(val.substr(0, cpos));

                if (strcasecmp(key.c_str(), "stick_deadzone") == 0 || strcasecmp(key.c_str(), "deadzone") == 0) {
                    int dz = atoi(val.c_str());
                    if (dz < 0) dz = 0;
                    if (dz > 127) dz = 127;
                    config.deadzone_index = nearest_option(DEADZONE_VALUES, dz, config.deadzone_raw);
                } else if (strcasecmp(key.c_str(), "swap_triggers_bumpers") == 0) {
                    int v = atoi(val.c_str());
                    config.swap_index = (v != 0) ? 1 : 0;
                } else if (strcasecmp(key.c_str(), "enable_rumble") == 0 || strcasecmp(key.c_str(), "rumble") == 0) {
                    int v = atoi(val.c_str());
                    config.rumble_index = (v != 0) ? 0 : 1; // 0=Enabled, 1=Disabled
                } else if (strcasecmp(key.c_str(), "trigger_threshold") == 0) {
                    int th = atoi(val.c_str());
                    if (th < 1) th = 1;
                    if (th > 255) th = 255;
                    config.trigger_index = nearest_option(TRIGGER_VALUES, th, config.trigger_raw);
                } else if (strcasecmp(key.c_str(), "switch_positional_layout") == 0) {
                    int v = atoi(val.c_str());
                    config.switch_index = (v != 0) ? 0 : 1; // 0=Positional (1), 1=By Letter (0)
                } else if (strcasecmp(key.c_str(), "more_bluetooth") == 0) {
                    int v = atoi(val.c_str());
                    config.more_bluetooth = v >= 0 && v < (int)MORE_BT_OPTIONS.size() ? v : 0;
                } else if (strcasecmp(key.c_str(), "dualsense_edge") == 0) {
                    config.dualsense_edge = atoi(val.c_str()) != 0 ? 1 : 0;
                } else if (strcasecmp(key.c_str(), "dualsense_usb_pair") == 0) {
                    config.ds_usb_pair = atoi(val.c_str()) != 0 ? 1 : 0;
                } else if (strcasecmp(key.c_str(), "enable_notifications") == 0 || strcasecmp(key.c_str(), "notifications") == 0) {
                    int v = atoi(val.c_str());
                    config.notifications_index = (v != 0) ? 0 : 1; // 0=Enabled (1), 1=Disabled (0)
                } else if (strcasecmp(key.c_str(), "back_button_action") == 0 ||
                           strcasecmp(key.c_str(), "view_action") == 0 ||
                           strcasecmp(key.c_str(), "back_action") == 0) {
                    if (strcasecmp(val.c_str(), "touchpad") == 0 ||
                        strcasecmp(val.c_str(), "touchpad_click") == 0 ||
                        atoi(val.c_str()) == 1) {
                        config.back_button_index = 1;
                    } else {
                        config.back_button_index = 0;
                    }
                } else if (strcasecmp(key.c_str(), "touchpad_combo_modifier") == 0 ||
                           strcasecmp(key.c_str(), "combo_modifier") == 0) {
                    if (strcasecmp(val.c_str(), "l3") == 0 || atoi(val.c_str()) == 1) {
                        config.combo_modifier_index = 1;
                    } else if (strcasecmp(val.c_str(), "disabled") == 0 ||
                               strcasecmp(val.c_str(), "off") == 0 ||
                               strcasecmp(val.c_str(), "none") == 0 ||
                               atoi(val.c_str()) == 2) {
                        config.combo_modifier_index = 2;
                    } else {
                        config.combo_modifier_index = 0;
                    }
                } else if (strcasecmp(key.c_str(), "language") == 0) {
                    for (size_t i = 0; i < I18n::LANGUAGES.size(); i++) {
                        if (strcasecmp(val.c_str(), I18n::LANGUAGES[i].code) == 0) config.language = (int)i;
                    }
                } else if (strcasecmp(key.c_str(), "disable_speaker") == 0) {
                    config.disable_speaker = (atoi(val.c_str()) != 0) ? 1 : 0;
                } else if (strcasecmp(key.c_str(), "multi_usb") == 0) {
                    config.multi_usb = (atoi(val.c_str()) != 0) ? 1 : 0;
                } else if (strcasecmp(key.c_str(), "dualsense_bt_mode") == 0 || strcasecmp(key.c_str(), "bt_mode") == 0) {
                    int v = atoi(val.c_str());
                    if (v == 2) v = 1; // "Extended (Experim.)" of older versions
                    if (v >= 0 && v < (int)DS_BT_MODE_OPTIONS.size()) config.ds_bt_mode = v;
                } else if (strcasecmp(key.c_str(), "dualsense_lightbar_mode") == 0 || strcasecmp(key.c_str(), "lightbar_mode") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_LIGHTBAR_OPTIONS.size()) config.ds_lightbar_mode = v;
                } else if (strcasecmp(key.c_str(), "dualsense_lightbar_color") == 0 || strcasecmp(key.c_str(), "lightbar_color") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_COLOR_OPTIONS.size()) config.ds_lightbar_color = v;
                } else if (strcasecmp(key.c_str(), "dualsense_brightness") == 0 || strcasecmp(key.c_str(), "brightness") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_BRIGHTNESS_OPTIONS.size()) config.ds_brightness = v;
                } else if (strcasecmp(key.c_str(), "dualsense_vibration") == 0) {
                    int v = atoi(val.c_str());
                    config.ds_vibration = v < 0 ? 0 : v > 100 ? 100 : v;
                } else if (strcasecmp(key.c_str(), "dualsense_trigger_mode") == 0 || strcasecmp(key.c_str(), "trigger_mode") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_TRIGGER_OPTIONS.size()) config.ds_trigger_mode = v;
                } else if (strcasecmp(key.c_str(), "dualsense_trigger_target") == 0 || strcasecmp(key.c_str(), "trigger_target") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_TRIGGER_TARGET_OPTIONS.size()) config.ds_trigger_target = v;
                } else if (strcasecmp(key.c_str(), "dualsense_player_leds") == 0 || strcasecmp(key.c_str(), "player_leds") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_PLAYER_LEDS_OPTIONS.size()) config.ds_player_leds = v;
                } else if (strcasecmp(key.c_str(), "dualsense_mute_action") == 0 || strcasecmp(key.c_str(), "mute_action") == 0) {
                    int v = atoi(val.c_str());
                    if (v >= 0 && v < (int)DS_MUTE_OPTIONS.size()) config.ds_mute_action = v;
                } else if (strcasecmp(key.c_str(), "dualsense_speaker_volume") == 0 || strcasecmp(key.c_str(), "speaker_volume") == 0) {
                    int v = atoi(val.c_str());
                    if (v < 0) v = 0;
                    if (v > 100) v = 100;
                    config.ds_speaker_volume = v;
                } else if (strcasecmp(key.c_str(), "dualsense_game_audio") == 0) {
                    config.ds_game_audio = (atoi(val.c_str()) != 0) ? 1 : 0;
                } else if (!key.empty() && config.extra.size() + s.size() < 1024) {
                    config.extra += s + "\n";
                }
            }
        }
        line = strtok(NULL, "\r\n");
    }

    // Files from the old GoldHEN folder: their unknown keys are obsolete options, not user choices
    if (strstr(path_to_load, "/GoldHEN/")) config.extra.clear();
    return true;
}

bool ConfigManager::save() {
    mkdir("/data", 0777);
    mkdir("/data/onefamily", 0777);
    mkdir("/user", 0777);
    mkdir("/user/data", 0777);
    mkdir("/user/data/onefamily", 0777);

    char out[4096];
    int deadzone_val = option_value(DEADZONE_VALUES, config.deadzone_index, config.deadzone_raw);
    int trigger_val = option_value(TRIGGER_VALUES, config.trigger_index, config.trigger_raw);
    int swap_val = (config.swap_index != 0) ? 1 : 0;
    int rumble_val = (config.rumble_index == 0) ? 1 : 0;
    int switch_val = (config.switch_index == 0) ? 1 : 0;
    int notify_val = (config.notifications_index == 0) ? 1 : 0;
    const char* back_val = (config.back_button_index == 1) ? "touchpad" : "share";

    int len = snprintf(out, sizeof(out),
        "# OneFamily Daemon - Configuration File\n"
        "# Generated by OneFamily Companion for PS4\n"
        "# Location on PS4: /data/onefamily/onefamily.ini\n"
        "\n"
        "[Deadzone]\n"
        "stick_deadzone = %d\n"
        "trigger_threshold = %d\n"
        "\n"
        "[General]\n"
        "enable_rumble = %d\n"
        "enable_notifications = %d\n"
        "back_button_action = %s\n"
        "disable_speaker = %d\n"
        "multi_usb = %d\n"
        "more_bluetooth = %d\n"
        "dualsense_edge = %d\n"
        "dualsense_usb_pair = %d\n"
        "\n"
        "[Remap]\n"
        "swap_triggers_bumpers = %d\n"
        "switch_positional_layout = %d\n"
        "touchpad_combo_modifier = %d\n"
        "\n"
        "[App]\n"
        "language = %s\n"
        "\n"
        "[DualSense]\n"
        "dualsense_bt_mode = %d\n"
        "dualsense_lightbar_mode = %d\n"
        "dualsense_lightbar_color = %d\n"
        "dualsense_brightness = %d\n"
        "dualsense_vibration = %d\n"
        "dualsense_trigger_mode = %d\n"
        "dualsense_trigger_target = %d\n"
        "dualsense_player_leds = %d\n"
        "dualsense_mute_action = %d\n"
        "dualsense_speaker_volume = %d\n"
        "dualsense_game_audio = %d\n"
        "%s%s",
        deadzone_val,
        trigger_val,
        rumble_val,
        notify_val,
        back_val,
        config.disable_speaker ? 1 : 0,
        config.multi_usb ? 1 : 0,
        config.more_bluetooth,
        config.dualsense_edge ? 1 : 0,
        config.ds_usb_pair ? 1 : 0,
        swap_val,
        switch_val,
        config.combo_modifier_index,
        I18n::LANGUAGES[config.language].code,
        config.ds_bt_mode,
        config.ds_lightbar_mode,
        config.ds_lightbar_color,
        config.ds_brightness,
        config.ds_vibration,
        config.ds_trigger_mode,
        config.ds_trigger_target,
        config.ds_player_leds,
        config.ds_mute_action,
        config.ds_speaker_volume,
        config.ds_game_audio ? 1 : 0,
        config.extra.empty() ? "" : "\n[Advanced]\n",
        config.extra.c_str()
    );
    if (len <= 0 || len >= (int)sizeof(out)) return false;

    bool w1 = replace_file(INI_FILE_PATH, out, (size_t)len);
    bool w2 = replace_file(INI_FILE_PATH_USER, out, (size_t)len);
    return (w1 || w2);
}
