#pragma once

#include <string>
#include <vector>
#include <stdint.h>

struct InstallResult {
    bool isUpdate;
    bool payloadCopied;
    bool configCreated;
    bool autobootConfigured;
    bool audioPluginWanted;     // Game Audio is on and this is FW 9.00
    bool audioPluginInstalled;
    std::string detailMessage;

    InstallResult()
        : isUpdate(false), payloadCopied(false), configCreated(false),
          autobootConfigured(false), audioPluginWanted(false), audioPluginInstalled(false), detailMessage("") {}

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
    static InstallResult runInstallation(bool isUpdate = false);
};
