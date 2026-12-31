/*
 * OneFamily DualSense Bluetooth Driver Subsystem
 *
 * Implements native wireless DualSense support via /dev/bt kernel allowlist patching,
 * 78-byte extended HID report 0x31 decoding, 3D gyro quaternion orientation,
 * touchpad coordinate remapping (1920x1080 -> 1920x942), and Bluetooth force feedback.
 */

#include "app_link.h"
#include "bt_driver.h"
#include "usb_driver.h"
#include "translator.h"
#include "daemon_syscalls.h"
#include "vpad.h"
#include "log.h"
#include "config.h"
#include "speaker_test_tone.h"
#include "onefamily_audio.h"
#include <string.h>
#include <stdio.h>

// Sony DualSense Identifiers
#define SONY_VID                 0x054C
#define SONY_DUALSENSE_PID       0x0CE6
#define SONY_DUALSENSE_EDGE_PID  0x0DF2

// Syscall Numbers for FreeBSD / Orbis OS
#define SYS_READ      3
#define SYS_WRITE     4
#define SYS_OPEN      5
#define SYS_CLOSE     6
#define SYS_KEXEC     11
#define SYS_SYNC      36
#define SYS_IOCTL     54
#define SYS_FSYNC     95
#define SYS_KQUEUE    362
#define SYS_KEVENT    363

static volatile bool s_bt_running = false;
static int s_bt_fd = -1;
static int s_bt_queue = -1;
static bool s_bt_registered = false;
static int s_bt_reg_count = 0;
static int s_bt_edge_reg_count = 0;
static bool s_bt_supported = false;
static uint32_t s_current_fw_bcd = 0x1250;
static uint32_t s_discovered_lock = 0;
static uint32_t s_discovered_unlock = 0;
static uint32_t s_derived_ctx_off = 0;   // bthid context found by resolve_bthid_context(), 0 = not found
static bool     s_ext_blocked = false;   // Extended (Experimental) crashed the console earlier

// DualSense IMU Calibration & 3D Motion Orientation State
typedef struct {
    float gyro_scale[3];
    float accel_scale[3];
    float accel_bias[3];
} DualSenseCalibration;

#define BT_INPUT_TIMEOUT_US 30000000ULL
#define BT_PAD_GRACE_US     600000000ULL

typedef struct {
    uint64_t address;         // Bluetooth MAC address (0 = free entry)
    int      vpad_slot;       // virtual pad slot index (0..3, or -1)
    bool     connected;       // reports currently arriving
    bool     extended_mode;   // true once 78-byte 0x31 reports are active
    uint64_t last_input_time; // timestamp of last report
    uint64_t away_since;      // timestamp when pad went silent during grace period
    uint64_t last_output_time;// timestamp of last sent output report (rumble / keep-alive)
    uint8_t  last_color[3];   // cached current lightbar color for keep-alive reports
    uint8_t  last_motor_large; // latest rumble values for audio reports / keep-alive
    uint8_t  last_motor_small;
    uint32_t reports_seen;
    uint32_t decode_drops;
    uint8_t  last_drop_len;
    uint8_t  last_drop_id;
    uint8_t  rumble_seq;      // sequence tag for output reports
    uint8_t  battery_pct;
    uint8_t  battery_status;
    uint32_t low_battery_samples;
    bool     low_battery_notified;
    bool     share_combo_active;
    bool     share_was_down;
    bool     share_hold_forwarded;
    uint64_t share_down_since_us;
    uint64_t share_tap_until_us;
    float    orientation[4];  // x, y, z, w
    uint64_t last_motion_time;
    DualSenseCalibration calibration;
    bool     calibration_valid;
    bool     calibration_requested;
    uint64_t last_calibration_attempt;
    OrbisPadData last_pad_data;
    uint8_t  last_raw_report[80];
    long     last_raw_len;
    bool     initialized_output;
    bool     capacity_patched;
    bool     capacity_unsupported;
    uint64_t last_capacity_attempt;
    uint32_t original_capacity;
    uint32_t output_errors;
    bool     output_unsupported;
    int      last_logged_battery_pct;
    uint8_t  last_logged_battery_status;
    uint8_t  last_ev_type;
    long     last_ioctl_rc;
    // Output and silence diagnostics (Issues #120, #125, #154), per connection
    uint32_t out_ok, out_busy, out_error;
    uint32_t last_out_rc;
    uint8_t  out_logged;
    uint8_t  silence_count;
    bool     silent;
    bool     silence_probed;
    bool     link_logged;
    uint64_t diag_start_us;   // start of this connection
    uint64_t pause_until_us;  // the reports may stop for a moment until this time (reconnection fix)
    uint64_t slot_retry_us;   // no virtual pad was available: next attempt
} BtDevice;

static BtDevice s_devices[BT_MAX_DEVICES];

static void bt_send_rumble_dev(BtDevice* dev, uint8_t large, uint8_t small, const uint8_t color[3]);
static int apply_controller_capacity(BtDevice* dev, int restore);
static void bt_log_link_state(BtDevice *dev, const char *when);

static void speaker_test_poll(uint64_t now_us);
static void dualsense_audio_poll(uint64_t now_us);
static void dualsense_audio_stop(const char *reason, bool restore_link);
static void dualsense_audio_shutdown(void);
static void disconnect_test_poll(uint64_t now_us);
static void pairing_test_poll(uint64_t now_us);
static void pairing_test_restore(void);
static void pairing_test_event(uint8_t type, uint64_t address);
static struct { // pairing fix and pairing test
    bool     active;      // the kernel jump is changed
    bool     again;       // the test was active before /dev/bt was opened again
    bool     automatic;   // turned on by OneFamily, not by the request file
    bool     tried;       // automatic fix already tried since Bluetooth started
    uint64_t pending_us;  // PAIR_PENDING_FILE was written at this time, 0 = not there
    uint32_t jump, from, to;
} s_refresh;
static void reconnect_fix_poll(uint64_t now_us);
static void reconnect_fix_restore(void);
static bool reconnect_fix_automatic(void);
static void reconnect_fix_connected(BtDevice *dev, uint64_t now_us);
static bool reconnect_fix_pause(const BtDevice *dev, uint64_t now_us);
static struct { // reconnection fix
    bool     active;      // the kernel code is changed
    bool     left;        // by a payload that did not stop cleanly: it stays until the console restarts
    bool     again;       // the test was active before /dev/bt was opened again
    bool     tried;       // already tried since Bluetooth started
    bool     skip;        // the console stopped with it: off until the next start of OneFamily
    bool     pending;     // RECON_PENDING_FILE is on disk
    bool     first;       // a DualSense connected with it for the first time
    uint64_t guard_us;    // the time without problems counts from here, 0 = no DualSense yet
} s_recon;

// Speaker test (Issue #154) in progress: address of the controller, 0 = none
static uint64_t s_spk_address = 0;
static uint64_t s_audio_address = 0;

static void bt_link_diag_reset(BtDevice *dev) {
    dev->reports_seen = 0;
    dev->out_ok = dev->out_busy = dev->out_error = 0;
    dev->last_out_rc = 0;
    dev->out_logged = dev->silence_count = 0;
    dev->silent = dev->silence_probed = dev->link_logged = false;
    dev->diag_start_us = daemon_sys_time_us();
}

// Counts output results and logs the first one and the first changes. 0x802F3707 means link busy.
static void bt_note_output(BtDevice *dev, uint32_t rc) {
    if (dev->address == s_audio_address) return;
    bool first = !dev->out_ok && !dev->out_busy && !dev->out_error;
    if (rc == 0) dev->out_ok++;
    else if (rc == 0x802F3707U) dev->out_busy++;
    else dev->out_error++;
    if ((first || rc != dev->last_out_rc) && dev->out_logged < 10 && dev->address != s_spk_address) {
        dev->out_logged++;
        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): output result 0x%08X (ok=%u, busy=%u, error=%u)",
                   (unsigned long long)dev->address, rc, dev->out_ok, dev->out_busy, dev->out_error);
    }
    dev->last_out_rc = rc;
}

// Some connections deliver two input reports and then nothing (Issues #120, #125). Record the state of the
// link, and ask for the calibration once more: an answer shows that the control channel still works.
static void bt_check_silence(BtDevice *dev, uint64_t now_us) {
    if (!dev->address || !dev->connected) return;
    if (dev->diag_start_us == 0) dev->diag_start_us = now_us;
    if (!dev->link_logged && now_us >= dev->diag_start_us + 2000000ULL) {
        dev->link_logged = true;
        bt_log_link_state(dev, "2 s after connecting"); // to compare working and silent connections
    }
    if (now_us < dev->last_input_time + 3000000ULL) {
        dev->silent = false;
        return;
    }
    if (dev->silent || dev->silence_count >= 5) return;
    dev->silent = true;
    dev->silence_count++;
    bool probe = dev->capacity_patched && dev->reports_seen < 10 && !dev->silence_probed;
    daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): no input for 3 s (reports=%u, last_ev=0x%02X, read_rc=0x%lX, ext=%d, "
               "output ok=%u busy=%u error=%u last=0x%08X, calibration=%d%s)",
               (unsigned long long)dev->address, dev->reports_seen, dev->last_ev_type, dev->last_ioctl_rc,
               dev->extended_mode, dev->out_ok, dev->out_busy, dev->out_error, dev->last_out_rc,
               dev->calibration_valid, probe ? ", asking again" : "");
    bt_log_link_state(dev, "silent");
    if (probe) {
        dev->silence_probed = true;
        dev->calibration_requested = false;
    }
}

static void bt_device_init_entry(BtDevice *dev) {
    if (!dev) return;
    memset(dev, 0, sizeof(*dev));
    dev->vpad_slot = -1;
    dev->battery_pct = 100;
    dev->last_logged_battery_pct = -1;
    dev->orientation[3] = 1.0f;
    dev->last_color[0] = 0;
    dev->last_color[1] = 112;
    dev->last_color[2] = 209; // Default PlayStation Blue
    dev->last_pad_data.leftStick.x = 128;
    dev->last_pad_data.leftStick.y = 128;
    dev->last_pad_data.rightStick.x = 128;
    dev->last_pad_data.rightStick.y = 128;
    dev->last_pad_data.quat.w = 1.0f;
    // In Sony ScePadData: offset 0x20 ('vel') = acceleration, offset 0x2C ('acell') = angularVelocity
    dev->last_pad_data.vel.x = 0.0f;
    dev->last_pad_data.vel.y = 0.0f;
    dev->last_pad_data.vel.z = 1.0f;
    dev->last_pad_data.acell.x = 0.0f;
    dev->last_pad_data.acell.y = 0.0f;
    dev->last_pad_data.acell.z = 0.0f;
    dev->last_pad_data.connected = 1;
    for (int a = 0; a < 3; ++a) {
        dev->calibration.gyro_scale[a] = (2000.0f * 0.01745329252f) / 32768.0f;
        dev->calibration.accel_scale[a] = 1.0f / 8192.0f;
        dev->calibration.accel_bias[a] = 0.0f;
    }
}

static void bt_devices_reset(void) {
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        bt_device_init_entry(&s_devices[i]);
    }
}

static void bt_dev_release(BtDevice *dev) {
    if (!dev) return;
    if (dev->capacity_patched && dev->original_capacity != 0) {
        apply_controller_capacity(dev, 1);
    }
    if (dev->vpad_slot >= 0) {
        vpad_slot_close(dev->vpad_slot);
    }
    bt_device_init_entry(dev);
}

static void bt_dev_mark_away(BtDevice *dev, uint64_t now) {
    if (!dev) return;
    dev->connected = false;
    dev->away_since = now;
    dev->share_combo_active = false;
    dev->share_was_down = false;
    dev->share_hold_forwarded = false;
    dev->share_tap_until_us = 0;

    if (dev->vpad_slot >= 0) {
        OrbisPadData neutral;
        memset(&neutral, 0, sizeof(neutral));
        neutral.leftStick.x = 128;
        neutral.leftStick.y = 128;
        neutral.rightStick.x = 128;
        neutral.rightStick.y = 128;
        vpad_send_data_slot(dev->vpad_slot, &neutral);
    }
}

static BtDevice* bt_dev_find(uint64_t address) {
    if (!address) return NULL;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].address == address) return &s_devices[i];
    }
    return NULL;
}

static BtDevice* bt_dev_acquire(uint64_t address) {
    BtDevice *dev = bt_dev_find(address);
    if (dev) return dev;
    if (!address) return NULL;

    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].address == 0) {
            bt_device_init_entry(&s_devices[i]);
            s_devices[i].address = address;
            s_devices[i].last_input_time = daemon_sys_time_us();
            daemon_log(LOG_LEVEL_INFO, "DualSense BT: new device 0x%llX (entry %d)",
                       (unsigned long long)address, i);
            return &s_devices[i];
        }
    }

    BtDevice *oldest = NULL;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].away_since != 0) {
            if (!oldest || s_devices[i].away_since < oldest->away_since) {
                oldest = &s_devices[i];
            }
        }
    }
    if (oldest) {
        daemon_log(LOG_LEVEL_INFO,
                   "DualSense BT: all %d entries in use; reclaiming 0x%llX (Slot %d), away longest, for 0x%llX",
                   BT_MAX_DEVICES, (unsigned long long)oldest->address, oldest->vpad_slot,
                   (unsigned long long)address);
        bt_dev_release(oldest);
        return bt_dev_acquire(address);
    }

    daemon_log(LOG_LEVEL_WARN,
               "DualSense BT: all %d device entries in use and connected, ignoring address 0x%llX",
               BT_MAX_DEVICES, (unsigned long long)address);
    return NULL;
}

static long bt_register_pair(uint16_t vid, uint16_t pid, const char *what) {
    struct {
        uint16_t vendor;
        uint16_t product;
    } device = { vid, pid };
    long rc = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x8004622BUL, (long)&device);
    daemon_log(LOG_LEVEL_INFO, "register %s (%04X:%04X) = %ld", what, vid, pid, rc);
    return rc;
}

static long bt_unregister_pair(uint16_t vid, uint16_t pid) {
    struct {
        uint16_t vendor;
        uint16_t product;
    } device = { vid, pid };
    long rc = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x8004622CUL, (long)&device);
    daemon_log(LOG_LEVEL_INFO, "unregister (%04X:%04X) = %ld", vid, pid, rc);
    return rc;
}

// -------------------------------------------------------------
// CRC32 Calculation for DualSense Bluetooth Reports
// -------------------------------------------------------------

static inline uint32_t bt_crc_byte(uint32_t crc, uint8_t value) {
    crc ^= value;
    for (unsigned i = 0; i < 8; ++i) {
        crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return crc;
}

static uint32_t bt_calc_crc32(uint8_t prefix, const uint8_t* data, size_t len) {
    uint32_t crc = bt_crc_byte(0xFFFFFFFFU, prefix);
    for (size_t i = 0; i < len; ++i) {
        crc = bt_crc_byte(crc, data[i]);
    }
    return ~crc;
}

// -------------------------------------------------------------
// Kernel Allowlist Patching (Multi-Firmware Hybrid: Verified Table + Safe AOB SigScan)
// -------------------------------------------------------------

struct PatchRequest {
    int restore;
    uint32_t fw_version;             // BCD (e.g. 0x1250, 0x1100, 0x0900, 0x1352)
    int is_dynamic;                  // Output: 0 for static table, 1 for dynamic resolution
    int detail_code;                 // Output: internal diagnostic code
    uint32_t pair_count;             // Output: number of pairs patched (5 or 6)
    uint32_t n_vid_found;
    uint32_t n_pid_found;
    uint32_t discovered_vids[8];
    uint32_t discovered_pids[8];
    uint32_t discovered_offsets[12]; // Output: Discovered offsets for future static tables (up to 6 pairs)
    uint32_t discovered_lock;        // Output: Discovered lock offset
    uint32_t discovered_unlock;      // Output: Discovered unlock offset
};

struct PatchArgs {
    void* function;
    struct PatchRequest* request;
};

// -------------------------------------------------------------
// Dynamic AOB Scanner Cache
// -------------------------------------------------------------
static uint32_t s_dyn_offsets[12];
static uint32_t s_dyn_offsets_count = 0;
static bool     s_dyn_offsets_valid = false;

// Helper: Check if p points to a CMP immediate operand
static inline bool aob_is_cmp_imm(const uint8_t* p) {
    uint8_t b1 = p[-1];
    uint8_t b2 = p[-2];
    uint8_t b3 = p[-3];
    // 3D id (CMP eax, id)
    if (b1 == 0x3D) return true;
    // 81 /7 id (CMP r/m32, id) -> ModR/M byte has reg field == 7 ((b >> 3) & 7 == 7)
    if (b2 == 0x81 && ((b1 >> 3) & 7) == 7) return true;
    if (b3 == 0x81 && ((b2 >> 3) & 7) == 7) return true;
    return false;
}

#define AOB_SAFE_SCAN_START 0x004E0000UL
#define AOB_SAFE_SCAN_END   0x00660000UL

static int aob_scan_allowlist_pair(uint64_t base, uint32_t target_vid, uint32_t target_pid, bool strict_match,
                                   uint32_t out_offsets[12], uint32_t* out_count, uint32_t* out_lock, uint32_t* out_unlock,
                                   struct PatchRequest* req) {
    uint32_t raw_vids[24];
    uint32_t vids[8];
    uint32_t pids[16];
    int n_raw_vid = 0, n_vid = 0, n_pid = 0;

    // 1. VID Phase: Scan safe kernel window for CMP imm32 == target_vid
    for (uint64_t a = base + AOB_SAFE_SCAN_START; a + 4 <= base + AOB_SAFE_SCAN_END; ++a) {
        if (*(const volatile uint32_t*)a == target_vid) {
            if (aob_is_cmp_imm((const uint8_t*)a)) {
                if (n_raw_vid < 24) raw_vids[n_raw_vid++] = (uint32_t)(a - base);
            }
        }
    }

    // Locate the 5-VID bthid allowlist cluster (spanning ~0x4A65 bytes, <= 0x8000 bytes).
    // On FW 12.00..14.02 an isolated 0x044F comparison exists ~85 KB earlier at 0x59xxxx;
    // selecting the compact 5-VID cluster skips any isolated pre/post false positives.
    int cluster_start = -1;
    for (int s = 0; s + 4 < n_raw_vid; ++s) {
        uint32_t span = raw_vids[s + 4] - raw_vids[s];
        uint32_t d01  = raw_vids[s + 1] - raw_vids[s];
        if (span <= 0x8000UL && d01 >= 0x400UL && d01 <= 0x1000UL) {
            cluster_start = s;
            break;
        }
    }

    if (cluster_start >= 0) {
        for (int i = 0; i < 5; ++i) {
            vids[i] = raw_vids[cluster_start + i];
        }
        n_vid = 5;
    } else if (strict_match) {
        return 0x310;
    } else {
        for (int i = 0; i < n_raw_vid && i < 8; ++i) {
            vids[i] = raw_vids[i];
        }
        n_vid = (n_raw_vid < 8) ? n_raw_vid : 8;
    }

    if (req) {
        req->n_vid_found = n_vid;
        for (int i = 0; i < n_vid && i < 8; ++i) req->discovered_vids[i] = vids[i];
    }

    // Accept 5 or 6 VIDs
    if (n_vid < 5 || n_vid > 6) {
        return 0x310 + n_vid; // Unexpected VID count
    }

    // 2. PID Phase: Search inside the cluster window around the detected VIDs.
    // In Orbis OS bthid, all VIDs and PIDs reside within a compact span.
    uint64_t pid_win_start = (base + vids[0] > 0x800) ? (base + vids[0] - 0x800) : (base + vids[0]);
    uint64_t pid_win_end   = base + vids[n_vid - 1] + 0x8000;
    if (pid_win_end > base + AOB_SAFE_SCAN_END) pid_win_end = base + AOB_SAFE_SCAN_END;

    for (uint64_t a = pid_win_start; a + 4 <= pid_win_end; ++a) {
        if (*(const volatile uint32_t*)a == target_pid) {
            if (aob_is_cmp_imm((const uint8_t*)a)) {
                if (n_pid < 16) pids[n_pid++] = (uint32_t)(a - base);
            }
        }
    }

    if (req) {
        req->n_pid_found = (uint32_t)(n_pid < 8 ? n_pid : 8);
        for (int i = 0; i < n_pid && i < 8; ++i) req->discovered_pids[i] = pids[i];
    }

    if (n_pid < 5) {
        return 0x320 + n_pid; // Expected at least 5 companion PIDs
    }

    // 3. Structural Delta Matching: assign each VID to its architectural companion PID
    // Sony compiler produces invariant deltas across PS4 kernels:
    // Pair 0: +0x30, Pair 1: +0x33, Pair 2: +0xBF2, Pair 3: +0x4E1, Pair 4: +0x4F3
    static const uint32_t s_arch_deltas[5] = { 0x30, 0x33, 0xBF2, 0x4E1, 0x4F3 };
    bool pid_used[16] = {false};
    uint32_t pairs = 0;

    for (int i = 0; i < n_vid && pairs < 5; ++i) {
        uint32_t v = vids[i];
        int best_idx = -1;

        // Pass A: Exact architectural delta match (within +- 16 bytes for padding)
        if (i < 5) {
            uint32_t target = v + s_arch_deltas[i];
            for (int j = 0; j < n_pid; ++j) {
                if (pid_used[j]) continue;
                uint32_t p = pids[j];
                uint32_t diff = (p > target) ? (p - target) : (target - p);
                if (diff <= 16) {
                    best_idx = j;
                    break;
                }
            }
        }

        // Pass B Fallback: Prefer forward PID within 4096 bytes (skipped in strict mode)
        if (best_idx < 0 && !strict_match) {
            uint32_t best_dist = 0xFFFFFFFFU;
            for (int j = 0; j < n_pid; ++j) {
                if (pid_used[j]) continue;
                uint32_t p = pids[j];
                if (p > v && (p - v) < 4096) {
                    uint32_t dist = p - v;
                    if (dist < best_dist) {
                        best_dist = dist;
                        best_idx = j;
                    }
                }
            }
        }

        // Pass C Fallback: Closest available overall (skipped in strict mode)
        if (best_idx < 0 && !strict_match) {
            uint32_t best_dist = 0xFFFFFFFFU;
            for (int j = 0; j < n_pid; ++j) {
                if (pid_used[j]) continue;
                uint32_t p = pids[j];
                uint32_t dist = (p > v) ? (p - v) : (v - p);
                if (dist < best_dist) {
                    best_dist = dist;
                    best_idx = j;
                }
            }
        }

        if (best_idx >= 0) {
            pid_used[best_idx] = true;
            out_offsets[2 * pairs]     = v;
            out_offsets[2 * pairs + 1] = pids[best_idx];
            ++pairs;
        }
    }

    if (pairs < 5) {
        return 0x330 + pairs;
    }

    *out_count = pairs;

    // 4. Resolve lock / unlock mutexes relative to the first VID anchor (12.50 delta = -0xA226 and -0xA1A6)
    int64_t delta = (int64_t)((base + vids[0]) - (base + 0x5B0DA6));
    uint64_t lock_cand   = (base + 0x5A6B80) + delta;
    uint64_t unlock_cand = (base + 0x5A6C00) + delta;

    if ((*(const volatile uint32_t*)lock_cand & 0x00FFFFFF) == 0x00E58948 ||
        *(const volatile uint8_t*)lock_cand == 0x55) {
        *out_lock   = (uint32_t)(lock_cand - base);
        *out_unlock = (uint32_t)(unlock_cand - base);
    } else {
        *out_lock   = 0;
        *out_unlock = 0;
    }

    return 0;
}

static int aob_find_allowlist_offsets(uint64_t base, uint32_t out_offsets[12], uint32_t* out_count, uint32_t* out_lock, uint32_t* out_unlock, struct PatchRequest* req) {
    // Primary scan: locate unpatched Thrustmaster 044F:1000 allowlist cluster
    int rc = aob_scan_allowlist_pair(base, 0x0000044FUL, 0x00001000UL, false,
                                     out_offsets, out_count, out_lock, out_unlock, req);
    if (rc == 0) {
        return 0;
    }

    // Secondary strict scan (Issues #131, #147): if the daemon was restarted without a console
    // reboot (e.g. after a previous session or Rest Mode), the 5 allowlist slots already contain
    // DualSense 054C:0CE6. Require exact compact 5-VID cluster + exact architectural deltas.
    struct PatchRequest tmp_req;
    memset(&tmp_req, 0, sizeof(tmp_req));
    int patched_rc = aob_scan_allowlist_pair(base, 0x0000054CUL, 0x00000CE6UL, true,
                                             out_offsets, out_count, out_lock, out_unlock, &tmp_req);
    if (patched_rc == 0) {
        if (req) {
            req->n_vid_found = tmp_req.n_vid_found;
            req->n_pid_found = tmp_req.n_pid_found;
            for (int i = 0; i < 8; ++i) {
                req->discovered_vids[i] = tmp_req.discovered_vids[i];
                req->discovered_pids[i] = tmp_req.discovered_pids[i];
            }
        }
        return 0;
    }

    return rc;
}

/**
 * Ring 0 Kernel Execution callback (invoked via syscall 11 / kexec)
 * Hybrid Multi-Firmware: Verified Table (12.50) + Safe Contextual AOB Scanner (Other FW)
 */
static int patch_allowlist(void* thread, struct PatchArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;

    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) {
        return 22; // EINVAL
    }

    struct PatchRequest* req = args->request;
    int restore = req->restore;
    if (restore != 0 && restore != 1) return 22;

    // Defense-in-depth: Never touch kernel memory or execute AOB scans on firmwares older than 9.00
    if (req->fw_version < 0x0900) {
        req->detail_code = 0x0505;
        return 22; // EINVAL
    }

    uint32_t lock_off = 0;
    uint32_t unlock_off = 0;
    uint32_t active_offsets[12];
    uint32_t total_offsets = 10;

    // Path 1: Verified Static Table (FW 12.50)
    if (req->fw_version == 0x1250) {
        if (*(volatile uint64_t*)(base + 0x5B6D00) != 0x56415741E5894855UL) {
            req->detail_code = 0x1250;
            return 22;
        }
        lock_off = 0x5A6B80;
        unlock_off = 0x5A6C00;
        const uint32_t static_1250[10] = {
            0x5B0DA6, 0x5B0DD6, 0x5B1616, 0x5B1649, 0x5B53D8,
            0x5B5FCA, 0x5B578D, 0x5B5C6E, 0x5B580B, 0x5B5CFE
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_1250[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 2: Verified Static Table (FW 11.00)
    else if (req->fw_version == 0x1100) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5A4206);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x1100;
            return 22;
        }
        lock_off = 0;
        unlock_off = 0;
        const uint32_t static_1100[10] = {
            0x5A4206, 0x5A4236, // Pair 0 (diff +0x30)
            0x5A4A76, 0x5A4AA9, // Pair 1 (diff +0x33)
            0x5A8838, 0x5A942A, // Pair 2 (diff +0xBF2)
            0x5A8BED, 0x5A90CE, // Pair 3 (diff +0x4E1)
            0x5A8C6B, 0x5A915E  // Pair 4 (diff +0x4F3)
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_1100[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 3: Verified Static Table (FW 9.00)
    else if (req->fw_version == 0x0900) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5A5E56);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x0900;
            return 22;
        }
        lock_off = 0;
        unlock_off = 0;
        const uint32_t static_0900[10] = {
            0x5A5E56, 0x5A5E86, // Pair 0 (diff +0x30)
            0x5A66C6, 0x5A66F9, // Pair 1 (diff +0x33)
            0x5AA498, 0x5AB08A, // Pair 2 (diff +0xBF2)
            0x5AA84D, 0x5AAD2E, // Pair 3 (diff +0x4E1)
            0x5AA8CB, 0x5AADBE  // Pair 4 (diff +0x4F3)
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_0900[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 4: Verified Static Table (FW 13.52)
    else if (req->fw_version == 0x1352) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5B1616);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x1352;
            return 22;
        }
        lock_off = 0;
        unlock_off = 0;
        const uint32_t static_1352[12] = {
            0x59C869, 0x59C8C0,
            0x5B1616, 0x5B1646,
            0x5B1E86, 0x5B1EB9,
            0x5B5C48, 0x5B64DE,
            0x5B5FFD, 0x5B656E,
            0x5B607B, 0x5B348A
        };
        for (int i = 0; i < 12; ++i) active_offsets[i] = static_1352[i];
        total_offsets = 12;
        req->is_dynamic = 0;
        req->pair_count = 6;
    }
    // Path 5: Verified Static Table (FW 13.02 - courtesy of @Pomashtain)
    else if (req->fw_version == 0x1302) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5B0DD6);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x1302;
            return 22;
        }
        lock_off = 0x5A6BB0;
        unlock_off = 0x5A6C30;
        const uint32_t static_1302[10] = {
            0x5B0DD6, 0x5B0E06,
            0x5B1646, 0x5B1679,
            0x5B5408, 0x5B5FFA,
            0x5B57BD, 0x5B5C9E,
            0x5B583B, 0x5B5D2E
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_1302[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 6: Verified Static Table (FW 13.50 - Issue #118)
    else if (req->fw_version == 0x1350) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5B1216);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x1350;
            return 22;
        }
        lock_off = 0x5A6FF0;
        unlock_off = 0x5A7070;
        const uint32_t static_1350[10] = {
            0x5B1216, 0x5B1246,
            0x5B1A86, 0x5B1AB9,
            0x5B5848, 0x5B643A,
            0x5B5BFD, 0x5B60DE,
            0x5B5C7B, 0x5B616E
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_1350[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 7: Verified Static Table (FW 14.00 - Issue #131)
    else if (req->fw_version == 0x1400) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5B18C6);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x1400;
            return 22;
        }
        lock_off = 0x5A76A0;
        unlock_off = 0x5A7720;
        const uint32_t static_1400[10] = {
            0x5B18C6, 0x5B18F6,
            0x5B2136, 0x5B2169,
            0x5B5EF8, 0x5B6AEA,
            0x5B62AD, 0x5B678E,
            0x5B632B, 0x5B681E
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_1400[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 8: Verified Static Table (FW 14.02 - Issues #124, #135, #138, #147)
    else if (req->fw_version == 0x1402) {
        uint32_t sig = *(volatile uint32_t*)(base + 0x5B1D46);
        if (sig != 0x0000044FUL && sig != 0x0000054CUL) {
            req->detail_code = 0x1402;
            return 22;
        }
        lock_off = 0x5A7B20;
        unlock_off = 0x5A7BA0;
        const uint32_t static_1402[10] = {
            0x5B1D46, 0x5B1D76,
            0x5B25B6, 0x5B25E9,
            0x5B6378, 0x5B6F6A,
            0x5B672D, 0x5B6C0E,
            0x5B67AB, 0x5B6C9E
        };
        for (int i = 0; i < 10; ++i) active_offsets[i] = static_1402[i];
        total_offsets = 10;
        req->is_dynamic = 0;
        req->pair_count = 5;
    }
    // Path 3: Safe Contextual AOB Scanner for unlisted firmwares (11.00, 9.00, 10.xx, etc.)
    else {
        // Path 2: Safe Contextual AOB Scanner for unlisted firmwares (13.52, 9.00, etc.)
        if (restore && s_dyn_offsets_valid) {
            total_offsets = s_dyn_offsets_count;
            for (uint32_t i = 0; i < total_offsets; ++i) active_offsets[i] = s_dyn_offsets[i];
            req->is_dynamic = 1;
            req->pair_count = total_offsets / 2;
        } else {
            uint32_t pair_count = 0;
            int aob_rc = aob_find_allowlist_offsets(base, active_offsets, &pair_count, &lock_off, &unlock_off, req);
            req->detail_code = aob_rc;
            if (aob_rc != 0) {
                return 45; // Safe abort: no memory touched, fallback cleanly to USB
            }
            total_offsets = pair_count * 2;
            for (uint32_t i = 0; i < total_offsets; ++i) s_dyn_offsets[i] = active_offsets[i];
            s_dyn_offsets_count = total_offsets;
            s_dyn_offsets_valid = true;
            req->is_dynamic = 1;
            req->pair_count = pair_count;
        }
    }

    for (uint32_t i = 0; i < total_offsets; ++i) req->discovered_offsets[i] = active_offsets[i];
    req->discovered_lock = lock_off;
    req->discovered_unlock = unlock_off;

    int (*lock)(void) = lock_off ? (void*)(base + lock_off) : NULL;
    int (*unlock)(int) = unlock_off ? (void*)(base + unlock_off) : NULL;

    if (lock) {
        int rc = lock();
        if (rc) return rc;
    }

    unsigned original_count = 0, patched_count = 0;
    for (unsigned i = 0; i < total_offsets; ++i) {
        uint32_t old_value = (i & 1) ? 0x1000 : 0x044F;
        uint32_t new_value = (i & 1) ? 0x0CE6 : 0x054C;
        uint32_t current = *(volatile uint32_t*)(base + active_offsets[i]);
        if (current == old_value) ++original_count;
        else if (current == new_value) ++patched_count;
        else {
            if (unlock) unlock(0);
            return 0x100 + (int)i;
        }
    }

    if (original_count && patched_count) {
        if (unlock) unlock(0);
        return 0x200 + (int)original_count;
    }

    if ((!restore && patched_count == total_offsets) || (restore && original_count == total_offsets)) {
        if (unlock) unlock(0);
        return 0;
    }

    uint64_t flags, cr0;
    __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
    uint64_t writable = cr0 & ~(1UL << 16);
    __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");

    for (unsigned i = 0; i < total_offsets; ++i) {
        uint32_t old_value = (i & 1) ? 0x1000 : 0x044F;
        uint32_t new_value = (i & 1) ? 0x0CE6 : 0x054C;
        *(volatile uint32_t*)(base + active_offsets[i]) = restore ? old_value : new_value;
    }

    __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    if (unlock) unlock(0);
    return 0;
}

// -------------------------------------------------------------
// bthid Context Resolver (Issues #107, #117, #128, #133, #149)
// -------------------------------------------------------------
// The allowlist function starts by looking up its link in the bthid context. On FW 9.00 (Issue #99):
//   VID0-0x43  48 8D 05 disp32   lea  ctx_global(%rip), %rax
//   VID0-0x34  48 8B 38          mov  (%rax), %rdi
//   VID0-0x31  E8 rel32          call lookup(ctx, 1, address)
// where VID0 is the first allowlist VID, which the daemon already locates on every firmware. The
// context global is therefore read from the instruction that uses it, never guessed or scanned for.
// This only reads kernel code, inside the window already covered by the allowlist scan.

#define CTX_FOUND_CODE     0x01  // lea / mov / call sequence, exactly once
#define CTX_FOUND_LOOKUP   0x02  // called function walks the known link array
#define CTX_FOUND_CAPACITY 0x04  // capacity field (link + 0x1574) used near the allowlist (informative)
#define CTX_FOUND_REQUIRED (CTX_FOUND_CODE | CTX_FOUND_LOOKUP)
#define CTX_CODE_WINDOW    0x80

struct ContextRequest {
    uint32_t anchor;       // first VID of the allowlist cluster
    uint32_t cluster_end;  // last VID of the allowlist cluster
    uint32_t ctx_off;      // Output: offset of the context global
    uint32_t lookup_off;   // Output: offset of the link lookup function
    uint32_t found;        // Output: CTX_FOUND_*
    uint8_t  code[CTX_CODE_WINDOW]; // Output: code before the anchor, for the log
};

struct ContextArgs {
    void* function;
    struct ContextRequest* request;
};

static inline uint32_t code_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int find_bthid_context(const uint8_t *base, struct ContextRequest *r) {
    r->ctx_off = r->lookup_off = r->found = 0;
    if (r->anchor < AOB_SAFE_SCAN_START + CTX_CODE_WINDOW || r->cluster_end < r->anchor ||
        r->cluster_end + 0x1000 > AOB_SAFE_SCAN_END) return 22;

    uint32_t start = r->anchor - CTX_CODE_WINDOW;
    for (uint32_t i = 0; i < CTX_CODE_WINDOW; ++i) r->code[i] = base[start + i];

    unsigned matches = 0;
    for (uint32_t lea = 0; lea + 0x30 <= CTX_CODE_WINDOW; ++lea) {
        const uint8_t *c = r->code;
        if (c[lea] != 0x48 || c[lea + 1] != 0x8D || c[lea + 2] != 0x05) continue;
        int64_t ctx = (int64_t)start + lea + 7 + (int32_t)code_u32(c + lea + 3);
        // The global lives in the kernel data segment and is a pointer
        if (ctx < 0x1800000 || ctx > 0x3000000 || (ctx & 7)) continue;

        for (uint32_t mov = lea + 7; mov <= lea + 0x18 && mov + 0x10 <= CTX_CODE_WINDOW; ++mov) {
            if (c[mov] != 0x48 || c[mov + 1] != 0x8B || c[mov + 2] != 0x38) continue;
            for (uint32_t call = mov + 3; call <= mov + 0xB; ++call) {
                if (c[call] != 0xE8) continue;
                int64_t lookup = (int64_t)start + call + 5 + (int32_t)code_u32(c + call + 1);
                if (lookup < (int64_t)AOB_SAFE_SCAN_START || lookup + 0x200 > (int64_t)AOB_SAFE_SCAN_END) continue;
                r->ctx_off = (uint32_t)ctx;
                r->lookup_off = (uint32_t)lookup;
                ++matches;
                break;
            }
            break;
        }
    }
    if (matches != 1) {
        r->ctx_off = r->lookup_off = 0;
        return 2;
    }
    r->found |= CTX_FOUND_CODE;

    // Link array: starts at 0x42A8, stride 0x1588, ends at 0x185A0, address at link + 0x30
    for (uint32_t i = 0; i < 0x180; ++i) {
        uint32_t v = code_u32(base + r->lookup_off + i);
        if (v == 0x1588 || v == 0x42A8 || v == 0x42D8 || v == 0x185A0) {
            r->found |= CTX_FOUND_LOOKUP;
            break;
        }
    }
    for (uint32_t a = r->anchor - 0x100; a + 4 <= r->cluster_end + 0x1000; ++a) {
        if (code_u32(base + a) == 0x1574) {
            r->found |= CTX_FOUND_CAPACITY;
            break;
        }
    }
    return 0;
}

static int read_bthid_context(void* thread, struct ContextArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    return find_bthid_context((const uint8_t*)base, args->request);
}

// Context offsets confirmed on real consoles (0 = none for this firmware)
static uint32_t verified_ctx_off(uint32_t fw_version) {
    switch (fw_version) {
        case 0x0900: return 0x2613DB0U;
        case 0x1250:
        case 0x1302:
        case 0x1304:
        case 0x1350:
        case 0x1352: return 0x2612550U;
        default:     return 0;
    }
}

static void resolve_bthid_context(const uint32_t *offsets, uint32_t pair_count, uint32_t fw_version) {
    struct ContextRequest req;
    memset(&req, 0, sizeof(req));
    s_derived_ctx_off = 0;

    // FW 13.52 lists an isolated comparison before the cluster: skip it like the allowlist scan does
    for (uint32_t i = 0; i + 4 < pair_count; ++i) {
        uint32_t d01 = offsets[2 * (i + 1)] - offsets[2 * i];
        if (d01 >= 0x400 && d01 <= 0x1000) {
            req.anchor = offsets[2 * i];
            req.cluster_end = offsets[2 * (i + 4)];
            break;
        }
    }
    if (!req.anchor) return;

    long rc = daemon_syscall(SYS_KEXEC, (long)read_bthid_context, (long)&req, 0);
    uint32_t verified = verified_ctx_off(fw_version);
    bool complete = (rc == 0 && (req.found & CTX_FOUND_REQUIRED) == CTX_FOUND_REQUIRED);
    daemon_log(LOG_LEVEL_INFO, "[FW 0x%04X] bthid context: rc=%ld, anchor=0x%06X, ctx=0x%07X, lookup=0x%06X, found=0x%X (%s)",
               fw_version, rc, req.anchor, req.ctx_off, req.lookup_off, req.found,
               !complete ? "not usable" :
               !verified ? "derived, not verified on this firmware" :
               verified == req.ctx_off ? "matches the verified offset" : "DIFFERS from the verified offset");
    if (complete) {
        s_derived_ctx_off = req.ctx_off;
    } else {
        for (uint32_t i = 0; i < CTX_CODE_WINDOW; i += 32) {
            char hex[65];
            for (uint32_t j = 0; j < 32; ++j) snprintf(hex + 2 * j, 3, "%02X", req.code[i + j]);
            daemon_log(LOG_LEVEL_INFO, "  code[-0x%02X] %s", CTX_CODE_WINDOW - i, hex);
        }
    }
}

// -------------------------------------------------------------
// bthid code export for development (Issue #154)
// -------------------------------------------------------------
// DualSense speaker audio needs Bluetooth output reports of 142..398 bytes. Before raising the link
// capacity above 78 bytes we must know how large the kernel buffers are. When the user creates
// BTHID_REQUEST_FILE, the kernel code window already covered by the allowlist scan is saved to a file
// once. Nothing is written to kernel memory.
#define BTHID_REQUEST_FILE "/data/onefamily/bthid.request"
#define BTHID_CHUNK        4096

struct CodeReadRequest {
    uint32_t offset;                  // inside AOB_SAFE_SCAN_START .. AOB_SAFE_SCAN_END
    uint8_t  data[BTHID_CHUNK];       // Output
};

struct CodeReadArgs {
    void* function;
    struct CodeReadRequest* request;
};

static int copy_code_chunk(const uint8_t *base, struct CodeReadRequest *r) {
    if (r->offset < AOB_SAFE_SCAN_START || r->offset > AOB_SAFE_SCAN_END - BTHID_CHUNK) return 22;
    for (uint32_t i = 0; i < BTHID_CHUNK; ++i) r->data[i] = ((const volatile uint8_t*)base)[r->offset + i];
    return 0;
}

static int read_code_chunk(void* thread, struct CodeReadArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    return copy_code_chunk((const uint8_t*)base, args->request);
}

static void export_bthid_code(uint32_t fw_version) {
    int fd = daemon_sys_open(BTHID_REQUEST_FILE, 0 /* O_RDONLY */, 0);
    if (fd < 0) return;
    daemon_sys_close(fd);
    daemon_sys_unlink(BTHID_REQUEST_FILE); // before reading: never repeated, whatever happens

    char path[64];
    snprintf(path, sizeof(path), "/data/onefamily/bthid_%04X.bin", fw_version);
    fd = daemon_sys_open(path, 0x0001 | 0x0200 | 0x0400, 0666);
    if (fd < 0) {
        daemon_log(LOG_LEVEL_WARN, "bthid export: cannot create %s", path);
        return;
    }
    static struct CodeReadRequest req; // written from Ring 0: its pages must already be resident
    bool ok = true;
    for (uint32_t off = AOB_SAFE_SCAN_START; ok && off < AOB_SAFE_SCAN_END; off += BTHID_CHUNK) {
        memset(&req, 0, sizeof(req));
        req.offset = off;
        ok = daemon_syscall(SYS_KEXEC, (long)read_code_chunk, (long)&req, 0) == 0 &&
             daemon_sys_write(fd, req.data, BTHID_CHUNK) == BTHID_CHUNK;
    }
    daemon_sys_close(fd);
    if (!ok) daemon_sys_unlink(path);
    daemon_log(LOG_LEVEL_INFO, "bthid export: %s %s (start=0x%06lX)", path, ok ? "saved" : "FAILED", AOB_SAFE_SCAN_START);
    daemon_notify(ok ? "OneFamily: bthid code saved to /data/onefamily" : "OneFamily: bthid export failed");
}

static int apply_kernel_allowlist_patch(int restore, uint32_t fw_version) {
    struct PatchRequest req;
    memset(&req, 0, sizeof(req));
    req.restore = restore;
    req.fw_version = fw_version;

    long ret = daemon_syscall(SYS_KEXEC, (long)patch_allowlist, (long)&req, 0);
    daemon_log(LOG_LEVEL_INFO, "DualSense BT Kernel Allowlist Patch (restore=%d, fw=0x%04X, dynamic=%d, detail=0x%X) = %ld",
               restore, fw_version, req.is_dynamic, req.detail_code, ret);

    if (req.n_vid_found > 0) {
        daemon_log(LOG_LEVEL_INFO, "[FW 0x%04X] AOB Scan detected %u VIDs and %u PIDs:", fw_version, req.n_vid_found, req.n_pid_found);
        for (uint32_t i = 0; i < req.n_vid_found && i < 8; ++i) {
            daemon_log(LOG_LEVEL_INFO, "  VID[%u] = 0x%06X", i, req.discovered_vids[i]);
        }
        for (uint32_t i = 0; i < req.n_pid_found && i < 8; ++i) {
            daemon_log(LOG_LEVEL_INFO, "  PID[%u] = 0x%06X", i, req.discovered_pids[i]);
        }
    }

    if (ret == 0 && !restore) {
        s_discovered_lock = req.discovered_lock;
        s_discovered_unlock = req.discovered_unlock;
        resolve_bthid_context(req.discovered_offsets, req.pair_count, fw_version);
    }

    if (ret == 0 && req.is_dynamic && !restore) {
        daemon_log(LOG_LEVEL_INFO, "[FW 0x%04X] Successfully paired and patched %u Pairs (%u Offsets) for DualSense Wireless Pairing:",
                   fw_version, req.pair_count, req.pair_count * 2);
        for (uint32_t i = 0; i < req.pair_count; ++i) {
            daemon_log(LOG_LEVEL_INFO, "  Pair[%u]: VID=0x%06X, PID=0x%06X",
                       i, req.discovered_offsets[2 * i], req.discovered_offsets[2 * i + 1]);
        }
        daemon_log(LOG_LEVEL_INFO, "  Lock/Unlock: lock=0x%06X, unlock=0x%06X",
                   req.discovered_lock, req.discovered_unlock);
    }
    return (int)ret;
}

// -------------------------------------------------------------
// Output Report Capacity Patch (Universal Link Capacity)
// -------------------------------------------------------------
// In Orbis OS bthid, the Thrustmaster 044F:1000 allowlist entry initializes the per-link
// output and input report capacity (link + 0x1574) to 22 bytes.
// Raising *capacity to 78 bytes allows extended 78-byte 0x31 input and output reports.
// If capacity cannot be patched on unmapped firmwares, the controller remains safely
// in 10-byte 0x01 report mode where it operates cleanly without exceeding 22 bytes.

#define BT_REPORT_CAPACITY 78
#define SPK_REPORT_SIZE    398

struct CapacityRequest {
    uint64_t address;
    uint32_t restore;
    uint32_t original;
    uint32_t lock_off;
    uint32_t unlock_off;
    uint32_t ctx_off;
    uint32_t target;    // 78, or SPK_REPORT_SIZE during the speaker test
};

struct CapacityArgs {
    void* function;
    struct CapacityRequest* request;
};

static int controller_capacity(void* thread, struct CapacityArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;

    struct CapacityRequest* r = args->request;
    if (!r->address || (r->address >> 48) || r->restore > 1 || !r->ctx_off ||
        (r->target != BT_REPORT_CAPACITY && r->target != SPK_REPORT_SIZE)) return 22;

    int (*lock)(void) = r->lock_off ? (void*)(base + r->lock_off) : NULL;
    int (*unlock)(int) = r->unlock_off ? (void*)(base + r->unlock_off) : NULL;

    uint64_t flags = 0;
    if (lock) {
        int rc = lock();
        if (rc) return rc;
    } else {
        __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    }

    int rc = 2; // Link not found

    // Verified context offset: 0x2613DB0 (FW 9.00) or 0x2612550 (FW 12.50..13.52).
    // Patch all matching link entries for r->address so a stale link entry from a prior
    // session never shadows a newly allocated link entry on reconnect (Issue #81).
    uint8_t* context = *(void**)(base + r->ctx_off);
    if (context && ((uint64_t)context >> 48) == 0xFFFF) {
        for (uint32_t offset = 0x42A8; offset < 0x185A0; offset += 0x1588) {
            uint8_t* link = context + offset;
            if (*(volatile uint64_t*)(link + 0x30) != r->address) continue;

            uint8_t* device = *(void**)(link + 0x638);
            if (!device || ((uint64_t)device >> 48) != 0xFFFF ||
                *(volatile uint16_t*)(device + 0x28) != 0x054C ||
                (*(volatile uint16_t*)(device + 0x2A) != 0x0CE6 &&
                 *(volatile uint16_t*)(device + 0x2A) != 0x0DF2)) {
                continue;
            }

            uint32_t* capacity = (void*)(link + 0x1574);
            if (*capacity != 22 && *capacity != 49 && *capacity != 78 && *capacity != SPK_REPORT_SIZE) {
                continue;
            }

            if (r->restore) {
                if (r->original == 22 || r->original == 49 || r->original == 78) {
                    *capacity = r->original;
                    rc = 0;
                }
            } else {
                if (r->original == 0 || *capacity == 22) {
                    r->original = *capacity;
                }
                *capacity = r->target;
                rc = 0;
            }
        }
    }

    if (unlock) {
        unlock(0);
    } else {
        __asm__ volatile("pushq %0; popfq" :: "r"(flags) : "memory", "cc");
    }
    return rc;
}

// Fast audio link switch for FW 9.00 (Issue #154): take the bthid mutex and send the HCI commands
// that the PS4's own DualShock 4 path uses. mode 0 = Exit Sniff (0x0804) + packet type 0x3c18;
// mode 1 = packet type 0x3318 + Sniff Mode (0x0803, 0x12/0x12/attempt 1/timeout 0).
struct AudioLinkModeRequest {
    uint64_t address;
    uint32_t mode;
    uint32_t ctx_off, lock_off, unlock_off;
    uint32_t hci_off, tpl2_off, tpl22_off, tpl22222_off;
    uint32_t rc;      // Output
    uint32_t handle;  // Output
};
struct AudioLinkModeArgs {
    void* function;
    struct AudioLinkModeRequest* request;
};
typedef long (*bthid_hci_send_fn)(void* ctx, uint32_t opcode, const char* tpl, ...);

static int dualsense_audio_mode_ring0(void* thread, struct AudioLinkModeArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct AudioLinkModeRequest* r = args->request;
    r->rc = 22;
    r->handle = 0;
    if (!r->address || (r->address >> 48) || r->mode > 1 || !r->ctx_off || !r->hci_off ||
        r->hci_off < 0x500000 || r->hci_off >= 0xcf0000 ||
        !r->tpl2_off || !r->tpl22_off || !r->tpl22222_off || (!!r->lock_off != !!r->unlock_off)) return 22;

    const volatile char* t2 = (const volatile char*)(base + r->tpl2_off);
    const volatile char* t22 = (const volatile char*)(base + r->tpl22_off);
    const volatile char* t22222 = (const volatile char*)(base + r->tpl22222_off);
    if (!(t2[0] == '2' && t2[1] == 0 && t22[0] == '2' && t22[1] == '2' && t22[2] == 0 &&
          t22222[0] == '2' && t22222[1] == '2' && t22222[2] == '2' && t22222[3] == '2' &&
          t22222[4] == '2' && t22222[5] == 0)) {
        r->rc = 3;
        return 0;
    }

    int (*lock)(void) = r->lock_off ? (void*)(base + r->lock_off) : NULL;
    int (*unlock)(int) = r->unlock_off ? (void*)(base + r->unlock_off) : NULL;
    uint64_t flags = 0;
    if (lock) {
        int lrc = lock();
        if (lrc) {
            r->rc = (uint32_t)lrc;
            return lrc;
        }
    } else {
        __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    }

    int ret = 0;
    uint8_t* ctx = *(uint8_t**)(base + r->ctx_off);
    if (!ctx || ((uint64_t)ctx >> 48) != 0xFFFF) {
        r->rc = 4;
        ret = 4;
        goto done;
    }
    uint8_t* found = NULL;
    uint16_t handle = 0;
    for (uint32_t offset = 0x42A8; offset < 0x185A0; offset += 0x1588) {
        uint8_t* link = ctx + offset;
        if (*(volatile uint64_t*)(link + 0x30) != r->address) continue;
        uint8_t* dev = *(uint8_t**)(link + 0x638);
        if (!dev || ((uint64_t)dev >> 48) != 0xFFFF) continue;
        if (*(volatile uint8_t*)(dev + 0x2f) != 2) continue;
        if (*(volatile uint16_t*)(dev + 0x28) != 0x054C) continue;
        uint16_t pid = *(volatile uint16_t*)(dev + 0x2a);
        if (pid != 0x0CE6 && pid != 0x0DF2) continue;
        handle = *(volatile uint16_t*)(link + 0x48);
        if (!handle) continue;
        found = link;
        break;
    }
    if (!found) {
        r->rc = 2;
        ret = 2;
        goto done;
    }
    r->handle = handle;
    bthid_hci_send_fn hci = (bthid_hci_send_fn)(base + r->hci_off);
    if (r->mode == 0) {
        (void)hci(ctx, 0x0804, (const char*)t2, (unsigned)handle);
        (void)hci(ctx, 0x040F, (const char*)t22, (unsigned)handle, 0x3C18u);
        *(volatile uint32_t*)(found + 0x1564) = 0x3C18u;
    } else {
        (void)hci(ctx, 0x040F, (const char*)t22, (unsigned)handle, 0x3318u);
        (void)hci(ctx, 0x0803, (const char*)t22222, (unsigned)handle, 0x12u, 0x12u, 1u, 0u);
        *(volatile uint32_t*)(found + 0x1564) = 0x3318u;
    }
    r->rc = 0;

done:
    if (unlock) unlock(0);
    else __asm__ volatile("pushq %0; popfq" :: "r"(flags) : "memory", "cc");
    return ret;
}

static int set_link_audio_mode(BtDevice* dev, bool fast) {
    if (!dev || !dev->address || s_current_fw_bcd != 0x0900) return -1;
    if (verified_ctx_off(s_current_fw_bcd) != 0x2613DB0u) return -1;
    static struct AudioLinkModeRequest req; // written from Ring 0
    memset(&req, 0, sizeof(req));
    req.address = dev->address;
    req.mode = fast ? 0u : 1u;
    req.ctx_off = 0x2613DB0u;
    // FW 9.00 static table has no lock offsets; these are the bthid mutex functions used by the timer dispatcher.
    req.lock_off = 0x5AFF70u;
    req.unlock_off = 0x5AFFF0u;
    req.hci_off = 0x5AB4D0u;
    req.tpl2_off = 0xAD5CC0u;
    req.tpl22_off = 0xAD5CC2u;
    req.tpl22222_off = 0xAD5CC5u;
    long rc = daemon_syscall(SYS_KEXEC, (long)dualsense_audio_mode_ring0, (long)&req, 0);
    if (rc != 0 || req.rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): audio link mode %s failed (rc=%ld req_rc=%u handle=0x%X)",
                   (unsigned long long)dev->address, fast ? "fast" : "normal", rc, req.rc, req.handle);
        return -1;
    }
    return 0;
}

// Read-only copy of the link fields checked by the kernel input path on FW 9.00 before a report reaches
// /dev/bt (analysis in Issue #154). Used only with a verified context offset.
struct LinkState {
    uint32_t flags;       // link + 0x18: bits 22/23 = allowlisted, bit 24 = output busy
    uint32_t state;       // link + 0x121C: two state bytes, the rest is informative
    uint64_t timestamp;   // link + 0x1220
    uint32_t request;     // link + 0x1570: last feature request type
    uint32_t capacity;    // link + 0x1574
};

struct LinkStateRequest {
    uint64_t address;
    uint32_t lock_off, unlock_off, ctx_off;
    uint32_t count;             // Output: links with this address
    struct LinkState links[2];  // Output
};

struct LinkStateArgs {
    void* function;
    struct LinkStateRequest* request;
};

static inline __attribute__((always_inline)) void copy_link_state(const uint8_t *context, struct LinkStateRequest *r) {
    for (uint32_t offset = 0x42A8; offset < 0x185A0; offset += 0x1588) {
        const uint8_t *link = context + offset;
        if (*(const volatile uint64_t*)(link + 0x30) != r->address) continue;
        if (r->count < 2) {
            struct LinkState *s = &r->links[r->count];
            s->flags = *(const volatile uint32_t*)(link + 0x18);
            s->state = *(const volatile uint32_t*)(link + 0x121C);
            s->timestamp = *(const volatile uint64_t*)(link + 0x1220);
            s->request = *(const volatile uint32_t*)(link + 0x1570);
            s->capacity = *(const volatile uint32_t*)(link + 0x1574);
        }
        r->count++;
    }
}

static int read_link_state(void* thread, struct LinkStateArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct LinkStateRequest* r = args->request;
    if (!r->address || !r->ctx_off || !r->lock_off != !r->unlock_off) return 22;

    // Same rule as controller_capacity: interrupts off where the lock address is not known (FW 9.00, 13.52)
    int (*lock)(void) = r->lock_off ? (void*)(base + r->lock_off) : NULL;
    int (*unlock)(int) = r->unlock_off ? (void*)(base + r->unlock_off) : NULL;
    uint64_t flags = 0;
    if (lock) {
        int rc = lock();
        if (rc) return rc;
    } else {
        __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    }
    const uint8_t* context = *(void**)(base + r->ctx_off);
    if (context && ((uint64_t)context >> 48) == 0xFFFF) copy_link_state(context, r);
    if (unlock) {
        unlock(0);
    } else {
        __asm__ volatile("pushq %0; popfq" :: "r"(flags) : "memory", "cc");
    }
    return r->count ? 0 : 2;
}

static void bt_log_link_state(BtDevice *dev, const char *when) {
    uint32_t ctx_off = verified_ctx_off(s_current_fw_bcd);
    if (!ctx_off) return;
    static struct LinkStateRequest req; // written from Ring 0
    memset(&req, 0, sizeof(req));
    req.address = dev->address;
    req.lock_off = s_discovered_lock;
    req.unlock_off = s_discovered_unlock;
    req.ctx_off = ctx_off;
    long rc = daemon_syscall(SYS_KEXEC, (long)read_link_state, (long)&req, 0);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): link state (%s): rc=%ld",
                   (unsigned long long)dev->address, when, rc);
    }
    for (uint32_t i = 0; rc == 0 && i < req.count && i < 2; ++i) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): link state (%s) %u/%u: flags=0x%08X, state=0x%08X, "
                   "time=0x%llX, request=0x%X, capacity=%u", (unsigned long long)dev->address, when, i + 1, req.count,
                   req.links[i].flags, req.links[i].state, (unsigned long long)req.links[i].timestamp,
                   req.links[i].request, req.links[i].capacity);
    }
}

// Crash guard for Extended (Experimental): a marker is on disk from before the first kernel write until
// the console has survived for a while. If it is still there at the next start, the console crashed and
// the mode stays off until the user selects it again.
#define EXT_PENDING_FILE   "/data/onefamily/extended.pending"
#define EXT_BLOCKED_FILE   "/data/onefamily/extended.blocked"
#define EXT_GUARD_US       30000000ULL

static bool     s_ext_armed = false;
static bool     s_ext_succeeded = false;
static bool     s_ext_proven = false;
static uint64_t s_ext_last_attempt_us = 0;

static bool ext_write_marker(const char *path) {
    int fd = daemon_sys_open(path, 0x0001 | 0x0200 | 0x0400, 0666);
    if (fd < 0) return false;
    bool ok = (daemon_sys_write(fd, "1\n", 2) == 2);
    if (daemon_syscall(SYS_FSYNC, (long)fd, 0L, 0L) != 0) ok = false;
    daemon_sys_close(fd);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    return ok;
}

static bool ext_marker_exists(const char *path) {
    int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) return false;
    daemon_sys_close(fd);
    return true;
}

static bool experimental_extended_enabled(void) {
    return g_daemon_config.dualsense_bt_mode == 2 && !s_ext_blocked;
}

static bool ext_guard_arm(void) {
    if (s_ext_proven) return true;
    if (!s_ext_armed) {
        if (!ext_write_marker(EXT_PENDING_FILE)) {
            daemon_log(LOG_LEVEL_WARN, "DualSense BT: crash guard not writable, Extended (Experimental) stays off");
            daemon_sys_unlink(EXT_PENDING_FILE);
            return false;
        }
        s_ext_armed = true;
        s_ext_succeeded = false;
        daemon_log(LOG_LEVEL_INFO, "DualSense BT: trying Extended (Experimental) with derived context 0x%07X", s_derived_ctx_off);
    }
    s_ext_last_attempt_us = daemon_sys_time_us();
    return true;
}

static void ext_guard_poll(uint64_t now_us) {
    if (!s_ext_armed || now_us - s_ext_last_attempt_us < EXT_GUARD_US) return;
    daemon_sys_unlink(EXT_PENDING_FILE);
    s_ext_armed = false;
    if (s_ext_succeeded) {
        s_ext_proven = true;
        daemon_log(LOG_LEVEL_INFO, "DualSense BT: Extended (Experimental) stable on FW 0x%04X with context 0x%07X",
                   s_current_fw_bcd, s_derived_ctx_off);
    }
}

// Called at start and whenever the settings change
static void ext_guard_refresh(void) {
    static bool s_checked = false;
    if (!s_checked) {
        s_checked = true;
        if (ext_marker_exists(EXT_PENDING_FILE)) {
            ext_write_marker(EXT_BLOCKED_FILE);
            daemon_sys_unlink(EXT_PENDING_FILE);
            daemon_log(LOG_LEVEL_WARN, "DualSense BT: the console stopped while trying Extended (Experimental), using Safe Mode");
            if (g_daemon_config.dualsense_bt_mode == 2) {
                daemon_notify("OneFamily: Extended (Experimental) disabled after a crash");
            }
        }
        s_ext_blocked = ext_marker_exists(EXT_BLOCKED_FILE);
    }
    if (s_ext_blocked && g_daemon_config.dualsense_bt_mode != 2) {
        daemon_sys_unlink(EXT_BLOCKED_FILE);
        s_ext_blocked = false;
    }
}

static int apply_controller_capacity(BtDevice* dev, int restore) {
    if (!dev || !dev->address) return -1;
    // Strict Firmware Safe Gate (Issues #85, #86, #95, #99 & AGENTS.md Section 2.1):
    // Whitelist verified bthid context globals only (0x2613DB0 for FW 9.00, 0x2612550 for FW 12.50..13.52).
    // All other firmwares never dereference in Ring 0 and operate safely in 10-byte Report 0x01 mode,
    // unless the user opts in to Extended (Experimental) and the context was derived from kernel code.
    uint32_t ctx_off = verified_ctx_off(s_current_fw_bcd);
    if (!ctx_off) {
        if (!s_derived_ctx_off || (!restore && !experimental_extended_enabled())) return -1;
        ctx_off = s_derived_ctx_off;
        if (!restore && !ext_guard_arm()) return -1;
    }
    struct CapacityRequest req = {
        .address = dev->address,
        .restore = restore ? 1U : 0U,
        .original = restore ? dev->original_capacity : 0U,
        .lock_off = s_discovered_lock,
        .unlock_off = s_discovered_unlock,
        .ctx_off = ctx_off,
        .target = BT_REPORT_CAPACITY
    };
    long rc = daemon_syscall(SYS_KEXEC, (long)controller_capacity, (long)&req, 0);
    if (rc == 0) {
        if (!restore) {
            s_ext_succeeded = true;
            if (req.original != 78 || dev->original_capacity == 0) {
                dev->original_capacity = req.original;
            }
            dev->capacity_patched = true;
        } else {
            dev->capacity_patched = false;
        }
    }
    return (int)rc;
}

// -------------------------------------------------------------
// Helper Routines for IMU Calibration & Motion Processing
// -------------------------------------------------------------

static inline int16_t read_signed_le16(const uint8_t *data) {
    return (int16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

static int dualsense_calibration_bluetooth(const uint8_t *report, size_t length, DualSenseCalibration *calibration) {
    if (!report || !calibration || length != 41 || report[0] != 5) return -1;
    uint32_t crc = bt_calc_crc32(0xA3, report, 37);
    uint32_t expected = (uint32_t)report[37] | ((uint32_t)report[38] << 8) |
                        ((uint32_t)report[39] << 16) | ((uint32_t)report[40] << 24);
    if (crc != expected) return -2;

    int speed = (int)read_signed_le16(report + 19) + (int)read_signed_le16(report + 21);
    if (speed <= 0 || speed > 10000) return -3;

    DualSenseCalibration result;
    for (unsigned i = 0; i < 3; ++i) {
        int bias = read_signed_le16(report + 1 + i * 2);
        int plus = (int)read_signed_le16(report + 7 + i * 4) - bias;
        int minus = (int)read_signed_le16(report + 9 + i * 4) - bias;
        int denominator = (plus < 0 ? -plus : plus) + (minus < 0 ? -minus : minus);
        int accel_plus = read_signed_le16(report + 23 + i * 4);
        int accel_minus = read_signed_le16(report + 25 + i * 4);
        int range = accel_plus - accel_minus;
        if (!denominator || range <= 0) return -3;
        result.gyro_scale[i] = (float)speed * 0.01745329252f / (float)denominator;
        result.accel_scale[i] = 2.0f / (float)range;
        result.accel_bias[i] = (float)accel_plus - (float)range / 2.0f;
    }
    *calibration = result;
    return 0;
}

static inline float root_positive(float value) {
    if (value <= 0.0f) return 0.0f;
    float result = value > 1.0f ? value : 1.0f;
    for (unsigned i = 0; i < 12; ++i) {
        result = (result + value / result) * 0.5f;
    }
    return result;
}

int bt_driver_app_pads(AppLinkPad *pads, int count, int max) {
    uint64_t now = daemon_sys_time_us();
    for (int i = 0; i < BT_MAX_DEVICES && count < max; ++i) {
        const BtDevice *dev = &s_devices[i];
        if (!dev->address) continue;
        bool ext = dev->extended_mode || dev->capacity_patched;
        // Two reports and then nothing (Issues #120, #125). In Extended mode a working controller never stops
        // sending. In Safe mode it may just wait for a button. After 30 s the driver marks it as away, but the
        // link is still there: keep showing the problem until the kernel reports the disconnection.
        bool nothing = dev->reports_seen < 10 && now >= dev->last_input_time + 3000000ULL;
        if (!dev->connected && !(ext && nothing && dev->away_since != 0 && dev->last_ev_type != 0x19)) continue;
        pads[count++] = (AppLinkPad){
            .slot = dev->vpad_slot, .type = "dualsense", .name = "DualSense", .vid = 0x054C, .pid = 0x0CE6, .bluetooth = true,
            .battery = dev->last_logged_battery_pct, .charging = dev->battery_status == 1, .extended = ext,
            .capacity_unsupported = dev->capacity_unsupported, .silent = !nothing ? 0 : ext ? 1 : 2,
            .motion = ext, .vibration = ext && !dev->output_unsupported,
        };
    }
    return count;
}

void bt_driver_get_firmware(uint32_t *bcd, int *experimental) {
    *bcd = s_current_fw_bcd;
    // 1 = Extended (Experimental) can be tried on this firmware, 2 = turned off after a crash
    *experimental = s_ext_blocked ? 2 : (s_derived_ctx_off != 0 && !verified_ctx_off(s_current_fw_bcd)) ? 1 : 0;
}

static void extended_sample(BtDevice* dev, OrbisPadData* ds4, const uint8_t* report, float dt) {
    if (!dev) return;
    const uint8_t* data = report + 2;

    // 1. Touchpad Multitouch (2 contact points)
    // Points start at data[32] (report[34])
    memset(&ds4->touch, 0, sizeof(ds4->touch));
    uint8_t contacts = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const uint8_t* point = data + 32 + (i * 4);
        bool active = !(point[0] & 0x80);
        if (!active) continue;

        uint8_t id = point[0] & 0x7F;
        uint16_t raw_x = (uint16_t)point[1] | (((uint16_t)(point[2] & 0x0F)) << 8);
        uint16_t raw_y = (uint16_t)(point[2] >> 4) | (((uint16_t)point[3]) << 4);

        uint16_t x = (raw_x < 1920) ? raw_x : 1919;
        // DualSense resolution is 1920x1080. DualShock 4 is 1920x942.
        uint16_t y = (raw_y < 1080) ? (uint16_t)(((uint32_t)raw_y * 942ULL) / 1080ULL) : 941;

        ds4->touch.touch[contacts].x = x;
        ds4->touch.touch[contacts].y = y;
        ds4->touch.touch[contacts].finger = id;
        contacts++;
    }
    ds4->touch.fingers = contacts;

    // 2. Gyroscope and Accelerometer (16-bit signed LE)
    int16_t raw_gyro[3];
    int16_t raw_accel[3];
    for (unsigned i = 0; i < 3; ++i) {
        raw_gyro[i]  = (int16_t)((uint16_t)data[15 + i * 2] | ((uint16_t)data[16 + i * 2] << 8));
        raw_accel[i] = (int16_t)((uint16_t)data[21 + i * 2] | ((uint16_t)data[22 + i * 2] << 8));
    }

    float omega[3];
    // In Sony ScePadData layout:
    // - offset 0x20 ('vel')   = acceleration in g (accelerometer)
    // - offset 0x2C ('acell') = angularVelocity in rad/s (gyroscope)
    ds4->acell.x = (float)raw_gyro[0] * dev->calibration.gyro_scale[0];
    ds4->acell.y = (float)raw_gyro[1] * dev->calibration.gyro_scale[1];
    ds4->acell.z = (float)raw_gyro[2] * dev->calibration.gyro_scale[2];
    omega[0] = ds4->acell.x;
    omega[1] = ds4->acell.y;
    omega[2] = ds4->acell.z;

    // Acceleration in g (Sony offset 0x20, OpenOrbis 'vel')
    ds4->vel.x = ((float)raw_accel[0] - dev->calibration.accel_bias[0]) * dev->calibration.accel_scale[0];
    ds4->vel.y = ((float)raw_accel[1] - dev->calibration.accel_bias[1]) * dev->calibration.accel_scale[1];
    ds4->vel.z = ((float)raw_accel[2] - dev->calibration.accel_bias[2]) * dev->calibration.accel_scale[2];

    // 3. 3D Orientation Quaternion Integration (Diram1x complementary filter)
    if (dt > 0.0f && dt <= 0.1f) {
        float x = dev->orientation[0];
        float y = dev->orientation[1];
        float z = dev->orientation[2];
        float w = dev->orientation[3];

        float magnitude = root_positive(ds4->vel.x * ds4->vel.x +
                                        ds4->vel.y * ds4->vel.y +
                                        ds4->vel.z * ds4->vel.z);
        if (magnitude > 0.8f && magnitude < 1.2f) {
            float ax = ds4->vel.x / magnitude;
            float ay = ds4->vel.y / magnitude;
            float az = ds4->vel.z / magnitude;
            float gx = 2.0f * (x * y + w * z);
            float gy = 1.0f - 2.0f * (x * x + z * z);
            float gz = 2.0f * (y * z - w * x);
            omega[0] += 2.0f * (ay * gz - az * gy);
            omega[1] += 2.0f * (az * gx - ax * gz);
            omega[2] += 2.0f * (ax * gy - ay * gx);
        }

        float half = dt * 0.5f;
        dev->orientation[0] += ( w * omega[0] + y * omega[2] - z * omega[1]) * half;
        dev->orientation[1] += ( w * omega[1] + z * omega[0] - x * omega[2]) * half;
        dev->orientation[2] += ( w * omega[2] + x * omega[1] - y * omega[0]) * half;
        dev->orientation[3] += (-x * omega[0] - y * omega[1] - z * omega[2]) * half;

        float norm = dev->orientation[0] * dev->orientation[0] +
                     dev->orientation[1] * dev->orientation[1] +
                     dev->orientation[2] * dev->orientation[2] +
                     dev->orientation[3] * dev->orientation[3];
        norm = root_positive(norm);
        if (norm > 0.0001f) {
            dev->orientation[0] /= norm;
            dev->orientation[1] /= norm;
            dev->orientation[2] /= norm;
            dev->orientation[3] /= norm;
        }
    }

    ds4->quat.x = dev->orientation[0];
    ds4->quat.y = dev->orientation[1];
    ds4->quat.z = dev->orientation[2];
    ds4->quat.w = dev->orientation[3];
}

// -------------------------------------------------------------
// Bluetooth Report 0x31 / 0x01 Decoder
// -------------------------------------------------------------

static void decode_dualsense_bt_report(BtDevice* dev, const uint8_t* report, size_t length) {
    static const uint32_t dpad_map[9] = {
        DS4_BUTTON_DPAD_UP,
        DS4_BUTTON_DPAD_UP | DS4_BUTTON_DPAD_RIGHT,
        DS4_BUTTON_DPAD_RIGHT,
        DS4_BUTTON_DPAD_DOWN | DS4_BUTTON_DPAD_RIGHT,
        DS4_BUTTON_DPAD_DOWN,
        DS4_BUTTON_DPAD_DOWN | DS4_BUTTON_DPAD_LEFT,
        DS4_BUTTON_DPAD_LEFT,
        DS4_BUTTON_DPAD_UP | DS4_BUTTON_DPAD_LEFT,
        0
    };

    if (!dev || !report) return;

    uint8_t simple[10] = {0};
    const uint8_t* data = NULL;

    dev->last_drop_len = (uint8_t)(length > 255 ? 255 : length);
    dev->last_drop_id = report[0];

    if (report[0] == 0x01 && length >= 9) {
        // Remap simple report to match 78-byte payload indices (Diram1x logic).
        // Issue #130: FW 14.00/14.02 can zero-pad report 0x01 to 78 bytes (res=80);
        // accept any length >= 9 so padded 0x01 packets are never dropped.
        for (unsigned i = 0; i < 4; ++i) simple[i] = report[i + 1];
        if (length >= 10) {
            simple[4] = report[8];       // L2 analog trigger
            simple[5] = report[9];       // R2 analog trigger
        } else {
            simple[4] = (report[6] & 0x04) ? 255 : 0; // L2 digital trigger fallback
            simple[5] = (report[6] & 0x08) ? 255 : 0; // R2 digital trigger fallback
        }
        simple[7] = report[5];       // D-Pad + Face buttons
        simple[8] = report[6];       // Bumpers, triggers, options, L3, R3
        simple[9] = report[7] & 3;   // PS and touchpad buttons
        data = simple;
        dev->extended_mode = false;
    } else if (length == 78 && report[0] == 0x31) {
        // Extended 78-byte Bluetooth report with CRC32
        uint32_t expected_crc = (uint32_t)report[74] |
                                ((uint32_t)report[75] << 8) |
                                ((uint32_t)report[76] << 16) |
                                ((uint32_t)report[77] << 24);
        uint32_t computed_crc = bt_calc_crc32(0xA1, report, 74);
        if (computed_crc != expected_crc) {
            if (dev->decode_drops < 5 || (dev->decode_drops % 250 == 0)) {
                daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): CRC mismatch on 0x31 (calc=0x%08X, exp=0x%08X, drops=%u)",
                           (unsigned long long)dev->address, computed_crc, expected_crc, dev->decode_drops);
            }
            dev->decode_drops++;
            return; // CRC mismatch: corrupted Bluetooth packet
        }
        data = report + 2; // Data payload begins at offset 2
        if (!dev->extended_mode) {
            dev->extended_mode = true;
        }
    } else {
        if (dev->decode_drops < 5 || (dev->decode_drops % 250 == 0)) {
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): unexpected packet (len=%zu, id=0x%02X, drops=%u)",
                       (unsigned long long)dev->address, length, report[0], dev->decode_drops);
        }
        dev->decode_drops++;
        return;
    }

    if (!data) return;

    unsigned direction = data[7] & 0x0F;
    if (direction > 8) {
        if (dev->decode_drops < 5 || (dev->decode_drops % 250 == 0)) {
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): invalid dpad direction=%u (drops=%u)",
                       (unsigned long long)dev->address, direction, dev->decode_drops);
        }
        dev->decode_drops++;
        return;
    }

    if (!dev->connected) {
        if (dev->vpad_slot >= 0) {
            // Reconnecting within grace period!
            uint64_t now_reconn = daemon_sys_time_us();
            bool long_away = (dev->away_since != 0 && (now_reconn - dev->away_since) > 120000000ULL);
            dev->connected = true;
            dev->away_since = 0;
            int slot_num = vpad_get_assigned_slot_num(dev->vpad_slot);
            if (long_away) {
                daemon_notify("OneFamily: DualSense (Player %d) Reconnected", slot_num);
            }
            daemon_log(LOG_LEVEL_INFO, "controller_reconnected: DualSense BT 0x%llX (Slot %d, Player %d)",
                       (unsigned long long)dev->address, dev->vpad_slot, slot_num);
            // The virtual pad was fed all the time and is still connected: no other scePadSetConnection(handle, 1). With it the
            // PS4 ignored the buttons in 5 reconnections out of 5, without it in none of 7, but later it did no harm in 9 more, so
            // it is not the whole explanation (@ezecernadas, Issue #120)
            dev->last_calibration_attempt = daemon_sys_time_us();
            reconnect_fix_connected(dev, dev->last_calibration_attempt);
            if (g_daemon_config.dualsense_bt_mode >= 1 && !dev->capacity_patched && !dev->capacity_unsupported) {
                if (apply_controller_capacity(dev, 0) == -1) {
                    dev->capacity_unsupported = true;
                }
            }
        } else {
            // New device connection
            uint64_t now_open = daemon_sys_time_us();
            if (now_open < dev->slot_retry_us) return;
            int open_rc = vpad_slot_open_dev(VPAD_SOURCE_BT, dev->address, &dev->vpad_slot);
            if (open_rc != 0 || dev->vpad_slot < 0) {
                if (open_rc != -16) {
                    daemon_log(LOG_LEVEL_WARN, "DualSense BT 0x%llX: no virtual pad slot available (rc=%d)",
                               (unsigned long long)dev->address, open_rc);
                    dev->slot_retry_us = now_open + 2500000ULL; // e.g. all virtual pads are taken
                }
                dev->vpad_slot = -1;
                return;
            }
            dev->connected = true;
            dev->away_since = 0;
            dev->last_calibration_attempt = daemon_sys_time_us();
            reconnect_fix_connected(dev, dev->last_calibration_attempt);
            int slot_num = vpad_get_assigned_slot_num(dev->vpad_slot);
            daemon_notify("OneFamily: DualSense Wireless (Player %d)", slot_num);
            daemon_log(LOG_LEVEL_INFO, "controller_connected: DualSense BT 0x%llX (Slot %d, Player %d)",
                       (unsigned long long)dev->address, dev->vpad_slot, slot_num);

            if (g_daemon_config.dualsense_bt_mode >= 1) {
                int cap_rc = apply_controller_capacity(dev, 0);
                dev->last_capacity_attempt = daemon_sys_time_us();
                if (cap_rc == 0) {
                    daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): kernel link capacity patched to 78 bytes (orig=%u)",
                               (unsigned long long)dev->address, dev->original_capacity);
                } else {
                    if (cap_rc == -1) {
                        dev->capacity_unsupported = true;
                    }
                    daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): kernel link capacity patch unavailable (rc=%d), operating in safe 10-byte report mode",
                               (unsigned long long)dev->address, cap_rc);
                }
            } else {
                dev->capacity_patched = false;
                daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): operating in safe 10-byte report mode (dualsense_bt_mode=0)",
                           (unsigned long long)dev->address);
            }
        }
        usb_driver_load_remap_for_bt();
    }

    uint64_t now_cap = daemon_sys_time_us();
    if (dev->connected && g_daemon_config.dualsense_bt_mode >= 1 &&
        !dev->capacity_patched && !dev->capacity_unsupported &&
        (dev->last_capacity_attempt == 0 || (now_cap - dev->last_capacity_attempt) >= 1000000ULL)) {
        dev->last_capacity_attempt = now_cap;
        int cap_rc = apply_controller_capacity(dev, 0);
        if (cap_rc == 0) {
            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): kernel link capacity re-patched to 78 bytes (orig=%u)",
                       (unsigned long long)dev->address, dev->original_capacity);
        } else if (cap_rc == -1) {
            dev->capacity_unsupported = true;
        }
    }

    dev->last_input_time = daemon_sys_time_us();

    OrbisPadData ds4;
    memset(&ds4, 0, sizeof(ds4));

    // Analog Sticks
    uint8_t lx = data[0];
    uint8_t ly = data[1];
    uint8_t rx = data[2];
    uint8_t ry = data[3];
    if (g_daemon_config.stick_deadzone > 0) {
        lx = translator_apply_deadzone(lx, g_daemon_config.stick_deadzone);
        ly = translator_apply_deadzone(ly, g_daemon_config.stick_deadzone);
        rx = translator_apply_deadzone(rx, g_daemon_config.stick_deadzone);
        ry = translator_apply_deadzone(ry, g_daemon_config.stick_deadzone);
    }
    ds4.leftStick.x  = lx;
    ds4.leftStick.y  = ly;
    ds4.rightStick.x = rx;
    ds4.rightStick.y = ry;

    // Analog Triggers
    if (g_daemon_config.swap_triggers_bumpers) {
        ds4.analogButtons.l2 = (data[8] & 0x01) ? 255 : 0;
        ds4.analogButtons.r2 = (data[8] & 0x02) ? 255 : 0;
    } else {
        ds4.analogButtons.l2 = data[4];
        ds4.analogButtons.r2 = data[5];
    }

    // D-Pad
    ds4.buttons = dpad_map[direction];

    // Face Buttons
    if (data[7] & 0x10) ds4.buttons |= DS4_BUTTON_SQUARE;
    if (data[7] & 0x20) ds4.buttons |= DS4_BUTTON_CROSS;
    if (data[7] & 0x40) ds4.buttons |= DS4_BUTTON_CIRCLE;
    if (data[7] & 0x80) ds4.buttons |= DS4_BUTTON_TRIANGLE;

    // Bumpers, Triggers & Stick Clicks
    if (g_daemon_config.swap_triggers_bumpers) {
        if (data[8] & 0x01) ds4.buttons |= DS4_BUTTON_L2;
        if (data[8] & 0x02) ds4.buttons |= DS4_BUTTON_R2;
        if ((data[8] & 0x04) || data[4] >= g_daemon_config.trigger_threshold) ds4.buttons |= DS4_BUTTON_L1;
        if ((data[8] & 0x08) || data[5] >= g_daemon_config.trigger_threshold) ds4.buttons |= DS4_BUTTON_R1;
    } else {
        if (data[8] & 0x01) ds4.buttons |= DS4_BUTTON_L1;
        if (data[8] & 0x02) ds4.buttons |= DS4_BUTTON_R1;
        if ((data[8] & 0x04) || data[4] >= g_daemon_config.trigger_threshold) ds4.buttons |= DS4_BUTTON_L2;
        if ((data[8] & 0x08) || data[5] >= g_daemon_config.trigger_threshold) ds4.buttons |= DS4_BUTTON_R2;
    }
    if (data[8] & 0x10) ds4.buttons |= DS4_BUTTON_SHARE;   // Create
    if (data[8] & 0x20) ds4.buttons |= DS4_BUTTON_OPTIONS; // Options
    if (data[8] & 0x40) ds4.buttons |= DS4_BUTTON_L3;
    if (data[8] & 0x80) ds4.buttons |= DS4_BUTTON_R3;

    // System Buttons
    if (data[9] & 0x01) {
        if (g_daemon_config.guide_action == CONFIG_GUIDE_TOUCHPAD) ds4.buttons |= DS4_BUTTON_TOUCHPAD;
        else if (g_daemon_config.guide_action == CONFIG_GUIDE_SHARE) ds4.buttons |= DS4_BUTTON_SHARE;
        else ds4.buttons |= DS4_BUTTON_PS;
    }
    if (data[9] & 0x02) ds4.buttons |= DS4_BUTTON_TOUCHPAD;

    // DualSense Mute Button (bit 2 of data[9])
    if (g_daemon_config.dualsense_mute_action == 1 && (data[9] & 0x04)) {
        ds4.buttons |= DS4_BUTTON_TOUCHPAD;
    }

    app_link_input(dev->vpad_slot, ds4.buttons & ~DS4_DPAD_MASK);

    // Apply per-controller custom button remap rules (054C_0CE6.ini / 054C_0DF2.ini)
    usb_driver_apply_bt_remap(&ds4);

    // Universal Shortcuts & Deferred Share / De-ghosting for DualSense BT (Issues #82, #83, #88, #89, #100)
    int combo_mod = g_daemon_config.touchpad_combo_modifier;
    uint16_t synth_touch_x = 0;
    uint16_t synth_touch_y = 0;
    bool synth_touch_active = false;
    uint64_t now_combo = dev->last_input_time;

    if (combo_mod == CONFIG_COMBO_MOD_DISABLED) {
        dev->share_combo_active = false;
        dev->share_was_down = false;
        dev->share_hold_forwarded = false;
        dev->share_tap_until_us = 0;
    } else {
        uint32_t mod_bit = (combo_mod == CONFIG_COMBO_MOD_L3) ? DS4_BUTTON_L3 : DS4_BUTTON_SHARE;
        bool mod_phys_down = (ds4.buttons & mod_bit) != 0;

        if (combo_mod == CONFIG_COMBO_MOD_SHARE) {
            if (mod_phys_down && !dev->share_was_down) {
                dev->share_was_down = true;
                dev->share_down_since_us = now_combo;
                dev->share_combo_active = false;
                dev->share_hold_forwarded = false;
                dev->share_tap_until_us = 0;
            } else if (!mod_phys_down && dev->share_was_down) {
                dev->share_was_down = false;
                if (!dev->share_combo_active && !dev->share_hold_forwarded) {
                    dev->share_tap_until_us = now_combo + 80000ULL;
                }
                dev->share_combo_active = false;
                dev->share_hold_forwarded = false;
            }
        } else {
            dev->share_was_down = false;
            dev->share_hold_forwarded = false;
            dev->share_tap_until_us = 0;
        }

        if (mod_phys_down) {
            bool eval_combos = (combo_mod == CONFIG_COMBO_MOD_L3) || !dev->share_hold_forwarded;
            bool combo_matched = false;
            if (eval_combos) {
                int rx_delta = (int)ds4.rightStick.x - 128;
                int ry_delta = (int)ds4.rightStick.y - 128;

                // 1. Modifier + Options -> Center Touchpad Click
                if (ds4.buttons & DS4_BUTTON_OPTIONS) {
                    ds4.buttons &= ~(mod_bit | DS4_BUTTON_OPTIONS);
                    ds4.buttons |= DS4_BUTTON_TOUCHPAD;
                    synth_touch_x = 960;
                    synth_touch_y = 470;
                    synth_touch_active = true;
                    combo_matched = true;
                }
                // 2. Modifier + D-Pad Up -> Center Touchpad Click
                else if (ds4.buttons & DS4_BUTTON_DPAD_UP) {
                    ds4.buttons &= ~(mod_bit | DS4_BUTTON_DPAD_UP);
                    ds4.buttons |= DS4_BUTTON_TOUCHPAD;
                    synth_touch_x = 960;
                    synth_touch_y = 470;
                    synth_touch_active = true;
                    combo_matched = true;
                }
                // 3. Modifier + L1 or D-Pad Left -> Left Touchpad Click (Issue #89)
                else if (ds4.buttons & (DS4_BUTTON_L1 | DS4_BUTTON_DPAD_LEFT)) {
                    ds4.buttons &= ~(mod_bit | DS4_BUTTON_L1 | DS4_BUTTON_DPAD_LEFT);
                    ds4.buttons |= DS4_BUTTON_TOUCHPAD;
                    synth_touch_x = 400;
                    synth_touch_y = 470;
                    synth_touch_active = true;
                    combo_matched = true;
                }
                // 4. Modifier + R1 or D-Pad Right -> Right Touchpad Click (Issue #89)
                else if (ds4.buttons & (DS4_BUTTON_R1 | DS4_BUTTON_DPAD_RIGHT)) {
                    ds4.buttons &= ~(mod_bit | DS4_BUTTON_R1 | DS4_BUTTON_DPAD_RIGHT);
                    ds4.buttons |= DS4_BUTTON_TOUCHPAD;
                    synth_touch_x = 1520;
                    synth_touch_y = 470;
                    synth_touch_active = true;
                    combo_matched = true;
                }
                // 5. Modifier + D-Pad Down -> PS Button
                else if (ds4.buttons & DS4_BUTTON_DPAD_DOWN) {
                    ds4.buttons &= ~(mod_bit | DS4_BUTTON_DPAD_DOWN);
                    ds4.buttons |= DS4_BUTTON_PS;
                    combo_matched = true;
                }
                // 6. Modifier + Right Stick -> Directional Capacitive Touchpad Swipe (Issues #82, #83, #88)
                else if (rx_delta > 45 || rx_delta < -45 || ry_delta > 45 || ry_delta < -45) {
                    ds4.buttons &= ~mod_bit;
                    ds4.rightStick.x = 128;
                    ds4.rightStick.y = 128;
                    uint32_t phase = (uint32_t)((dev->last_input_time / 1000ULL) % 180ULL);
                    int abs_rx = rx_delta < 0 ? -rx_delta : rx_delta;
                    int abs_ry = ry_delta < 0 ? -ry_delta : ry_delta;
                    if (abs_rx >= abs_ry) {
                        synth_touch_y = 470;
                        if (rx_delta > 0) {
                            synth_touch_x = (uint16_t)(360 + (phase * 1200) / 180);
                        } else {
                            synth_touch_x = (uint16_t)(1560 - (phase * 1200) / 180);
                        }
                    } else {
                        synth_touch_x = 960;
                        if (ry_delta > 0) {
                            synth_touch_y = (uint16_t)(170 + (phase * 600) / 180);
                        } else {
                            synth_touch_y = (uint16_t)(770 - (phase * 600) / 180);
                        }
                    }
                    synth_touch_active = true;
                    combo_matched = true;
                }
            }

            if (combo_matched) {
                dev->share_combo_active = true;
            } else if (dev->share_combo_active) {
                // Asynchronous release de-ghosting
                ds4.buttons &= ~mod_bit;
            } else if (combo_mod == CONFIG_COMBO_MOD_SHARE && !dev->share_hold_forwarded) {
                if ((now_combo - dev->share_down_since_us) >= 600000ULL) {
                    dev->share_hold_forwarded = true;
                } else {
                    ds4.buttons &= ~DS4_BUTTON_SHARE;
                }
            }
        } else {
            dev->share_combo_active = false;
            if (combo_mod == CONFIG_COMBO_MOD_SHARE && dev->share_tap_until_us != 0) {
                if (now_combo < dev->share_tap_until_us) {
                    ds4.buttons |= DS4_BUTTON_SHARE;
                } else {
                    dev->share_tap_until_us = 0;
                }
            }
        }
    }

    ds4.connected = 1;
    ds4.timestamp = dev->last_input_time;

    if (dev->extended_mode && length == 78) {
        // Battery status & level from report 0x31 (data[52])
        uint8_t raw_battery = data[52] & 0x0F;
        uint8_t battery_status = (data[52] >> 4) & 0x0F;
        uint8_t battery_pct = (battery_status == 2) ? 100 : (raw_battery < 10 ? (raw_battery * 10 + 5) : 100);

        dev->battery_pct = battery_pct;
        dev->battery_status = battery_status;

        // Debounced low-battery notification (Issue #78 & #73):
        // Require at least 20 consecutive discharging (status == 0) reports with battery_pct <= 15%
        // before emitting a single notification, and reset only when charging/full or >= 30%.
        if (battery_status == 0 && battery_pct > 0 && battery_pct <= 15) {
            if (dev->low_battery_samples < 1000) {
                dev->low_battery_samples++;
            }
            if (dev->low_battery_samples >= 20 && !dev->low_battery_notified) {
                dev->low_battery_notified = true;
                int slot_num = dev->vpad_slot >= 0 ? vpad_get_assigned_slot_num(dev->vpad_slot) : 1;
                daemon_notify("OneFamily: DualSense (Player %d) Low Battery (%d%%)", slot_num, battery_pct);
            }
        } else if (battery_status == 1 || battery_status == 2 || battery_pct >= 30) {
            dev->low_battery_samples = 0;
            dev->low_battery_notified = false;
        }

        bool batt_changed = ((int)battery_pct != dev->last_logged_battery_pct ||
                             battery_status != dev->last_logged_battery_status);
        if (batt_changed) {
            dev->last_logged_battery_pct = (int)battery_pct;
            dev->last_logged_battery_status = battery_status;
            daemon_log(LOG_LEVEL_INFO, "DualSense BT 0x%llX Battery: %d%% (status=%s)",
                       (unsigned long long)dev->address,
                       battery_pct,
                       battery_status == 1 ? "Charging" : (battery_status == 2 ? "Full" : "Discharging"));
        }

        float dt = 0.0f;
        if (dev->last_motion_time > 0 && dev->last_input_time > dev->last_motion_time) {
            dt = (float)(dev->last_input_time - dev->last_motion_time) / 1000000.0f;
        }
        dev->last_motion_time = dev->last_input_time;

        extended_sample(dev, &ds4, report, dt);
    } else {
        ds4.quat.w = 1.0f;
    }

    if (synth_touch_active && ds4.touch.fingers == 0) {
        ds4.touch.fingers = 1;
        ds4.touch.touch[0].finger = 1;
        ds4.touch.touch[0].x = synth_touch_x;
        ds4.touch.touch[0].y = synth_touch_y;
    }

    dev->last_pad_data = ds4;

    // Send translated controller packet to Virtual DualShock 4
    if (dev->vpad_slot >= 0) {
        vpad_send_data_slot(dev->vpad_slot, &ds4);
    }
}

static void bt_check_timeouts(void) {
    uint64_t now = daemon_sys_time_us();

    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (!dev->address) continue;

        // If already away, check if grace window expired
        if (dev->away_since != 0) {
            if (now - dev->away_since <= BT_PAD_GRACE_US) continue;

            int player = dev->vpad_slot >= 0 ? vpad_get_assigned_slot_num(dev->vpad_slot) : 0;
            daemon_log(LOG_LEVEL_INFO,
                       "controller_disconnected: DualSense BT 0x%llX grace window expired, releasing Slot %d (Player %d)",
                       (unsigned long long)dev->address, dev->vpad_slot, player);
            bt_dev_release(dev);
            daemon_notify("OneFamily: DualSense (Player %d) Disconnected", player);
            continue;
        }

        if (now - dev->last_input_time <= BT_INPUT_TIMEOUT_US) continue;

        if (!dev->connected) {
            daemon_log(LOG_LEVEL_INFO, "DualSense BT: dropping silent device 0x%llX (entry %d)",
                       (unsigned long long)dev->address, i);
            bt_dev_release(dev);
            continue;
        }

        // Just went quiet: mark away, hold pad/account, send neutral sample
        int player = dev->vpad_slot >= 0 ? vpad_get_assigned_slot_num(dev->vpad_slot) : 0;
        daemon_log(LOG_LEVEL_INFO,
                   "controller_away: DualSense BT 0x%llX quiet %llu ms, holding Slot %d (Player %d, last_ev=0x%02X, last_rc=%ld, ext=%d)",
                   (unsigned long long)dev->address,
                   (unsigned long long)((now - dev->last_input_time) / 1000ULL),
                   dev->vpad_slot, player, dev->last_ev_type, dev->last_ioctl_rc, dev->extended_mode ? 1 : 0);
        bt_dev_mark_away(dev, now);
    }
}

// -------------------------------------------------------------
// Non-Blocking Polling Step (250 Hz Daemon Loop)
// -------------------------------------------------------------

// /dev/bt may not be ready yet right after boot or Rest Mode. Without another attempt the DualSense would
// stay unusable until the daemon is restarted.
#define BT_RETRY_COUNT        20
#define BT_RETRY_INTERVAL_US  3000000ULL
static int      s_bt_retries_left = 0;
static uint64_t s_bt_retry_at_us = 0;
static uint64_t s_last_poll_step_us = 0;

static void bt_driver_reinit(void) {
    bool pairing_test = s_refresh.active && !s_refresh.automatic;
    bool reconnect_test = s_recon.active && !reconnect_fix_automatic();
    bt_driver_shutdown();
    s_refresh.again = pairing_test;
    s_recon.again = reconnect_test;
    bt_driver_init();
}

// Logs every kernel event except 0x1F (one per input report), to see what happens in a connection without input.
// In Issue #152 event 0x1A (interrupt channel ready) came twice there.
static void bt_log_event(const uint8_t event[16], uint64_t now_us) {
    static uint8_t  s_count[256];
    static uint64_t s_last_us[256];
    uint8_t type = event[0];
    if (type == 0x1F) return;
    if (type == 0x18 || type == 0x19) memset(s_count, 0, sizeof(s_count));
    else if (s_count[type] >= 8 && now_us - s_last_us[type] < (type == 0x20 ? 60000000ULL : 5000000ULL)) return;
    if (s_count[type] < 8) s_count[type]++;
    s_last_us[type] = now_us;
    char hex[33];
    for (int i = 0; i < 16; ++i) {
        hex[2 * i] = "0123456789ABCDEF"[event[i] >> 4];
        hex[2 * i + 1] = "0123456789ABCDEF"[event[i] & 15];
    }
    hex[32] = 0;
    daemon_log(LOG_LEVEL_INFO, "DualSense BT: event 0x%02X [%s]", type, hex);
}

void bt_driver_poll_step(void) {
    uint64_t now_us = daemon_sys_time_us();
    if (!s_bt_running || s_bt_fd < 0 || s_bt_queue < 0) {
        if (s_bt_retries_left <= 0 || now_us < s_bt_retry_at_us) return;
        int left = s_bt_retries_left - 1;
        daemon_log(LOG_LEVEL_INFO, "DualSense BT: trying to start again (%d attempts left)", left);
        s_last_poll_step_us = 0;
        if (bt_driver_init() != 0 && s_bt_retries_left > left) s_bt_retries_left = left;
        return;
    }

    if (s_last_poll_step_us != 0 && (now_us - s_last_poll_step_us) > 15000000ULL) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT: system resume from Rest Mode detected (gap=%llu ms) — reinitializing /dev/bt",
                   (unsigned long long)((now_us - s_last_poll_step_us) / 1000ULL));
        s_last_poll_step_us = now_us;
        bt_driver_reinit();
        return;
    }
    s_last_poll_step_us = now_us;

    ext_guard_poll(now_us);
    bt_check_timeouts();
    speaker_test_poll(now_us);
    dualsense_audio_poll(now_us);
    disconnect_test_poll(now_us);
    pairing_test_poll(now_us);
    reconnect_fix_poll(now_us); // after the pairing fix, which knows the place of its jump
    for (int i = 0; i < BT_MAX_DEVICES; ++i) bt_check_silence(&s_devices[i], now_us);

    // Feature Report 0x05 request for factory IMU calibration and 0x01 -> 0x31 extended mode switch
    // Strictly gated on dev->capacity_patched (AGENTS.md Section 2.1 & 2.3)
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (g_daemon_config.dualsense_bt_mode >= 1 && dev->connected && dev->address &&
            dev->capacity_patched && !dev->calibration_requested &&
            (now_us - dev->last_calibration_attempt >= 1000000ULL)) {
            dev->last_calibration_attempt = now_us;
            struct {
                uint64_t address;
                uint8_t  report_id;
                uint8_t  reserved[7];
            } feature = { dev->address, 5, {0} };
            long rc = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x8010622FUL, (long)&feature);
            if (rc == 0) {
                dev->calibration_requested = true;
                daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): requested IMU factory calibration (Feature Report 0x05)",
                           (unsigned long long)dev->address);
            }
        }
    }

    // Periodic Bluetooth output report keep-alive heartbeat (20ms after connect, then every 2500ms)
    // Strictly gated on devices where controller_capacity (78-byte output report size) is active.
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (g_daemon_config.dualsense_bt_mode >= 1 && dev->connected && dev->address && dev->capacity_patched && !dev->output_unsupported) {
            uint64_t interval = dev->initialized_output ? 2500000ULL : 20000ULL;
            if (now_us - dev->last_output_time >= interval) {
                bt_send_rumble_dev(dev, 0, 0, dev->last_color);
            }
        }
    }

    // Continuous Virtual DS4 keep-alive feed while connected or in grace period (matches Diram1x native.c & USB driver):
    // When DualSense is in 0x01 mode, momentarily idle, or holding its slot during away_since grace period,
    // keep feeding vpad_send_data_slot (rate-limited to 60 Hz when neutral) so SceMbus never drops the port.
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (dev->vpad_slot >= 0 && (dev->connected || dev->away_since != 0)) {
            if (!dev->connected || reconnect_fix_pause(dev, now_us) || (now_us - dev->last_input_time > 500000ULL)) {
                dev->last_pad_data.buttons = 0;
                dev->last_pad_data.leftStick.x = 128;
                dev->last_pad_data.leftStick.y = 128;
                dev->last_pad_data.rightStick.x = 128;
                dev->last_pad_data.rightStick.y = 128;
                dev->last_pad_data.analogButtons.l2 = 0;
                dev->last_pad_data.analogButtons.r2 = 0;
                memset(&dev->last_pad_data.touch, 0, sizeof(dev->last_pad_data.touch));
                dev->last_pad_data.acell.x = 0.0f;
                dev->last_pad_data.acell.y = 0.0f;
                dev->last_pad_data.acell.z = 0.0f;
                dev->last_pad_data.vel.x = 0.0f;
                dev->last_pad_data.vel.y = 0.0f;
                dev->last_pad_data.vel.z = 1.0f;
            }
            dev->last_pad_data.connected = 1;
            dev->last_pad_data.timestamp = now_us;

            if (dev->connected && g_daemon_config.touchpad_combo_modifier == CONFIG_COMBO_MOD_SHARE) {
                if (dev->share_tap_until_us != 0) {
                    if (now_us < dev->share_tap_until_us) {
                        dev->last_pad_data.buttons |= DS4_BUTTON_SHARE;
                    } else {
                        dev->share_tap_until_us = 0;
                        dev->last_pad_data.buttons &= ~DS4_BUTTON_SHARE;
                    }
                } else if (dev->share_was_down && !dev->share_combo_active) {
                    if (dev->share_hold_forwarded || (now_us - dev->share_down_since_us) >= 600000ULL) {
                        dev->share_hold_forwarded = true;
                        dev->last_pad_data.buttons |= DS4_BUTTON_SHARE;
                    }
                }
            }

            vpad_send_data_slot(dev->vpad_slot, &dev->last_pad_data);
        }
    }

    struct {
        long seconds;
        long nanoseconds;
    } timeout = { 0, 0 };

    struct {
        uint64_t ident;
        short    filter;
        uint16_t flags;
        uint32_t fflags;
        long     data;
        void*    udata;
    } event;

    long ready = daemon_sys_call6(SYS_KEVENT, s_bt_queue, 0, 0, (long)&event, 1, (long)&timeout);
    if (ready < 0 && ready != -4 /* -EINTR */) {
        daemon_log(LOG_LEVEL_WARN, "DualSense BT: kevent returned %ld — reinitializing /dev/bt after Rest Mode / reset", ready);
        bt_driver_reinit();
        return;
    }
    if (ready > 0) {
        uint8_t buffer[256];
        long count = daemon_sys_read(s_bt_fd, buffer, sizeof(buffer));
        if (count < 0 && count != -35 /* -EAGAIN */ && count != -4 /* -EINTR */) {
            daemon_log(LOG_LEVEL_WARN, "DualSense BT: /dev/bt read returned %ld — reinitializing Bluetooth subsystem", count);
            bt_driver_reinit();
            return;
        }
        if (count > 0 && count <= (long)sizeof(buffer)) {
            for (long pos = 0; pos + 16 <= count; pos += 16) {
                uint8_t ev_type = buffer[pos];
                bt_log_event(buffer + pos, now_us);
                if (ev_type < 0x18 || ev_type > 0x20) continue;

                uint64_t address = 0;
                for (unsigned i = 0; i < 8; ++i) {
                    address |= ((uint64_t)buffer[pos + 8 + i]) << (8 * i);
                }

                pairing_test_event(ev_type, address);
                if (ev_type == 0x18 || ev_type == 0x19) {
                    daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): kernel %s event (ev_type=0x%02X)",
                               (unsigned long long)address, ev_type == 0x19 ? "disconnect" : "connect", ev_type);
                    BtDevice *existing = bt_dev_find(address);
                    if (existing) {
                        existing->calibration_requested = false;
                        existing->extended_mode = false;
                        existing->initialized_output = false;
                        existing->capacity_patched = false;
                        existing->capacity_unsupported = false;
                        existing->last_capacity_attempt = 0;
                        existing->output_errors = 0;
                        existing->output_unsupported = false;
                        existing->last_raw_len = 0;
                        existing->last_ev_type = ev_type;
                        if (ev_type == 0x18) bt_link_diag_reset(existing);
                        if (ev_type == 0x19 && existing->connected) {
                            bt_dev_mark_away(existing, now_us);
                        }
                    }
                    if (ev_type == 0x19) {
                        continue;
                    }
                }

                for (int drain = 0; drain < 8; ++drain) {
                    uint8_t report[80];
                    memset(report, 0, sizeof(report));
                    struct {
                        uint64_t address;
                        void*    buffer;
                        uint64_t capacity;
                        uint64_t reserved;
                    } req = { address, report, sizeof(report), 0 };

                    long result = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x80206233UL, (long)&req);
                    if (result <= 0 || result > (long)sizeof(report)) {
                        BtDevice *cur = bt_dev_find(address);
                        if (cur) {
                            cur->last_ev_type = ev_type;
                            if (drain == 0) cur->last_ioctl_rc = result;
                        }
                        break;
                    }

                    BtDevice* dev = bt_dev_acquire(address);
                    if (!dev) break;
                    dev->last_ev_type = ev_type;
                    dev->last_ioctl_rc = result;

                    if (drain > 0 && result == dev->last_raw_len &&
                        memcmp(report, dev->last_raw_report, (size_t)result) == 0) {
                        break;
                    }
                    memcpy(dev->last_raw_report, report, (size_t)result);
                    dev->last_raw_len = result;

                    if (result == 43 && report[0] == 41 && report[2] == 5) {
                        int rc = dualsense_calibration_bluetooth(report + 2, 41, &dev->calibration);
                        if (rc == 0) {
                            dev->calibration_valid = true;
                            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): factory calibration loaded",
                                       (unsigned long long)address);
                        } else {
                            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): calibration decode failed (rc=%d)",
                                       (unsigned long long)address, rc);
                        }
                    } else if (result >= 2 && result <= 80 && report[0] + 2 == result &&
                               (report[1] == 0x1F || report[2] == 0x01 || report[2] == 0x31)) {
                        dev->reports_seen++;
                        if (dev->reports_seen <= 5) {
                            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): input packet #%u (res=%ld, id=0x%02X, len=%zu)",
                                       (unsigned long long)address, dev->reports_seen, result, (report + 2)[0], (size_t)(result - 2));
                        }
                        decode_dualsense_bt_report(dev, report + 2, (size_t)(result - 2));
                    } else {
                        static uint32_t s_kevent_drop_cnt = 0;
                        if (s_kevent_drop_cnt < 5 || (s_kevent_drop_cnt % 500 == 0)) {
                            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): kevent packet skipped (res=%ld, rep[0]=%u, rep[1]=0x%02X, rep[2]=0x%02X)",
                                       (unsigned long long)address, result, (unsigned)report[0], report[1], report[2]);
                        }
                        s_kevent_drop_cnt++;
                    }
                }
            }
        }
    }

    // Fallback poll (AGENTS.md Section 2.3 & Issue #74):
    // Directly check ioctl 0x80206233UL for any known device that has been quiet for >= 16ms,
    // even when another DualSense controller triggered kevent during this tick.
    now_us = daemon_sys_time_us();
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (!dev->address || (now_us - dev->last_input_time < 16000ULL)) continue;

        uint8_t report[80];
        memset(report, 0, sizeof(report));
        struct {
            uint64_t address;
            void*    buffer;
            uint64_t capacity;
            uint64_t reserved;
        } req = { dev->address, report, sizeof(report), 0 };

        long result = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x80206233UL, (long)&req);
        dev->last_ioctl_rc = result;
        if (result > 0 && result <= (long)sizeof(report)) {
            if (result != dev->last_raw_len || memcmp(report, dev->last_raw_report, (size_t)result) != 0) {
                memcpy(dev->last_raw_report, report, (size_t)result);
                dev->last_raw_len = result;
                if (result == 43 && report[0] == 41 && report[2] == 5) {
                    int rc = dualsense_calibration_bluetooth(report + 2, 41, &dev->calibration);
                    if (rc == 0) {
                        dev->calibration_valid = true;
                        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): factory calibration loaded",
                                   (unsigned long long)dev->address);
                    } else {
                        daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): calibration decode failed (rc=%d)",
                                   (unsigned long long)dev->address, rc);
                    }
                } else if (result >= 2 && result <= 80 && report[0] + 2 == result &&
                           (report[1] == 0x1F || report[2] == 0x01 || report[2] == 0x31)) {
                    dev->reports_seen++;
                    if (dev->reports_seen <= 5) {
                        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): input packet #%u (res=%ld, id=0x%02X, len=%zu)",
                                   (unsigned long long)dev->address, dev->reports_seen, result, (report + 2)[0], (size_t)(result - 2));
                    }
                    decode_dualsense_bt_report(dev, report + 2, (size_t)(result - 2));
                } else {
                    static uint32_t s_fallback_drop_cnt = 0;
                    if (s_fallback_drop_cnt < 5 || (s_fallback_drop_cnt % 500 == 0)) {
                        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): fallback packet skipped (res=%ld, rep[0]=%u, rep[1]=0x%02X, rep[2]=0x%02X)",
                                   (unsigned long long)dev->address, result, (unsigned)report[0], report[1], report[2]);
                    }
                    s_fallback_drop_cnt++;
                }
            }
        }
    }
}

// -------------------------------------------------------------
// Public Subsystem API
// -------------------------------------------------------------

static int bt_driver_start(void) {
    daemon_log(LOG_LEVEL_INFO, "Initializing DualSense Bluetooth Subsystem (up to %d controllers)...", BT_MAX_DEVICES);
    bt_devices_reset();
    ext_guard_refresh();

    // 1. Verify firmware version (sceKernelGetSystemSwVersion)
    struct {
        uint64_t size;
        char     text[28];
        uint32_t version;
    } sw_info = { .size = 40 };

    int (*get_sw_version)(void*) = NULL;
    int hKernel = daemon_kernel_get_handle();
    if (hKernel != 0) {
        daemon_sys_dlsym(hKernel, "sceKernelGetSystemSwVersion", (void**)&get_sw_version);
    }
    if (!get_sw_version) {
        daemon_syscall(591, 0x2001, (long)"sceKernelGetSystemSwVersion", (long)&get_sw_version);
    }

    if (get_sw_version) {
        int v_rc = get_sw_version(&sw_info);
        daemon_log(LOG_LEVEL_INFO, "resolve_version: rc=%d, firmware=0x%08X (%s)",
                   v_rc, sw_info.version, sw_info.text);
        if (v_rc == 0) {
            s_current_fw_bcd = (sw_info.version >> 16);
        }
    } else {
        daemon_log(LOG_LEVEL_WARN, "DualSense BT: sceKernelGetSystemSwVersion unresolved, defaulting to FW 0x1250 / dynamic.");
    }

    // FW Guard: DualSense Bluetooth stack and allowlist patches require FW 9.00 - 13.52.
    if (s_current_fw_bcd != 0 && s_current_fw_bcd < 0x0900) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT Subsystem skipped: FW 0x%04X < 0x0900 (BT requires FW 9.00+). USB controllers fully active.",
                   s_current_fw_bcd);
        s_bt_supported = false;
        return -1;
    }

    // Bring up libSceMbus / libScePad before opening /dev/bt. Loading them lazily on the first input
    // report blocks the Bluetooth read path in the middle of a boot-time connect (Issue #120).
    int vpad_rc = vpad_ensure_subsystem();
    if (vpad_rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "DualSense BT: virtual pad subsystem not ready yet (rc=%d), retrying on connect", vpad_rc);
    }

    // 2. Open /dev/bt device node
    s_bt_fd = daemon_sys_open("/dev/bt", 2 /* O_RDWR */, 0);
    daemon_log(LOG_LEVEL_INFO, "open_hid (/dev/bt) = %d", s_bt_fd);
    if (s_bt_fd < 0) {
        daemon_log(LOG_LEVEL_WARN, "Failed to open /dev/bt (fd=%d)", s_bt_fd);
        return -2;
    }

    // 3. Create kqueue
    s_bt_queue = daemon_syscall(SYS_KQUEUE, 0, 0, 0);
    daemon_log(LOG_LEVEL_INFO, "kqueue = %d", s_bt_queue);
    if (s_bt_queue < 0) {
        daemon_sys_close(s_bt_fd);
        s_bt_fd = -1;
        return -3;
    }

    // 4. Watch EVFILT_READ on s_bt_fd via kevent
    struct {
        uint64_t ident;
        short    filter; // EVFILT_READ = -1
        uint16_t flags;  // EV_ADD = 1
        uint32_t fflags;
        long     data;
        void*    udata;
    } change = {
        (uint64_t)s_bt_fd, -1, 1, 0, 0, NULL
    };
    long kevent_rc = daemon_sys_call6(SYS_KEVENT, s_bt_queue, (long)&change, 1, 0, 0, 0);
    daemon_log(LOG_LEVEL_INFO, "watch_read = %ld", kevent_rc);
    if (kevent_rc != 0) {
        daemon_sys_close(s_bt_queue);
        s_bt_queue = -1;
        daemon_sys_close(s_bt_fd);
        s_bt_fd = -1;
        return -4;
    }

    // 5. Subscribe to Bluetooth controller read stream with mask
    uint64_t mask = 0x1FF000000UL;
    long sub_rc = daemon_sys_write(s_bt_fd, &mask, sizeof(mask));
    daemon_log(LOG_LEVEL_INFO, "subscribe = %ld (expected 8)", sub_rc);
    if (sub_rc != (long)sizeof(mask)) {
        daemon_sys_close(s_bt_queue);
        s_bt_queue = -1;
        daemon_sys_close(s_bt_fd);
        s_bt_fd = -1;
        return -5;
    }

    // 6. Apply temporary kernel allowlist patch (Ring 0)
    int patch_rc = apply_kernel_allowlist_patch(0 /* patch */, s_current_fw_bcd);
    if (patch_rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "DualSense BT: Kernel allowlist patch failed or FW 0x%04X not supported (rc=%d)",
                   s_current_fw_bcd, patch_rc);
        daemon_sys_close(s_bt_queue);
        s_bt_queue = -1;
        daemon_sys_close(s_bt_fd);
        s_bt_fd = -1;
        s_bt_supported = false;
        return -6;
    }

    export_bthid_code(s_current_fw_bcd);

    // 7. Register DualSense devices with Bluetooth driver (ioctl 0x8004622B)
    // The driver keeps one device entry per successful call, not one filter per VID:PID: with a single
    // registration a second DualSense connects but its reports are never delivered (Issues #29, #150).
    s_bt_reg_count = 0;
    if (bt_register_pair(SONY_VID, SONY_DUALSENSE_PID, "dualsense") == 0) {
        s_bt_reg_count = 1;
    }

    s_bt_edge_reg_count = 0;
    if (bt_register_pair(SONY_VID, SONY_DUALSENSE_EDGE_PID, "dualsense_edge") == 0) {
        s_bt_edge_reg_count = 1;
    }

    // Remaining DualSense entries come after the Edge one, so a full table can never lock the Edge out.
    while (s_bt_reg_count > 0 && s_bt_reg_count < BT_MAX_DEVICES) {
        if (bt_register_pair(SONY_VID, SONY_DUALSENSE_PID, "dualsense (extra slot)") != 0) break;
        ++s_bt_reg_count;
    }

    if (s_bt_reg_count == 0 && s_bt_edge_reg_count == 0) {
        apply_kernel_allowlist_patch(1 /* restore */, s_current_fw_bcd);
        daemon_sys_close(s_bt_queue);
        s_bt_queue = -1;
        daemon_sys_close(s_bt_fd);
        s_bt_fd = -1;
        s_bt_supported = false;
        return -7;
    }

    s_bt_registered = true;

    s_bt_running = true;
    s_bt_supported = true;
    daemon_log(LOG_LEVEL_INFO, "DualSense Bluetooth Subsystem initialized (FW 0x%04X, reg_count=%d, edge_reg_count=%d)",
               s_current_fw_bcd, s_bt_reg_count, s_bt_edge_reg_count);
    return 0;
}

int bt_driver_init(void) {
    int rc = bt_driver_start();
    // Only the /dev/bt steps are worth repeating (-2 open, -3 kqueue, -4 kevent, -5 subscribe): an unsupported
    // firmware or a refused kernel patch will not change.
    if (rc <= -2 && rc >= -5) {
        s_bt_retries_left = BT_RETRY_COUNT;
        s_bt_retry_at_us = daemon_sys_time_us() + BT_RETRY_INTERVAL_US;
    } else {
        s_bt_retries_left = 0;
    }
    return rc;
}

void bt_driver_shutdown(void) {
    s_bt_retries_left = 0;
    reconnect_fix_restore();
    pairing_test_restore();
    dualsense_audio_shutdown();
    if (!s_bt_running && s_bt_fd < 0 && !s_bt_registered) return;

    daemon_log(LOG_LEVEL_INFO, "Shutting down DualSense Bluetooth Subsystem...");
    s_bt_running = false;
    s_bt_supported = false;
    s_spk_address = 0; // releasing the devices below restores their capacity

    if (s_bt_registered && s_bt_fd >= 0) {
        for (int i = 0; i < s_bt_reg_count; ++i) {
            bt_unregister_pair(SONY_VID, SONY_DUALSENSE_PID);
        }
        for (int i = 0; i < s_bt_edge_reg_count; ++i) {
            bt_unregister_pair(SONY_VID, SONY_DUALSENSE_EDGE_PID);
        }
        s_bt_reg_count = 0;
        s_bt_edge_reg_count = 0;
        s_bt_registered = false;
    }

    apply_kernel_allowlist_patch(1 /* restore */, s_current_fw_bcd);

    if (s_bt_queue >= 0) {
        daemon_sys_close(s_bt_queue);
        s_bt_queue = -1;
    }

    if (s_bt_fd >= 0) {
        daemon_sys_close(s_bt_fd);
        s_bt_fd = -1;
    }

    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].address) {
            bt_dev_release(&s_devices[i]);
        }
    }
    bt_devices_reset();
}

bool bt_driver_is_supported(void) {
    return s_bt_supported;
}

bool bt_driver_is_connected(void) {
    return bt_driver_connected_count() > 0;
}

int bt_driver_connected_count(void) {
    int count = 0;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].connected) count++;
    }
    return count;
}

// Fills the effect state shared by the 78-byte 0x31 report and the 0x90 state block of audio report 0x36.
// The caller has already zero-filled the state block and, for audio reports, set the speaker/audio fields.
static void bt_fill_effect_state(uint8_t *state, BtDevice *dev, uint8_t large, uint8_t small, const uint8_t color[3]) {
    state[0] |= 0x03 | 0x0C;       // Enable motors (0x03) + Trigger effects (0x0C)
    state[1] |= 0x04 | 0x10;       // Lightbar Control Enable (0x04) | Player Indicator Enable (0x10)
    // Explicitly clear the motor/trigger power attenuation. Without this enable bit the
    // controller keeps its previous reduction, which makes audio-mode rumble feel much weaker.
    state[1] |= 0x40;              // Vibration attenuation enable
    state[36] = 0x00;              // 0% attenuation for main motors and trigger effects
    state[2] = small;              // Weak motor
    state[3] = large;              // Strong motor

    // 1. Adaptive Trigger Effects (calibrated physical presets for DualSense Simple Modes)
    int trig = g_daemon_config.dualsense_trigger_mode;
    int target = g_daemon_config.dualsense_trigger_target; // 0=Both, 1=R2 Only, 2=L2 Only
    uint8_t eff[4] = { 0x05, 0x00, 0x00, 0x00 };
    if (trig == 1) {
        // Hair Trigger: firm snap click between ~12% (0x20) and ~31% (0x50) of travel at full strength (0xFF)
        eff[0] = 0x02; eff[1] = 0x20; eff[2] = 0x50; eff[3] = 0xFF;
    } else if (trig == 2) {
        // Continuous Resistance: medium resistance (100/255 = 0x64) over the full travel
        eff[0] = 0x01; eff[1] = 0x00; eff[2] = 0x64; eff[3] = 0x00;
    } else if (trig == 3) {
        // Vibration / Pulsation: 12 Hz (0x0C) frequency, amplitude 200/255 (0xC8)
        eff[0] = 0x06; eff[1] = 0x0C; eff[2] = 0xC8; eff[3] = 0x00;
    } else if (trig == 4) {
        // End-Stop Resistance: hard tactile wall starting at ~63% (0xA0) at maximum force (0xFF)
        eff[0] = 0x01; eff[1] = 0xA0; eff[2] = 0xFF; eff[3] = 0x00;
    }

    if (trig > 0 && (target == 0 || target == 1)) {
        state[10] = eff[0]; state[11] = eff[1]; state[12] = eff[2]; state[13] = eff[3];
    } else {
        state[10] = 0x05;
    }

    if (trig > 0 && (target == 0 || target == 2)) {
        state[21] = eff[0]; state[22] = eff[1]; state[23] = eff[2]; state[24] = eff[3];
    } else {
        state[21] = 0x05;
    }

    // 2. LED Brightness
    int br = g_daemon_config.dualsense_brightness;
    if (br > 0 && br <= 2) {
        state[38] |= 0x01;          // Player indicator brightness control enable
        state[42] = (uint8_t)br;    // 0=High, 1=Medium, 2=Low
    }

    // 3. Player Indicator LEDs
    int p_led = g_daemon_config.dualsense_player_leds;
    if (p_led == 1) {
        state[43] = 0x1F; // All 5 LEDs On
    } else if (p_led == 2) {
        state[43] = 0x00; // Off
    } else {
        // Dynamic Player Slot (1..4)
        int slot = vpad_get_assigned_slot_num(dev->vpad_slot);
        if (slot == 2) {
            state[43] = 0x0A; // Player 2: 2 LEDs
        } else if (slot == 3) {
            state[43] = 0x15; // Player 3: 3 LEDs
        } else if (slot == 4) {
            state[43] = 0x1B; // Player 4: 4 LEDs
        } else {
            state[43] = 0x04; // Player 1: Center LED
        }
    }

    // 4. Lightbar RGB
    int lb_mode = g_daemon_config.dualsense_lightbar_mode;
    if (lb_mode == 1) {
        // Static Color
        static const uint8_t static_colors[6][3] = {
            { 0, 112, 209 },  // 0: PlayStation Blue
            { 255, 0, 0 },    // 1: Red
            { 0, 255, 0 },    // 2: Green
            { 128, 0, 255 },  // 3: Purple
            { 0, 255, 255 },  // 4: Cyan
            { 255, 255, 255 } // 5: White
        };
        int c_idx = g_daemon_config.dualsense_lightbar_color;
        if (c_idx < 0 || c_idx > 5) c_idx = 0;
        state[44] = static_colors[c_idx][0];
        state[45] = static_colors[c_idx][1];
        state[46] = static_colors[c_idx][2];
    } else if (lb_mode == 2) {
        // Battery Indicator
        if (dev->battery_pct > 60) {
            state[44] = 0; state[45] = 255; state[46] = 0; // Green
        } else if (dev->battery_pct >= 20) {
            state[44] = 255; state[45] = 200; state[46] = 0; // Yellow
        } else {
            state[44] = 255; state[45] = 0; state[46] = 0; // Red
        }
    } else if (lb_mode == 3) {
        // Off
        state[44] = 0;
        state[45] = 0;
        state[46] = 0;
    } else {
        // Mode 0: Game Sync
        if (color && (color[0] || color[1] || color[2])) {
            state[44] = color[0];
            state[45] = color[1];
            state[46] = color[2];
        } else if (dev->last_color[0] || dev->last_color[1] || dev->last_color[2]) {
            state[44] = dev->last_color[0];
            state[45] = dev->last_color[1];
            state[46] = dev->last_color[2];
        } else {
            state[44] = 0;
            state[45] = 112;
            state[46] = 209; // Default PlayStation Blue
        }
    }
}

static void bt_send_rumble_dev(BtDevice* dev, uint8_t large, uint8_t small, const uint8_t color[3]) {
    if (!dev || !dev->connected || s_bt_fd < 0 || !dev->address) return;
    if (g_daemon_config.dualsense_bt_mode == 0 || dev->output_unsupported || !dev->capacity_patched) return;
    if (dev->address == s_spk_address) return;
    // Always stored: an audio stream can start while a rumble is on, or long after the last one
    dev->last_motor_large = large;
    dev->last_motor_small = small;
    if (dev->address == s_audio_address) {
        // While an audio stream is active, carry these in the 0x36 report's 0x90 state block instead of
        // sending a competing 0x31 report. The next audio frame picks them up.
        if (color && (color[0] || color[1] || color[2])) memcpy(dev->last_color, color, 3);
        return;
    }

    dev->last_output_time = daemon_sys_time_us();
    if (color && (color[0] || color[1] || color[2])) {
        dev->last_color[0] = color[0];
        dev->last_color[1] = color[1];
        dev->last_color[2] = color[2];
    }

    uint8_t out[78];
    memset(out, 0, sizeof(out));

    out[0] = 0x31;                  // Extended BT Output Report ID
    out[1] = (dev->rumble_seq & 0x0F) << 4;
    dev->rumble_seq = (dev->rumble_seq + 1) & 0x0F;
    out[2] = 0x10;

    if (!dev->initialized_output) {
        // First output report: exit DualSense Bluetooth pairing lightbar fade animation (Diram1x reset_leds)
        out[41] = 0x02;
        out[44] = 0x02;
    } else {
        bt_fill_effect_state(out + 3, dev, large, small, color);
    }

    // Compute CRC32 checksum for Bluetooth output packet
    uint32_t crc = bt_calc_crc32(0xA2, out, 74);
    for (unsigned i = 0; i < 4; ++i) {
        out[74 + i] = (uint8_t)(crc >> (8 * i));
    }

    // Send Bluetooth output request via ioctl addressed directly to this controller
    struct {
        uint64_t address;
        void* buffer;
        uint64_t size;
        uint64_t report_id;
    } req = { dev->address, out, 78, 0x31 };

    long rc = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x80206232UL, (long)&req);
    bt_note_output(dev, (uint32_t)rc);
    if (rc == 0) {
        dev->initialized_output = true;
        dev->output_errors = 0;
    } else if ((uint32_t)rc != 0x802F3707U) {
        if (++dev->output_errors >= 3) {
            dev->output_unsupported = true;
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): disabling output reports after error 0x%lX",
                       (unsigned long long)dev->address, rc);
        }
    }
}

// -------------------------------------------------------------
// DualSense speaker test over Bluetooth (Issue #154)
// -------------------------------------------------------------
// Finds out whether the PS4 can carry the controller's audio reports, with built-in beeps. It runs once
// when SPK_REQUEST_FILE exists, and only on FW 9.00, where the kernel output path was analysed (Issue #99):
// the size check against link + 0x1574 is the only limit below 4 KB.
// The same field also limits INPUT reports, which the kernel copies into 128-byte slots without another
// check. It must therefore never stay above 126: it is raised only around each large report, and the
// controller microphone (the only known source of large input reports) is kept off.
//
// The first run on a console (Issue #154) had 459 of 560 reports refused because the link was busy. Each
// part therefore repeats a refused report until it is accepted, and logs how long that takes for each size.
#define SPK_REQUEST_FILE "/data/onefamily/speaker.test"
#define SPK_FW           0x0900
#define SPK_INTERVAL_US  10667ULL       // 512 samples at 48 kHz
#define SPK_PART_US      5000000ULL     // time limit of a part
#define SPK_PAUSE_US     700000ULL
#define SPK_BUSY         0x802F3707U
#define SPK_HAPTIC_SIZE  142

static const struct {
    const char *name;
    uint16_t size, reports;
} spk_parts[] = {
    { "state only",          BT_REPORT_CAPACITY, 100 },
    { "vibration only",      SPK_HAPTIC_SIZE,    200 },
    { "beeps",               SPK_REPORT_SIZE,    14 * SPEAKER_TONE_FRAMES },
    { "beeps and vibration", SPK_REPORT_SIZE,    14 * SPEAKER_TONE_FRAMES },
};
#define SPK_PARTS (sizeof(spk_parts) / sizeof(spk_parts[0]))

static struct {
    uint32_t part, sent, refused, delayed;  // delayed: reports refused at least once
    uint64_t start_us, next_us;
    uint64_t accepted_us;                   // last accepted report
    uint64_t gap_sum_us, gap_max_us;        // time between accepted reports
    bool     retrying;
    uint8_t  counter;
} s_spk;

static long bt_send_output(BtDevice *dev, uint8_t *out, uint32_t size) {
    out[1] = (uint8_t)((dev->rumble_seq & 0x0F) << 4);
    dev->rumble_seq = (dev->rumble_seq + 1) & 0x0F;
    uint32_t crc = bt_calc_crc32(0xA2, out, size - 4);
    for (unsigned i = 0; i < 4; ++i) out[size - 4 + i] = (uint8_t)(crc >> (8 * i));
    struct {
        uint64_t address;
        void*    buffer;
        uint64_t size;
        uint64_t report_id;
    } req = { dev->address, out, size, out[0] };
    dev->last_output_time = daemon_sys_time_us();
    long rc = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x80206232UL, (long)&req);
    bt_note_output(dev, (uint32_t)rc);
    return rc;
}

// Audio fields of the controller state block, which starts at out[3] in report 0x31.
// The firmware's speaker volume window is 0x3D..0x64 (0 mutes), and the speaker
// pre-gain byte (audio flags 2 bits 0-2) is 3, as used by the PS5 and dualsensectl.
static void speaker_state_volume(uint8_t *state, bool on, uint8_t volume) {
    if (volume > 100) volume = 100;
    uint8_t hw_volume = 0;
    if (on && volume > 0) {
        hw_volume = (uint8_t)(0x3D + (volume * (0x64 - 0x3D)) / 100);
    }
    state[0] = 0x80 | 0x20;         // apply audio path and speaker volume
    state[1] = 0x80 | 0x02;         // apply preamp gain and mute flags
    state[5] = hw_volume;           // speaker volume (0x3D..0x64, 0 = mute)
    state[7] = on ? 0x30 : 0x00;    // output path: internal speaker
    state[9] = 0x00;                // nothing muted
    state[37] = on ? 0x03 : 0x00;   // speaker pre-gain
}

static void speaker_state(uint8_t *state, bool on) {
    speaker_state_volume(state, on, 100);
}

static uint8_t dualsense_speaker_volume(void) {
    int v = g_daemon_config.dualsense_speaker_volume;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    return (uint8_t)v;
}

static long speaker_route(BtDevice *dev, bool on) {
    uint8_t out[BT_REPORT_CAPACITY] = { 0x31, 0, 0x10 };
    speaker_state(out + 3, on);
    return bt_send_output(dev, out, sizeof(out));
}

static long speaker_route_volume(BtDevice *dev, bool on, uint8_t volume) {
    uint8_t out[BT_REPORT_CAPACITY] = { 0x31, 0, 0x10 };
    speaker_state_volume(out + 3, on, volume);
    return bt_send_output(dev, out, sizeof(out));
}

// Fills one report of the given part. Audio reports are 0x36, vibration alone is 0x32.
static void speaker_build_report(uint8_t *out, uint32_t part, uint32_t frame, uint8_t counter) {
    static const int8_t sine[32] = { 0, 16, 31, 44, 57, 67, 74, 78, 80, 78, 74, 67, 57, 44, 31, 16,
                                     0, -16, -31, -44, -57, -67, -74, -78, -80, -78, -74, -67, -57, -44, -31, -16 };
    uint32_t tone = frame % SPEAKER_TONE_FRAMES;
    uint32_t size = spk_parts[part].size;
    memset(out, 0, size);
    if (size == BT_REPORT_CAPACITY) {
        out[0] = 0x31; out[2] = 0x10;
        speaker_state(out + 3, true);
        return;
    }
    out[2] = 0x91; out[3] = 7;                          // stream settings
    out[4] = 0xFE;                                      // microphone off
    memset(out + 5, 0x30, 5);                           // buffer depth
    out[10] = counter;
    uint32_t at = 11;
    if (size == SPK_HAPTIC_SIZE) {
        out[0] = 0x32;
    } else {
        out[0] = 0x36;
        out[at] = 0x90; out[at + 1] = 63;               // controller state
        speaker_state(out + at + 2, true);
        at += 65;
    }
    out[at] = 0x92; out[at + 1] = 64;                   // vibration: 32 stereo samples, signed 8 bit, 3 kHz
    if (part != 2 && tone < 12) {
        for (int i = 0; i < 32; ++i) out[at + 2 + 2 * i] = out[at + 3 + 2 * i] = (uint8_t)sine[i];
    }
    at += 66;
    if (size == SPK_REPORT_SIZE) {
        out[at] = 0x93; out[at + 1] = SPEAKER_OPUS_BYTES; // speaker: one Opus frame
        memcpy(out + at + 2, speaker_test_tone[tone], SPEAKER_OPUS_BYTES);
    }
}

static int set_link_capacity(BtDevice *dev, uint32_t target) {
    struct CapacityRequest req = {
        .address = dev->address,
        .original = BT_REPORT_CAPACITY,
        .lock_off = s_discovered_lock,
        .unlock_off = s_discovered_unlock,
        .ctx_off = verified_ctx_off(s_current_fw_bcd),
        .target = target
    };
    return (int)daemon_syscall(SYS_KEXEC, (long)controller_capacity, (long)&req, 0);
}

#define SPK_ERR_RAISE   0xCA000000U // | capacity error
#define SPK_ERR_RESTORE 0xCB000000U

static uint32_t speaker_send(BtDevice *dev, uint8_t *out, uint32_t size) {
    if (size <= BT_REPORT_CAPACITY) return (uint32_t)bt_send_output(dev, out, size);
    int cap_rc = set_link_capacity(dev, SPK_REPORT_SIZE);
    if (cap_rc != 0) return SPK_ERR_RAISE | ((uint32_t)cap_rc & 0xFFFFFFU);
    uint32_t rc = (uint32_t)bt_send_output(dev, out, size);
    cap_rc = set_link_capacity(dev, BT_REPORT_CAPACITY);
    return cap_rc == 0 ? rc : SPK_ERR_RESTORE | ((uint32_t)cap_rc & 0xFFFFFFU);
}

static void speaker_log_part(uint64_t now_us) {
    uint32_t gaps = s_spk.sent > 1 ? s_spk.sent - 1 : 1;
    daemon_log(LOG_LEVEL_INFO, "Speaker test part %u (%s, %u bytes): sent=%u/%u in %llu ms, delayed=%u, refused=%u, "
               "gap avg=%llu.%llu ms max=%llu ms", s_spk.part + 1, spk_parts[s_spk.part].name, spk_parts[s_spk.part].size,
               s_spk.sent, spk_parts[s_spk.part].reports, (unsigned long long)((now_us - s_spk.start_us) / 1000ULL),
               s_spk.delayed, s_spk.refused, (unsigned long long)(s_spk.gap_sum_us / gaps / 1000ULL),
               (unsigned long long)(s_spk.gap_sum_us / gaps % 1000ULL / 100ULL), (unsigned long long)(s_spk.gap_max_us / 1000ULL));
}

static void speaker_begin_part(uint32_t part, uint64_t start_us) {
    uint8_t counter = s_spk.counter;
    memset(&s_spk, 0, sizeof(s_spk));
    s_spk.part = part;
    s_spk.counter = counter;
    s_spk.start_us = s_spk.next_us = start_us;
}

static void speaker_test_stop(BtDevice *dev, const char *reason, uint32_t error) {
    long route_rc = -1;
    int cap_rc = -1;
    if (dev) {
        cap_rc = set_link_capacity(dev, BT_REPORT_CAPACITY); // first: nothing else may run with the larger limit
        if (dev->connected && dev->capacity_patched) route_rc = speaker_route(dev, false);
    }
    s_spk_address = 0;
    daemon_log(LOG_LEVEL_INFO, "Speaker test %s: error=0x%08X, route_rc=0x%X, capacity_rc=%d",
               reason, error, (uint32_t)route_rc, cap_rc);
    daemon_notify("OneFamily: speaker test %s", reason);
}

static void speaker_test_start(uint64_t now_us) {
    static uint64_t s_next_check_us = 0;
    if (now_us < s_next_check_us) return;
    s_next_check_us = now_us + 2000000ULL;

    BtDevice *dev = NULL;
    for (int i = 0; i < BT_MAX_DEVICES && !dev; ++i) {
        if (s_devices[i].address && s_devices[i].connected) dev = &s_devices[i];
    }
    if (!dev || !ext_marker_exists(SPK_REQUEST_FILE)) return;
    // Removed before anything else, so a crash can never repeat the test at the next start
    daemon_sys_unlink(SPK_REQUEST_FILE);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (ext_marker_exists(SPK_REQUEST_FILE)) {
        s_next_check_us = ~0ULL;
        daemon_log(LOG_LEVEL_WARN, "Speaker test: cannot delete %s, not started", SPK_REQUEST_FILE);
        return;
    }
    if (s_current_fw_bcd != SPK_FW || !dev->capacity_patched || !dev->initialized_output || dev->output_unsupported) {
        daemon_log(LOG_LEVEL_WARN, "Speaker test not started: FW 0x%04X, extended=%d, output=%d", s_current_fw_bcd,
                   dev->capacity_patched, dev->initialized_output && !dev->output_unsupported);
        daemon_notify("OneFamily: speaker test needs FW 9.00 and DualSense Extended mode");
        return;
    }

    if (s_audio_address) dualsense_audio_stop("speaker test", true);
    s_spk_address = dev->address;
    long route_rc = speaker_route(dev, true);
    speaker_begin_part(0, now_us + 100000ULL);
    daemon_log(LOG_LEVEL_INFO, "Speaker test started (route_rc=0x%X, report size %d)", (uint32_t)route_rc, SPK_REPORT_SIZE);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
    daemon_notify("OneFamily: speaker test started (about 20 seconds)");
}

static void speaker_test_poll(uint64_t now_us) {
    if (!s_spk_address) {
        speaker_test_start(now_us);
        return;
    }
    BtDevice *dev = bt_dev_find(s_spk_address);
    if (!dev || !dev->connected || !dev->capacity_patched) {
        speaker_test_stop(dev, "interrupted", 0);
        return;
    }

    if (now_us >= s_spk.next_us && s_spk.sent < spk_parts[s_spk.part].reports) {
        uint8_t out[SPK_REPORT_SIZE];
        uint32_t size = spk_parts[s_spk.part].size;
        speaker_build_report(out, s_spk.part, s_spk.sent, s_spk.counter);
        uint32_t rc = speaker_send(dev, out, size);
        if (rc == 0) {
            if (s_spk.sent++ > 0) {
                uint64_t gap = now_us - s_spk.accepted_us;
                s_spk.gap_sum_us += gap;
                if (gap > s_spk.gap_max_us) s_spk.gap_max_us = gap;
            }
            s_spk.accepted_us = now_us;
            s_spk.counter++;
            s_spk.retrying = false;
            s_spk.next_us += SPK_INTERVAL_US;
            // After a delay go on from here: catching up would send bursts
            if (s_spk.next_us + SPK_INTERVAL_US < now_us) s_spk.next_us = now_us + SPK_INTERVAL_US;
        } else if (rc == SPK_BUSY) {
            s_spk.refused++;
            if (!s_spk.retrying) s_spk.delayed++;
            s_spk.retrying = true;              // same report again at the next call, 4 ms later
        } else {
            speaker_log_part(now_us);
            speaker_test_stop(dev, "failed", rc);
            return;
        }
    }

    if (s_spk.sent == spk_parts[s_spk.part].reports || now_us >= s_spk.start_us + SPK_PART_US) {
        speaker_log_part(now_us);
        if (s_spk.part + 1 == SPK_PARTS) {
            speaker_test_stop(dev, "finished", 0);
        } else {
            speaker_begin_part(s_spk.part + 1, now_us + SPK_PAUSE_US);
        }
    }
}


// -------------------------------------------------------------
// DualSense game speaker audio (Issue #154)
// -------------------------------------------------------------
// The GoldHEN plugin onefamily_audio_tap.prx hooks SceAudioOut PADSPK (port type 4) in the
// running game and sends 10 ms stereo S16LE frames over loopback UDP. This side encodes them
// to Opus and sends DualSense report 0x36 while the link is in the fast mode (0x0804 + 0x040F
// 0x3c18), then restores normal sniff/packet-type settings when the stream stops.
#define DS_AUDIO_QUEUE_FRAMES 12u
#define DS_AUDIO_INTERVAL_US  10000ULL  // 480 samples at 48 kHz
#define DS_AUDIO_IDLE_US      1500000ULL
#define DS_AUDIO_SILENCE_US   5000000ULL  // stop after 5 s of pure silence; faster next start still works

typedef int32_t (*of_net_socket_fn)(const char*, int32_t, int32_t, int32_t);
typedef int32_t (*of_net_setsockopt_fn)(int32_t, int32_t, int32_t, const void*, uint32_t);
typedef int32_t (*of_net_bind_fn)(int32_t, const void*, uint32_t);
typedef int32_t (*of_net_recvfrom_fn)(int32_t, void*, size_t, int32_t, void*, uint32_t*);
typedef int32_t (*of_net_close_fn)(int32_t);

typedef int (*of_opus_getsize_fn)(int32_t channels);
typedef int (*of_opus_create_fn)(void* state, int32_t rate, int32_t channels, int32_t application);
typedef int (*of_opus_ctl_fn)(void* state, int32_t request, ...);
typedef int (*of_opus_encode_fn)(void* state, const int16_t* samples, int32_t frame_size, uint8_t* data, int32_t max_bytes);
typedef int (*of_opus_destroy_fn)(void* state);

struct of_sockaddr {
    uint8_t  len;
    uint8_t  family;
    uint16_t port;
    uint32_t addr;
    char     zero[8];
} __attribute__((packed));

static struct {
    bool     marker_on;
    bool     marker_checked;
    uint64_t marker_retry_us;
    bool     net_ready;
    bool     net_failed;
    uint64_t net_retry_us;
    int      net_fd;
    of_net_socket_fn p_socket;
    of_net_setsockopt_fn p_setsockopt;
    of_net_bind_fn p_bind;
    of_net_recvfrom_fn p_recvfrom;
    of_net_close_fn p_close;
    bool     opus_lib;
    bool     opus_created;
    uint64_t opus_retry_us;
    void*    p_getsize;
    void*    p_create;
    void*    p_ctl;
    void*    p_encode;
    void*    p_destroy;
    uint32_t opus_size;
    _Alignas(16) uint8_t opus_state[2048];
    bool     active;
    bool     fast_link;
    uint64_t address;
    uint64_t start_us;
    uint64_t next_send_us;
    uint64_t last_packet_us;
    uint64_t last_signal_us;
    uint64_t start_retry_us;
    uint64_t pending_target;
    bool     saw_signal;
    uint16_t q_head, q_tail, q_count;
    int16_t  queue[DS_AUDIO_QUEUE_FRAMES][OF_AUDIO_FRAME_FRAMES * 2u];
    bool     has_pending;
    uint8_t  pending[200];
    uint16_t pending_len;
    uint8_t  counter;
    uint16_t enc_min, enc_max;
    uint32_t sent, busy, dropped, errors, started_once;
} s_audio = { .net_fd = -1 };

bool bt_driver_audio_active(void) {
    return s_audio.active;
}

static int ds_audio_find_loaded(const char* probe, int* out_handle) {
    int handles[256];
    int count = 0;
    if (daemon_syscall(592, handles, 256, &count) != 0 || count <= 0) return -1;
    if (count > 256) count = 256;
    for (int i = 0; i < count; ++i) {
        void* addr = NULL;
        if (daemon_sys_dlsym(handles[i], probe, &addr) == 0 && addr) {
            *out_handle = handles[i];
            return 0;
        }
    }
    return -1;
}

static int ds_audio_load_module(const char* leaf, const char* probe, int* out_handle) {
    if (ds_audio_find_loaded(probe, out_handle) == 0) return 0;
    static const char* const dirs[] = { "/system/common/lib/", "/system/priv/lib/", "" };
    char path[128];
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
        snprintf(path, sizeof(path), "%s%s", dirs[i], leaf);
        int h = 0;
        if (daemon_kernel_load_start_module(path, &h) == 0 && h) {
            *out_handle = h;
            return 0;
        }
        h = 0;
        if (daemon_sys_load_prx(path, &h) >= 0 && h) {
            *out_handle = h;
            return 0;
        }
    }
    return -1;
}

static bool ds_audio_net_init(uint64_t now_us) {
    if (s_audio.net_ready) return true;
    if (s_audio.net_failed || now_us < s_audio.net_retry_us) return false;
    s_audio.net_retry_us = now_us + 2000000ULL;
    int h = 0;
    if (ds_audio_load_module("libSceNet.sprx", "sceNetSocket", &h) != 0) {
        s_audio.net_failed = true;
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: libSceNet unavailable");
        return false;
    }
    void *f_socket = NULL, *f_set = NULL, *f_bind = NULL, *f_recv = NULL, *f_close = NULL, *f_init = NULL;
    (void)daemon_sys_dlsym(h, "sceNetInit", &f_init);
    if (daemon_sys_dlsym(h, "sceNetSocket", &f_socket) != 0 ||
        daemon_sys_dlsym(h, "sceNetSetsockopt", &f_set) != 0 ||
        daemon_sys_dlsym(h, "sceNetBind", &f_bind) != 0 ||
        daemon_sys_dlsym(h, "sceNetRecvfrom", &f_recv) != 0 ||
        daemon_sys_dlsym(h, "sceNetSocketClose", &f_close) != 0 ||
        !f_socket || !f_set || !f_bind || !f_recv || !f_close) {
        s_audio.net_failed = true;
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: libSceNet symbols missing");
        return false;
    }
    s_audio.p_socket = (of_net_socket_fn)f_socket;
    s_audio.p_setsockopt = (of_net_setsockopt_fn)f_set;
    s_audio.p_bind = (of_net_bind_fn)f_bind;
    s_audio.p_recvfrom = (of_net_recvfrom_fn)f_recv;
    s_audio.p_close = (of_net_close_fn)f_close;
    if (f_init) {
        int (*net_init)(void) = (int (*)(void))f_init;
        (void)net_init();
    }
    int fd = s_audio.p_socket("onefamily_audio", 2 /* AF_INET */, 2 /* SOCK_DGRAM */, 0);
    if (fd < 0) {
        s_audio.net_retry_us = now_us + 2000000ULL;
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: UDP socket failed (0x%X)", (unsigned)fd);
        return false;
    }
    int one = 1;
    (void)s_audio.p_setsockopt(fd, 0xFFFF, 0x1200, &one, sizeof(one));
    struct of_sockaddr addr;
    memset(&addr, 0, sizeof(addr));
    addr.len = sizeof(addr);
    addr.family = 2;
    addr.port = (uint16_t)((OF_AUDIO_UDP_PORT >> 8) | (OF_AUDIO_UDP_PORT << 8));
    addr.addr = 0x0100007Fu; // 127.0.0.1 in network byte order
    int brc = s_audio.p_bind(fd, &addr, sizeof(addr));
    if (brc != 0) {
        (void)s_audio.p_close(fd);
        s_audio.net_retry_us = now_us + 2000000ULL;
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: UDP bind failed (0x%X)", (unsigned)brc);
        return false;
    }
    s_audio.net_fd = fd;
    s_audio.net_ready = true;
    daemon_log(LOG_LEVEL_INFO, "DualSense audio: UDP receiver ready on 127.0.0.1:%u", (unsigned)OF_AUDIO_UDP_PORT);
    return true;
}

static void ds_audio_net_close(void) {
    if (s_audio.net_fd >= 0 && s_audio.p_close) s_audio.p_close(s_audio.net_fd);
    s_audio.net_fd = -1;
    s_audio.net_ready = false;
}

static bool ds_audio_opus_load(void) {
    if (s_audio.opus_lib) return true;
    int h = 0;
    if (ds_audio_load_module("libSceOpusCeltEnc.sprx", "sceOpusCeltEncCreate", &h) != 0) {
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: libSceOpusCeltEnc unavailable");
        return false;
    }
    void *gs = NULL, *cr = NULL, *ct = NULL, *en = NULL, *ds = NULL;
    if (daemon_sys_dlsym(h, "sceOpusCeltEncGetSize", &gs) != 0 ||
        daemon_sys_dlsym(h, "sceOpusCeltEncCreate", &cr) != 0 ||
        daemon_sys_dlsym(h, "sceOpusCeltEncCtl", &ct) != 0 ||
        daemon_sys_dlsym(h, "sceOpusCeltEncEncode", &en) != 0 ||
        daemon_sys_dlsym(h, "sceOpusCeltEncDestroy", &ds) != 0 ||
        !gs || !cr || !ct || !en || !ds) {
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: Opus symbols missing");
        return false;
    }
    int sz = ((of_opus_getsize_fn)gs)(2);
    if (sz <= 0 || sz > (int)sizeof(s_audio.opus_state)) {
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: Opus state size %d exceeds %u bytes",
                   sz, (unsigned)sizeof(s_audio.opus_state));
        return false;
    }
    s_audio.p_getsize = gs;
    s_audio.p_create = cr;
    s_audio.p_ctl = ct;
    s_audio.p_encode = en;
    s_audio.p_destroy = ds;
    s_audio.opus_size = (uint32_t)sz;
    s_audio.opus_lib = true;
    return true;
}

static bool ds_audio_opus_open(void) {
    if (!ds_audio_opus_load()) return false;
    if (s_audio.opus_created) return true;
    of_opus_create_fn create = (of_opus_create_fn)s_audio.p_create;
    of_opus_ctl_fn ctl = (of_opus_ctl_fn)s_audio.p_ctl;
    memset(s_audio.opus_state, 0, sizeof(s_audio.opus_state));
    int rc = create(s_audio.opus_state, 48000, 2, 2051 /* OPUS_APPLICATION_RESTRICTED_LOWDELAY */);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: Opus create failed (rc=0x%08X)", (unsigned)rc);
        return false;
    }
    s_audio.opus_created = true;
    // Standard libopus CTL requests used by the system encoder (failures are not fatal).
    int ctl_bitrate = ctl(s_audio.opus_state, 4002 /* OPUS_SET_BITRATE_REQUEST */, 160000);
    int ctl_vbr = ctl(s_audio.opus_state, 4006 /* OPUS_SET_VBR_REQUEST */, 0);
    int ctl_bw = ctl(s_audio.opus_state, 4008 /* OPUS_SET_BANDWIDTH_REQUEST */, 1105 /* FULLBAND */);
    int ctl_cplx = ctl(s_audio.opus_state, 4010 /* OPUS_SET_COMPLEXITY_REQUEST */, 5);
    if (s_audio.started_once++ == 0) {
        daemon_log(LOG_LEVEL_INFO, "DualSense audio: Opus state=%u bytes, ctl rc=%d/%d/%d/%d",
                   (unsigned)s_audio.opus_size, ctl_bitrate, ctl_vbr, ctl_bw, ctl_cplx);
    }
    return true;
}

static void ds_audio_opus_close(void) {
    if (s_audio.opus_created && s_audio.p_destroy) {
        ((of_opus_destroy_fn)s_audio.p_destroy)(s_audio.opus_state);
    }
    s_audio.opus_created = false;
}

static BtDevice *ds_audio_pick_target(uint32_t user_id) {
    BtDevice *fallback = NULL;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (!dev->address || !dev->connected || !dev->capacity_patched ||
            !dev->initialized_output || dev->output_unsupported) continue;
        if (!fallback) fallback = dev;
        if (user_id && user_id != 0xFFFFFFFFu && dev->vpad_slot >= 0 &&
            vpad_get_slot_user_id(dev->vpad_slot) == (int32_t)user_id) {
            return dev;
        }
    }
    return fallback;
}

// Off by default: the user turns it on with "Game Audio" in the Companion App
static bool ds_audio_wanted(void) {
    return s_current_fw_bcd == 0x0900 && g_daemon_config.dualsense_game_audio && g_daemon_config.dualsense_speaker_volume > 0;
}

static void ds_audio_update_marker(uint64_t now_us) {
    bool want = ds_audio_wanted() && s_bt_fd >= 0;
    if (want) {
        bool eligible = false;
        for (int i = 0; i < BT_MAX_DEVICES; ++i) {
            BtDevice *dev = &s_devices[i];
            if (dev->address && dev->connected && dev->capacity_patched &&
                dev->initialized_output && !dev->output_unsupported) { eligible = true; break; }
        }
        want = eligible;
    }
    if (!s_audio.marker_checked) {
        s_audio.marker_checked = true;
        if (!want) {
            daemon_sys_unlink(OF_AUDIO_MARKER_FILE);
            s_audio.marker_on = false;
        }
    }
    if (want && !s_audio.marker_on && now_us >= s_audio.marker_retry_us) {
        s_audio.marker_retry_us = now_us + 2000000ULL;
        int fd = daemon_sys_open(OF_AUDIO_MARKER_FILE, 0x0001 | 0x0200 | 0x0400, 0666);
        if (fd >= 0) {
            daemon_sys_close(fd);
            s_audio.marker_on = true;
            daemon_log(LOG_LEVEL_INFO, "DualSense audio: game speaker routing enabled (volume %u%%)",
                       (unsigned)dualsense_speaker_volume());
        }
    } else if (!want && s_audio.marker_on) {
        daemon_sys_unlink(OF_AUDIO_MARKER_FILE);
        s_audio.marker_on = false;
        daemon_log(LOG_LEVEL_INFO, "DualSense audio: game speaker routing disabled");
    }
}

static void ds_audio_build_report(uint8_t *out, BtDevice *dev, const uint8_t *opus, uint16_t opus_len,
                                  uint8_t counter, uint8_t volume) {
    memset(out, 0, SPK_REPORT_SIZE);
    out[0] = 0x36;
    out[2] = 0x91; out[3] = 7;
    out[4] = 0xFE; // microphone off
    memset(out + 5, 0x30, 5);
    out[10] = counter;
    uint32_t at = 11;
    out[at] = 0x90; out[at + 1] = 63;
    uint8_t *state = out + at + 2;
    speaker_state_volume(state, true, volume);
    if (dev) bt_fill_effect_state(state, dev, dev->last_motor_large, dev->last_motor_small, dev->last_color);
    at += 65;
    out[at] = 0x92; out[at + 1] = 64; // vibration block: 32 stereo 8-bit samples, silent
    at += 66;
    if (opus_len > 200) opus_len = 200;
    out[at] = 0x93; out[at + 1] = (uint8_t)opus_len;
    memcpy(out + at + 2, opus, opus_len);
}

static bool ds_audio_encode_pending(void) {
    if (s_audio.q_count == 0) return false;
    of_opus_encode_fn encode = (of_opus_encode_fn)s_audio.p_encode;
    int n = encode(s_audio.opus_state, s_audio.queue[s_audio.q_tail], OF_AUDIO_FRAME_FRAMES,
                   s_audio.pending, (int)sizeof(s_audio.pending));
    s_audio.q_tail = (uint16_t)((s_audio.q_tail + 1u) % DS_AUDIO_QUEUE_FRAMES);
    s_audio.q_count--;
    if (n <= 0 || n > (int)sizeof(s_audio.pending)) {
        s_audio.errors++;
        if (s_audio.errors <= 5) {
            daemon_log(LOG_LEVEL_WARN, "DualSense audio: Opus encode failed (%d)", n);
        }
        return false;
    }
    if (s_audio.enc_min == 0 || (uint16_t)n < s_audio.enc_min) s_audio.enc_min = (uint16_t)n;
    if ((uint16_t)n > s_audio.enc_max) s_audio.enc_max = (uint16_t)n;
    s_audio.pending_len = (uint16_t)n;
    s_audio.has_pending = true;
    return true;
}

static void ds_audio_clear_queue(void) {
    s_audio.q_head = s_audio.q_tail = s_audio.q_count = 0;
    s_audio.has_pending = false;
    s_audio.pending_len = 0;
    s_audio.saw_signal = false;
}

static bool ds_audio_start(BtDevice *dev, uint64_t now_us) {
    if (!dev || !dev->connected || !dev->capacity_patched || !dev->initialized_output) return false;
    if (now_us < s_audio.start_retry_us) return false;
    if (!ds_audio_opus_open()) {
        s_audio.start_retry_us = now_us + 5000000ULL;
        ds_audio_clear_queue();
        return false;
    }
    if (set_link_audio_mode(dev, true) != 0) {
        s_audio.start_retry_us = now_us + 2000000ULL;
        ds_audio_opus_close();
        ds_audio_clear_queue();
        return false;
    }
    uint8_t vol = dualsense_speaker_volume();
    long route_rc = speaker_route_volume(dev, true, vol);
    if (route_rc != 0 && (uint32_t)route_rc != SPK_BUSY) {
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: route on failed (0x%X)", (unsigned)route_rc);
    }
    s_audio.active = true;
    s_audio.fast_link = true;
    s_audio.address = dev->address;
    s_audio_address = dev->address;
    s_audio.start_us = now_us;
    s_audio.next_send_us = now_us;
    s_audio.last_packet_us = now_us;
    s_audio.last_signal_us = now_us;
    s_audio.pending_target = dev->address;
    s_audio.sent = s_audio.busy = s_audio.dropped = s_audio.errors = 0;
    s_audio.enc_min = s_audio.enc_max = 0;
    s_audio.counter = 0;
    s_audio.has_pending = false;
    s_audio.pending_len = 0;
    daemon_log(LOG_LEVEL_INFO, "DualSense audio: streaming started on 0x%llX (volume %u%%, fast link)",
               (unsigned long long)dev->address, (unsigned)vol);
    return true;
}

static void dualsense_audio_stop(const char *reason, bool restore_link) {
    if (!s_audio.active) {
        s_audio_address = 0;
        ds_audio_clear_queue();
        return;
    }
    uint64_t addr = s_audio.address;
    uint64_t now = daemon_sys_time_us();
    BtDevice *dev = bt_dev_find(addr);
    if (restore_link && dev && dev->connected && dev->capacity_patched) {
        (void)speaker_route_volume(dev, false, 0);
        if (s_audio.fast_link) (void)set_link_audio_mode(dev, false);
    }
    ds_audio_opus_close();
    daemon_log(LOG_LEVEL_INFO, "DualSense audio: stopped (%s) on 0x%llX after %llu ms: sent=%u busy=%u dropped=%u errors=%u enc=%u..%u",
               reason, (unsigned long long)addr,
               (unsigned long long)((now - s_audio.start_us) / 1000ULL),
               s_audio.sent, s_audio.busy, s_audio.dropped, s_audio.errors,
               s_audio.enc_min, s_audio.enc_max);
    s_audio.active = false;
    s_audio.fast_link = false;
    s_audio.address = 0;
    s_audio_address = 0;
    ds_audio_clear_queue();
    // The last motor/color change may have been cached while no audio frame was sent
    // (for example just before the silence timeout). Push it through the normal 0x31
    // report now so motors stop or a pending rumble starts.
    if (restore_link && dev && dev->connected && dev->capacity_patched) {
        bt_send_rumble_dev(dev, dev->last_motor_large, dev->last_motor_small, dev->last_color);
    }
}

static void ds_audio_receive(uint64_t now_us) {
    if (!s_audio.net_ready) return;
    static uint8_t pkt[sizeof(OneFamilyAudioHeader) + OF_AUDIO_MAX_FRAMES * 4u];
    for (int iter = 0; iter < 16; ++iter) {
        struct of_sockaddr from;
        uint32_t from_len = sizeof(from);
        memset(&from, 0, sizeof(from));
        int len = s_audio.p_recvfrom(s_audio.net_fd, pkt, sizeof(pkt), 0, &from, &from_len);
        if (len <= 0) break;
        if (len < (int)sizeof(OneFamilyAudioHeader)) continue;
        OneFamilyAudioHeader hdr;
        memcpy(&hdr, pkt, sizeof(hdr));
        if (hdr.magic != OF_AUDIO_PACKET_MAGIC || hdr.version != OF_AUDIO_PACKET_VERSION ||
            hdr.frames != OF_AUDIO_FRAME_FRAMES ||
            len < (int)(sizeof(hdr) + hdr.frames * 4u)) continue;
        const int16_t *pcm = (const int16_t *)(pkt + sizeof(hdr));
        bool any = false;
        for (uint32_t i = 0; i < hdr.frames * 2u; ++i) {
            if (pcm[i] != 0) { any = true; break; }
        }
        if (!s_audio.active) {
            if (!any) continue;
            BtDevice *target = ds_audio_pick_target(hdr.user_id);
            if (!target) continue;
            if (s_audio.pending_target != 0 && s_audio.pending_target != target->address) ds_audio_clear_queue();
            s_audio.pending_target = target->address;
            s_audio.saw_signal = true;
        } else {
            BtDevice *target = ds_audio_pick_target(hdr.user_id);
            if (target && target->address != s_audio.address) continue;
        }
        if (s_audio.q_count >= DS_AUDIO_QUEUE_FRAMES) {
            s_audio.q_tail = (uint16_t)((s_audio.q_tail + 1u) % DS_AUDIO_QUEUE_FRAMES);
            s_audio.q_count--;
            s_audio.dropped++;
        }
        memcpy(s_audio.queue[s_audio.q_head], pcm, hdr.frames * 4u);
        s_audio.q_head = (uint16_t)((s_audio.q_head + 1u) % DS_AUDIO_QUEUE_FRAMES);
        s_audio.q_count++;
        s_audio.last_packet_us = now_us;
        if (any) s_audio.last_signal_us = now_us;
    }
}

static void dualsense_audio_poll(uint64_t now_us) {
    ds_audio_update_marker(now_us);
    if (s_spk_address) {
        if (s_audio.active) dualsense_audio_stop("speaker test", true);
        return;
    }
    uint8_t vol = dualsense_speaker_volume();
    if (s_audio.active && (!ds_audio_wanted() || s_audio_address == 0)) {
        dualsense_audio_stop("turned off", true);
    }
    if (s_audio.active) {
        BtDevice *dev = bt_dev_find(s_audio_address);
        if (!dev || !dev->connected || !dev->capacity_patched) {
            dualsense_audio_stop((!dev || !dev->connected) ? "disconnected" : "link changed",
                                 dev && dev->connected);
        }
    }
    if (s_audio.marker_on && ds_audio_net_init(now_us)) {
        ds_audio_receive(now_us);
    }
    if (!s_audio.active) {
        if (s_audio.saw_signal && s_audio.q_count > 0 && s_audio.pending_target != 0) {
            BtDevice *dev = bt_dev_find(s_audio.pending_target);
            if (dev) {
                if (ds_audio_start(dev, now_us)) {
                    s_audio.pending_target = 0;
                }
            } else {
                ds_audio_clear_queue();
                s_audio.pending_target = 0;
            }
        }
        return;
    }
    BtDevice *dev = bt_dev_find(s_audio_address);
    if (!dev) {
        dualsense_audio_stop("device gone", false);
        return;
    }
    // Stop after 5 s of pure silence or when the game stops writing PADSPK. GTA V keeps the
    // port open and writes zeros for the rest of the game, so the audio stream must end by
    // itself; the normal 0x31 report path then handles vibration without holding the fast link.
    if (now_us - s_audio.last_packet_us > DS_AUDIO_IDLE_US ||
        now_us - s_audio.last_signal_us > DS_AUDIO_SILENCE_US) {
        dualsense_audio_stop("silent", true);
        return;
    }
    if (now_us >= s_audio.next_send_us) {
        if (!s_audio.has_pending && s_audio.q_count > 0) {
            if (!ds_audio_encode_pending()) return;
        }
        if (s_audio.has_pending) {
            uint8_t out[SPK_REPORT_SIZE];
            ds_audio_build_report(out, dev, s_audio.pending, s_audio.pending_len, s_audio.counter, vol);
            uint32_t rc = speaker_send(dev, out, SPK_REPORT_SIZE);
            if (rc == 0) {
                s_audio.has_pending = false;
                s_audio.sent++;
                s_audio.counter++;
                s_audio.next_send_us += DS_AUDIO_INTERVAL_US;
                // If a long stall put the schedule over one frame behind, resync once.
                if (s_audio.next_send_us <= now_us) s_audio.next_send_us = now_us + DS_AUDIO_INTERVAL_US;
            } else if (rc == SPK_BUSY) {
                s_audio.busy++;
            } else {
                s_audio.errors++;
                daemon_log(LOG_LEVEL_WARN, "DualSense audio: report send failed (0x%08X)", rc);
                dualsense_audio_stop("send error", true);
                s_audio.start_retry_us = now_us + 5000000ULL; // not again at the next sound
            }
        }
    }
}

static void dualsense_audio_shutdown(void) {
    if (s_audio.active) dualsense_audio_stop("shutdown", true);
    ds_audio_opus_close();
    ds_audio_net_close();
    if (s_audio.marker_on) {
        daemon_sys_unlink(OF_AUDIO_MARKER_FILE);
        s_audio.marker_on = false;
    }
}

// -------------------------------------------------------------
// Disconnect test (Issues #120, #125)
// -------------------------------------------------------------
// Turning a silent controller off and on often makes it work, so OneFamily could drop such a connection by
// itself. The kernel request found by @MaCHeaMaRoBi (Issue #154) sends a HIDP Virtual Cable Unplug, which may
// also make the controller forget the console. It is therefore tried once, only when DISC_REQUEST_FILE exists
// and on FW 9.00, where the request was analysed.
#define DISC_REQUEST_FILE "/data/onefamily/disconnect.test"
#define DISC_IOCTL        0x8008620BUL  // argument: 8-byte controller address
#define DISC_WAIT_US      5000000ULL

static uint64_t s_disc_address = 0, s_disc_start_us = 0;

static void disconnect_test_poll(uint64_t now_us) {
    static uint64_t s_next_check_us = 0;
    if (s_disc_address) {
        BtDevice *cur = bt_dev_find(s_disc_address);
        bool gone = !cur || cur->last_ev_type == 0x19;
        if (!gone && now_us < s_disc_start_us + DISC_WAIT_US) return;
        daemon_log(LOG_LEVEL_INFO, "Disconnect test: %s after %llu ms", gone ? "controller disconnected" : "still connected",
                   (unsigned long long)((now_us - s_disc_start_us) / 1000ULL));
        daemon_notify(gone ? "OneFamily: disconnected, now press PS on the controller" : "OneFamily: the controller did not disconnect");
        s_disc_address = 0;
        return;
    }
    if (s_spk_address || now_us < s_next_check_us) return;
    s_next_check_us = now_us + 2000000ULL;

    // A silent controller first, otherwise any one that is still linked
    BtDevice *dev = NULL;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *cur = &s_devices[i];
        if (!cur->address || cur->last_ev_type == 0x19) continue;
        if (!dev || (!dev->silent && cur->silent)) dev = cur;
    }
    if (!dev || !ext_marker_exists(DISC_REQUEST_FILE)) return;
    // Removed before anything else, so a crash can never repeat the test at the next start
    daemon_sys_unlink(DISC_REQUEST_FILE);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (ext_marker_exists(DISC_REQUEST_FILE)) {
        s_next_check_us = ~0ULL;
        daemon_log(LOG_LEVEL_WARN, "Disconnect test: cannot delete %s, not started", DISC_REQUEST_FILE);
        return;
    }
    if (s_current_fw_bcd != 0x0900) {
        daemon_log(LOG_LEVEL_WARN, "Disconnect test not started: FW 0x%04X", s_current_fw_bcd);
        daemon_notify("OneFamily: the disconnect test needs FW 9.00");
        return;
    }

    bt_log_link_state(dev, "before the disconnect test");
    daemon_log(LOG_LEVEL_INFO, "Disconnect test: asking 0x%llX to disconnect (reports=%u, silent=%d)",
               (unsigned long long)dev->address, dev->reports_seen, dev->silent);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
    uint64_t address = dev->address;
    long rc = daemon_syscall(SYS_IOCTL, (long)s_bt_fd, DISC_IOCTL, (long)&address);
    daemon_log(LOG_LEVEL_INFO, "Disconnect test: request result 0x%08X", (uint32_t)rc);
    if (rc != 0) {
        daemon_notify("OneFamily: disconnect test failed (0x%08X)", (uint32_t)rc);
        return;
    }
    s_disc_address = address;
    s_disc_start_us = now_us;
}

// -------------------------------------------------------------
// Pairing fix and pairing test (Issues #120, #125, #152, #154)
// -------------------------------------------------------------
// Right after pairing, a DualSense often sends two reports and then nothing. In those connections the console opened
// the HID channels twice (event 0x1A comes twice). Analysis by @ezecernadas (FW 12.50) and @MaCHeaMaRoBi (FW 9.00):
// HCI event 0x30 (Encryption Key Refresh Complete) runs the link state machine a second time, before HID is ready.
//
//   F6 40 36 01        test byte [rax+0x36], 1
//   8B 4D xx           mov  ecx, [rbp-xx]          ; status
//   0F 84 rel32        je   target                 ; <- patched: goes to the exit
//   48 89 C7 85 C9     mov  rdi, rax / test ecx, ecx
//   0F 85 rel32        jne  exit - 5               ; a call right before the exit
//   E8 rel32 E9 rel32  call ... / jmp exit
//   target: 0F B6 F1 48 89 C7 31 D2 E8 rel32 E9 rel32   ; state machine, then jmp exit
//
// The target does nothing else. On FW 9.00, 12.50 and 14.02 people confirmed that it works, so it is on by default there
// (dualsense_pairing_fix = 0 turns it off). On the other firmwares PAIR_REQUEST_FILE turns it on until the console
// restarts or OneFamily stops.
#define PAIR_REQUEST_FILE "/data/onefamily/pairing.test"
// On disk from before the automatic patch until the console has survived for a while. If it is still there at the
// next start, that start goes without the patch: a crash can never repeat itself at every start.
#define PAIR_PENDING_FILE "/data/onefamily/pairing.pending"
#define PAIR_GUARD_US     30000000ULL

struct RefreshRequest {
    uint32_t fw_version;
    uint32_t matches;     // Output: places with the whole sequence above
    uint32_t jump;        // Output: offset of the je, 0 = not usable
    uint32_t from, to;    // Output: its displacement now, and the one that reaches the exit
    uint32_t detail;      // Output: why a known firmware was refused
    uint8_t  code[48];    // Output: code from 7 bytes before the je, for the log
};

struct RefreshWrite {
    uint32_t jump, from, to;
};

struct RefreshArgs {
    void* function;
    void* request;
};

// Destination of a 32-bit relative jump or call whose displacement is at `at`; 0 outside the scan window
static uint32_t code_dest(const uint8_t *base, uint32_t at) {
    int64_t dest = (int64_t)at + 4 + (int32_t)code_u32(base + at);
    if (dest < (int64_t)AOB_SAFE_SCAN_START + 0x100 || dest > (int64_t)AOB_SAFE_SCAN_END - 0x100) return 0;
    return (uint32_t)dest;
}

// Exit reached by the jump target: its only call is followed by a jmp
static uint32_t refresh_exit(const uint8_t *base, uint32_t target) {
    for (uint32_t i = 0; i <= 0x10; ++i) {
        if (base[target + i] == 0xE8 && base[target + i + 5] == 0xE9) return code_dest(base, target + i + 6);
    }
    return 0;
}

static bool refresh_sequence_at(const uint8_t *base, uint32_t jump) {
    const uint8_t *c = base + jump;
    if (c[-7] != 0xF6 || c[-6] != 0x40 || c[-5] != 0x36 || c[-4] != 0x01 || c[-3] != 0x8B || c[-2] != 0x4D ||
        c[0] != 0x0F || c[1] != 0x84 || c[6] != 0x48 || c[7] != 0x89 || c[8] != 0xC7 || c[9] != 0x85 || c[10] != 0xC9 ||
        c[11] != 0x0F || c[12] != 0x85 || c[17] != 0xE8 || c[22] != 0xE9) return false;
    uint32_t target = code_dest(base, jump + 2), failed = code_dest(base, jump + 13), out = code_dest(base, jump + 23);
    if (!target || !failed || !out || failed + 5 != out || base[failed] != 0xE8) return false;
    const uint8_t *t = base + target;
    return t[0] == 0x0F && t[1] == 0xB6 && t[2] == 0xF1 && t[3] == 0x48 && t[4] == 0x89 && t[5] == 0xC7 &&
           t[6] == 0x31 && t[7] == 0xD2 && t[8] == 0xE8 && refresh_exit(base, target) == out;
}

// Only reads kernel code, inside the window already covered by the allowlist scan
static int find_refresh_jump(const uint8_t *base, struct RefreshRequest *r) {
    r->matches = r->jump = r->from = r->to = r->detail = 0;
    uint32_t found = 0, known = 0, known_exit = 0;
    for (uint32_t a = AOB_SAFE_SCAN_START + 0x100; a < AOB_SAFE_SCAN_END - 0x100; ++a) {
        if (base[a] != 0x0F || base[a + 1] != 0x84 || !refresh_sequence_at(base, a)) continue;
        found = a;
        r->matches++;
    }
    // Read from the kernel of these firmwares by the testers
    if (r->fw_version == 0x0900) { known = 0x5A2E81; known_exit = 0x5A538F; }
    if (r->fw_version == 0x1250) { known = 0x5A1B41; known_exit = 0x5A404F; }
    if (r->fw_version == 0x1402) { known = 0x5A2AE1; known_exit = 0x5A4FEF; }

    uint32_t jump = known ? known : found;
    if (jump) {
        for (uint32_t i = 0; i < sizeof(r->code); ++i) r->code[i] = base[jump - 7 + i];
    }
    if (known) {
        if (base[known] != 0x0F || base[known + 1] != 0x84) r->detail = 1;
        else if (code_u32(base + known + 2) == known_exit - (known + 6) && refresh_exit(base, known + 6 + 0x781) == known_exit) {
            // Left by a payload that was loaded before and did not stop cleanly
            r->jump = known;
            r->from = 0x781;
            r->to = known_exit - (known + 6);
            r->detail = 4;
            return 0;
        }
        else if (code_u32(base + known + 2) != 0x781) r->detail = 1;
        else if (refresh_exit(base, known + 6 + 0x781) != known_exit) r->detail = 2;
        else if (r->matches > 1 || (r->matches == 1 && found != known)) r->detail = 3;
        if (r->detail) return 2;
    } else if (r->matches != 1) {
        return 2;
    }
    r->jump = jump;
    r->from = code_u32(base + jump + 2);
    r->to = refresh_exit(base, code_dest(base, jump + 2)) - (jump + 6);
    return 0;
}

static int read_refresh_jump(void* thread, struct RefreshArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    return find_refresh_jump((const uint8_t*)base, args->request);
}

static bool refresh_write_allowed(const uint8_t *base, const struct RefreshWrite *w) {
    return w->jump >= AOB_SAFE_SCAN_START && w->jump <= AOB_SAFE_SCAN_END - 6 && base[w->jump] == 0x0F &&
           base[w->jump + 1] == 0x84 && code_u32(base + w->jump + 2) == w->from;
}

static int write_refresh_jump(void* thread, struct RefreshArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct RefreshWrite *w = args->request;
    if (!refresh_write_allowed((const uint8_t*)base, w)) return 2;

    uint64_t flags, cr0;
    __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
    uint64_t writable = cr0 & ~(1UL << 16);
    __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");
    *(volatile uint32_t*)(base + w->jump + 2) = w->to; // one write: the jump is always either the old or the new one
    __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    return 0;
}

static void pairing_test_start(bool automatic) {
    const char *name = automatic ? "Pairing fix" : "Pairing test";
    struct RefreshRequest req;
    memset(&req, 0, sizeof(req));
    req.fw_version = s_current_fw_bcd;
    long rc = daemon_syscall(SYS_KEXEC, (long)read_refresh_jump, (long)&req, 0);
    daemon_log(LOG_LEVEL_INFO, "%s: FW 0x%04X, rc=%ld, matches=%u, jump=0x%06X, 0x%X -> 0x%X, detail=%u",
               name, s_current_fw_bcd, rc, req.matches, req.jump, req.from, req.to, req.detail);
    char hex[2 * sizeof(req.code) + 1];
    for (uint32_t i = 0; i < sizeof(req.code); ++i) snprintf(hex + 2 * i, 3, "%02X", req.code[i]);
    daemon_log(LOG_LEVEL_INFO, "%s: code %s", name, hex);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "%s not started: kernel code not recognised, nothing was changed", name);
        if (!automatic) daemon_notify("OneFamily: pairing test not started, see the log");
        return;
    }

    bool already = req.detail == 4;
    struct RefreshWrite w = { req.jump, req.from, req.to };
    if (!already) {
        if (automatic && !ext_write_marker(PAIR_PENDING_FILE)) {
            daemon_sys_unlink(PAIR_PENDING_FILE);
            daemon_log(LOG_LEVEL_WARN, "%s: crash guard not writable, nothing was changed", name);
            return;
        }
        s_refresh.pending_us = automatic ? daemon_sys_time_us() : 0;
        daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
        rc = daemon_syscall(SYS_KEXEC, (long)write_refresh_jump, (long)&w, 0);
    }
    if (rc == 0) {
        s_refresh.active = true;
        s_refresh.automatic = automatic;
        s_refresh.jump = w.jump;
        s_refresh.from = w.from;
        s_refresh.to = w.to;
    }
    daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "%s: %s (rc=%ld)", name,
               rc != 0 ? "FAILED" : already ? "already on" : "on", rc);
    if (!automatic) daemon_notify(rc == 0 ? "OneFamily: pairing test on until the PS4 restarts" : "OneFamily: pairing test failed");
}

static void pairing_guard_done(void) {
    if (!s_refresh.pending_us) return;
    s_refresh.pending_us = 0;
    daemon_sys_unlink(PAIR_PENDING_FILE);
}

static void pairing_test_restore(void) {
    s_refresh.tried = false; // the automatic fix comes back when Bluetooth starts again
    if (s_refresh.active) {
        struct RefreshWrite w = { s_refresh.jump, s_refresh.to, s_refresh.from };
        long rc = daemon_syscall(SYS_KEXEC, (long)write_refresh_jump, (long)&w, 0);
        s_refresh.active = false;
        daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "Pairing %s: off, kernel code restored (rc=%ld)",
                   s_refresh.automatic ? "fix" : "test", rc);
    }
    pairing_guard_done();
}

// Firmwares where the change worked on a console: on by itself, once for each start of Bluetooth
static void pairing_fix_poll(uint64_t now_us) {
    static bool s_checked = false, s_skip = false;
    if (s_refresh.pending_us && now_us - s_refresh.pending_us >= PAIR_GUARD_US) pairing_guard_done();
    if (s_current_fw_bcd != 0x0900 && s_current_fw_bcd != 0x1250 && s_current_fw_bcd != 0x1402) return;
    if (!g_daemon_config.dualsense_pairing_fix) {
        if (s_refresh.active && s_refresh.automatic) pairing_test_restore();
        s_refresh.tried = false;
        return;
    }
    if (!s_checked) {
        s_checked = true;
        s_skip = ext_marker_exists(PAIR_PENDING_FILE);
        if (s_skip) {
            daemon_sys_unlink(PAIR_PENDING_FILE);
            daemon_log(LOG_LEVEL_WARN, "Pairing fix: the console stopped right after the last start, off until the next one");
            daemon_notify("OneFamily: pairing fix off until the next restart");
        }
    }
    if (s_skip || s_refresh.active || s_refresh.again || s_refresh.tried) return;
    s_refresh.tried = true;
    pairing_test_start(true);
}

static void pairing_test_poll(uint64_t now_us) {
    static uint64_t s_next_check_us = 0;
    pairing_fix_poll(now_us);
    if (s_refresh.active) return;
    if (s_refresh.again) {
        s_refresh.again = false;
        pairing_test_start(false);
        return;
    }
    if (now_us < s_next_check_us) return;
    s_next_check_us = now_us + 2000000ULL;
    if (!ext_marker_exists(PAIR_REQUEST_FILE)) return;
    // Removed before anything else, so a crash can never repeat the test at the next start
    daemon_sys_unlink(PAIR_REQUEST_FILE);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (ext_marker_exists(PAIR_REQUEST_FILE)) {
        s_next_check_us = ~0ULL;
        daemon_log(LOG_LEVEL_WARN, "Pairing test: cannot delete %s, not started", PAIR_REQUEST_FILE);
        return;
    }
    pairing_test_start(false);
}

// -------------------------------------------------------------
// Reconnection fix (Issues #120, #152)
// -------------------------------------------------------------
// When a paired controller calls the console, the kernel accepts with "I become central": a role switch during the
// connection. A DualSense CFI-ZCT2W often goes silent then. @ezecernadas measured on FW 12.50 that it reconnects 10
// times out of 24 that way, and 20 out of 20 when the switch comes after the HID channels are open. So, only for the
// DualSense (054C:0CE6):
//
//   accept   the DualSense stays central: role 1 in HCI Accept_Connection_Request, and the link is not marked as
//            "waiting for the role switch" (0x200 at link + 0x18)
//   sniff    HID is open, the kernel would send Sniff_Mode. If the link still waits in ctx + 0x4B9D0, start its
//            own 100 ms timer instead, whose function sends Switch_Role
//   event    Role_Change without error: send the Sniff_Mode left out before; the kernel then goes on as usual
//   failed   Role_Change with an error: up to three more attempts, then Sniff_Mode with the roles as they are
//
// Every other controller takes the same path as before. The new code goes into the padding between two functions, and
// each of the four places changes with one write. The function that handles the HCI events has the same layout on
// 9.00, 12.50 and 14.02, so every place is at a known distance from the jump of the pairing fix; all of them are
// compared with the expected code first. On by default where the change was measured or the kernel was read
// (dualsense_reconnect_fix = 0 turns it off); on the other firmwares only with RECON_REQUEST_FILE.
#define RECON_REQUEST_FILE "/data/onefamily/reconnect.test"
// On disk from before the change until a DualSense has been connected for a while, because the new code only runs
// then. RECON_OK_FILE remembers that it worked once: from then on a time without problems is enough.
#define RECON_PENDING_FILE "/data/onefamily/reconnect.pending"
#define RECON_OK_FILE      "/data/onefamily/reconnect.ok"
#define RECON_GUARD_US     30000000ULL
#define RECON_PAUSE_US     5000000ULL  // the switch happens within this time after the first report
#define RECON_QUIET_US     150000ULL   // and stops the reports for about 0.6 s
#define RECON_MAX_GAPS     64
#define RECON_MIN_GAP      13          // the longest instruction (8) and a jump (5)
#define RECON_SITES        4

struct ReconRequest {
    uint32_t fw_version;
    uint32_t jump;         // Input: jump of the pairing fix if it is already known. Output: the one used
    uint32_t detail;       // Output: first check that failed, 0 = all right
    uint32_t sniffs;       // Output: places that send Sniff_Mode for a controller
    uint32_t accept, sniff, event, failed; // Output: the four places
    uint32_t hci, tpl, timer_set, timer_fn;
    uint32_t gap_count;
    struct { uint32_t at, size; } gaps[RECON_MAX_GAPS];
};

struct ReconPiece {
    uint32_t at;
    uint8_t  size;
    uint8_t  before[15], after[15];
};

struct ReconWrite {
    uint32_t count;
    bool     code;         // the four places: one write each
    struct ReconPiece piece[RECON_MAX_GAPS];
};

static bool code_is(const uint8_t *code, const char *expected, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) {
        if (code[i] != (uint8_t)expected[i]) return false;
    }
    return true;
}
#define CODE_IS(at, text) code_is(base + (at), text, sizeof(text) - 1)

#define RECON_9(offset) (jump + (offset) - 0x5A2E81u) // place in the event function, by its address on FW 9.00

static bool recon_sniff_at(const uint8_t *base, uint32_t a) {
    return CODE_IS(a, "\x0F\xB7\x4B\x48\x48\x8B\x3B\x48\x8D\x15") &&                      // movzx ecx, [rbx+0x48] / mov rdi, [rbx] / lea rdx
           CODE_IS(a + 14, "\xBE\x03\x08\x00\x00\x45\x89\xC1\x31\xC0\x6A\x00\x41\x57\xE8") && // Sniff_Mode, r15 = attempts
           CODE_IS(a + 33, "\x48\x83\xC4\x10\x45\x84\xE4\x75\x27");
}

// Only reads. The gaps are the padding after "pop rbp; ret" and before the start of the next function
static int find_reconnect_places(const uint8_t *base, struct ReconRequest *r) {
    r->detail = r->sniffs = r->gap_count = 0;
    if (!r->jump) {
        struct RefreshRequest found;
        found.fw_version = r->fw_version;
        if (find_refresh_jump(base, &found) != 0) { r->detail = 1; return 2; }
        r->jump = found.jump;
    }
    uint32_t jump = r->jump;
    if (jump < AOB_SAFE_SCAN_START + 0x3000 || jump > AOB_SAFE_SCAN_END - 0x4000) { r->detail = 1; return 2; }

    // Accept_Connection_Request: rbx = context, r14 = device
    r->accept = RECON_9(0x5A525D);
    if (!CODE_IS(RECON_9(0x5A44AC), "\x41\xF6\x46\x26\x44\x0F\x85") ||
        !CODE_IS(RECON_9(0x5A5211), "\x80\x4B\x19\x02\x49\x89\x98\xD0\xB9\x04\x00") ||
        !CODE_IS(RECON_9(0x5A5255), "\x48\x89\xDF\xBE\x09\x04\x00\x00")) { r->detail = 2; return 2; }
    if (base[r->accept] == 0xE8 && base[r->accept + 5] == 0xE8) { r->detail = 8; return 2; } // left by a payload that did not stop cleanly
    if (!CODE_IS(r->accept, "\x45\x31\xC0\x31\xC0\xE8")) { r->detail = 2; return 2; }
    r->hci = code_dest(base, RECON_9(0x5A5263));

    // Role_Change without error: r14 = link, eax = its flags before the event
    r->event = RECON_9(0x5A354C);
    if (!CODE_IS(RECON_9(0x5A3541), "\x81\xE1\xFF\xFD\xFF\xFF\xA9\x00\x40\x00\x00\x41\x89\x4E\x18\x74\x6F") ||
        !CODE_IS(RECON_9(0x5A35C1), "\x48\x8B\xBD\x68\xFF\xFF\xFF\x48\x8D\x15") ||
        !CODE_IS(RECON_9(0x5A35CF), "\x4C\x3B\xB7\xD0\xB9\x04\x00\x0F\x85") ||
        !CODE_IS(RECON_9(0x5A35DC), "\x48\xC7\x87\xD0\xB9\x04\x00\x00\x00\x00\x00")) { r->detail = 3; return 2; }

    // Role_Change with an error, and the attempts the kernel makes itself for other links
    r->failed = RECON_9(0x5A288C);
    if (!CODE_IS(RECON_9(0x5A287D), "\x81\xC9\x00\x02\x00\x00\xA9\x00\x40\x00\x00\x41\x89\x4E\x18\x0F\x84\x04\x2B\x00\x00") ||
        !CODE_IS(RECON_9(0x5A2892), "\x41\x8B\x46\x24\xFF\xC0\x83\xF8\x09\x41\x89\x46\x24\x0F\x8F") ||
        !CODE_IS(RECON_9(0x5A28A5), "\x4C\x89\xF7\x48\x8D\x35") ||
        !CODE_IS(RECON_9(0x5A28AF), "\xB9\xA0\x86\x01\x00\x4C\x89\xF2\x48\x83\xC7\x28\xE8")) { r->detail = 4; return 2; }
    r->timer_fn = code_dest(base, RECON_9(0x5A28AB));
    r->timer_set = code_dest(base, RECON_9(0x5A28BC));

    // The function of the timer sends Switch_Role to its link
    if (!r->timer_fn || !r->timer_set || !r->hci || !CODE_IS(r->timer_fn, "\x55\x48\x89\xE5\x48\x85\xFF\x74") ||
        !CODE_IS(r->timer_fn + 0x21, "\xBE\x0B\x08\x00\x00\x45\x31\xC0\x48\x8B\x07\x48\x8B\x4F\x30")) { r->detail = 5; return 2; }

    for (uint32_t a = AOB_SAFE_SCAN_START + 0x200; a < AOB_SAFE_SCAN_END - 0x100; ++a) {
        if (base[a] == 0x0F && base[a + 1] == 0xB7 && recon_sniff_at(base, a)) {
            r->sniff = a;
            r->sniffs++;
        } else if (r->gap_count < RECON_MAX_GAPS && base[a] == 0x90 && base[a - 1] == 0xC3 && base[a - 2] == 0x5D) {
            uint32_t size = 1;
            while (size < 16 && base[a + size] == 0x90) ++size;
            if (size >= RECON_MIN_GAP && size < 16 && ((a + size) & 15) == 0 && CODE_IS(a + size, "\x55\x48\x89\xE5")) {
                r->gaps[r->gap_count].at = a;
                r->gaps[r->gap_count++].size = size;
            }
        }
    }
    // The same function compares the IDs of the device with those of the DualShock 4
    if (r->sniffs != 1 || code_dest(base, r->sniff + 29) != r->hci ||
        !CODE_IS(r->sniff - 0x1A2, "\x0F\xB7\x48\x28\x81\xF9\x4C\x05\x00\x00\x0F\x85")) { r->detail = 6; return 2; }
    int64_t tpl = (int64_t)r->sniff + 14 + (int32_t)code_u32(base + r->sniff + 10);
    if (tpl < 0x500000 || tpl >= 0xCF0000 || !CODE_IS((uint32_t)tpl, "22222\0")) { r->detail = 7; return 2; }
    r->tpl = (uint32_t)tpl;
    return 0;
}

static int read_reconnect_places(void* thread, struct RefreshArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    return find_reconnect_places((const uint8_t*)base, args->request);
}

// The new code. "to" is a place in the kernel, or one of the labels below
enum { RL_NONE, RL_ACCEPT, RL_OTHER, RL_SNIFF, RL_LATE, RL_EVENT, RL_SEND, RL_FAILED, RL_COUNT };
struct ReconOp {
    uint8_t     label;   // this instruction is a place others jump to
    uint8_t     size;    // with the 4 bytes of the distance, if "to" is there
    const char *bytes;
    uint32_t    to;
};

static bool recon_ends(const struct ReconOp *op) {
    return (uint8_t)op->bytes[0] == 0xE9 || (uint8_t)op->bytes[0] == 0xC3;
}

static void recon_distance(uint8_t *field, uint32_t field_at, uint32_t to) {
    uint32_t d = to - (field_at + 4);
    for (int i = 0; i < 4; ++i) field[i] = (uint8_t)(d >> (8 * i));
}

// Puts the instructions one after the other into the gaps, with a jump at the end of each. False if they do not fit
static bool recon_build(const struct ReconRequest *r, struct ReconWrite *code, struct ReconWrite *sites) {
    uint32_t jump = r->jump;
    const uint32_t go_on = RECON_9(0x5A35C1), leave = RECON_9(0x5A5396), again = RECON_9(0x5A28A5);
    const struct ReconOp ops[] = {
        { RL_ACCEPT, 3, "\x45\x31\xC0", 0 },                      // xor r8d, r8d: role 0
        { 0, 8, "\x41\x81\x7E\x28\x4C\x05\xE6\x0C", 0 },          // cmp dword [r14+0x28], 0x0CE6054C
        { 0, 6, "\x0F\x85", RL_OTHER },                           // jne
        { 0, 7, "\x48\x8B\x83\xD0\xB9\x04\x00", 0 },              // mov rax, [rbx+0x4B9D0]: the link
        { 0, 4, "\x80\x60\x19\xFD", 0 },                          // and byte [rax+0x19], 0xFD
        { 0, 3, "\x41\xFF\xC0", 0 },                              // inc r8d: role 1
        { RL_OTHER, 2, "\x31\xC0", 0 },                           // xor eax, eax
        { 0, 1, "\xC3", 0 },                                      // ret

        { RL_SNIFF, 3, "\x48\x8B\x3B", 0 },                       // mov rdi, [rbx]
        { 0, 7, "\x48\x39\x9F\xD0\xB9\x04\x00", 0 },              // cmp [rdi+0x4B9D0], rbx
        { 0, 6, "\x0F\x84", RL_LATE },                            // je
        { 0, 4, "\x0F\xB7\x4B\x48", 0 },                          // movzx ecx, word [rbx+0x48]
        { 0, 5, "\xE9", r->sniff + 7 },                           // back to the kernel
        { RL_LATE, 4, "\x48\x8D\x7B\x28", 0 },                    // lea rdi, [rbx+0x28]: the timer of the link
        { 0, 7, "\x48\x8D\x35", r->timer_fn },                    // lea rsi
        { 0, 5, "\xB9\xA0\x86\x01\x00", 0 },                      // mov ecx, 100000 us
        { 0, 3, "\x48\x89\xDA", 0 },                              // mov rdx, rbx
        { 0, 5, "\xE8", r->timer_set },
        { 0, 5, "\xE9", r->sniff + 0x51 },                        // after the part that sends Sniff_Mode

        { RL_EVENT, 4, "\x41\x89\x4E\x18", 0 },                   // mov [r14+0x18], ecx: the instruction replaced
        { 0, 3, "\xF6\xC4\x02", 0 },                              // test ah, 2: a usual link was waiting for this
        { 0, 6, "\x0F\x85", go_on },
        { 0, 3, "\x49\x8B\x3E", 0 },                              // mov rdi, [r14]
        { 0, 7, "\x4C\x39\xB7\xD0\xB9\x04\x00", 0 },              // cmp [rdi+0x4B9D0], r14
        { 0, 6, "\x0F\x85", go_on },
        { RL_SEND, 5, "\x41\x0F\xB7\x4E\x48", 0 },                // movzx ecx, word [r14+0x48]
        { 0, 7, "\x48\x8D\x15", r->tpl },                         // lea rdx
        { 0, 5, "\xBE\x03\x08\x00\x00", 0 },                      // mov esi, 0x803: Sniff_Mode
        { 0, 6, "\x41\xB8\x12\x00\x00\x00", 0 },                  // mov r8d, 0x12
        { 0, 6, "\x41\xB9\x12\x00\x00\x00", 0 },                  // mov r9d, 0x12
        { 0, 2, "\x31\xC0", 0 },                                  // xor eax, eax
        { 0, 2, "\x6A\x00", 0 },                                  // push 0
        { 0, 2, "\x6A\x01", 0 },                                  // push 1
        { 0, 5, "\xE8", r->hci },
        { 0, 4, "\x48\x83\xC4\x10", 0 },                          // add rsp, 16
        { 0, 5, "\xE9", go_on },

        { RL_FAILED, 3, "\xF6\xC4\x02", 0 },                      // test ah, 2
        { 0, 6, "\x0F\x85", leave },
        { 0, 3, "\x49\x8B\x3E", 0 },                              // mov rdi, [r14]
        { 0, 7, "\x4C\x39\xB7\xD0\xB9\x04\x00", 0 },              // cmp [rdi+0x4B9D0], r14
        { 0, 6, "\x0F\x85", leave },
        { 0, 5, "\x41\x80\x66\x19\xFD", 0 },                      // and byte [r14+0x19], 0xFD
        { 0, 4, "\x41\xFF\x46\x24", 0 },                          // inc dword [r14+0x24]: attempts
        { 0, 5, "\x41\x83\x7E\x24\x03", 0 },                      // cmp dword [r14+0x24], 3
        { 0, 6, "\x0F\x8E", again },                              // jle: the kernel starts the timer
        { 0, 5, "\xE9", RL_SEND },
    };
    enum { OPS = sizeof(ops) / sizeof(ops[0]) };
    uint32_t at[OPS], place[RL_COUNT] = { 0 }, used = 0;
    uint8_t in[OPS];
    memset(code, 0, sizeof(*code));
    memset(sites, 0, sizeof(*sites));
    if (r->gap_count == 0) return false;

    struct ReconPiece *p = &code->piece[0];
    code->count = 1;
    p->at = r->gaps[0].at;
    p->size = (uint8_t)r->gaps[0].size;
    memset(p->before, 0x90, sizeof(p->before));
    memset(p->after, 0x90, sizeof(p->after));
    for (uint32_t i = 0; i < OPS; ++i) {
        if (used + ops[i].size + (recon_ends(&ops[i]) ? 0u : 5u) > p->size) {
            if (code->count >= r->gap_count || code->count >= RECON_MAX_GAPS) return false;
            struct ReconPiece *next = &code->piece[code->count];
            next->at = r->gaps[code->count].at;
            next->size = (uint8_t)r->gaps[code->count++].size;
            memset(next->before, 0x90, sizeof(next->before));
            memset(next->after, 0x90, sizeof(next->after));
            if (i > 0 && !recon_ends(&ops[i - 1])) {
                p->after[used] = 0xE9;
                recon_distance(p->after + used + 1, p->at + used + 1, next->at);
            }
            p = next;
            used = 0;
        }
        at[i] = p->at + used;
        in[i] = (uint8_t)(code->count - 1);
        if (ops[i].label) place[ops[i].label] = at[i];
        memcpy(p->after + used, ops[i].bytes, ops[i].to ? ops[i].size - 4u : ops[i].size);
        used += ops[i].size;
    }
    for (uint32_t i = 0; i < OPS; ++i) {
        if (!ops[i].to) continue;
        uint32_t field = at[i] + ops[i].size - 4;
        recon_distance(code->piece[in[i]].after + (field - code->piece[in[i]].at), field, ops[i].to < RL_COUNT ? place[ops[i].to] : ops[i].to);
    }

    // The four places. "failed" and "event" first: nothing reaches their new code before "accept" is changed
    static const struct { uint8_t size, old[6], start[2], start_size, label; } site[RECON_SITES] = {
        { 6, { 0x0F, 0x84, 0x04, 0x2B, 0x00, 0x00 }, { 0x0F, 0x84 }, 2, RL_FAILED },
        { 6, { 0x41, 0x89, 0x4E, 0x18, 0x74, 0x6F }, { 0x0F, 0x84 }, 2, RL_EVENT },
        { 5, { 0x0F, 0xB7, 0x4B, 0x48, 0x48 },       { 0xE9 },       1, RL_SNIFF },
        { 5, { 0x45, 0x31, 0xC0, 0x31, 0xC0 },       { 0xE8 },       1, RL_ACCEPT },
    };
    const uint32_t where[RECON_SITES] = { r->failed, r->event, r->sniff, r->accept };
    sites->code = true;
    sites->count = RECON_SITES;
    for (int i = 0; i < RECON_SITES; ++i) {
        struct ReconPiece *s = &sites->piece[i];
        s->at = where[i];
        s->size = site[i].size;
        memcpy(s->before, site[i].old, site[i].size);
        memcpy(s->after, site[i].start, site[i].start_size);
        recon_distance(s->after + site[i].start_size, s->at + site[i].start_size, place[site[i].label]);
    }
    return true;
}

static void recon_swap(struct ReconWrite *w) { // to put everything back, in the opposite order
    for (uint32_t i = 0, j = w->count; i < j; ++i) {
        struct ReconPiece *p = &w->piece[i];
        for (uint32_t k = 0; k < sizeof(p->before); ++k) {
            uint8_t b = p->before[k];
            p->before[k] = p->after[k];
            p->after[k] = b;
        }
    }
    for (uint32_t i = 0; i < w->count / 2; ++i) {
        struct ReconPiece p = w->piece[i];
        w->piece[i] = w->piece[w->count - 1 - i];
        w->piece[w->count - 1 - i] = p;
    }
}

static bool recon_write_allowed(const uint8_t *base, const struct ReconWrite *w) {
    if (w->count == 0 || w->count > RECON_MAX_GAPS) return false;
    for (uint32_t i = 0; i < w->count; ++i) {
        const struct ReconPiece *p = &w->piece[i];
        if (p->at < AOB_SAFE_SCAN_START || p->at > AOB_SAFE_SCAN_END - 16 || p->size == 0 || p->size > (w->code ? 8 : 15)) return false;
        for (uint32_t k = 0; k < p->size; ++k) {
            if (base[p->at + k] != p->before[k]) return false;
        }
    }
    return true;
}

static void recon_apply(uint8_t *base, const struct ReconWrite *w) {
    for (uint32_t i = 0; i < w->count; ++i) {
        const struct ReconPiece *p = &w->piece[i];
        volatile uint8_t *to = base + p->at;
        if (w->code) { // the kernel may be running it: old or new, never a mix
            uint64_t value = *(volatile uint64_t*)to;
            for (uint32_t k = 0; k < p->size; ++k) {
                value = (value & ~(0xFFULL << (8 * k))) | ((uint64_t)p->after[k] << (8 * k));
            }
            *(volatile uint64_t*)to = value;
        } else {
            for (uint32_t k = 0; k < p->size; ++k) to[k] = p->after[k];
        }
    }
}

static int write_reconnect_pieces(void* thread, struct RefreshArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct ReconWrite *w = args->request;
    if (!recon_write_allowed((const uint8_t*)base, w)) return 2;

    uint64_t flags, cr0;
    __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
    uint64_t writable = cr0 & ~(1UL << 16);
    __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");
    recon_apply((uint8_t*)base, w);
    __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    return 0;
}

static struct ReconWrite s_recon_code, s_recon_sites;

static void reconnect_fix_start(bool automatic) {
    static struct ReconRequest req;
    memset(&req, 0, sizeof(req));
    req.fw_version = s_current_fw_bcd;
    if (s_refresh.active) req.jump = s_refresh.jump;
    long rc = daemon_syscall(SYS_KEXEC, (long)read_reconnect_places, (long)&req, 0);
    daemon_log(LOG_LEVEL_INFO, "Reconnect fix: FW 0x%04X, rc=%ld, detail=%u, jump=0x%06X, accept=0x%06X, sniff=0x%06X (%u), event=0x%06X, failed=0x%06X, gaps=%u",
               s_current_fw_bcd, rc, req.detail, req.jump, req.accept, req.sniff, req.sniffs, req.event, req.failed, req.gap_count);
    if (rc != 0 && req.detail == 8) {
        s_recon.active = s_recon.left = true;
        daemon_log(LOG_LEVEL_INFO, "Reconnect fix: already on");
        return;
    }
    if (rc != 0 || !recon_build(&req, &s_recon_code, &s_recon_sites)) {
        daemon_log(LOG_LEVEL_WARN, "Reconnect fix not started: %s, nothing was changed", rc != 0 ? "kernel code not recognised" : "no room for the new code");
        if (!automatic) daemon_notify("OneFamily: reconnect test not started, see the log");
        return;
    }
    if (!ext_write_marker(RECON_PENDING_FILE)) {
        daemon_sys_unlink(RECON_PENDING_FILE);
        daemon_log(LOG_LEVEL_WARN, "Reconnect fix: crash guard not writable, nothing was changed");
        return;
    }
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
    rc = daemon_syscall(SYS_KEXEC, (long)write_reconnect_pieces, (long)&s_recon_code, 0);
    if (rc == 0) {
        rc = daemon_syscall(SYS_KEXEC, (long)write_reconnect_pieces, (long)&s_recon_sites, 0);
        if (rc != 0) { // nothing uses the new code yet
            recon_swap(&s_recon_code);
            daemon_syscall(SYS_KEXEC, (long)write_reconnect_pieces, (long)&s_recon_code, 0);
        }
    }
    if (rc == 0) {
        s_recon.active = true;
        s_recon.pending = true;
        s_recon.guard_us = ext_marker_exists(RECON_OK_FILE) ? daemon_sys_time_us() : 0;
    } else {
        daemon_sys_unlink(RECON_PENDING_FILE);
    }
    daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "Reconnect fix: %s (rc=%ld, pieces=%u)", rc == 0 ? "on" : "FAILED", rc, s_recon_code.count);
    if (!automatic) daemon_notify(rc == 0 ? "OneFamily: reconnect test on until the PS4 restarts" : "OneFamily: reconnect test failed");
}

static void reconnect_fix_restore(void) {
    s_recon.tried = false; // it comes back when Bluetooth starts again
    if (s_recon.active && !s_recon.left) {
        recon_swap(&s_recon_sites);
        long rc = daemon_syscall(SYS_KEXEC, (long)write_reconnect_pieces, (long)&s_recon_sites, 0);
        if (rc == 0) {
            daemon_sys_usleep(50000); // the kernel may still be inside the new code
            recon_swap(&s_recon_code);
            rc = daemon_syscall(SYS_KEXEC, (long)write_reconnect_pieces, (long)&s_recon_code, 0);
        }
        daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "Reconnect fix: off, kernel code restored (rc=%ld)", rc);
    }
    if (s_recon.pending) daemon_sys_unlink(RECON_PENDING_FILE);
    s_recon.active = s_recon.left = s_recon.pending = s_recon.first = false;
    s_recon.guard_us = 0;
}

// A DualSense sends its first report: for a few seconds the role switch can stop the reports
static void reconnect_fix_connected(BtDevice *dev, uint64_t now_us) {
    if (!s_recon.active) return;
    dev->pause_until_us = now_us + RECON_PAUSE_US;
    if (s_recon.pending && !s_recon.guard_us) {
        s_recon.guard_us = now_us;
        s_recon.first = true;
    }
}

// Buttons and sticks must not stay as they were at the start of the pause
static bool reconnect_fix_pause(const BtDevice *dev, uint64_t now_us) {
    return now_us < dev->pause_until_us && now_us > dev->last_input_time && now_us - dev->last_input_time > RECON_QUIET_US;
}

// Where it was measured (12.50, 14.02) and where the kernel was read (9.00)
static bool reconnect_fix_automatic(void) {
    return s_current_fw_bcd == 0x0900 || s_current_fw_bcd == 0x1250 || s_current_fw_bcd == 0x1402;
}

static void reconnect_fix_poll(uint64_t now_us) {
    static bool s_checked = false;
    static uint64_t s_next_check_us = 0;
    if (s_recon.pending && s_recon.guard_us && now_us - s_recon.guard_us >= RECON_GUARD_US) {
        if (s_recon.first) ext_write_marker(RECON_OK_FILE);
        daemon_sys_unlink(RECON_PENDING_FILE);
        s_recon.pending = s_recon.first = false;
        s_recon.guard_us = 0;
    }
    if (!s_checked) {
        s_checked = true;
        s_recon.skip = ext_marker_exists(RECON_PENDING_FILE);
        if (s_recon.skip) {
            daemon_sys_unlink(RECON_PENDING_FILE);
            daemon_sys_unlink(RECON_OK_FILE);
            daemon_log(LOG_LEVEL_WARN, "Reconnect fix: not confirmed before the console stopped, off until the next start");
        }
    }
    if (reconnect_fix_automatic()) {
        if (!g_daemon_config.dualsense_reconnect_fix) {
            if (s_recon.active) reconnect_fix_restore();
            s_recon.tried = false;
        } else if (!s_recon.skip && !s_recon.active && !s_recon.tried) {
            s_recon.tried = true;
            reconnect_fix_start(true);
        }
        return;
    }
    if (s_recon.active) return;
    if (s_recon.again) {
        s_recon.again = false;
        reconnect_fix_start(false);
        return;
    }
    if (now_us < s_next_check_us) return;
    s_next_check_us = now_us + 2000000ULL;
    if (!ext_marker_exists(RECON_REQUEST_FILE)) return;
    // Removed before anything else, so a crash can never repeat the test at the next start
    daemon_sys_unlink(RECON_REQUEST_FILE);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (ext_marker_exists(RECON_REQUEST_FILE)) {
        s_next_check_us = ~0ULL;
        daemon_log(LOG_LEVEL_WARN, "Reconnect test: cannot delete %s, not started", RECON_REQUEST_FILE);
        return;
    }
    if (s_current_fw_bcd < 0x0900) {
        daemon_log(LOG_LEVEL_WARN, "Reconnect test: only for FW 9.00 and later");
        return;
    }
    reconnect_fix_start(false);
}

// Counts "controller ready" (0x1A) in each connection: one when it works, two when the controller goes silent
static void pairing_test_event(uint8_t type, uint64_t address) {
    static struct { uint64_t address; uint32_t ready; } s_seen[BT_MAX_DEVICES];
    static uint32_t s_next = 0;
    if (type != 0x18 && type != 0x1A) return;
    int at = -1;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_seen[i].address == address) at = i;
    }
    if (at < 0) {
        at = (int)(s_next++ % BT_MAX_DEVICES);
        s_seen[at].address = address;
        s_seen[at].ready = 0;
    }
    if (type == 0x18) {
        s_seen[at].ready = 0;
        return;
    }
    s_seen[at].ready++;
    daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): controller ready #%u in this connection (pairing fix %s)",
               (unsigned long long)address, s_seen[at].ready, s_refresh.active ? "on" : "off");
}

void bt_driver_send_rumble_slot(int vpad_slot, uint8_t large, uint8_t small, const uint8_t color[3]) {
    if (vpad_slot < 0) return;

    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].connected && s_devices[i].vpad_slot == vpad_slot) {
            bt_send_rumble_dev(&s_devices[i], large, small, color);
            return;
        }
    }
}

void bt_driver_send_rumble(uint8_t large, uint8_t small, const uint8_t color[3]) {
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].connected) {
            bt_send_rumble_dev(&s_devices[i], large, small, color);
            return;
        }
    }
}

void bt_driver_refresh_settings(void) {
    usb_driver_load_remap_for_bt();
    ext_guard_refresh();
    if (experimental_extended_enabled() && s_derived_ctx_off) {
        for (int i = 0; i < BT_MAX_DEVICES; ++i) s_devices[i].capacity_unsupported = false;
    }
    uint8_t default_color[3] = { 0, 112, 209 };
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].connected) {
            bt_send_rumble_dev(&s_devices[i], 0, 0, default_color);
        }
    }
}
