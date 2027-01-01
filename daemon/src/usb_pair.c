/*
 * DualSense on the cable: pairing and power on with the PS button (Issue #164)
 * Found and written by ezecernadas for FW 12.50.
 *
 * The console pairs a DualShock 4 by cable, but leaves a DualSense (054C:0CE6) without a USB configuration: it only
 * charges, and PS calls the last console over Bluetooth. Here:
 *
 *   plugged in   the kernel configures the controller like any other device (small change of its code, in memory)
 *                one from another console gets its Bluetooth turned off, so PS cannot call that console. A PS5 does
 *                this too. It comes back by itself when the cable is unplugged
 *   PS pressed   read from the cable. If the controller belongs to another console, the kernel function that
 *                registers a DualShock 4 by cable registers it too, and the controller gets the new link key
 *   then         the controller is asked to turn Bluetooth on, and it connects by itself
 *
 * Without PS the pairing is not touched, neither in the controller nor in the list of the console. Link keys are never logged.
 */
#include "usb_pair.h"
#include "usb_driver.h"
#include "bt_driver.h"
#include "config.h"
#include "kbm.h"
#include "onefamily_version.h"
#include "log.h"
#include "daemon_syscalls.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SYS_KEXEC 11
#define SYS_SYNC  36
#define SYS_FSYNC 95

#define PAIR_VID       0x054C
#define PAIR_PID       0x0CE6
#define PAIR_INTERFACE 3
#define PAIR_ENDPOINT  0x84
#define PAIR_NAME      "DualSense Wireless Controller"

// Feature reports of the controller
#define REPORT_BLUETOOTH     0x08 // 1 = on, 2 = off, then zeros
#define REPORT_BLUETOOTH_LEN 48
#define REPORT_PAIRING       0x09 // read: controller (6), class (3), console (6), CRC32 (4)
#define REPORT_PAIRING_LEN   20
#define REPORT_SET_PAIRING   0x0A // write: console (6), link key (16), CRC32 (4, zero over USB)
#define REPORT_SET_LEN       27

#define MAX_CABLES       4
#define WATCH_PERIOD_US  16000ULL    // PS is held for longer than this
#define WATCH_BUSY_US    48000ULL    // somebody plays: a short press is still longer
#define SCAN_IDLE_US     100000ULL   // nobody plays: a short time between the plug and the first read matters
#define SCAN_BUSY_US     1500000ULL  // like usb_driver.c: looking at the bus must not delay another controller
#define AFTER_PRESS_US   3000000ULL  // time to connect over Bluetooth before the cable is read again
#define RETRY_US         5000000ULL
#define MAX_READ_ERRORS  5

// -------------------------------------------------------------
// Kernel
// -------------------------------------------------------------
// usb_alloc_device gives the DualSense two quirks: 0x3E (UQ_ATTACH_IGNORE, no driver) and 0x41 (UA_CNG_NOT_SET_CONFIG,
// never configure). The block that stores 0x41 becomes a shorter loop that leaves this one controller out. Other devices
// get the quirk as before, and the DualSense keeps 0x3E. The block is the same on FW 9.00 and 12.50.
#define USB_PATCH_SIZE 98
#define USB_PATCH_JUMP 0x6B       // from the second byte to the code after the block

struct PairPlaces {
    uint32_t usb;       // the block
    uint32_t pairing;   // the function that registers a controller by cable
    uint32_t context;   // pointer to the context of the Bluetooth driver
    uint32_t mode;
};
static const uint8_t usb_patch_from[USB_PATCH_SIZE] = {
    0x31, 0xC9, 0x66, 0x85, 0xC0, 0x74, 0x5B, 0x66, 0x83, 0xF8, 0x41, 0x74, 0x55, 0x41,
    0x0F, 0xB7, 0x84, 0x24, 0x00, 0x06, 0x00, 0x00, 0xB9, 0x01, 0x00, 0x00, 0x00, 0x66,
    0x83, 0xF8, 0x41, 0x74, 0x41, 0x66, 0x85, 0xC0, 0x74, 0x3C, 0x41, 0x0F, 0xB7, 0x84,
    0x24, 0x02, 0x06, 0x00, 0x00, 0xB9, 0x02, 0x00, 0x00, 0x00, 0x66, 0x85, 0xC0, 0x74,
    0x29, 0x66, 0x83, 0xF8, 0x41, 0x74, 0x23, 0x41, 0x0F, 0xB7, 0x84, 0x24, 0x04, 0x06,
    0x00, 0x00, 0xB9, 0x03, 0x00, 0x00, 0x00, 0x66, 0x85, 0xC0, 0x74, 0x0C, 0x4C, 0x8B,
    0x65, 0x88, 0x66, 0x83, 0xF8, 0x41, 0x74, 0x06, 0xEB, 0x0F, 0x4C, 0x8B, 0x65, 0x88
};
static const uint8_t usb_patch_to[USB_PATCH_SIZE] = {
    0x81, 0x7D, 0x90, 0x4C, 0x05, 0xE6, 0x0C, 0x74, 0x64, 0x31, 0xC9, 0x41, 0x0F, 0xB7,
    0x84, 0x4C, 0xFE, 0x05, 0x00, 0x00, 0x85, 0xC0, 0x74, 0x4A, 0x83, 0xF8, 0x41, 0x74,
    0x45, 0xFF, 0xC1, 0x83, 0xF9, 0x04, 0x72, 0xE7, 0xEB, 0x47,
    // the rest is never reached
    [38 ... USB_PATCH_SIZE - 1] = 0x90
};

// int register(pad, class, console now, vid, pid, version, name[0x78], console out, key out); > 0 = registered
#define PAIR_CODE_SIZE   48
static const uint8_t register_code[PAIR_CODE_SIZE] = { // two addresses inside are different on every firmware
    0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48,
    0x83, 0xEC, 0x28, 0x48, 0x8D, 0x05, 0, 0, 0, 0, 0x44, 0x89, 0x4D, 0xB4,
    0x41, 0x89, 0xCE, 0x49, 0x89, 0xD7, 0x48, 0x89, 0xF3, 0x48, 0x8D, 0x15, 0, 0,
    0, 0, 0x48, 0x8D, 0x4D, 0xC0
};
#define PAIR_NAME_SIZE   0x78
#define CTX_FLAGS        0x8
#define CTX_LOCAL        0x10      // address of the console
#define CTX_STARTED      0x20EC8
#define CTX_RECORDS      0x18DA8
#define RECORD_SIZE      0x408
#define RECORD_COUNT     32
#define RECORD_FLAGS     0x24
#define RECORD_REGISTERED 0x1000

enum { PATCH_LOOK, PATCH_APPLY, PATCH_REMOVE };
enum { CODE_OTHER, CODE_ORIGINAL, CODE_PATCHED };

struct UsbPatchRequest {
    struct PairPlaces at;
    int action;
    int state; // Output: CODE_*, before the action
};

struct PairState {
    struct PairPlaces at;
    uint64_t pad;        // Input: address of the controller
    uint64_t ctx, local;
    uint32_t started, flags, mode;
    uint32_t registered; // controllers in the list
    uint32_t known;      // this one has an entry
    uint32_t here;       // and it is registered
};

struct PairRegister {
    struct PairPlaces at;
    uint8_t  pad[6], cod[3], old_host[6];
    uint32_t version;
    char     name[PAIR_NAME_SIZE];
    int      result;
    uint8_t  new_host[6], key[16];
};

typedef int (*register_fn)(const uint8_t*, const uint8_t*, const uint8_t*, uint32_t, uint32_t, uint32_t, const char*,
                           uint8_t*, uint8_t*);

struct PairArgs {
    void* function;
    void* request;
};

// Code below runs in the kernel: plain loops, no library calls

static uint64_t pair_kernel_base(void) {
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000082));
    uint64_t base = (((uint64_t)high << 32) | low) - 0x1C0;
    return ((base >> 48) != 0xFFFF || (base & 0x3FFF)) ? 0 : base;
}

static bool same_code(const volatile uint8_t *at, const uint8_t *code, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) {
        if (at[i] != code[i]) return false;
    }
    return true;
}

static bool same_register_code(const volatile uint8_t *at) {
    return same_code(at, register_code, 20) && same_code(at + 24, register_code + 24, 16) && same_code(at + 44, register_code + 44, 4);
}

static int usb_patch_state(const volatile uint8_t *base, const struct PairPlaces *at) {
    if (!at->usb || !at->pairing || !same_register_code(base + at->pairing)) return CODE_OTHER;
    if (same_code(base + at->usb, usb_patch_from, USB_PATCH_SIZE)) return CODE_ORIGINAL;
    return same_code(base + at->usb, usb_patch_to, USB_PATCH_SIZE) ? CODE_PATCHED : CODE_OTHER;
}

static void write_code2(volatile uint8_t *at, uint8_t first, uint8_t second) {
    *(volatile uint16_t*)at = (uint16_t)(first | second << 8);
    __sync_synchronize();
}

// While the block is written it is jumped over
static void usb_patch_write(volatile uint8_t *at, const uint8_t *code) {
    write_code2(at, 0xEB, USB_PATCH_JUMP);
    for (uint32_t i = 2; i < USB_PATCH_SIZE; ++i) at[i] = code[i];
    __sync_synchronize();
    write_code2(at, code[0], code[1]);
}

static int usb_patch_run(volatile uint8_t *base, struct UsbPatchRequest *r) {
    r->state = usb_patch_state(base, &r->at);
    if (r->state == CODE_OTHER) return 2;
    if (r->action == PATCH_APPLY && r->state == CODE_ORIGINAL) usb_patch_write(base + r->at.usb, usb_patch_to);
    if (r->action == PATCH_REMOVE && r->state == CODE_PATCHED) usb_patch_write(base + r->at.usb, usb_patch_from);
    return 0;
}

static int usb_patch_ring0(void* thread, struct PairArgs* args) {
    (void)thread;
    uint64_t base = pair_kernel_base();
    if (!base || !args || !args->request) return 22;
    struct UsbPatchRequest *r = args->request;
    if (r->action == PATCH_LOOK) return usb_patch_run((volatile uint8_t*)base, r);

    uint64_t flags, cr0;
    __asm__ volatile("pushfq; popq %0; cli; mov %%cr0, %1" : "=r"(flags), "=r"(cr0) :: "memory");
    uint64_t writable = cr0 & ~(1UL << 16);
    __asm__ volatile("mov %0, %%cr0" :: "r"(writable) : "memory");
    int rc = usb_patch_run((volatile uint8_t*)base, r);
    __asm__ volatile("mov %0, %%cr0; pushq %1; popfq" :: "r"(cr0), "r"(flags) : "memory", "cc");
    return rc;
}

static int read_pair_state_ring0(void* thread, struct PairArgs* args) {
    (void)thread;
    uint64_t base = pair_kernel_base();
    if (!base || !args || !args->request) return 22;
    struct PairState *s = args->request;
    s->ctx = *(volatile uint64_t*)(base + s->at.context);
    if ((s->ctx >> 48) != 0xFFFF) return 2;
    s->local = *(volatile uint64_t*)(s->ctx + CTX_LOCAL);
    s->started = *(volatile uint32_t*)(s->ctx + CTX_STARTED);
    s->flags = *(volatile uint32_t*)(s->ctx + CTX_FLAGS);
    s->mode = *(volatile uint32_t*)(base + s->at.mode);
    for (uint32_t i = 0; i < RECORD_COUNT; ++i) {
        uint64_t record = s->ctx + CTX_RECORDS + i * RECORD_SIZE;
        uint64_t address = *(volatile uint64_t*)record;
        if (!address) continue;
        bool registered = (*(volatile uint32_t*)(record + RECORD_FLAGS) & RECORD_REGISTERED) != 0;
        if (registered) s->registered++;
        if (address != s->pad) continue;
        s->known = 1;
        s->here = registered;
    }
    return 0;
}

static int register_ring0(void* thread, struct PairArgs* args) {
    (void)thread;
    uint64_t base = pair_kernel_base();
    if (!base || !args || !args->request) return 22;
    struct PairRegister *r = args->request;
    if (!r->at.pairing || !same_register_code((const volatile uint8_t*)base + r->at.pairing)) return 2;
    // The kernel works on its own stack, as in its call for the DualShock 4
    volatile uint8_t pad[6], cod[3], old_host[6], new_host[6], key[16];
    volatile char name[PAIR_NAME_SIZE];
    for (int i = 0; i < 6; ++i) { pad[i] = r->pad[i]; old_host[i] = r->old_host[i]; new_host[i] = 0; }
    for (int i = 0; i < 3; ++i) cod[i] = r->cod[i];
    for (int i = 0; i < 16; ++i) key[i] = 0;
    for (int i = 0; i < PAIR_NAME_SIZE; ++i) name[i] = r->name[i];
    r->result = ((register_fn)(base + r->at.pairing))((const uint8_t*)pad, (const uint8_t*)cod, (const uint8_t*)old_host,
                                                      PAIR_VID, PAIR_PID, r->version, (const char*)name,
                                                      (uint8_t*)new_host, (uint8_t*)key);
    for (int i = 0; i < 6; ++i) r->new_host[i] = new_host[i];
    for (int i = 0; i < 16; ++i) { r->key[i] = key[i]; key[i] = 0; }
    return 0;
}

// -------------------------------------------------------------
// Where it is in the kernel of this console
// -------------------------------------------------------------
// Two firmwares are known: 12.50 is tested on a console, 9.00 was read from its kernel. On the others from 9.00 on the
// code is searched. Everything that is used has to be as on 9.00, and only once, or nothing is changed.
static const struct { uint32_t fw; struct PairPlaces at; } s_known[] = {
    { 0x0900, { 0x25BBE8, 0x5A7AD0, 0x2613DB0, 0x2613098 } },
    { 0x1250, { 0x4620F8, 0x5B2A10, 0x2612550, 0x261C4E8 } },
};

#define FIND_CHUNK    4096u
#define FIND_OVERLAP  0x200u
#define FIND_STEPS    24        // chunks in one turn of the main loop, about 100 KB
#define REGISTER_SIZE 0x340u

enum { FIND_IDLE, FIND_RUNS, FIND_DONE, FIND_FAILED };
static struct {
    int state;
    uint32_t offset, usb_count, pairing_count;
    struct PairPlaces at;
} s_find;

static uint32_t code_number(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// First place of "want" in the code, -1 = it is not there
static int find_code(const uint8_t *code, uint32_t size, const uint8_t *want, uint32_t length) {
    for (uint32_t i = 0; i + length <= size; ++i) {
        if (code[i] == want[0] && memcmp(code + i, want, length) == 0) return (int)i;
    }
    return -1;
}
#define HAS(...) ({ static const uint8_t want_[] = { __VA_ARGS__ }; find_code(code, size, want_, sizeof(want_)); })

// The block is followed by the place where the quirk is stored. Just after it the kernel looks for quirk 0x19 of the same
// device: this tells that its vendor and product are where the new code reads them.
static bool is_usb_block(const uint8_t *code, uint32_t size) {
    static const uint8_t after[] = { 0x66, 0x41, 0xC7, 0x84, 0x4C, 0xFE, 0x05, 0x00, 0x00, 0x41, 0x00 };
    if (size < 0x180 || memcmp(code + USB_PATCH_SIZE, after, sizeof(after)) != 0) return false;
    if (memcmp(code, usb_patch_from, USB_PATCH_SIZE) != 0 && memcmp(code, usb_patch_to, USB_PATCH_SIZE) != 0) return false;
    return HAS(0x48, 0x8D, 0x7D, 0x90, 0xBE, 0x19, 0x00, 0x00, 0x00) > 0;
}

// The list of the controllers: 32 entries of 0x408 bytes, with bit 12 for a registered one
static bool is_count_function(uint32_t at) {
    static uint8_t code[0x60];
    const uint32_t size = sizeof(code);
    return bt_driver_kernel_text(at, code, size) == size && code[0] == 0x55 &&
           HAS(0x48, 0x8D, 0x8F, 0xA8, 0x8D, 0x01, 0x00) >= 0 && HAS(0x48, 0x81, 0xC7, 0xA8, 0x0E, 0x02, 0x00) >= 0 &&
           HAS(0x48, 0x81, 0xC1, 0x08, 0x04, 0x00, 0x00) >= 0 && HAS(0xBA, 0x0C, 0x01, 0x00, 0x00) >= 0 && HAS(0xC4, 0xE2, 0x68, 0xF7, 0x71, 0x24) >= 0;
}

static bool is_register_function(uint32_t at, struct PairPlaces *places) {
    static uint8_t code[REGISTER_SIZE];
    const uint32_t size = sizeof(code);
    if (bt_driver_kernel_text(at, code, size) != size || !same_register_code(code)) return false;
    int context = HAS(0x4C, 0x8D, 0x35), count = HAS(0x83, 0xF8, 0x20, 0x7C), mode = -1;
    for (uint32_t i = 0; i + 10 <= size && mode < 0; ++i) {
        if (code[i] == 0x81 && code[i + 1] == 0x3D && code_number(code + i + 6) == 0x80000) mode = (int)i;
    }
    if (context < 0 || mode < 0 || count < 5 || code[count - 5] != 0xE8) return false;
    bool same = HAS(0x41, 0x81, 0xF6, 0x4C, 0x05, 0x00, 0x00) >= 0 && HAS(0x81, 0xF1, 0xCC, 0x09, 0x00, 0x00) >= 0 && // DualShock 4
                HAS(0x83, 0xB8, 0xC8, 0x0E, 0x02, 0x00, 0x00) >= 0 && HAS(0xF6, 0x40, 0x08, 0x04) >= 0 &&              // started, flags
                HAS(0xF7, 0xC1, 0x00, 0x00, 0x01, 0x00) >= 0 && HAS(0xF7, 0xC1, 0x00, 0x10, 0x00, 0x00) >= 0 &&
                HAS(0x48, 0x8B, 0x48, 0x10) >= 0 && HAS(0x41, 0xC7, 0x45, 0x24, 0x00, 0x20, 0x00, 0x00) >= 0 &&        // console, entry
                HAS(0x48, 0x8B, 0x75, 0x10, 0x49, 0x8D, 0xBD, 0x80, 0x00, 0x00, 0x00, 0xBA, 0x78, 0x00, 0x00, 0x00) >= 0 && // name
                HAS(0x48, 0x8B, 0x7D, 0x18) >= 0 && HAS(0x48, 0x8B, 0x7D, 0x20) >= 0;                                  // console out, key out
    if (!same || !is_count_function(at + (uint32_t)count + code_number(code + count - 4))) return false;
    places->pairing = at;
    places->context = at + (uint32_t)context + 7 + code_number(code + context + 3);
    places->mode = at + (uint32_t)mode + 10 + code_number(code + mode + 2);
    uint32_t known = 0, lock = 0;
    bt_driver_kernel_places(&known, &lock);
    return !known || known == places->context; // found in another way by the Bluetooth driver
}

static void find_step(void) {
    static uint8_t code[FIND_CHUNK];
    for (int step = 0; step < FIND_STEPS; ++step) {
        uint32_t size = bt_driver_kernel_text(s_find.offset, code, FIND_CHUNK);
        for (uint32_t i = 0; i + PAIR_CODE_SIZE <= size && (i < FIND_CHUNK - FIND_OVERLAP || size < FIND_CHUNK); ++i) {
            if (code[i] == 0x55 && same_register_code(code + i) && is_register_function(s_find.offset + i, &s_find.at)) s_find.pairing_count++;
            if ((code[i] == usb_patch_from[0] || code[i] == usb_patch_to[0]) && is_usb_block(code + i, size - i)) {
                s_find.at.usb = s_find.offset + i;
                s_find.usb_count++;
            }
        }
        if (size == FIND_CHUNK) {
            s_find.offset += FIND_CHUNK - FIND_OVERLAP;
            continue;
        }
        bool found = s_find.usb_count == 1 && s_find.pairing_count == 1;
        daemon_log(found ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: searched 0x%X bytes of code, found %u and %u (block 0x%06X, function 0x%06X, "
                   "context 0x%07X, mode 0x%07X)%s", s_find.offset + size, s_find.usb_count, s_find.pairing_count, s_find.at.usb, s_find.at.pairing,
                   s_find.at.context, s_find.at.mode, found ? "" : ", nothing was changed");
        s_find.state = found ? FIND_DONE : FIND_FAILED;
        return;
    }
}

static void find_start(uint32_t fw) {
    memset(&s_find, 0, sizeof(s_find));
    for (size_t i = 0; i < sizeof(s_known) / sizeof(s_known[0]); ++i) {
        if (s_known[i].fw != fw) continue;
        s_find.at = s_known[i].at;
        s_find.state = FIND_DONE;
        return;
    }
    s_find.state = fw >= 0x0900 ? FIND_RUNS : FIND_FAILED;
}

// -------------------------------------------------------------
// Kernel change: on, off and crash guard
// -------------------------------------------------------------
// On disk from before the kernel is read or changed until the console has survived for a while, and again while a
// controller is registered. After a crash the next start goes without it, the one after tries again, and after a second
// crash it stays off for this version. Turning the setting off and on forgets that.
#define USB_PENDING_FILE "/data/onefamily/usbpair.pending"
#define USB_RETRY_FILE   "/data/onefamily/usbpair.retry"
#define USB_BLOCKED_FILE "/data/onefamily/usbpair.blocked"
#define USB_GUARD_US     30000000ULL
#define PRESS_GUARD_US   10000000ULL

static struct {
    bool     checked;    // looked for the files
    bool     skip;       // the console stopped with it
    bool     tried;
    bool     active;
    uint64_t pending_us; // USB_PENDING_FILE is on disk until then, 0 = no
    char     pending;    // what for: GUARD_*
} s_patch;

#define GUARD_START '1'
#define GUARD_PRESS '2'

// The files have the version and the GUARD_* that it was about
static bool file_write(const char *path, char kind) {
    char text[] = ONEFAMILY_VERSION_STRING " ?\n";
    text[sizeof(text) - 3] = kind;
    int fd = daemon_sys_open(path, 0x0001 | 0x0200 | 0x0400 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
    if (fd < 0) return false;
    bool ok = daemon_sys_write(fd, text, sizeof(text) - 1) == (int)sizeof(text) - 1;
    if (daemon_syscall(SYS_FSYNC, (long)fd, 0L, 0L) != 0) ok = false;
    daemon_sys_close(fd);
    return ok;
}

// 0 = not there, or written by another version
static char file_kind(const char *path, bool any_version) {
    static const char version[] = ONEFAMILY_VERSION_STRING " ";
    char text[64] = "";
    int fd = daemon_sys_open(path, 0 /* O_RDONLY */, 0);
    if (fd < 0) return 0;
    int n = (int)daemon_sys_read(fd, text, sizeof(text) - 1);
    daemon_sys_close(fd);
    if (n == (int)sizeof(version) + 1 && strncmp(text, version, sizeof(version) - 1) == 0) return text[sizeof(version) - 1];
    return any_version ? GUARD_START : 0;
}

static bool guard_write(char kind, uint64_t until_us) {
    if (!file_write(USB_PENDING_FILE, kind)) {
        daemon_sys_unlink(USB_PENDING_FILE);
        s_patch.pending_us = 0;
        return false;
    }
    s_patch.pending = kind;
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    if (until_us > s_patch.pending_us) s_patch.pending_us = until_us;
    return true;
}

static void guard_done(void) {
    if (!s_patch.pending_us) return;
    s_patch.pending_us = 0;
    daemon_sys_unlink(USB_PENDING_FILE);
}

static void guard_survived(void) {
    char before = file_kind(USB_RETRY_FILE, false); // a good start says nothing about a crash while pairing
    if (before && (before == GUARD_START || s_patch.pending == GUARD_PRESS)) daemon_sys_unlink(USB_RETRY_FILE);
    guard_done();
}

static void guard_check(void) {
    s_patch.checked = true;
    char kind = file_kind(USB_PENDING_FILE, true);
    if (kind) {
        bool again = file_kind(USB_RETRY_FILE, false) != 0;
        file_write(again ? USB_BLOCKED_FILE : USB_RETRY_FILE, kind);
        daemon_sys_unlink(USB_PENDING_FILE);
        s_patch.skip = true;
        daemon_log(LOG_LEVEL_WARN, "USB pairing: the console stopped with it, off %s", again ? "with this version" : "until the next restart");
        daemon_notify("OneFamily: pairing by cable is off after a crash");
    } else if (file_kind(USB_BLOCKED_FILE, false)) {
        s_patch.skip = true;
        daemon_log(LOG_LEVEL_WARN, "USB pairing: off, the console stopped twice with this version");
    }
}

static void patch_start(void) {
    s_patch.tried = true;
    struct UsbPatchRequest req = { s_find.at, PATCH_LOOK, CODE_OTHER };
    long rc = daemon_syscall(SYS_KEXEC, (long)usb_patch_ring0, (long)&req, 0);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "USB pairing: kernel code not recognised (rc=%ld), nothing was changed", rc);
        s_find.state = FIND_FAILED;
        return;
    }
    if (req.state == CODE_ORIGINAL) {
        req.action = PATCH_APPLY;
        rc = daemon_syscall(SYS_KEXEC, (long)usb_patch_ring0, (long)&req, 0);
    }
    s_patch.active = rc == 0;
    daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: %s (rc=%ld)",
               rc != 0 ? "FAILED" : req.state == CODE_PATCHED ? "already on" : "on", rc);
}

static void patch_stop(void) {
    s_patch.tried = false;
    if (s_patch.active) {
        struct UsbPatchRequest req = { s_find.at, PATCH_REMOVE, CODE_OTHER };
        long rc = daemon_syscall(SYS_KEXEC, (long)usb_patch_ring0, (long)&req, 0);
        s_patch.active = false;
        daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: off, kernel code restored (rc=%ld)", rc);
    }
    guard_done();
}

static bool patch_poll(uint64_t now_us) {
    if (s_patch.pending_us && now_us >= s_patch.pending_us) guard_survived();
    if (!g_daemon_config.dualsense_usb_pair) {
        if (s_patch.active || s_patch.tried) patch_stop();
        if (s_patch.skip || !s_patch.checked) {
            daemon_sys_unlink(USB_RETRY_FILE);
            daemon_sys_unlink(USB_BLOCKED_FILE);
            daemon_sys_unlink(USB_PENDING_FILE);
        }
        s_patch.skip = false;
        s_patch.checked = true;
        if (s_find.state == FIND_RUNS) {
            s_find.state = FIND_IDLE;
            guard_done();
        }
        return false;
    }
    if (s_patch.active) return true;
    if (s_patch.skip || s_patch.tried || !bt_driver_is_supported()) return false; // a DualSense cannot be used by Bluetooth
    if (!s_patch.checked) guard_check();
    if (s_patch.skip || s_find.state == FIND_FAILED) return false;
    if (s_find.state != FIND_RUNS) {
        if (s_find.state == FIND_IDLE) find_start(bt_driver_firmware());
        if (s_find.state == FIND_FAILED) return false;
        if (!guard_write(GUARD_START, now_us + USB_GUARD_US)) {
            daemon_log(LOG_LEVEL_WARN, "USB pairing: crash guard not writable, nothing was changed");
            s_patch.tried = true;
            return false;
        }
    }
    if (s_find.state == FIND_RUNS) find_step();
    if (s_find.state == FIND_FAILED) guard_done(); // it only read, and the console is still here
    if (s_find.state == FIND_DONE) patch_start();
    return s_patch.active;
}

int usb_pair_app_state(void) {
    if (!g_daemon_config.dualsense_usb_pair) return USB_PAIR_OFF;
    if (s_patch.skip) return USB_PAIR_CRASHED;
    if (s_patch.active) return USB_PAIR_READY;
    return s_patch.tried || s_find.state == FIND_FAILED || !bt_driver_is_supported() ? USB_PAIR_MISSING : USB_PAIR_WAITS;
}

// -------------------------------------------------------------
// Controller on the cable
// -------------------------------------------------------------
typedef struct {
    uint64_t pad, host;
    uint8_t  pad_raw[6], cod[3], host_raw[6];
} PairInfo;

typedef struct {
    bool       used, seen;
    libusb_device *dev;
    uint8_t    bus, address;
    libusb_device_handle *handle; // open only while PS is awaited
    PairInfo   info;
    bool       known;      // "info" was read
    uint16_t   version;
    uint64_t   next_us;
    int        errors;
    bool       got_report;
    bool       held;       // PS still down since the last press
    bool       no_input;   // on the bus, but it sends nothing
    bool       told_press, told_replug;
} Cable;

static struct {
    UsbPairApi api;
    bool       api_ready;
    uint64_t   look_us;
    int        turn;
    Cable      cables[MAX_CABLES];
} s_pair;

static bool somebody_plays(void) {
    return usb_driver_is_connected() || bt_driver_is_connected() || kbm_in_use();
}

static uint64_t address_of(const uint8_t *bytes) {
    uint64_t v = 0;
    for (int i = 5; i >= 0; i--) v = v << 8 | bytes[i];
    return v;
}

static void pair_close(Cable *c, bool claimed) {
    if (!c->handle) return;
    if (claimed) s_pair.api.release(c->handle, PAIR_INTERFACE);
    s_pair.api.close(c->handle);
    c->handle = NULL;
}

static bool pair_read_info(Cable *c) {
    PairInfo *info = &c->info;
    uint8_t r[REPORT_PAIRING_LEN] = {0};
    int n = s_pair.api.control(c->handle, 0xA1, 0x01, 0x0300 | REPORT_PAIRING, PAIR_INTERFACE, r, sizeof(r), 300);
    if (n != REPORT_PAIRING_LEN || r[0] != REPORT_PAIRING) return false;
    memcpy(info->pad_raw, r + 1, 6);
    memcpy(info->cod, r + 7, 3);
    memcpy(info->host_raw, r + 10, 6);
    info->pad = address_of(info->pad_raw);
    info->host = address_of(info->host_raw);
    c->known = info->pad != 0 && info->pad != 0xFFFFFFFFFFFFULL;
    return c->known;
}

static bool pair_write(Cable *c, const uint8_t *report, int len) {
    return s_pair.api.control(c->handle, 0x21, 0x09, 0x0300 | report[0], PAIR_INTERFACE, (unsigned char*)report,
                              (uint16_t)len, 1000) == len;
}

static void pair_bluetooth(Cable *c, bool on) {
    uint8_t r[REPORT_BLUETOOTH_LEN] = { REPORT_BLUETOOTH, on ? 1 : 2 };
    bool ok = pair_write(c, r, sizeof(r));
    daemon_log(ok ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: Bluetooth of the controller %s%s", ok ? "" : "NOT turned ",
               on ? "on" : "off");
}

static bool pair_kernel_state(uint64_t pad, struct PairState *s) {
    memset(s, 0, sizeof(*s));
    s->pad = pad;
    s->at = s_find.at;
    return daemon_syscall(SYS_KEXEC, (long)read_pair_state_ring0, (long)s, 0) == 0;
}

// What the kernel function checks before it registers anything. It can wait 60 s for "started", and with a full list
// it uses a null pointer.
static bool pair_kernel_ready(const struct PairState *s) {
    return (s->ctx >> 48) == 0xFFFF && s->local && s->started && !(s->flags & 4) &&
           ((s->flags & 0x11000) || s->mode == 0x80000) && (s->known || s->registered < RECORD_COUNT);
}

// Registers the controller in the console and gives it the link key
static bool pair_with_console(Cable *c) {
    static struct PairRegister reg;
    memset(&reg, 0, sizeof(reg));
    reg.at = s_find.at;
    memcpy(reg.pad, c->info.pad_raw, 6);
    memcpy(reg.cod, c->info.cod, 3);
    memcpy(reg.old_host, c->info.host_raw, 6);
    memcpy(reg.name, PAIR_NAME, sizeof(PAIR_NAME));
    reg.version = c->version;
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
    long rc = daemon_syscall(SYS_KEXEC, (long)register_ring0, (long)&reg, 0);
    bool ok = rc == 0 && reg.result > 0, sent = false;
    uint64_t new_host = address_of(reg.new_host);
    if (ok) {
        uint8_t r[REPORT_SET_LEN] = { REPORT_SET_PAIRING };
        memcpy(r + 1, reg.new_host, 6);
        memcpy(r + 7, reg.key, 16);
        sent = pair_write(c, r, sizeof(r));
        memset(r, 0, sizeof(r));
        __asm__ volatile("" :: "r"(r) : "memory"); // the key is really cleared
    }
    int result = reg.result;
    memset(&reg, 0, sizeof(reg));
    bool taken = sent && pair_read_info(c) && c->info.host == new_host;
    daemon_log(taken ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: registered rc=%ld result=%d, key sent=%d, taken=%d",
               rc, result, sent, taken);
    return taken;
}

static void pair_pressed(Cable *c, uint64_t now_us) {
    struct PairState state;
    if (!pair_read_info(c) || !pair_kernel_state(c->info.pad, &state)) {
        daemon_log(LOG_LEVEL_WARN, "USB pairing: PS pressed, but the controller or the kernel could not be read");
        return;
    }
    if (bt_driver_address_connected(c->info.pad)) return;
    bool paired = state.here && c->info.host == state.local;
    daemon_log(LOG_LEVEL_INFO, "USB pairing: PS pressed, %s (started=%u, flags=0x%X, mode=0x%X, registered=%u)",
               paired ? "already paired with this console" : "not paired with this console", state.started, state.flags,
               state.mode, state.registered);
    if (!pair_kernel_ready(&state)) {
        daemon_notify("OneFamily: the PS4 cannot pair the DualSense now");
        return;
    }
    if (!paired) {
        if (!guard_write(GUARD_PRESS, now_us + PRESS_GUARD_US)) {
            daemon_log(LOG_LEVEL_WARN, "USB pairing: crash guard not writable, not paired");
            daemon_notify("OneFamily: the PS4 cannot pair the DualSense now");
            return;
        }
        // Seen once while the controller was connected to a PS5: it takes the change only after that connection ends
        if (!pair_with_console(c)) {
            daemon_notify("OneFamily: DualSense not paired yet, press PS again");
            return;
        }
        daemon_notify("OneFamily: DualSense paired with this PS4");
    }
    // PS went over the cable, so the controller did not call the console
    pair_bluetooth(c, true);
}

static void pair_open(Cable *c, uint64_t now_us) {
    if (c->known && bt_driver_address_connected(c->info.pad)) { // it charges while it is in use
        c->next_us = now_us + SCAN_BUSY_US;
        return;
    }
    if (s_pair.api.open(c->dev, &c->handle) != 0) c->handle = NULL;
    if (!c->handle) {
        c->next_us = now_us + RETRY_US;
        return;
    }
    struct PairState state;
    bool read = pair_read_info(c);
    if (!read || bt_driver_address_connected(c->info.pad)) {
        pair_close(c, false);
        c->next_us = now_us + (read ? SCAN_BUSY_US : RETRY_US); // no answer: each try can take a while
        return;
    }
    if (c->no_input && !c->told_replug) {
        c->told_replug = true;
        daemon_notify("OneFamily: unplug the DualSense and plug it in again to use PS");
    }
    s_pair.api.detach(c->handle, PAIR_INTERFACE); // fails when nobody has it
    if (s_pair.api.claim(c->handle, PAIR_INTERFACE) != 0) {
        pair_close(c, false);
        c->no_input = true;
        c->next_us = now_us + RETRY_US;
        return;
    }
    c->errors = 0;
    c->got_report = false;
    if (!c->told_press && !c->no_input && pair_kernel_state(c->info.pad, &state)) {
        c->told_press = true;
        bool paired = state.here && c->info.host == state.local;
        // Before anything else: from here on PS only goes over the cable. Once per plug (told_press), or it would
        // cut a slow connection
        if (!paired) pair_bluetooth(c, false);
        daemon_log(LOG_LEVEL_INFO, "USB pairing: DualSense on the cable, %s", paired ? "paired with this console" : "from another console");
        if (!paired) daemon_notify("OneFamily: press PS to use this DualSense on the PS4");
    }
    c->next_us = 0;
}

static Cable *cable_of(libusb_device *dev) {
    uint8_t bus = s_pair.api.bus ? s_pair.api.bus(dev) : 0, address = s_pair.api.address ? s_pair.api.address(dev) : 0;
    Cable *free_one = NULL;
    for (int i = 0; i < MAX_CABLES; ++i) {
        Cable *c = &s_pair.cables[i];
        if (!c->used) {
            if (!free_one) free_one = c;
        } else if (address ? c->bus == bus && c->address == address : c->dev == dev) {
            c->dev = dev;
            return c;
        }
    }
    if (free_one) *free_one = (Cable){ .used = true, .dev = dev, .bus = bus, .address = address };
    return free_one;
}

// Which DualSense are on the cable. New ones are opened here, while the list is valid
static void pair_look(uint64_t now_us) {
    s_pair.look_us = now_us + (somebody_plays() ? SCAN_BUSY_US : SCAN_IDLE_US);
    for (int i = 0; i < MAX_CABLES; ++i) s_pair.cables[i].seen = false;
    libusb_device **list = NULL;
    ssize_t count = s_pair.api.list(&list);
    for (ssize_t i = 0; i < count && list; i++) {
        struct libusb_device_descriptor d;
        if (s_pair.api.descriptor(list[i], &d) != 0 || d.idVendor != PAIR_VID || d.idProduct != PAIR_PID) continue;
        Cable *c = cable_of(list[i]);
        if (!c) continue;
        c->seen = true;
        c->version = d.bcdDevice;
        if (!c->handle && now_us >= c->next_us) pair_open(c, now_us);
    }
    if (list) s_pair.api.free_list(list);
    for (int i = 0; i < MAX_CABLES; ++i) {
        Cable *c = &s_pair.cables[i];
        if (!c->used || c->seen) continue;
        pair_close(c, true);
        memset(c, 0, sizeof(*c)); // unplugged
    }
}

static void pair_watch(Cable *c, uint64_t now_us) {
    const bool busy = somebody_plays();
    c->next_us = now_us + (busy ? WATCH_BUSY_US : WATCH_PERIOD_US);
    if (bt_driver_address_connected(c->info.pad)) {
        pair_close(c, true);
        c->next_us = now_us + SCAN_BUSY_US;
        return;
    }
    uint8_t r[64] = {0};
    int n = 0;
    int rc = s_pair.api.interrupt(c->handle, PAIR_ENDPOINT, r, sizeof(r), &n, busy ? 5 : 8);
    if (rc == 0 && n > 10 && r[0] == 0x01) {
        c->errors = 0;
        c->got_report = true;
        c->no_input = false;
        bool down = (r[10] & 0x01) != 0;
        bool pressed = down && !c->held;
        c->held = down;
        if (!pressed) return;
        s_pair.api.release(c->handle, PAIR_INTERFACE);
        pair_pressed(c, now_us);
        pair_close(c, false);
        c->next_us = now_us + AFTER_PRESS_US;
    } else if (rc != 0 && (uint32_t)rc != 0x80240007U && rc != -7 /* no report in time */) {
        if (++c->errors < MAX_READ_ERRORS) return;
        daemon_log(LOG_LEVEL_INFO, "USB pairing: the DualSense no longer answers on the cable (0x%08X)", (uint32_t)rc);
        pair_close(c, true);
        // Without one report it was plugged in before the kernel change, or it was just unplugged: the next look tells
        if (!c->got_report) c->no_input = true;
        else c->told_press = c->held = false; // unplugged: if it is back before the next look, it is a new one
        c->next_us = now_us + SCAN_BUSY_US;
    }
}

static bool api_load(void) {
    if (s_pair.api_ready) return true;
    UsbPairApi *a = &s_pair.api;
    usb_driver_pair_api(a);
    s_pair.api_ready = a->list && a->free_list && a->descriptor && a->open && a->close && a->detach && a->claim &&
                       a->release && a->interrupt && a->control;
    return s_pair.api_ready;
}

static void close_all(void) {
    for (int i = 0; i < MAX_CABLES; ++i) pair_close(&s_pair.cables[i], true);
    memset(s_pair.cables, 0, sizeof(s_pair.cables));
}

void usb_pair_poll_step(void) {
    uint64_t now_us = daemon_sys_time_us();
    if (!patch_poll(now_us)) {
        close_all();
        return;
    }
    if (!api_load()) return;
    if (now_us >= s_pair.look_us) {
        pair_look(now_us);
        return;
    }
    // At most one in a turn: reading takes a few ms, and others may be playing
    for (int i = 0; i < MAX_CABLES; ++i) {
        s_pair.turn = (s_pair.turn + 1) % MAX_CABLES;
        Cable *c = &s_pair.cables[s_pair.turn];
        if (!c->handle || now_us < c->next_us) continue;
        pair_watch(c, now_us);
        return;
    }
}

void usb_pair_shutdown(void) {
    close_all();
    patch_stop();
}
