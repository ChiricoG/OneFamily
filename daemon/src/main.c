/*
 * OneFamily Daemon for PS4 (GoldHEN)
 * Entry Point and Service Manager
 */

#include "app_link.h"
#include "ble_search.h"
#include "vpad.h"
#include "usb_driver.h"
#include "usb_pair.h"
#include "bt_driver.h"
#include "kbm.h"
#include "config.h"
#include "log.h"
#include "daemon_syscalls.h"
#include "onefamily_version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

static volatile bool g_running = true;

static void send_vibe(uint8_t large, uint8_t small, uint8_t pad) {
    if (pad == 0) {
        usb_driver_send_rumble(large, small);
    } else {
        usb_driver_send_rumble_slot(pad - 1, large, small);
        bt_driver_send_rumble_slot(pad - 1, large, small, NULL);
    }
}

static void check_vibe_file(void) {
    static uint8_t s_last[3];

    int fd = daemon_sys_open("/data/onefamily/onefamily.vibe", 0 /* O_RDONLY */, 0);
    if (fd < 0) {
        fd = daemon_sys_open("/user/data/onefamily/onefamily.vibe", 0 /* O_RDONLY */, 0);
    }
    if (fd < 0) {
        fd = daemon_sys_open("/data/GoldHEN/onefamily.vibe", 0 /* O_RDONLY */, 0);
    }
    if (fd < 0) {
        fd = daemon_sys_open("/user/data/GoldHEN/onefamily.vibe", 0 /* O_RDONLY */, 0);
    }
    // Large motor, small motor and, to vibrate only one controller, its virtual pad (1..4)
    uint8_t vibe[3] = { 0, 0, 0 };
    if (fd >= 0) {
        int n = daemon_sys_read(fd, vibe, sizeof(vibe));
        daemon_sys_close(fd);
        if (n < 2) return; // still being written
    }
    if (memcmp(vibe, s_last, sizeof(vibe)) == 0) return;
    if (s_last[2] != vibe[2]) send_vibe(0, 0, s_last[2]); // stop the previous one
    send_vibe(vibe[0], vibe[1], vibe[2]);
    memcpy(s_last, vibe, sizeof(vibe));
}

// Files for the Companion App, which tells the user when OneFamily is not running (app/src/health.h)
static void write_app_file(const char *path, const char *user_path, const char *text, int len) {
    const char *paths[2] = { path, user_path };
    for (int i = 0; i < 2; i++) {
        int fd = daemon_sys_open(paths[i], 0x0001 | 0x0200 | 0x0400 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
        if (fd < 0) continue;
        daemon_sys_write(fd, text, len);
        daemon_sys_close(fd);
    }
}

static void write_started_file(void) {
    struct { int64_t sec; long nsec; } wall = { 0, 0 };
    char text[96];
    long long uptime = (long long)(daemon_sys_time_us() / 1000000ULL);
    daemon_syscall(232, 0 /* CLOCK_REALTIME */, &wall);
    int len = snprintf(text, sizeof(text), "%s %lld %lld\n", ONEFAMILY_VERSION_STRING, (long long)wall.sec - uptime, uptime);
    write_app_file("/data/onefamily/onefamily.started", "/user/data/onefamily/onefamily.started", text, len);
}

static void answer_ping(void) {
    static const char text[] = ONEFAMILY_VERSION_STRING "\n";
    int fd = daemon_sys_open("/data/onefamily/onefamily.ping", 0 /* O_RDONLY */, 0);
    if (fd < 0) fd = daemon_sys_open("/user/data/onefamily/onefamily.ping", 0 /* O_RDONLY */, 0);
    if (fd < 0) return;
    daemon_sys_close(fd);
    // The answer first: a request that is gone was always answered
    write_app_file("/data/onefamily/onefamily.pong", "/user/data/onefamily/onefamily.pong", text, (int)sizeof(text) - 1);
    daemon_sys_unlink("/data/onefamily/onefamily.ping");
    daemon_sys_unlink("/user/data/onefamily/onefamily.ping");
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    // 1. Initialize Safe Kernel resolution and Logging
    daemon_log_init();
    daemon_log(LOG_LEVEL_INFO, "=== OneFamily Daemon " ONEFAMILY_VERSION_STRING " (Native) Starting ===");
    daemon_kernel_init();

    // Ensure persistent storage and controller profile directories exist (/data and /user/data for FW 5.05)
    daemon_sys_mkdir("/data", 0777);
    daemon_sys_mkdir("/data/onefamily", 0777);
    daemon_sys_mkdir("/data/onefamily/controllers", 0777);
    daemon_sys_mkdir("/user", 0777);
    daemon_sys_mkdir("/user/data", 0777);
    daemon_sys_mkdir("/user/data/onefamily", 0777);
    daemon_sys_mkdir("/user/data/onefamily/controllers", 0777);

    write_started_file();

    // 2. Load user configuration from /data/onefamily/onefamily.ini (fallback: GoldHEN)
    daemon_config_load(&g_daemon_config);
    daemon_log(LOG_LEVEL_INFO, "Configuration loaded: guide_action=%d, deadzone=%d, trigger=%d, rumble=%d",
               g_daemon_config.guide_action,
               g_daemon_config.stick_deadzone,
               g_daemon_config.trigger_threshold,
               g_daemon_config.enable_rumble);

    // 3. Notify user on screen immediately
    daemon_notify("OneFamily Daemon " ONEFAMILY_VERSION_STRING " Active");

    // 4. Initialize USB Driver Subsystem
    if (usb_driver_init() != 0) {
        daemon_log(LOG_LEVEL_ERROR, "Failed to initialize USB Driver");
    }

    // 5. Initialize DualSense Bluetooth Subsystem
    if (bt_driver_init() != 0) {
        daemon_log(LOG_LEVEL_INFO, "DualSense Bluetooth Subsystem skipped or not supported on this firmware");
    }

    daemon_log(LOG_LEVEL_INFO, "=== Daemon Ready - Entering USB & BT Polling Loop (250 Hz) ===");

    uint64_t last_vibe_check_us = daemon_sys_time_us();
    uint64_t last_reload_check_us = last_vibe_check_us;
    uint64_t last_cfg_check_us = last_vibe_check_us;

    // Main service loop (250 Hz, 1000 Hz on high-polling USB dongles)
    while (g_running) {
        uint64_t loop_start_us = daemon_sys_time_us();

        // Poll USB controller and feed Virtual DualShock 4
        usb_driver_poll_step();

        // Mouse and keyboard, when they are used as a controller
        kbm_poll();

        // Poll Bluetooth DualSense controller and feed Virtual DualShock 4
        bt_driver_poll_step();
        ble_search_poll(daemon_sys_time_us());

        // DualSense on the cable: wait for PS to pair it
        usb_pair_poll_step();

        // Poll virtual DS4 rumble from OS/games
        vpad_poll_rumble();

        uint64_t now_us = daemon_sys_time_us();

        // Somebody chose "Log Out of PS4"
        for (unsigned left = vpad_poll_logout(now_us), slot = 0; left; left >>= 1, ++slot) {
            if (left & 1) bt_driver_user_left((int)slot);
        }

        // Poll companion app vibration test IPC (every 50 ms)
        if ((now_us - last_vibe_check_us) >= 50000ULL) {
            last_vibe_check_us = now_us;
            check_vibe_file();
            app_link_poll_learn(now_us);
        }

        // Check if mapping reload was requested by Companion App (every 250 ms)
        if ((now_us - last_reload_check_us) >= 250000ULL) {
            last_reload_check_us = now_us;
            answer_ping();
            app_link_write_status();
            int reload_fd = daemon_sys_open("/data/onefamily/onefamily.reload", 0 /* O_RDONLY */, 0);
            if (reload_fd < 0) {
                reload_fd = daemon_sys_open("/user/data/onefamily/onefamily.reload", 0 /* O_RDONLY */, 0);
            }
            if (reload_fd >= 0) {
                daemon_sys_close(reload_fd);
                daemon_sys_unlink("/data/onefamily/onefamily.reload");
                daemon_sys_unlink("/user/data/onefamily/onefamily.reload");
                if (usb_driver_reload_hid_profiles()) {
                    daemon_notify("OneFamily: HID Profile Reloaded");
                }
                usb_driver_reload_remap();
                kbm_reload();
                daemon_config_load(&g_daemon_config);
                bt_driver_refresh_settings();
            }
        }

        // Periodically check if configuration INI file was updated (every 2 s)
        if ((now_us - last_cfg_check_us) >= 2000000ULL) {
            last_cfg_check_us = now_us;
            daemon_config_check_reload(&g_daemon_config);
            vpad_check_user_rebind(g_daemon_config.mode);
        }

        // Smart sleep: skip redundant usleep when a high-polling USB xfer already paced the tick.
        // Speaker audio sends one 10 ms Opus frame per report, so poll at 1 kHz while it streams
        // to keep a steady 10 ms cadence instead of rounding up to 12 ms on a 4 ms loop.
        bool high_poll_usb = usb_driver_has_high_polling();
        bool fast_loop = high_poll_usb || kbm_in_use() || bt_driver_audio_active();
        uint64_t target_loop_us = fast_loop ? 1000ULL : 4000ULL;
        uint64_t elapsed_us = daemon_sys_time_us() - loop_start_us;
        if (!fast_loop && elapsed_us < target_loop_us) {
            daemon_sys_usleep((uint32_t)(target_loop_us - elapsed_us));
        } else if (fast_loop && elapsed_us < 500ULL) {
            daemon_sys_usleep((uint32_t)(target_loop_us - elapsed_us));
        }
    }

    daemon_log(LOG_LEVEL_INFO, "Shutting down OneFamily Daemon...");
    ble_search_shutdown();
    usb_pair_shutdown();
    bt_driver_shutdown();
    kbm_shutdown();
    usb_driver_shutdown();
    vpad_shutdown();
    daemon_log_close();

    return 0;
}
