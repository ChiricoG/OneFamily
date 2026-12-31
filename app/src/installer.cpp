#include "installer.h"
#include "file_util.h"
#include "ds4_config.h"
#include "config_manager.h"
#include "health.h"

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <ctype.h>
#include <orbis/libkernel.h>

#define BUNDLED_PAYLOAD_PATH       "/app0/assets/payload/onefamily.bin"
#define BUNDLED_PAYLOAD_FALLBACK   "/app0/payload/onefamily.bin"

#define TARGET_PAYLOAD_PATH        "/data/payloads/onefamily.bin"
#define TARGET_USER_PAYLOAD_PATH   "/user/data/payloads/onefamily.bin"

#define PAYLOADS_INI_PATH          "/data/GoldHEN/payloads.ini"
#define PAYLOADS_INI_USER_PATH     "/user/data/GoldHEN/payloads.ini"

#define BUNDLED_PLUGIN_DIR          "/app0/assets/"
#define TARGET_PLUGIN_DIR           "/data/GoldHEN/plugins/"
#define TARGET_USER_PLUGIN_DIR      "/user/data/GoldHEN/plugins/"
#define AUDIO_PLUGIN                "onefamily_audio_tap.prx"
#define DS4_PLUGIN                  "onefamily_dualshock4.prx"
#define PLUGINS_INI_PATH            "/data/GoldHEN/plugins.ini"
#define PLUGINS_INI_USER_PATH       "/user/data/GoldHEN/plugins.ini"

static bool file_exists(const char* path) {
    int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd >= 0) {
        sceKernelClose(fd);
        return true;
    }
    return false;
}

static bool read_entire_file(const char* path, std::vector<uint8_t>& out) {
    out.clear();
    int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd < 0) return false;

    off_t size = sceKernelLseek(fd, 0, SEEK_END);
    if (size <= 0) {
        sceKernelClose(fd);
        return false;
    }
    sceKernelLseek(fd, 0, SEEK_SET);

    out.resize((size_t)size);
    size_t total = 0;
    while (total < (size_t)size) {
        ssize_t rd = sceKernelRead(fd, out.data() + total, (size_t)size - total);
        if (rd <= 0) break;
        total += rd;
    }
    sceKernelClose(fd);
    return (total == (size_t)size);
}

static bool read_text_file(const char* path, std::string& out) {
    out.clear();
    std::vector<uint8_t> buf;
    if (!read_entire_file(path, buf)) return false;
    out.assign((const char*)buf.data(), buf.size());
    return true;
}

static bool write_text_file(const char* path, const std::string& content) {
    return replace_file(path, content.data(), content.size());
}

static bool update_payloads_ini() {
    std::string content;
    bool found = read_text_file(PAYLOADS_INI_PATH, content);
    if (!found) {
        found = read_text_file(PAYLOADS_INI_USER_PATH, content);
    }
    if (!found && (file_exists(PAYLOADS_INI_PATH) || file_exists(PAYLOADS_INI_USER_PATH))) {
        // The list is there but cannot be read: writing a new one would drop the other payloads of the user
        off_t size = 0;
        int fd = sceKernelOpen(file_exists(PAYLOADS_INI_PATH) ? PAYLOADS_INI_PATH : PAYLOADS_INI_USER_PATH, O_RDONLY, 0);
        if (fd < 0) return false;
        size = sceKernelLseek(fd, 0, SEEK_END);
        sceKernelClose(fd);
        if (size != 0) return false;
    }

    const std::string entryLine = "/data/payloads/onefamily.bin = 1";
    const std::string legacyEntry = "/user/data/payloads/onefamily.bin";

    if (!found || content.empty()) {
        // File does not exist yet; create it with default [AutoRun] section
        std::string newIni = "[AutoRun]\n" + entryLine + "\n";
        bool w1 = write_text_file(PAYLOADS_INI_PATH, newIni);
        bool w2 = write_text_file(PAYLOADS_INI_USER_PATH, newIni);
        return w1 || w2;
    }

    bool modified = false;

    // Migrate legacy /user/data/payloads/onefamily.bin to canonical /data/payloads/onefamily.bin
    size_t legacyPos = content.find(legacyEntry);
    if (legacyPos != std::string::npos) {
        content.replace(legacyPos, legacyEntry.length(), "/data/payloads/onefamily.bin");
        modified = true;
    }

    // Remove any obsolete legacy xbox_controller.bin autorun lines
    size_t xpos = 0;
    while ((xpos = content.find("xbox_controller.bin")) != std::string::npos) {
        size_t lineStart = content.rfind('\n', xpos);
        if (lineStart == std::string::npos) lineStart = 0;
        else lineStart++; // move past '\n'
        size_t lineEnd = content.find('\n', xpos);
        if (lineEnd == std::string::npos) {
            content.erase(lineStart);
        } else {
            content.erase(lineStart, lineEnd - lineStart + 1);
        }
        modified = true;
    }

    // Ensure onefamily.bin is present in [AutoRun]
    if (content.find("onefamily.bin") == std::string::npos) {
        // Find [AutoRun] section (case-insensitive)
        std::string lower = content;
        for (size_t i = 0; i < lower.size(); i++) {
            lower[i] = (char)::tolower((unsigned char)lower[i]);
        }

        size_t pos = lower.find("[autorun]");
        if (pos != std::string::npos) {
            // Insert right after the [AutoRun] line
            size_t eol = content.find('\n', pos);
            if (eol == std::string::npos) {
                content += "\n" + entryLine + "\n";
            } else {
                content.insert(eol + 1, entryLine + "\n");
            }
        } else {
            // Section not present; append to end
            if (!content.empty() && content.back() != '\n') {
                content += "\n";
            }
            content += "\n[AutoRun]\n" + entryLine + "\n";
        }
        modified = true;
    }

    if (modified) {
        bool w1 = write_text_file(PAYLOADS_INI_PATH, content);
        bool w2 = write_text_file(PAYLOADS_INI_USER_PATH, content);
        return w1 || w2;
    }
    return true;
}

uint32_t Installer::firmware() {
    OrbisKernelSwVersion v;
    memset(&v, 0, sizeof(v));
    v.Size = sizeof(v);
    if (sceKernelGetSystemSwVersion(&v) != 0) return 0;
    return (v.Version >> 16) & 0xFFFF;
}

enum PluginLine { PLUGIN_NONE, PLUGIN_OTHER, PLUGIN_ON, PLUGIN_COMMENTED };

// What a line of plugins.ini says about one of our plugins: PLUGIN_NONE = blank, PLUGIN_OTHER = something else
static PluginLine plugin_line(const std::string& line, const std::string& path) {
    size_t at = line.find_first_not_of(" \t\r");
    if (at == std::string::npos) return PLUGIN_NONE;
    bool comment = line[at] == ';' || line[at] == '#';
    if (comment) at = line.find_first_not_of(";# \t", at);
    if (at == std::string::npos || line.compare(at, path.size(), path) != 0) return PLUGIN_OTHER;
    return comment ? PLUGIN_COMMENTED : PLUGIN_ON;
}

// Lists the plugin in GoldHEN's plugins.ini, or takes it out. The other lines stay as they are. A line that the user
// commented out by hand stays commented out, unless the feature was just switched on (force).
static bool update_plugins_ini(const char* plugin, bool enable, bool force) {
    const std::string path = std::string(TARGET_PLUGIN_DIR) + plugin;
    std::string content;
    bool found = read_text_file(PLUGINS_INI_PATH, content) || read_text_file(PLUGINS_INI_USER_PATH, content);
    if (!found) {
        const char* paths[2] = { PLUGINS_INI_PATH, PLUGINS_INI_USER_PATH };
        for (int i = 0; i < 2; i++) {
            int fd = sceKernelOpen(paths[i], O_RDONLY, 0);
            if (fd < 0) continue;
            off_t size = sceKernelLseek(fd, 0, SEEK_END);
            sceKernelClose(fd);
            if (size != 0) return false; // there but not readable: a new one would drop the other plugins
        }
    }

    std::string rest; // without our lines
    bool on = false, commented = false;
    for (size_t pos = 0; pos < content.size();) {
        size_t end = content.find('\n', pos);
        end = end == std::string::npos ? content.size() : end + 1;
        std::string line = content.substr(pos, end - pos);
        PluginLine kind = plugin_line(line, path);
        on |= kind == PLUGIN_ON;
        commented |= kind == PLUGIN_COMMENTED;
        if (kind != PLUGIN_ON && !(kind == PLUGIN_COMMENTED && enable)) rest += line;
        pos = end;
    }
    if (enable ? on || (commented && !force) : !on) return true;

    if (enable) {
        const std::string entry = path + "\n";
        if (!rest.empty() && rest.back() != '\n') rest += '\n';
        std::string lower = rest;
        for (size_t i = 0; i < lower.size(); i++) lower[i] = (char)::tolower((unsigned char)lower[i]);
        size_t section = lower.compare(0, 9, "[default]") == 0 ? 0 : lower.find("\n[default]");
        if (section == std::string::npos) rest += "[default]\n" + entry;
        else rest.insert(rest.find('\n', section + 1) + 1, entry);
    }
    bool w1 = write_text_file(PLUGINS_INI_PATH, rest);
    bool w2 = write_text_file(PLUGINS_INI_USER_PATH, rest);
    return w1 || w2;
}

static bool copy_plugin(const char* plugin) {
    std::vector<uint8_t> data;
    if (!read_entire_file((std::string(BUNDLED_PLUGIN_DIR) + plugin).c_str(), data)) return false;
    mkdir("/data/GoldHEN", 0777);
    mkdir("/data/GoldHEN/plugins", 0777);
    mkdir("/user/data/GoldHEN", 0777);
    mkdir("/user/data/GoldHEN/plugins", 0777);
    bool w1 = replace_file((std::string(TARGET_PLUGIN_DIR) + plugin).c_str(), data.data(), data.size(), 0777);
    bool w2 = replace_file((std::string(TARGET_USER_PLUGIN_DIR) + plugin).c_str(), data.data(), data.size(), 0777);
    return w1 || w2;
}

bool Installer::setAudioPluginEnabled(bool enabled) {
    if (!enabled) return update_plugins_ini(AUDIO_PLUGIN, false, true);
    return Installer::firmware() >= 0x0900 && copy_plugin(AUDIO_PLUGIN) && update_plugins_ini(AUDIO_PLUGIN, true, true);
}

bool Installer::setDs4PluginEnabled(bool enabled) {
    if (!enabled) return update_plugins_ini(DS4_PLUGIN, false, true);
    return copy_plugin(DS4_PLUGIN) && update_plugins_ini(DS4_PLUGIN, true, true);
}

bool Installer::isGamepadHelperOn() {
    std::string content;
    if (!read_text_file(PLUGINS_INI_PATH, content)) read_text_file(PLUGINS_INI_USER_PATH, content);
    for (size_t pos = 0; pos < content.size();) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) end = content.size();
        std::string line = content.substr(pos, end - pos);
        size_t at = line.find_first_not_of(" \t\r");
        if (at != std::string::npos && line[at] != ';' && line[at] != '#' && line.find("gamepad_helper") != std::string::npos) return true;
        pos = end + 1;
    }
    return false;
}

static bool is_plugin_on(const char* plugin) {
    const std::string path = std::string(TARGET_PLUGIN_DIR) + plugin;
    if (!file_exists(path.c_str()) && !file_exists((std::string(TARGET_USER_PLUGIN_DIR) + plugin).c_str())) return false;
    std::string content;
    if (!read_text_file(PLUGINS_INI_PATH, content)) read_text_file(PLUGINS_INI_USER_PATH, content);
    for (size_t pos = 0; pos < content.size();) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) end = content.size();
        if (plugin_line(content.substr(pos, end - pos), path) == PLUGIN_ON) return true;
        pos = end + 1;
    }
    return false;
}

bool Installer::isAudioPluginOn() { return is_plugin_on(AUDIO_PLUGIN); }
bool Installer::isDs4PluginOn() { return is_plugin_on(DS4_PLUGIN); }

bool Installer::isPayloadUpToDate() {
    // 1. Locate bundled payload
    const char* bundled_path = NULL;
    if (file_exists(BUNDLED_PAYLOAD_PATH)) {
        bundled_path = BUNDLED_PAYLOAD_PATH;
    } else if (file_exists(BUNDLED_PAYLOAD_FALLBACK)) {
        bundled_path = BUNDLED_PAYLOAD_FALLBACK;
    }
    if (!bundled_path) return false;

    // 2. Locate installed target payload
    const char* target_path = NULL;
    if (file_exists(TARGET_PAYLOAD_PATH)) {
        target_path = TARGET_PAYLOAD_PATH;
    } else if (file_exists(TARGET_USER_PAYLOAD_PATH)) {
        target_path = TARGET_USER_PAYLOAD_PATH;
    }
    if (!target_path) return false;

    // 3. Open both and compare file sizes
    int fd_b = sceKernelOpen(bundled_path, O_RDONLY, 0);
    if (fd_b < 0) return false;
    off_t bundled_sz = sceKernelLseek(fd_b, 0, SEEK_END);
    sceKernelLseek(fd_b, 0, SEEK_SET);

    int fd_t = sceKernelOpen(target_path, O_RDONLY, 0);
    if (fd_t < 0) {
        sceKernelClose(fd_b);
        return false;
    }
    off_t target_sz = sceKernelLseek(fd_t, 0, SEEK_END);
    sceKernelLseek(fd_t, 0, SEEK_SET);

    if (bundled_sz <= 0 || target_sz <= 0 || bundled_sz != target_sz) {
        sceKernelClose(fd_b);
        sceKernelClose(fd_t);
        return false;
    }

    // 4. Compare contents in 8 KB chunks
    uint8_t buf_b[8192];
    uint8_t buf_t[8192];
    bool match = true;
    off_t remaining = bundled_sz;

    while (remaining > 0) {
        size_t chunk = (remaining > (off_t)sizeof(buf_b)) ? sizeof(buf_b) : (size_t)remaining;
        ssize_t rb = sceKernelRead(fd_b, buf_b, chunk);
        ssize_t rt = sceKernelRead(fd_t, buf_t, chunk);
        if (rb != (ssize_t)chunk || rt != (ssize_t)chunk || memcmp(buf_b, buf_t, chunk) != 0) {
            match = false;
            break;
        }
        remaining -= chunk;
    }

    sceKernelClose(fd_b);
    sceKernelClose(fd_t);
    return match;
}

bool Installer::isInstalled() {
    // 1. Target payload must exist
    bool binExists = file_exists(TARGET_PAYLOAD_PATH) || file_exists(TARGET_USER_PAYLOAD_PATH);
    if (!binExists) return false;

    // 2. payloads.ini must exist and mention onefamily.bin
    std::string content;
    bool iniExists = read_text_file(PAYLOADS_INI_PATH, content);
    if (!iniExists) {
        iniExists = read_text_file(PAYLOADS_INI_USER_PATH, content);
    }
    if (!iniExists) return false;

    if (content.find("onefamily.bin") == std::string::npos) {
        return false;
    }

    // Migrate legacy /user/data/payloads entry to /data/payloads in-place if needed
    if (content.find("/user/data/payloads/onefamily.bin") != std::string::npos) {
        update_payloads_ini();
    }

    return true;
}

bool Installer::isAutorunOn() {
    std::string content;
    if (!read_text_file(PAYLOADS_INI_PATH, content) && !read_text_file(PAYLOADS_INI_USER_PATH, content)) return true;
    bool found = false;
    for (size_t pos = 0; pos < content.size();) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) end = content.size();
        std::string line = content.substr(pos, end - pos);
        pos = end + 1;
        if (line.find("onefamily.bin") == std::string::npos) continue;
        found = true;
        size_t first = line.find_first_not_of(" \t"), eq = line.find('=');
        bool comment = line[first] == '#' || line[first] == ';';
        size_t value = eq == std::string::npos ? eq : line.find_first_not_of(" \t", eq + 1);
        if (!comment && (value == std::string::npos || line[value] != '0')) return true;
    }
    return !found;
}

#include "factory_profiles.h"

static void upgrade_ini_file_if_needed(const char* path) {
    std::string content;
    if (!read_text_file(path, content) || content.empty()) {
        return;
    }

    std::string lower = content;
    for (size_t i = 0; i < lower.size(); i++) {
        lower[i] = (char)::tolower((unsigned char)lower[i]);
    }

    // Check if [Rumble] section or rumble key is already present
    if (lower.find("[rumble]") != std::string::npos ||
        lower.find("\nrumble ") != std::string::npos ||
        lower.find("\nrumble=") != std::string::npos ||
        lower.find("\nrumble_report") != std::string::npos) {
        return;
    }

    if (content.back() != '\n') {
        content += "\n";
    }
    content += "\n[Rumble]\n"
               "# Presets: auto, logitech, dragonrise, greenasia, betop, shanwan, 8bitdo, dinput05, none (or hex e.g. 05 L R 00 00)\n"
               "rumble = auto\n";
    write_text_file(path, content);
}

static void upgrade_existing_profiles_in_dir(const char* dir_path) {
    int dfd = sceKernelOpen(dir_path, O_RDONLY, 0);
    if (dfd < 0) return;

    char dent_buf[2048];
    int nread = 0;
    while ((nread = sceKernelGetdents(dfd, dent_buf, sizeof(dent_buf))) > 0) {
        int pos = 0;
        while (pos < nread) {
            struct dirent* d = (struct dirent*)(dent_buf + pos);
            if (d->d_reclen == 0) break;
            const char* name = d->d_name;
            size_t nlen = strlen(name);
            if (nlen > 4 && strcasecmp(name + nlen - 4, ".ini") == 0) {
                char full_path[256];
                snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, name);
                upgrade_ini_file_if_needed(full_path);
            }
            pos += d->d_reclen;
        }
    }
    sceKernelClose(dfd);
}

static void install_controller_profiles() {
    for (size_t i = 0; i < sizeof(k_factory_profiles) / sizeof(k_factory_profiles[0]); i++) {
        char path[128];
        snprintf(path, sizeof(path), "/data/onefamily/controllers/%s", k_factory_profiles[i].filename);
        if (!file_exists(path)) {
            write_text_file(path, k_factory_profiles[i].content);
        } else {
            upgrade_ini_file_if_needed(path);
        }

        snprintf(path, sizeof(path), "/user/data/onefamily/controllers/%s", k_factory_profiles[i].filename);
        if (!file_exists(path)) {
            write_text_file(path, k_factory_profiles[i].content);
        } else {
            upgrade_ini_file_if_needed(path);
        }
    }

    // Also upgrade any user-created <VID>_<PID>.ini profiles in the directories
    upgrade_existing_profiles_in_dir("/data/onefamily/controllers");
    upgrade_existing_profiles_in_dir("/user/data/onefamily/controllers");
}

InstallResult Installer::runInstallation(bool isUpdate) {
    InstallResult res;
    res.isUpdate = isUpdate;

    // 1. Ensure target directory tree
    mkdir("/data", 0777);
    mkdir("/data/payloads", 0777);
    mkdir("/data/GoldHEN", 0777);
    mkdir("/data/onefamily", 0777);
    mkdir("/data/onefamily/controllers", 0777);
    mkdir("/user", 0777);
    mkdir("/user/data", 0777);
    mkdir("/user/data/payloads", 0777);
    mkdir("/user/data/GoldHEN", 0777);
    mkdir("/user/data/onefamily", 0777);
    mkdir("/user/data/onefamily/controllers", 0777);

    // 2. Read bundled payload from PKG
    std::vector<uint8_t> payloadData;
    bool readOk = read_entire_file(BUNDLED_PAYLOAD_PATH, payloadData);
    if (!readOk) {
        readOk = read_entire_file(BUNDLED_PAYLOAD_FALLBACK, payloadData);
    }

    if (!readOk || payloadData.empty()) {
        res.detailMessage = "Could not locate bundled onefamily.bin in /app0/assets/payload/";
        return res;
    }

    // 3. Write payload to destination (the old version stays in place until the new one is complete)
    bool write1 = replace_file(TARGET_PAYLOAD_PATH, payloadData.data(), payloadData.size(), 0777);
    bool write2 = replace_file(TARGET_USER_PAYLOAD_PATH, payloadData.data(), payloadData.size(), 0777);
    res.payloadCopied = (write1 || write2);
    if (!res.payloadCopied) {
        res.detailMessage = "Failed to write payload to /data/payloads/onefamily.bin";
        return res;
    }
    HealthCheck::mark_installed();

    // 4. Migrate or initialize configuration file with user preferences preserved
    ConfigManager cfgMgr;
    cfgMgr.load(); // Loads from /data/onefamily/onefamily.ini, or migrates from GoldHEN legacy paths, or sets defaults
    cfgMgr.save(); // Writes to /data/onefamily/onefamily.ini

    // Install default generic controller profiles in /data/onefamily/controllers/
    install_controller_profiles();

    // Clean up legacy files and orphan binaries if present
    sceKernelUnlink("/data/payloads/xbox_controller.bin");
    sceKernelUnlink("/user/data/payloads/xbox_controller.bin");
    sceKernelUnlink(LEGACY_INI_FILE_PATH);      // /data/GoldHEN/onefamily.ini
    sceKernelUnlink(OLD_LEGACY_INI_FILE_PATH);  // /data/GoldHEN/xbox_controller.ini
    sceKernelUnlink("/user/data/GoldHEN/onefamily.ini");
    sceKernelUnlink("/user/data/GoldHEN/xbox_controller.ini");
    sceKernelUnlink("/data/GoldHEN/onefamily.log");
    sceKernelUnlink("/data/GoldHEN/xbox_controller.log");
    sceKernelUnlink("/user/data/GoldHEN/onefamily.log");
    sceKernelUnlink("/user/data/GoldHEN/xbox_controller.log");
    sceKernelUnlink("/data/GoldHEN/onefamily.vibe");
    sceKernelUnlink("/user/data/GoldHEN/onefamily.vibe");
    rmdir("/data/onefamily/maps");
    rmdir("/user/data/onefamily/maps");
    res.configCreated = true;

    // 5. Update /data/GoldHEN/payloads.ini for permanent autoboot (checked and skipped if already present)
    res.autobootConfigured = update_payloads_ini();
    if (!res.autobootConfigured) {
        res.detailMessage = "Failed to configure /data/GoldHEN/payloads.ini";
        return res;
    }

    // 6. Game audio plugin: only for users who switched Game Audio on. Otherwise plugins.ini is not touched,
    // except to take out a line left by an earlier test version
    res.audioPluginWanted = cfgMgr.getConfig().ds_game_audio && Installer::firmware() >= 0x0900;
    if (res.audioPluginWanted) res.audioPluginInstalled = copy_plugin(AUDIO_PLUGIN) && update_plugins_ini(AUDIO_PLUGIN, true, false);
    else update_plugins_ini(AUDIO_PLUGIN, false, false);

    // 7. The same for the plugin of the original DualShock 4
    OfDs4Config ds4;
    load_ds4_config(ds4);
    res.ds4PluginWanted = ds4.enabled != 0;
    if (res.ds4PluginWanted) res.ds4PluginInstalled = copy_plugin(DS4_PLUGIN) && update_plugins_ini(DS4_PLUGIN, true, false);
    else update_plugins_ini(DS4_PLUGIN, false, false);

    return res;
}
