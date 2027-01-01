/*
 * USB mouse and keyboard as one virtual DualShock 4.
 *
 * The interfaces are taken from the PS4 and read all at the same time: a mouse that lies still must not hold back
 * the keyboard, or a controller. The virtual pad is only created when somebody presses a key or a mouse button, so a
 * keyboard that is always connected does not ask "Who is using this controller?" at every start.
 */

#include "kbm.h"
#include "app_link.h"
#include "controller_detect.h"
#include "daemon_syscalls.h"
#include "log.h"
#include "onefamily_kbm.h"
#include "usb_driver.h"
#include "vpad.h"

#define KBM_PAD_KEY         100         // device key of the virtual pad, the USB controllers use 0..15
#define KBM_MAX_INTERFACES  8
#define KBM_MAX_DEVICES     4
#define KBM_MAX_FIELDS      40
#define KBM_BUFFER          256
#define KBM_STEP_US         4500        // the virtual pad takes sticks 250 times per second
#define KBM_LEARN_US        9000000ULL  // the app gives up after 8 s
#define KBM_RETRY_US        15000000ULL
#define KBM_WAIT_US         3000000ULL  // for what could be a controller: usb_driver.c comes first
#define KBM_TRY_FILE        "/data/onefamily/kbm.async"
#define USBD_NO_DEVICE      ((int32_t)0x80240004)
#define USBD_TIMEOUT        ((int32_t)0x80240007)

typedef struct {
    int32_t (*GetDeviceDescriptor)(libusb_device *, struct libusb_device_descriptor *);
    ssize_t (*GetDeviceList)(libusb_device ***);
    void    (*FreeDeviceList)(libusb_device **);
    uint8_t (*GetBusNumber)(libusb_device *);
    uint8_t (*GetDeviceAddress)(libusb_device *);
    int32_t (*Open)(libusb_device *, libusb_device_handle **);
    void    (*Close)(libusb_device_handle *);
    int32_t (*DetachKernelDriver)(libusb_device_handle *, int32_t);
    int32_t (*ClaimInterface)(libusb_device_handle *, int32_t);
    int32_t (*ReleaseInterface)(libusb_device_handle *, int32_t);
    int32_t (*CheckConnected)(libusb_device_handle *);
    int32_t (*ClearHalt)(libusb_device_handle *, uint8_t);
    int32_t (*ControlTransfer)(libusb_device_handle *, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char *, uint16_t, uint32_t);
    int32_t (*InterruptTransfer)(libusb_device_handle *, uint8_t, uint8_t *, int32_t, int32_t *, uint32_t);
    struct libusb_transfer *(*AllocTransfer)(int32_t);
    int32_t (*SubmitTransfer)(struct libusb_transfer *);
    int32_t (*CancelTransfer)(struct libusb_transfer *);
    void    (*FillInterruptTransfer)(struct libusb_transfer *, libusb_device_handle *, unsigned char, unsigned char *, int32_t,
                                     libusb_transfer_cb_fn, void *, uint32_t);
    int32_t (*HandleEventsTimeout)(void *);
} UsbdApi;
static UsbdApi usbd;

// One part of a report: keys as bits, a list of the keys that are down, mouse buttons, or a movement
typedef struct {
    enum { F_KEYS, F_KEY_LIST, F_BUTTONS, F_X, F_Y, F_WHEEL } kind;
    uint8_t report_id, bits;
    uint16_t offset, count;     // in bits, without the report ID
    uint16_t first;             // first key or button
    int32_t min;                // F_KEY_LIST: value of the first key
    bool is_signed;
} Field;

typedef struct Interface Interface;

// Belongs to libSceUsbd until the callback says that it is done, also when the interface is closed
typedef struct {
    struct libusb_transfer *transfer;
    Interface *owner;           // NULL = closed, what arrives is ignored
    volatile bool pending;
    uint8_t data[KBM_BUFFER];
} Reader;

struct Interface {
    bool open;
    int device;
    uint8_t number, endpoint, interval;
    int read_len;
    Field fields[KBM_MAX_FIELDS];
    int field_count;
    bool has_ids, mouse;
    uint16_t down[OF_KEY_COUNT];    // report that says so + 1, 0 = up
    Reader *reader;
    volatile bool stalled, gone;
    volatile int errors;
    uint64_t retry_us;
    int logged;
};

typedef struct {
    libusb_device *dev;
    libusb_device_handle *handle;
    uint8_t bus, address;
    uint16_t vid, pid;
} Device;

// What is known about a device that has a keyboard or a mouse, until it is unplugged
typedef struct {
    uint16_t vid, pid;
    uint8_t bus, address;
    bool present, ignored;
    bool boot;                  // says by itself that it is one, for every BIOS
    bool keyboard, mouse;       // found in the format of the others, once it was opened
    int tries;
    uint64_t retry_us;
} Known;

static OfKbmConfig s_config;
static OfKbmState s_state;
static Device s_devices[KBM_MAX_DEVICES];
static Interface s_interfaces[KBM_MAX_INTERFACES];
static Reader s_readers[KBM_MAX_INTERFACES * 2];
static Known s_known[16];
static int s_known_count;
static bool s_keyboard, s_mouse, s_failed;

static uint8_t s_down[OF_KEY_COUNT];        // all interfaces together, without the ignored ones
static uint8_t s_ignored[OF_KEY_COUNT];     // until it is released
static uint8_t s_tapped[OF_KEY_COUNT];      // went down since the last step
static int s_dx, s_dy, s_wheel;
static uint8_t s_pad_down[OF_KEY_COUNT];    // for the next step of the virtual pad: also a tap that is over already
static int s_pad_dx, s_pad_dy, s_pad_wheel;

static int s_slot = -1;
static bool s_wanted;                       // somebody pressed a key: open the virtual pad
static uint64_t s_open_us, s_step_us, s_scan_us, s_check_us;
static int s_learn_id;
static uint64_t s_learn_until_us;

// Reading everything at once is new on this console: tried once, then known. Not again after a crash
static enum { ASYNC_UNKNOWN, ASYNC_WORKS, ASYNC_OFF } s_async;
static uint64_t s_async_since_us;
static bool s_async_read;                   // something arrived that way

/* ---- Report descriptor ---- */

static int parse_descriptor(Interface *f, const uint8_t *d, int n, bool *gamepad) {
    struct { uint16_t page; int32_t min, max; uint32_t size, count; uint8_t id; } g = { 0 }, stack[4];
    uint16_t offsets[256] = { 0 };
    uint32_t usages[32], first = 0, last = 0;
    int usage_count = 0, depth = 0, longest = 0;
    bool range = false;
    f->field_count = 0;
    f->has_ids = false;
    for (int i = 0; i < n;) {
        uint8_t p = d[i];
        if (p == 0xFE) { // long item
            if (i + 1 >= n) return 0;
            i += 3 + d[i + 1];
            continue;
        }
        int size = (p & 3) == 3 ? 4 : p & 3, tag = p & 0xFC;
        if (i + 1 + size > n) return 0;
        uint32_t v = 0;
        for (int b = 0; b < size; b++) v |= (uint32_t)d[i + 1 + b] << (8 * b);
        int32_t sv = size == 1 ? (int8_t)v : size == 2 ? (int16_t)v : (int32_t)v;
        uint32_t usage = size == 4 ? v : ((uint32_t)g.page << 16) | v;
        i += 1 + size;
        switch (tag) {
        case 0x04: g.page = (uint16_t)v; break;
        case 0x14: g.min = sv; break;
        case 0x24: g.max = g.min >= 0 ? (int32_t)v : sv; break;
        case 0x74: g.size = v; break;
        case 0x94: g.count = v; break;
        case 0x84: g.id = (uint8_t)v; f->has_ids = true; break;
        case 0xA4: if (depth < 4) stack[depth] = g; depth++; break;
        case 0xB4: if (depth > 0 && --depth < 4) g = stack[depth]; break;
        case 0x08: if (usage_count < 32) usages[usage_count++] = usage; break;
        case 0x18: first = usage; range = true; break;
        case 0x28: last = usage; range = true; break;
        case 0xA0: // collection
            if (usage_count > 0 && (usages[0] == 0x00010004 || usages[0] == 0x00010005)) *gamepad = true;
            break;
        case 0x80: { // input
            if (g.size > 32 || g.count > 4096) return 0;
            uint16_t at = offsets[g.id];
            uint32_t end = at + g.size * g.count;
            if (end > (KBM_BUFFER - 1) * 8) return 0;
            offsets[g.id] = (uint16_t)end;
            if ((int)end > longest) longest = (int)end;
            if ((v & 1) || g.size == 0) break; // padding
            Field field = { .report_id = g.id, .bits = (uint8_t)g.size, .offset = at, .count = (uint16_t)g.count, .min = g.min, .is_signed = g.min < 0 };
            uint32_t start = range ? first : usage_count ? usages[0] : 0;
            if (!(v & 2)) { // list
                if (start >> 16 != 7) break;
                field.kind = F_KEY_LIST;
                field.first = (uint16_t)start;
                if (f->field_count < KBM_MAX_FIELDS) f->fields[f->field_count++] = field;
                break;
            }
            if (range && (start >> 16 == 7 || start >> 16 == 9)) {
                field.kind = start >> 16 == 7 ? F_KEYS : F_BUTTONS;
                field.first = (uint16_t)start;
                if (last >= first && field.count > last - first + 1) field.count = (uint16_t)(last - first + 1);
                if (f->field_count < KBM_MAX_FIELDS) f->fields[f->field_count++] = field;
                break;
            }
            uint32_t named = !range ? (uint32_t)usage_count : last >= first ? last - first + 1 : 1;
            for (uint32_t k = 0; k < g.count && named > 0; k++) { // one usage per value
                uint32_t at_usage = k < named ? k : named - 1, u = range ? first + at_usage : usages[at_usage];
                field.offset = (uint16_t)(at + k * g.size);
                field.count = 1;
                field.first = (uint16_t)u;
                if (u >> 16 == 7) field.kind = F_KEYS;
                else if (u >> 16 == 9) field.kind = F_BUTTONS;
                else if ((v & 4) && u == 0x00010030) field.kind = F_X; // only movements, not positions
                else if ((v & 4) && u == 0x00010031) field.kind = F_Y;
                else if ((v & 4) && u == 0x00010038) field.kind = F_WHEEL;
                else continue;
                if (k >= named && field.kind >= F_X) break;
                if (f->field_count < KBM_MAX_FIELDS) f->fields[f->field_count++] = field;
            }
            break;
        }
        default: break;
        }
        if ((p & 0x0C) == 0) { // main item: the local ones are used up
            usage_count = 0;
            first = last = 0;
            range = false;
        }
    }
    return (longest + 7) / 8 + (f->has_ids ? 1 : 0);
}

static bool has_field(const Interface *f, int kind) {
    for (int i = 0; i < f->field_count; i++) if ((int)f->fields[i].kind == kind) return true;
    return false;
}

// The simple format that every BIOS understands
static void boot_fields(Interface *f, bool mouse) {
    static const Field KEYBOARD[] = { { F_KEYS, 0, 1, 0, 8, 0xE0, 0, false }, { F_KEY_LIST, 0, 8, 16, 6, 0, 0, false } };
    static const Field MOUSE[] = { { F_BUTTONS, 0, 1, 0, 5, 1, 0, false }, { F_X, 0, 8, 8, 1, 0x30, 0, true },
                                   { F_Y, 0, 8, 16, 1, 0x31, 0, true }, { F_WHEEL, 0, 8, 24, 1, 0x38, 0, true } };
    f->has_ids = false;
    f->field_count = mouse ? 4 : 2;
    memcpy(f->fields, mouse ? MOUSE : KEYBOARD, mouse ? sizeof(MOUSE) : sizeof(KEYBOARD));
}

/* ---- Reports ---- */

static int32_t field_value(const Field *f, int index, const uint8_t *data, int len) {
    uint32_t at = f->offset + (uint32_t)index * f->bits, v = 0;
    if ((at + f->bits + 7) / 8 > (uint32_t)len) return 0;
    for (int b = 0; b < f->bits; b++) v |= (uint32_t)((data[(at + b) / 8] >> ((at + b) % 8)) & 1) << b;
    if (f->is_signed && f->bits < 32 && (v >> (f->bits - 1)) & 1) v |= ~0u << f->bits;
    return (int32_t)v;
}

static void set_down(Interface *f, int key, uint16_t source) {
    if (key >= 4 && key < OF_KEY_COUNT) f->down[key] = source; // 1..3 are errors, not keys
}

static void handle_report(Interface *f, const uint8_t *data, int len) {
    uint8_t id = 0;
    if (f->has_ids) {
        if (len < 2) return;
        id = *data++;
        len--;
    }
    bool keys = false;
    for (int i = 0; i < f->field_count; i++) {
        const Field *field = &f->fields[i];
        if (field->report_id != id) continue;
        keys |= field->kind <= F_BUTTONS;
        // Too many keys at once: the keyboard does not know which ones are down
        if (field->kind == F_KEY_LIST && field_value(field, 0, data, len) - field->min + field->first == 1) return;
    }
    uint16_t source = (uint16_t)(id + 1);
    uint16_t before[OF_KEY_COUNT];
    if (keys) {
        memcpy(before, f->down, sizeof(before));
        for (int k = 0; k < OF_KEY_COUNT; k++) if (f->down[k] == source) f->down[k] = 0;
    }
    for (int i = 0; i < f->field_count; i++) {
        const Field *field = &f->fields[i];
        if (field->report_id != id) continue;
        if (field->kind == F_X) __atomic_fetch_add(&s_dx, field_value(field, 0, data, len), __ATOMIC_RELAXED);
        else if (field->kind == F_Y) __atomic_fetch_add(&s_dy, field_value(field, 0, data, len), __ATOMIC_RELAXED);
        else if (field->kind == F_WHEEL) __atomic_fetch_add(&s_wheel, field_value(field, 0, data, len), __ATOMIC_RELAXED);
        else for (int k = 0; k < field->count; k++) {
            int32_t v = field_value(field, k, data, len);
            if (field->kind == F_KEY_LIST) {
                if (v >= field->min && v - field->min + field->first <= 0xFF) set_down(f, v - field->min + field->first, source);
            } else if (v && field->kind == F_KEYS) {
                if (field->first + k <= 0xFF) set_down(f, field->first + k, source);
            } else if (v && field->first + k >= 1 && field->first + k <= 5) {
                set_down(f, OF_MOUSE_LEFT + field->first + k - 1, source);
            }
        }
    }
    if (!keys) return;
    for (int k = 0; k < OF_KEY_COUNT; k++) if (f->down[k] && !before[k]) s_tapped[k] = 1;
}

static void log_report(Interface *f, const uint8_t *data, int len) {
    if (f->logged >= 3) return;
    f->logged++;
    // Never what is typed, only that something arrives
    if (!f->mouse) daemon_log(LOG_LEVEL_INFO, "Keyboard IF %d: report of %d bytes", f->number, len);
    else daemon_log(LOG_LEVEL_INFO, "Mouse IF %d: report of %d bytes: %02X %02X %02X %02X %02X %02X %02X %02X", f->number, len,
                    data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7]);
}

/* ---- Reading ---- */

static void received(Interface *f, const uint8_t *data, int len) {
    f->errors = 0;
    if (len <= 0) return;
    log_report(f, data, len);
    handle_report(f, data, len);
}

static void async_works(void) {
    if (s_async != ASYNC_UNKNOWN) return;
    s_async = ASYNC_WORKS;
    daemon_sys_unlink(KBM_TRY_FILE);
    daemon_log(LOG_LEVEL_INFO, "Mouse and keyboard: reading in the background works");
}

static void on_transfer(struct libusb_transfer *t) {
    Reader *reader = (Reader *)t->user_data;
    Interface *f = reader->owner;
    reader->pending = false;
    if (!f) return;
    if (t->status == LIBUSB_TRANSFER_CANCELLED) return;
    if (t->status == LIBUSB_TRANSFER_NO_DEVICE) { f->gone = true; return; }
    if (t->status == LIBUSB_TRANSFER_STALL) { f->stalled = true; f->errors++; return; }
    if (t->status == LIBUSB_TRANSFER_COMPLETED) {
        s_async_read = true;
        received(f, reader->data, t->actual_length);
    } else if (t->status != LIBUSB_TRANSFER_TIMED_OUT) { // again from the main loop, not at once
        if (f->errors++ == 0) daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: IF %d ended with status %d", f->number, (int)t->status);
        return;
    }
    async_works();
    memset(reader->data, 0, sizeof(reader->data));
    t->timeout = 0; // the first one ended by itself, to know that this works
    if (usbd.SubmitTransfer(t) == 0) reader->pending = true;
    else f->errors++;
}

static void handle_events(void) {
    int64_t zero[2] = { 0, 0 }; // struct timeval: do not wait
    usbd.HandleEventsTimeout(zero);
}

static bool start_reading(Interface *f) {
    Reader *r = f->reader;
    if (!r) {
        for (size_t i = 0; i < sizeof(s_readers) / sizeof(s_readers[0]) && !r; i++) {
            if (!s_readers[i].pending && !s_readers[i].owner) r = &s_readers[i];
        }
        if (!r) return false;
        if (!r->transfer) r->transfer = usbd.AllocTransfer(0);
        if (!r->transfer) return false;
        r->owner = f;
        f->reader = r;
    }
    memset(r->data, 0, sizeof(r->data));
    usbd.FillInterruptTransfer(r->transfer, s_devices[f->device].handle, f->endpoint, r->data, f->read_len, on_transfer, r,
                               s_async == ASYNC_UNKNOWN ? 500 : 0);
    r->pending = true; // the callback can come before the function returns
    if (usbd.SubmitTransfer(r->transfer) == 0) return true;
    r->pending = false;
    return false;
}

// False = libSceUsbd still has the transfer, so the device cannot be closed
static bool stop_reading(Interface *f) {
    Reader *r = f->reader;
    f->reader = NULL;
    if (!r) return true;
    r->owner = NULL;
    if (!r->pending) return true;
    usbd.CancelTransfer(r->transfer);
    for (int i = 0; i < 100 && r->pending; i++) {
        handle_events();
        if (r->pending) daemon_sys_usleep(2000);
    }
    if (r->pending) daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: a transfer of IF %d did not end", f->number);
    return !r->pending;
}

static void read_in_turn(Interface *f) {
    static uint8_t data[KBM_BUFFER];
    int32_t len = 0;
    int wait = f->interval + 1;
    if (wait > 8) wait = 8;
    memset(data, 0, sizeof(data));
    int32_t ret = usbd.InterruptTransfer(s_devices[f->device].handle, f->endpoint, data, f->read_len, &len, (uint32_t)wait);
    if (ret == 0) received(f, data, len);
    else if (ret == USBD_NO_DEVICE) f->gone = true;
    else if (ret != USBD_TIMEOUT) { f->errors++; f->stalled = true; }
}

static void turn_async_off(const char *why) {
    for (int i = 0; i < KBM_MAX_INTERFACES; i++) {
        Interface *f = &s_interfaces[i];
        if (!f->open) continue;
        stop_reading(f);
        f->errors = 0;
        f->retry_us = 0;
    }
    s_async = ASYNC_OFF;
    daemon_sys_unlink(KBM_TRY_FILE);
    daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: %s, reading in turn", why);
}

static void read_all_interfaces(uint64_t now) {
    static int turn;
    if (s_async != ASYNC_OFF) handle_events();
    if (s_async == ASYNC_UNKNOWN && s_async_since_us && now - s_async_since_us > 3000000ULL) {
        turn_async_off("no answer in the background");
    }
    bool keyboard_read = false;
    int first = turn + 1; // after the one of the last time
    for (int n = 0; n < KBM_MAX_INTERFACES; n++) {
        Interface *f = &s_interfaces[(first + n) % KBM_MAX_INTERFACES];
        if (!f->open || f->gone || now < f->retry_us) continue;
        if (f->stalled) {
            f->stalled = false;
            if (usbd.ClearHalt) usbd.ClearHalt(s_devices[f->device].handle, f->endpoint);
        }
        if (s_async == ASYNC_OFF) {
            // The mouse every time, one of the others in between
            if (!f->mouse && keyboard_read) continue;
            if (!f->mouse) {
                keyboard_read = true;
                turn = (int)(f - s_interfaces);
            }
            read_in_turn(f);
            if (f->errors) f->retry_us = now + 10000;
        } else if (!f->reader || !f->reader->pending) {
            if (f->errors && !f->retry_us) { f->retry_us = now + 10000; continue; }
            f->retry_us = 0;
            if (s_async == ASYNC_UNKNOWN && !s_async_since_us) {
                int fd = daemon_sys_open(KBM_TRY_FILE, 0x0001 | 0x0200 | 0x0400 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
                if (fd >= 0) daemon_sys_close(fd);
                s_async_since_us = now;
            }
            if (start_reading(f)) continue;
            f->errors++;
            if (s_async != ASYNC_UNKNOWN) continue;
            if (usbd.CheckConnected && usbd.CheckConnected(s_devices[f->device].handle) != 0) f->gone = true;
            else turn_async_off("reading in the background is refused");
        }
    }
}

/* ---- Devices ---- */

static void close_device(int index) {
    Device *d = &s_devices[index];
    bool idle = true;
    if (!d->handle) return;
    for (int i = 0; i < KBM_MAX_INTERFACES; i++) {
        Interface *f = &s_interfaces[i];
        if (!f->open || f->device != index) continue;
        if (!stop_reading(f)) idle = false;
        if (usbd.ReleaseInterface) usbd.ReleaseInterface(d->handle, f->number);
        f->open = false;
    }
    if (idle) usbd.Close(d->handle);
    daemon_log(LOG_LEVEL_INFO, "Mouse and keyboard: 0x%04X:0x%04X closed", d->vid, d->pid);
    memset(d, 0, sizeof(*d));
}

static void close_pad(void) {
    if (s_slot >= 0) vpad_slot_close(s_slot);
    s_slot = -1;
    s_wanted = false;
    memset(&s_state, 0, sizeof(s_state));
}

static bool is_ready(void) {
    for (int i = 0; i < KBM_MAX_DEVICES; i++) if (s_devices[i].handle) return true;
    return false;
}

// Reads what the interface sends; 0 = neither a keyboard nor a mouse, -1 = no answer
static int describe(libusb_device_handle *h, const struct libusb_interface_descriptor *alt, Interface *f, bool *gamepad) {
    static uint8_t data[1024];
    int len = usbd.ControlTransfer(h, 0x81, 0x06, 0x2200, alt->bInterfaceNumber, data, sizeof(data), 500);
    if (len <= 0) return -1;
    for (int i = 0; i < len && i < 256; i += 32) {
        char hex[65];
        int n = len - i < 32 ? len - i : 32;
        for (int k = 0; k < n; k++) snprintf(hex + k * 2, 3, "%02X", data[i + k]);
        daemon_log(LOG_LEVEL_INFO, "  IF %d descriptor +%d: %s", alt->bInterfaceNumber, i, hex);
    }
    int bytes = parse_descriptor(f, data, len, gamepad);
    f->mouse = has_field(f, F_X) && has_field(f, F_Y);
    if (bytes <= 0) return -1;
    return f->mouse || has_field(f, F_KEYS) || has_field(f, F_KEY_LIST) ? bytes : 0;
}

static void prepare(libusb_device_handle *h, const struct libusb_interface_descriptor *alt, Interface *f, int bytes, int packet) {
    if (alt->bInterfaceSubClass == 1) {
        // The PS4 may have chosen the simple format: ask for the complete one, with the wheel and the side buttons
        uint8_t protocol = 1;
        int ret = usbd.ControlTransfer(h, 0x21, 0x0B, bytes > 0 ? 1 : 0, alt->bInterfaceNumber, NULL, 0, 200);
        if (ret < 0 && usbd.ControlTransfer(h, 0xA1, 0x03, 0, alt->bInterfaceNumber, &protocol, 1, 200) != 1) protocol = 1;
        if (bytes <= 0 || protocol == 0) {
            boot_fields(f, alt->bInterfaceProtocol == 2);
            f->mouse = alt->bInterfaceProtocol == 2;
            bytes = 8;
        }
        daemon_log(LOG_LEVEL_INFO, "  IF %d format: request=0x%08X, active=%d, %d fields", alt->bInterfaceNumber, ret, protocol, f->field_count);
    }
    if (!f->mouse) usbd.ControlTransfer(h, 0x21, 0x0A, 0, alt->bInterfaceNumber, NULL, 0, 200); // report only when something changes
    if (packet < 1 || packet > KBM_BUFFER) packet = 8;
    f->read_len = (bytes + packet - 1) / packet * packet;
    if (f->read_len < packet) f->read_len = packet;
    if (f->read_len > KBM_BUFFER) f->read_len = KBM_BUFFER / packet * packet;
}

static const struct libusb_endpoint_descriptor *input_endpoint(const struct libusb_interface_descriptor *alt) {
    for (int k = 0; k < alt->bNumEndpoints; k++) {
        if ((alt->endpoint[k].bmAttributes & 3) == 3 && (alt->endpoint[k].bEndpointAddress & 0x80)) return &alt->endpoint[k];
    }
    return NULL;
}

// Takes the keyboard and mouse interfaces from the PS4. Everything else of the device stays there
static void open_device(libusb_device *dev, const struct libusb_config_descriptor *cfg, Known *known) {
    int index = 0;
    while (index < KBM_MAX_DEVICES && s_devices[index].handle) index++;
    if (index == KBM_MAX_DEVICES) return;
    libusb_device_handle *h = NULL;
    int ret = usbd.Open(dev, &h);
    if (ret != 0 || !h) {
        if (known->tries++ == 0) daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: 0x%04X:0x%04X cannot be opened (0x%08X)", known->vid, known->pid, ret);
        known->retry_us = known->tries < 5 ? 0 : daemon_sys_time_us() + KBM_RETRY_US;
        if (known->boot) s_failed = known->tries >= 5;
        return;
    }
    daemon_log(LOG_LEVEL_INFO, "Mouse and keyboard: looking at 0x%04X:0x%04X", known->vid, known->pid);

    static Interface found[KBM_MAX_INTERFACES];
    int count = 0;
    bool gamepad = false, silent = false, keys = false, mouse = false;
    for (int i = 0; i < cfg->bNumInterfaces && count < KBM_MAX_INTERFACES; i++) {
        const struct libusb_interface_descriptor *alt = &cfg->interface[i].altsetting[0];
        const struct libusb_endpoint_descriptor *ep = cfg->interface[i].num_altsetting > 0 && alt->bInterfaceClass == 0x03 /* HID */ ? input_endpoint(alt) : NULL;
        if (!ep) continue;
        Interface *f = &found[count];
        memset(f, 0, sizeof(*f));
        int bytes = describe(h, alt, f, &gamepad);
        bool boot = alt->bInterfaceSubClass == 1 && (alt->bInterfaceProtocol == 1 || alt->bInterfaceProtocol == 2);
        if (bytes < 0) silent = true;
        if (bytes == 0 || (bytes < 0 && !boot)) continue;
        f->device = index;
        f->number = alt->bInterfaceNumber;
        f->endpoint = ep->bEndpointAddress;
        f->interval = ep->bInterval;
        f->read_len = bytes;    // prepare() needs both once the interface is ours
        f->logged = i;
        // A gaming mouse also has a keyboard for its extra buttons: what comes first counts
        if (f->mouse) mouse = true;
        if (!mouse || (count == 0 && (has_field(f, F_KEYS) || has_field(f, F_KEY_LIST)))) keys = true;
        count++;
    }
    if (gamepad || count == 0 || (silent && known->tries < 2)) {
        usbd.Close(h);
        known->tries++;
        // Some do not answer right after they are plugged in
        known->ignored = gamepad || !silent || (count == 0 && known->tries >= 2);
        if (known->ignored) daemon_log(LOG_LEVEL_INFO, "Mouse and keyboard: 0x%04X:0x%04X is %s, left alone", known->vid, known->pid, gamepad ? "a controller" : silent ? "silent" : "neither");
        return;
    }

    int claimed = 0;
    for (int i = 0; i < count; i++) {
        int slot = 0;
        while (slot < KBM_MAX_INTERFACES && s_interfaces[slot].open) slot++;
        if (slot == KBM_MAX_INTERFACES) break;
        const struct libusb_interface_descriptor *alt = &cfg->interface[found[i].logged].altsetting[0];
        int detach = usbd.DetachKernelDriver ? usbd.DetachKernelDriver(h, alt->bInterfaceNumber) : -1;
        int claim = usbd.ClaimInterface(h, alt->bInterfaceNumber);
        daemon_log(LOG_LEVEL_INFO, "  IF %d (%s): detach=0x%08X, claim=0x%08X", alt->bInterfaceNumber, found[i].mouse || alt->bInterfaceProtocol == 2 ? "mouse" : "keyboard", detach, claim);
        if (claim != 0) continue;
        Interface *f = &s_interfaces[slot];
        *f = found[i];
        f->logged = 0;
        prepare(h, alt, f, found[i].read_len, input_endpoint(alt)->wMaxPacketSize & 0x7FF);
        f->open = true;
        claimed++;
        daemon_log(LOG_LEVEL_INFO, "  IF %d: EP 0x%02X, %d ms, %d bytes", f->number, f->endpoint, f->interval, f->read_len);
    }
    if (claimed == 0) {
        usbd.Close(h);
        known->retry_us = ++known->tries < 5 ? 0 : daemon_sys_time_us() + KBM_RETRY_US;
        s_failed = known->tries >= 5;
        return;
    }
    s_devices[index] = (Device){ .dev = dev, .handle = h, .bus = known->bus, .address = known->address, .vid = known->vid, .pid = known->pid };
    known->tries = 0;
    known->keyboard = keys;
    known->mouse = mouse;
    s_failed = false;
}

static Known *know(const struct libusb_device_descriptor *desc, uint8_t bus, uint8_t address, bool boot) {
    for (int i = 0; i < s_known_count; i++) {
        Known *k = &s_known[i];
        if (k->vid == desc->idVendor && k->pid == desc->idProduct && k->bus == bus && k->address == address) return k;
    }
    if (s_known_count == (int)(sizeof(s_known) / sizeof(s_known[0]))) return NULL;
    Known *k = &s_known[s_known_count++];
    *k = (Known){ .vid = desc->idVendor, .pid = desc->idProduct, .bus = bus, .address = address, .boot = boot };
    if (!boot) k->retry_us = daemon_sys_time_us() + KBM_WAIT_US;
    return k;
}

static void scan(uint64_t now) {
    libusb_device **list = NULL;
    ssize_t count = usbd.GetDeviceList(&list);
    bool keyboard = false, mouse = false;
    for (int i = 0; i < s_known_count; i++) s_known[i].present = false;
    for (ssize_t i = 0; i < count && list; i++) {
        struct libusb_device_descriptor desc;
        struct libusb_config_descriptor *cfg = NULL;
        if (usbd.GetDeviceDescriptor(list[i], &desc) != 0) continue;
        // Hubs, disks, everything by Sony, and the receiver of a 8BitDo controller that is turned off
        if (desc.bDeviceClass == 0x09 || desc.bDeviceClass == 0x08 || desc.idVendor == SONY_VID ||
            (desc.idVendor == 0x2DC8 && desc.idProduct == 0x301C) || usb_driver_uses_device(list[i])) continue;
        if (usbd_get_active_config_descriptor(list[i], &cfg) != 0 || !cfg) continue;
        int first = 0;
        bool second = false, audio = false, hid = false;
        for (int n = 0; n < cfg->bNumInterfaces; n++) {
            if (cfg->interface[n].num_altsetting < 1) continue;
            const struct libusb_interface_descriptor *alt = &cfg->interface[n].altsetting[0];
            if (alt->bInterfaceClass == 0x01) audio = true;
            if (alt->bInterfaceClass != 0x03 /* HID */) continue;
            hid = true;
            if (alt->bInterfaceSubClass != 1) continue;
            int kind = alt->bInterfaceProtocol;
            if (kind != 1 && kind != 2) continue;
            if (!first) first = kind;
            else if (kind != first) second = true;
        }
        // Without the boot flag only the format tells what it is, and that needs the device to be open: not while this is off
        Known *known = (first || (hid && s_config.enabled)) && !audio ? know(&desc, usbd.GetBusNumber ? usbd.GetBusNumber(list[i]) : 0, usbd.GetDeviceAddress ? usbd.GetDeviceAddress(list[i]) : 0, first != 0) : NULL;
        if (known) {
            known->present = true;
            DetectedController pad;
            bool ours = kbm_uses_device(list[i]);
            // A receiver or a controller that also sends keys belongs to usb_driver.c
            if (!ours && !known->ignored && controller_identify(list[i], &desc, 0, &pad) && pad.type != CONTROLLER_GENERIC_HID) known->ignored = true;
            if (s_config.enabled && !ours && !known->ignored && now >= known->retry_us) open_device(list[i], cfg, known);
            if (!known->ignored) {
                keyboard |= first ? first == 1 : known->keyboard;
                mouse |= first ? first == 2 || second : known->mouse; // a gaming mouse also has a keyboard for its extra buttons
            }
        }
        usbd_free_config_descriptor(cfg);
    }
    if (list) usbd.FreeDeviceList(list);
    int kept = 0;
    for (int i = 0; i < s_known_count; i++) if (s_known[i].present) s_known[kept++] = s_known[i];
    s_known_count = kept;
    s_keyboard = keyboard;
    s_mouse = mouse;
    if (!keyboard && !mouse) s_failed = false;
}

bool kbm_uses_device(libusb_device *dev) {
    for (int i = 0; i < KBM_MAX_DEVICES; i++) {
        const Device *d = &s_devices[i];
        if (!d->handle) continue;
        if (d->dev == dev) return true;
        if (d->address != 0 && usbd.GetBusNumber && usbd.GetDeviceAddress && usbd.GetBusNumber(dev) == d->bus && usbd.GetDeviceAddress(dev) == d->address) return true;
    }
    return false;
}

/* ---- Settings ---- */

static void load_config(void) {
    static char text[OF_KBM_MAX_FILE];
    const char *paths[2] = { OF_KBM_FILE, OF_KBM_USER_FILE };
    int n = 0;
    memset(text, 0, sizeof(text));
    for (int i = 0; i < 2 && n <= 0; i++) {
        int fd = daemon_sys_open(paths[i], 0 /* O_RDONLY */, 0);
        if (fd < 0) continue;
        n = daemon_sys_read(fd, text, sizeof(text) - 1);
        daemon_sys_close(fd);
    }
    of_kbm_parse(&s_config, text);
}

void kbm_init(int usbd_module) {
    #define LOAD(name) daemon_sys_dlsym(usbd_module, "sceUsbd" #name, (void **)&usbd.name)
    LOAD(GetDeviceDescriptor); LOAD(GetDeviceList); LOAD(FreeDeviceList); LOAD(GetBusNumber); LOAD(GetDeviceAddress);
    LOAD(Open); LOAD(Close); LOAD(DetachKernelDriver); LOAD(ClaimInterface); LOAD(ReleaseInterface); LOAD(CheckConnected);
    LOAD(ClearHalt); LOAD(ControlTransfer); LOAD(InterruptTransfer); LOAD(AllocTransfer); LOAD(SubmitTransfer);
    LOAD(CancelTransfer); LOAD(FillInterruptTransfer); LOAD(HandleEventsTimeout);
    #undef LOAD
    load_config();
    if (!usbd.AllocTransfer || !usbd.SubmitTransfer || !usbd.CancelTransfer || !usbd.FillInterruptTransfer || !usbd.HandleEventsTimeout) {
        s_async = ASYNC_OFF;
    }
    int fd = daemon_sys_open(KBM_TRY_FILE, 0 /* O_RDONLY */, 0);
    if (fd >= 0) {
        daemon_sys_close(fd);
        if (s_config.enabled) {
            s_async = ASYNC_OFF; // until the user turns it off and on
            daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: OneFamily stopped while it tried to read in the background, reading in turn");
        } else {
            daemon_sys_unlink(KBM_TRY_FILE);
        }
    }
    daemon_log(LOG_LEVEL_INFO, "Mouse and keyboard: %s%s", s_config.enabled ? "on" : "off", s_async == ASYNC_OFF ? ", reading in turn" : "");
}

void kbm_reload(void) {
    bool was = s_config.enabled != 0;
    load_config();
    if (was == (s_config.enabled != 0)) return;
    daemon_log(LOG_LEVEL_INFO, "Mouse and keyboard: turned %s", s_config.enabled ? "on" : "off");
    s_scan_us = 0;
    s_failed = false;
    for (int i = 0; i < s_known_count; i++) { s_known[i].tries = 0; s_known[i].retry_us = 0; }
    if (s_config.enabled) return;
    kbm_shutdown();
    daemon_sys_unlink(KBM_TRY_FILE);
    if (s_async == ASYNC_OFF && usbd.AllocTransfer && usbd.SubmitTransfer && usbd.CancelTransfer && usbd.FillInterruptTransfer && usbd.HandleEventsTimeout) {
        s_async = ASYNC_UNKNOWN;
    }
    s_async_since_us = 0;
    s_async_read = false;
}

void kbm_shutdown(void) {
    for (int i = 0; i < KBM_MAX_DEVICES; i++) close_device(i);
    close_pad();
    kbm_learn_cancel();
}

/* ---- The virtual pad ---- */

void kbm_learn(int id) {
    if (!is_ready()) return;
    s_learn_id = id;
    s_learn_until_us = daemon_sys_time_us() + KBM_LEARN_US;
    memcpy(s_ignored, s_down, sizeof(s_ignored)); // held since before
    memset(s_tapped, 0, sizeof(s_tapped));
    s_wheel = 0;
}

void kbm_learn_cancel(void) {
    s_learn_until_us = 0;
}

static void ignore_held_keys(void) {
    for (int k = 0; k < OF_KEY_COUNT; k++) if (s_down[k]) s_ignored[k] = 1;
    memset(s_down, 0, sizeof(s_down));
    memset(s_pad_down, 0, sizeof(s_pad_down));
}

// All interfaces together. "fresh" = a key that went down now, OF_KEY_NONE = none
static int collect_keys(void) {
    int fresh = OF_KEY_NONE;
    for (int k = 0; k < OF_KEY_COUNT; k++) {
        bool down = false, tapped = s_tapped[k] != 0;
        s_tapped[k] = 0;
        for (int i = 0; i < KBM_MAX_INTERFACES && !down; i++) down = s_interfaces[i].open && s_interfaces[i].down[k] != 0;
        if (s_ignored[k]) {
            if (!down) s_ignored[k] = 0;
            down = tapped = false;
        }
        s_down[k] = down;
        if (tapped && !fresh) fresh = k;
        if (down || tapped) s_pad_down[k] = 1;
    }
    return fresh;
}

static void open_pad(uint64_t now) {
    if (s_slot >= 0 || !s_wanted || now < s_open_us) return;
    int ret = vpad_slot_open_dev(VPAD_SOURCE_USB, KBM_PAD_KEY, &s_slot);
    if (ret == -16) { // another controller has just joined
        s_open_us = now + 250000;
        return;
    }
    s_wanted = false;
    if (ret != 0 || s_slot < 0) {
        s_slot = -1;
        s_open_us = now + 2500000; // the next key tries again
        daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: no virtual pad (0x%08X)", ret);
        daemon_notify("OneFamily: No free player for mouse and keyboard");
        return;
    }
    // The key that woke it up must not choose a user
    ignore_held_keys();
    memset(&s_state, 0, sizeof(s_state));
    s_step_us = now;
    s_pad_dx = s_pad_dy = s_pad_wheel = 0;
    int player = vpad_get_assigned_slot_num(s_slot);
    if (player >= 2) daemon_notify("OneFamily: Mouse and Keyboard (Player %d)", player);
    else daemon_notify("OneFamily: Mouse and Keyboard Connected");
}

static void poll_devices(uint64_t now) {
    bool had = is_ready(), check = now - s_check_us >= 1000000ULL;
    if (check) s_check_us = now;
    for (int i = 0; i < KBM_MAX_INTERFACES; i++) {
        Interface *f = &s_interfaces[i];
        if (!f->open) continue;
        int device = f->device;
        bool gone = f->gone || ((check || f->errors >= 25) && usbd.CheckConnected && usbd.CheckConnected(s_devices[device].handle) != 0);
        if (!gone && f->errors < 25) continue;
        if (!gone && s_async != ASYNC_OFF && !s_async_read) { // never got anything that way: try the other one first
            turn_async_off("only errors in the background");
            return;
        }
        if (!gone) {
            daemon_log(LOG_LEVEL_WARN, "Mouse and keyboard: too many errors on IF %d", f->number);
            for (int k = 0; k < s_known_count; k++) {
                if (s_known[k].bus == s_devices[device].bus && s_known[k].address == s_devices[device].address) s_known[k].retry_us = now + KBM_RETRY_US;
            }
        }
        close_device(device);
        s_scan_us = now; // it may come straight back
    }
    if (had && !is_ready()) {
        if (s_slot >= 0) daemon_notify("OneFamily: Mouse and Keyboard Disconnected");
        close_pad();
        kbm_learn_cancel();
        if (s_async == ASYNC_UNKNOWN && s_async_since_us) { // unplugged too soon to know
            s_async_since_us = 0;
            daemon_sys_unlink(KBM_TRY_FILE);
        }
    }
}

void kbm_poll(void) {
    if (!usbd.GetDeviceList || !usbd.FreeDeviceList || !usbd.GetDeviceDescriptor || !usbd.Open || !usbd.Close || !usbd.ClaimInterface ||
        !usbd.ControlTransfer || !usbd.InterruptTransfer) return;
    uint64_t now = daemon_sys_time_us();
    // Often only while somebody waits for it
    if (now - s_scan_us >= (s_config.enabled && s_slot < 0 ? 1500000ULL : 5000000ULL)) {
        s_scan_us = now;
        scan(now);
    }
    if (!is_ready()) return;
    read_all_interfaces(now);
    poll_devices(now);
    if (!is_ready()) return;

    now = daemon_sys_time_us();
    int fresh = collect_keys();
    int dx = __atomic_exchange_n(&s_dx, 0, __ATOMIC_RELAXED), dy = __atomic_exchange_n(&s_dy, 0, __ATOMIC_RELAXED);
    int wheel = __atomic_exchange_n(&s_wheel, 0, __ATOMIC_RELAXED);

    // The app waits for a key: it must not do anything else
    if (s_learn_until_us) {
        if (!fresh && wheel) fresh = wheel > 0 ? OF_WHEEL_UP : OF_WHEEL_DOWN;
        if (fresh) app_link_answer(s_learn_id, fresh);
        if (fresh || now >= s_learn_until_us) kbm_learn_cancel();
        ignore_held_keys();
        dx = dy = wheel = 0;
    } else if (fresh && s_slot < 0 && fresh != s_config.key[KBM_PAUSE] && now >= s_open_us) {
        s_wanted = true;
    }
    open_pad(now);
    if (s_slot < 0) {
        memset(s_pad_down, 0, sizeof(s_pad_down));
        return;
    }

    s_pad_dx += dx;
    s_pad_dy += dy;
    s_pad_wheel += wheel;
    uint64_t passed = now - s_step_us;
    if (passed < KBM_STEP_US) return;
    s_step_us = now;
    OrbisPadData pad;
    of_kbm_step(&s_state, &s_config, s_pad_down, s_pad_dx, s_pad_dy, s_pad_wheel, passed > 50000 ? 0.05f : (float)passed / 1000000.0f, &pad);
    pad.count = 1;
    pad.timestamp = now;
    vpad_send_data_slot(s_slot, &pad);
    memset(s_pad_down, 0, sizeof(s_pad_down));
    s_pad_dx = s_pad_dy = s_pad_wheel = 0;
}

bool kbm_in_use(void) {
    return s_slot >= 0;
}

void kbm_app_state(KbmAppState *state) {
    *state = (KbmAppState){ .keyboard = s_keyboard, .mouse = s_mouse, .ready = is_ready(), .failed = s_failed && !is_ready(), .slot = s_slot,
                            .paused = s_slot >= 0 && s_state.paused, .driving = s_slot >= 0 && s_state.driving };
}
