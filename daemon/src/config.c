/*
 * OneFamily Daemon for PS4 (GoldHEN)
 * INI Configuration Loader
 */

#include "config.h"
#include "ini_parser.h"
#include "log.h"
#include "daemon_syscalls.h"
#include "bt_driver.h"
#include <fcntl.h>
#include <string.h>

DaemonConfig g_daemon_config;
PluginConfig g_config;

void daemon_config_init_defaults(DaemonConfig *cfg) {
    if (!cfg) return;

    // [General]
    cfg->mode = CONFIG_MODE_AUTO;
    cfg->guide_action = CONFIG_GUIDE_NONE; // Default: Focus on native PS Button
    cfg->back_button_action = CONFIG_BACK_SHARE; // Default: Back/View -> Share
    cfg->enable_notifications = 1;
    cfg->enable_mode_combo = 1;
    cfg->enable_rumble = 1;
    cfg->enable_homebrew = 1;
    cfg->disable_speaker = 0;
    cfg->multi_usb = 1;

    // [Deadzone]
    cfg->stick_deadzone = 15;        // ~12% deadzone
    cfg->trigger_threshold = 30;      // 30 / 255

    // [Remap]
    cfg->swap_triggers_bumpers = 0;
    cfg->switch_positional = 1;
    cfg->touchpad_combo_modifier = CONFIG_COMBO_MOD_SHARE;

    // [DualSense]
    cfg->dualsense_bt_mode = 1; // 0 = Safe Mode (Report 0x01, 10 bytes), 1 = Extended Mode (Report 0x31, 78 bytes)
    cfg->dualsense_lightbar_mode = 0;
    cfg->dualsense_lightbar_color = 0;
    cfg->dualsense_brightness = 0;
    cfg->dualsense_vibration = 100;
    cfg->dualsense_trigger_mode = 0;
    cfg->dualsense_trigger_target = 0;
    cfg->dualsense_player_leds = 0;
    cfg->dualsense_mute_action = 0;
    cfg->dualsense_speaker_volume = 80;
    cfg->dualsense_game_audio = 0;
    cfg->dualsense_pairing_fix = 1;
    cfg->dualsense_reconnect_fix = 1;
    cfg->dualsense_search = 1;
    cfg->more_bluetooth = 0;
    cfg->dualsense_edge = 0;
    cfg->dualsense_usb_pair = 1;
}

void config_init_defaults(PluginConfig *cfg) {
    daemon_config_init_defaults(cfg);
}

static char* trim_whitespace(char *str) {
    if (!str) return NULL;
    while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n') {
        str++;
    }
    if (*str == 0) return str;

    char *end = str + strlen(str) - 1;
    while (end > str && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) {
        *end = '\0';
        end--;
    }
    return str;
}

static int parse_int(const char *str, int default_val) {
    if (!str || *str == '\0') return default_val;
    int sign = 1;
    if (*str == '-') {
        sign = -1;
        str++;
    } else if (*str == '+') {
        str++;
    }
    int val = 0;
    int has_digits = 0;
    while (*str >= '0' && *str <= '9') {
        has_digits = 1;
        if (val < 1000000) val = val * 10 + (*str - '0'); // no setting is that large
        str++;
    }
    return has_digits ? (val * sign) : default_val;
}

static int str_case_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (*a + ('a' - 'A')) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (*b + ('a' - 'A')) : *b;
        if (ca != cb) return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

void daemon_config_load(DaemonConfig *cfg) {
    if (!cfg) return;

    static bool s_loaded = false;

    int fd = daemon_sys_open(ONEFAMILY_CONFIG_PATH, O_RDONLY, 0);
    if (fd < 0) {
        fd = daemon_sys_open(ONEFAMILY_CONFIG_PATH_USER, O_RDONLY, 0);
    }
    if (fd < 0) {
        fd = daemon_sys_open(ONEFAMILY_LEGACY_CONFIG_PATH, O_RDONLY, 0);
    }
    if (fd < 0) {
        fd = daemon_sys_open(ONEFAMILY_LEGACY_CONFIG_PATH_USER, O_RDONLY, 0);
    }
    if (fd < 0) {
        fd = daemon_sys_open(XBOX_CONFIG_PATH, O_RDONLY, 0);
    }
    if (fd < 0) {
        fd = daemon_sys_open(XBOX_CONFIG_PATH_USER, O_RDONLY, 0);
    }
    if (fd < 0) {
        // No INI file: defaults, also in the global copy
        daemon_config_init_defaults(cfg);
        g_config = *cfg;
        return;
    }

    static char buf[ONEFAMILY_CONFIG_BUFFER_SIZE];
    memset(buf, 0, sizeof(buf));
    int bytes_read = daemon_sys_read(fd, buf, sizeof(buf) - 1);
    daemon_sys_close(fd);

    if (bytes_read <= 0) {
        // The Companion App may be rewriting the file right now: keep what is in use
        if (!s_loaded) {
            daemon_config_init_defaults(cfg);
            g_config = *cfg;
        }
        return;
    }
    s_loaded = true;
    daemon_config_init_defaults(cfg);

    char *line = buf;
    char *next_line = NULL;

    while (line && *line) {
        next_line = strchr(line, '\n');
        if (next_line) {
            *next_line = '\0';
            next_line++;
        }

        char *trimmed = trim_whitespace(line);
        if (*trimmed == '#' || *trimmed == ';' || *trimmed == '[' || *trimmed == '\0') {
            line = next_line;
            continue;
        }

        char *eq = strchr(trimmed, '=');
        if (eq) {
            *eq = '\0';
            char *key = trim_whitespace(trimmed);
            for (char *c = eq + 1; *c; c++) {
                if (*c == '#' || *c == ';') { // comment after the value
                    *c = '\0';
                    break;
                }
            }
            char *val = trim_whitespace(eq + 1);

            if (str_case_eq(key, "mode") || str_case_eq(key, "player_slot") || str_case_eq(key, "slot")) {
                if (str_case_eq(val, "merge") || str_case_eq(val, "1") || str_case_eq(val, "p1") || str_case_eq(val, "player1")) {
                    cfg->mode = CONFIG_MODE_MERGE;
                } else if (str_case_eq(val, "secondary") || str_case_eq(val, "2") || str_case_eq(val, "p2") || str_case_eq(val, "player2")) {
                    cfg->mode = CONFIG_MODE_SECONDARY;
                } else {
                    cfg->mode = CONFIG_MODE_AUTO;
                }
            } else if (str_case_eq(key, "guide_action")) {
                if (str_case_eq(val, "share")) {
                    cfg->guide_action = CONFIG_GUIDE_SHARE;
                } else if (str_case_eq(val, "touchpad")) {
                    cfg->guide_action = CONFIG_GUIDE_TOUCHPAD;
                } else {
                    // "none", "disabled", "ps", or default -> Focus on native PS Button
                    cfg->guide_action = CONFIG_GUIDE_NONE;
                }
            } else if (str_case_eq(key, "back_button_action") || str_case_eq(key, "view_action") || str_case_eq(key, "back_action")) {
                if (str_case_eq(val, "touchpad") || str_case_eq(val, "touchpad_click") || str_case_eq(val, "1")) {
                    cfg->back_button_action = CONFIG_BACK_TOUCHPAD;
                } else {
                    cfg->back_button_action = CONFIG_BACK_SHARE;
                }
            } else if (str_case_eq(key, "enable_notifications") || str_case_eq(key, "notifications")) {
                cfg->enable_notifications = parse_int(val, 1);
            } else if (str_case_eq(key, "enable_mode_combo")) {
                cfg->enable_mode_combo = parse_int(val, 1);
            } else if (str_case_eq(key, "enable_rumble")) {
                cfg->enable_rumble = parse_int(val, 1);
            } else if (str_case_eq(key, "enable_homebrew")) {
                cfg->enable_homebrew = parse_int(val, 1);
            } else if (str_case_eq(key, "disable_speaker")) {
                cfg->disable_speaker = parse_int(val, 0) ? 1 : 0;
            } else if (str_case_eq(key, "multi_usb")) {
                cfg->multi_usb = parse_int(val, 1) ? 1 : 0;
            } else if (str_case_eq(key, "stick_deadzone")) {
                int dz = parse_int(val, 15);
                if (dz < 0) dz = 0;
                if (dz > 127) dz = 127;
                cfg->stick_deadzone = (uint8_t)dz;
            } else if (str_case_eq(key, "trigger_threshold")) {
                int tt = parse_int(val, 30);
                if (tt < 1) tt = 1; // 0 would keep L2/R2 pressed all the time
                if (tt > 255) tt = 255;
                cfg->trigger_threshold = (uint8_t)tt;
            } else if (str_case_eq(key, "swap_triggers_bumpers")) {
                cfg->swap_triggers_bumpers = parse_int(val, 0);
            } else if (str_case_eq(key, "switch_positional_layout")) {
                cfg->switch_positional = parse_int(val, 1);
            } else if (str_case_eq(key, "touchpad_combo_modifier") || str_case_eq(key, "combo_modifier")) {
                if (str_case_eq(val, "l3") || str_case_eq(val, "1")) {
                    cfg->touchpad_combo_modifier = CONFIG_COMBO_MOD_L3;
                } else if (str_case_eq(val, "disabled") || str_case_eq(val, "off") || str_case_eq(val, "none") || str_case_eq(val, "2")) {
                    cfg->touchpad_combo_modifier = CONFIG_COMBO_MOD_DISABLED;
                } else {
                    cfg->touchpad_combo_modifier = CONFIG_COMBO_MOD_SHARE;
                }
            } else if (str_case_eq(key, "dualsense_bt_mode") || str_case_eq(key, "bt_mode")) {
                int bm = parse_int(val, 0);
                cfg->dualsense_bt_mode = bm == 1 || bm == 2 ? 1 : 0; // 2 = "Extended (Experim.)" of older versions
            } else if (str_case_eq(key, "dualsense_lightbar_mode") || str_case_eq(key, "lightbar_mode")) {
                cfg->dualsense_lightbar_mode = parse_int(val, 0);
            } else if (str_case_eq(key, "dualsense_lightbar_color") || str_case_eq(key, "lightbar_color")) {
                cfg->dualsense_lightbar_color = parse_int(val, 0);
            } else if (str_case_eq(key, "dualsense_brightness") || str_case_eq(key, "brightness")) {
                cfg->dualsense_brightness = parse_int(val, 0);
            } else if (str_case_eq(key, "dualsense_vibration")) {
                int vib = parse_int(val, 100);
                cfg->dualsense_vibration = vib < 0 ? 0 : vib > 100 ? 100 : vib;
            } else if (str_case_eq(key, "dualsense_trigger_mode") || str_case_eq(key, "trigger_mode")) {
                int tm = parse_int(val, 0);
                if (tm < 0) tm = 0;
                if (tm > 4) tm = 4;
                cfg->dualsense_trigger_mode = tm;
            } else if (str_case_eq(key, "dualsense_trigger_target") || str_case_eq(key, "trigger_target")) {
                int tt = parse_int(val, 0);
                if (tt < 0) tt = 0;
                if (tt > 2) tt = 2;
                cfg->dualsense_trigger_target = tt;
            } else if (str_case_eq(key, "dualsense_player_leds") || str_case_eq(key, "player_leds")) {
                cfg->dualsense_player_leds = parse_int(val, 0);
            } else if (str_case_eq(key, "dualsense_mute_action") || str_case_eq(key, "mute_action")) {
                cfg->dualsense_mute_action = parse_int(val, 0);
            } else if (str_case_eq(key, "dualsense_speaker_volume") || str_case_eq(key, "speaker_volume")) {
                int vol = parse_int(val, 80);
                if (vol < 0) vol = 0;
                if (vol > 100) vol = 100;
                cfg->dualsense_speaker_volume = vol;
            } else if (str_case_eq(key, "dualsense_game_audio")) {
                cfg->dualsense_game_audio = parse_int(val, 0) ? 1 : 0;
            } else if (str_case_eq(key, "dualsense_pairing_fix")) {
                cfg->dualsense_pairing_fix = parse_int(val, 1) ? 1 : 0;
            } else if (str_case_eq(key, "dualsense_reconnect_fix")) {
                cfg->dualsense_reconnect_fix = parse_int(val, 1) ? 1 : 0;
            } else if (str_case_eq(key, "dualsense_search")) {
                cfg->dualsense_search = parse_int(val, 1) ? 1 : 0;
            } else if (str_case_eq(key, "dualsense_edge")) {
                cfg->dualsense_edge = parse_int(val, 0) ? 1 : 0;
            } else if (str_case_eq(key, "more_bluetooth")) {
                int more = parse_int(val, 0);
                cfg->more_bluetooth = (more >= 1 && more <= 5) ? more : 0;
            } else if (str_case_eq(key, "dualsense_usb_pair")) {
                cfg->dualsense_usb_pair = parse_int(val, 1) ? 1 : 0;
            }
        }

        line = next_line;
    }

    // Sync global g_config
    g_config = *cfg;
}

bool daemon_config_check_reload(DaemonConfig *cfg) {
    if (!cfg) return false;
    DaemonConfig old = *cfg;
    daemon_config_load(cfg);

    bool ds_changed = (
        old.dualsense_bt_mode != cfg->dualsense_bt_mode ||
        old.dualsense_lightbar_mode != cfg->dualsense_lightbar_mode ||
        old.dualsense_lightbar_color != cfg->dualsense_lightbar_color ||
        old.dualsense_brightness != cfg->dualsense_brightness ||
        old.dualsense_vibration != cfg->dualsense_vibration ||
        old.dualsense_trigger_mode != cfg->dualsense_trigger_mode ||
        old.dualsense_trigger_target != cfg->dualsense_trigger_target ||
        old.dualsense_player_leds != cfg->dualsense_player_leds ||
        old.dualsense_speaker_volume != cfg->dualsense_speaker_volume
    );

    if (ds_changed) {
        daemon_log(LOG_LEVEL_INFO, "DualSense configuration changed: applying settings on the fly!");
        bt_driver_refresh_settings();
    }

    return true;
}
