/*
 * Search for Bluetooth Low Energy controllers, only on FW 9.00 and only when the Companion App asks for it.
 *
 * The kernel can already do it, but no known part of the PS4 uses it. From the analysis of FW 9.00 by @MaCHeaMaRoBi
 * (Issue #154):
 *  - 0x5A8A50 takes a pointer to struct BleScan and turns the search on, or off when the type is 0xFF. It takes the lock
 *    of the Bluetooth driver itself. Nothing else ends the search, so OneFamily always has to.
 *  - Every advertisement is event 0x10 of /dev/bt: address and signal. Bit 48 of the address = Low Energy. The order of
 *    the bytes was not seen: the address is expected where the other events have it, the signal is searched for.
 *  - What the device tells about itself (name, services, appearance) is kept in a table of 16 entries in the context.
 *    How an entry is laid out is not known, so its parts are searched for.
 *
 * Phones, watches and TVs nearby answer too. They are only counted: their names and addresses are never written.
 */

#include "ble_search.h"
#include "app_link.h"
#include "log.h"
#include "daemon_syscalls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SYS_KEXEC       11
#define SYS_SYNC        36
#define SYS_KQUEUE      362
#define SYS_KEVENT      363

#define BLE_FW          0x0900
#define BLE_CTX_OFF     0x2613DB0u
#define BLE_SCAN_OFF    0x5A8A50u
#define BLE_LOCK_OFF    0x5AFF70u
#define BLE_UNLOCK_OFF  0x5AFFF0u
#define BLE_CODE        0x100       // how far to look for the expected instructions
#define BLE_FEATURES    0x18        // in the context: answer of the chip to Read Local Supported Features
#define BLE_TABLE       0x22B58
#define BLE_ENTRIES     16
#define BLE_ENTRY       0x50

#define BLE_SEARCH_US   30000000ULL
#define BLE_READ_US     500000ULL
#define BLE_REQUEST_US  250000ULL
#define BLE_GUARD_US    3000000ULL  // a problem right after the end still counts
#define BLE_GAP_US      5000000ULL  // the console was in Rest Mode, or something blocked OneFamily
#define BLE_AFTER_US    2000000ULL  // after that, let the Bluetooth driver start first
#define BLE_DEVICES     64

#define BLE_PENDING     "/data/onefamily/ble_search.pending"
static const char *const REQUEST[2] = { "/data/onefamily/onefamily.blesearch", "/user/data/onefamily/onefamily.blesearch" };

// The first 32 bytes are answer data that the PS4 would send to others: a length and up to 31 bytes. All zero = nothing.
struct BleScan {
    uint8_t  answer[32];
    uint16_t interval, window;  // in 0.625 ms
    uint8_t  type;              // 1 = also ask for the name, 0xFF = stop
    uint8_t  own_address;       // 0 = the public one
};
_Static_assert(sizeof(struct BleScan) == 0x26, "size that the kernel copies");

enum { BLE_CHECK, BLE_SCAN, BLE_READ };

struct BleRequest {
    uint32_t what;
    const struct BleScan *scan;
    // Output
    uint32_t wrong;             // 1 = no context, 2 = other code
    int32_t  result;
    uint32_t state;             // 0x27 = idle, 0x28 = the normal search of the PS4 is running
    uint8_t  features[8];
    uint8_t  code[32];
    uint8_t  table[BLE_ENTRIES * BLE_ENTRY];
};

struct BleArgs {
    void *function;
    struct BleRequest *request;
};

struct BleDevice {
    uint64_t address;           // 48 bits
    int  signal;                // strongest, in dBm. 0 = not known
    uint8_t event[8];           // the first event without the address
    bool placed, random;        // the event says which kind of address it is
    bool data, hid, pad, other; // other = keyboard or mouse
    uint8_t address_at, text_at;
    char name[33];
    uint8_t entry[BLE_ENTRY];   // only of a controller, without the address
};

static BleSearchState s_state;
static struct BleDevice s_devices[BLE_DEVICES];
static int s_count, s_missed;
static uint32_t s_events, s_used;
static long s_table_error, s_read_error;
static char s_shape[17];                // the first event, without its values
static int s_fd = -1, s_queue = -1, s_stop_tries;
static bool s_scanning, s_no_requests;
static uint64_t s_end_us, s_read_us, s_stop_us, s_guard_us, s_last_us;
static struct BleRequest s_request;     // written from Ring 0

/* ---- Ring 0 ---- */

// push rbp, then a call of the lock and "mov edx, 0x26", the size of struct BleScan
static bool ble_code_expected(const volatile uint8_t *code) {
    bool lock = false, size = false;
    if (code[0] != 0x55) return false;
    for (uint32_t i = 1; i < BLE_CODE; ++i) {
        uint32_t value = code[i + 1] | (uint32_t)code[i + 2] << 8 | (uint32_t)code[i + 3] << 16 | (uint32_t)code[i + 4] << 24;
        if (code[i] == 0xE8 && BLE_SCAN_OFF + i + 5 + value == BLE_LOCK_OFF) lock = true;
        if (code[i] == 0xBA && value == sizeof(struct BleScan)) size = true;
    }
    return lock && size;
}

static int ble_kernel_work(uint8_t *base, const volatile uint8_t *context, struct BleRequest *r) {
    if (r->what == BLE_CHECK) {
        const volatile uint8_t *code = base + BLE_SCAN_OFF;
        for (uint32_t i = 0; i < sizeof(r->code); ++i) ((volatile uint8_t *)r->code)[i] = code[i];
        for (uint32_t i = 0; i < 8; ++i) ((volatile uint8_t *)r->features)[i] = context[BLE_FEATURES + i];
        r->state = *(const volatile uint32_t *)context;
        if (!ble_code_expected(code)) r->wrong = 2;
    } else if (r->what == BLE_SCAN) {
        int (*scan)(const void *) = (int (*)(const void *))(void *)(base + BLE_SCAN_OFF);
        r->result = scan(r->scan);
    } else {
        int (*lock)(void) = (int (*)(void))(void *)(base + BLE_LOCK_OFF);
        int (*unlock)(int) = (int (*)(int))(void *)(base + BLE_UNLOCK_OFF);
        int rc = lock();
        if (rc) return rc;
        for (uint32_t i = 0; i < sizeof(r->table); ++i) ((volatile uint8_t *)r->table)[i] = context[BLE_TABLE + i];
        unlock(0);
    }
    return 0;
}

static int ble_kernel(void *thread, struct BleArgs *args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request) return 22;
    const volatile uint8_t *context = *(const volatile uint8_t *volatile *)(base + BLE_CTX_OFF);
    if (((uint64_t)context >> 48) != 0xFFFF) {
        args->request->wrong = 1;
        return 0;
    }
    return ble_kernel_work((uint8_t *)base, context, args->request);
}

static long ble_call(uint32_t what, const struct BleScan *scan) {
    memset(&s_request, 0, sizeof(s_request)); // its pages must be there before Ring 0 writes to them
    s_request.what = what;
    s_request.scan = scan;
    return daemon_syscall(SYS_KEXEC, (long)ble_kernel, (long)&s_request, 0);
}

static long ble_scan(bool on) {
    static struct BleScan scan;
    memset(&scan, 0, sizeof(scan));
    scan.interval = 0xA0;   // 30 ms of every 100: the controllers that are connected need the rest
    scan.window = 0x30;
    scan.type = on ? 1 : 0xFF;
    long rc = ble_call(BLE_SCAN, &scan);
    return rc ? rc : s_request.wrong ? -1 : s_request.result;
}

/* ---- Files ---- */

static bool ble_exists(const char *path) {
    int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) return false;
    daemon_sys_close(fd);
    return true;
}

static bool ble_guard_write(void) {
    int fd = daemon_sys_open(BLE_PENDING, 0x0001 | 0x0200 | 0x0400 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
    if (fd < 0) return false;
    bool ok = daemon_sys_write(fd, "1\n", 2) == 2;
    daemon_sys_close(fd);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // this file and the log stay, even if the console stops
    return ok && ble_exists(BLE_PENDING);
}

// The request is deleted before anything else, so a crash can never repeat the search. False = no request
static bool ble_take_request(int *id, bool *start) {
    char text[32] = { 0 };
    int n = 0;
    for (int i = 0; i < 2 && n <= 0; ++i) {
        int fd = daemon_sys_open(REQUEST[i], 0 /* O_RDONLY */, 0);
        if (fd < 0) continue;
        n = daemon_sys_read(fd, text, sizeof(text) - 1);
        daemon_sys_close(fd);
    }
    if (n <= 0 || !strchr(text, '\n')) return false; // still being written
    for (int i = 0; i < 2; ++i) daemon_sys_unlink(REQUEST[i]);
    char *next = NULL;
    *id = (int)strtol(text, &next, 10);
    *start = strcmp(next, " start\n") == 0;
    if (*start) daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (!ble_exists(REQUEST[0]) && !ble_exists(REQUEST[1])) return true;
    daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the request cannot be deleted, no search until the next start of OneFamily");
    s_no_requests = true;
    *start = false;
    return true;
}

/* ---- What was found ---- */

static bool ble_contains(const char *text, const char *word) {
    size_t n = strlen(word);
    for (; *text; ++text) {
        size_t i = 0;
        while (i < n && text[i] && (text[i] | 0x20) == (word[i] | 0x20)) ++i;
        if (i == n) return true;
    }
    return false;
}

static bool ble_is_controller(const struct BleDevice *d) {
    static const char *const WORDS[] = { "controller", "gamepad", "joystick", "joy-con", "gamesir", "8bitdo" };
    for (size_t i = 0; i < sizeof(WORDS) / sizeof(WORDS[0]); ++i) if (ble_contains(d->name, WORDS[i])) return true;
    // Any other name can be the one of a person, so it is not shown. Without a name it may be a controller
    return d->hid && !d->other && (d->pad || !d->name[0]);
}

static struct BleDevice *ble_device(uint64_t address) {
    for (int i = 0; i < s_count; ++i) if (s_devices[i].address == address) return &s_devices[i];
    if (s_count == BLE_DEVICES) {
        s_missed++;
        return NULL;
    }
    struct BleDevice *d = &s_devices[s_count++];
    memset(d, 0, sizeof(*d));
    d->address = address;
    return d;
}

static void ble_event(const uint8_t *event) {
    uint64_t address = 0;
    for (unsigned i = 0; i < 6; ++i) address |= (uint64_t)event[8 + i] << (8 * i);
    // Event 0x10 is only for Low Energy. Event 0x01 is also for normal Bluetooth, where the last two bytes are 0
    const bool placed = (event[14] == 1 || event[14] == 3) && event[15] == 0;
    if ((event[0] != 0x10 && event[0] != 0x01) || (event[0] == 0x01 && !placed)) return;
    if (!s_events++) {
        for (int i = 0; i < 16; ++i) s_shape[i] = !event[i] ? '0' : event[i] >= 0x9C && event[i] <= 0xEC ? 's' : 'x';
    }
    if (!address) return;
    struct BleDevice *d = ble_device(address);
    if (!d) return;
    if (!d->event[0]) memcpy(d->event, event, sizeof(d->event));
    if (placed) {
        d->placed = true;
        d->random = event[14] == 3;
    }
    // Where the signal is, is not known: it is the only byte that can be one, from -100 to -20 dBm
    int signal = 0, places = 0;
    for (int i = 1; i < 16; ++i) {
        if ((i >= 8 && i < 14) || event[i] < 0x9C || event[i] > 0xEC) continue;
        signal = (int8_t)event[i];
        places++;
    }
    if (places == 1 && (!d->signal || signal > d->signal)) d->signal = signal;
}

static bool ble_same(const uint8_t *at, uint64_t address, bool reversed) {
    for (int i = 0; i < 6; ++i) if (at[i] != (uint8_t)(address >> 8 * (reversed ? 5 - i : i))) return false;
    return true;
}

// One entry of the table. Everything is looked for between the bytes that are not the address
static void ble_entry(struct BleDevice *d, const uint8_t *source, int address_at) {
    uint8_t entry[BLE_ENTRY];
    bool hidden[BLE_ENTRY] = { false };
    memcpy(entry, source, sizeof(entry));
    for (int i = 0; i + 6 <= BLE_ENTRY; ++i) {
        if (ble_same(source + i, d->address, false) || ble_same(source + i, d->address, true)) memset(hidden + i, 1, 6);
    }
    for (int i = 0; i < BLE_ENTRY; ++i) if (hidden[i]) entry[i] = 0;

    int best = 0, best_at = 0;
    for (int i = 0, run = 0; i < BLE_ENTRY; ++i) {
        run = entry[i] >= 0x20 && entry[i] < 0x7F ? run + 1 : 0;
        if (run > best) { best = run; best_at = i + 1 - run; }
    }
    if (best > (int)sizeof(d->name) - 1) best = (int)sizeof(d->name) - 1;
    if (best >= 4 && best >= (int)strlen(d->name)) {
        memcpy(d->name, entry + best_at, (size_t)best);
        d->name[best] = 0;
        d->text_at = (uint8_t)best_at;
    }
    for (int i = 0; i + 2 <= BLE_ENTRY; ++i) {
        uint16_t value = (uint16_t)(entry[i] | entry[i + 1] << 8);
        if (value == 0x1812) d->hid = true;                     // service: input device
        if (value == 0x03C3 || value == 0x03C4) d->pad = true;  // appearance: joystick, gamepad
        if (value == 0x03C1 || value == 0x03C2) d->other = true; // keyboard, mouse
    }
    d->data = true;
    d->address_at = (uint8_t)address_at;
    if (ble_is_controller(d)) memcpy(d->entry, entry, sizeof(entry));
}

static void ble_read_table(void) {
    long rc = ble_call(BLE_READ, NULL);
    s_table_error = rc ? rc : s_request.wrong ? -1 : 0;
    if (s_table_error) return;
    s_used = 0;
    for (int e = 0; e < BLE_ENTRIES; ++e) {
        const uint8_t *entry = s_request.table + e * BLE_ENTRY;
        bool used = false;
        for (int i = 0; i < BLE_ENTRY && !used; ++i) used = entry[i] != 0;
        s_used += used;
        for (int n = 0; n < s_count && used; ++n) {
            for (int i = 0; i + 6 <= BLE_ENTRY; ++i) {
                if (!ble_same(entry + i, s_devices[n].address, false) && !ble_same(entry + i, s_devices[n].address, true)) continue;
                ble_entry(&s_devices[n], entry, i);
                used = false; // next entry
                break;
            }
        }
    }
    memset(s_request.table, 0, sizeof(s_request.table));
}

static void ble_publish(void) {
    s_state.count = 0;
    int controllers = 0;
    for (int i = 0; i < s_count; ++i) {
        const struct BleDevice *d = &s_devices[i];
        if (!ble_is_controller(d)) continue;
        controllers++;
        if (s_state.count == BLE_PADS) continue;
        bool own_name = d->name[0] != 0;
        s_state.pads[s_state.count].name = own_name ? d->name : "";
        s_state.pads[s_state.count].signal = !d->signal ? 0 : d->signal > -60 ? 3 : d->signal > -78 ? 2 : 1;
        s_state.count++;
    }
    s_state.others = s_count - controllers;
}

static void ble_log_result(void) {
    int controllers = s_count - s_state.others, data = 0;
    for (int i = 0; i < s_count; ++i) data += s_devices[i].data;
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: %d controllers, %d other devices, %u reports, details of %d devices, %u of %d entries used%s",
               controllers, s_state.others, s_events, data, s_used, BLE_ENTRIES, s_missed ? ", more devices than it can count" : "");
    // For a search that finds less than it should: what was missing, without the values
    if (s_events) daemon_log(LOG_LEVEL_INFO, "  first event: %s (0 = zero, s = can be the signal, x = other)", s_shape);
    if (s_table_error || s_read_error) daemon_log(LOG_LEVEL_WARN, "Bluetooth search: reading failed, table %ld, events %ld", s_table_error, s_read_error);
    int shapes = 0;
    for (int i = 0; i < s_count; ++i) {
        const struct BleDevice *d = &s_devices[i];
        char hex[2 * BLE_ENTRY + 1] = "", event[17];
        for (int b = 0; b < 8; ++b) snprintf(event + 2 * b, 3, d->placed ? "%02X" : "..", d->event[b]);
        if (ble_is_controller(d)) {
            for (int b = 0; b < BLE_ENTRY; ++b) snprintf(hex + 2 * b, 3, "%02X", d->entry[b]);
            daemon_log(LOG_LEVEL_INFO, "  controller: %s, signal %d, %s address, event %s, address at +0x%02X, details %s", d->name[0] ? d->name : "no name",
                       d->signal, !d->placed ? "unknown" : d->random ? "random" : "public", event, d->address_at, hex);
        } else if (d->data && shapes++ < BLE_ENTRIES) {
            // Nothing that says whose device it is, only where the kernel keeps the parts
            daemon_log(LOG_LEVEL_INFO, "  other device: address at +0x%02X, text at +0x%02X, %d characters, input device: %s",
                       d->address_at, d->text_at, (int)strlen(d->name), d->hid ? "yes" : "no");
        }
    }
    if (s_events && !data) daemon_log(LOG_LEVEL_INFO, "  the details are not where they were expected");
}

/* ---- Search ---- */

static void ble_close(void) {
    if (s_queue >= 0) daemon_sys_close(s_queue);
    if (s_fd >= 0) daemon_sys_close(s_fd);
    s_queue = s_fd = -1;
}

// A second /dev/bt only for these events: the queue of the DualSense is not filled with them
static bool ble_listen(void) {
    struct {
        uint64_t ident;
        short    filter;
        uint16_t flags;
        uint32_t fflags;
        long     data;
        void    *udata;
    } change = { 0, -1 /* EVFILT_READ */, 1 /* EV_ADD */, 0, 0, NULL };
    uint64_t mask = 1UL << 0x01 | 1UL << 0x10;
    s_fd = daemon_sys_open("/dev/bt", 2 /* O_RDWR */, 0);
    if (s_fd < 0) return false;
    s_queue = (int)daemon_syscall(SYS_KQUEUE, 0, 0, 0);
    change.ident = (uint64_t)s_fd;
    if (s_queue >= 0 && daemon_sys_call6(SYS_KEVENT, s_queue, (long)&change, 1, 0, 0, 0) == 0 &&
        daemon_sys_write(s_fd, &mask, sizeof(mask)) == (int)sizeof(mask)) return true;
    ble_close();
    return false;
}

static void ble_read_events(void) {
    for (int n = 0; n < 16; ++n) {
        struct { long seconds, nanoseconds; } timeout = { 0, 0 };
        uint8_t event[32], buffer[256];
        if (daemon_sys_call6(SYS_KEVENT, s_queue, 0, 0, (long)event, 1, (long)&timeout) <= 0) return;
        int count = daemon_sys_read(s_fd, buffer, sizeof(buffer));
        if (count < 0 && count != -35 /* -EAGAIN */ && count != -4 /* -EINTR */) s_read_error = count;
        if (count <= 0) return;
        for (int pos = 0; pos + 16 <= count; pos += 16) ble_event(buffer + pos);
    }
}

static void ble_try_stop(uint64_t now_us) {
    long rc = ble_scan(false);
    s_scanning = rc != 0 && ++s_stop_tries < 5;
    s_stop_us = now_us + 1000000ULL;
    if (rc) daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the kernel did not end it (%ld)%s", rc, s_scanning ? ", trying again" : "");
    else daemon_log(LOG_LEVEL_INFO, "Bluetooth search: ended");
}

static void ble_finish(uint64_t now_us, bool now) {
    s_stop_tries = 0;
    if (now) {
        ble_read_events();
        ble_read_table();
        ble_try_stop(now_us);
    } else {
        s_stop_us = now_us + BLE_AFTER_US;
    }
    ble_close();
    s_guard_us = now_us + BLE_GUARD_US;
    s_state.state = BLE_DONE;
    s_state.seconds = 0;
    ble_publish();
    ble_log_result();
}

static int ble_start(uint64_t now_us) {
    AppLinkBluetooth bt;
    memset(&bt, 0, sizeof(bt));
    bt_driver_app_state(&bt);
    if (bt.fw_bcd != BLE_FW) {
        daemon_log(LOG_LEVEL_INFO, "Bluetooth search: not known on FW 0x%04X, nothing was changed", bt.fw_bcd);
        return BLE_FIRMWARE;
    }
    if (s_scanning) return BLE_FAILED; // the last one has not ended

    long rc = ble_call(BLE_CHECK, NULL);
    const uint8_t *f = s_request.features;
    if (rc != 0 || s_request.wrong) {
        char hex[2 * sizeof(s_request.code) + 1];
        for (size_t i = 0; i < sizeof(s_request.code); ++i) snprintf(hex + 2 * i, 3, "%02X", s_request.code[i]);
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the kernel is not as expected (%ld, %u), nothing was called. Code: %s", rc, s_request.wrong, hex);
        return BLE_OTHER_CODE;
    }
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: state 0x%X, features %02X %02X %02X %02X %02X %02X %02X %02X", s_request.state,
               f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
    // Every chip that can drive a DualShock 4 has the first ones, so the 8 bytes are the features
    if ((f[0] & 0x27) != 0x27 || !(f[4] & 0x40)) return BLE_NO_CHIP;

    if (!ble_listen()) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: /dev/bt cannot be read, not started");
        return BLE_FAILED;
    }
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: starting, 30 s");
    if (!ble_guard_write()) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the crash guard cannot be written, not started");
        daemon_sys_unlink(BLE_PENDING);
        ble_close();
        return BLE_FAILED;
    }
    s_guard_us = ~0ULL;
    rc = ble_scan(true);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the kernel refused it (%ld)", rc);
        s_guard_us = now_us + BLE_GUARD_US;
        ble_close();
        return BLE_FAILED;
    }
    s_scanning = true;
    s_end_us = now_us + BLE_SEARCH_US;
    s_read_us = now_us + BLE_READ_US;
    return BLE_SEARCHING;
}

void ble_search_poll(uint64_t now_us) {
    static uint64_t s_next_us = 0;
    static bool s_checked = false;
    if (!s_checked) {
        s_checked = true;
        for (int i = 0; i < 2; ++i) daemon_sys_unlink(REQUEST[i]); // from before this start
        s_state.stopped = ble_exists(BLE_PENDING);
        if (s_state.stopped) {
            daemon_sys_unlink(BLE_PENDING);
            daemon_log(LOG_LEVEL_WARN, "Bluetooth search: OneFamily or the console stopped during the last one");
        }
    }

    // Rest Mode ends the search, but it is not the only reason for a long pause. To end it twice does no harm
    if (s_last_us && now_us - s_last_us > BLE_GAP_US) {
        if (s_state.state == BLE_SEARCHING) ble_finish(now_us, false);
        s_stop_us = now_us + BLE_AFTER_US;
    }
    s_last_us = now_us;

    if (s_state.state == BLE_SEARCHING) {
        ble_read_events();
        if (now_us >= s_read_us) {
            s_read_us = now_us + BLE_READ_US;
            ble_read_table();
            ble_publish();
        }
        s_state.seconds = now_us < s_end_us ? (int)((s_end_us - now_us + 999999ULL) / 1000000ULL) : 0;
        if (now_us >= s_end_us) ble_finish(now_us, true);
    } else if (s_scanning && now_us >= s_stop_us) {
        ble_try_stop(now_us);
    }
    if (s_guard_us && now_us >= s_guard_us && !s_scanning) {
        s_guard_us = 0;
        daemon_sys_unlink(BLE_PENDING);
    }

    if (now_us < s_next_us || s_no_requests) return;
    s_next_us = now_us + BLE_REQUEST_US;
    int id;
    bool start;
    if (!ble_take_request(&id, &start)) return;
    if (!start) {
        if (s_state.state == BLE_SEARCHING) ble_finish(now_us, true);
        return;
    }
    if (s_state.state == BLE_SEARCHING) {
        s_state.id = id; // it is already running
        return;
    }
    s_count = s_missed = 0;
    s_events = s_used = 0;
    s_table_error = s_read_error = 0;
    memset(s_shape, 0, sizeof(s_shape));
    ble_publish();
    s_state.stopped = false;
    s_state.state = ble_start(now_us);
    s_state.seconds = s_state.state == BLE_SEARCHING ? (int)(BLE_SEARCH_US / 1000000ULL) : 0;
    s_state.id = id;
}

void ble_search_shutdown(void) {
    if (s_state.state == BLE_SEARCHING) ble_finish(s_last_us, true);
    if (s_guard_us && !s_scanning) daemon_sys_unlink(BLE_PENDING);
    s_guard_us = 0;
}

void ble_search_app_state(BleSearchState *state) {
    *state = s_state;
}
