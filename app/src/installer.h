#pragma once

#include <string>
#include <vector>
#include <stdint.h>

struct InstallResult {
    bool isUpdate;
    bool payloadCopied;
    bool configCreated;
    bool autobootConfigured;
    bool audioPluginInstalled;
    bool audioPluginSkipped;
    std::string detailMessage;

    InstallResult()
        : isUpdate(false), payloadCopied(false), configCreated(false),
          autobootConfigured(false), audioPluginInstalled(false), audioPluginSkipped(false), detailMessage("") {}

    bool isSuccess() const {
        return payloadCopied && configCreated && autobootConfigured;
    }
};

class Installer {
public:
    static bool isInstalled();
    static bool isPayloadUpToDate();
    static bool isAutorunOn(); // false when the user wrote "= 0" or commented the line out
    static bool setAudioPluginEnabled(bool enabled); // FW 9.00 + user setting; syncs /data/GoldHEN/plugins.ini
    static InstallResult runInstallation(bool isUpdate = false);
};
