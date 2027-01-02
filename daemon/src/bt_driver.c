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
#include "motion_fusion.h"
#include "ds4.h"
#include "ps_controllers.h"
#include "daemon_syscalls.h"
#include "vpad.h"
#include "log.h"
#include "config.h"
#include "speaker_test_tone.h"
#include "onefamily_audio.h"
#include "onefamily_version.h"
#include <string.h>
#include <stdio.h>

// Syscall Numbers for FreeBSD / Orbis OS
#define SYS_READ      3
#define SYS_WRITE     4
#define SYS_OPEN      5
#define SYS_CLOSE     6
#define SYS_KEXEC     11
#define SYS_SYNC      36
#define SYS_IOCTL     54
#define SYS_MUNMAP    73
#define SYS_FSYNC     95
#define SYS_KQUEUE    362
#define SYS_KEVENT    363
#define SYS_MMAP      477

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
static uint32_t s_allow_sites[6];         // allowlist checks changed by OneFamily: place of the vendor ID
static uint32_t s_allow_site_count = 0;
static uint32_t s_product_sites[5];       // where the same five checks compare the product of the DualSense
static uint32_t s_derived_ctx_off = 0;   // bthid context found by resolve_bthid_context(), 0 = not found
static uint32_t s_derived_lookup = 0;    // the function that looks for a link there
static bool     s_ext_off = false;       // in Extended mode nothing arrived on this firmware: Safe Mode
static bool     s_ext_stopped = false;   // below 9.00: the console stopped right after the first try, off too
static bool     s_ext_limit = false;     // below 9.00: the kernel has the code that allows 78-byte reports

// Switch Pro Controller over Bluetooth
#define MORE_OFF       0
#define MORE_ON        1
#define MORE_MISSING   2  // the second vendor is not beside all five places
#define MORE_CRASHED   3  // the console stopped with it
#define MORE_FAILED    4  // refused by the kernel, or no crash guard
static int s_more_state = MORE_OFF;
static int s_edge_state = MORE_OFF; // DualSense Edge, the same values
#define BRAND_NINTENDO  1
#define BRAND_XBOX      2
#define BRAND_XBOX_LE   3 // Bluetooth Low Energy: Xbox Series, and Xbox One with newer software
#define BRAND_BOTH      4 // all of them at the same time
static int s_more_brand = 0;     // BRAND_* that was turned on last, 0 = none
static int s_more_setting = 0;   // the setting that was applied last
static int s_both_possible = -1; // this kernel can accept all the brands at the same time: 1 = yes, 0 = no, -1 = not known
static bool s_both_blocked = false; // the console stopped with all of them

// DualSense IMU Calibration & 3D Motion Orientation State
typedef struct {
    float gyro_scale[3];
    float accel_scale[3];
    float accel_bias[3];
} DualSenseCalibration;

#define SW_SETUP_STEPS      4
#define SW_STEP_LIGHTS      3

#define KIND_DUALSENSE      0
#define KIND_NINTENDO       1
#define KIND_XBOX           2
#define KIND_IGNORED        3

// How a Joy-Con is held
#define JC_WAITING          0   // no virtual pad yet: L + R or SL + SR decides
#define JC_SIDEWAYS         1
#define JC_JOINED           2   // left and right are one controller. The left one has the virtual pad
#define BT_INPUT_TIMEOUT_US 30000000ULL
#define BT_PAD_GRACE_US     600000000ULL

typedef struct {
    uint64_t address;         // Bluetooth MAC address (0 = free entry)
    uint16_t pid;             // model, told by the kernel when it connects, 0 = not known
    int      vpad_slot;       // virtual pad slot index (0..3, or -1)
    bool     connected;       // reports currently arriving
    bool     extended_mode;   // true once 78-byte 0x31 reports are active
    uint64_t last_input_time; // timestamp of last report
    uint64_t away_since;      // timestamp when pad went silent during grace period
    uint64_t parked_us;       // its user logged out at this time: ignored until it connects again, or PS. 0 = no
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
    MotionBias motion_bias;   // drift correction, kept when the controller connects again
    uint64_t last_motion_time;
    DualSenseCalibration calibration;
    bool     calibration_valid;
    bool     calibration_requested;
    uint64_t last_calibration_attempt;
    OrbisPadData last_pad_data;
    uint8_t  last_raw_report[80];
    long     last_raw_len;
    bool     initialized_output;
    bool     extended_ready;     // the kernel took a 78-byte report in this connection
    bool     extended_refused;   // it does not take them: Safe Mode
    uint32_t extended_tries;     // attempts that ended with an error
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
    uint64_t diag_start_us;   // start of this connection
    uint64_t pause_until_us;  // the reports may stop for a moment until this time (reconnection fix)
    uint64_t slot_retry_us;   // no virtual pad was available: next attempt
    uint8_t  swipe;           // SWIPE_* that is shown now on the touchpad
    // Controllers of the other brands
    uint8_t  kind;            // KIND_*
    uint16_t link_vid, link_pid; // told by the kernel when it connects, 0 = not known
    XboxOneReport xb;         // Xbox One: last state
    bool     xb_guide, xb_share;
    uint8_t  xb_large, xb_small; // vibration that was sent
    uint64_t xb_rumble_us;
    uint64_t stop_again_us;   // the link was busy when the vibration had to end: next attempt, 0 = no
    // One Joy-Con
    uint8_t  jc_hold;         // JC_*
    uint64_t jc_partner;      // JC_JOINED: address of the other half
    uint64_t jc_since;        // connected at this time
    uint8_t  jc_buttons;      // its own byte of the full report: right or left
    uint8_t  jc_shared;
    int16_t  jc_x, jc_y;      // stick from the middle, held upright, up = positive
    int16_t  jc_mid_x, jc_mid_y; // middle, measured while the stick is still
    uint8_t  jc_still;
    uint8_t  jc_imu[36];
    // Switch Pro Controller and Joy-Con
    bool     sw_full;         // the last report was a full one (0x30): the controller sends all the time
    bool     sw_basic;        // full reports did not arrive: only buttons and sticks
    bool     motion_new;      // forget the motion of the last controller
    uint8_t  sw_step;         // next command of switch_setup()
    uint8_t  sw_tries;
    uint8_t  sw_counter;
    uint64_t sw_start_us;     // first command, then the last full report
    uint64_t sw_sent_us;      // last command
} BtDevice;

static BtDevice s_devices[BT_MAX_DEVICES];
_Static_assert(TRANSLATOR_DEVICES >= TRANSLATOR_BT + BT_MAX_DEVICES, "one motion state for each controller");
#define BT_DUALSENSE_ENTRIES 4 // registered with the driver, one for each player

static void bt_send_rumble_dev(BtDevice* dev, uint8_t large, uint8_t small, const uint8_t color[3]);
static void extended_silent(BtDevice *dev);
static void extended_poll(uint64_t now_us);

static void link_capacity_poll(uint64_t now_us);
static void speaker_test_poll(uint64_t now_us);
static void dualsense_audio_poll(uint64_t now_us);
static void dualsense_audio_stop(const char *reason, bool restore_link);
static void dualsense_audio_shutdown(void);
static void disconnect_test_poll(uint64_t now_us);
static void pairing_test_poll(uint64_t now_us);
static const char *bt_name(const BtDevice *dev);
static BtDevice *joycon_partner(const BtDevice *dev);
static bool bt_is_quiet(const BtDevice *dev, uint64_t now_us);
static void joycon_split(BtDevice *dev);
static bool is_joycon(const BtDevice *dev) {
    return dev->kind == KIND_NINTENDO && (dev->link_pid == SWITCH_JOYCON_L_PID || dev->link_pid == SWITCH_JOYCON_R_PID);
}

// Bit 48 of the address: Bluetooth Low Energy. Only the newer Xbox controllers connect that way
static bool is_low_energy(const BtDevice *dev) {
    return (dev->address >> 48) & 1;
}

static bool xbox_has_share(const BtDevice *dev) {
    return is_low_energy(dev) && (dev->link_pid == XBOXONE_PID_SERIES_BT || !dev->link_pid);
}

// Controllers of one kind share a file with the changed buttons
static uint16_t xbox_file_pid(const BtDevice *dev) {
    return is_low_energy(dev) ? XBOXONE_PID_SERIES_BT : XBOXONE_PID_S_BT;
}

static const char *xbox_le_name(const BtDevice *dev) {
    return dev->link_pid == XBOXONE_PID_ELITE2_LE ? "Xbox Elite 2 Controller" : dev->link_pid == XBOXONE_PID_2021 ? "Xbox One Controller" : "Xbox Series Controller";
}

// Below 9.00 two things were only done for the DualSense, or not at all: reports to the other brands, and turning a
// controller off. See older_try()
typedef struct {
    const char *name, *pending, *retry, *blocked, *proven; // files of the crash guard
    uint64_t guard_us;  // how long the console must survive
    uint64_t since_us;  // the guard was written at this time, 0 = it is not there
    bool checked, off, works;
} OlderTry;
static OlderTry s_older_output = { .name = "reports to other controllers", .guard_us = 30000000ULL,
    .pending = "/data/onefamily/bt_output.pending", .retry = "/data/onefamily/bt_output.retry",
    .blocked = "/data/onefamily/bt_output.blocked", .proven = "/data/onefamily/bt_output.ok" };
// The controller is off after 0.2 s. Longer is not good: many people turn the console off right after they log out
static OlderTry s_older_off = { .name = "turning a controller off", .guard_us = 3000000ULL,
    .pending = "/data/onefamily/bt_off.pending", .retry = "/data/onefamily/bt_off.retry",
    .blocked = "/data/onefamily/bt_off.blocked", .proven = "/data/onefamily/bt_off.ok" };
static bool older_allows(OlderTry *t);
static bool older_try(OlderTry *t);
static void older_poll(uint64_t now_us);
static void older_cancel(void);

static bool xbox_can_vibrate(const BtDevice *dev) {
    return older_allows(&s_older_output) && !dev->output_unsupported;
}
static bool switch_can_vibrate(const BtDevice *dev) {
    return dev->sw_full && dev->sw_step >= SW_SETUP_STEPS && !dev->output_unsupported;
}
static void more_poll(uint64_t now_us);
static void more_stop(void);
static void more_guard_connect(uint64_t address);
static void edge_guard_connect(uint64_t address);
static void more_guard_end(void);
static uint64_t s_more_guard_us = 0;       // the crash guard was written at this time, 0 = it is not there
static uint64_t s_more_guard_address = 0;  // for this controller, 0 = for the change of the kernel
static void pairing_test_restore(void);
static void pairing_test_event(uint8_t type, uint64_t address);
static bool pairing_opened_twice(uint64_t address);
static bool pairing_fix_firmware(void);
static struct { // pairing fix and pairing test
    bool     active;      // the kernel jump is changed
    bool     again;       // the test was active before /dev/bt was opened again
    bool     automatic;   // turned on by OneFamily (FW 9.00), not by the request file
    bool     tried;       // automatic fix already tried since Bluetooth started
    bool     skip;        // the console stopped with it: off until the next start of OneFamily
    bool     blocked;     // it stopped twice in a row: off with this version
    uint64_t pending_us;  // PAIR_PENDING_FILE was written at this time, 0 = not there
    uint32_t jump, from, to;
} s_refresh;
static void reconnect_fix_poll(uint64_t now_us);
static void reconnect_fix_restore(void);
static void reconnect_fix_connected(BtDevice *dev, uint64_t now_us);
static bool reconnect_fix_pause(const BtDevice *dev, uint64_t now_us);
static struct { // reconnection fix
    bool     active;      // the kernel code is changed
    bool     left;        // by a payload that did not stop cleanly: it stays until the console restarts
    bool     tried;       // already tried since Bluetooth started
    bool     skip;        // the console stopped with it: off until the next start of OneFamily, or with this version
    bool     pending;     // RECON_PENDING_FILE is on disk
    bool     first;       // a DualSense connected with it for the first time
    uint64_t guard_us;    // the time without problems counts from here, 0 = no DualSense yet
} s_recon;

// Speaker test (Issue #154) in progress: address of the controller, 0 = none
static uint64_t s_spk_address = 0;
static uint64_t s_audio_address = 0;
static uint64_t s_raised_address = 0; // the report limit of this link could not be put back, 0 = none
static uint64_t s_raised_next_us = 0;

static void bt_link_diag_reset(BtDevice *dev) {
    dev->reports_seen = 0;
    dev->out_ok = dev->out_busy = dev->out_error = 0;
    dev->last_out_rc = 0;
    dev->out_logged = dev->silence_count = 0;
    dev->silent = dev->silence_probed = false;
    dev->diag_start_us = daemon_sys_time_us();
    dev->sw_full = false;
    dev->sw_step = dev->sw_tries = 0;
    dev->sw_start_us = dev->sw_sent_us = 0;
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
        daemon_log(LOG_LEVEL_INFO, "%s BT (0x%llX): output result 0x%08X (ok=%u, busy=%u, error=%u)",
                   bt_name(dev), (unsigned long long)dev->address, rc, dev->out_ok, dev->out_busy, dev->out_error);
    }
    dev->last_out_rc = rc;
}

// Some connections deliver two input reports and then nothing (Issues #120, #125). Ask for the calibration
// once more: an answer shows that the control channel still works.
static void bt_check_silence(BtDevice *dev, uint64_t now_us) {
    if (!dev->address || !dev->connected || dev->kind != KIND_DUALSENSE) return; // the others may only send when something changes
    if (dev->diag_start_us == 0) dev->diag_start_us = now_us;
    if (now_us < dev->last_input_time + 3000000ULL) {
        dev->silent = false;
        return;
    }
    if (dev->silent || dev->silence_count >= 5) return;
    dev->silent = true;
    dev->silence_count++;
    bool probe = dev->extended_ready && dev->reports_seen < 10 && !dev->silence_probed;
    daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): no input for 3 s (reports=%u, last_ev=0x%02X, read_rc=0x%lX, ext=%d, "
               "output ok=%u busy=%u error=%u last=0x%08X, calibration=%d%s)",
               (unsigned long long)dev->address, dev->reports_seen, dev->last_ev_type, dev->last_ioctl_rc,
               dev->extended_mode, dev->out_ok, dev->out_busy, dev->out_error, dev->last_out_rc,
               dev->calibration_valid, probe ? ", asking again" : "");
    extended_silent(dev);
    // Right after pairing, without the pairing fix: not for firmwares below 9.00, or not recognised, turned off, left out
    // after a crash. The next connection works (Issues #157, #161)
    if (!s_refresh.active && dev->silence_count == 1 && pairing_opened_twice(dev->address)) {
        daemon_notify("OneFamily: hold PS for 10 seconds, then press it again");
    }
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
    joycon_split(dev);
    if (dev->vpad_slot >= 0) {
        vpad_slot_close(dev->vpad_slot);
    }
    bt_device_init_entry(dev);
}

// For vpad.c. A pair of Joy-Con is off since the second one went away
bool bt_driver_free_away_slot(void) {
    BtDevice *oldest = NULL;
    uint64_t oldest_since = 0;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        const BtDevice *half = joycon_partner(dev);
        if (!dev->address || dev->connected || !dev->away_since || dev->vpad_slot < 0 || (half && half->connected)) continue;
        uint64_t since = half && half->away_since > dev->away_since ? half->away_since : dev->away_since;
        if (oldest && since >= oldest_since) continue;
        oldest = dev;
        oldest_since = since;
    }
    if (!oldest) return false;
    daemon_log(LOG_LEVEL_INFO, "%s BT 0x%llX: off for %llu s, Slot %d is given to another controller", bt_name(oldest), (unsigned long long)oldest->address,
               (unsigned long long)((daemon_sys_time_us() - oldest_since) / 1000000ULL), oldest->vpad_slot);
    bt_dev_release(oldest);
    return true;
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

// The connect event (0x18) tells which controller it is: product, then vendor. Seen with the DualSense in the logs of
// Issues #152 (FW 14.02) and #154 (FW 9.00).
static struct { uint64_t address; uint16_t vid, pid; } s_links[8];

static void bt_link_event(uint64_t address, const uint8_t event[16]) {
    static unsigned s_next = 0;
    unsigned at = 0;
    while (at < 8 && s_links[at].address != address) ++at;
    if (at == 8) at = s_next++ % 8;
    s_links[at].address = address;
    s_links[at].pid = (uint16_t)(event[4] | (event[5] << 8));
    s_links[at].vid = (uint16_t)(event[6] | (event[7] << 8));
}

static void bt_link_identify(BtDevice *dev) {
    for (unsigned i = 0; i < 8; ++i) {
        if (s_links[i].address != dev->address) continue;
        dev->link_vid = s_links[i].vid;
        dev->link_pid = s_links[i].pid;
        if (dev->link_vid == SONY_VID) dev->pid = dev->link_pid;
    }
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
            bt_link_identify(&s_devices[i]);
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
    int is_dynamic;                  // 1 = the places come from the search
    int detail_code;                 // Output: internal diagnostic code
    uint32_t pair_count;             // number of pairs (5 or 6)
    uint32_t discovered_offsets[12]; // Output: the places (up to 6 pairs). Input if is_dynamic = 1
    uint32_t discovered_lock;        // Output: Discovered lock offset
    uint32_t discovered_unlock;      // Output: Discovered unlock offset
    uint32_t extra_product;          // Output: FW 13.52, one more comparison with the product was changed here
};

struct PatchArgs {
    void* function;
    struct PatchRequest* request;
};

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

#define AOB_SAFE_SCAN_START ((unsigned long)BT_CODE_START)
#define AOB_SAFE_SCAN_END   ((unsigned long)BT_CODE_END)

// Place of the comparison that the table of FW 13.52 does not have, 0 = not there or nothing to change
static uint32_t extra_product_place(const uint8_t *base, uint32_t fw_version, int restore) {
    if (fw_version != 0x1352) return 0;
    const uint8_t *p = base + 0x5B5C48 + 0xBF2;
    uint32_t value = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return aob_is_cmp_imm(p) && value == (restore ? 0x0CE6U : 0x1000U) ? 0x5B5C48 + 0xBF2 : 0;
}

/**
 * Ring 0 Kernel Execution callback (invoked via syscall 11 / kexec)
 * Only changes places that are known: from a table, or found by search_allowlist() on the other firmwares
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
    // Other firmwares: the five places of the search. No lock: its address is known only for the firmwares above, and a
    // guess is wrong on FW 9.00, where it is at 0x5AFF70.
    else {
        if (!req->is_dynamic || req->pair_count != 5) return 45;
        for (uint32_t i = 0; i < total_offsets; ++i) active_offsets[i] = req->discovered_offsets[i];
    }

    for (uint32_t i = 0; i < total_offsets; ++i) req->discovered_offsets[i] = active_offsets[i];
    req->discovered_lock = lock_off;
    req->discovered_unlock = unlock_off;

    // The table of FW 13.52 has no product for the vendor at 0x5B5C48. On the seven other known firmwares it is 0xBF2
    // after the vendor. It is changed only if that comparison is there: the rest works without it.
    uint32_t extra = extra_product_place((const uint8_t*)base, req->fw_version, restore);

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

    if (!extra && ((!restore && patched_count == total_offsets) || (restore && original_count == total_offsets))) {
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
    if (extra) *(volatile uint32_t*)(base + extra) = restore ? 0x1000 : 0x0CE6;
    req->extra_product = extra;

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

static inline uint32_t code_u16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static inline uint32_t code_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Destination of a 32-bit relative jump or call whose displacement is at `at`; 0 outside the scan window
static uint32_t code_dest(const uint8_t *base, uint32_t at) {
    int64_t dest = (int64_t)at + 4 + (int32_t)code_u32(base + at);
    if (dest < (int64_t)AOB_SAFE_SCAN_START + 0x100 || dest > (int64_t)AOB_SAFE_SCAN_END - 0x100) return 0;
    return (uint32_t)dest;
}

static bool code_is(const uint8_t *code, const char *expected, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) {
        if (code[i] != (uint8_t)expected[i]) return false;
    }
    return true;
}
#define CODE_IS(at, text) code_is(base + (at), text, sizeof(text) - 1)

// The instructions before the first place that read the context and call the lookup function. c = CTX_CODE_WINDOW bytes
// from "start", low and high = where code can be. Returns how many times they are there
static unsigned context_code(const uint8_t *c, uint32_t start, uint32_t low, uint32_t high, uint32_t *context, uint32_t *function) {
    unsigned matches = 0;
    for (uint32_t lea = 0; lea + 0x30 <= CTX_CODE_WINDOW; ++lea) {
        if (c[lea] != 0x48 || c[lea + 1] != 0x8D || c[lea + 2] != 0x05) continue;
        int64_t ctx = (int64_t)start + lea + 7 + (int32_t)code_u32(c + lea + 3);
        // The global lives in the kernel data segment and is a pointer
        if (ctx < 0x1800000 || ctx > 0x3000000 || (ctx & 7)) continue;

        for (uint32_t mov = lea + 7; mov <= lea + 0x18 && mov + 0x10 <= CTX_CODE_WINDOW; ++mov) {
            if (c[mov] != 0x48 || c[mov + 1] != 0x8B || c[mov + 2] != 0x38) continue;
            for (uint32_t call = mov + 3; call <= mov + 0xB; ++call) {
                if (c[call] != 0xE8) continue;
                int64_t lookup = (int64_t)start + call + 5 + (int32_t)code_u32(c + call + 1);
                if (lookup < (int64_t)low || lookup + 0x200 > (int64_t)high) continue;
                *context = (uint32_t)ctx;
                *function = (uint32_t)lookup;
                ++matches;
                break;
            }
            break;
        }
    }
    return matches;
}

static int find_bthid_context(const uint8_t *base, struct ContextRequest *r) {
    r->ctx_off = r->lookup_off = r->found = 0;
    if (r->anchor < AOB_SAFE_SCAN_START + CTX_CODE_WINDOW || r->cluster_end < r->anchor ||
        r->cluster_end + 0x1000 > AOB_SAFE_SCAN_END) return 22;

    uint32_t start = r->anchor - CTX_CODE_WINDOW;
    for (uint32_t i = 0; i < CTX_CODE_WINDOW; ++i) r->code[i] = base[start + i];

    unsigned matches = context_code(r->code, start, (uint32_t)AOB_SAFE_SCAN_START, (uint32_t)AOB_SAFE_SCAN_END, &r->ctx_off, &r->lookup_off);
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
    s_derived_ctx_off = s_derived_lookup = 0;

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
    bool complete = (rc == 0 && (req.found & CTX_FOUND_REQUIRED) == CTX_FOUND_REQUIRED);
    uint32_t verified = verified_ctx_off(fw_version);
    daemon_log(LOG_LEVEL_INFO, "[FW 0x%04X] bthid context: rc=%ld, anchor=0x%06X, ctx=0x%07X, lookup=0x%06X, found=0x%X (%s)",
               fw_version, rc, req.anchor, req.ctx_off, req.lookup_off, req.found,
               !complete ? "not usable" :
               !verified ? "derived, not verified on this firmware" :
               verified == req.ctx_off ? "matches the verified offset" : "DIFFERS from the verified offset");
    if (complete) {
        s_derived_ctx_off = req.ctx_off;
        s_derived_lookup = req.lookup_off;
    } else {
        for (uint32_t i = 0; i < CTX_CODE_WINDOW; i += 32) {
            char hex[65];
            for (uint32_t j = 0; j < 32; ++j) snprintf(hex + 2 * j, 3, "%02X", req.code[i + j]);
            daemon_log(LOG_LEVEL_INFO, "  code[-0x%02X] %s", CTX_CODE_WINDOW - i, hex);
        }
    }
}

// -------------------------------------------------------------
// Reading the Bluetooth code of the kernel
// -------------------------------------------------------------
// Used by the search below and by ble_search.h. Nothing is written to kernel memory.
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

static struct CodeReadRequest s_window_read; // written from Ring 0: its pages must already be resident

bool bt_driver_kernel_code(uint32_t offset, uint8_t *data, uint32_t size) {
    if (offset < BT_CODE_START || size > BTHID_CHUNK || offset > BT_CODE_END - size) return false;
    uint32_t last = BT_CODE_END - BTHID_CHUNK;
    memset(&s_window_read, 0, sizeof(s_window_read));
    s_window_read.offset = offset < last ? offset : last;
    if (daemon_syscall(SYS_KEXEC, (long)read_code_chunk, (long)&s_window_read, 0) != 0) return false;
    memcpy(data, s_window_read.data + (offset - s_window_read.offset), size);
    return true;
}

struct TextReadRequest {
    uint32_t offset, size;
    uint8_t  data[BTHID_CHUNK]; // Output
};

struct TextReadArgs {
    void* function;
    struct TextReadRequest* request;
};

static int read_text_chunk(void* thread, struct TextReadArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct TextReadRequest* r = args->request;
    if (r->size > BTHID_CHUNK) return 22;
    for (uint32_t i = 0; i < r->size; ++i) r->data[i] = ((const volatile uint8_t*)base)[r->offset + i];
    return 0;
}

static uint32_t kernel_text_size(const uint8_t *header, uint32_t size);

uint32_t bt_driver_kernel_text(uint32_t offset, uint8_t *data, uint32_t size) {
    static struct TextReadRequest read; // written from Ring 0: its pages must already be resident
    static uint32_t end = 0;
    memset(&read, 0, sizeof(read));
    if (s_current_fw_bcd < 0x0900 || size > BTHID_CHUNK) return 0;
    if (!end) {
        read.size = 0x400;
        if (daemon_syscall(SYS_KEXEC, (long)read_text_chunk, (long)&read, 0) != 0 || memcmp(read.data, "\x7F" "ELF", 4) != 0) return 0;
        end = kernel_text_size(read.data, 0x400);
    }
    if (offset >= end) return 0;
    read.offset = offset;
    read.size = size < end - offset ? size : end - offset;
    if (daemon_syscall(SYS_KEXEC, (long)read_text_chunk, (long)&read, 0) != 0) return 0;
    memcpy(data, read.data, read.size);
    return read.size;
}

static uint32_t low_energy_context(void);

void bt_driver_kernel_places(uint32_t *context, uint32_t *lock) {
    uint32_t verified = verified_ctx_off(s_current_fw_bcd);
    *context = verified ? verified : s_derived_ctx_off ? s_derived_ctx_off : low_energy_context();
    *lock = s_discovered_lock;
}

int bt_driver_low_energy_state(void) {
    if (!s_bt_running || s_bt_fd < 0) return -1;
    int setting = g_daemon_config.more_bluetooth; // see brand_of_setting()
    if (s_more_setting != setting || (setting != 4 && setting != 5)) return -1;
    return s_more_state;
}

int bt_driver_slot_of(uint64_t address) {
    const BtDevice *dev = bt_dev_find(address);
    return dev && dev->connected ? dev->vpad_slot : -1;
}

// "Log Out of PS4" turns a DualShock 4 off and asks for the user again when it comes back (Issue #166). The request of the
// kernel was tried on FW 9.00 (Issue #125): the DualSense was off after 164 ms, came back with PS and was still paired.
// Other brands could forget the console, so they stay on. Below 9.00 it is done if the commands of the driver are the
// same, see older_try(). When it stays on, it would ask for a user at once: it is ignored until somebody presses PS.
#define BT_DISCONNECT 0x8008620BUL
void bt_driver_user_left(int vpad_slot) {
    for (int i = 0; vpad_slot >= 0 && i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (!dev->address || dev->vpad_slot != vpad_slot || dev->kind != KIND_DUALSENSE) continue;
        uint64_t address = dev->address;
        if (dev->last_ev_type == 0x19) { // already off, only the virtual pad was held for it
            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): its user logged out, releasing Slot %d", (unsigned long long)address, vpad_slot);
            bt_dev_release(dev);
            return;
        }
        if (address == s_audio_address) dualsense_audio_stop("log out", true);
        vpad_slot_close(vpad_slot);
        dev->vpad_slot = -1;
        dev->connected = false;
        dev->away_since = 0;
        dev->parked_us = dev->last_input_time = daemon_sys_time_us();
        long rc = older_try(&s_older_off) ? daemon_syscall(SYS_IOCTL, (long)s_bt_fd, BT_DISCONNECT, (long)&address) : -1;
        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): its user logged out, Slot %d released, %s (0x%08X)", (unsigned long long)address, vpad_slot,
                   rc == 0 ? "turning it off" : "it stays on until PS is pressed", (uint32_t)rc);
        return;
    }
}

// -------------------------------------------------------------
// Search of the allowlist on firmwares without a table
// -------------------------------------------------------------
// The kernel accepts the DualSense where it compares a controller with Thrustmaster 044F:1000. This happens in five
// places, and from FW 9.00 to 14.02 the distances between them are the same within 0x10 bytes. They are searched here,
// outside the kernel, and changed only if all five, each with its product, are where they are expected.
// On FW 5.05 the distances are a little different (Issue #161). There each comparison with the vendor is followed by a
// jump to the one with the product: five of them in a row, near the usual distances, are the same five places. On 9.00
// this finds the places of the table and no others.
//
// From 9.00 on, the search reads the part of the code where the places have always been. Below 9.00 they can be
// anywhere, so all the code is searched, and an early version made a console with 5.05 stop for a reason never found
// (Issue #28). There the kernel is read with its own copyout(), which returns an error when an address cannot be read.
// The place of copyout is the one published in the Scene Collective PS4 Payload SDK for each firmware.
#define SEARCH_CHUNK    BTHID_CHUNK
#define SEARCH_OVERLAP  0x40
#define SEARCH_SLACK    0x40
#define SEARCH_JUMP_SLACK 0x400 // with the jump as a proof. On 5.05 the largest difference is 0x10B
#define SEARCH_MAX_TEXT 0x1800000u

// State for the log and the Companion App
#define SEARCH_NOT_USED 0  // the firmware has a table
#define SEARCH_FOUND    1
#define SEARCH_MISSING  2  // nothing was changed
#define SEARCH_OFF      3  // dualsense_search = 0
#define SEARCH_CRASHED  4  // the console stopped with it
#define SEARCH_UNKNOWN  5  // the kernel of this firmware cannot be read safely
#define SEARCH_NO_GUARD 6  // the crash guard cannot be written

static const uint32_t s_known_vid_steps[5] = { 0, 0x870, 0x4632, 0x49E7, 0x4A65 };
static const uint32_t s_known_pid_steps[5] = { 0x30, 0x33, 0xBF2, 0x4E1, 0x4F3 };

static int      s_search_state = SEARCH_NOT_USED;
static bool     s_search_done = false;
static uint32_t s_search_places[10]; // vendor and product ID of each place

static bool allowlist_has_table(uint32_t fw_version) {
    switch (fw_version) { // same firmwares as patch_allowlist()
        case 0x0900: case 0x1100: case 0x1250: case 0x1302: case 0x1350: case 0x1352: case 0x1400: case 0x1402: return true;
        default: return false;
    }
}

static uint32_t copyout_offset(uint32_t fw_version) {
    switch (fw_version) {
        case 0x0500: case 0x0501: return 0x1EA520;
        case 0x0503: case 0x0505: case 0x0507: return 0x1EA630;
        case 0x0550: return 0x405AC0;
        case 0x0553: return 0x4059C0;
        case 0x0555: case 0x0556: return 0x405D80;
        case 0x0600: case 0x0602: case 0x0620: return 0x114800;
        case 0x0650: case 0x0651: return 0x3C1300;
        case 0x0670: case 0x0671: case 0x0672: return 0x3C16B0;
        case 0x0700: case 0x0701: case 0x0702: return 0x02F140;
        case 0x0750: case 0x0751: case 0x0755: return 0x28F900;
        case 0x0800: case 0x0801: case 0x0803: return 0x25E2C0;
        case 0x0850: case 0x0852: return 0x3A41F0;
        default: return 0;
    }
}

struct KernelReadRequest {
    uint32_t copyout_off;
    uint32_t offset, size;       // from the start of the kernel
    uint8_t  magic[4];           // Output
    uint8_t  entry[0x40];        // Output: first bytes of copyout, for the check and the log
    uint8_t  data[SEARCH_CHUNK]; // Output
};

struct KernelReadArgs {
    void* function;
    struct KernelReadRequest* request;
};

// First step below 9.00: the start of the kernel and of copyout, both in code that is always there
static int read_kernel_entry(void* thread, struct KernelReadArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct KernelReadRequest* r = args->request;
    if (!r->copyout_off) return 22;
    for (uint32_t i = 0; i < sizeof(r->magic); ++i) r->magic[i] = ((const volatile uint8_t*)base)[i];
    for (uint32_t i = 0; i < sizeof(r->entry); ++i) r->entry[i] = ((const volatile uint8_t*)base)[r->copyout_off + i];
    return 0;
}

static int read_kernel_chunk(void* thread, struct KernelReadArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct KernelReadRequest* r = args->request;
    if (!r->copyout_off || r->size > SEARCH_CHUNK || r->offset > SEARCH_MAX_TEXT) return 22;
    int (*kernel_copyout)(const void*, void*, uint64_t) = (void*)(base + r->copyout_off);
    return kernel_copyout((const void*)(base + r->offset), r->data, r->size);
}

// copyout starts by reading PCPU(CURPCB): mov reg, gs:[0x20]. Anything else is another function: never call it.
static bool is_copyout(const uint8_t *c, uint32_t size) {
    for (uint32_t i = 0; i + 9 <= size; ++i) {
        if (c[i] == 0x65 && (c[i + 1] & 0xFB) == 0x48 && c[i + 2] == 0x8B && (c[i + 3] & 0xC7) == 0x04 &&
            c[i + 4] == 0x25 && code_u32(c + i + 5) == 0x20) return true;
    }
    return false;
}

// Places like the one of the pairing fix, found below 9.00 while all the code is read
#define CHECK_PLACES 4
static uint32_t s_check_places[CHECK_PLACES], s_check_count;
static void check_older_firmware(uint32_t fw_version);

// Signs of Bluetooth Low Energy below 9.00, found while all the code is read. See check_low_energy()
#define LE_KINDS    4
#define LE_COMMANDS 24
#define LE_TABLES   4
#define LE_VENDORS  32
// Commands that the function of /dev/bt compares one by one, in this order, on 9.00 and on 5.05 (Issue #161). The others
// are between them, in tables of jumps
static const uint32_t s_le_commands[] = { 0x8004622A, 0x80106207, 0x80186200, 0x80086201, 0x80046208, 0x20046204, 0x20046205, 0x20046226, 0xC0106206 };
#define LE_COMMANDS_NEAR 0x1000 // 0x316 bytes on 9.00, 0x2F6 on 5.05
static const uint16_t s_le_codes[LE_KINDS] = { 0x1003, 0x200B, 0x200C, 0x200D }; // HCI: features, scan settings, scan, connect
static struct {
    uint32_t count[LE_KINDS], first[LE_KINDS];
    uint32_t commands, command[LE_COMMANDS], command_at[LE_COMMANDS]; // of /dev/bt, as they are compared
    uint32_t tables, table[LE_TABLES], table_size[LE_TABLES], table_at[LE_TABLES];
    uint32_t vendors, vendor[LE_VENDORS]; // comparisons with Guillemot 06F8, or with the brand that OneFamily put there
    // What check_low_energy() makes of them
    uint32_t context, keys;     // places in the kernel, 0 = not as on 9.00
    bool same_commands;         // /dev/bt has the commands of 9.00
} s_le;
static void check_low_energy(void);

static void low_energy_code(const uint8_t *p, uint32_t at) { // p = a number of 32 bits in the code, with 60 bytes before it
    uint32_t value = code_u32(p);
    bool mov = (p[-1] & 0xF8) == 0xB8;
    if (mov && value < 0x10000) {
        for (int i = 0; i < LE_KINDS; ++i) {
            if (value != s_le_codes[i]) continue;
            if (!s_le.count[i]++) s_le.first[i] = at;
        }
    }
    if ((value == 0x06F8 || value == XBOX_VID || value == SWITCH_PRO_VID) && aob_is_cmp_imm(p)) {
        if (s_le.vendors < LE_VENDORS) s_le.vendor[s_le.vendors] = at;
        s_le.vendors++;
    }
    // Commands 0x200462xx to 0xC02062xx: letter 'b', at most 64 bytes
    if (p[1] == 0x62 && p[2] >= 4 && p[2] <= 64 && (p[3] == 0x20 || p[3] == 0x40 || p[3] == 0x80 || p[3] == 0xC0) && (mov || aob_is_cmp_imm(p))) {
        if (s_le.commands < LE_COMMANDS) {
            s_le.command[s_le.commands] = value;
            s_le.command_at[s_le.commands] = at;
        }
        s_le.commands++;
    }
    // Devices that were found, 16 entries and then the number of the next one: movsxd r, [context + end], and soon after
    // it lea r, [context + entry + start]
    if (!p[3] && p[2] && p[-3] == 0x8D && (p[-2] & 0xC7) == 0x84) {
        for (int back = 8; back <= 48; ++back) {
            const uint8_t *q = p - back;
            uint32_t size = code_u32(q) - value;
            if (q[-3] != 0x48 || q[-2] != 0x63 || (q[-1] & 0xC0) != 0x80 || size < 0x200 || size > 0x1000 || size % 0x80) continue;
            if (s_le.tables < LE_TABLES) {
                s_le.table[s_le.tables] = value;
                s_le.table_size[s_le.tables] = size;
                s_le.table_at[s_le.tables] = at;
            }
            s_le.tables++;
            break;
        }
    }
}

// The instructions around the jump of the pairing fix, see there. c = the jump
static bool refresh_shape(const uint8_t *c) {
    return c[-7] == 0xF6 && c[-6] == 0x40 && c[-5] == 0x36 && c[-4] == 0x01 && c[-3] == 0x8B && c[-2] == 0x4D &&
           c[0] == 0x0F && c[1] == 0x84 && c[6] == 0x48 && c[7] == 0x89 && c[8] == 0xC7 && c[9] == 0x85 && c[10] == 0xC9 &&
           c[11] == 0x0F && c[12] == 0x85 && c[17] == 0xE8 && c[22] == 0xE9;
}

static struct KernelReadRequest s_kernel_read; // written from Ring 0: its pages must already be resident
static uint32_t s_search_start, s_search_end;

// "size" bytes of the code, at most SEARCH_CHUNK. NULL = not readable
static const uint8_t *search_read(uint32_t offset, uint32_t size) {
    if (offset < s_search_start || offset > s_search_end || size > s_search_end - offset || size > SEARCH_CHUNK) return NULL;
    if (s_kernel_read.copyout_off) {
        s_kernel_read.offset = offset;
        s_kernel_read.size = size;
        return daemon_syscall(SYS_KEXEC, (long)read_kernel_chunk, (long)&s_kernel_read, 0) == 0 ? s_kernel_read.data : NULL;
    }
    uint32_t last = (uint32_t)AOB_SAFE_SCAN_END - BTHID_CHUNK;
    s_window_read.offset = offset < last ? offset : last;
    if (daemon_syscall(SYS_KEXEC, (long)read_code_chunk, (long)&s_window_read, 0) != 0) return NULL;
    return s_window_read.data + (offset - s_window_read.offset);
}

// Size of the code, from the ELF header that the kernel keeps at its start. 0 = not understood
static uint32_t kernel_text_size(const uint8_t *h, uint32_t size) {
    uint32_t table = code_u32(h + 0x20), entry = code_u16(h + 0x36), count = code_u16(h + 0x38);
    if (h[4] != 2 || code_u32(h + 0x24) != 0 || entry != 0x38 || !count || count > 16 || table > size ||
        table + count * entry > size) return 0;
    uint64_t start = ~0ULL, text = 0, text_start = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *p = h + table + i * entry;
        if (code_u32(p) != 1) continue; // PT_LOAD
        uint64_t address = code_u32(p + 0x10) | ((uint64_t)code_u32(p + 0x14) << 32);
        uint64_t length = code_u32(p + 0x28) | ((uint64_t)code_u32(p + 0x2C) << 32);
        if (address < start) start = address;
        if ((code_u32(p + 4) & 1) && !text) { // PF_X
            text = length;
            text_start = address;
        }
    }
    if (!text || text_start != start || text < 0x100000 || text > SEARCH_MAX_TEXT) return 0;
    return (uint32_t)text;
}

// What can be read, before anything is read
static bool search_open(uint32_t fw_version) {
    memset(&s_kernel_read, 0, sizeof(s_kernel_read));
    memset(&s_window_read, 0, sizeof(s_window_read));
    s_check_count = 0;
    memset(&s_le, 0, sizeof(s_le));
    if (fw_version >= 0x0900) {
        s_search_start = (uint32_t)AOB_SAFE_SCAN_START;
        s_search_end = (uint32_t)AOB_SAFE_SCAN_END;
        return true;
    }
    struct KernelReadRequest *r = &s_kernel_read;
    r->copyout_off = copyout_offset(fw_version);
    if (!r->copyout_off) {
        daemon_log(LOG_LEVEL_WARN, "DualSense search: FW 0x%04X is not in the list, the kernel was not read", fw_version);
        return false;
    }
    long rc = daemon_syscall(SYS_KEXEC, (long)read_kernel_entry, (long)r, 0);
    bool elf = memcmp(r->magic, "\x7F" "ELF", 4) == 0;
    bool usable = rc == 0 && elf && is_copyout(r->entry, sizeof(r->entry));
    daemon_log(usable ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "DualSense search: kernel rc=%ld, header %s, copyout 0x%06X %s", rc,
               elf ? "ok" : "not found", r->copyout_off, usable ? "ok" : "not recognized");
    if (!usable) {
        char hex[2 * sizeof(r->entry) + 1];
        for (uint32_t i = 0; i < sizeof(r->entry); ++i) snprintf(hex + 2 * i, 3, "%02X", r->entry[i]);
        if (rc == 0) daemon_log(LOG_LEVEL_INFO, "  copyout code %s", hex);
        return false;
    }
    s_search_start = 0;
    s_search_end = 0x400;
    const uint8_t *header = search_read(0, 0x400);
    s_search_end = header ? kernel_text_size(header, 0x400) : 0;
    daemon_log(s_search_end ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "DualSense search: 0x%X bytes of code", s_search_end);
    return s_search_end != 0;
}

struct SearchHits {
    uint32_t value, count, size;
    uint32_t *at;
};

static uint32_t search_distance(uint32_t a, uint32_t b) {
    return a > b ? a - b : b - a;
}

// The product that belongs to a vendor ID. If two are near and neither is where it should be, none is taken
static bool search_product(const struct SearchHits *pids, uint32_t want, uint32_t *place, uint32_t *distance) {
    uint32_t best = ~0U, near = 0;
    for (uint32_t i = 0; i < pids->count; ++i) {
        uint32_t d = search_distance(pids->at[i], want);
        if (d > SEARCH_SLACK) continue;
        ++near;
        if (d < best) {
            best = d;
            *place = pids->at[i];
        }
    }
    *distance = best;
    return near == 1 || (near > 1 && best <= 0x10);
}

// Number of different groups of five places. "places" is the one nearest to the known distances
static int search_group(const struct SearchHits *vids, const struct SearchHits *pids, uint32_t places[10]) {
    int groups = 0;
    uint32_t best_cost = ~0U;
    for (uint32_t a = 0; a < vids->count; ++a) {
        uint32_t found[10], cost = 0;
        int step = 0;
        for (; step < 5; ++step) {
            uint32_t want = vids->at[a] + s_known_vid_steps[step], step_cost = ~0U;
            for (uint32_t i = step ? 0 : a; i < (step ? vids->count : a + 1); ++i) {
                uint32_t pid = 0, far = 0, d = search_distance(vids->at[i], want);
                if (d > SEARCH_SLACK || (step && vids->at[i] == found[2 * step - 2])) continue;
                if (!search_product(pids, vids->at[i] + s_known_pid_steps[step], &pid, &far)) continue;
                if (d + 2 * far >= step_cost) continue; // the product is the better sign: on all firmwares it never moved
                step_cost = d + 2 * far;
                found[2 * step] = vids->at[i];
                found[2 * step + 1] = pid;
            }
            if (step_cost == ~0U) break;
            cost += step_cost;
        }
        if (step < 5) continue;
        // The same group again, from a comparison next to its first place?
        if (!groups || search_distance(found[0], places[0]) > 2 * SEARCH_SLACK) ++groups;
        if (cost < best_cost) {
            best_cost = cost;
            memcpy(places, found, sizeof(found));
        }
    }
    return groups;
}

// Where the jump after a comparison with the vendor goes, this product must be compared. 0 = something else
static uint32_t search_jump(uint32_t vid, uint32_t product) {
    const uint8_t *c = search_read(vid + 4, 6);
    if (!c) return 0;
    int64_t target;
    if (c[0] == 0x74) target = (int64_t)vid + 6 + (int8_t)c[1];                               // je, 8 bits
    else if (c[0] == 0x0F && c[1] == 0x84) target = (int64_t)vid + 10 + (int32_t)code_u32(c + 2); // je, 32 bits
    else return 0;
    if (target < (int64_t)s_search_start + 4 || target > (int64_t)s_search_end) return 0;
    c = search_read((uint32_t)target - 4, 0x20); // from before the target: aob_is_cmp_imm() looks back
    for (uint32_t i = 5; c && i + 4 <= 0x20; ++i) {
        if (code_u32(c + i) == product && aob_is_cmp_imm(c + i)) return (uint32_t)target - 4 + i;
    }
    return 0;
}

// As search_group(), with the jumps
static int search_jump_group(const struct SearchHits *vids, uint32_t product, uint32_t places[10]) {
    uint32_t found[10];
    int groups = 0, size = 0; // size: how many of the five are in "found"
    for (uint32_t a = 0; a < vids->count; ++a) {
        uint32_t pid = search_jump(vids->at[a], product);
        if (!pid) continue;
        if (size == 5) { // only the last five
            memmove(found, found + 2, 8 * sizeof(found[0]));
            size = 4;
        }
        found[2 * size] = vids->at[a];
        found[2 * size + 1] = pid;
        if (++size < 5) continue;
        bool near = true;
        for (int i = 1; i < 5; ++i) near &= search_distance(found[2 * i] - found[0], s_known_vid_steps[i]) <= SEARCH_JUMP_SLACK;
        if (!near) continue;
        ++groups;
        memcpy(places, found, sizeof(found));
    }
    return groups;
}

// Reads all the code once. False = a part could not be read
static bool search_scan(struct SearchHits *lists, uint32_t count) {
    static uint8_t block[SEARCH_OVERLAP + SEARCH_CHUNK];
    uint32_t unread = 0;
    memset(block, 0, SEARCH_OVERLAP);
    for (uint32_t at = s_search_start; at < s_search_end; at += SEARCH_CHUNK) {
        uint32_t size = s_search_end - at < SEARCH_CHUNK ? s_search_end - at : SEARCH_CHUNK;
        const uint8_t *code = search_read(at, size);
        if (code) memcpy(block + SEARCH_OVERLAP, code, size);
        else {
            memset(block + SEARCH_OVERLAP, 0, size);
            ++unread;
        }
        // From the last bytes of the block before, so nothing is missed between two of them
        for (uint32_t i = SEARCH_OVERLAP - 4; i + 4 < SEARCH_OVERLAP + size; ++i) {
            const uint8_t *p = block + i;
            if (p[0] == 0xE9 && s_kernel_read.copyout_off && refresh_shape(p - 22)) { // its last instruction
                if (s_check_count < CHECK_PLACES) s_check_places[s_check_count] = at + i - SEARCH_OVERLAP - 22;
                s_check_count++;
            }
            if (s_kernel_read.copyout_off) low_energy_code(p, at + i - SEARCH_OVERLAP);
            if (p[2] || p[3] || !p[1] || !aob_is_cmp_imm(p)) continue;
            uint32_t value = code_u16(p);
            for (uint32_t l = 0; l < count; ++l) {
                if (lists[l].value != value) continue;
                if (lists[l].count < lists[l].size) lists[l].at[lists[l].count] = at + i - SEARCH_OVERLAP;
                lists[l].count++;
            }
        }
        memmove(block, block + size, SEARCH_OVERLAP);
    }
    if (unread) daemon_log(LOG_LEVEL_WARN, "DualSense search: %u blocks could not be read", unread);
    return unread == 0;
}

static int search_allowlist(void) {
    static uint32_t thrustmaster[64], products[4096], sony[1024], dualsense[64], dualshock[8];
    struct SearchHits lists[] = { { 0x044F, 0, 64, thrustmaster }, { 0x1000, 0, 4096, products }, { 0x054C, 0, 1024, sony },
                                  { 0x0CE6, 0, 64, dualsense }, { 0x05C4, 0, 8, dualshock } };
    const uint32_t kinds = sizeof(lists) / sizeof(lists[0]);
    search_scan(lists, kinds);
    daemon_log(LOG_LEVEL_INFO, "DualSense search: 0x%06X-0x%06X, compared with 044F: %u, 1000: %u, 054C: %u, 0CE6: %u, 05C4: %u",
               s_search_start, s_search_end, lists[0].count, lists[1].count, lists[2].count, lists[3].count, lists[4].count);
    bool complete = true;
    for (uint32_t i = 0; i < kinds; ++i) {
        if (lists[i].count <= lists[i].size) continue;
        lists[i].count = lists[i].size;
        if (i != 4) complete = false; // the DualShock 4 is only for the log: real kernels have about 160 (Issues #160, #161)
    }

    // Already changed if OneFamily was started again without a restart of the console (Issues #131, #147)
    uint32_t changed[10];
    int groups = search_group(&lists[0], &lists[1], s_search_places);
    int patched = groups ? 0 : search_group(&lists[2], &lists[3], changed);
    bool jumps = groups + patched == 0;
    if (jumps) {
        groups = search_jump_group(&lists[0], 0x1000, s_search_places);
        patched = groups ? 0 : search_jump_group(&lists[2], 0x0CE6, changed);
    }
    if (patched) memcpy(s_search_places, changed, sizeof(changed));
    if (complete && groups + patched == 1) {
        daemon_log(LOG_LEVEL_INFO, "DualSense search: the five places were found%s%s", jumps ? " by their jumps" : "", patched ? ", already changed" : "");
        for (int i = 0; i < 5; ++i) {
            daemon_log(LOG_LEVEL_INFO, "  Pair[%d]: VID=0x%06X (+0x%X), PID=0x%06X (+0x%X)", i, s_search_places[2 * i],
                       s_search_places[2 * i] - s_search_places[0], s_search_places[2 * i + 1],
                       s_search_places[2 * i + 1] - s_search_places[2 * i]);
        }
        return SEARCH_FOUND;
    }

    // Enough for the developers to see what this firmware has instead
    daemon_log(LOG_LEVEL_WARN, "DualSense search: %s, the kernel was not changed", groups + patched > 1 ? "more than one group of places" :
               !complete ? "too many comparisons" : "the five places were not found");
    for (uint32_t i = 0; i < lists[0].count && i < 8; ++i) {
        uint32_t start = lists[0].at[i] > s_search_start + 0x40 ? lists[0].at[i] - 0x40 : s_search_start;
        const uint8_t *code = search_read(start, s_search_end - start < 0x80 ? s_search_end - start : 0x80);
        char hex[2 * 0x80 + 1] = "";
        for (uint32_t b = 0; code && b < 0x80 && b < s_search_end - start; ++b) snprintf(hex + 2 * b, 3, "%02X", code[b]);
        daemon_log(LOG_LEVEL_INFO, "  044F=0x%06X, code[-0x40] %s", lists[0].at[i], hex);
    }
    for (uint32_t i = 0; i < lists[4].count && i < 8; ++i) daemon_log(LOG_LEVEL_INFO, "  05C4=0x%06X", dualshock[i]);
    return SEARCH_MISSING;
}

// Below 9.00: is the code that sets the largest report of a connection beside the first place, as on 9.00? It tests the
// two data rates of the controller and stores 78, 49 or 22 in the same field. Registers and field can be others.
// On 5.05 the value is chosen in a register and stored once (Issue #161).
#define LIMIT_WINDOW 0x180 // on 9.00 the last of the three is at +0xED

static uint32_t limit_store(const uint8_t *c, uint32_t *value) { // mov dword [register + field], value
    uint32_t sib = (c[1] & 7) == 4;
    if (c[0] != 0xC7 || (c[1] & 0xF8) != 0x80 || (sib && c[2] != 0x24)) return 0;
    *value = code_u32(c + 6 + sib);
    return code_u32(c + 2 + sib);
}

static bool limit_rate(const uint8_t *c, uint32_t bit) { // test register, bit
    return (c[0] == 0xF7 && (c[1] & 0xF8) == 0xC0 && code_u32(c + 2) == bit) || (c[0] == 0xA9 && code_u32(c + 1) == bit);
}

// mov a, 78 | mov b, 49 | mov a, 22 | cmovne a, b | mov [register + field], a. "at" = the last one
#define LIMIT_CHOICE 0x30 // the whole choice fits before it, on 5.05 it takes 0x20 bytes
static uint32_t limit_chosen(const uint8_t *c, uint32_t at) {
    uint32_t rex = c[at] == 0x41, a = (c[at + rex + 1] >> 3) & 7, sib = (c[at + rex + 1] & 7) == 4;
    if (c[at + rex] != 0x89 || (c[at + rex + 1] & 0xC0) != 0x80 || (sib && c[at + rex + 2] != 0x24) || at < LIMIT_CHOICE) return 0;
    const uint8_t *choice = c + at - 3;
    if (choice[0] != 0x0F || choice[1] != 0x45 || (choice[2] & 0xF8) != (0xC0 | a << 3)) return 0;
    uint32_t b = choice[2] & 7, found = 0;
    for (const uint8_t *p = c + at - LIMIT_CHOICE; p + 5 <= choice; ++p) {
        uint32_t value = code_u32(p + 1);
        if (p[0] == (0xB8 | a) && value == 78) found |= 1;
        if (p[0] == (0xB8 | b) && value == 49) found |= 2;
        if (p[0] == (0xB8 | a) && value == 22 && (found & 1)) found |= 4;
    }
    return a != b && found == 7 ? code_u32(c + at + rex + 2 + sib) : 0;
}

static uint32_t find_limit_field(const uint8_t *c, uint32_t size) {
    uint32_t value = 0;
    bool fast = false, medium = false;
    for (uint32_t i = 0; i + 11 <= size; ++i) {
        fast |= limit_rate(c + i, 0x4000000);
        medium |= limit_rate(c + i, 0x2000000);
    }
    for (uint32_t i = 0; fast && medium && i + 11 <= size; ++i) {
        uint32_t field = limit_chosen(c, i);
        if (field) return field;
        field = limit_store(c + i, &value);
        if (!field || value != 78) continue;
        bool two = false, one = false;
        for (uint32_t k = 0; k + 11 <= size; ++k) {
            if (limit_store(c + k, &value) != field) continue;
            two |= value == 49;
            one |= value == 22;
        }
        if (two && one) return field;
    }
    return 0;
}

static void search_limit(void) {
    uint32_t place = s_search_places[0];
    uint32_t size = s_search_end - place < LIMIT_WINDOW ? s_search_end - place : LIMIT_WINDOW;
    const uint8_t *code = search_read(place, size);
    uint32_t field = code ? find_limit_field(code, size) : 0;
    s_ext_limit = field != 0;
    if (field) {
        daemon_log(LOG_LEVEL_INFO, "DualSense search: the kernel allows 78-byte reports (field 0x%X), Extended mode can be tried", field);
        return;
    }
    daemon_log(LOG_LEVEL_WARN, "DualSense search: the code for 78-byte reports was not %s, Safe Mode only", code ? "recognised" : "readable");
    for (uint32_t at = 0; code && at < size; at += 0x80) {
        char hex[2 * 0x80 + 1] = "";
        for (uint32_t b = 0; b < 0x80 && at + b < size; ++b) snprintf(hex + 2 * b, 3, "%02X", code[at + b]);
        daemon_log(LOG_LEVEL_INFO, "  0x%06X %s", place + at, hex);
    }
}

// Crash guard: the console must survive the first start of each version of OneFamily on each firmware. If it stops, the
// next start is without the search, the one after tries again, and after a second time it stays off for this version.
#define SEARCH_PENDING_FILE "/data/onefamily/bluetooth.pending"
#define SEARCH_RETRY_FILE   "/data/onefamily/bluetooth.retry"
#define SEARCH_BLOCKED_FILE "/data/onefamily/bluetooth.blocked"
#define SEARCH_PROVEN_FILE  "/data/onefamily/bluetooth.ok"
#define SEARCH_GUARD_US     30000000ULL

static uint64_t s_search_guard_us = 0; // the guard was written at this time, 0 = not there

static bool write_marker(const char *path, const char *text);
static bool marker_is(const char *path, const char *text);
static bool ext_marker_exists(const char *path);

static const char *search_tag(uint32_t fw_version) {
    static char tag[64];
    snprintf(tag, sizeof(tag), "%s %04X\n", ONEFAMILY_VERSION_STRING, fw_version);
    return tag;
}

static bool search_guard_arm(uint32_t fw_version) {
    const char *tag = search_tag(fw_version);
    if (ext_marker_exists(SEARCH_PENDING_FILE)) {
        bool again = marker_is(SEARCH_RETRY_FILE, tag);
        write_marker(again ? SEARCH_BLOCKED_FILE : SEARCH_RETRY_FILE, tag);
        daemon_sys_unlink(SEARCH_PENDING_FILE);
        daemon_log(LOG_LEVEL_WARN, "DualSense search: OneFamily or the console stopped right after the last start, Bluetooth stays off %s",
                   again ? "with this version" : "until the next restart");
        daemon_notify("OneFamily: DualSense by Bluetooth is off after a crash");
        s_search_state = SEARCH_CRASHED;
        return false;
    }
    if (marker_is(SEARCH_BLOCKED_FILE, tag)) {
        daemon_log(LOG_LEVEL_WARN, "DualSense search: off with this version, the console stopped twice (delete %s to try again)",
                   SEARCH_BLOCKED_FILE);
        s_search_state = SEARCH_CRASHED;
        return false;
    }
    if (marker_is(SEARCH_PROVEN_FILE, tag)) return true;
    if (!write_marker(SEARCH_PENDING_FILE, tag)) {
        daemon_sys_unlink(SEARCH_PENDING_FILE);
        daemon_log(LOG_LEVEL_WARN, "DualSense search: the crash guard cannot be written, Bluetooth stays off");
        s_search_state = SEARCH_NO_GUARD;
        return false;
    }
    s_search_guard_us = daemon_sys_time_us();
    return true;
}

static void search_guard_done(void) {
    if (!s_search_guard_us) return;
    s_search_guard_us = 0;
    write_marker(SEARCH_PROVEN_FILE, search_tag(s_current_fw_bcd));
    daemon_sys_unlink(SEARCH_PENDING_FILE);
    daemon_sys_unlink(SEARCH_RETRY_FILE);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // a console turned off right after this is not a crash of the search
}

static void search_guard_poll(uint64_t now_us) {
    if (s_search_guard_us && now_us - s_search_guard_us >= SEARCH_GUARD_US) search_guard_done();
}

// OneFamily is closed before the time is over: this is not a crash
static void search_guard_cancel(void) {
    if (s_search_guard_us) daemon_sys_unlink(SEARCH_PENDING_FILE);
    s_search_guard_us = 0;
}

// False = the DualSense cannot be used by Bluetooth, and nothing was changed
static bool search_start(uint32_t fw_version) {
    if (!g_daemon_config.dualsense_search) {
        daemon_log(LOG_LEVEL_INFO, "DualSense search: off (dualsense_search = 0)");
        s_search_state = SEARCH_OFF;
        return false;
    }
    // After rest mode the kernel is the same: only the change is made again
    if (s_search_done) return s_search_state == SEARCH_FOUND && search_guard_arm(fw_version);
    s_search_done = true;
    if (!search_guard_arm(fw_version)) return false;
    s_search_state = search_open(fw_version) ? search_allowlist() : SEARCH_UNKNOWN;
    if (fw_version < 0x0900 && s_search_state == SEARCH_FOUND) search_limit();
    if (fw_version < 0x0900 && s_search_state != SEARCH_UNKNOWN) {
        check_older_firmware(fw_version);
        check_low_energy();
    }
    if (s_search_state != SEARCH_FOUND) search_guard_done(); // it only read, and the console is still here
    else if (s_search_guard_us) daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops now
    return s_search_state == SEARCH_FOUND;
}

static int apply_kernel_allowlist_patch(int restore, uint32_t fw_version) {
    struct PatchRequest req;
    memset(&req, 0, sizeof(req));
    req.restore = restore;
    req.fw_version = fw_version;
    if (!allowlist_has_table(fw_version) && s_search_state == SEARCH_FOUND) {
        req.is_dynamic = 1;
        req.pair_count = 5;
        memcpy(req.discovered_offsets, s_search_places, sizeof(s_search_places));
    }

    long ret = daemon_syscall(SYS_KEXEC, (long)patch_allowlist, (long)&req, 0);
    daemon_log(LOG_LEVEL_INFO, "DualSense BT Kernel Allowlist Patch (restore=%d, fw=0x%04X, dynamic=%d, detail=0x%X) = %ld",
               restore, fw_version, req.is_dynamic, req.detail_code, ret);

    if (fw_version == 0x1352) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT: FW 13.52, one more product comparison: %s",
                   req.extra_product ? "changed" : "nothing to change (not there, or done before)");
    }

    if (ret == 0 && !restore) {
        s_discovered_lock = req.discovered_lock;
        s_discovered_unlock = req.discovered_unlock;
        // Below 9.00 the structures of the driver are not known. Extended mode does not need them
        if (fw_version >= 0x0900) resolve_bthid_context(req.discovered_offsets, req.pair_count, fw_version);
        s_allow_site_count = req.pair_count < 6 ? req.pair_count : 6;
        for (uint32_t i = 0; i < s_allow_site_count; ++i) s_allow_sites[i] = req.discovered_offsets[2 * i];
        // The table of FW 13.52 has the products in another order, and one is missing: they are at the usual distances
        static const uint32_t distance[5] = { 0x30, 0x33, 0xBF2, 0x4E1, 0x4F3 };
        for (uint32_t i = 0; i < 5 && s_allow_site_count >= 5; ++i) {
            uint32_t at = s_allow_site_count - 5 + i;
            s_product_sites[i] = fw_version == 0x1352 ? s_allow_sites[at] + distance[i] : req.discovered_offsets[2 * at + 1];
        }
    }

    return (int)ret;
}

// -------------------------------------------------------------
// Report size of a connection
// -------------------------------------------------------------
// The kernel sets the largest report of a DualSense, in both directions, when it connects (link + 0x1574). It uses the
// data rates that the controller supports: 78 bytes with 3 Mbit/s, 49 with 2, otherwise 22. Every DualSense in our logs
// supports 3 Mbit/s and had 78, also the CFI-ZCT2W. So Extended mode needs no change of the kernel: see
// extended_poll(). Only the speaker reports are larger, and need the function below, see audio_places().

#define BT_REPORT_CAPACITY 78
#define SPK_REPORT_SIZE    398

struct CapacityRequest {
    uint64_t address;
    uint32_t lock_off;
    uint32_t unlock_off;
    uint32_t ctx_off;
    uint32_t target;    // 78, or SPK_REPORT_SIZE for a speaker report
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
    if (!r->address || (r->address >> 48) || !r->ctx_off ||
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

            *capacity = r->target;
            rc = 0;
        }
    }

    if (unlock) {
        unlock(0);
    } else {
        __asm__ volatile("pushq %0; popfq" :: "r"(flags) : "memory", "cc");
    }
    return rc;
}

// Fast audio link switch (Issue #154): take the bthid mutex and send the HCI commands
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

// Places in the kernel for the game audio. On FW 9.00 they were read from the kernel and work on a console. On the later
// firmwares they are searched, and used only if all of them are recognised:
//
//   send   the function that sends a report compares its size with the limit of the link (+0x1574) and copies it to
//          ctx+0x20ECC. It calls the two functions of the Bluetooth mutex, and the one that looks for a link
//   mode   the function that changes the mode of a link for a DualShock 4 (054C:05C4): the same commands, texts and
//          fields that dualsense_audio_mode_ring0() uses, with the function that sends a command
//
// Nothing in the kernel code is changed. Nobody has tried it after 9.00 yet, so there is a crash guard: on disk from
// before the first change of a link until the console has survived for a while, both to the fast mode and back.
#define AUDIO_PENDING_FILE "/data/onefamily/audio.pending"
#define AUDIO_RETRY_FILE   "/data/onefamily/audio.retry"
#define AUDIO_BLOCKED_FILE "/data/onefamily/audio.blocked"
#define AUDIO_OK_FILE      "/data/onefamily/audio.ok"
#define AUDIO_GUARD_US     30000000ULL

enum { AUDIO_UNKNOWN, AUDIO_READY, AUDIO_NOT_FOUND, AUDIO_CRASHED, AUDIO_NO_GUARD }; // also for the app, see app_link.h

struct AudioPlaces {
    uint32_t ctx_off, lookup;       // Input, from resolve_bthid_context()
    uint32_t known_lock;            // Input: from the table of the allowlist, 0 = not known
    uint32_t lock_off, unlock_off;  // Output
    uint32_t hci_off, tpl2_off, tpl22_off, tpl22222_off;
    uint32_t send, sends, mode, modes;
    uint32_t detail;                // Output: first check that failed, 0 = all right
};
struct AudioPlacesArgs {
    void* function;
    struct AudioPlaces* request;
};

static struct {
    int      state;
    bool     proven;       // it already worked on this console with this firmware
    bool     pending;      // AUDIO_PENDING_FILE is on disk
    bool     fast, normal; // both changes were made
    uint64_t guard_us;     // the last change
    struct AudioPlaces at;
} s_audio_kernel;

static bool ext_write_marker(const char *path);
static bool stopped_again(const char *retry, const char *blocked);

// lea rdi, mutex / call: the same mutex in both, next to the context
static uint32_t audio_mutex(const uint8_t *base, uint32_t lea, uint32_t ctx_off) {
    int64_t mutex = (int64_t)lea + 7 + (int32_t)code_u32(base + lea + 3);
    uint32_t inner = code_dest(base, lea + 8);
    if (!inner || !CODE_IS(inner, "\x55\x48\x89\xE5")) return 0;
    return mutex > (int64_t)ctx_off - 0x10000 && mutex < (int64_t)ctx_off + 0x10000 ? (uint32_t)mutex : 0;
}

static uint32_t audio_text(const uint8_t *base, uint32_t lea, const char *text, uint32_t size) {
    int64_t at = (int64_t)lea + 7 + (int32_t)code_u32(base + lea + 3);
    if (!CODE_IS(lea, "\x48\x8D\x15") || at < 0x500000 || at >= 0xCF0000) return 0;
    return code_is(base + at, text, size) ? (uint32_t)at : 0;
}

// Only reads
static int find_audio_places(const uint8_t *base, struct AudioPlaces *r) {
    r->lock_off = r->unlock_off = r->hci_off = r->tpl2_off = r->tpl22_off = r->tpl22222_off = 0;
    r->send = r->sends = r->mode = r->modes = r->detail = 0;
    if (!r->ctx_off || !r->lookup) { r->detail = 1; return 2; }
    for (uint32_t a = AOB_SAFE_SCAN_START + 0x400; a < AOB_SAFE_SCAN_END - 0x400; ++a) {
        if (base[a] == 0x48 && CODE_IS(a, "\x48\x63\x89\x74\x15\x00\x00\x41\xBF\x09\x37\x2F\x80\x48\x3B\x4D\xC0\x72")) { r->send = a; r->sends++; }
        else if (base[a] == 0x55 && CODE_IS(a, "\x55\x48\x89\xE5\x48\x8B\x8F\x38\x06\x00\x00\x80\x79\x2F\x02\x0F\x85")) { r->mode = a; r->modes++; }
    }

    // send: r13 = context, rbx = report of the program, [rbp-0x40] = its size
    if (r->sends != 1 || !CODE_IS(r->send + 19, "\x49\x81\xC5\xCC\x0E\x02\x00\x48\x89\xDF\xB9\x01\x00\x00\x00\x48\x8B\x55\xC0")) { r->detail = 2; return 2; }
    uint32_t locks = 0, lookups = 0, unlocks = 0;
    for (uint32_t a = r->send - 0x1C0; a < r->send; ++a) {
        if (base[a] != 0xE8) continue;
        uint32_t to = code_dest(base, a + 1);
        if (!to) continue;
        if (CODE_IS(a + 5, "\x85\xC0\x0F\x85") && !lookups) { r->lock_off = to; ++locks; }
        if (CODE_IS(a + 5, "\x48\x85\xC0\x0F\x84") && to == r->lookup) ++lookups;
        if (CODE_IS(a - 3, "\x44\x89\xFF") && lookups) { r->unlock_off = to; ++unlocks; }
    }
    if (locks != 1 || lookups != 1 || unlocks != 1) { r->detail = 3; return 2; }
    uint32_t lock = r->lock_off, unlock = r->unlock_off;
    if (!CODE_IS(lock, "\x55\x48\x89\xE5\x48\x8D\x3D") || !CODE_IS(lock + 11, "\xE8") || !CODE_IS(lock + 16, "\x31\xC0\x5D\xC3") ||
        !CODE_IS(unlock, "\x55\x48\x89\xE5\x53\x50\x89\xFB\x48\x8D\x3D") || !CODE_IS(unlock + 15, "\xE8") ||
        !CODE_IS(unlock + 20, "\x89\xD8\x48\x83\xC4\x08\x5B\x5D\xC3")) { r->detail = 4; return 2; }
    uint32_t mutex = audio_mutex(base, lock + 4, r->ctx_off);
    if (!mutex || audio_mutex(base, unlock + 8, r->ctx_off) != mutex || (r->known_lock && r->known_lock != lock)) { r->detail = 5; return 2; }

    // mode: rdi = link, then rax = link and rdi = context
    uint32_t m = r->mode;
    if (r->modes != 1 ||
        !CODE_IS(m + 0x15, "\x0F\xB7\x51\x28\x81\xFA\x4C\x05\x00\x00\x0F\x85") ||
        !CODE_IS(m + 0x25, "\x0F\xB7\x49\x2A\x81\xF9\xC4\x05\x00\x00\x0F\x85") ||
        !CODE_IS(m + 0x35, "\x48\x89\xF8\x48\x8B\x3F\x83\x78\x1C\x02") ||
        !CODE_IS(m + 0x7B, "\xBE\x04\x08\x00\x00\x89\x48\x18\x0F\xB7\x48\x48\x31\xC0\x5D\xE9") ||
        !CODE_IS(m + 0xD7, "\x0F\xB7\x48\x48\xC7\x80\x64\x15\x00\x00\x18\x3C\x00\x00") ||
        !CODE_IS(m + 0xEC, "\xBE\x0F\x04\x00\x00\x41\xB8\x18\x3C\x00\x00\xEB\x2C") ||
        !CODE_IS(m + 0x105, "\x0F\xB7\x48\x48") ||
        !CODE_IS(m + 0x110, "\xBE\x0F\x04\x00\x00\x41\xB8\x18\x33\x00\x00\xC7\x80\x64\x15\x00\x00\x18\x33\x00\x00\x31\xC0\x5D\xE9") ||
        !CODE_IS(m + 0x14B, "\xBE\x03\x08\x00\x00\x41\xB8\x12\x00\x00\x00\x41\xB9\x12\x00\x00\x00\x89\x48\x18\x0F\xB7\x48\x48\x31\xC0\x6A\x00\x6A\x01\xE8")) { r->detail = 6; return 2; }
    uint32_t hci = code_dest(base, m + 0x8B);
    if (!hci || code_dest(base, m + 0x129) != hci || code_dest(base, m + 0x16A) != hci ||
        !CODE_IS(hci, "\x55\x48\x89\xE5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xEC")) { r->detail = 7; return 2; }
    r->tpl2_off = audio_text(base, m + 0x74, "2", 2);
    r->tpl22_off = audio_text(base, m + 0xE5, "22", 3);
    r->tpl22222_off = audio_text(base, m + 0x144, "22222", 6);
    if (!r->tpl2_off || !r->tpl22_off || !r->tpl22222_off || audio_text(base, m + 0x109, "22", 3) != r->tpl22_off) { r->detail = 8; return 2; }
    r->hci_off = hci;
    return 0;
}

static int read_audio_places(void* thread, struct AudioPlacesArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    return find_audio_places((const uint8_t*)base, args->request);
}

// Called when a DualSense in Extended mode is there and Game Audio is on. The result stays until OneFamily starts again
static bool audio_places(void) {
    if (s_audio_kernel.state != AUDIO_UNKNOWN) return s_audio_kernel.state == AUDIO_READY;
    struct AudioPlaces *at = &s_audio_kernel.at;
    memset(at, 0, sizeof(*at));
    if (s_current_fw_bcd == 0x0900) {
        at->ctx_off = 0x2613DB0u;
        // The table of 9.00 has no lock for the allowlist; these are the bthid mutex functions used by the timer dispatcher.
        at->lock_off = 0x5AFF70u;
        at->unlock_off = 0x5AFFF0u;
        at->hci_off = 0x5AB4D0u;
        at->tpl2_off = 0xAD5CC0u;
        at->tpl22_off = 0xAD5CC2u;
        at->tpl22222_off = 0xAD5CC5u;
        s_audio_kernel.state = AUDIO_READY;
        return true;
    }
    if (s_current_fw_bcd < 0x0900) return false; // the structures of the driver are not known there

    const char *tag = search_tag(s_current_fw_bcd);
    if (ext_marker_exists(AUDIO_PENDING_FILE)) {
        bool blocked = stopped_again(AUDIO_RETRY_FILE, AUDIO_BLOCKED_FILE);
        daemon_sys_unlink(AUDIO_PENDING_FILE);
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: the console stopped right after the last use, off %s", blocked ? "with this version" : "until the next start");
        s_audio_kernel.state = AUDIO_CRASHED;
        return false;
    }
    if (marker_is(AUDIO_BLOCKED_FILE, tag)) {
        daemon_log(LOG_LEVEL_WARN, "DualSense audio: off with this version, the console stopped twice (delete %s to try again)", AUDIO_BLOCKED_FILE);
        s_audio_kernel.state = AUDIO_CRASHED;
        return false;
    }
    uint32_t verified = verified_ctx_off(s_current_fw_bcd);
    if (!verified || verified == s_derived_ctx_off) at->ctx_off = s_derived_ctx_off;
    at->lookup = s_derived_lookup;
    at->known_lock = s_discovered_lock;
    long rc = daemon_syscall(SYS_KEXEC, (long)read_audio_places, (long)at, 0);
    bool ready = rc == 0 && at->detail == 0 && at->hci_off;
    s_audio_kernel.state = ready ? AUDIO_READY : AUDIO_NOT_FOUND;
    s_audio_kernel.proven = marker_is(AUDIO_OK_FILE, tag);
    daemon_log(ready ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "DualSense audio: FW 0x%04X, rc=%ld, detail=%u, ctx=0x%07X, send=0x%06X (%u), mode=0x%06X (%u), "
               "lock=0x%06X, unlock=0x%06X, hci=0x%06X, texts=0x%06X: %s", s_current_fw_bcd, rc, at->detail, at->ctx_off, at->send, at->sends, at->mode, at->modes,
               at->lock_off, at->unlock_off, at->hci_off, at->tpl2_off, ready ? "ready" : "kernel code not recognised, Game Audio stays off");
    return ready;
}

// Before each change of the link, until it has worked once
static bool audio_guard(bool fast) {
    if (s_current_fw_bcd == 0x0900 || s_audio_kernel.proven) return true;
    if (!s_audio_kernel.pending) {
        if (!ext_write_marker(AUDIO_PENDING_FILE)) {
            daemon_sys_unlink(AUDIO_PENDING_FILE);
            if (!fast) return true; // the way back is always better than staying in the fast mode
            daemon_log(LOG_LEVEL_WARN, "DualSense audio: crash guard not writable, Game Audio stays off");
            s_audio_kernel.state = AUDIO_NO_GUARD;
            return false;
        }
        daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
        s_audio_kernel.pending = true;
    }
    s_audio_kernel.guard_us = daemon_sys_time_us();
    if (fast) s_audio_kernel.fast = true;
    else s_audio_kernel.normal = true;
    return true;
}

static void audio_guard_poll(uint64_t now_us) {
    if (!s_audio_kernel.pending || now_us - s_audio_kernel.guard_us < AUDIO_GUARD_US) return;
    s_audio_kernel.pending = false;
    daemon_sys_unlink(AUDIO_PENDING_FILE);
    if (!s_audio_kernel.fast || !s_audio_kernel.normal) return;
    s_audio_kernel.proven = true;
    write_marker(AUDIO_OK_FILE, search_tag(s_current_fw_bcd));
    daemon_sys_unlink(AUDIO_RETRY_FILE);
}

static int set_link_audio_mode(BtDevice* dev, bool fast) {
    if (!dev || !dev->address || !audio_places() || !audio_guard(fast)) return -1;
    static struct AudioLinkModeRequest req; // written from Ring 0
    const struct AudioPlaces *at = &s_audio_kernel.at;
    memset(&req, 0, sizeof(req));
    req.address = dev->address;
    req.mode = fast ? 0u : 1u;
    req.ctx_off = at->ctx_off;
    req.lock_off = at->lock_off;
    req.unlock_off = at->unlock_off;
    req.hci_off = at->hci_off;
    req.tpl2_off = at->tpl2_off;
    req.tpl22_off = at->tpl22_off;
    req.tpl22222_off = at->tpl22222_off;
    long rc = daemon_syscall(SYS_KEXEC, (long)dualsense_audio_mode_ring0, (long)&req, 0);
    if (rc != 0 || req.rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): audio link mode %s failed (rc=%ld req_rc=%u handle=0x%X)",
                   (unsigned long long)dev->address, fast ? "fast" : "normal", rc, req.rc, req.handle);
        return -1;
    }
    return 0;
}

// Extended mode: the DualSense switches to 78-byte reports when it gets one, and back only when it connects again.
// extended_poll() therefore sends one first. The kernel compares its size with the limit of the connection before
// it sends anything: when it refuses it, the controller never got it and stays in Safe Mode.
//
// On a firmware where nobody has seen Extended mode yet, one doubt is left: that the reports of the controller do not
// come back. Then its buttons would be dead. After two such connections Safe Mode is used, until the user selects Safe
// Mode and then Extended, or installs another version.
//
// Below 9.00 nobody has sent a report to a DualSense yet. It is done only if the kernel has the code that allows the
// larger ones, see search_limit(). If the console stops in the first 30 seconds, it is Safe Mode until the same choice.
#define EXT_OFF_FILE       "/data/onefamily/extended.off"
#define EXT_PROVEN_FILE    "/data/onefamily/extended.ok"
#define EXT_PENDING_FILE   "/data/onefamily/extended.pending"
#define EXT_STOPPED_FILE   "/data/onefamily/extended.stopped"
#define EXT_GUARD_US       30000000ULL
#define EXT_REFUSED        0x802F3709U // larger than the limit of the connection
#define EXT_SILENT_MAX     2

static bool     s_ext_proven = false;  // reports of Extended mode arrived on this firmware
static uint32_t s_ext_silent = 0;      // connections where they did not
static uint64_t s_ext_guard_us = 0;    // below 9.00: time of the first report, 0 = none yet

static bool write_marker(const char *path, const char *text) {
    int fd = daemon_sys_open(path, 0x0001 | 0x0200 | 0x0400, 0666);
    if (fd < 0) return false;
    bool ok = (daemon_sys_write(fd, text, strlen(text)) == (int)strlen(text));
    if (daemon_syscall(SYS_FSYNC, (long)fd, 0L, 0L) != 0) ok = false;
    daemon_sys_close(fd);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    return ok;
}

static bool ext_write_marker(const char *path) {
    return write_marker(path, "1\n");
}

static bool marker_is(const char *path, const char *text) {
    char content[64];
    int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) return false;
    int size = daemon_sys_read(fd, content, sizeof(content));
    daemon_sys_close(fd);
    return size == (int)strlen(text) && memcmp(content, text, (size_t)size) == 0;
}

static bool ext_marker_exists(const char *path) {
    int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) return false;
    daemon_sys_close(fd);
    return true;
}

// Firmwares where a tester used Extended mode
static bool extended_known_firmware(void) {
    switch (s_current_fw_bcd) {
        case 0x0900: case 0x1100: case 0x1250: case 0x1302: case 0x1304: case 0x1350: case 0x1352: return true;
        default: return false;
    }
}

static bool extended_wanted(void) {
    return g_daemon_config.dualsense_bt_mode >= 1 && (s_current_fw_bcd >= 0x0900 || s_ext_limit) && !s_ext_off;
}

// Before the first report below 9.00. False = the file cannot be written: nothing is sent
static bool extended_guard(uint64_t now_us) {
    if (s_current_fw_bcd >= 0x0900 || s_ext_proven || s_ext_guard_us) return true;
    if (!write_marker(EXT_PENDING_FILE, search_tag(s_current_fw_bcd))) {
        daemon_sys_unlink(EXT_PENDING_FILE);
        return false;
    }
    s_ext_guard_us = now_us;
    return true;
}

static void extended_guard_done(void) {
    if (s_ext_guard_us && s_ext_guard_us != ~0ULL) {
        daemon_sys_unlink(EXT_PENDING_FILE);
        s_ext_guard_us = ~0ULL; // the console is still here: not again until the next start
    }
}

// Called at start and whenever the settings change
static void extended_refresh(void) {
    static bool s_checked = false;
    if (!s_checked) {
        s_checked = true;
        const char *tag = search_tag(s_current_fw_bcd);
        s_ext_proven = extended_known_firmware() || marker_is(EXT_PROVEN_FILE, tag);
        if (marker_is(EXT_PENDING_FILE, tag)) {
            write_marker(EXT_STOPPED_FILE, tag);
            daemon_notify("OneFamily: DualSense in Safe Mode after a crash");
        }
        s_ext_stopped = !s_ext_proven && marker_is(EXT_STOPPED_FILE, tag);
        s_ext_off = s_ext_stopped || (!s_ext_proven && marker_is(EXT_OFF_FILE, tag));
        daemon_sys_unlink(EXT_PENDING_FILE); // also the one of versions before 1.4.0
        daemon_sys_unlink("/data/onefamily/extended.blocked");
        if (s_ext_off) daemon_log(LOG_LEVEL_WARN, "DualSense BT: Extended mode is off on this firmware, %s",
                                  s_ext_stopped ? "the console stopped right after the first try" : "nothing arrived with it");
    }
    if (g_daemon_config.dualsense_bt_mode == 0) {
        if (s_ext_off) {
            daemon_sys_unlink(EXT_OFF_FILE);
            daemon_sys_unlink(EXT_STOPPED_FILE);
        }
        s_ext_off = s_ext_stopped = false;
        s_ext_silent = 0;
        for (int i = 0; i < BT_MAX_DEVICES; ++i) { // a new try
            s_devices[i].extended_refused = false;
            s_devices[i].extended_tries = 0;
        }
    }
}

// The first report of Extended mode arrived
static void extended_works(void) {
    s_ext_silent = 0;
    if (s_ext_proven) return;
    s_ext_proven = true;
    extended_guard_done();
    write_marker(EXT_PROVEN_FILE, search_tag(s_current_fw_bcd));
    daemon_log(LOG_LEVEL_INFO, "DualSense BT: Extended mode works on FW 0x%04X", s_current_fw_bcd);
}

// No input for 3 seconds. A connection whose channels were opened twice is silent for another reason: see the pairing fix
static void extended_silent(BtDevice *dev) {
    if (s_ext_proven || s_ext_off || !dev->extended_ready || dev->extended_mode || dev->silence_count != 1 ||
        pairing_opened_twice(dev->address)) return;
    if (++s_ext_silent < EXT_SILENT_MAX) return;
    s_ext_off = true;
    write_marker(EXT_OFF_FILE, search_tag(s_current_fw_bcd));
    daemon_log(LOG_LEVEL_WARN, "DualSense BT: no reports in Extended mode, Safe Mode from the next connection");
    daemon_notify("OneFamily: DualSense in Safe Mode. Turn it off and on again");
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
        if (dev->kind == KIND_XBOX) {
            if (!dev->connected) continue;
            pads[count++] = (AppLinkPad){
                .slot = dev->vpad_slot, .type = "xboxone", .name = is_low_energy(dev) ? xbox_le_name(dev) : "Xbox One S Controller",
                .vid = XBOX_VID, .pid = xbox_file_pid(dev),
                .bluetooth = true, .battery = dev->last_logged_battery_pct, .charging = dev->battery_status == 1, .extended = true,
                .vibration = xbox_can_vibrate(dev), .extras = xbox_has_share(dev) ? "xbox_share" : NULL,
            };
            continue;
        }
        if (is_joycon(dev)) {
            const BtDevice *other = joycon_partner(dev);
            bool right = dev->link_pid == SWITCH_JOYCON_R_PID, both = other && other->connected;
            if (!dev->connected || (both && dev->vpad_slot < 0)) continue; // the left one shows both
            AppLinkPad pad = {
                .slot = dev->vpad_slot, .type = "joycon_wait", .name = right ? "Joy-Con (right)" : "Joy-Con (left)",
                .vid = SWITCH_PRO_VID, .pid = SWITCH_JOYCON_L_PID, .bluetooth = true, .battery = dev->last_logged_battery_pct,
                .charging = dev->battery_status == 1, .extended = true, .motion = dev->sw_full, .vibration = switch_can_vibrate(dev),
            };
            if (both) {
                pad.type = "joycon_pair";
                pad.name = "Joy-Con (left + right)";
                pad.pid = SWITCH_JOYCON_GRIP_PID;
                pad.motion = dev->sw_full || other->sw_full;
                pad.vibration = switch_can_vibrate(dev) || switch_can_vibrate(other);
                if (other->last_logged_battery_pct >= 0 && other->last_logged_battery_pct < pad.battery) { // the one to charge first
                    pad.battery = other->last_logged_battery_pct;
                    pad.charging = other->battery_status == 1;
                }
            } else if (dev->jc_hold == JC_SIDEWAYS) {
                pad.type = right ? "joycon_right" : "joycon_left";
                pad.name = right ? "Joy-Con (right), sideways" : "Joy-Con (left), sideways";
            } else {
                pad.slot = -1;
            }
            pads[count++] = pad;
            continue;
        }
        if (dev->kind == KIND_NINTENDO) {
            if (!dev->connected) continue;
            pads[count++] = (AppLinkPad){
                .slot = dev->vpad_slot, .type = "switch_pro", .name = "Switch Pro Controller", .vid = SWITCH_PRO_VID, .pid = SWITCH_PRO_PID,
                .bluetooth = true, .battery = dev->last_logged_battery_pct, .charging = dev->battery_status == 1, .extended = true,
                .motion = dev->sw_full, .vibration = switch_can_vibrate(dev),
            };
            continue;
        }
        bool ext = dev->extended_mode || dev->extended_ready;
        // Two reports and then nothing (Issues #120, #125). In Extended mode a working controller never stops
        // sending. In Safe mode it may just wait for a button. After 30 s the driver marks it as away, but the
        // link is still there: keep showing the problem until the kernel reports the disconnection.
        bool nothing = dev->reports_seen < 10 && now >= dev->last_input_time + 3000000ULL;
        if (!dev->connected && !(ext && nothing && dev->away_since != 0 && dev->last_ev_type != 0x19)) continue;
        pads[count++] = (AppLinkPad){
            .slot = dev->vpad_slot, .type = "dualsense", .name = dev->pid == SONY_DUALSENSE_EDGE_PID ? "DualSense Edge" : "DualSense",
            .vid = 0x054C, .pid = dev->pid ? dev->pid : SONY_DUALSENSE_PID, .model_unknown = !dev->pid, .bluetooth = true,
            .extras = ext ? DUALSENSE_EXTRAS(dev->pid) : NULL,
            .battery = dev->last_logged_battery_pct, .charging = dev->battery_status == 1, .extended = ext,
            .extended_refused = dev->extended_refused, .silent = !nothing ? 0 : ext ? 1 : 2,
            .motion = ext, .vibration = ext && !dev->output_unsupported,
        };
    }
    return count;
}

void bt_driver_app_state(AppLinkBluetooth *state) {
    state->fw_bcd = s_current_fw_bcd;
    state->extended = s_current_fw_bcd < 0x0900 && !s_ext_limit ? 3 : s_ext_stopped ? 4 : s_ext_off ? 2 : s_ext_proven ? 1 : 0;
    state->bluetooth = s_bt_fd >= 0;
    state->search = s_search_state;
    state->more = s_more_state;
    state->more_setting = s_more_setting;
    state->low_energy = s_current_fw_bcd >= 0x0900 || bt_driver_low_energy_older();
    state->both = s_current_fw_bcd < 0x0900 || s_both_blocked ? 0 : s_both_possible;
    state->edge = s_edge_state;
    state->pairing_fix = s_refresh.active ? 1 : !pairing_fix_firmware() ? 0 : !g_daemon_config.dualsense_pairing_fix ? 2 :
                         s_refresh.blocked ? 5 : s_refresh.skip ? 3 : s_refresh.tried ? 4 : 1;
    state->audio = s_current_fw_bcd == 0x0900 || s_audio_kernel.proven ? 5 : s_audio_kernel.state;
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
    ds4->vel.x = ((float)raw_accel[0] - dev->calibration.accel_bias[0]) * dev->calibration.accel_scale[0];
    ds4->vel.y = ((float)raw_accel[1] - dev->calibration.accel_bias[1]) * dev->calibration.accel_scale[1];
    ds4->vel.z = ((float)raw_accel[2] - dev->calibration.accel_bias[2]) * dev->calibration.accel_scale[2];

    const float accel[3] = { ds4->vel.x, ds4->vel.y, ds4->vel.z };
    for (unsigned i = 0; i < 3; ++i) omega[i] = (float)raw_gyro[i] * dev->calibration.gyro_scale[i];
    if (motion_bias_update(&dev->motion_bias, omega, accel, dev->last_input_time)) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): motion drift corrected (x=%d y=%d z=%d, 1000 = 1 deg/s)",
                   (unsigned long long)dev->address, motion_bias_mdps(&dev->motion_bias, 0),
                   motion_bias_mdps(&dev->motion_bias, 1), motion_bias_mdps(&dev->motion_bias, 2));
    }
    ds4->acell.x = omega[0];
    ds4->acell.y = omega[1];
    ds4->acell.z = omega[2];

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

#define BT_OPEN_FAILED -1
#define BT_OPEN_NEW     0
#define BT_OPEN_AGAIN   1 // the virtual pad was held for it

static const char *bt_name(const BtDevice *dev) {
    if (dev->kind == KIND_XBOX) return is_low_energy(dev) ? "Xbox (Low Energy)" : "Xbox One S";
    if (is_joycon(dev)) return dev->jc_hold == JC_JOINED ? "Joy-Con (left + right)" : dev->link_pid == SWITCH_JOYCON_R_PID ? "Joy-Con (right)" : "Joy-Con (left)";
    return dev->kind == KIND_NINTENDO ? "Switch Pro" : "DualSense";
}

// First input report of a connection
static int bt_dev_open(BtDevice *dev) {
    uint64_t now = daemon_sys_time_us();
    bool again = dev->vpad_slot >= 0, long_away = false;
    if (again) {
        long_away = dev->away_since != 0 && now - dev->away_since > 120000000ULL;
    } else {
        if (now < dev->slot_retry_us) return BT_OPEN_FAILED;
        int rc = vpad_slot_open_dev(VPAD_SOURCE_BT, dev->address, &dev->vpad_slot);
        if (rc != 0 || dev->vpad_slot < 0) {
            if (rc != -16) {
                daemon_log(LOG_LEVEL_WARN, "%s BT 0x%llX: no virtual pad slot available (rc=%d)",
                           bt_name(dev), (unsigned long long)dev->address, rc);
                dev->slot_retry_us = now + 2500000ULL; // e.g. all virtual pads are taken
            }
            dev->vpad_slot = -1;
            return BT_OPEN_FAILED;
        }
    }
    dev->connected = true;
    dev->away_since = 0;
    dev->last_calibration_attempt = daemon_sys_time_us();
    int player = vpad_get_assigned_slot_num(dev->vpad_slot);
    if (!again) daemon_notify("OneFamily: %s Wireless (Player %d)", bt_name(dev), player);
    else if (long_away) daemon_notify("OneFamily: %s (Player %d) Reconnected", bt_name(dev), player);
    daemon_log(LOG_LEVEL_INFO, "controller_%s: %s BT 0x%llX (Slot %d, Player %d)", again ? "reconnected" : "connected",
               bt_name(dev), (unsigned long long)dev->address, dev->vpad_slot, player);
    // The virtual pad was fed all the time and is still connected: no other scePadSetConnection(handle, 1). With it the
    // PS4 ignored the buttons in 5 reconnections out of 5, without it in none of 7, but later it did no harm in 9 more, so
    // it is not the whole explanation (@ezecernadas, Issue #120)
    reconnect_fix_connected(dev, dev->last_calibration_attempt);
    return again ? BT_OPEN_AGAIN : BT_OPEN_NEW;
}

struct SynthTouch {
    bool     active;
    uint8_t  swipe; // SWIPE_*, 0 = a finger that does not move
    uint16_t x, y;
};

enum { SWIPE_NONE, SWIPE_RIGHT, SWIPE_LEFT, SWIPE_DOWN, SWIPE_UP };

// Where the finger is now: 180 ms from one side to the other, and again
static void swipe_finger(uint8_t swipe, uint64_t now, uint16_t *x, uint16_t *y) {
    uint32_t phase = (uint32_t)((now / 1000ULL) % 180ULL);
    *x = 960;
    *y = 470;
    if (swipe == SWIPE_RIGHT) *x = (uint16_t)(360 + (phase * 1200) / 180);
    if (swipe == SWIPE_LEFT) *x = (uint16_t)(1560 - (phase * 1200) / 180);
    if (swipe == SWIPE_DOWN) *y = (uint16_t)(170 + (phase * 600) / 180);
    if (swipe == SWIPE_UP) *y = (uint16_t)(770 - (phase * 600) / 180);
}

// Universal shortcuts and deferred Share (Issues #82, #83, #88, #89, #100)
static struct SynthTouch bt_shortcuts(BtDevice *dev, OrbisPadData *ds4, uint64_t now_combo) {
    struct SynthTouch touch = { false, SWIPE_NONE, 0, 0 };
    int combo_mod = g_daemon_config.touchpad_combo_modifier;

    if (combo_mod == CONFIG_COMBO_MOD_DISABLED) {
        dev->share_combo_active = false;
        dev->share_was_down = false;
        dev->share_hold_forwarded = false;
        dev->share_tap_until_us = 0;
    } else {
        uint32_t mod_bit = (combo_mod == CONFIG_COMBO_MOD_L3) ? DS4_BUTTON_L3 : DS4_BUTTON_SHARE;
        bool mod_phys_down = (ds4->buttons & mod_bit) != 0;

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
                int rx_delta = (int)ds4->rightStick.x - 128;
                int ry_delta = (int)ds4->rightStick.y - 128;

                // 1. Modifier + Options -> Center Touchpad Click
                if (ds4->buttons & DS4_BUTTON_OPTIONS) {
                    ds4->buttons &= ~(mod_bit | DS4_BUTTON_OPTIONS);
                    ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                    touch.x = 960;
                    touch.y = 470;
                    touch.active = true;
                    combo_matched = true;
                }
                // 2. Modifier + D-Pad Up -> Center Touchpad Click
                else if (ds4->buttons & DS4_BUTTON_DPAD_UP) {
                    ds4->buttons &= ~(mod_bit | DS4_BUTTON_DPAD_UP);
                    ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                    touch.x = 960;
                    touch.y = 470;
                    touch.active = true;
                    combo_matched = true;
                }
                // 3. Modifier + L1 or D-Pad Left -> Left Touchpad Click (Issue #89)
                else if (ds4->buttons & (DS4_BUTTON_L1 | DS4_BUTTON_DPAD_LEFT)) {
                    ds4->buttons &= ~(mod_bit | DS4_BUTTON_L1 | DS4_BUTTON_DPAD_LEFT);
                    ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                    touch.x = 400;
                    touch.y = 470;
                    touch.active = true;
                    combo_matched = true;
                }
                // 4. Modifier + R1 or D-Pad Right -> Right Touchpad Click (Issue #89)
                else if (ds4->buttons & (DS4_BUTTON_R1 | DS4_BUTTON_DPAD_RIGHT)) {
                    ds4->buttons &= ~(mod_bit | DS4_BUTTON_R1 | DS4_BUTTON_DPAD_RIGHT);
                    ds4->buttons |= DS4_BUTTON_TOUCHPAD;
                    touch.x = 1520;
                    touch.y = 470;
                    touch.active = true;
                    combo_matched = true;
                }
                // 5. Modifier + D-Pad Down -> PS Button
                else if (ds4->buttons & DS4_BUTTON_DPAD_DOWN) {
                    ds4->buttons &= ~(mod_bit | DS4_BUTTON_DPAD_DOWN);
                    ds4->buttons |= DS4_BUTTON_PS;
                    combo_matched = true;
                }
                // 6. Modifier + Right Stick -> Directional Capacitive Touchpad Swipe (Issues #82, #83, #88)
                else if (rx_delta > 45 || rx_delta < -45 || ry_delta > 45 || ry_delta < -45) {
                    ds4->buttons &= ~mod_bit;
                    ds4->rightStick.x = 128;
                    ds4->rightStick.y = 128;
                    int abs_rx = rx_delta < 0 ? -rx_delta : rx_delta;
                    int abs_ry = ry_delta < 0 ? -ry_delta : ry_delta;
                    if (abs_rx >= abs_ry) touch.swipe = rx_delta > 0 ? SWIPE_RIGHT : SWIPE_LEFT;
                    else touch.swipe = ry_delta > 0 ? SWIPE_DOWN : SWIPE_UP;
                    swipe_finger(touch.swipe, now_combo, &touch.x, &touch.y);
                    touch.active = true;
                    combo_matched = true;
                }
            }

            if (combo_matched) {
                dev->share_combo_active = true;
            } else if (dev->share_combo_active) {
                // Asynchronous release de-ghosting
                ds4->buttons &= ~mod_bit;
            } else if (combo_mod == CONFIG_COMBO_MOD_SHARE && !dev->share_hold_forwarded) {
                if ((now_combo - dev->share_down_since_us) >= 600000ULL) {
                    dev->share_hold_forwarded = true;
                } else {
                    ds4->buttons &= ~DS4_BUTTON_SHARE;
                }
            }
        } else {
            dev->share_combo_active = false;
            if (combo_mod == CONFIG_COMBO_MOD_SHARE && dev->share_tap_until_us != 0) {
                if (now_combo < dev->share_tap_until_us) {
                    ds4->buttons |= DS4_BUTTON_SHARE;
                } else {
                    dev->share_tap_until_us = 0;
                }
            }
        }
    }
    return touch;
}

static void bt_send_pad(BtDevice *dev, OrbisPadData *ds4, const struct SynthTouch *touch) {
    dev->swipe = SWIPE_NONE;
    if (touch->active && ds4->touch.fingers == 0) {
        dev->swipe = touch->swipe;
        ds4->touch.fingers = 1;
        ds4->touch.touch[0].finger = 1;
        ds4->touch.touch[0].x = touch->x;
        ds4->touch.touch[0].y = touch->y;
    }
    dev->last_pad_data = *ds4;
    if (dev->vpad_slot >= 0) vpad_send_data_slot(dev->vpad_slot, ds4);
}

// -------------------------------------------------------------
// Switch Pro Controller and Joy-Con: reports, commands and vibration
// -------------------------------------------------------------
// It starts with short reports (0x3F: buttons and sticks, only when something changes). After four commands it sends full
// ones all the time (0x30, 49 bytes, with the motion sensors) and can vibrate. The kernel refuses reports that are
// longer than the size it keeps for the link, and nobody has seen that size for this controller on 9.00: if nothing
// arrives after the first command, OneFamily asks for the short reports again.
#define SW_FULL_WAIT_US   1500000ULL
#define SW_ANSWER_US      250000ULL
#define SW_HOLD_US        300000000ULL // short reports: how long the last state is repeated without a new one. The kernel tells when it is gone
#define BT_BUSY           0x802F3707U // the last report to the controller is still being sent

static bool switch_format(const uint8_t *report, size_t length) {
    return (report[0] == 0x3F && length >= sizeof(SwitchSimpleReport)) ||
           ((report[0] == 0x30 || report[0] == 0x21) && length >= 13);
}

// Input (16 bytes, 17 with the newer firmware), Xbox button, battery
static bool xbox_format(const uint8_t *report, size_t length) {
    return (report[0] == 0x01 && (length == 16 || length == 17 || length == 78)) || ((report[0] == 0x02 || report[0] == 0x04) && length >= 2);
}

static bool brand_is_on(int brand) {
    return s_more_state == MORE_ON && (s_more_brand == brand || s_more_brand == BRAND_BOTH);
}

// Whose controller is it? Decided once for each connection: by the kernel, or by the first report if the controller was
// already connected when OneFamily started. The simple report of the DualSense has 10 or 78 bytes.
// KIND_* of a brand that the kernel named, KIND_IGNORED if it is off: one that is still connected after the setting was
// changed. KIND_DUALSENSE = not one of these brands, or not known
static uint8_t bt_link_kind(const BtDevice *dev) {
    if (dev->link_vid == SWITCH_PRO_VID) return brand_is_on(BRAND_NINTENDO) ? KIND_NINTENDO : KIND_IGNORED;
    if (is_low_energy(dev)) return brand_is_on(BRAND_XBOX_LE) ? KIND_XBOX : KIND_IGNORED; // nothing else is accepted that way
    if (dev->link_vid == XBOX_VID) return brand_is_on(BRAND_XBOX) ? KIND_XBOX : KIND_IGNORED;
    return KIND_DUALSENSE;
}

// It must not take an entry, which another controller may need
static bool bt_address_ignored(uint64_t address) {
    if (bt_dev_find(address)) return false;
    static BtDevice link;
    link.address = address;
    link.link_vid = link.link_pid = 0;
    bt_link_identify(&link);
    return bt_link_kind(&link) == KIND_IGNORED;
}

static uint8_t bt_report_kind(const BtDevice *dev, const uint8_t *report, size_t length) {
    if (dev->reports_seen > 0) return dev->kind;
    uint8_t link_kind = bt_link_kind(dev);
    if (link_kind != KIND_DUALSENSE) return link_kind;
    if (s_more_state != MORE_ON || dev->link_vid == SONY_VID) return KIND_DUALSENSE;
    if (dev->kind != KIND_DUALSENSE) return dev->kind;
    if (brand_is_on(BRAND_NINTENDO) && switch_format(report, length)) return KIND_NINTENDO;
    if (brand_is_on(BRAND_XBOX) && length != 78 && xbox_format(report, length)) return KIND_XBOX;
    return KIND_DUALSENSE;
}

// "out" starts with the number of the report. The kernel sends it as it is: by Low Energy the number is not a part of the
// data, the kernel uses it only to find the report
static long bt_send_report(BtDevice *dev, uint8_t *out, uint32_t size) {
    const uint32_t skip = is_low_energy(dev) ? 1 : 0;
    struct {
        uint64_t address;
        void*    buffer;
        uint64_t size;
        uint64_t report_id;
    } req = { dev->address, out + skip, size - skip, out[0] };
    long rc = daemon_syscall(SYS_IOCTL, s_bt_fd, 0x80206232UL, (long)&req);
    bt_note_output(dev, (uint32_t)rc);
    return rc;
}

static long switch_send(BtDevice *dev, uint8_t *out, uint32_t size) {
    long rc = bt_send_report(dev, out, size);
    if (rc == 0) dev->sw_counter = (dev->sw_counter + 1) & 0x0F;
    return rc;
}

static long switch_command(BtDevice *dev, uint8_t command, uint8_t value) {
    uint8_t out[12] = { 0x01, dev->sw_counter };
    encode_switch_rumble(out + 2, 0, 0);
    encode_switch_rumble(out + 6, 0, 0);
    out[10] = command;
    out[11] = value;
    return switch_send(dev, out, sizeof(out));
}

static bool switch_only_listen(void) {
    return g_daemon_config.more_bluetooth == 2 || !older_try(&s_older_output);
}

static void switch_setup(BtDevice *dev, uint64_t now_us) {
    static const struct { uint8_t command, value; } steps[SW_SETUP_STEPS] = {
        { 0x03, 0x30 },  // full reports
        { 0x40, 0x01 },  // motion sensors
        { 0x48, 0x01 },  // vibration
        { 0x30, 0x01 },  // player lights
    };
    if (dev->kind != KIND_NINTENDO || !dev->connected) return;
    if (dev->sw_basic || switch_only_listen()) {
        // Back to short reports. The controller keeps the mode until it is turned off, so ask more than once
        if (dev->sw_basic && dev->sw_tries < 3 && now_us - dev->sw_sent_us >= 50000ULL) {
            dev->sw_sent_us = now_us;
            if ((uint32_t)switch_command(dev, 0x03, 0x3F) != BT_BUSY) dev->sw_tries++;
        }
        return;
    }
    if (dev->sw_start_us && !dev->sw_full && now_us - dev->sw_start_us >= SW_FULL_WAIT_US) {
        daemon_log(LOG_LEVEL_WARN, "%s BT (0x%llX): no full reports, only buttons and sticks (no motion sensors, no vibration)",
                   bt_name(dev), (unsigned long long)dev->address);
        dev->sw_basic = true;
        dev->sw_tries = 0;
        dev->sw_sent_us = 0;
        return;
    }
    if (dev->sw_step >= SW_SETUP_STEPS || (dev->sw_sent_us && now_us - dev->sw_sent_us < SW_ANSWER_US)) return;
    if (dev->sw_tries >= 3) { // no answer: only the first command is needed for the others
        if (!dev->sw_full) return;
        dev->sw_step++;
        dev->sw_tries = 0;
        return;
    }
    uint8_t value = steps[dev->sw_step].value;
    if (dev->sw_step == SW_STEP_LIGHTS) {
        const BtDevice *owner = dev->vpad_slot < 0 && joycon_partner(dev) ? joycon_partner(dev) : dev;
        if (owner->vpad_slot < 0 && is_joycon(dev)) return; // the lights keep running until somebody chooses how to hold it
        int player = owner->vpad_slot >= 0 ? vpad_get_assigned_slot_num(owner->vpad_slot) : 0;
        if (player >= 1 && player <= 4) value = (uint8_t)((1U << player) - 1);
    }
    if (!dev->sw_start_us) dev->sw_start_us = now_us;
    if ((uint32_t)switch_command(dev, steps[dev->sw_step].command, value) == BT_BUSY) return;
    dev->sw_sent_us = now_us;
    dev->sw_tries++;
}

// Answer to a command: byte 13 is the result (bit 7 = accepted), byte 14 the command
static void switch_answer(BtDevice *dev, const uint8_t *report, size_t length) {
    static const uint8_t order[SW_SETUP_STEPS] = { 0x03, 0x40, 0x48, 0x30 };
    if (length < 15 || dev->sw_basic || dev->sw_step >= SW_SETUP_STEPS || report[14] != order[dev->sw_step] || !(report[13] & 0x80)) return;
    dev->sw_step++;
    dev->sw_tries = 0;
    dev->sw_sent_us = 0;
    if (dev->sw_step == SW_SETUP_STEPS) {
        daemon_log(LOG_LEVEL_INFO, "%s BT (0x%llX): motion sensors and vibration are on", bt_name(dev), (unsigned long long)dev->address);
    }
}

// High half of the byte: level 0, 2, 4, 6 or 8, plus 1 while charging
static void switch_battery(BtDevice *dev, uint8_t value) {
    uint8_t level = (value >> 5) & 7;
    dev->battery_pct = level >= 4 ? 100 : level ? (uint8_t)(level * 25) : 5;
    dev->battery_status = (value >> 4) & 1;
    dev->last_logged_battery_pct = dev->battery_pct;
}

// Converts a full report. Without samples of the sensors the translator repeats the last ones
static void switch_convert(BtDevice *dev, const SwitchFullReport *full, OrbisPadData *ds4, bool by_letter) {
    TranslatorConfig cfg;
    translator_init(&cfg);
    cfg.stick_deadzone = g_daemon_config.stick_deadzone;
    cfg.trigger_threshold = g_daemon_config.trigger_threshold;
    cfg.swap_ab = cfg.swap_xy = by_letter;
    cfg.invert_left_y = cfg.invert_right_y = 0;
    int drift[3], previous = translator_select(TRANSLATOR_BT + (int)(dev - s_devices));
    if (dev->motion_new) translator_motion_reset(); // the entry may have been of another controller
    dev->motion_new = false;
    translator_convert_switch_pro(full, ds4, &cfg);
    if (translator_motion_news(drift)) {
        daemon_log(LOG_LEVEL_INFO, "%s BT (0x%llX): motion drift corrected (x=%d y=%d z=%d, 1000 = 1 deg/s)", bt_name(dev),
                   (unsigned long long)dev->address, drift[0], drift[1], drift[2]);
    }
    translator_select(previous);
}

static void bt_send_other(BtDevice *dev, OrbisPadData *ds4, uint16_t vid, uint16_t pid, uint64_t now) {
    app_link_input(dev->vpad_slot, ds4->buttons & ~DS4_DPAD_MASK);
    usb_driver_apply_bt_remap(ds4, vid, pid);
    struct SynthTouch touch = bt_shortcuts(dev, ds4, now);
    ds4->connected = 1;
    ds4->timestamp = now;
    bt_send_pad(dev, ds4, &touch);
}

static void decode_switch_bt_report(BtDevice *dev, const uint8_t *report, size_t length) {
    if (!dev->connected) {
        if (bt_dev_open(dev) == BT_OPEN_FAILED) return;
        usb_driver_load_remap_for_bt();
    }
    dev->last_input_time = daemon_sys_time_us();
    if (report[0] == 0x21) switch_answer(dev, report, length);

    OrbisPadData ds4;
    memset(&ds4, 0, sizeof(ds4));
    if (report[0] == 0x3F) {
        const SwitchSimpleReport *simple = (const SwitchSimpleReport *)report;
        SwitchInputOnlyReport in = {
            .buttons0 = simple->buttons0, .buttons1 = simple->buttons1, .hat = simple->hat,
            .left_stick_x = (uint8_t)(simple->left_stick_x >> 8), .left_stick_y = (uint8_t)(simple->left_stick_y >> 8),
            .right_stick_x = (uint8_t)(simple->right_stick_x >> 8), .right_stick_y = (uint8_t)(simple->right_stick_y >> 8),
        };
        TranslatorConfig cfg;
        translator_init(&cfg);
        cfg.stick_deadzone = g_daemon_config.stick_deadzone;
        cfg.trigger_threshold = g_daemon_config.trigger_threshold;
        cfg.swap_ab = cfg.swap_xy = g_daemon_config.switch_positional == 0;
        cfg.invert_left_y = cfg.invert_right_y = 0;
        dev->sw_full = false;
        translator_convert_switch(&in, &ds4, &cfg);
        if ((in.buttons1 & SWITCH_BTN_HOME) && g_daemon_config.guide_action != CONFIG_GUIDE_TOUCHPAD &&
            g_daemon_config.guide_action != CONFIG_GUIDE_SHARE) ds4.buttons |= DS4_BUTTON_PS;
    } else {
        SwitchFullReport full;
        memset(&full, 0, sizeof(full));
        memcpy(&full, report, length < sizeof(full) ? length : sizeof(full));
        if (length < sizeof(full) || report[0] == 0x21) memset(full.imu_data, 0, sizeof(full.imu_data));
        if (report[0] == 0x30) {
            dev->sw_full = true;
            if (dev->sw_start_us) dev->sw_start_us = dev->last_input_time;
        }
        if (dev->reports_seen == 1) dev->motion_new = true;
        switch_convert(dev, &full, &ds4, g_daemon_config.switch_positional == 0);
        switch_battery(dev, full.battery_conn);
    }
    bt_send_other(dev, &ds4, SWITCH_PRO_VID, SWITCH_PRO_PID, dev->last_input_time);
}

// -------------------------------------------------------------
// Joy-Con
// -------------------------------------------------------------
// As on the Nintendo Switch: L + R makes one controller of the left and the right one, SL + SR uses one alone, held
// sideways with the small buttons up. Until then it has no virtual pad, so the PS4 does not ask who uses it.
// The choice stays when it connects again, and can be changed in the first seconds of a connection.
#define JC_CHOICE_US      10000000ULL
#define JC_STICK_EDGE     1264        // 8 directions: this far from the middle is the edge
#define JC_STICK_DIAGONAL 894
#define JC_MID_LIMIT      350
#define JC_MID_REPORTS    16
#define JC_MID_US         2000000ULL

static BtDevice *joycon_partner(const BtDevice *dev) {
    return dev->kind == KIND_NINTENDO && dev->jc_hold == JC_JOINED ? bt_dev_find(dev->jc_partner) : NULL;
}

// The other half goes back to the choice. A virtual pad cannot move to another controller: it is closed
static void joycon_split(BtDevice *dev) {
    BtDevice *other = joycon_partner(dev);
    dev->jc_hold = JC_WAITING;
    dev->jc_partner = 0;
    if (!other) return;
    other->jc_hold = JC_WAITING;
    other->jc_partner = 0;
    if (other->vpad_slot >= 0) vpad_slot_close(other->vpad_slot);
    other->vpad_slot = -1;
}

static bool joycon_may_choose(const BtDevice *dev, uint64_t now) {
    if (!is_joycon(dev) || !dev->connected) return false;
    const BtDevice *other = joycon_partner(dev);
    return dev->jc_hold == JC_WAITING || now - dev->jc_since < JC_CHOICE_US || (other && !other->connected);
}

static void joycon_lights(BtDevice *dev) {
    if (dev->sw_step <= SW_STEP_LIGHTS) return;
    dev->sw_step = SW_STEP_LIGHTS;
    dev->sw_tries = 0;
    dev->sw_sent_us = 0;
}

static void joycon_choose(BtDevice *dev, uint64_t now) {
    if (!joycon_may_choose(dev, now)) return;
    if ((dev->jc_buttons & 0x30) == 0x30 && dev->jc_hold != JC_SIDEWAYS) { // SL + SR
        BtDevice *other = joycon_partner(dev);
        joycon_split(dev);
        if (other && !other->connected) bt_dev_release(other);
        dev->jc_hold = JC_SIDEWAYS;
        dev->motion_new = true;
        // The left one may still have the virtual pad of both: it goes on with it
        if (dev->vpad_slot < 0 && bt_dev_open(dev) == BT_OPEN_FAILED) {
            dev->jc_hold = JC_WAITING;
            return;
        }
        joycon_lights(dev);
        daemon_log(LOG_LEVEL_INFO, "%s BT (0x%llX): SL + SR, alone and sideways", bt_name(dev), (unsigned long long)dev->address);
        return;
    }
    if (!(dev->jc_buttons & 0x40) || dev->jc_hold == JC_JOINED) return; // L or R
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *other = &s_devices[i];
        if (!other->address || other == dev || !joycon_may_choose(other, now) || other->jc_hold == JC_JOINED ||
            other->link_pid == dev->link_pid || !(other->jc_buttons & 0x40)) continue;
        BtDevice *left = dev->link_pid == SWITCH_JOYCON_L_PID ? dev : other, *right = left == dev ? other : dev;
        if (right->vpad_slot >= 0) vpad_slot_close(right->vpad_slot);
        right->vpad_slot = -1;
        uint8_t before = left->jc_hold;
        left->jc_hold = right->jc_hold = JC_JOINED;
        left->jc_partner = right->address;
        right->jc_partner = left->address;
        left->motion_new = true;
        if (left->vpad_slot < 0 && bt_dev_open(left) == BT_OPEN_FAILED) {
            left->jc_hold = before;
            right->jc_hold = JC_WAITING;
            left->jc_partner = right->jc_partner = 0;
            return;
        }
        joycon_lights(left);
        joycon_lights(right);
        daemon_log(LOG_LEVEL_INFO, "Joy-Con BT: L + R, 0x%llX and 0x%llX are one controller", (unsigned long long)left->address,
                   (unsigned long long)right->address);
        return;
    }
}

// The short report shows a Joy-Con as it is held sideways: turn it back
static void joycon_read_simple(BtDevice *dev, const SwitchSimpleReport *in) {
    static const uint8_t right_buttons[4] = { 0x08, 0x02, 0x04, 0x01 }; // bottom, right, left, top = A, X, B, Y
    static const uint8_t left_buttons[4] = { 0x08, 0x01, 0x02, 0x04 };  // Left, Down, Up, Right
    static const int8_t dir[8][2] = { { 0, 2 }, { 1, 1 }, { 2, 0 }, { 1, -1 }, { 0, -2 }, { -1, -1 }, { -2, 0 }, { -1, 1 } };
    bool right = dev->link_pid == SWITCH_JOYCON_R_PID;
    dev->jc_buttons = dev->jc_shared = 0;
    for (int i = 0; i < 4; ++i) {
        if (in->buttons0 & (1U << i)) dev->jc_buttons |= right ? right_buttons[i] : left_buttons[i];
    }
    if (in->buttons0 & 0x10) dev->jc_buttons |= 0x20; // SL
    if (in->buttons0 & 0x20) dev->jc_buttons |= 0x10; // SR
    if (in->buttons1 & 0x40) dev->jc_buttons |= 0x40;
    if (in->buttons1 & 0x80) dev->jc_buttons |= 0x80;
    if (in->buttons1 & 0x03) dev->jc_shared |= right ? 0x02 : 0x01;
    if (in->buttons1 & 0x0C) dev->jc_shared |= right ? 0x04 : 0x08;
    if (in->buttons1 & 0x30) dev->jc_shared |= right ? 0x10 : 0x20;
    dev->jc_x = dev->jc_y = 0;
    if (in->hat < 8) {
        const int8_t *d = dir[(in->hat + (right ? 6 : 2)) & 7];
        int unit = d[0] && d[1] ? JC_STICK_DIAGONAL : JC_STICK_EDGE / 2;
        dev->jc_x = (int16_t)(d[0] * unit);
        dev->jc_y = (int16_t)(d[1] * unit);
    }
}

static void joycon_read_full(BtDevice *dev, const uint8_t *report, size_t length) {
    bool right = dev->link_pid == SWITCH_JOYCON_R_PID;
    const uint8_t *stick = report + (right ? 9 : 6);
    if (length < 12) return;
    dev->jc_buttons = report[right ? 3 : 5];
    dev->jc_shared = report[4];
    int x = (stick[0] | ((stick[1] & 0x0F) << 8)) - 2048, y = ((stick[1] >> 4) | (stick[2] << 4)) - 2048;
    // The middle of a Joy-Con is often a little beside the nominal one
    if (dev->jc_hold != JC_WAITING && dev->last_input_time - dev->jc_since > JC_MID_US) dev->jc_still = JC_MID_REPORTS; // somebody plays
    if (dev->jc_still < JC_MID_REPORTS) {
        int dx = x - dev->jc_x, dy = y - dev->jc_y;
        bool still = dx > -30 && dx < 30 && dy > -30 && dy < 30 && x > -JC_MID_LIMIT && x < JC_MID_LIMIT && y > -JC_MID_LIMIT && y < JC_MID_LIMIT;
        dev->jc_still = still ? dev->jc_still + 1 : 0;
        dev->jc_x = (int16_t)x;
        dev->jc_y = (int16_t)y;
        if (dev->jc_still < JC_MID_REPORTS) return;
        dev->jc_mid_x = (int16_t)x;
        dev->jc_mid_y = (int16_t)y;
    }
    dev->jc_x = (int16_t)(x - dev->jc_mid_x);
    dev->jc_y = (int16_t)(y - dev->jc_mid_y);
}

static void joycon_put_stick(uint8_t out[3], int x, int y) {
    x = x < -2048 ? 0 : x > 2047 ? 4095 : x + 2048;
    y = y < -2048 ? 0 : y > 2047 ? 4095 : y + 2048;
    out[0] = (uint8_t)x;
    out[1] = (uint8_t)((x >> 8) | ((y & 0x0F) << 4));
    out[2] = (uint8_t)(y >> 4);
}

// The sensors in the frame of the Switch Pro. The ones of the right Joy-Con are mounted upside down
static void joycon_put_motion(const BtDevice *dev, uint8_t out[36], bool sideways) {
    bool right = dev->link_pid == SWITCH_JOYCON_R_PID;
    for (int at = 0; at < 36; at += 6) {
        int v[3];
        for (int i = 0; i < 3; ++i) v[i] = read_signed_le16(dev->jc_imu + at + 2 * i);
        if (right) {
            v[1] = -v[1];
            v[2] = -v[2];
        }
        if (sideways) { // turned by 90 degrees: the left one to the left, the right one to the right
            int x = v[0];
            v[0] = right ? v[1] : -v[1];
            v[1] = right ? -x : x;
        }
        for (int i = 0; i < 3; ++i) {
            int value = v[i] > 32767 ? 32767 : v[i];
            out[at + 2 * i] = (uint8_t)value;
            out[at + 2 * i + 1] = (uint8_t)((unsigned)value >> 8);
        }
    }
}

static void joycon_send_alone(BtDevice *dev, bool motion) {
    bool right = dev->link_pid == SWITCH_JOYCON_R_PID;
    // Bottom, right, left, top button when it is held sideways, as bits of the full report
    static const uint8_t face[2][4] = { { 0x08, 0x01, 0x02, 0x04 }, { 0x08, 0x02, 0x04, 0x01 } }, place[4] = { 0x04, 0x08, 0x01, 0x02 };
    SwitchFullReport full;
    memset(&full, 0, sizeof(full));
    full.report_id = motion ? 0x30 : 0x21;
    for (int i = 0; i < 4; ++i) {
        if (dev->jc_buttons & face[right][i]) full.btn_right |= place[i];
    }
    if (dev->jc_buttons & 0x20) full.btn_left |= 0x40;  // SL: L1
    if (dev->jc_buttons & 0x10) full.btn_right |= 0x40; // SR: R1
    if (dev->jc_buttons & 0x40) full.btn_left |= 0x80;  // L or R: L2
    if (dev->jc_buttons & 0x80) full.btn_right |= 0x80; // ZL or ZR: R2
    if (dev->jc_shared & 0x03) full.btn_shared |= 0x02; // Minus or Plus: Options
    if (dev->jc_shared & 0x0C) full.btn_shared |= 0x08; // stick: L3
    if (dev->jc_shared & 0x30) full.btn_shared |= 0x10; // Capture or Home: PS
    joycon_put_stick(full.left_stick, right ? dev->jc_y : -dev->jc_y, right ? -dev->jc_x : dev->jc_x);
    joycon_put_stick(full.right_stick, 0, 0);
    if (motion) joycon_put_motion(dev, full.imu_data, true);

    OrbisPadData ds4;
    memset(&ds4, 0, sizeof(ds4));
    switch_convert(dev, &full, &ds4, false); // the place counts, the letters are turned
    bt_send_other(dev, &ds4, SWITCH_PRO_VID, SWITCH_JOYCON_L_PID, dev->last_input_time);
}

static void joycon_send_pair(BtDevice *left, BtDevice *right, const BtDevice *from, bool motion) {
    if (!left->connected || !right->connected || left->vpad_slot < 0) return;
    uint64_t now = from->last_input_time;
    const BtDevice *l = bt_is_quiet(left, now) ? NULL : left, *r = bt_is_quiet(right, now) ? NULL : right;
    const BtDevice *sensors = right->sw_full ? right : left; // as on the Switch: the right hand aims
    SwitchFullReport full;
    memset(&full, 0, sizeof(full));
    motion = motion && from == sensors;
    full.report_id = motion ? 0x30 : 0x21;
    if (l) full.btn_left = l->jc_buttons & 0xCF; // without SL and SR
    if (r) full.btn_right = r->jc_buttons & 0xCF;
    full.btn_shared = (uint8_t)((l ? l->jc_shared & 0x29 : 0) | (r ? r->jc_shared & 0x16 : 0));
    joycon_put_stick(full.left_stick, l ? l->jc_x : 0, l ? l->jc_y : 0);
    joycon_put_stick(full.right_stick, r ? r->jc_x : 0, r ? r->jc_y : 0);
    if (motion) joycon_put_motion(sensors, full.imu_data, false);

    OrbisPadData ds4;
    memset(&ds4, 0, sizeof(ds4));
    switch_convert(left, &full, &ds4, g_daemon_config.switch_positional == 0);
    bt_send_other(left, &ds4, SWITCH_PRO_VID, SWITCH_JOYCON_GRIP_PID, now);
}

static void decode_joycon_bt_report(BtDevice *dev, const uint8_t *report, size_t length) {
    BtDevice *partner = joycon_partner(dev);
    if (!dev->connected) {
        dev->jc_since = daemon_sys_time_us();
        dev->jc_still = 0;
        dev->jc_mid_x = dev->jc_mid_y = 0;
        usb_driver_load_remap_for_bt();
        if (dev->vpad_slot >= 0) {
            bt_dev_open(dev); // the virtual pad was held for it
        } else {
            dev->connected = true;
            dev->away_since = 0;
            daemon_log(LOG_LEVEL_INFO, "controller_connected: %s BT 0x%llX, %s", bt_name(dev), (unsigned long long)dev->address,
                       partner ? "the other half has the virtual pad" : "waiting for L + R or SL + SR");
            if (!partner) daemon_notify("OneFamily: %s: press L + R, or SL + SR", bt_name(dev));
        }
    }
    dev->last_input_time = daemon_sys_time_us();
    if (report[0] == 0x21) switch_answer(dev, report, length);

    bool motion = report[0] == 0x30 && length >= sizeof(SwitchFullReport);
    if (report[0] == 0x3F) {
        dev->sw_full = false;
        joycon_read_simple(dev, (const SwitchSimpleReport *)report);
    } else {
        joycon_read_full(dev, report, length);
        switch_battery(dev, report[2]);
        if (motion) memcpy(dev->jc_imu, report + 13, sizeof(dev->jc_imu));
        if (report[0] == 0x30) {
            dev->sw_full = true;
            if (dev->sw_start_us) dev->sw_start_us = dev->last_input_time;
        }
    }

    joycon_choose(dev, dev->last_input_time);
    partner = joycon_partner(dev);
    if (dev->jc_hold == JC_SIDEWAYS) joycon_send_alone(dev, motion);
    else if (partner) joycon_send_pair(dev->vpad_slot >= 0 ? dev : partner, dev->vpad_slot >= 0 ? partner : dev, dev, motion);
}

// Called again by vpad.c while the motors run, and four times to stop them
static void bt_rumble_result(BtDevice *dev, long rc) {
    if (rc == 0) dev->output_errors = 0;
    else if ((uint32_t)rc != BT_BUSY && ++dev->output_errors >= 3) {
        dev->output_unsupported = true;
        daemon_log(LOG_LEVEL_WARN, "%s BT (0x%llX): vibration off after error 0x%lX", bt_name(dev), (unsigned long long)dev->address, rc);
    }
}

// The link was busy when the vibration had to end. vpad.c gives up after 150 ms, and then nothing else would end it
static void bt_rumble_stop_again(BtDevice *dev, uint8_t large, uint8_t small, long rc) {
    if ((uint32_t)rc == BT_BUSY && !large && !small) dev->stop_again_us = daemon_sys_time_us() + 50000ULL;
}

static void switch_send_rumble(BtDevice *dev, uint8_t large, uint8_t small) {
    dev->stop_again_us = 0;
    if (!dev->connected || s_bt_fd < 0 || !switch_can_vibrate(dev)) return;
    uint8_t out[10] = { 0x10, dev->sw_counter };
    bool one = is_joycon(dev) && dev->jc_hold != JC_JOINED; // one Joy-Con has one motor for both
    encode_switch_rumble(out + 2, large, one ? small : large); // strong motor on the left, light motor on the right, as by USB
    encode_switch_rumble(out + 6, one ? large : small, small);
    long rc = switch_send(dev, out, sizeof(out));
    bt_rumble_result(dev, rc);
    bt_rumble_stop_again(dev, large, small, rc);
}

// -------------------------------------------------------------
// Xbox One S Controller, firmware 3 and 4 (classic Bluetooth)
// -------------------------------------------------------------
// Newer firmware and the Xbox Series controllers use Bluetooth Low Energy, which is another part of the kernel. The layout
// of the reports is described in the documentation of xpadneo:
//     1..8   sticks, 16 bits each, 0 = left or up
//     9..12  triggers, 10 bits
//     13     directions, 1 = up, then clockwise
//     14..15 buttons. The first firmware (045E:02E0, 16 bytes) counts them without gaps. The later one (045E:02FD, 17 bytes)
//            leaves gaps, and has View in byte 16
// Report 2 is the Xbox button, report 4 the battery.
#define XBOX_RUMBLE_AGAIN_US 1000000ULL // the controller stops by itself after 2.5 s

static uint32_t guide_button(void) {
    if (g_daemon_config.guide_action == CONFIG_GUIDE_TOUCHPAD) return DS4_BUTTON_TOUCHPAD;
    return g_daemon_config.guide_action == CONFIG_GUIDE_SHARE ? DS4_BUTTON_SHARE : DS4_BUTTON_PS;
}

static void xbox_read_input(BtDevice *dev, const uint8_t *report, size_t length) {
    // XboxOneReport: A, B, X, Y, View, Menu, then LB, RB, left stick, right stick
    static const struct { uint16_t old, later; uint8_t low, high; } map[] = {
        { 0x001, 0x0001, XBOXONE_A, 0 }, { 0x002, 0x0002, XBOXONE_B, 0 }, { 0x004, 0x0008, XBOXONE_X, 0 }, { 0x008, 0x0010, XBOXONE_Y, 0 },
        { 0x010, 0x0040, 0, XBOXONE_LB }, { 0x020, 0x0080, 0, XBOXONE_RB }, { 0x040, 0x0400, XBOXONE_VIEW, 0 }, { 0x080, 0x0800, XBOXONE_MENU, 0 },
        { 0x100, 0x2000, 0, XBOXONE_LEFT_STICK }, { 0x200, 0x4000, 0, XBOXONE_RIGHT_STICK },
    };
    static const uint8_t hat[9] = { 0, 1, 1 | 8, 8, 8 | 2, 2, 2 | 4, 4, 4 | 1 }; // up 1, down 2, left 4, right 8
    const bool le = is_low_energy(dev);
    bool old = !le && (length == 16 || (length > 17 && dev->link_pid == XBOXONE_PID_S_BT)); // longer: filled up with zeros by the kernel
    uint16_t buttons = (uint16_t)(report[14] | (report[15] << 8)), stick[4];
    for (int i = 0; i < 4; ++i) stick[i] = (uint16_t)(report[1 + 2 * i] | (report[2 + 2 * i] << 8));
    XboxOneReport *xb = &dev->xb;
    memset(xb, 0, sizeof(*xb));
    xb->left_stick_x = (int16_t)(stick[0] - 32768);
    xb->left_stick_y = (int16_t)(32767 - stick[1]);
    xb->right_stick_x = (int16_t)(stick[2] - 32768);
    xb->right_stick_y = (int16_t)(32767 - stick[3]);
    xb->left_trigger = (uint16_t)((report[9] | (report[10] << 8)) & 0x3FF);
    xb->right_trigger = (uint16_t)((report[11] | (report[12] << 8)) & 0x3FF);
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (!(buttons & (old ? map[i].old : map[i].later))) continue;
        xb->buttons_low |= map[i].low;
        xb->buttons_high |= map[i].high;
    }
    const bool last = length > 16 && (report[16] & 1); // View, or Share on the Xbox Series, which has View at its new place
    if (le) dev->xb_guide = (buttons & 0x1000) != 0;
    dev->xb_share = last && xbox_has_share(dev);
    if (!old && last && !dev->xb_share) xb->buttons_low |= XBOXONE_VIEW;
    if ((report[13] & 0x0F) <= 8) xb->buttons_high |= hat[report[13] & 0x0F];
}

static void decode_xbox_bt_report(BtDevice *dev, const uint8_t *report, size_t length) {
    if (!dev->connected) {
        if (bt_dev_open(dev) == BT_OPEN_FAILED) return;
        usb_driver_load_remap_for_bt();
        memset(&dev->xb, 0, sizeof(dev->xb)); // nothing is pressed until the first input report
        dev->xb_guide = dev->xb_share = false;
        dev->xb_large = dev->xb_small = 0;
    }
    dev->last_input_time = daemon_sys_time_us();
    if (report[0] == 0x04) { // bits 0-1 level, bits 2-3 power: 0 = cable, bit 4 charging
        static const uint8_t level[4] = { 5, 30, 65, 100 };
        dev->battery_pct = level[report[1] & 3];
        dev->battery_status = (report[1] >> 4) & 1;
        dev->last_logged_battery_pct = (report[1] & 0x0C) ? dev->battery_pct : -1;
        return;
    }
    if (report[0] == 0x02) dev->xb_guide = report[1] & 1;
    else xbox_read_input(dev, report, length);

    TranslatorConfig cfg;
    translator_init(&cfg);
    cfg.stick_deadzone = g_daemon_config.stick_deadzone;
    cfg.trigger_threshold = g_daemon_config.trigger_threshold;
    cfg.swap_ab = cfg.swap_xy = 0;
    cfg.invert_left_y = cfg.invert_right_y = 1;
    OrbisPadData ds4;
    memset(&ds4, 0, sizeof(ds4));
    translator_convert_xboxone(&dev->xb, &ds4, &cfg);
    if (dev->xb_guide) ds4.buttons |= guide_button();
    if (dev->xb_share) ds4.buttons |= DS4_EXTRA_XBOX_SHARE;
    bt_send_other(dev, &ds4, XBOX_VID, xbox_file_pid(dev), dev->last_input_time);
}

static void xbox_send_rumble(BtDevice *dev, uint8_t large, uint8_t small) {
    dev->stop_again_us = 0;
    if (!dev->connected || s_bt_fd < 0 || !xbox_can_vibrate(dev)) return;
    uint64_t now = daemon_sys_time_us();
    if (large == dev->xb_large && small == dev->xb_small && ((!large && !small) || now - dev->xb_rumble_us < XBOX_RUMBLE_AGAIN_US)) return;
    // Motors that are meant (1 = right, 2 = left), both triggers, strong and weak motor in percent, time in 10 ms, pause, repeats
    uint8_t out[9] = { 0x03, 0x03, 0, 0, (uint8_t)(large * 100 / 255), (uint8_t)(small * 100 / 255), 0xFF, 0, 0 };
    if (large && !out[4]) out[4] = 1;
    if (small && !out[5]) out[5] = 1;
    if (!older_try(&s_older_output)) return;
    long rc = bt_send_report(dev, out, sizeof(out));
    if (rc == 0) {
        dev->xb_large = large;
        dev->xb_small = small;
        dev->xb_rumble_us = now;
    }
    bt_rumble_result(dev, rc);
    bt_rumble_stop_again(dev, large, small, rc);
}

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
            extended_works();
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

    if (dev->parked_us) {
        uint64_t now = daemon_sys_time_us();
        dev->last_input_time = now;
        if (!(data[9] & 0x01) || now - dev->parked_us < 1000000ULL) return;
        dev->parked_us = 0;
    }
    if (!dev->connected) {
        int opened = bt_dev_open(dev);
        if (opened == BT_OPEN_FAILED) return;
        usb_driver_load_remap_for_bt();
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

    // Mute, and the back and Fn buttons of the Edge. Only in Extended mode: the simple report does not have them.
    ds4.buttons |= dualsense_extra_buttons(data[9], dev->pid);

    app_link_input(dev->vpad_slot, ds4.buttons & ~DS4_DPAD_MASK);

    // Apply per-controller custom button remap rules (054C_0CE6.ini / 054C_0DF2.ini)
    usb_driver_apply_bt_remap(&ds4, SONY_VID, dev->pid);

    struct SynthTouch touch = bt_shortcuts(dev, &ds4, dev->last_input_time);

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

    bt_send_pad(dev, &ds4, &touch);
}

// A report from the driver: its size, 0xA1, then the HID report
static void bt_handle_report(BtDevice *dev, const uint8_t *report, long result) {
    if (result == 43 && report[0] == 41 && report[2] == 5) {
        int rc = dualsense_calibration_bluetooth(report + 2, 41, &dev->calibration);
        if (rc == 0) {
            dev->calibration_valid = true;
            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): factory calibration loaded", (unsigned long long)dev->address);
        } else {
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): calibration decode failed (rc=%d)", (unsigned long long)dev->address, rc);
        }
        return;
    }
    bool sized = result >= 2 && result <= 80 && report[0] + 2 == result;
    const uint8_t *hid = report + 2;
    size_t length = sized ? (size_t)(result - 2) : 0;
    uint8_t kind = length ? bt_report_kind(dev, hid, length) : dev->kind;
    if (length && kind != KIND_IGNORED && (kind == KIND_NINTENDO ? switch_format(hid, length) : kind == KIND_XBOX ? xbox_format(hid, length) :
                   report[1] == 0x1F || hid[0] == 0x01 || hid[0] == 0x31)) {
        dev->kind = kind;
        dev->reports_seen++;
        if (dev->reports_seen <= 5) {
            daemon_log(LOG_LEVEL_INFO, "%s BT (0x%llX): input packet #%u (res=%ld, id=0x%02X, len=%zu)",
                       bt_name(dev), (unsigned long long)dev->address, dev->reports_seen, result, hid[0], length);
        }
        if (kind == KIND_DUALSENSE && s_more_guard_us && s_more_guard_address == dev->address) more_guard_end();
        if (kind == KIND_XBOX) decode_xbox_bt_report(dev, hid, length);
        else if (is_joycon(dev)) decode_joycon_bt_report(dev, hid, length);
        else if (kind == KIND_NINTENDO) decode_switch_bt_report(dev, hid, length);
        else decode_dualsense_bt_report(dev, hid, length);
        return;
    }
    static uint32_t s_drop_count = 0;
    if (s_drop_count < 5 || (s_drop_count % 500 == 0)) {
        daemon_log(LOG_LEVEL_INFO, "%s BT (0x%llX): packet skipped (res=%ld, rep[0]=%u, rep[1]=0x%02X, rep[2]=0x%02X)",
                   bt_name(dev), (unsigned long long)dev->address, result, (unsigned)report[0], report[1], report[2]);
    }
    s_drop_count++;
}

static bool bt_is_quiet(const BtDevice *dev, uint64_t now_us) {
    // These send only when something changes: they are quiet while a button or a stick is held
    uint64_t limit = dev->kind != KIND_DUALSENSE && !dev->sw_full ? SW_HOLD_US : 500000ULL;
    return now_us - dev->last_input_time > limit && now_us > dev->last_input_time;
}

static void bt_check_timeouts(void) {
    uint64_t now = daemon_sys_time_us();

    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (!dev->address) continue;

        // If already away, check if grace window expired
        if (dev->away_since != 0) {
            if (is_joycon(dev) && dev->jc_hold == JC_WAITING) { // nothing to keep for it
                bt_dev_release(dev);
                continue;
            }
            if (now - dev->away_since <= BT_PAD_GRACE_US) continue;

            int player = dev->vpad_slot >= 0 ? vpad_get_assigned_slot_num(dev->vpad_slot) : 0;
            const char *name = bt_name(dev);
            const BtDevice *partner = joycon_partner(dev);
            if (partner && partner->vpad_slot >= 0) player = vpad_get_assigned_slot_num(partner->vpad_slot);
            daemon_log(LOG_LEVEL_INFO,
                       "controller_disconnected: %s BT 0x%llX grace window expired, releasing Slot %d (Player %d)",
                       name, (unsigned long long)dev->address, dev->vpad_slot, player);
            bt_dev_release(dev);
            daemon_notify("OneFamily: %s (Player %d) Disconnected", name, player);
            continue;
        }

        if (now - dev->last_input_time <= BT_INPUT_TIMEOUT_US) continue;
        if (dev->kind != KIND_DUALSENSE && dev->connected && !dev->sw_full) continue; // nobody touches it: the kernel reports when it is gone

        if (!dev->connected) {
            daemon_log(LOG_LEVEL_INFO, "DualSense BT: dropping silent device 0x%llX (entry %d)",
                       (unsigned long long)dev->address, i);
            bt_dev_release(dev);
            continue;
        }

        // Just went quiet: mark away, hold pad/account, send neutral sample
        int player = dev->vpad_slot >= 0 ? vpad_get_assigned_slot_num(dev->vpad_slot) : 0;
        daemon_log(LOG_LEVEL_INFO,
                   "controller_away: %s BT 0x%llX quiet %llu ms, holding Slot %d (Player %d, last_ev=0x%02X, last_rc=%ld, ext=%d)",
                   bt_name(dev), (unsigned long long)dev->address,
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
    bt_driver_shutdown();
    s_refresh.again = pairing_test;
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
    search_guard_poll(now_us);
    older_poll(now_us);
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

    extended_poll(now_us);
    bt_check_timeouts();
    link_capacity_poll(now_us);
    speaker_test_poll(now_us);
    dualsense_audio_poll(now_us);
    disconnect_test_poll(now_us);
    pairing_test_poll(now_us);
    reconnect_fix_poll(now_us); // after the pairing fix, which knows the place of its jump
    more_poll(now_us);
    for (int i = 0; i < BT_MAX_DEVICES; ++i) bt_check_silence(&s_devices[i], now_us);

    // Feature Report 0x05 request for factory IMU calibration and 0x01 -> 0x31 extended mode switch
    // Only after the kernel took a 78-byte report: the calibration switches the controller to them too
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (g_daemon_config.dualsense_bt_mode >= 1 && dev->connected && dev->address &&
            dev->extended_ready && !dev->calibration_requested &&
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
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (g_daemon_config.dualsense_bt_mode >= 1 && dev->connected && dev->address && dev->extended_ready && !dev->output_unsupported) {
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
            const BtDevice *half = joycon_partner(dev); // one half alone does not play
            if (!dev->connected || (half && !half->connected) || reconnect_fix_pause(dev, now_us) || (bt_is_quiet(dev, now_us) && (!half || bt_is_quiet(half, now_us)))) {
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
            // The stick rests at its end, and some controllers send nothing then: the finger moves on
            if (!dev->last_pad_data.touch.fingers) dev->swipe = SWIPE_NONE;
            if (dev->swipe) swipe_finger(dev->swipe, now_us, &dev->last_pad_data.touch.touch[0].x, &dev->last_pad_data.touch.touch[0].y);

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
                if (ev_type == 0x18) {
                    bt_link_event(address, buffer + pos);
                    more_guard_connect(address);
                    edge_guard_connect(address);
                }
                if (ev_type == 0x18 || ev_type == 0x19) {
                    daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): kernel %s event (ev_type=0x%02X)",
                               (unsigned long long)address, ev_type == 0x19 ? "disconnect" : "connect", ev_type);
                    BtDevice *existing = bt_dev_find(address);
                    if (existing) {
                        existing->calibration_requested = false;
                        existing->extended_mode = false;
                        existing->initialized_output = false;
                        existing->extended_ready = false;
                        existing->extended_refused = false;
                        existing->extended_tries = 0;
                        existing->output_errors = 0;
                        existing->output_unsupported = false;
                        existing->last_raw_len = 0;
                        existing->last_ev_type = ev_type;
                        if (ev_type == 0x18) {
                            existing->parked_us = 0;
                            bt_link_diag_reset(existing);
                            bt_link_identify(existing);
                        }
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

                    if (bt_address_ignored(address)) continue;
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

                    bt_handle_report(dev, report, result);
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
                bt_handle_report(dev, report, result);
            }
        }
    }
}

// -------------------------------------------------------------
// Controllers of other brands next to the DualSense (Issue #154)
// -------------------------------------------------------------
// After Thrustmaster 044F:1000, which OneFamily gives to the DualSense, the same five checks accept a second vendor,
// Guillemot 06F8, with two products in a row:
//     cmp vid, 0x06F8 / jne refuse / add pid, 0x1FAF / cmp pid(16 bits), 2 / jb accept
// Confirmed on a console with FW 9.00 by @MaCHeaMaRoBi. OneFamily writes another vendor, its first product and how many
// follow it, so one brand is accepted and the DualSense stays where it is. For all the brands at the same time see
// both_edit(). Only the products that are registered with the driver can connect. The place is looked for beside each place of the DualSense, never guessed. Below 9.00
// nobody has seen it: if it is not the same code, nothing is changed.
#define SECOND_PLACES    5
#define SECOND_NEAR      0x30
#define BRAND_COUNT      4

// Low Energy has a sixth check, before the keys of a new controller are saved: the same code, but with the original
// Thrustmaster instead of the DualSense. From the analysis of FW 9.00. Without it the kernel ends the connection.
#define SAVE_PLACE       SECOND_PLACES
#define ALL_PLACES       (SECOND_PLACES + 1)

typedef struct {
    const char *name;
    uint32_t vendor, first;     // first product
    uint8_t count;
    uint16_t products[8];       // registered in this order, one entry for each controller
    const char *pending, *retry, *blocked, *proven; // files of the crash guard
} Brand;

static const Brand s_brands[BRAND_COUNT + 1] = {
    { .name = "original", .vendor = 0x06F8, .first = 0xE051, .count = 2 },
    // 2006 and 2007 = Joy-Con, 2009 = Switch Pro
    { .name = "Nintendo", .vendor = SWITCH_PRO_VID, .first = SWITCH_JOYCON_L_PID, .count = 4,
      .products = { SWITCH_PRO_PID, SWITCH_JOYCON_L_PID, SWITCH_JOYCON_R_PID, SWITCH_PRO_PID, SWITCH_JOYCON_L_PID, SWITCH_JOYCON_R_PID, SWITCH_PRO_PID, SWITCH_PRO_PID },
      .pending = "/data/onefamily/bt_nintendo.pending", .retry = "/data/onefamily/bt_nintendo.retry", .blocked = "/data/onefamily/bt_nintendo.blocked", .proven = "/data/onefamily/bt_nintendo.ok" },
    // From the first Bluetooth firmware (02E0) to the later one (02FD)
    { .name = "Xbox One", .vendor = XBOX_VID, .first = XBOXONE_PID_S_BT, .count = XBOXONE_PID_S_BT_NEW - XBOXONE_PID_S_BT + 1,
      .products = { XBOXONE_PID_S_BT_NEW, XBOXONE_PID_S_BT, XBOXONE_PID_S_BT_NEW, XBOXONE_PID_S_BT, XBOXONE_PID_S_BT_NEW, XBOXONE_PID_S_BT, XBOXONE_PID_S_BT_NEW, XBOXONE_PID_S_BT },
      .pending = "/data/onefamily/bt_xbox.pending", .retry = "/data/onefamily/bt_xbox.retry", .blocked = "/data/onefamily/bt_xbox.blocked", .proven = "/data/onefamily/bt_xbox.ok" },
    // From the Xbox Series (0B13) to the Elite 2 (0B22), with the Xbox One S (0B20) between them
    { .name = "Xbox Series", .vendor = XBOX_VID, .first = XBOXONE_PID_SERIES_BT, .count = XBOXONE_PID_ELITE2_LE - XBOXONE_PID_SERIES_BT + 1,
      .products = { XBOXONE_PID_SERIES_BT, XBOXONE_PID_2021, XBOXONE_PID_ELITE2_LE, XBOXONE_PID_SERIES_BT, XBOXONE_PID_SERIES_BT, XBOXONE_PID_2021, XBOXONE_PID_ELITE2_LE, XBOXONE_PID_SERIES_BT },
      .pending = "/data/onefamily/bt_xbox_le.pending", .retry = "/data/onefamily/bt_xbox_le.retry", .blocked = "/data/onefamily/bt_xbox_le.blocked", .proven = "/data/onefamily/bt_xbox_le.ok" },
    // BRAND_BOTH: the products are the ones of the others
    { .name = "Nintendo and Xbox", .pending = "/data/onefamily/bt_both.pending", .retry = "/data/onefamily/bt_both.retry", .blocked = "/data/onefamily/bt_both.blocked", .proven = "/data/onefamily/bt_both.ok" },
};
static int s_more_registered[BRAND_COUNT]; // products of each brand that the driver knows

static int brand_of_setting(void) {
    int value = g_daemon_config.more_bluetooth;
    return value == 5 ? BRAND_BOTH : value == 4 ? BRAND_XBOX_LE : value == 3 ? BRAND_XBOX : value == 1 || value == 2 ? BRAND_NINTENDO : 0;
}

struct SecondEntry {
    uint32_t vendor, product;           // values in the code. The product is negative, and compared as 16 bits
    uint8_t count;
};

struct SecondRequest {
    uint32_t to;                        // BRAND_* to write, 0 = as it was
    uint32_t lock_off, unlock_off;
    uint32_t start, end;                // the code that may be read
    uint32_t places;                    // SECOND_PLACES, or ALL_PLACES
    uint32_t first[ALL_PLACES];         // vendor of the DualSense
    struct SecondEntry entry[BRAND_COUNT];
    uint32_t vendor[ALL_PLACES];        // Output
    uint32_t product[ALL_PLACES];       // Output
    uint32_t limit[ALL_PLACES];         // Output: how many products
    uint32_t now;                       // Output: BRAND_* that is there
    uint32_t wrong;                     // Output: 1 + place that is not as expected
};

struct SecondArgs {
    void* function;
    struct SecondRequest* request;
};

// The second vendor at this byte: which brand is there now, BRAND_COUNT = none
static uint32_t second_vendor_at(const uint8_t *code, const struct SecondEntry *entry, uint32_t *product, uint32_t *limit) {
    const uint32_t vendor = code_u32(code);
    for (uint32_t k = 0; k < BRAND_COUNT; ++k) {
        if (entry[k].vendor != vendor || !aob_is_cmp_imm(code)) continue;
        for (uint32_t p = 4; p < SECOND_NEAR; ++p) {
            if (code_u32(code + p) != entry[k].product) continue;
            // cmp r16, count right after it. On FW 5.05 (Issue #161) movzx r32, r16 and cmp r32, count: the same
            uint32_t found = 0;
            for (uint32_t c = p + 4; c < p + 0x14; ++c) {
                if (code[c] == 0x66 && code[c + 1] == 0x83 && (code[c + 2] & 0xF8) == 0xF8 && code[c + 3] == entry[k].count) found = c + 3;
                if (code[c] == 0x0F && code[c + 1] == 0xB7 && code[c + 2] >= 0xC0 && code[c + 3] == 0x83 && (code[c + 4] & 0xF8) == 0xF8 &&
                    ((code[c + 2] >> 3) & 7) == (code[c + 4] & 7) && code[c + 5] == entry[k].count) found = c + 5;
            }
            if (!found) continue;
            *product = p;
            *limit = found;
            return k;
        }
    }
    return BRAND_COUNT;
}

// Only reads. All places must be there once, and the first five in the same state. The sixth is only for Low Energy.
static int find_second_vendor(const uint8_t *base, struct SecondRequest *r) {
    uint32_t brand[ALL_PLACES] = { 0 };
    if (r->places != SECOND_PLACES && r->places != ALL_PLACES) return 22;
    for (uint32_t i = 0; i < r->places; ++i) {
        r->wrong = i + 1;
        uint32_t first = r->first[i], found = 0;
        if (first < r->start || r->end < 0x100 || first > r->end - 0x100) return 2;
        for (uint32_t v = first + 4; v < first + SECOND_NEAR; ++v) {
            uint32_t product, limit, k = second_vendor_at(base + v, r->entry, &product, &limit);
            if (k == BRAND_COUNT) continue;
            r->vendor[i] = v;
            r->product[i] = v + product;
            r->limit[i] = v + limit;
            brand[i] = k;
            found++;
        }
        if (found != 1) return 2;
    }
    r->wrong = 0;
    r->now = brand[0];
    for (uint32_t i = 1; i < SECOND_PLACES; ++i) {
        if (brand[i] != brand[0]) return 3;
    }
    if (r->places == ALL_PLACES && brand[SAVE_PLACE] != 0 && brand[SAVE_PLACE] != BRAND_XBOX_LE) return 3;
    return 0;
}

static void write_second_vendor(uint8_t *base, const struct SecondRequest *r) {
    for (uint32_t i = 0; i < r->places; ++i) {
        const struct SecondEntry *to = &r->entry[i == SAVE_PLACE && r->to != BRAND_XBOX_LE ? 0 : r->to];
        *(volatile uint32_t*)(base + r->vendor[i]) = to->vendor;
        *(volatile uint32_t*)(base + r->product[i]) = to->product;
        *(volatile uint8_t*)(base + r->limit[i]) = to->count;
    }
}

static int patch_second_vendor(void* thread, struct SecondArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct SecondRequest *r = args->request;
    if (r->to >= BRAND_COUNT) return 22;
    int (*lock)(void) = r->lock_off ? (void*)(base + r->lock_off) : NULL;
    int (*unlock)(int) = r->unlock_off ? (void*)(base + r->unlock_off) : NULL;
    if (lock) {
        int rc = lock();
        if (rc) return rc;
    }
    int rc = find_second_vendor((const uint8_t*)base, r);
    if (rc == 0) {
        uint64_t flags, cr0;
        __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
        uint64_t writable = cr0 & ~(1UL << 16);
        __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");
        write_second_vendor((uint8_t*)base, r);
        __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    }
    if (unlock) unlock(0);
    return rc;
}

// Where the sixth check is, 0 = not known. It is searched outside the kernel, in all the code of the Bluetooth driver: the
// second vendor must be there exactly six times, and only after this one are both errors of a controller that is refused.
static uint32_t find_save_place(const struct SecondRequest *r) {
    enum { AFTER = 0x100, ERROR_TOO_MANY = 0x802F3401, ERROR_MODEL = 0x802F3403 };
    static uint8_t block[4096];
    uint32_t matches = 0, found = 0, known = 0;
    for (uint32_t at = BT_CODE_START; at < BT_CODE_END; at += sizeof(block) - AFTER - 8) {
        uint32_t size = BT_CODE_END - at < sizeof(block) ? BT_CODE_END - at : (uint32_t)sizeof(block);
        if (!bt_driver_kernel_code(at, block, size)) return 0;
        for (uint32_t i = 8; i + AFTER <= size && i < sizeof(block) - AFTER; ++i) {
            uint32_t product, limit;
            if (second_vendor_at(block + i, r->entry, &product, &limit) == BRAND_COUNT) continue;
            matches++;
            bool five = false, many = false, model = false;
            for (uint32_t n = 0; n < SECOND_PLACES; ++n) five |= at + i > r->first[n] && at + i < r->first[n] + SECOND_NEAR;
            known += five;
            for (uint32_t e = i + limit; e + 4 <= i + AFTER; ++e) {
                many |= code_u32(block + e) == ERROR_TOO_MANY;
                model |= code_u32(block + e) == ERROR_MODEL;
            }
            if (!five && many && model) found = at + i;
        }
    }
    bool sure = matches == ALL_PLACES && known == SECOND_PLACES && found;
    daemon_log(sure ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "More Bluetooth: %u places with the second vendor, %u known, keys of Low Energy at 0x%X%s",
               matches, known, found, sure ? "" : ": not as expected");
    return sure ? found : 0;
}

// Low Energy below 9.00. Nobody has seen these kernels, so this only reads. Xbox Series controllers can be used only if the
// firmware has all the parts of 9.00: the six places that accept a model, the commands of /dev/bt, the table of the
// devices that were found, and the context of the driver. On 5.05 all of them are there (Issue #161).
#define LE_CONTEXT 0x80 // on 9.00 the features of the chip are at +0x18
#define LE_TABLE_SIZE 0x500 // 16 entries of 0x50 bytes

struct ContextDataRequest {
    uint32_t copyout_off, context;
    uint64_t pointer;            // Output
    uint8_t  data[LE_CONTEXT];   // Output
};

struct ContextDataArgs {
    void* function;
    struct ContextDataRequest* request;
};

static int read_context_data(void* thread, struct ContextDataArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct ContextDataRequest* r = args->request;
    if (!r->copyout_off || !r->context || r->context > 0x3000000) return 22;
    int (*kernel_copyout)(const void*, void*, uint64_t) = (void*)(base + r->copyout_off);
    int rc = kernel_copyout((const void*)(base + r->context), &r->pointer, sizeof(r->pointer));
    if (rc) return rc;
    uint64_t pointer = r->pointer;
    if ((pointer >> 47) != 0x1FFFF || (pointer & 7)) return 2; // Bluetooth has not started yet
    return kernel_copyout((const void*)pointer, r->data, sizeof(r->data));
}

// Every chip that can drive a DualShock 4 has these: if not, they are not the features. As in ble_search.c
static bool chip_features(const uint8_t *f) {
    return (f[0] & 0x27) == 0x27 && (f[3] & 0x06) && (f[6] & 0x08);
}

static void check_low_energy(void) {
    enum { AFTER = 0x100, ERROR_TOO_MANY = 0x802F3401, ERROR_MODEL = 0x802F3403 };
    struct SecondEntry entry[BRAND_COUNT];
    for (int i = 0; i < BRAND_COUNT; ++i) entry[i] = (struct SecondEntry){ s_brands[i].vendor, (0x10000U - s_brands[i].first) & 0xFFFFU, s_brands[i].count };
    char text[256];
    int used = 0;
    uint32_t known = 0, five = 0, keys = 0;
    for (uint32_t i = 0; i < s_le.vendors && i < LE_VENDORS; ++i) {
        uint32_t product, limit;
        const uint8_t *code = s_le.vendor[i] >= 4 ? search_read(s_le.vendor[i] - 4, AFTER + 4) : NULL;
        if (!code || second_vendor_at(code + 4, entry, &product, &limit) == BRAND_COUNT) continue;
        known++;
        bool many = false, model = false, beside = false;
        for (uint32_t e = limit; e + 4 <= AFTER; ++e) {
            many |= code_u32(code + 4 + e) == ERROR_TOO_MANY;
            model |= code_u32(code + 4 + e) == ERROR_MODEL;
        }
        for (uint32_t n = 0; n < SECOND_PLACES; ++n) beside |= s_le.vendor[i] > s_search_places[2 * n] && s_le.vendor[i] < s_search_places[2 * n] + SECOND_NEAR;
        five += beside;
        if (!beside && many && model) keys = s_le.vendor[i];
    }
    s_le.keys = known == ALL_PLACES && five == SECOND_PLACES && s_le.vendors <= LE_VENDORS ? keys : 0;
    const uint32_t same = sizeof(s_le_commands) / sizeof(s_le_commands[0]);
    for (uint32_t i = 0; i + same <= s_le.commands && i + same <= LE_COMMANDS && !s_le.same_commands; ++i) {
        s_le.same_commands = memcmp(s_le.command + i, s_le_commands, sizeof(s_le_commands)) == 0 &&
                             s_le.command_at[i + same - 1] - s_le.command_at[i] < LE_COMMANDS_NEAR;
    }
    daemon_log(LOG_LEVEL_INFO, "Low Energy check: second vendor %u times, %u recognised, keys at 0x%X; HCI 1003: %u (0x%X), 200B: %u (0x%X), 200C: %u (0x%X), 200D: %u (0x%X)",
               s_le.vendors, known, keys, s_le.count[0], s_le.first[0], s_le.count[1], s_le.first[1], s_le.count[2], s_le.first[2], s_le.count[3], s_le.first[3]);
    text[0] = 0;
    for (uint32_t i = 0; i < s_le.commands && i < LE_COMMANDS && used < (int)sizeof(text) - 24; ++i) {
        used += snprintf(text + used, sizeof(text) - used, " %08X@%X", s_le.command[i], s_le.command_at[i]);
    }
    daemon_log(LOG_LEVEL_INFO, "Low Energy check: %u commands%s", s_le.commands, text);
    text[0] = 0;
    used = 0;
    for (uint32_t i = 0; i < s_le.tables && i < LE_TABLES; ++i) {
        used += snprintf(text + used, sizeof(text) - used, " 0x%X+0x%X@%X", s_le.table[i], s_le.table_size[i], s_le.table_at[i]);
    }
    daemon_log(LOG_LEVEL_INFO, "Low Energy check: %u tables%s", s_le.tables, text);

    if (s_search_state != SEARCH_FOUND || s_search_places[0] < CTX_CODE_WINDOW) return;
    static struct ContextDataRequest data; // written from Ring 0: its pages must already be resident
    memset(&data, 0, sizeof(data));
    uint32_t start = s_search_places[0] - CTX_CODE_WINDOW, lookup = 0;
    const uint8_t *code = search_read(start, CTX_CODE_WINDOW);
    unsigned matches = code ? context_code(code, start, s_search_start, s_search_end, &data.context, &lookup) : 0;
    if (matches != 1) {
        daemon_log(LOG_LEVEL_INFO, "Low Energy check: the context was not found (%u)", matches);
        return;
    }
    s_le.context = data.context;
    data.copyout_off = s_kernel_read.copyout_off;
    long rc = daemon_syscall(SYS_KEXEC, (long)read_context_data, (long)&data, 0);
    uint32_t found = 0, at = 0;
    for (uint32_t i = 0; rc == 0 && i + 8 <= LE_CONTEXT; i += 8) { // the rest is not shown: it can hold addresses
        if (!chip_features(data.data + i)) continue;
        if (!found++) at = i;
    }
    const uint8_t *f = data.data + at;
    if (found == 1) {
        daemon_log(LOG_LEVEL_INFO, "Low Energy check: context 0x%X, lookup 0x%X, chip at +0x%X: %02X %02X %02X %02X %02X %02X %02X %02X, Low Energy %s",
                   data.context, lookup, at, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[4] & 0x40 ? "yes" : "no");
    } else {
        daemon_log(LOG_LEVEL_INFO, "Low Energy check: context 0x%X, lookup 0x%X, features of the chip not found (%ld, %u)", data.context, lookup, rc, found);
    }
    daemon_log(LOG_LEVEL_INFO, "Low Energy check: commands %s, second vendor beside %u of 5 places, keys %s, table %s: Xbox Series controllers %s",
               s_le.same_commands ? "as on 9.00" : "not the same", five, s_le.keys ? "found" : "not found", bt_driver_low_energy_table() ? "found" : "not found", bt_driver_low_energy_older() ? "can be tried" : "need a cable");
}

uint32_t bt_driver_low_energy_table(void) {
    return s_le.tables == 1 && s_le.table_size[0] == LE_TABLE_SIZE ? s_le.table[0] : 0;
}

bool bt_driver_low_energy_older(void) {
    return s_current_fw_bcd < 0x0900 && s_search_state == SEARCH_FOUND && s_le.context && s_le.keys && s_le.same_commands && bt_driver_low_energy_table();
}

static uint32_t low_energy_context(void) {
    return bt_driver_low_energy_older() ? s_le.context : 0;
}

uint32_t bt_driver_kernel_copyout(void) {
    return s_kernel_read.copyout_off;
}

static uint32_t s_save_place = 0; // the sixth check, 0 = not known

static bool second_request(struct SecondRequest *req, int brand) {
    memset(req, 0, sizeof(*req));
    if (s_allow_site_count < SECOND_PLACES) return false;
    req->to = (uint32_t)brand;
    for (int i = 0; i < BRAND_COUNT; ++i) {
        req->entry[i] = (struct SecondEntry){ s_brands[i].vendor, (0x10000U - s_brands[i].first) & 0xFFFFU, s_brands[i].count };
    }
    req->lock_off = s_discovered_lock;
    req->unlock_off = s_discovered_unlock;
    // Below 9.00 the places can be anywhere in the code, whose size the search has read
    bool searched = s_current_fw_bcd < 0x0900;
    req->start = searched ? s_search_start : (uint32_t)AOB_SAFE_SCAN_START;
    req->end = searched ? s_search_end : (uint32_t)AOB_SAFE_SCAN_END;
    // The first of six (FW 13.52) is another check, which saves the keys of Low Energy controllers
    for (uint32_t i = 0; i < SECOND_PLACES; ++i) req->first[i] = s_allow_sites[s_allow_site_count - SECOND_PLACES + i];
    if (brand == BRAND_XBOX_LE || brand == BRAND_BOTH) {
        // Both at the same time needs code that was only seen on 9.00
        if (searched && (brand == BRAND_BOTH || !bt_driver_low_energy_older())) return false;
        if (searched) s_save_place = s_le.keys;
        if (!s_save_place) s_save_place = find_save_place(req);
        if (!s_save_place) return false;
    }
    // Known from the first time it was changed: the other brands put it back as it was
    req->places = s_save_place ? ALL_PLACES : SECOND_PLACES;
    req->first[SAVE_PLACE] = s_save_place ? s_save_place - 4 : 0;
    return true;
}

static long more_change_kernel(int brand) {
    static struct SecondRequest req; // written from Ring 0: its pages must already be resident
    if (!second_request(&req, brand)) return 2;
    long rc = daemon_syscall(SYS_KEXEC, (long)patch_second_vendor, (long)&req, 0);
    daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "More Bluetooth: second vendor of the kernel (%s) = %ld "
               "(place %u not as expected, 0 = none), at 0x%X 0x%X 0x%X 0x%X 0x%X 0x%X", s_brands[brand].name, rc, req.wrong,
               req.vendor[0], req.vendor[1], req.vendor[2], req.vendor[3], req.vendor[4], req.vendor[SAVE_PLACE]);
    return rc;
}

// All the brands at the same time. The check of the second vendor and of its two products
//     cmp vid, 0x06F8 / jne refuse / movzx pid / add pid, 0x1FAF / cmp pid(16 bits), 2 / jb accept (or jae refuse)
// has room for two vendors, without their products:
//     cmp vid, Microsoft / je end / cmp vid, Nintendo / nop ... / end: je accept (or jne refuse)
// The DualSense is checked before it, so for the DualSense nothing changes. The sixth check, only for Low Energy, gets
// Xbox as before. From the analysis of FW 9.00: the new code is made from the one that is there, and if anything in one
// of the places is not as above, nothing is changed and one brand at a time can be used.
#define BOTH_BYTES  64 // the longest one of FW 9.00 has 40
#define BOTH_BEFORE 8

struct BothEdit {
    uint32_t offset, size;
    uint8_t before[BOTH_BYTES], after[BOTH_BYTES];
};

struct BothRequest {
    uint32_t lock_off, unlock_off;
    uint32_t wrong;                     // Output: 1 + place that is not as expected
    struct BothEdit edit[ALL_PLACES];
};

struct BothArgs {
    void* function;
    struct BothRequest* request;
};

static struct BothRequest s_both_request; // what was written, to put it back

// Only reads: all six places must still be as they were read
static int find_both(const uint8_t *base, struct BothRequest *r) {
    for (uint32_t i = 0; i < ALL_PLACES; ++i) {
        const struct BothEdit *e = &r->edit[i];
        r->wrong = i + 1;
        if (e->size < 8 || e->size > BOTH_BYTES) return 22;
        for (uint32_t b = 0; b < e->size; ++b) {
            if (((const volatile uint8_t*)base)[e->offset + b] != e->before[b]) return 3;
        }
    }
    r->wrong = 0;
    return 0;
}

static void write_both(uint8_t *base, const struct BothRequest *r) {
    for (uint32_t i = 0; i < ALL_PLACES; ++i) {
        const struct BothEdit *e = &r->edit[i];
        volatile uint8_t *code = base + e->offset;
        // Another core that arrives here waits on a jump to itself: it never runs half of the old code and half of the new one
        *(volatile uint16_t*)code = 0xFEEB;
        __asm__ volatile("mfence" ::: "memory");
        for (int n = 0; n < 200; ++n) __asm__ volatile("pause");
        for (uint32_t b = 2; b < e->size; ++b) code[b] = e->after[b];
        __asm__ volatile("mfence" ::: "memory");
        *(volatile uint16_t*)code = (uint16_t)(e->after[0] | (e->after[1] << 8));
    }
}

static int patch_both(void* thread, struct BothArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct BothRequest *r = args->request;
    int (*lock)(void) = r->lock_off ? (void*)(base + r->lock_off) : NULL;
    int (*unlock)(int) = r->unlock_off ? (void*)(base + r->unlock_off) : NULL;
    if (lock) {
        int rc = lock();
        if (rc) return rc;
    }
    int rc = find_both((const uint8_t*)base, r);
    if (rc == 0) {
        uint64_t flags, cr0;
        __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
        uint64_t writable = cr0 & ~(1UL << 16);
        __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");
        write_both((uint8_t*)base, r);
        __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    }
    if (unlock) unlock(0);
    return rc;
}

// Length of a modrm byte with what follows it, 0 = not one that is expected here. Only [register + number] and registers
static uint32_t modrm_length(const uint8_t *m) {
    uint32_t mod = m[0] >> 6, sib = (m[0] & 7) == 4 && mod != 3;
    return mod == 3 ? 1 : mod == 1 ? 2 + sib : mod == 2 ? 5 + sib : 0;
}

// "code" is the comparison with the second vendor. Makes the new code, in the same space. False = it is not as expected.
// The instructions that only store a register in the stack are needed later: they go first, and do not change the flags.
static bool both_edit(const uint8_t *code, uint32_t room, const struct SecondEntry *entry, struct BothEdit *e) {
    const bool eax = code[0] == 0x3D;
    if (!eax && (code[0] != 0x81 || (code[1] & 0xF8) != 0xF8)) return false;
    const uint32_t head = eax ? 1 : 2, reg = eax ? 0 : code[1] & 7;
    if (code_u32(code + head) != entry->vendor) return false;
    uint8_t stores[BOTH_BYTES];
    uint32_t used = 0, at = head + 4;
    int32_t refuse;
    if (code[at] == 0x75) { refuse = (int32_t)at + 2 + (int8_t)code[at + 1]; at += 2; }
    else if (code[at] == 0x0F && code[at + 1] == 0x85) { refuse = (int32_t)at + 6 + (int32_t)code_u32(code + at + 2); at += 6; }
    else return false;
    bool loaded = false, added = false; // the register has the product now, and the first product was taken away
    for (int n = 0; n < 12 && at + 24 <= room && at < BOTH_BYTES - 8; ++n) {
        const uint8_t *c = code + at;
        uint32_t word = c[0] == 0x66, rex = (c[word] & 0xF0) == 0x40 ? c[word] : 0, op = word + (rex ? 1 : 0), length;
        if (!word && !rex && c[0] == 0x05 && reg == 0) {                                        // add eax, number
            if (!loaded || added || code_u32(c + 1) != entry->product) return false;
            added = true;
            at += 5;
        } else if (!word && !rex && c[0] == 0x81 && c[1] == (0xC0 | reg)) {                      // add
            if (!loaded || added || code_u32(c + 2) != entry->product) return false;
            added = true;
            at += 6;
        } else if (!word && !(rex & 0x0E) && c[op] == 0x0F && c[op + 1] == 0xB7) {               // movzx
            length = modrm_length(c + op + 2);
            if (!length || (c[op + 2] >> 6) == 3 || ((c[op + 2] >> 3) & 7) != reg || loaded) return false;
            loaded = true;
            at += op + 2 + length;
        } else if (!word && !(rex & 0x0E) && c[op] == 0x8D && (c[op + 1] >> 6) == 2) {           // lea: both in one
            length = modrm_length(c + op + 1);
            if (((c[op + 1] >> 3) & 7) != reg || loaded || added || code_u32(c + op + length - 3) != entry->product) return false;
            loaded = added = true;
            at += op + 1 + length;
        } else if (c[op] == 0x89 && !(rex & 0x03) && (c[op + 1] & 0xC7) == 0x45) {               // mov [stack], register
            if (!(rex & 4) && ((c[op + 1] >> 3) & 7) == reg && loaded) return false;
            length = op + 3;
            memcpy(stores + used, c, length);
            used += length;
            at += length;
        } else if (word && !rex && c[1] == 0x83 && c[2] == (0xF8 | reg) && c[3] == entry->count) { // cmp, and then the jump
            const uint8_t *j = c + 4;
            uint32_t end = at + 4, near = j[0] == 0x0F, kind = near ? j[1] : j[0];
            if (!added || (near ? (kind & 0xFE) != 0x82 : (kind & 0xFE) != 0x72)) return false;
            const bool below = !(kind & 1);
            int32_t next = (int32_t)end + (near ? 6 : 2), to = next + (near ? (int32_t)code_u32(j + 2) : (int8_t)j[1]);
            const uint8_t *after = code + next;
            if (below) { // jb accept, and then a jump to where the others are refused
                int32_t other = after[0] == 0xEB ? next + 2 + (int8_t)after[1] : after[0] == 0xE9 ? next + 5 + (int32_t)code_u32(after + 1) : 0;
                if (other != refuse || to == refuse) return false;
            } else if (to != refuse) return false;
            uint8_t *out = e->after;
            uint32_t length_new = used + 2 * (head + 4) + 2;
            if (length_new > end) return false;
            e->size = end + near + 1;
            memcpy(e->before, code, e->size);
            memcpy(out, stores, used);
            uint32_t o = used;
            for (int vendor = 0; vendor < 2; ++vendor) {
                const uint32_t number = vendor ? SWITCH_PRO_VID : XBOX_VID;
                memcpy(out + o, code, head);
                memcpy(out + o + head, &number, 4);
                o += head + 4;
                if (vendor) break;
                out[o] = 0x74;
                out[o + 1] = (uint8_t)(end - (o + 2));
                o += 2;
            }
            memset(out + o, 0x90, end - o);
            if (near) out[end] = 0x0F;
            out[end + near] = (uint8_t)((kind & 0xF0) | (below ? 4 : 5)); // je accept, jne refuse
            return true;
        } else {
            return false;
        }
    }
    return false;
}

// Reads the six places and makes the new code. Nothing is changed. 0 = all of them are as expected
static long both_plan(struct BothRequest *plan) {
    static struct SecondRequest req;
    memset(plan, 0, sizeof(*plan));
    plan->wrong = ALL_PLACES + 1;
    if (!second_request(&req, BRAND_BOTH)) return 2;
    plan->lock_off = req.lock_off;
    plan->unlock_off = req.unlock_off;
    for (uint32_t i = 0; i < ALL_PLACES; ++i) {
        uint8_t code[SECOND_NEAR + BOTH_BYTES + 64];
        struct BothEdit *e = &plan->edit[i];
        uint32_t found = 0, at = 0, product = 0, limit = 0, brand = 0;
        plan->wrong = i + 1;
        if (!bt_driver_kernel_code(req.first[i], code, sizeof(code))) return 2;
        for (uint32_t v = 4; v < SECOND_NEAR; ++v) {
            uint32_t p, l, k = second_vendor_at(code + v, req.entry, &p, &l);
            if (k == BRAND_COUNT) continue;
            found++;
            at = v; product = p; limit = l; brand = k;
        }
        if (found != 1) return 2;
        const uint32_t start = at - (code[at - 1] == 0x3D ? 1 : 2);
        e->offset = req.first[i] + start;
        if (i != SAVE_PLACE) {
            if (!both_edit(code + start, sizeof(code) - start, &req.entry[brand], e)) return 2;
            continue;
        }
        const struct SecondEntry *to = &req.entry[BRAND_XBOX_LE];
        e->size = at + limit + 1 - start;
        if (e->size > BOTH_BYTES) return 2;
        memcpy(e->before, code + start, e->size);
        memcpy(e->after, code + start, e->size);
        memcpy(e->after + at - start, &to->vendor, 4);
        memcpy(e->after + at - start + product, &to->product, 4);
        e->after[at - start + limit] = to->count;
    }
    plan->wrong = 0;
    return 0;
}

// The app asks with this if a second brand can be added, or if it takes the place of the first one
static void both_check(void) {
    static struct BothRequest plan;
    if (s_both_possible >= 0 || s_current_fw_bcd < 0x0900) return;
    long rc = both_plan(&plan);
    s_both_possible = rc == 0;
    daemon_log(LOG_LEVEL_INFO, "More Bluetooth: Nintendo and Xbox at the same time: %s (%ld, place %u not as expected, 0 = none)",
               rc == 0 ? "possible" : "not on this firmware", rc, plan.wrong);
}

static long both_change_kernel(bool on) {
    struct BothRequest *r = &s_both_request;
    if (on) {
        long rc = more_change_kernel(0); // from a known state, also after a crash
        if (rc == 0) rc = both_plan(r);
        if (rc != 0) {
            daemon_log(LOG_LEVEL_WARN, "More Bluetooth: Nintendo and Xbox cannot be used at the same time here (%ld, place %u)", rc, r->wrong);
            return rc;
        }
    } else {
        for (uint32_t i = 0; i < ALL_PLACES; ++i) {
            struct BothEdit *e = &r->edit[i];
            uint8_t written[BOTH_BYTES];
            memcpy(written, e->after, BOTH_BYTES);
            memcpy(e->after, e->before, BOTH_BYTES);
            memcpy(e->before, written, BOTH_BYTES);
        }
    }
    long rc = daemon_syscall(SYS_KEXEC, (long)patch_both, (long)r, 0);
    daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "More Bluetooth: Nintendo and Xbox in the kernel (%s) = %ld (place %u not as expected, 0 = none), "
               "at 0x%X 0x%X 0x%X 0x%X 0x%X 0x%X", on ? "on" : "off", rc, r->wrong,
               r->edit[0].offset, r->edit[1].offset, r->edit[2].offset, r->edit[3].offset, r->edit[4].offset, r->edit[SAVE_PLACE].offset);
    return rc;
}

static long brand_change_kernel(int brand, bool on) {
    return brand == BRAND_BOTH ? both_change_kernel(on) : more_change_kernel(on ? brand : 0);
}

// One entry for each controller, as for the DualSense. If the table is full, the first ones are the important ones
static int more_register(int brand) {
    int total = 0;
    for (int b = 1; b < BRAND_COUNT; ++b) {
        if (b != brand && brand != BRAND_BOTH) continue;
        int *count = &s_more_registered[b];
        while (*count < 8 && bt_register_pair((uint16_t)s_brands[b].vendor, s_brands[b].products[*count], s_brands[b].name) == 0) ++*count;
        if (!*count) return 0;
        total += *count;
    }
    return total;
}

static void more_unregister(void) {
    for (int b = BRAND_COUNT - 1; b > 0; --b) {
        while (s_more_registered[b] > 0) bt_unregister_pair((uint16_t)s_brands[b].vendor, s_brands[b].products[--s_more_registered[b]]);
    }
}

// Crash guard, one for each brand. The file is there for 30 s after the change of the kernel and after each new connection,
// until a controller of that brand has worked for 30 s with this version. If it is still there at the start, the console
// stopped, or somebody turned it off in those seconds: the brand is tried once more. The second time it stays off until the
// setting is changed, or OneFamily is updated. Only a controller that worked makes the first time forgotten.
#define MORE_GUARD_US     30000000ULL

static bool more_guard_arm(uint64_t address) {
    const char *tag = search_tag(s_current_fw_bcd);
    if (marker_is(s_brands[s_more_brand].proven, tag)) return true;
    if (!s_more_guard_us && !write_marker(s_brands[s_more_brand].pending, tag)) {
        daemon_sys_unlink(s_brands[s_more_brand].pending);
        return false;
    }
    s_more_guard_us = daemon_sys_time_us();
    s_more_guard_address = address;
    return true;
}

static void brand_forget_crash(int brand) {
    daemon_sys_unlink(s_brands[brand].blocked);
    daemon_sys_unlink(s_brands[brand].retry);
}

static void more_guard_end(void) {
    if (s_more_guard_us) daemon_sys_unlink(s_brands[s_more_brand].pending);
    s_more_guard_us = 0;
}

bool bt_driver_low_energy_guard(void) {
    return brand_is_on(BRAND_XBOX_LE) && more_guard_arm(0);
}

// The kernel accepted a controller: a DualSense that is already known is not a risk
static void more_guard_connect(uint64_t address) {
    const BtDevice *dev = bt_dev_find(address);
    if (s_more_state == MORE_ON && !(dev && dev->kind == KIND_DUALSENSE && dev->vpad_slot >= 0)) more_guard_arm(address);
}

static void more_start(void) {
    static bool s_checked = false;
    const char *tag = search_tag(s_current_fw_bcd);
    int wanted = brand_of_setting();
    s_more_setting = g_daemon_config.more_bluetooth;
    for (int i = 1; i <= BRAND_BOTH; ++i) {
        const Brand *brand = &s_brands[i];
        if (!s_checked && ext_marker_exists(brand->pending)) {
            bool twice = stopped_again(brand->retry, brand->blocked);
            daemon_sys_unlink(brand->pending);
            daemon_log(LOG_LEVEL_WARN, "More Bluetooth: OneFamily or the console stopped with %s, %s", brand->name, twice ? "it stays off" : "one more try");
            if (twice && i == wanted) daemon_notify("OneFamily: %s by Bluetooth is off after a crash", brand->name);
        }
        // All of them together stay off until the user chooses that again: with one brand it did not stop
        if (i != wanted && i != BRAND_BOTH) brand_forget_crash(i);
    }
    s_both_blocked = marker_is(s_brands[BRAND_BOTH].blocked, tag);
    s_checked = true;
    s_more_state = MORE_OFF;
    if (!wanted) return;
    s_more_brand = wanted;
    const Brand *brand = &s_brands[wanted];
    if (marker_is(brand->blocked, tag)) {
        s_more_state = MORE_CRASHED;
        daemon_log(LOG_LEVEL_WARN, "More Bluetooth: %s is off after a crash. Turn more_bluetooth off and on to try again", brand->name);
        return;
    }
    s_more_state = MORE_FAILED;
    if (!more_guard_arm(0)) {
        daemon_log(LOG_LEVEL_WARN, "More Bluetooth: the crash guard cannot be written, it stays off");
        return;
    }
    long rc = brand_change_kernel(wanted, true);
    if (wanted == BRAND_BOTH) s_both_possible = rc == 0;
    if (rc != 0) {
        if (rc == 2 || rc == 3) s_more_state = MORE_MISSING; // nothing was changed
        more_guard_end();
        return;
    }
    int entries = more_register(wanted);
    if (!entries) {
        more_unregister();
        brand_change_kernel(wanted, false);
        if (wanted == BRAND_BOTH) s_both_possible = 0;
        more_guard_end();
        return;
    }
    s_more_state = MORE_ON;
    daemon_log(LOG_LEVEL_INFO, "More Bluetooth: %s ready (%d entries)", brand->name, entries);
    both_check();
}

static void more_stop(void) {
    if (s_more_state == MORE_ON) {
        for (int i = 0; i < BT_MAX_DEVICES; ++i) {
            if (s_devices[i].kind != KIND_DUALSENSE) bt_dev_release(&s_devices[i]);
        }
        more_unregister();
        brand_change_kernel(s_more_brand, false);
    }
    s_more_state = MORE_OFF;
    more_guard_end();
}

// -------------------------------------------------------------
// DualSense Edge
// -------------------------------------------------------------
// The five checks accept one product, the DualSense (0CE6), and refuse the others:
//     cmp pid, 0x0CE6 / jne refuse
// With "jb" instead of "jne" they refuse only the products below it. The Edge (0DF2) is above, as the other controllers
// of the PS5. Every Sony controller that a PS4 uses is below (DualShock 4 05C4 and 09CC, PS Move 03D5 and 0C5E), so for
// them nothing changes. It is one byte in each place, changed only if all five are this code. The second vendor stays
// free for another brand.
#define EDGE_PLACES  5
#define EDGE_ENTRIES 2 // two of them at the same time
#define EDGE_PENDING_FILE "/data/onefamily/bt_edge.pending"
#define EDGE_RETRY_FILE   "/data/onefamily/bt_edge.retry"
#define EDGE_BLOCKED_FILE "/data/onefamily/bt_edge.blocked"
#define EDGE_PROVEN_FILE  "/data/onefamily/bt_edge.ok"

struct EdgeRequest {
    uint32_t on;                        // 1 = accept the Edge, 0 = as it was
    uint32_t lock_off, unlock_off;
    uint32_t start, end;                // the code that may be read
    uint32_t product[EDGE_PLACES];      // product of the DualSense
    uint32_t jump[EDGE_PLACES];         // Output: the byte to change
    uint32_t wrong;                     // Output: 1 + place that is not as expected
};

struct EdgeArgs {
    void* function;
    struct EdgeRequest* request;
};

static int s_edge_setting = 0;            // the setting that was applied last
static uint64_t s_edge_guard_us = 0;      // as s_more_guard_us
static uint64_t s_edge_guard_address = 0;

// The jump after the comparison with the DualSense: distance of the byte that tells jne from jb, 0 = other code.
// The compiler may put "mov" between them, which does not change the result of the comparison.
static uint32_t edge_jump_at(const uint8_t *product) {
    if (code_u32(product) != SONY_DUALSENSE_PID || !aob_is_cmp_imm(product)) return 0;
    uint32_t at = 4;
    for (int i = 0; i < 6; ++i) {
        const uint8_t *code = product + at;
        if (code[0] == 0x75 || code[0] == 0x72) return at;
        if (code[0] == 0x0F && (code[1] == 0x85 || code[1] == 0x82)) return at + 1;
        uint32_t op = code[0] == 0x66 ? 1 : 0;
        if ((code[op] & 0xF0) == 0x40) ++op;
        if (code[op] != 0x89 && code[op] != 0x8B) return 0;
        uint8_t form = code[op + 1] & 0xC7;
        if (form >= 0xC0) at += op + 2;        // a register
        else if (form == 0x45) at += op + 3;   // the stack, near
        else if (form == 0x85) at += op + 6;   // the stack
        else return 0;
    }
    return 0;
}

// Only reads. All five must be there, in the same state
static int find_edge_places(const uint8_t *base, struct EdgeRequest *r) {
    uint32_t changed = 0;
    for (uint32_t i = 0; i < EDGE_PLACES; ++i) {
        r->wrong = i + 1;
        uint32_t product = r->product[i];
        if (product < r->start + 4 || r->end < 0x100 || product > r->end - 0x100) return 2;
        uint32_t jump = edge_jump_at(base + product);
        if (!jump) return 2;
        r->jump[i] = product + jump;
        changed += (base[product + jump] & 0x0F) == 2;
    }
    r->wrong = 0;
    return changed == 0 || changed == EDGE_PLACES ? 0 : 3;
}

static void write_edge_places(uint8_t *base, const struct EdgeRequest *r) {
    for (uint32_t i = 0; i < EDGE_PLACES; ++i) {
        volatile uint8_t *jump = base + r->jump[i];
        *jump = (uint8_t)((*jump & 0xF0) | (r->on ? 2 : 5)); // 72 and 82 = jb, 75 and 85 = jne
    }
}

static int patch_edge(void* thread, struct EdgeArgs* args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    struct EdgeRequest *r = args->request;
    int (*lock)(void) = r->lock_off ? (void*)(base + r->lock_off) : NULL;
    int (*unlock)(int) = r->unlock_off ? (void*)(base + r->unlock_off) : NULL;
    if (lock) {
        int rc = lock();
        if (rc) return rc;
    }
    int rc = find_edge_places((const uint8_t*)base, r);
    if (rc == 0) {
        uint64_t flags, cr0;
        __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
        uint64_t writable = cr0 & ~(1UL << 16);
        __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");
        write_edge_places((uint8_t*)base, r);
        __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    }
    if (unlock) unlock(0);
    return rc;
}

static long edge_change_kernel(bool on) {
    static struct EdgeRequest req; // written from Ring 0: its pages must already be resident
    memset(&req, 0, sizeof(req));
    if (s_allow_site_count < EDGE_PLACES) return 2;
    req.on = on;
    req.lock_off = s_discovered_lock;
    req.unlock_off = s_discovered_unlock;
    bool searched = s_current_fw_bcd < 0x0900;
    req.start = searched ? s_search_start : (uint32_t)AOB_SAFE_SCAN_START;
    req.end = searched ? s_search_end : (uint32_t)AOB_SAFE_SCAN_END;
    memcpy(req.product, s_product_sites, sizeof(req.product));
    long rc = daemon_syscall(SYS_KEXEC, (long)patch_edge, (long)&req, 0);
    daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "DualSense Edge: kernel (%s) = %ld (place %u not as expected, 0 = none), "
               "at 0x%X 0x%X 0x%X 0x%X 0x%X", on ? "on" : "off", rc, req.wrong, req.jump[0], req.jump[1], req.jump[2], req.jump[3], req.jump[4]);
    return rc;
}

// Crash guard: as for the other brands, after the change of the kernel and after each connection of an Edge
static bool edge_guard_arm(uint64_t address) {
    const char *tag = search_tag(s_current_fw_bcd);
    if (marker_is(EDGE_PROVEN_FILE, tag)) return true;
    if (!s_edge_guard_us && !write_marker(EDGE_PENDING_FILE, tag)) {
        daemon_sys_unlink(EDGE_PENDING_FILE);
        return false;
    }
    s_edge_guard_us = daemon_sys_time_us();
    s_edge_guard_address = address;
    return true;
}

static void edge_guard_end(void) {
    if (s_edge_guard_us) daemon_sys_unlink(EDGE_PENDING_FILE);
    s_edge_guard_us = 0;
}

static void edge_guard_connect(uint64_t address) {
    if (s_edge_state != MORE_ON) return;
    for (unsigned i = 0; i < 8; ++i) {
        if (s_links[i].address == address && s_links[i].vid == SONY_VID && s_links[i].pid == SONY_DUALSENSE_EDGE_PID) edge_guard_arm(address);
    }
}

static void edge_guard_poll(uint64_t now_us) {
    if (!s_edge_guard_us || now_us - s_edge_guard_us < MORE_GUARD_US) return;
    const BtDevice *dev = bt_dev_find(s_edge_guard_address);
    if (dev && dev->connected && dev->pid == SONY_DUALSENSE_EDGE_PID) {
        write_marker(EDGE_PROVEN_FILE, search_tag(s_current_fw_bcd));
        daemon_sys_unlink(EDGE_RETRY_FILE);
    }
    edge_guard_end();
}

static void edge_start(void) {
    static bool s_checked = false;
    const char *tag = search_tag(s_current_fw_bcd);
    s_edge_setting = g_daemon_config.dualsense_edge;
    s_edge_state = MORE_OFF;
    if (!s_checked && ext_marker_exists(EDGE_PENDING_FILE)) {
        bool twice = stopped_again(EDGE_RETRY_FILE, EDGE_BLOCKED_FILE);
        daemon_sys_unlink(EDGE_PENDING_FILE);
        daemon_log(LOG_LEVEL_WARN, "DualSense Edge: OneFamily or the console stopped with it, %s", twice ? "it stays off" : "one more try");
        if (twice && s_edge_setting) daemon_notify("OneFamily: DualSense Edge is off after a crash");
    }
    s_checked = true;
    if (!s_edge_setting) {
        daemon_sys_unlink(EDGE_BLOCKED_FILE);
        daemon_sys_unlink(EDGE_RETRY_FILE);
        return;
    }
    if (marker_is(EDGE_BLOCKED_FILE, tag)) {
        s_edge_state = MORE_CRASHED;
        daemon_log(LOG_LEVEL_WARN, "DualSense Edge: off after a crash. Turn dualsense_edge off and on to try again");
        return;
    }
    s_edge_state = MORE_FAILED;
    if (!edge_guard_arm(0)) {
        daemon_log(LOG_LEVEL_WARN, "DualSense Edge: the crash guard cannot be written, it stays off");
        return;
    }
    long rc = edge_change_kernel(true);
    if (rc != 0) {
        if (rc == 2 || rc == 3) s_edge_state = MORE_MISSING; // nothing was changed
        edge_guard_end();
        return;
    }
    // The driver asks one of the five checks: an answer of 0 means that the Edge is accepted now
    while (s_bt_edge_reg_count < EDGE_ENTRIES && bt_register_pair(SONY_VID, SONY_DUALSENSE_EDGE_PID, "dualsense_edge") == 0) ++s_bt_edge_reg_count;
    if (!s_bt_edge_reg_count) {
        edge_change_kernel(false);
        edge_guard_end();
        return;
    }
    s_edge_state = MORE_ON;
    daemon_log(LOG_LEVEL_INFO, "DualSense Edge: ready (%d entries)", s_bt_edge_reg_count);
}

static void edge_stop(void) {
    if (s_edge_state == MORE_ON) {
        for (int i = 0; i < BT_MAX_DEVICES; ++i) {
            if (s_devices[i].kind == KIND_DUALSENSE && s_devices[i].pid == SONY_DUALSENSE_EDGE_PID) bt_dev_release(&s_devices[i]);
        }
        while (s_bt_edge_reg_count > 0) {
            bt_unregister_pair(SONY_VID, SONY_DUALSENSE_EDGE_PID);
            --s_bt_edge_reg_count;
        }
        edge_change_kernel(false);
    }
    s_edge_state = MORE_OFF;
    edge_guard_end();
}

static void more_poll(uint64_t now_us) {
    edge_guard_poll(now_us);
    if (s_more_guard_us && now_us - s_more_guard_us >= MORE_GUARD_US) {
        const BtDevice *dev = bt_dev_find(s_more_guard_address);
        if (dev && dev->kind != KIND_DUALSENSE && dev->connected) {
            write_marker(s_brands[s_more_brand].proven, search_tag(s_current_fw_bcd));
            daemon_sys_unlink(s_brands[s_more_brand].retry);
        }
        more_guard_end();
    }
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        switch_setup(dev, now_us);
        if (!dev->stop_again_us || now_us < dev->stop_again_us) continue;
        if (dev->kind == KIND_XBOX) xbox_send_rumble(dev, 0, 0);
        else switch_send_rumble(dev, 0, 0);
    }
}

// -------------------------------------------------------------
// Public Subsystem API
// -------------------------------------------------------------

static int bt_driver_start(void) {
    daemon_log(LOG_LEVEL_INFO, "Initializing DualSense Bluetooth Subsystem (up to %d controllers)...", BT_DUALSENSE_ENTRIES);
    bt_devices_reset();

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

    extended_refresh(); // depends on the firmware

    // Before /dev/bt is opened: without the places nothing at all is touched
    if (!allowlist_has_table(s_current_fw_bcd) && !search_start(s_current_fw_bcd)) {
        daemon_log(LOG_LEVEL_INFO, "DualSense BT Subsystem skipped on FW 0x%04X. USB controllers fully active.", s_current_fw_bcd);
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


    // 7. Register DualSense devices with Bluetooth driver (ioctl 0x8004622B)
    // The driver keeps one device entry per successful call, not one filter per VID:PID: with a single
    // registration a second DualSense connects but its reports are never delivered (Issues #29, #150).
    s_bt_reg_count = 0;
    if (bt_register_pair(SONY_VID, SONY_DUALSENSE_PID, "dualsense") == 0) {
        s_bt_reg_count = 1;
    }

    s_bt_edge_reg_count = 0;
    edge_start();

    // Remaining DualSense entries come after the Edge one, so a full table can never lock the Edge out.
    while (s_bt_reg_count > 0 && s_bt_reg_count < BT_DUALSENSE_ENTRIES) {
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
    more_start();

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
    extended_guard_done(); // closed, not a crash
    older_cancel();
    reconnect_fix_restore();
    pairing_test_restore();
    dualsense_audio_shutdown();
    link_capacity_poll(~0ULL >> 1);
    s_raised_address = 0;
    if (!s_bt_running && s_bt_fd < 0 && !s_bt_registered) {
        search_guard_cancel();
        return;
    }

    daemon_log(LOG_LEVEL_INFO, "Shutting down DualSense Bluetooth Subsystem...");
    s_bt_running = false;
    s_bt_supported = false;
    s_spk_address = 0; // releasing the devices below restores their capacity

    if (s_bt_registered && s_bt_fd >= 0) {
        more_stop();
        for (int i = 0; i < s_bt_reg_count; ++i) {
            bt_unregister_pair(SONY_VID, SONY_DUALSENSE_PID);
        }
        edge_stop();
        s_bt_reg_count = 0;
        s_bt_registered = false;
    }

    apply_kernel_allowlist_patch(1 /* restore */, s_current_fw_bcd);
    search_guard_cancel();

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

uint32_t bt_driver_firmware(void) {
    return s_current_fw_bcd;
}

bool bt_driver_address_connected(uint64_t address) {
    const BtDevice *dev = bt_dev_find(address);
    return dev && dev->connected;
}

int bt_driver_connected_count(void) {
    int count = 0;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].connected) count++;
    }
    return count;
}

// The strength chosen in the Companion App. In this mode the DualSense is stronger than an Xbox controller at the same
// value: SDL (SDL_hidapi_ps5.c) sends half of it. A light vibration never becomes none, except with "Off"
static uint8_t dualsense_motor(uint8_t value) {
    int percent = g_daemon_config.dualsense_vibration;
    if (percent <= 0 || value == 0) return 0;
    if (percent >= 100) return value;
    int less = value * percent / 100;
    return less ? (uint8_t)less : 1;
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
    state[2] = dualsense_motor(small); // Weak motor
    state[3] = dualsense_motor(large); // Strong motor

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

// The state of the DualSense: vibration, lights and triggers, in a 78-byte report
static void dualsense_send_effects(BtDevice *dev, uint8_t large, uint8_t small, const uint8_t color[3]) {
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
    } else if ((uint32_t)rc != 0x802F3707U && dev->extended_ready) {
        if (++dev->output_errors >= 3) {
            dev->output_unsupported = true;
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): disabling output reports after error 0x%lX",
                       (unsigned long long)dev->address, rc);
        }
    }
}

// Starts Extended mode, with the same report and command as every later one: nothing is changed in the kernel
static void extended_poll(uint64_t now_us) {
    if (s_ext_guard_us && s_ext_guard_us != ~0ULL && now_us - s_ext_guard_us >= EXT_GUARD_US) extended_guard_done();
    if (!extended_wanted()) return;
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        BtDevice *dev = &s_devices[i];
        if (!dev->address || !dev->connected || dev->kind != KIND_DUALSENSE || dev->extended_ready || dev->extended_refused ||
            dev->address == s_audio_address || dev->address == s_spk_address) continue;
        if (now_us - dev->last_output_time < (dev->extended_tries < 3 ? 20000ULL : 1000000ULL)) continue;
        if (!extended_guard(now_us)) {
            dev->extended_refused = true;
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): Safe Mode, the crash guard cannot be written", (unsigned long long)dev->address);
            continue;
        }
        dualsense_send_effects(dev, 0, 0, dev->last_color);
        if (dev->initialized_output) {
            dev->extended_ready = true;
            daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): Extended mode, the kernel takes 78-byte reports", (unsigned long long)dev->address);
        } else if (dev->last_out_rc != BT_BUSY && (dev->last_out_rc == EXT_REFUSED || ++dev->extended_tries >= 10)) {
            dev->extended_refused = true;
            daemon_log(LOG_LEVEL_WARN, "DualSense BT (0x%llX): Safe Mode, the kernel does not take 78-byte reports (0x%08X)",
                       (unsigned long long)dev->address, dev->last_out_rc);
        }
    }
}

static void bt_send_rumble_dev(BtDevice* dev, uint8_t large, uint8_t small, const uint8_t color[3]) {
    if (!dev || !dev->connected || s_bt_fd < 0 || !dev->address) return;
    if (dev->kind == KIND_XBOX) {
        xbox_send_rumble(dev, large, small);
        return;
    }
    if (dev->kind == KIND_NINTENDO) {
        BtDevice *half = joycon_partner(dev);
        switch_send_rumble(dev, large, small);
        if (half) switch_send_rumble(half, large, small);
        return;
    }
    if (g_daemon_config.dualsense_bt_mode == 0 || dev->output_unsupported || !dev->extended_ready) return;
    dualsense_send_effects(dev, large, small, color);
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
    if (!audio_places()) return 22;
    bool table = s_current_fw_bcd == 0x0900; // as it was tried on consoles: without the lock
    struct CapacityRequest req = {
        .address = dev->address,
        .lock_off = table ? s_discovered_lock : s_audio_kernel.at.lock_off,
        .unlock_off = table ? s_discovered_unlock : s_audio_kernel.at.unlock_off,
        .ctx_off = s_audio_kernel.at.ctx_off,
        .target = target
    };
    return (int)daemon_syscall(SYS_KEXEC, (long)controller_capacity, (long)&req, 0);
}

#define SPK_ERR_RAISE   0xCA000000U // | capacity error
#define SPK_ERR_RESTORE 0xCB000000U

// Input reports are checked against the same limit, so it must not stay up: again until it works or the link is gone
static void link_capacity_poll(uint64_t now_us) {
    if (!s_raised_address || now_us < s_raised_next_us) return;
    BtDevice *dev = bt_dev_find(s_raised_address);
    int rc = dev && dev->connected ? set_link_capacity(dev, BT_REPORT_CAPACITY) : 0;
    s_raised_next_us = now_us + 100000ULL;
    if (rc != 0) return;
    daemon_log(LOG_LEVEL_INFO, "DualSense BT (0x%llX): report limit %s", (unsigned long long)s_raised_address, dev && dev->connected ? "restored" : "gone with the connection");
    s_raised_address = 0;
}

static uint32_t speaker_send(BtDevice *dev, uint8_t *out, uint32_t size) {
    if (size <= BT_REPORT_CAPACITY) return (uint32_t)bt_send_output(dev, out, size);
    int cap_rc = set_link_capacity(dev, SPK_REPORT_SIZE);
    if (cap_rc != 0) return SPK_ERR_RAISE | ((uint32_t)cap_rc & 0xFFFFFFU);
    uint32_t rc = (uint32_t)bt_send_output(dev, out, size);
    cap_rc = set_link_capacity(dev, BT_REPORT_CAPACITY);
    if (cap_rc != 0) {
        s_raised_address = dev->address;
        s_raised_next_us = 0;
    }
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
        if (dev->connected && dev->extended_ready) route_rc = speaker_route(dev, false);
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
        if (s_devices[i].address && s_devices[i].connected && s_devices[i].kind == KIND_DUALSENSE) dev = &s_devices[i];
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
    if (s_current_fw_bcd != SPK_FW || !dev->extended_ready || !dev->initialized_output || dev->output_unsupported) {
        daemon_log(LOG_LEVEL_WARN, "Speaker test not started: FW 0x%04X, extended=%d, output=%d", s_current_fw_bcd,
                   dev->extended_ready, dev->initialized_output && !dev->output_unsupported);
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
    if (!dev || !dev->connected || !dev->extended_ready) {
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
        if (!dev->address || !dev->connected || !dev->extended_ready ||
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
    return s_current_fw_bcd >= 0x0900 && (s_audio_kernel.state == AUDIO_UNKNOWN || s_audio_kernel.state == AUDIO_READY) &&
           g_daemon_config.dualsense_game_audio && g_daemon_config.dualsense_speaker_volume > 0;
}

static void ds_audio_update_marker(uint64_t now_us) {
    bool want = ds_audio_wanted() && s_bt_fd >= 0;
    if (want) {
        bool eligible = false;
        for (int i = 0; i < BT_MAX_DEVICES; ++i) {
            BtDevice *dev = &s_devices[i];
            if (dev->address && dev->connected && dev->extended_ready &&
                dev->initialized_output && !dev->output_unsupported) { eligible = true; break; }
        }
        want = eligible && audio_places();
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
    if (!dev || !dev->connected || !dev->extended_ready || !dev->initialized_output) return false;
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
    if (restore_link && dev && dev->connected && dev->extended_ready) {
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
    if (restore_link && dev && dev->connected && dev->extended_ready) {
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
    audio_guard_poll(now_us);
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
        if (!dev || !dev->connected || !dev->extended_ready) {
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
    if (s_audio_kernel.pending) daemon_sys_unlink(AUDIO_PENDING_FILE); // this is not a crash
    s_audio_kernel.pending = false;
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
// The target does nothing else. People confirmed that it works on FW 9.00, 12.50 and 14.02. It is on by default from 9.00
// on, where the whole sequence is found exactly once (dualsense_pairing_fix = 0 turns it off). With that setting
// PAIR_REQUEST_FILE turns it on until the console restarts or OneFamily stops.
#define PAIR_REQUEST_FILE "/data/onefamily/pairing.test"
// On disk from before the automatic patch until the console has survived for a while. If it is still there at the
// next start, that start goes without the patch: a crash can never repeat itself at every start. After a second one in a
// row it stays off with this version of OneFamily.
#define PAIR_PENDING_FILE "/data/onefamily/pairing.pending"
#define PAIR_RETRY_FILE   "/data/onefamily/pairing.retry"
#define PAIR_BLOCKED_FILE "/data/onefamily/pairing.blocked"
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

// Exit reached by the jump target: its only call is followed by a jmp
static uint32_t refresh_exit(const uint8_t *base, uint32_t target) {
    for (uint32_t i = 0; i <= 0x10; ++i) {
        if (base[target + i] == 0xE8 && base[target + i + 5] == 0xE9) return code_dest(base, target + i + 6);
    }
    return 0;
}

static bool refresh_target(const uint8_t *base, uint32_t target, uint32_t out) {
    const uint8_t *t = base + target;
    return t[0] == 0x0F && t[1] == 0xB6 && t[2] == 0xF1 && t[3] == 0x48 && t[4] == 0x89 && t[5] == 0xC7 &&
           t[6] == 0x31 && t[7] == 0xD2 && t[8] == 0xE8 && refresh_exit(base, target) == out;
}

// The whole sequence, with a jump to "to". 0 = it is not there, otherwise the exit
static uint32_t refresh_sequence_to(const uint8_t *base, uint32_t jump, uint32_t to) {
    if (!refresh_shape(base + jump)) return 0;
    uint32_t failed = code_dest(base, jump + 13), out = code_dest(base, jump + 23);
    if (!to || to > AOB_SAFE_SCAN_END - 0x100 || !failed || !out || failed + 5 != out || base[failed] != 0xE8) return 0;
    return refresh_target(base, to, out) ? out : 0;
}

static bool refresh_sequence_at(const uint8_t *base, uint32_t jump) {
    return refresh_sequence_to(base, jump, code_dest(base, jump + 2)) != 0;
}

// The same after the change. The distance of the target is the one of every firmware seen, and the target is there
#define REFRESH_DISTANCE 0x781u
static bool refresh_changed_at(const uint8_t *base, uint32_t jump) {
    uint32_t out = refresh_sequence_to(base, jump, jump + 6 + REFRESH_DISTANCE);
    return out && code_dest(base, jump + 2) == out;
}

// Only reads kernel code, inside the window already covered by the allowlist scan
static int find_refresh_jump(const uint8_t *base, struct RefreshRequest *r) {
    r->matches = r->jump = r->from = r->to = r->detail = 0;
    uint32_t found = 0, changed = 0, changes = 0, known = 0, known_exit = 0;
    for (uint32_t a = AOB_SAFE_SCAN_START + 0x100; a < AOB_SAFE_SCAN_END - 0x100; ++a) {
        if (base[a] != 0x0F || base[a + 1] != 0x84) continue;
        if (refresh_sequence_at(base, a)) {
            found = a;
            r->matches++;
        } else if (refresh_changed_at(base, a)) {
            changed = a;
            ++changes;
        }
    }
    // Read from the kernel of these firmwares by the testers
    if (r->fw_version == 0x0900) { known = 0x5A2E81; known_exit = 0x5A538F; }
    if (r->fw_version == 0x1250) { known = 0x5A1B41; known_exit = 0x5A404F; }
    if (r->fw_version == 0x1402) { known = 0x5A2AE1; known_exit = 0x5A4FEF; }

    uint32_t jump = known ? known : found ? found : changed;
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
    } else if (r->matches == 0 && changes == 1) { // the same payload again, as above
        r->jump = changed;
        r->from = REFRESH_DISTANCE;
        r->to = code_dest(base, changed + 2) - (changed + 6);
        r->detail = 4;
        return 0;
    } else if (r->matches != 1 || changes) {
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

// Below 9.00 nobody has seen the code, and it can be elsewhere: it is only compared, see check_older_firmware()
static bool pairing_fix_firmware(void) {
    return s_current_fw_bcd >= 0x0900;
}

// The console stopped with a change in the kernel. True = for the second time in a row
static bool stopped_again(const char *retry, const char *blocked) {
    const char *tag = search_tag(s_current_fw_bcd);
    bool twice = marker_is(retry, tag);
    write_marker(twice ? blocked : retry, tag);
    if (twice) daemon_sys_unlink(retry);
    return twice;
}

// Below 9.00: on a console with 5.05 the DualSense gets reports and works (Issue #161), nobody has tried the other brands
// or the command that turns a controller off. They are used only where Extended mode can be tried too, and the command only
// if /dev/bt has the same ones as 9.00. If the console stops right after the first time, the next start is without it, the
// one after tries again, and after a second time it stays off with this version.
static bool older_allows(OlderTry *t) {
    if (s_current_fw_bcd >= 0x0900) return true;
    if (!t->checked) {
        const char *tag = search_tag(s_current_fw_bcd);
        t->checked = true;
        if (marker_is(t->pending, tag)) {
            bool twice = stopped_again(t->retry, t->blocked);
            daemon_log(LOG_LEVEL_WARN, "Bluetooth below 9.00: OneFamily or the console stopped after %s, off %s", t->name, twice ? "with this version" : "until the next start");
            t->off = true;
        }
        daemon_sys_unlink(t->pending);
        tag = search_tag(s_current_fw_bcd);
        t->off |= marker_is(t->blocked, tag);
        t->works = marker_is(t->proven, tag);
    }
    return s_ext_limit && !s_ext_stopped && !t->off && (t != &s_older_off || s_le.same_commands);
}

// Just before it is done. False = do not do it
static bool older_try(OlderTry *t) {
    if (!older_allows(t)) return false;
    if (s_current_fw_bcd >= 0x0900 || t->works || t->since_us) return true;
    if (!write_marker(t->pending, search_tag(s_current_fw_bcd))) {
        daemon_sys_unlink(t->pending);
        return false;
    }
    t->since_us = daemon_sys_time_us();
    return true;
}

static void older_poll(uint64_t now_us) {
    OlderTry *const all[] = { &s_older_output, &s_older_off };
    for (int i = 0; i < 2; ++i) {
        OlderTry *t = all[i];
        if (!t->since_us || now_us - t->since_us < t->guard_us) continue;
        t->since_us = 0;
        t->works = true;
        write_marker(t->proven, search_tag(s_current_fw_bcd));
        daemon_sys_unlink(t->pending);
        daemon_sys_unlink(t->retry);
        daemon_log(LOG_LEVEL_INFO, "Bluetooth below 9.00: %s works on FW 0x%04X", t->name, s_current_fw_bcd);
    }
}

// OneFamily is closed before the time is over: this is not a crash
static void older_cancel(void) {
    if (s_older_output.since_us) daemon_sys_unlink(s_older_output.pending);
    if (s_older_off.since_us) daemon_sys_unlink(s_older_off.pending);
    s_older_output.since_us = s_older_off.since_us = 0;
}

// On by itself, once for each start of Bluetooth
static void pairing_fix_poll(uint64_t now_us) {
    static bool s_checked = false;
    if (s_refresh.pending_us && now_us - s_refresh.pending_us >= PAIR_GUARD_US) {
        pairing_guard_done();
        daemon_sys_unlink(PAIR_RETRY_FILE);
    }
    if (!pairing_fix_firmware()) return;
    if (!g_daemon_config.dualsense_pairing_fix) {
        if (s_refresh.active && s_refresh.automatic) pairing_test_restore();
        s_refresh.tried = false;
        return;
    }
    if (!s_checked) {
        s_checked = true;
        s_refresh.skip = ext_marker_exists(PAIR_PENDING_FILE);
        if (s_refresh.skip) {
            s_refresh.blocked = stopped_again(PAIR_RETRY_FILE, PAIR_BLOCKED_FILE);
            daemon_sys_unlink(PAIR_PENDING_FILE);
            daemon_log(LOG_LEVEL_WARN, "Pairing fix: the console stopped right after the last start, off %s",
                       s_refresh.blocked ? "with this version" : "until the next one");
            daemon_notify(s_refresh.blocked ? "OneFamily: pairing fix off, the PS4 stopped twice" : "OneFamily: pairing fix off until the next restart");
        } else if (marker_is(PAIR_BLOCKED_FILE, search_tag(s_current_fw_bcd))) {
            s_refresh.skip = s_refresh.blocked = true;
            daemon_log(LOG_LEVEL_WARN, "Pairing fix: off with this version, the console stopped twice (delete %s to try again)", PAIR_BLOCKED_FILE);
        }
    }
    if (s_refresh.skip || s_refresh.active || s_refresh.again || s_refresh.tried) return;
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
    if (s_current_fw_bcd < 0x0900) {
        daemon_log(LOG_LEVEL_WARN, "Pairing test: only for FW 9.00 and later");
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
// compared with the expected code first. If they are all there it is on by default from 9.00 on (dualsense_reconnect_fix
// = 0 turns it off). Measured on 12.50 and 14.02, and run in an emulator with the kernel of 9.00.
//
// On disk from before the change until a DualSense has been connected for a while, because the new code only runs
// then. RECON_OK_FILE remembers that it worked once: from then on a time without problems is enough. If the console
// stops, the next start is without the change. Nobody may have connected a DualSense, so only when one was connected
// (RECON_CONNECTED in the file) a second time in a row turns it off with this version of OneFamily.
#define RECON_PENDING_FILE "/data/onefamily/reconnect.pending"
#define RECON_RETRY_FILE   "/data/onefamily/reconnect.retry"
#define RECON_BLOCKED_FILE "/data/onefamily/reconnect.blocked"
#define RECON_CONNECTED    "2\n"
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
    bool     copy;         // Input: a copy of this part of the code, the rest of the kernel cannot be read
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
    r->tpl = (uint32_t)tpl;
    if (r->copy) return 0;
    if (tpl < 0x500000 || tpl >= 0xCF0000 || !CODE_IS((uint32_t)tpl, "22222\0")) { r->detail = 7; return 2; }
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

static void reconnect_fix_start(void) {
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
    if (!s_recon.active || dev->kind != KIND_DUALSENSE) return;
    dev->pause_until_us = now_us + RECON_PAUSE_US;
    if (s_recon.pending && !s_recon.guard_us) {
        s_recon.guard_us = now_us;
        s_recon.first = true;
        write_marker(RECON_PENDING_FILE, RECON_CONNECTED);
    }
}

// Buttons and sticks must not stay as they were at the start of the pause
static bool reconnect_fix_pause(const BtDevice *dev, uint64_t now_us) {
    return now_us < dev->pause_until_us && now_us > dev->last_input_time && now_us - dev->last_input_time > RECON_QUIET_US;
}

static void reconnect_fix_poll(uint64_t now_us) {
    static bool s_checked = false;
    if (s_recon.pending && s_recon.guard_us && now_us - s_recon.guard_us >= RECON_GUARD_US) {
        if (s_recon.first) {
            ext_write_marker(RECON_OK_FILE);
            daemon_sys_unlink(RECON_RETRY_FILE);
        }
        daemon_sys_unlink(RECON_PENDING_FILE);
        s_recon.pending = s_recon.first = false;
        s_recon.guard_us = 0;
    }
    if (s_current_fw_bcd < 0x0900) return; // only compared, see check_older_firmware()
    if (!s_checked) {
        s_checked = true;
        s_recon.skip = ext_marker_exists(RECON_PENDING_FILE);
        if (s_recon.skip) {
            bool blocked = marker_is(RECON_PENDING_FILE, RECON_CONNECTED) && stopped_again(RECON_RETRY_FILE, RECON_BLOCKED_FILE);
            daemon_sys_unlink(RECON_PENDING_FILE);
            daemon_sys_unlink(RECON_OK_FILE);
            daemon_log(LOG_LEVEL_WARN, "Reconnect fix: not confirmed before the console stopped, off %s", blocked ? "with this version" : "until the next start");
        } else if (marker_is(RECON_BLOCKED_FILE, search_tag(s_current_fw_bcd))) {
            s_recon.skip = true;
            daemon_log(LOG_LEVEL_WARN, "Reconnect fix: off with this version, the console stopped twice (delete %s to try again)", RECON_BLOCKED_FILE);
        }
    }
    if (!g_daemon_config.dualsense_reconnect_fix) {
        if (s_recon.active) reconnect_fix_restore();
        s_recon.tried = false;
    } else if (!s_recon.skip && !s_recon.active && !s_recon.tried) {
        s_recon.tried = true;
        reconnect_fix_start();
    }
}

// -------------------------------------------------------------
// Pairing and reconnection fix below 9.00: only a check
// -------------------------------------------------------------
// Nobody has seen these kernels. The code around each place that looks like the one of the pairing fix is copied with
// the safe reads of the search, and the copy is compared like the kernel of the other firmwares. The log says if a
// firmware could have the two fixes. Nothing is changed.
#define CHECK_MIDDLE 0x5A0000 // where the place is in the copy, which looks like the part read from 9.00 on

static bool check_copy(uint8_t *copy, int64_t distance) { // distance: from the kernel to the copy
    for (uint32_t at = AOB_SAFE_SCAN_START; at < AOB_SAFE_SCAN_END; at += SEARCH_CHUNK) {
        uint8_t *to = copy + (at - AOB_SAFE_SCAN_START);
        int64_t from = (int64_t)at - distance;
        memset(to, 0, SEARCH_CHUNK);
        if (from < 0 || from >= s_search_end) continue; // before or after the code
        uint32_t size = s_search_end - (uint32_t)from < SEARCH_CHUNK ? s_search_end - (uint32_t)from : SEARCH_CHUNK;
        const uint8_t *code = search_read((uint32_t)from, size);
        if (!code) return false;
        memcpy(to, code, size);
    }
    return true;
}

static void check_older_firmware(uint32_t fw_version) {
    daemon_log(LOG_LEVEL_INFO, "Fixes check: FW 0x%04X, %u places like the one of the pairing fix (only a check, nothing is changed)",
               fw_version, s_check_count);
    if (!s_check_count) return;
    const long size = AOB_SAFE_SCAN_END - AOB_SAFE_SCAN_START;
    long memory = daemon_sys_call6(SYS_MMAP, 0, size, 3 /* read, write */, 0x1002 /* private, anonymous */, -1, 0);
    if (memory <= 0) {
        daemon_log(LOG_LEVEL_WARN, "Fixes check: no memory (%ld)", memory);
        return;
    }
    const uint8_t *base = (const uint8_t*)memory - AOB_SAFE_SCAN_START;
    for (uint32_t i = 0; i < s_check_count && i < CHECK_PLACES; ++i) {
        int64_t distance = ((int64_t)CHECK_MIDDLE - s_check_places[i]) & ~15LL; // the functions start at multiples of 16
        if (!check_copy((uint8_t*)memory, distance)) {
            daemon_log(LOG_LEVEL_WARN, "Fixes check: 0x%06X, the code could not be read", s_check_places[i]);
            continue;
        }
        static struct RefreshRequest pair;
        static struct ReconRequest recon;
        memset(&pair, 0, sizeof(pair));
        memset(&recon, 0, sizeof(recon));
        pair.fw_version = recon.fw_version = fw_version;
        recon.copy = true;
        bool pairing = find_refresh_jump(base, &pair) == 0 && pair.detail == 0, reconnect = false;
        recon.jump = pair.jump;
        if (pairing && find_reconnect_places(base, &recon) == 0) {
            int64_t text = (int64_t)recon.tpl - distance;
            const uint8_t *format = text >= 0 && text + 6 <= s_search_end ? search_read((uint32_t)text, 6) : NULL;
            if (!format || memcmp(format, "22222", 6) != 0) recon.detail = 7;
            else if (!recon_build(&recon, &s_recon_code, &s_recon_sites)) recon.detail = 9;
            else reconnect = true;
        }
        char hex[2 * sizeof(pair.code) + 1] = "";
        for (uint32_t b = 0; pair.jump && b < sizeof(pair.code); ++b) snprintf(hex + 2 * b, 3, "%02X", pair.code[b]);
        daemon_log(LOG_LEVEL_INFO, "Fixes check: 0x%06X, pairing fix %s (matches=%u), reconnect fix %s (detail=%u, sniffs=%u, gaps=%u), code %s", s_check_places[i],
                   pairing ? "recognised" : "not recognised", pair.matches, reconnect ? "recognised" : "not recognised", recon.detail,
                   recon.sniffs, recon.gap_count, hex);
    }
    daemon_syscall(SYS_MUNMAP, memory, size, 0L);
}

// Counts "controller ready" (0x1A) in each connection: one when it works, two when the controller goes silent
static struct { uint64_t address; uint32_t ready; } s_seen[BT_MAX_DEVICES]; // events 0x1A of each connection

static bool pairing_opened_twice(uint64_t address) {
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_seen[i].address == address) return s_seen[i].ready > 1;
    }
    return false;
}

static void pairing_test_event(uint8_t type, uint64_t address) {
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
    extended_refresh();
    // The other brands are turned on and off without a restart. Another choice is also a new try after a crash
    if (s_bt_running && s_bt_fd >= 0 && g_daemon_config.more_bluetooth != s_more_setting) {
        if (s_more_state == MORE_ON && brand_of_setting() == s_more_brand) {
            s_more_setting = g_daemon_config.more_bluetooth; // only with or without commands
        } else {
            more_stop();
            if (s_more_brand && s_more_brand != BRAND_BOTH) brand_forget_crash(s_more_brand);
            if (brand_of_setting() == BRAND_BOTH) brand_forget_crash(BRAND_BOTH);
            more_start();
        }
    }
    if (s_bt_running && s_bt_fd >= 0 && g_daemon_config.dualsense_edge != s_edge_setting) {
        edge_stop();
        daemon_sys_unlink(EDGE_BLOCKED_FILE);
        daemon_sys_unlink(EDGE_RETRY_FILE);
        edge_start();
    }
    for (int i = 0; i < BT_MAX_DEVICES; ++i) {
        if (s_devices[i].connected) {
            // A vibration that is on continues with the new strength, for example the one of "Try" in the Companion App
            bool on = s_devices[i].kind == KIND_DUALSENSE && g_daemon_config.enable_rumble;
            bt_send_rumble_dev(&s_devices[i], on ? s_devices[i].last_motor_large : 0, on ? s_devices[i].last_motor_small : 0, s_devices[i].last_color);
        }
    }
}
