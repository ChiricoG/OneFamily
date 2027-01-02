/*
 * Search for Bluetooth Low Energy controllers and connection of the Xbox ones, only when the Companion App asks for it.
 * From FW 9.00 on, and below it only if bt_driver.c has found the same parts in the kernel: there the context is read with
 * copyout(), which returns an error instead of stopping the console.
 *
 * The normal Bluetooth driver of the PS4 can do both. From the analysis of FW 9.00 by @MaCHeaMaRoBi (Issue #154):
 *  - Commands of /dev/bt: 0x20046204 starts the search that the PS4 settings use, which also finds Low Energy devices,
 *    0x20046205 ends it. 0x8008620A connects an address and pairs it, 0x8008620B disconnects it, 0x80086202 forgets it.
 *  - Every advertisement is event 0x10: byte 1 = signal, bytes 8 to 15 = address. Bit 48 of the address = Low Energy,
 *    bit 49 = a random one. The driver connects only public addresses.
 *  - What the device tells about itself (name, services, appearance) is kept as it arrived in a table of 16 entries in
 *    the context, see struct BleEntry. The table is never emptied. When it is full, a new device takes the place of the
 *    oldest one, so it has to be read often. No command gives it to a program: OneFamily reads it from the kernel.
 *  - A connection ends with event 0x05. Byte 1 = 0: paired, the model is accepted. Otherwise bytes 4 to 7 = the error.
 *    Then event 0x0E: the keys are saved, and the PS4 connects this controller by itself from now on.
 * The kernel accepts the model only while bt_driver.c has the brand "Xbox Series" turned on. The buttons arrive there.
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
#define SYS_IOCTL       54
#define SYS_SYNC        36
#define SYS_KQUEUE      362
#define SYS_KEVENT      363

#define BLE_FW          0x0900      // the places below are of this firmware, used on a console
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

#define BT_SEARCH       0x20046204UL
#define BT_SEARCH_END   0x20046205UL
#define BT_FORGET       0x80086202UL
#define BT_CONNECT      0x8008620AUL
#define BT_DISCONNECT   0x8008620BUL
#define BT_BUSY         0x802F0204u // the driver is doing something else
#define BT_KNOWN        0x802F0203u // it is already in the list of the PS4
#define BT_LIST_FULL    0x802F0209u
#define BT_NO_LINK      0x802F020Du
#define BT_TOO_MANY     0x802F3401u
#define BT_OTHER_MODEL  0x802F3403u
#define BLE_BIT         (1ULL << 48)

#define LINK_READY_US   10000000ULL // for the brand to be turned on, and for the driver to be free
#define LINK_ANSWER_US  30000000ULL // the driver gives up after 15 s if the controller does not answer
#define LINK_SAVE_US    5000000ULL
#define LINK_BUTTON_US  60000000ULL

#define BLE_PENDING     "/data/onefamily/ble_search.pending"
static const char *const REQUEST[2] = { "/data/onefamily/onefamily.blesearch", "/user/data/onefamily/onefamily.blesearch" };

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

enum { BLE_CHECK, BLE_READ };

struct BleRequest {
    uint32_t what;
    uint32_t context;           // place in the kernel
    uint32_t copyout;           // below 9.00: place of the function that copies memory, 0 = read directly
    uint32_t table_at, table_size;      // in the context
    // Output
    uint32_t wrong;             // 1 = no context
    uint32_t state;             // 0x27 = idle, 0x28 = the normal search of the PS4 is running
    uint8_t  features[8];
    uint8_t  table[BLE_WINDOW];
};

struct BleArgs {
    void *function;
    struct BleRequest *request;
};

struct BleDevice {
    uint64_t address;           // 48 bits
    int  signal;                // strongest, in dBm. 0 = not known
    bool random;                // only a public address can be connected
    bool data, hid, pad, other; // other = keyboard or mouse
    uint8_t length, answer_length;
    char name[33];
    uint8_t entry[BLE_ENTRY];   // only of a controller, without the address
};

static uint32_t s_firmware, s_context;  // of this console, and where its Bluetooth driver keeps its context
static uint32_t s_exact;                // the same, when it is known before the first device is found. 0 = not known
static uint32_t s_table;                // where the table is in the context, 0 = not found yet
static BleSearchState s_state = { .slot = -1 };
static struct BleDevice s_devices[BLE_DEVICES];
static int s_count, s_missed;
static uint32_t s_events, s_used;
static long s_table_error, s_read_error;
static int s_fd = -1, s_queue = -1, s_stop_tries, s_starts;
static bool s_scanning, s_no_requests;
static uint64_t s_end_us, s_read_us, s_stop_us, s_guard_us, s_last_us;
static struct BleRequest s_request;     // written from Ring 0

static struct {
    uint64_t address;
    bool asked, again;          // the driver has accepted the command, and it is the second try
    bool saved;
    uint64_t next_us, end_us;   // of this step
} s_link;

/* ---- Ring 0 ---- */

static int ble_kernel_work(const volatile uint8_t *context, struct BleRequest *r) {
    if (r->what == BLE_CHECK) {
        for (uint32_t i = 0; i < 8; ++i) ((volatile uint8_t *)r->features)[i] = context[BLE_FEATURES + i];
        r->state = *(const volatile uint32_t *)context;
    } else {
        // Without the lock of the driver: an entry that changes meanwhile is read again 0.1 s later
        for (uint32_t i = 0; i < r->table_size && i < sizeof(r->table); ++i) ((volatile uint8_t *)r->table)[i] = context[r->table_at + i];
    }
    return 0;
}

// The same with copyout()
static int ble_kernel_copy(int (*copy)(const void *, void *, uint64_t), const uint8_t *place, struct BleRequest *r) {
    uint64_t context = 0;
    uint8_t *pointer = r->table; // in the memory of OneFamily: copyout() does not write anywhere else
    int rc = copy(place, pointer, sizeof(context));
    if (rc) return rc;
    for (int i = 0; i < 8; ++i) context |= (uint64_t)((volatile uint8_t *)pointer)[i] << (8 * i);
    if ((context >> 47) != 0x1FFFF || (context & 7)) {
        r->wrong = 1;
        return 0;
    }
    const uint8_t *from = (const uint8_t *)context;
    if (r->what != BLE_CHECK) return r->table_size > sizeof(r->table) ? 22 : copy(from + r->table_at, r->table, r->table_size);
    rc = copy(from + BLE_FEATURES, r->features, sizeof(r->features));
    return rc ? rc : copy(from, &r->state, sizeof(r->state));
}

static int ble_kernel(void *thread, struct BleArgs *args) {
    (void)thread;
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    if ((base >> 48) != 0xFFFF || (base & 0x3FFF) || !args || !args->request || !args->request->context) return 22;
    if (args->request->copyout) {
        return ble_kernel_copy((int (*)(const void *, void *, uint64_t))(base + args->request->copyout), (const uint8_t *)(base + args->request->context), args->request);
    }
    const volatile uint8_t *context = *(const volatile uint8_t *volatile *)(base + args->request->context);
    if (((uint64_t)context >> 48) != 0xFFFF) {
        args->request->wrong = 1;
        return 0;
    }
    return ble_kernel_work(context, args->request);
}

static long ble_call(uint32_t what) {
    memset(&s_request, 0, sizeof(s_request)); // its pages must be there before Ring 0 writes to them
    s_request.what = what;
    s_request.context = s_context;
    s_request.copyout = s_firmware < BLE_FW ? bt_driver_kernel_copyout() : 0;
    // On FW 9.00 and below the place of the table is known, on the others there is some space around it
    s_request.table_at = s_exact ? s_exact : BLE_TABLE - BLE_AROUND;
    s_request.table_size = s_exact ? BLE_TABLE_SIZE : BLE_WINDOW;
    return daemon_syscall(SYS_KEXEC, (long)ble_kernel, (long)&s_request, 0);
}

static uint32_t ble_u32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- Commands of /dev/bt ---- */

static uint32_t ble_scan(bool on) {
    return (uint32_t)daemon_syscall(SYS_IOCTL, s_fd, on ? BT_SEARCH : BT_SEARCH_END, 0L);
}

static uint32_t ble_command(unsigned long command, uint64_t address) {
    return (uint32_t)daemon_syscall(SYS_IOCTL, s_fd, command, (long)&address);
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
static bool ble_take_request(int *id, char command[16], int *number) {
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
    if (*next == ' ') next++;
    size_t length = strcspn(next, " \n");
    snprintf(command, 16, "%.*s", length < 16 ? (int)length : 0, next);
    *number = (int)strtol(next + length, NULL, 10);
    if (strcmp(command, "stop") != 0) daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (!ble_exists(REQUEST[0]) && !ble_exists(REQUEST[1])) return true;
    daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the request cannot be deleted, no search until the next start of OneFamily");
    s_no_requests = true;
    command[0] = 0;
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

static uint64_t ble_address(const uint8_t *event) {
    uint64_t address = 0;
    for (unsigned i = 0; i < 8; ++i) address |= (uint64_t)event[8 + i] << (8 * i);
    return address;
}

static void ble_found(const uint8_t *event) {
    const uint64_t address = ble_address(event);
    if ((event[0] != 0x10 && event[0] != 0x01) || !(address & BLE_BIT)) return; // event 0x01 is also for normal Bluetooth
    s_events++;
    struct BleDevice *d = ble_device(address & 0xFFFFFFFFFFFFULL);
    if (!d) return;
    d->random = (address >> 49) & 1;
    const int signal = (int8_t)event[1];
    if (event[0] == 0x10 && signal < 0 && (!d->signal || signal > d->signal)) d->signal = signal;
}

// The driver connects only public addresses, and bt_driver.c knows only the reports of the Xbox controllers
static bool ble_can_connect(const struct BleDevice *d) {
    return !d->random && ble_is_controller(d) && ble_contains(d->name, "xbox");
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
    long rc = ble_call(BLE_READ);
    s_table_error = rc ? rc : s_request.wrong ? -1 : 0;
    if (s_table_error) return;
    s_used = 0;
    uint32_t table = s_exact ? s_exact : ble_find_table(s_request.table);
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
        s_state.pads[s_state.count].pick = i + 1; // it does not change while others are found
        s_state.pads[s_state.count].can_connect = ble_can_connect(d);
        s_state.count++;
    }
    s_state.others = s_count - controllers;
}

static void ble_log_result(void) {
    int controllers = s_count - s_state.others, data = 0;
    for (int i = 0; i < s_count; ++i) data += s_devices[i].data;
    daemon_log(LOG_LEVEL_INFO, "Bluetooth search: %d controllers, %d other devices, %u reports, details of %d devices, %u of %d entries used%s",
               controllers, s_state.others, s_events, data, s_used, BLE_ENTRIES, s_missed ? ", more devices than it can count" : "");
    if (s_table_error || s_read_error) daemon_log(LOG_LEVEL_WARN, "Bluetooth search: reading failed, table %ld, events %ld", s_table_error, s_read_error);
    for (int i = 0; i < s_count; ++i) {
        const struct BleDevice *d = &s_devices[i];
        char hex[2 * BLE_ENTRY + 1] = "";
        if (ble_is_controller(d)) {
            for (int b = 0; b < BLE_ENTRY; ++b) snprintf(hex + 2 * b, 3, "%02X", d->entry[b]);
            daemon_log(LOG_LEVEL_INFO, "  controller: %s, signal %d, %s address, details %s", d->name[0] ? d->name : "no name",
                       d->signal, d->random ? "random" : "public", hex);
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
static bool ble_listen(uint64_t mask) {
    struct {
        uint64_t ident;
        short    filter;
        uint16_t flags;
        uint32_t fflags;
        long     data;
        void    *udata;
    } change = { 0, -1 /* EVFILT_READ */, 1 /* EV_ADD */, 0, 0, NULL };
    s_fd = daemon_sys_open("/dev/bt", 2 /* O_RDWR */, 0);
    if (s_fd < 0) return false;
    s_queue = (int)daemon_syscall(SYS_KQUEUE, 0, 0, 0);
    change.ident = (uint64_t)s_fd;
    if (s_queue >= 0 && daemon_sys_call6(SYS_KEVENT, s_queue, (long)&change, 1, 0, 0, 0) == 0 &&
        daemon_sys_write(s_fd, &mask, sizeof(mask)) == (int)sizeof(mask)) return true;
    ble_close();
    return false;
}

static void ble_read_events(void (*handle)(const uint8_t *event)) {
    for (int n = 0; n < 16 && s_fd >= 0; ++n) { // an event can end the connection
        struct { long seconds, nanoseconds; } timeout = { 0, 0 };
        uint8_t event[32], buffer[256];
        if (daemon_sys_call6(SYS_KEVENT, s_queue, 0, 0, (long)event, 1, (long)&timeout) <= 0) return;
        int count = daemon_sys_read(s_fd, buffer, sizeof(buffer));
        if (count < 0 && count != -35 /* -EAGAIN */ && count != -4 /* -EINTR */) s_read_error = count;
        if (count <= 0) return;
        for (int pos = 0; pos + 16 <= count; pos += 16) handle(buffer + pos);
    }
}

// /dev/bt stays open until the search has ended
static void ble_try_stop(uint64_t now_us) {
    uint32_t rc = ble_scan(false);
    s_scanning = rc != 0 && ++s_stop_tries < 5;
    s_stop_us = now_us + 1000000ULL;
    if (rc) daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the driver did not end it (0x%08X)%s", rc, s_scanning ? ", trying again" : "");
    else daemon_log(LOG_LEVEL_INFO, "Bluetooth search: ended");
    if (!s_scanning) ble_close();
}

// Somebody else ended it, for example the Bluetooth page of the PS4 settings: start it again
static void ble_search_event(const uint8_t *event) {
    if (event[0] != 0x02) ble_found(event);
    else if (++s_starts < 5) ble_scan(true);
}

static void ble_finish(uint64_t now_us, bool now) {
    s_stop_tries = 0;
    if (now) {
        ble_read_events(ble_found);
        ble_read_table();
        ble_try_stop(now_us);
    } else {
        s_stop_us = now_us + BLE_AFTER_US;
    }
    s_guard_us = now_us + BLE_GUARD_US;
    s_state.state = BLE_DONE;
    s_state.seconds = 0;
    ble_publish();
    ble_log_result();
}

// Everything before the search: it only reads
static int ble_prepare(uint32_t firmware) {
    uint32_t lock;
    s_firmware = firmware;
    s_exact = firmware == BLE_FW ? BLE_TABLE : firmware < BLE_FW ? bt_driver_low_energy_table() : 0;
    bt_driver_kernel_places(&s_context, &lock);
    long rc = s_context ? ble_call(BLE_CHECK) : -1;
    const uint8_t *f = s_request.features;
    if (rc != 0 || s_request.wrong) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the Bluetooth driver of FW 0x%04X was not found (%ld), nothing was called", firmware, rc);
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

    if (!ble_listen(1UL << 0x01 | 1UL << 0x02 | 1UL << 0x10)) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: /dev/bt cannot be read, not started");
        return BLE_FAILED;
    }
    return BLE_SEARCHING;
}

static int ble_start(uint64_t now_us) {
    AppLinkBluetooth bt;
    memset(&bt, 0, sizeof(bt));
    bt_driver_app_state(&bt);
    if (bt.fw_bcd < BLE_FW && !bt_driver_low_energy_older()) {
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
    uint32_t rc = ble_scan(true);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth search: the driver refused it (0x%08X)", rc);
        s_guard_us = now_us + BLE_GUARD_US;
        ble_close();
        return BLE_FAILED;
    }
    s_scanning = true;
    s_starts = 0;
    s_end_us = now_us + BLE_SEARCH_US;
    s_read_us = now_us + BLE_READ_US;
    return BLE_SEARCHING;
}

/* ---- Connection ---- */

static bool link_runs(void) {
    return s_state.link >= BLE_LINK_CONNECT && s_state.link <= BLE_LINK_BUTTONS && !s_state.link_error;
}

static void link_step(int step, uint64_t end_us) {
    s_state.link = step;
    s_link.end_us = end_us;
}

static void link_end(uint64_t now_us, int error) {
    s_state.link_error = error;
    s_state.seconds = 0;
    if (error && s_link.asked) ble_command(BT_DISCONNECT, s_link.address); // nothing stays half connected
    if (error) daemon_log(LOG_LEVEL_WARN, "Bluetooth connection: not connected, step %d, reason %d", s_state.link, error);
    s_link.asked = false;
    ble_close();
    s_guard_us = now_us + BLE_GUARD_US;
}

static int link_error_of(uint32_t rc) {
    return rc == BT_BUSY ? BLE_ERROR_BUSY : rc == BT_LIST_FULL || rc == BT_NO_LINK || rc == BT_TOO_MANY ? BLE_ERROR_FULL :
           rc == BT_OTHER_MODEL ? BLE_ERROR_MODEL : BLE_ERROR_REFUSED;
}

// An old pairing that the controller does not know anymore can be the reason: forget it and try once more
static void link_refused(uint64_t now_us, uint32_t rc) {
    const int error = link_error_of(rc);
    if (error != BLE_ERROR_REFUSED || s_link.again) {
        link_end(now_us, error);
        return;
    }
    if (s_link.asked) ble_command(BT_DISCONNECT, s_link.address);
    s_link.again = true;
    s_link.asked = false;
    s_link.next_us = now_us + 1000000ULL; // the driver ends the old connection first
    link_step(BLE_LINK_CONNECT, now_us + LINK_READY_US);
}

static void link_event(const uint8_t *event) {
    // In the first step before the command, these are events of an old connection
    if (!s_link.asked || (ble_address(event) & ~(1ULL << 49)) != s_link.address || !link_runs()) return;
    const uint32_t value = ble_u32(event + 4);
    daemon_log(LOG_LEVEL_INFO, "Bluetooth connection: event 0x%02X, status %u, value 0x%08X", event[0], event[1], value);
    if (event[0] == 0x05 && event[1] == 0 && s_state.link == BLE_LINK_CONNECT) {
        link_step(BLE_LINK_SAVE, s_last_us + LINK_SAVE_US);
    } else if (event[0] == 0x05 && event[1] == 0x04 && !value) {
        link_end(s_last_us, BLE_ERROR_NO_ANSWER);
    } else if (event[0] == 0x05 && event[1]) {
        link_refused(s_last_us, value);
    } else if (event[0] == 0x0E) {
        s_link.saved = true;
    } else if (event[0] == 0x06) {
        if (s_state.link == BLE_LINK_CONNECT) link_refused(s_last_us, 0);
        else link_end(s_last_us, BLE_ERROR_LOST);
    }
}

static void link_ask(uint64_t now_us) {
    const int brand = bt_driver_low_energy_state();
    if (brand >= 0 && brand != 1) {
        link_end(now_us, BLE_ERROR_KERNEL);
        return;
    }
    uint32_t rc = BT_BUSY;
    if (brand == 1) {
        if (!bt_driver_low_energy_guard()) {
            link_end(now_us, BLE_ERROR_KERNEL);
            return;
        }
        if (s_link.again) {
            uint32_t forgotten = ble_command(BT_FORGET, s_link.address);
            daemon_log(LOG_LEVEL_INFO, "Bluetooth connection: old pairing removed = 0x%08X, trying again", forgotten);
        }
        rc = ble_command(BT_CONNECT, s_link.address);
        if (rc != BT_BUSY) daemon_log(LOG_LEVEL_INFO, "Bluetooth connection: command = 0x%08X", rc);
    }
    if (rc == 0) {
        s_link.asked = true;
        link_step(BLE_LINK_CONNECT, now_us + LINK_ANSWER_US);
    } else if (rc != BT_BUSY) {
        link_refused(now_us, rc);
    }
}

static void link_poll(uint64_t now_us) {
    ble_read_events(link_event);
    if (!link_runs()) return;
    if (s_state.link == BLE_LINK_CONNECT && !s_link.asked && now_us >= s_link.next_us) {
        s_link.next_us = now_us + BLE_REQUEST_US;
        link_ask(now_us);
        if (!link_runs()) return;
    }
    if (s_state.link == BLE_LINK_SAVE && (s_link.saved || now_us >= s_link.end_us)) {
        link_step(BLE_LINK_BUTTONS, now_us + LINK_BUTTON_US);
        s_state.unsaved = !s_link.saved;
    }
    // Buttons are the proof. They can come without the other events if the PS4 connected it by itself
    const int slot = bt_driver_slot_of(s_link.address);
    if (slot >= 0 && s_state.link != BLE_LINK_SAVE) {
        s_state.link = BLE_LINK_DONE;
        s_state.slot = slot;
        daemon_log(LOG_LEVEL_INFO, "Bluetooth connection: buttons arrive%s", s_state.unsaved ? ", but the PS4 did not save the controller" : "");
        link_end(now_us, 0);
    } else if (now_us >= s_link.end_us) {
        link_end(now_us, s_state.link == BLE_LINK_BUTTONS ? BLE_ERROR_NO_BUTTON : s_link.asked ? BLE_ERROR_NO_ANSWER :
                 bt_driver_low_energy_state() < 0 ? BLE_ERROR_KERNEL : BLE_ERROR_BUSY);
    }
    s_state.seconds = link_runs() && now_us < s_link.end_us ? (int)((s_link.end_us - now_us + 999999ULL) / 1000000ULL) : 0;
}

// "pick" is the number of the controller in the last search
static void link_start(uint64_t now_us, int pick) {
    if (s_state.state == BLE_SEARCHING) ble_finish(now_us, true);
    s_state.link = BLE_LINK_CONNECT;
    s_state.link_error = 0;
    s_state.unsaved = false;
    s_state.slot = -1;
    s_state.stopped = false;
    memset(&s_link, 0, sizeof(s_link));
    if (pick < 1 || pick > s_count || !ble_can_connect(&s_devices[pick - 1]) || s_scanning) {
        s_state.link_error = s_scanning ? BLE_ERROR_BUSY : BLE_ERROR_REFUSED;
        return;
    }
    daemon_log(LOG_LEVEL_INFO, "Bluetooth connection: starting, %s", s_devices[pick - 1].name);
    s_link.address = s_devices[pick - 1].address | BLE_BIT;
    if (!ble_guard_write() || !ble_listen(1UL << 0x05 | 1UL << 0x06 | 1UL << 0x0E)) {
        daemon_log(LOG_LEVEL_WARN, "Bluetooth connection: the crash guard or /dev/bt cannot be opened, not started");
        link_end(now_us, BLE_ERROR_KERNEL);
        return;
    }
    s_guard_us = ~0ULL;
    link_step(BLE_LINK_CONNECT, now_us + LINK_READY_US);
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
        if (link_runs()) link_end(now_us, BLE_ERROR_LOST);
        s_stop_us = now_us + BLE_AFTER_US;
    }
    s_last_us = now_us;

    if (s_state.state == BLE_SEARCHING) {
        ble_read_events(ble_search_event);
        if (now_us >= s_read_us) {
            s_read_us = now_us + BLE_READ_US;
            ble_read_table();
            ble_publish();
        }
        s_state.seconds = now_us < s_end_us ? (int)((s_end_us - now_us + 999999ULL) / 1000000ULL) : 0;
        if (now_us >= s_end_us) ble_finish(now_us, true);
    } else if (s_scanning && now_us >= s_stop_us) {
        ble_try_stop(now_us);
    } else if (link_runs()) {
        link_poll(now_us);
    }
    if (s_guard_us && now_us >= s_guard_us && !s_scanning) {
        s_guard_us = 0;
        daemon_sys_unlink(BLE_PENDING);
    }

    if (now_us < s_next_us || s_no_requests) return;
    s_next_us = now_us + BLE_REQUEST_US;
    int id, number;
    char command[16];
    if (!ble_take_request(&id, command, &number)) return;
    if (strcmp(command, "connect") == 0 && !link_runs()) {
        link_start(now_us, number);
        s_state.id = id;
        return;
    }
    if (strcmp(command, "start") != 0) {
        if (s_state.state == BLE_SEARCHING) ble_finish(now_us, true);
        if (link_runs()) link_end(now_us, BLE_ERROR_CANCELLED);
        return;
    }
    if (s_state.state == BLE_SEARCHING) {
        s_state.id = id; // it is already running
        return;
    }
    if (link_runs()) link_end(now_us, BLE_ERROR_CANCELLED);
    s_state.link = BLE_LINK_NONE;
    s_state.link_error = 0;
    s_count = s_missed = 0;
    s_events = s_used = s_table = 0;
    s_table_error = s_read_error = 0;
    ble_publish();
    s_state.stopped = false;
    s_state.state = ble_start(now_us);
    s_state.seconds = s_state.state == BLE_SEARCHING ? (int)(BLE_SEARCH_US / 1000000ULL) : 0;
    s_state.id = id;
}

void ble_search_shutdown(void) {
    if (s_state.state == BLE_SEARCHING) ble_finish(s_last_us, true);
    if (link_runs()) link_end(s_last_us, BLE_ERROR_CANCELLED);
    if (s_guard_us && !s_scanning) daemon_sys_unlink(BLE_PENDING);
    s_guard_us = 0;
    ble_close();
}

void ble_search_app_state(BleSearchState *state) {
    *state = s_state;
}
