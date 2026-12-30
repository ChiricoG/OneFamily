#pragma once

#include <stdint.h>
#include <string>

// Is the OneFamily payload running, and if not, why? GoldHEN has no call that tells its version, so the app looks at
// the result instead: it asks the payload for an answer and compares when the PS4 was started and OneFamily installed.
//
//   onefamily.ping       app -> payload: please answer
//   onefamily.pong       payload -> app: version
//   onefamily.started    payload, at its start:      version, boot time, uptime
//   onefamily.installed  app, when it was installed: version, boot time, uptime

enum HealthState {
    HEALTH_RUNNING = 0,
    HEALTH_OLD_RUNNING,     // updated, but the old version runs until the restart
    HEALTH_RESTART,         // installed, not restarted yet
    HEALTH_NOT_STARTED,     // restarted, never started: old GoldHEN or AutoRun off
    HEALTH_STOPPED          // started after the last restart, does not answer
};

struct HealthReport {
    HealthState state;
    bool restartKnown;      // HEALTH_NOT_STARTED only. false: a restart could not be proven
    bool autorunOn;         // false: the line in payloads.ini ends with "= 0"
    std::string runningVersion;

    HealthReport() : state(HEALTH_RUNNING), restartKnown(true), autorunOn(true) {}
};

class HealthCheck {
public:
    HealthReport report;

    HealthCheck() : phase(PHASE_PING), frame(0) {}

    void start();
    bool step();            // once per frame; true when the report is ready

    static void mark_installed();

    // Seconds since the payload was started, and the clock of the PS4 (seconds since 1970). -1 = not known
    static long long payload_uptime();
    static long long clock();

private:
    enum Phase { PHASE_PING, PHASE_RELOAD, PHASE_DONE };
    Phase phase;
    int frame;

    bool finish(HealthState state);
    void classify();
};
