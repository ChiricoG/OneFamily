#include "health.h"
#include "file_util.h"
#include "installer.h"
#include "onefamily_version.h"

#include <stdlib.h>
#include <string.h>

static const char* const DIRS[2] = { "/data/onefamily/", "/user/data/onefamily/" };

static bool write_file(const char* name, const std::string& text) {
    bool ok = false;
    for (int i = 0; i < 2; i++) ok |= write_all((std::string(DIRS[i]) + name).c_str(), text.data(), text.size(), 0666);
    return ok;
}

static void delete_file(const char* name) {
    for (int i = 0; i < 2; i++) sceKernelUnlink((std::string(DIRS[i]) + name).c_str());
}

static bool read_file(const char* name, std::string& out) {
    for (int i = 0; i < 2; i++) {
        int fd = sceKernelOpen((std::string(DIRS[i]) + name).c_str(), O_RDONLY, 0);
        if (fd < 0) continue;
        char buf[128];
        ssize_t n = sceKernelRead(fd, buf, sizeof(buf));
        sceKernelClose(fd);
        out.assign(buf, n > 0 ? (size_t)n : 0);
        return true;
    }
    return false;
}

struct Moment {
    std::string version;
    long long boot, uptime; // seconds
};

// Written with a line end, so a half-written file is not used
static bool read_moment(const char* name, Moment& m) {
    std::string text;
    if (!read_file(name, text) || text.empty() || text[text.size() - 1] != '\n') return false;
    size_t a = text.find(' '), b = a == std::string::npos ? a : text.find(' ', a + 1);
    if (b == std::string::npos) return false;
    m.version = text.substr(0, a);
    m.boot = strtoll(text.c_str() + a + 1, NULL, 10);
    m.uptime = strtoll(text.c_str() + b + 1, NULL, 10);
    return m.boot > 0;
}

// The boot time is the clock minus the uptime, both from the kernel, as the payload does it
static bool read_now(Moment& m) {
    struct { int64_t sec; int64_t nsec; } wall = { 0, 0 }, up = { 0, 0 };
    typedef int (*ClockGettime)(int, void*); // the SDK declares it without arguments
    ClockGettime gettime = (ClockGettime)sceKernelClockGettime;
    if (gettime(0 /* CLOCK_REALTIME */, &wall) != 0 || gettime(4 /* CLOCK_MONOTONIC */, &up) != 0) return false;
    if (up.sec <= 0) return false;
    if (wall.sec < 1735689600LL /* 2025 */) return false; // empty clock battery: the same wrong time after each start
    m.version = ONEFAMILY_VERSION_STRING;
    m.boot = wall.sec - up.sec;
    m.uptime = up.sec;
    return true;
}

enum Restart { RESTART_NO, RESTART_YES, RESTART_UNKNOWN };

// Was the PS4 restarted after "then"? A shorter uptime is certain. A different boot time alone is not: the clock may
// have been set, and the uptime may not count the time in Rest Mode.
static Restart restarted_since(const Moment& then, const Moment& now) {
    if (now.uptime < then.uptime) return RESTART_YES;
    return llabs(now.boot - then.boot) <= 90 ? RESTART_NO : RESTART_UNKNOWN;
}

void HealthCheck::mark_installed() {
    Moment now;
    delete_file("onefamily.installed");
    if (!read_now(now)) return;
    char text[96];
    snprintf(text, sizeof(text), "%s %lld %lld\n", now.version.c_str(), now.boot, now.uptime);
    write_file("onefamily.installed", text);
}

long long HealthCheck::payload_uptime() {
    Moment now, started;
    if (!read_now(now) || !read_moment("onefamily.started", started) || restarted_since(started, now) != RESTART_NO) return -1;
    return now.uptime - started.uptime;
}

long long HealthCheck::clock() {
    Moment now;
    return read_now(now) ? now.boot + now.uptime : -1;
}

void HealthCheck::start() {
    report = HealthReport();
    frame = 0;
    phase = PHASE_PING;
    delete_file("onefamily.pong");
    // Without a way to ask there is nothing to report: better no message than a wrong one
    if (!write_file("onefamily.ping", "1\n")) finish(HEALTH_RUNNING);
}

bool HealthCheck::finish(HealthState state) {
    report.state = state;
    phase = PHASE_DONE;
    delete_file("onefamily.ping");
    delete_file("onefamily.pong");
    return true;
}

bool HealthCheck::step() {
    if (phase == PHASE_DONE) return true;
    frame++;
    if (frame % 6 != 0) return false; // ten times a second

    std::string text;
    if (phase == PHASE_PING) {
        if (read_file("onefamily.pong", text) && !text.empty() && text[text.size() - 1] == '\n') {
            report.runningVersion = text.substr(0, text.size() - 1);
            return finish(report.runningVersion == ONEFAMILY_VERSION_STRING ? HEALTH_RUNNING : HEALTH_OLD_RUNNING);
        }
        if (frame < 120) return false;
        if (!read_file("onefamily.ping", text)) return finish(HEALTH_RUNNING); // taken, but the answer could not be written

        // It may just be starting: wait up to 10 seconds
        Moment now, started;
        if (frame < 600 && read_now(now) && read_moment("onefamily.started", started) && restarted_since(started, now) == RESTART_NO &&
            now.uptime - started.uptime < 20) {
            return false;
        }

        // Versions before v1.2.5-beta5 do not answer, but they take the request to reload the settings
        frame = 0;
        phase = PHASE_RELOAD;
        if (!write_file("onefamily.reload", "1\n")) classify();
        return phase == PHASE_DONE;
    }

    if (!read_file("onefamily.reload", text)) return finish(HEALTH_OLD_RUNNING);
    if (frame < 60) return false;
    delete_file("onefamily.reload");
    classify();
    return true;
}

void HealthCheck::classify() {
    report.autorunOn = Installer::isAutorunOn();
    Moment now, installed, started;
    bool clock = read_now(now);
    Restart afterStart = !read_moment("onefamily.started", started) ? RESTART_YES : clock ? restarted_since(started, now) : RESTART_UNKNOWN;
    Restart afterInstall = clock && read_moment("onefamily.installed", installed) ? restarted_since(installed, now) : RESTART_UNKNOWN;
    report.restartKnown = afterStart != RESTART_UNKNOWN && afterInstall == RESTART_YES;
    finish(afterStart == RESTART_NO ? HEALTH_STOPPED : afterInstall == RESTART_NO ? HEALTH_RESTART : HEALTH_NOT_STARTED);
}
