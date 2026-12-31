#pragma once

#include <string>
#include <vector>
#include <stdint.h>

struct InstallResult {
    bool isUpdate;
    bool payloadCopied;
    bool configCreated;
    bool autobootConfigured;
    bool audioPluginWanted;     // Game Audio is on and this is FW 9.00 or newer
    bool audioPluginInstalled;
    bool ds4PluginWanted;       // the changes for the original DualShock 4 are on
    bool ds4PluginInstalled;
    std::string detailMessage;

    InstallResult()
        : isUpdate(false), payloadCopied(false), configCreated(false),
          autobootConfigured(false), audioPluginWanted(false), audioPluginInstalled(false),
          ds4PluginWanted(false), ds4PluginInstalled(false), detailMessage("") {}

    bool isSuccess() const {
        return payloadCopied && configCreated && autobootConfigured;
    }
};

class Installer {
public:
    static bool isInstalled();
    static bool isPayloadUpToDate();
    static bool isAutorunOn(); // false when the user wrote "= 0" or commented the line out
    static bool setAudioPluginEnabled(bool enabled); // Game Audio setting: copies the GoldHEN plugin and lists it in plugins.ini
    static bool setDs4PluginEnabled(bool enabled);   // the same for the plugin of the original DualShock 4
    static bool isGamepadHelperOn(); // this GoldHEN plugin changes the same buttons
    static bool isAudioPluginOn();   // installed and listed in plugins.ini
    static bool isDs4PluginOn();
    static uint32_t firmware();      // 0x0900 = 9.00, 0 = not known
    static InstallResult runInstallation(bool isUpdate = false);
};
