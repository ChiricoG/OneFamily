/*
 * Search for Bluetooth Low Energy controllers, from FW 9.00 and only when the Companion App asks for it.
 *
 * The kernel can already do it, but no known part of the PS4 uses it. From the analysis of FW 9.00 by @MaCHeaMaRoBi
 * (Issue #154):
 *  - 0x5A8A50 takes a pointer to struct BleScan and turns the search on, or off when the type is 0xFF. It takes the lock
 *    of the Bluetooth driver itself. Nothing else ends the search, so OneFamily always has to.
 *  - Every advertisement is event 0x10 of /dev/bt: address and signal. Bit 48 of the address = Low Energy. The order of
 *    the bytes was not seen: the address is expected where the other events have it, the signal is searched for.
 *  - What the device tells about itself (name, services, appearance) is kept as it arrived in a table of 16 entries in
 *    the context, see struct BleEntry. The table is never emptied. When it is full, a new device takes the place of the
 *    oldest one, so it has to be read often.
 *
 * On other firmwares the function is searched by what it does, see ble_find(). The code of the driver is the same as far
 * as it was compared (FW 9.00 and 12.50, Issue #120), only moved. If anything is different, nothing is called.
 *
 * Phones, watches and TVs nearby answer too. They are only counted: their names and addresses are never written.
 */

#include "ble_search.h"
#include "app_link.h"
#include "bt_driver.h"
#include "log.h"
#include "daemon_syscalls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SYS_KEXEC       11
#define SYS_SYNC        36
#define SYS_KQUEUE      362
#define SYS_KEVENT      363

#define BLE_FW          0x0900      // the places below are of this firmware, used on a console
#define BLE_SCAN_OFF    0x5A8A50u
#define BLE_LOCK_OFF    0x5AFF70u
#define BLE_UNLOCK      0x80        // the unlock function is this far after the lock on all known firmwares
#define BLE_CODE        0x100       // how far to look for the expected instructions
#define BLE_FUNCTION    0x1A0       // size of the function
#define BLE_FEATURES    0x18        // in the context: answer of the chip to Read Local Supported Features
#define BLE_TABLE       0x22B58
#define BLE_ENTRIES     16
#define BLE_ENTRY       0x50
#define BLE_TABLE_SIZE  (BLE_ENTRIES * BLE_ENTRY + 4) // after the entries: number of the one that is written next
#define BLE_AROUND      0x800       // on other firmwares the table is searched this far before and after its place
#define BLE_WINDOW      (BLE_TABLE_SIZE + 2 * BLE_AROUND)

#define BLE_SEARCH_US   30000000ULL
#define BLE_READ_US     100000ULL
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

struct BleEntry {
    uint64_t address;           // with bit 48, and bit 49 for a random one. 0 = empty
    uint8_t  type, unused;
    uint8_t  length;            // of the data, up to 31
    uint8_t  data[31];          // parts: length, type, value
    uint8_t  answer_length;     // the same for the scan response
    uint8_t  answer[31];
    uint8_t  padding[6];
};
_Static_assert(sizeof(struct BleEntry) == BLE_ENTRY, "size of an entry");

enum { BLE_CHECK, BLE_SCAN, BLE_READ };

struct BleRequest {
    uint32_t what;
    const struct BleScan *scan;
    uint32_t context, function, lock;   // places in the kernel
    uint32_t table_at, table_size;      // in the context
    // Output
    uint32_t wrong;             // 1 = no context, 2 = other code
    int32_t  result;
    uint32_t state;             // 0x27 = idle, 0x28 = the normal search of the PS4 is running
    uint8_t  features[8];
    uint8_t  code[32];
    uint8_t  table[BLE_WINDOW];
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
    uint8_t length, answer_length;
    char name[33];
    uint8_t entry[BLE_ENTRY];   // only of a controller, without the address
};

static struct { uint32_t firmware, context, function, lock; } s_places; // of this console, firmware 0 = not searched yet
static uint32_t s_table;                // where the table is in the context, 0 = not found yet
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
static bool ble_code_expected(const volatile uint8_t *code, uint32_t function, uint32_t lock_off) {
    bool lock = false, size = false;
    if (code[0] != 0x55) return false;
    for (uint32_t i = 1; i < BLE_CODE; ++i) {
        uint32_t value = code[i + 1] | (uint32_t)code[i + 2] << 8 | (uint32_t)code[i + 3] << 16 | (uint32_t)code[i + 4] << 24;
        if (code[i] == 0xE8 && function + i + 5 + value == lock_off) lock = true;
        if (code[i] == 0xBA && value == sizeof(struct BleScan)) size = true;
    }
    return lock && size;
}

static int ble_kernel_work(uint8_t *base, const volatile uint8_t *context, struct BleRequest *r) {
    if (r->what == BLE_CHECK) {
        const volatile uint8_t *code = base + r->function;
        for (uint32_t i = 0; i < sizeof(r->code); ++i) ((volatile uint8_t *)r->code)[i] = code[i];
        for (uint32_t i = 0; i < 8; ++i) ((volatile uint8_t *)r->features)[i] = context[BLE_FEATURES + i];
        r->state = *(const volatile uint32_t *)context;
        if (!ble_code_expected(code, r->function, r->lock)) r->wrong = 2;
    } else if (r->what == BLE_SCAN) {
        int (*scan)(const void *) = (int (*)(const void *))(void *)(base + r->function);
        r->result = scan(r->scan);
    } else {
        int (*lock)(void) = (int (*)(void))(void *)(base + r->lock);
        int (*unlock)(int) = (int (*)(int))(void *)(base + r->lock + BLE_UNLOCK);
        int rc = lock();
        if (rc) return rc;
        for (uint32_t i = 0; i < r->table_size && i < sizeof(r->table); ++i) ((volatile uint8_t *)r->table)[i] = context[r->table_at + i];
        unlock(0);
    }
    return 0;
}

static int ble_kernel(void *thread, struct BleArgs *args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request ||
        !args->request->context || !args->request->function || !args->request->lock) return 22;
    const volatile uint8_t *context = *(const volatile uint8_t *volatile *)(base + args->request->context);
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
    s_request.context = s_places.context;
    s_request.function = s_places.function;
    s_request.lock = s_places.lock;
    // On FW 9.00 the place of the table is known, on the others there is some space around it
    bool exact = s_places.firmware == BLE_FW;
    s_request.table_at = exact ? BLE_TABLE : BLE_TABLE - BLE_AROUND;
    s_request.table_size = exact ? BLE_TABLE_SIZE : BLE_WINDOW;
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

/* ---- Places in the kernel ---- */

static uint32_t ble_u32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// "mov esi, command" near the place where it is on FW 9.00. 0 = not there, or more than once
static uint32_t ble_command(const uint8_t *code, uint32_t want, uint32_t command) {
    uint32_t found = 0;
    for (uint32_t i = want - 0x20; i <= want + 0x20; ++i) {
        if (code[i] != 0xBE || ble_u32(code + i + 1) != command) continue;
        if (found) return 0;
        found = i;
    }
    return found;
}

// Place that a call or a jump at this byte goes to, 0 = it is another instruction, or goes out of the driver
static uint32_t ble_target(const uint8_t *code, uint32_t i, uint32_t function, bool jump) {
    if (code[i] != 0xE8 && !(jump && code[i] == 0xE9)) return 0;
    uint32_t target = function + i + 5 + ble_u32(code + i + 1);
    return target >= BT_CODE_START && target < BT_CODE_END ? target : 0;
}

// Is this the function that turns the search on? "at" is the command 0x200B in it. Returns its start, 0 = no
static uint32_t ble_match(uint32_t at, uint32_t known_lock, uint32_t *lock) {
    enum { PARAMETERS = 0x149, BEFORE = 0x180 }; // on FW 9.00 0x200B is this far from the start
    uint8_t block[BEFORE + BLE_FUNCTION + 8];
    if (at < BT_CODE_START + BEFORE || !bt_driver_kernel_code(at - BEFORE, block, sizeof(block))) return 0;

    // The function starts with push rbp / mov rbp, rsp, at a multiple of 16
    uint32_t start = 0;
    for (uint32_t i = 0; i <= BEFORE - PARAMETERS + 0x20; ++i) {
        if (((at - BEFORE + i) & 15) || memcmp(block + i, "\x55\x48\x89\xE5", 4) != 0) continue;
        start = at - BEFORE + i; // the last one: nearest to the commands
    }
    if (!start) return 0;
    const uint8_t *code = block + (start - (at - BEFORE));

    // It turns the search off (0x200C), sets the answer data (0x2009) and the parameters (0x200B), and turns it on
    // (0x200C). It copies 0x26 bytes before all that.
    uint32_t off = ble_command(code, 0xEA, 0x200C), answer = ble_command(code, 0x10F, 0x2009);
    uint32_t parameters = at - start, on = ble_command(code, 0x16C, 0x200C), size = 0;
    for (uint32_t i = 4; i < off; ++i) if (code[i] == 0xBA && ble_u32(code + i + 1) == sizeof(struct BleScan)) size = i;
    if (!off || !answer || !on || !size || off >= answer || answer >= parameters || parameters >= on) return 0;

    // It takes the lock and gives it back: two functions that are always this far from each other
    *lock = 0;
    for (uint32_t i = 4; i < BLE_CODE; ++i) {
        uint32_t target = ble_target(code, i, start, false);
        if (!target || target == *lock || (known_lock && target != known_lock)) continue;
        bool unlocked = false;
        for (uint32_t j = i + 5; j < BLE_FUNCTION && !unlocked; ++j) unlocked = ble_target(code, j, start, true) == target + BLE_UNLOCK;
        if (!unlocked) continue;
        if (*lock) return 0;
        *lock = target;
    }
    if (!*lock) return 0;
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: function 0x%06X, lock 0x%06X, size +0x%X, commands +0x%X +0x%X +0x%X +0x%X",
               start, *lock, size, off, answer, parameters, on);
    return start;
}

// Searches the function in the code of the Bluetooth driver. It only reads, and only one place may match
static uint32_t ble_find(uint32_t known_lock, uint32_t *lock) {
    static uint8_t block[4096];
    uint32_t function = 0, commands = 0, matches = 0, unread = 0;
    for (uint32_t at = BT_CODE_START; at < BT_CODE_END; at += sizeof(block) - 4) {
        uint32_t size = BT_CODE_END - at < sizeof(block) ? BT_CODE_END - at : (uint32_t)sizeof(block);
        if (!bt_driver_kernel_code(at, block, size)) {
            unread++;
            continue;
        }
        for (uint32_t i = 0; i + 5 <= size; ++i) {
            if (block[i] != 0xBE || ble_u32(block + i + 1) != 0x200B) continue;
            commands++;
            uint32_t this_lock = 0, start = ble_match(at + i, known_lock, &this_lock);
            if (!start) continue;
            matches++;
            function = start;
            *lock = this_lock;
        }
    }
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: %u functions match, %u uses of the command%s", matches, commands,
               unread ? ", a part of the kernel could not be read" : "");
    return matches == 1 && !unread ? function : 0;
}

// Only once: the kernel does not change. False = something is not known
static bool ble_places(uint32_t firmware) {
    if (s_places.firmware != firmware) {
        uint32_t context, known_lock, lock = 0;
        bt_driver_kernel_places(&context, &known_lock);
        if (!context) {
            daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the Bluetooth driver of FW 0x%04X was not found", firmware);
            return false;
        }
        uint32_t function = ble_find(known_lock, &lock);
        if (firmware == BLE_FW) { // known: it shows if the search can be trusted
            bool same = function == BLE_SCAN_OFF && lock == BLE_LOCK_OFF;
            daemon_log(same ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "Bluetooth search: %s the known place", same ? "this is" : "the result is not");
            function = BLE_SCAN_OFF;
            lock = BLE_LOCK_OFF;
        }
        s_places.firmware = firmware;
        s_places.context = context;
        s_places.function = function;
        s_places.lock = lock;
    }
    return s_places.function != 0;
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

// The parts that a device sends: name, services and appearance, as in the Bluetooth standard
static void ble_parts(struct BleDevice *d, const uint8_t *data, int length) {
    for (int at = 0; at + 1 < length && data[at] && at + 1 + data[at] <= length; at += 1 + data[at]) {
        const uint8_t type = data[at + 1], *value = data + at + 2;
        const int size = data[at] - 1;
        if ((type == 0x08 || type == 0x09) && size >= (int)strlen(d->name)) { // short and complete name
            int n = 0;
            for (; n < size && n < (int)sizeof(d->name) - 1 && value[n]; ++n) d->name[n] = value[n] >= 0x20 && value[n] < 0x7F ? (char)value[n] : '?';
            d->name[n] = 0;
        } else if (type == 0x02 || type == 0x03) {
            for (int i = 0; i + 2 <= size; i += 2) if (value[i] == 0x12 && value[i + 1] == 0x18) d->hid = true; // input device
        } else if (type == 0x19 && size == 2) {
            uint16_t appearance = (uint16_t)(value[0] | value[1] << 8);
            if (appearance == 0x03C3 || appearance == 0x03C4) d->pad = true;   // joystick, gamepad
            if (appearance == 0x03C1 || appearance == 0x03C2) d->other = true; // keyboard, mouse
        }
    }
}

static void ble_entry(struct BleDevice *d, const struct BleEntry *e) {
    ble_parts(d, e->data, e->length);
    ble_parts(d, e->answer, e->answer_length);
    d->data = true;
    d->length = e->length;
    d->answer_length = e->answer_length;
    if (!ble_is_controller(d)) return;
    const uint8_t *source = (const uint8_t *)e;
    memcpy(d->entry, source, sizeof(d->entry));
    for (int i = 0; i + 6 <= BLE_ENTRY; ++i) {
        if (ble_same(source + i, d->address, false) || ble_same(source + i, d->address, true)) memset(d->entry + i, 0, 6);
    }
}

// Is the table here? Its entries are filled from the first one, and all of them have an address and lengths that can be
static bool ble_is_table(const uint8_t *at) {
    const uint32_t next = ble_u32(at + BLE_ENTRIES * BLE_ENTRY);
    uint32_t used = 0;
    bool ordered = true, received = false;
    if (next >= BLE_ENTRIES) return false;
    for (uint32_t i = 0; i < BLE_ENTRIES; ++i) {
        struct BleEntry e;
        memcpy(&e, at + i * BLE_ENTRY, sizeof(e));
        if (!e.address) continue;
        uint64_t kind = e.address >> 48;
        if ((kind != 1 && kind != 3) || e.length > sizeof(e.data) || e.answer_length > sizeof(e.answer)) return false;
        if (used++ != i) ordered = false;
        for (int n = 0; n < s_count && !received; ++n) received = (e.address & 0xFFFFFFFFFFFFULL) == s_devices[n].address;
    }
    return received && (used == BLE_ENTRIES || (ordered && used == next));
}

// On other firmwares: at the place of FW 9.00, or at the only other one that it can be. 0 = not found
static uint32_t ble_find_table(const uint8_t *window) {
    uint32_t found = 0, count = 0;
    if (ble_is_table(window + BLE_AROUND)) return BLE_TABLE;
    for (uint32_t at = 0; at + BLE_TABLE_SIZE <= BLE_WINDOW; at += 8) {
        if (!ble_is_table(window + at)) continue;
        found = BLE_TABLE - BLE_AROUND + at;
        count++;
    }
    return count == 1 ? found : 0;
}

static void ble_read_table(void) {
    long rc = ble_call(BLE_READ, NULL);
    s_table_error = rc ? rc : s_request.wrong ? -1 : 0;
    if (s_table_error) return;
    s_used = 0;
    uint32_t table = s_places.firmware == BLE_FW ? BLE_TABLE : ble_find_table(s_request.table);
    if (table) s_table = table;
    for (uint32_t i = 0; table && i < BLE_ENTRIES; ++i) {
        struct BleEntry e;
        memcpy(&e, s_request.table + (table - s_request.table_at) + i * BLE_ENTRY, sizeof(e));
        if (!e.address || e.length > sizeof(e.data) || e.answer_length > sizeof(e.answer)) continue;
        s_used++;
        for (int n = 0; n < s_count; ++n) if (s_devices[n].address == (e.address & 0xFFFFFFFFFFFFULL)) ble_entry(&s_devices[n], &e);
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
            daemon_log(LOG_LEVEL_INFO, "  controller: %s, signal %d, %s address, event %s, details %s", d->name[0] ? d->name : "no name",
                       d->signal, !d->placed ? "unknown" : d->random ? "random" : "public", event, hex);
        } else if (d->data && shapes++ < BLE_ENTRIES) {
            // Nothing that says whose device it is
            daemon_log(LOG_LEVEL_INFO, "  other device: %d and %d bytes, name of %d characters, input device: %s",
                       d->length, d->answer_length, (int)strlen(d->name), d->hid ? "yes" : "no");
        }
    }
    if (s_table) daemon_log(LOG_LEVEL_INFO, "  table at +0x%X%s", s_table, s_table == BLE_TABLE ? "" : ", not the place of FW 9.00");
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

// Everything before the search: it only reads
static int ble_prepare(uint32_t firmware) {
    if (!ble_places(firmware)) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: not possible on this console, nothing was called");
        return BLE_OTHER_CODE;
    }
    long rc = ble_call(BLE_CHECK, NULL);
    const uint8_t *f = s_request.features;
    if (rc != 0 || s_request.wrong) {
        char hex[2 * sizeof(s_request.code) + 1];
        for (size_t i = 0; i < sizeof(s_request.code); ++i) snprintf(hex + 2 * i, 3, "%02X", s_request.code[i]);
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the kernel is not as expected (%ld, %u), nothing was called. Code: %s", rc, s_request.wrong, hex);
        return BLE_OTHER_CODE;
    }
    // Every chip that can drive a DualShock 4 has the first ones: if not, these are not the features. They are not shown
    if ((f[0] & 0x27) != 0x27 || !(f[3] & 0x06) || !(f[6] & 0x08)) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the features of the chip are not where they were expected, nothing was called");
        return BLE_OTHER_CODE;
    }
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: state 0x%X, features %02X %02X %02X %02X %02X %02X %02X %02X", s_request.state,
               f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
    if (!(f[4] & 0x40)) return BLE_NO_CHIP;

    if (!ble_listen()) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: /dev/bt cannot be read, not started");
        return BLE_FAILED;
    }
    return BLE_SEARCHING;
}

static int ble_start(uint64_t now_us) {
    AppLinkBluetooth bt;
    memset(&bt, 0, sizeof(bt));
    bt_driver_app_state(&bt);
    if (bt.fw_bcd < BLE_FW) {
        daemon_log(LOG_LEVEL_INFO, "Bluetooth search: not on FW 0x%04X, nothing was changed", bt.fw_bcd);
        return BLE_FIRMWARE;
    }
    if (s_scanning) return BLE_FAILED; // the last one has not ended
    if (!ble_guard_write()) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the crash guard cannot be written, not started");
        daemon_sys_unlink(BLE_PENDING);
        return BLE_FAILED;
    }
    int state = ble_prepare(bt.fw_bcd);
    if (state != BLE_SEARCHING) {
        daemon_sys_unlink(BLE_PENDING);
        s_guard_us = 0;
        return state;
    }
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: starting, 30 s");
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    s_guard_us = ~0ULL;
    long rc = ble_scan(true);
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
    s_events = s_used = s_table = 0;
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
