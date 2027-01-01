/*
 * DualSense on the cable: pairing and power on with the PS button, FW 12.50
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
#include "log.h"
#include "daemon_syscalls.h"
#include <stdbool.h>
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

#define WATCH_PERIOD_US  16000ULL    // PS is held for longer than this
#define SCAN_IDLE_US     100000ULL   // nobody plays: a short time between the plug and the first read matters
#define SCAN_BUSY_US     1500000ULL  // like usb_driver.c: looking at the bus must not delay another controller
#define AFTER_PRESS_US   3000000ULL  // time to connect over Bluetooth before the cable is read again
#define RETRY_US         5000000ULL
#define MAX_READ_ERRORS  5

// -------------------------------------------------------------
// Kernel, FW 12.50
// -------------------------------------------------------------
// usb_alloc_device gives the DualSense two quirks: 0x3E (no Sony driver) and 0x41 (UA_CNG_NOT_SET_CONFIG, never
// configure). The block that stores 0x41 becomes a shorter loop that leaves this one controller out. Other devices get
// the quirk as before, and the DualSense keeps 0x3E.
#define USB_PATCH_AT   0x4620F8
#define USB_PATCH_SIZE 98
#define USB_PATCH_JUMP 0x6B       // from USB_PATCH_AT + 2 to the code after the block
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
#define PAIR_REGISTER    0x5B2A10
static const uint8_t register_code[48] = {
    0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48,
    0x83, 0xEC, 0x28, 0x48, 0x8D, 0x05, 0x78, 0xA4, 0x1A, 0x02, 0x44, 0x89, 0x4D, 0xB4,
    0x41, 0x89, 0xCE, 0x49, 0x89, 0xD7, 0x48, 0x89, 0xF3, 0x48, 0x8D, 0x15, 0x63, 0x2B,
    0x52, 0x00, 0x48, 0x8D, 0x4D, 0xC0
};
#define PAIR_NAME_SIZE   0x78
#define BT_CONTEXT       0x2612550
#define BT_MODE          0x261C4E8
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
    int action;
    int state; // Output: CODE_*, before the action
};

struct PairState {
    uint64_t pad;        // Input: address of the controller
    uint64_t ctx, local;
    uint32_t started, flags, mode;
    uint32_t registered; // controllers in the list
    uint32_t known;      // this one has an entry
    uint32_t here;       // and it is registered
};

struct PairRegister {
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

static int usb_patch_state(const volatile uint8_t *base) {
    if (!same_code(base + PAIR_REGISTER, register_code, sizeof(register_code))) return CODE_OTHER;
    if (same_code(base + USB_PATCH_AT, usb_patch_from, USB_PATCH_SIZE)) return CODE_ORIGINAL;
    return same_code(base + USB_PATCH_AT, usb_patch_to, USB_PATCH_SIZE) ? CODE_PATCHED : CODE_OTHER;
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
    r->state = usb_patch_state(base);
    if (r->state == CODE_OTHER) return 2;
    if (r->action == PATCH_APPLY && r->state == CODE_ORIGINAL) usb_patch_write(base + USB_PATCH_AT, usb_patch_to);
    if (r->action == PATCH_REMOVE && r->state == CODE_PATCHED) usb_patch_write(base + USB_PATCH_AT, usb_patch_from);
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
    s->ctx = *(volatile uint64_t*)(base + BT_CONTEXT);
    if ((s->ctx >> 48) != 0xFFFF) return 2;
    s->local = *(volatile uint64_t*)(s->ctx + CTX_LOCAL);
    s->started = *(volatile uint32_t*)(s->ctx + CTX_STARTED);
    s->flags = *(volatile uint32_t*)(s->ctx + CTX_FLAGS);
    s->mode = *(volatile uint32_t*)(base + BT_MODE);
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
    if (!same_code((const volatile uint8_t*)base + PAIR_REGISTER, register_code, sizeof(register_code))) return 2;
    // The kernel works on its own stack, as in its call for the DualShock 4
    volatile uint8_t pad[6], cod[3], old_host[6], new_host[6], key[16];
    volatile char name[PAIR_NAME_SIZE];
    for (int i = 0; i < 6; ++i) { pad[i] = r->pad[i]; old_host[i] = r->old_host[i]; new_host[i] = 0; }
    for (int i = 0; i < 3; ++i) cod[i] = r->cod[i];
    for (int i = 0; i < 16; ++i) key[i] = 0;
    for (int i = 0; i < PAIR_NAME_SIZE; ++i) name[i] = r->name[i];
    r->result = ((register_fn)(base + PAIR_REGISTER))((const uint8_t*)pad, (const uint8_t*)cod, (const uint8_t*)old_host,
                                                      PAIR_VID, PAIR_PID, r->version, (const char*)name,
                                                      (uint8_t*)new_host, (uint8_t*)key);
    for (int i = 0; i < 6; ++i) r->new_host[i] = new_host[i];
    for (int i = 0; i < 16; ++i) { r->key[i] = key[i]; key[i] = 0; }
    return 0;
}

// -------------------------------------------------------------
// Kernel change: on, off and crash guard
// -------------------------------------------------------------
// On disk from before the change until the console has survived for a while, as for the pairing fix in bt_driver.c
#define USB_PENDING_FILE "/data/onefamily/usbpair.pending"
#define USB_GUARD_US     30000000ULL

static struct {
    bool     checked;    // looked for USB_PENDING_FILE
    bool     skip;       // the console stopped with it: off until the next start of OneFamily
    bool     tried;
    bool     active;
    uint64_t pending_us; // USB_PENDING_FILE is on disk since then, 0 = no
} s_patch;

static bool guard_write(void) {
    int fd = daemon_sys_open(USB_PENDING_FILE, 0x0001 | 0x0200 | 0x0400 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
    if (fd < 0) return false;
    bool ok = daemon_sys_write(fd, "1\n", 2) == 2;
    if (daemon_syscall(SYS_FSYNC, (long)fd, 0L, 0L) != 0) ok = false;
    daemon_sys_close(fd);
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L);
    return ok;
}

static bool guard_exists(void) {
    int fd = daemon_sys_open(USB_PENDING_FILE, 0 /* O_RDONLY */, 0);
    if (fd < 0) return false;
    daemon_sys_close(fd);
    return true;
}

static void guard_done(void) {
    if (!s_patch.pending_us) return;
    s_patch.pending_us = 0;
    daemon_sys_unlink(USB_PENDING_FILE);
}

static void patch_start(uint64_t now_us) {
    s_patch.tried = true;
    struct UsbPatchRequest req = { PATCH_LOOK, CODE_OTHER };
    long rc = daemon_syscall(SYS_KEXEC, (long)usb_patch_ring0, (long)&req, 0);
    if (rc != 0) {
        daemon_log(LOG_LEVEL_WARN, "USB pairing: kernel code not recognised (rc=%ld), nothing was changed", rc);
        return;
    }
    if (req.state == CODE_ORIGINAL) {
        if (!guard_write()) {
            daemon_sys_unlink(USB_PENDING_FILE);
            daemon_log(LOG_LEVEL_WARN, "USB pairing: crash guard not writable, nothing was changed");
            return;
        }
        s_patch.pending_us = now_us;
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
        struct UsbPatchRequest req = { PATCH_REMOVE, CODE_OTHER };
        long rc = daemon_syscall(SYS_KEXEC, (long)usb_patch_ring0, (long)&req, 0);
        s_patch.active = false;
        daemon_log(rc == 0 ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: off, kernel code restored (rc=%ld)", rc);
    }
    guard_done();
}

static bool patch_poll(uint64_t now_us) {
    if (s_patch.pending_us && now_us - s_patch.pending_us >= USB_GUARD_US) guard_done();
    if (bt_driver_firmware() != 0x1250) return false;
    if (!g_daemon_config.dualsense_usb_pair) {
        if (s_patch.active || s_patch.tried) patch_stop();
        return false;
    }
    if (!s_patch.checked) {
        s_patch.checked = true;
        s_patch.skip = guard_exists();
        if (s_patch.skip) {
            daemon_sys_unlink(USB_PENDING_FILE);
            daemon_log(LOG_LEVEL_WARN, "USB pairing: the console stopped right after the last start, off until the next one");
            daemon_notify("OneFamily: USB pairing off until the next restart");
        }
    }
    if (!s_patch.skip && !s_patch.tried) patch_start(now_us);
    return s_patch.active;
}

// -------------------------------------------------------------
// Controller on the cable
// -------------------------------------------------------------
typedef struct {
    uint64_t pad, host;
    uint8_t  pad_raw[6], cod[3], host_raw[6];
} PairInfo;

static struct {
    UsbPairApi api;
    bool       api_ready;
    libusb_device_handle *handle; // open only while PS is awaited
    PairInfo   info;
    uint16_t   version;
    uint64_t   next_us;
    int        errors;
    bool       got_report;
    bool       held;       // PS still down since the last press
    bool       no_input;   // on the bus, but it sends nothing
    bool       told_press, told_replug;
} s_pair;

static uint64_t address_of(const uint8_t *bytes) {
    uint64_t v = 0;
    for (int i = 5; i >= 0; i--) v = v << 8 | bytes[i];
    return v;
}

static void pair_close(bool claimed) {
    if (!s_pair.handle) return;
    if (claimed) s_pair.api.release(s_pair.handle, PAIR_INTERFACE);
    s_pair.api.close(s_pair.handle);
    s_pair.handle = NULL;
}

static bool pair_read_info(PairInfo *info) {
    uint8_t r[REPORT_PAIRING_LEN] = {0};
    int n = s_pair.api.control(s_pair.handle, 0xA1, 0x01, 0x0300 | REPORT_PAIRING, PAIR_INTERFACE, r, sizeof(r), 1000);
    if (n != REPORT_PAIRING_LEN || r[0] != REPORT_PAIRING) return false;
    memcpy(info->pad_raw, r + 1, 6);
    memcpy(info->cod, r + 7, 3);
    memcpy(info->host_raw, r + 10, 6);
    info->pad = address_of(info->pad_raw);
    info->host = address_of(info->host_raw);
    return info->pad != 0 && info->pad != 0xFFFFFFFFFFFFULL;
}

static bool pair_write(const uint8_t *report, int len) {
    return s_pair.api.control(s_pair.handle, 0x21, 0x09, 0x0300 | report[0], PAIR_INTERFACE, (unsigned char*)report,
                              (uint16_t)len, 1000) == len;
}

static void pair_bluetooth(bool on) {
    uint8_t r[REPORT_BLUETOOTH_LEN] = { REPORT_BLUETOOTH, on ? 1 : 2 };
    bool ok = pair_write(r, sizeof(r));
    daemon_log(ok ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: Bluetooth of the controller %s%s", ok ? "" : "NOT turned ",
               on ? "on" : "off");
}

static bool pair_kernel_state(uint64_t pad, struct PairState *s) {
    memset(s, 0, sizeof(*s));
    s->pad = pad;
    return daemon_syscall(SYS_KEXEC, (long)read_pair_state_ring0, (long)s, 0) == 0;
}

// What the kernel function checks before it registers anything. It can wait 60 s for "started", and with a full list
// it uses a null pointer.
static bool pair_kernel_ready(const struct PairState *s) {
    return (s->ctx >> 48) == 0xFFFF && s->local && s->started && !(s->flags & 4) &&
           ((s->flags & 0x11000) || s->mode == 0x80000) && (s->known || s->registered < RECORD_COUNT);
}

// Registers the controller in the console and gives it the link key
static bool pair_with_console(void) {
    static struct PairRegister reg;
    memset(&reg, 0, sizeof(reg));
    memcpy(reg.pad, s_pair.info.pad_raw, 6);
    memcpy(reg.cod, s_pair.info.cod, 3);
    memcpy(reg.old_host, s_pair.info.host_raw, 6);
    memcpy(reg.name, PAIR_NAME, sizeof(PAIR_NAME));
    reg.version = s_pair.version;
    daemon_syscall(SYS_SYNC, 0L, 0L, 0L); // keep the log if the console stops
    long rc = daemon_syscall(SYS_KEXEC, (long)register_ring0, (long)&reg, 0);
    bool ok = rc == 0 && reg.result > 0, sent = false;
    uint64_t new_host = address_of(reg.new_host);
    if (ok) {
        uint8_t r[REPORT_SET_LEN] = { REPORT_SET_PAIRING };
        memcpy(r + 1, reg.new_host, 6);
        memcpy(r + 7, reg.key, 16);
        sent = pair_write(r, sizeof(r));
        memset(r, 0, sizeof(r));
        __asm__ volatile("" :: "r"(r) : "memory"); // the key is really cleared
    }
    int result = reg.result;
    memset(&reg, 0, sizeof(reg));
    bool taken = sent && pair_read_info(&s_pair.info) && s_pair.info.host == new_host;
    daemon_log(taken ? LOG_LEVEL_INFO : LOG_LEVEL_WARN, "USB pairing: registered rc=%ld result=%d, key sent=%d, taken=%d",
               rc, result, sent, taken);
    return taken;
}

static void pair_pressed(void) {
    struct PairState state;
    if (!pair_read_info(&s_pair.info) || !pair_kernel_state(s_pair.info.pad, &state)) {
        daemon_log(LOG_LEVEL_WARN, "USB pairing: PS pressed, but the controller or the kernel could not be read");
        return;
    }
    if (bt_driver_address_connected(s_pair.info.pad)) return;
    bool paired = state.here && s_pair.info.host == state.local;
    daemon_log(LOG_LEVEL_INFO, "USB pairing: PS pressed, %s (started=%u, flags=0x%X, mode=0x%X, registered=%u)",
               paired ? "already paired with this console" : "not paired with this console", state.started, state.flags,
               state.mode, state.registered);
    if (!pair_kernel_ready(&state)) {
        daemon_notify("OneFamily: the PS4 cannot pair the DualSense now");
        return;
    }
    if (!paired) {
        // Seen once while the controller was connected to a PS5: it takes the change only after that connection ends
        if (!pair_with_console()) {
            daemon_notify("OneFamily: DualSense not paired yet, press PS again");
            return;
        }
        daemon_notify("OneFamily: DualSense paired with this PS4");
    }
    // PS went over the cable, so the controller did not call the console
    pair_bluetooth(true);
}

static bool pair_open(void) {
    libusb_device **list = NULL, *found = NULL;
    int seen = 0;
    ssize_t count = s_pair.api.list(&list);
    for (ssize_t i = 0; i < count && list; i++) {
        struct libusb_device_descriptor d;
        if (s_pair.api.descriptor(list[i], &d) != 0 || d.idVendor != PAIR_VID || d.idProduct != PAIR_PID) continue;
        found = list[i];
        s_pair.version = d.bcdDevice;
        seen++;
    }
    if (seen == 0) s_pair.held = s_pair.no_input = s_pair.told_press = s_pair.told_replug = false; // unplugged
    // With two the right one is not known
    if (seen == 1 && s_pair.api.open(found, &s_pair.handle) != 0) s_pair.handle = NULL;
    if (list) s_pair.api.free_list(list);
    return s_pair.handle != NULL;
}

static void pair_look(uint64_t now_us) {
    s_pair.next_us = now_us + (usb_driver_is_connected() || bt_driver_is_connected() ? SCAN_BUSY_US : SCAN_IDLE_US);
    if (!pair_open()) return;
    struct PairState state;
    if (!pair_read_info(&s_pair.info) || bt_driver_address_connected(s_pair.info.pad)) {
        pair_close(false);
        s_pair.next_us = now_us + SCAN_BUSY_US; // it charges while it is in use
        return;
    }
    if (s_pair.no_input && !s_pair.told_replug) {
        s_pair.told_replug = true;
        daemon_notify("OneFamily: unplug the DualSense and plug it in again to use PS");
    }
    s_pair.api.detach(s_pair.handle, PAIR_INTERFACE); // fails when nobody has it
    if (s_pair.api.claim(s_pair.handle, PAIR_INTERFACE) != 0) {
        pair_close(false);
        s_pair.no_input = true;
        s_pair.next_us = now_us + RETRY_US;
        return;
    }
    s_pair.errors = 0;
    s_pair.got_report = false;
    if (!s_pair.told_press && !s_pair.no_input && pair_kernel_state(s_pair.info.pad, &state)) {
        s_pair.told_press = true;
        bool paired = state.here && s_pair.info.host == state.local;
        // Before anything else: from here on PS only goes over the cable. Once per plug (told_press), or it would
        // cut a slow connection
        if (!paired) pair_bluetooth(false);
        daemon_log(LOG_LEVEL_INFO, "USB pairing: DualSense on the cable, %s", paired ? "paired with this console" : "from another console");
        if (!paired) daemon_notify("OneFamily: press PS to use this DualSense on the PS4");
    }
    s_pair.next_us = 0;
}

static void pair_watch(uint64_t now_us) {
    s_pair.next_us = now_us + WATCH_PERIOD_US;
    if (bt_driver_address_connected(s_pair.info.pad)) {
        pair_close(true);
        s_pair.next_us = now_us + SCAN_BUSY_US;
        return;
    }
    uint8_t r[64] = {0};
    int n = 0;
    int rc = s_pair.api.interrupt(s_pair.handle, PAIR_ENDPOINT, r, sizeof(r), &n, 8);
    if (rc == 0 && n > 10 && r[0] == 0x01) {
        s_pair.errors = 0;
        s_pair.got_report = true;
        s_pair.no_input = false;
        bool down = (r[10] & 0x01) != 0;
        bool pressed = down && !s_pair.held;
        s_pair.held = down;
        if (!pressed) return;
        s_pair.api.release(s_pair.handle, PAIR_INTERFACE);
        pair_pressed();
        pair_close(false);
        s_pair.next_us = now_us + AFTER_PRESS_US;
    } else if (rc != 0 && (uint32_t)rc != 0x80240007U && rc != -7 /* no report in time */) {
        if (++s_pair.errors < MAX_READ_ERRORS) return;
        daemon_log(LOG_LEVEL_INFO, "USB pairing: the DualSense no longer answers on the cable (0x%08X)", (uint32_t)rc);
        pair_close(true);
        // Without one report it was plugged in before the kernel change, or it was just unplugged: the next look tells
        if (!s_pair.got_report) s_pair.no_input = true;
        s_pair.next_us = now_us + SCAN_BUSY_US;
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

void usb_pair_poll_step(void) {
    uint64_t now_us = daemon_sys_time_us();
    if (!patch_poll(now_us)) {
        pair_close(true);
        return;
    }
    if (now_us < s_pair.next_us || !api_load()) return;
    if (s_pair.handle) pair_watch(now_us);
    else pair_look(now_us);
}

void usb_pair_shutdown(void) {
    pair_close(true);
    patch_stop();
}
