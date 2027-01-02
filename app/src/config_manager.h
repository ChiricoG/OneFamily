#pragma once

#include <stdint.h>
#include <string>
#include <vector>

#define INI_FILE_PATH              "/data/onefamily/onefamily.ini"
#define INI_FILE_PATH_USER         "/user/data/onefamily/onefamily.ini"
#define LEGACY_INI_FILE_PATH       "/data/GoldHEN/onefamily.ini"
#define LEGACY_INI_FILE_PATH_USER  "/user/data/GoldHEN/onefamily.ini"
#define OLD_LEGACY_INI_FILE_PATH   "/data/GoldHEN/xbox_controller.ini"
#define OLD_LEGACY_INI_PATH_USER   "/user/data/GoldHEN/xbox_controller.ini"

struct AppConfig {
    int deadzone_index;     // 0..7 (0%, 5%, 8%, 10%, 12%, 15%, 20%, 25%)
    int trigger_index;      // 0..4 (15, 30, 45, 60, 80)
    int swap_index;          // 0 = Disabled, 1 = Enabled
    int rumble_index;        // 0 = Enabled, 1 = Disabled
    int switch_index;        // 0 = Positional, 1 = By Letter
    int notifications_index; // 0 = Enabled, 1 = Disabled
    int back_button_index;   // 0 = Share, 1 = Touchpad Click
    int combo_modifier_index;// 0 = Share (Deferred), 1 = L3 Click, 2 = Disabled
    int disable_speaker;     // 0 = Enabled, 1 = Mute USB DS4 Speaker (INI-only)
    int more_bluetooth;    // Another brand over Bluetooth: 0 = Off, 1 = Nintendo, 2 = Nintendo, buttons and sticks only, 3 = Xbox One, 4 = Xbox Series, 5 = all of them
    int dualsense_edge;    // 1 = the DualSense Edge can connect by Bluetooth
    int ds_usb_pair;       // 1 = PS on the cable pairs a DualSense (Issue #164). Default 1
    int multi_usb;           // 1 = Up to 4 USB controllers, 0 = First one only (INI-only)

    int language;            // index of I18n::LANGUAGES, 0 = the language of the PS4 (only for this app)

    // [DualSense]
    int ds_bt_mode;         // 0=Safe Mode (10-byte Report 0x01), 1=Extended Mode (78-byte Report 0x31)
    int ds_lightbar_mode;   // 0=Game Sync, 1=Static Color, 2=Battery, 3=Off
    int ds_lightbar_color;  // 0=PlayStation Blue, 1=Red, 2=Green, 3=Purple, 4=Cyan, 5=White
    int ds_brightness;      // 0=High, 1=Medium, 2=Low
    int ds_vibration;       // Strength of the motors in percent, 0..100 (Default: 100)
    int ds_trigger_mode;    // 0=Standard / Off, 1=Hair Trigger, 2=Resistance, 3=Vibration, 4=End-Stop Resistance
    int ds_trigger_target;  // 0=Both (L2+R2), 1=R2 Only, 2=L2 Only
    int ds_player_leds;     // 0=Player Slot, 1=All On, 2=Off
    int ds_mute_action;     // 0=Default, 1=Touchpad Click
    int ds_speaker_volume;  // 0..100 (Default: 80)
    int ds_game_audio;      // 1 = game sound on the controller speaker (from FW 9.00 on, GoldHEN plugin). Default 0

    // Set by hand in the INI file: written back as they are
    int deadzone_raw;       // Value behind deadzone_index if it is not one of the options, else -1
    int trigger_raw;        // Same for trigger_index
    std::string extra;      // Lines with keys the app does not show (e.g. mode, guide_action)

    AppConfig() {
        set_defaults();
    }

    void set_defaults() {
        deadzone_index = 4;     // 12% (15/127)
        trigger_index = 1;      // 30 (12%)
        swap_index = 0;         // Disabled
        rumble_index = 0;        // Enabled
        switch_index = 0;        // Positional
        notifications_index = 0; // Enabled
        back_button_index = 0;   // Share
        combo_modifier_index = 0;// Share (Deferred)
        disable_speaker = 0;     // Enabled
        more_bluetooth = 0;    // Off
        dualsense_edge = 0;    // Off
        ds_usb_pair = 1;       // On
        multi_usb = 1;           // Enabled
        language = 0;
        ds_bt_mode = 1;          // Extended Mode (78-byte Report 0x31)
        ds_lightbar_mode = 0;
        ds_lightbar_color = 0;
        ds_brightness = 0;
        ds_vibration = 100;
        ds_trigger_mode = 0;
        ds_trigger_target = 0;
        ds_player_leds = 0;
        ds_mute_action = 0;
        ds_speaker_volume = 80;
        ds_game_audio = 0;       // Off
        deadzone_raw = trigger_raw = -1;
        extra.clear();
    }
};

class ConfigManager {
public:
    static const std::vector<std::string> DEADZONE_OPTIONS;
    static const std::vector<int>         DEADZONE_VALUES;
    static const std::vector<std::string> TRIGGER_OPTIONS;
    static const std::vector<int>         TRIGGER_VALUES;
    static const std::vector<std::string> SWAP_OPTIONS;
    static const std::vector<std::string> RUMBLE_OPTIONS;
    static const std::vector<std::string> SWITCH_OPTIONS;
    static const std::vector<std::string> MORE_BT_OPTIONS;
    static const std::vector<std::string> EDGE_OPTIONS;
    static const std::vector<std::string> NOTIFICATIONS_OPTIONS;
    static const std::vector<std::string> BACK_BUTTON_OPTIONS;
    static const std::vector<std::string> COMBO_MODIFIER_OPTIONS;

    // DualSense Options
    static const std::vector<std::string> DS_BT_MODE_OPTIONS;
    static const std::vector<std::string> DS_LIGHTBAR_OPTIONS;
    static const std::vector<std::string> DS_COLOR_OPTIONS;
    static const std::vector<std::string> DS_BRIGHTNESS_OPTIONS;
    static const std::vector<std::string> DS_TRIGGER_OPTIONS;
    static const std::vector<std::string> DS_TRIGGER_TARGET_OPTIONS;
    static const std::vector<std::string> DS_PLAYER_LEDS_OPTIONS;
    static const std::vector<std::string> DS_MUTE_OPTIONS;
    static const std::vector<std::string> DS_GAME_AUDIO_OPTIONS;

    ConfigManager();
    bool load();
    bool save();

    AppConfig& getConfig() { return config; }

private:
    AppConfig config;
    bool file_exists(const char* path);
};
