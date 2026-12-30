// Linux host regression test. Exercise the driver's internal dispatch with
// simulated USB and virtual slots, without linking the console runtime.
#include <assert.h>
#include <stdio.h>
#include "../daemon/src/usb_driver.c"

// First collection from the Twin USB Joystick 0810:0001 report descriptor.
// The second collection differs only at byte 7 (Report ID).
static const uint8_t collection[] = {
    0x05, 0x01, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x01, 0xa1, 0x02, 0x75, 0x08,
    0x95, 0x04, 0x15, 0x00, 0x26, 0xff, 0x00, 0x35, 0x00, 0x46, 0xff, 0x00,
    0x09, 0x32, 0x09, 0x35, 0x09, 0x30, 0x09, 0x31, 0x81, 0x02, 0x75, 0x04,
    0x95, 0x01, 0x25, 0x07, 0x46, 0x3b, 0x01, 0x65, 0x14, 0x09, 0x39, 0x81,
    0x42, 0x65, 0x00, 0x75, 0x01, 0x95, 0x0c, 0x25, 0x01, 0x45, 0x01, 0x05,
    0x09, 0x19, 0x01, 0x29, 0x0c, 0x81, 0x02, 0x06, 0x00, 0xff, 0x75, 0x01,
    0x95, 0x08, 0x25, 0x01, 0x45, 0x01, 0x09, 0x01, 0x81, 0x02, 0xc0, 0xa1,
    0x02, 0x75, 0x08, 0x95, 0x04, 0x46, 0xff, 0x00, 0x26, 0xff, 0x00, 0x09,
    0x02, 0x91, 0x02, 0xc0, 0xc0,
};

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 100000;
static int collections = 2, attempts, writes, closed;
static int reactivations[VPAD_MAX_SLOTS], disconnects[VPAD_MAX_SLOTS], busy;
static OrbisPadData sent[VPAD_MAX_SLOTS];
static bool reverse_slots;
static const char *profile =
    "button2=circle\nbutton3=cross\nbutton5=l2\nbutton9=create\nbutton10=options\n"
    "lx=x\nly=y\nrx=rz\nry=z\nrumble=01 00 00 l r\n";
static uint8_t packet[5];

void app_link_input(int slot, uint32_t pressed) {}
void app_link_axes(int slot, int known, const uint8_t values[APP_LINK_AXES]) {}
bool kbm_in_use(void) { return false; }
bool kbm_uses_device(libusb_device *dev) { return false; }
void daemon_notify(const char *fmt, ...) {}
void daemon_log(int level, const char *fmt, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_open(const char *path, int flags, int mode) { return 1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *buf, size_t n) {
    assert(strlen(profile) <= n);
    memcpy(buf, profile, strlen(profile));
    return strlen(profile);
}

int vpad_slot_open_dev(VPadSource source, uint64_t key, int *slot) {
    assert(source == VPAD_SOURCE_USB && key <= 1);
    if (++attempts == 1 || busy) return -16; // Login picker settle guard
    *slot = (key == 1) != reverse_slots ? 3 : 1;
    return 0;
}
bool vpad_slot_is_active(int slot) { return slot == 1 || slot == 3; }
void vpad_reactivate_slot(int slot) { reactivations[slot]++; }
void vpad_slot_close(int slot) {
    closed |= 1 << slot;
    disconnects[slot]++;
}
int vpad_send_data_slot(int slot, const OrbisPadData *data) {
    assert(vpad_slot_is_active(slot));
    sent[slot] = *data;
    return 0;
}

static int control(libusb_device_handle *h, uint8_t type, uint8_t req, uint16_t value,
                   uint16_t iface, unsigned char *data, uint16_t len, uint32_t timeout) {
    if (req == 6) {
        int n = sizeof(collection);
        assert(len >= n * collections);
        memcpy(data, collection, n);
        if (collections == 2) {
            memcpy(data + n, collection, n);
            data[n + 7] = 2;
        }
        return n * collections;
    }
    if (req == 10) return 0;
    assert(type == 0x21 && req == 9 && len == 5 && value == (0x200 | data[0]));
    ++writes;
    memcpy(packet, data, len);
    return len;
}

static int interrupt_out(libusb_device_handle *h, uint8_t ep, uint8_t *data, int32_t len,
                         int32_t *done, uint32_t timeout) {
    assert(0 && "adapter has no interrupt OUT endpoint");
    return -1;
}

static void tick(uint8_t *report, uint64_t delta) {
    now += delta;
    poll_twin_pads(now);
    handle_generic_report(report, 8);
}

// Finish the 500 ms hold on the final report, before the next slot poll.
static void hold_cross(uint8_t *report) {
    report[5] = 15;
    report[6] = 0;
    tick(report, 10000);
    report[5] = 0x4f;
    for (int i = 0; i <= 50; ++i) tick(report, 10000);
}

static void test_power(void) {
    uint8_t a[] = {1,127,127,127,127,0x4f,0,0};
    uint8_t b[] = {2,127,127,127,127,15,0,0};
    int old_attempts = attempts;
    int old_writes = writes;
    // PS must only change button state on an already registered pad.
    b[5] = 4;
    b[6] = 16;
    tick(b, 10000);
    tick(b, 10000);
    assert(reactivations[3] == 0 && sent[3].buttons == DS4_BUTTON_PS);
    // Release Select before Down, as observed on the second port.
    b[6] = 0;
    tick(b, 10000);
    assert(sent[3].buttons == 0);
    tick(b, 10000);
    assert(sent[3].buttons == 0);
    // The other port and a subsequent Down press must still work normally.
    a[5] = 4;
    tick(a, 10000);
    assert(sent[1].buttons == DS4_BUTTON_DPAD_DOWN);
    a[5] = 0x4f;
    b[5] = 15;
    tick(b, 10000);
    b[5] = 4;
    tick(b, 10000);
    assert(sent[3].buttons == DS4_BUTTON_DPAD_DOWN);
    // Reverse release order, with no phantom Share tap or second PS press.
    b[6] = 16;
    tick(b, 10000);
    assert(sent[3].buttons == DS4_BUTTON_PS);
    b[5] = 15;
    tick(b, 10000);
    assert(!sent[3].buttons);
    b[6] = 0;
    tick(b, 10000);
    assert(!sent[3].buttons && reactivations[3] == 0);

    // Staggered Select + Start tap still emits a single touchpad click.
    b[6] = 16;
    tick(b, 10000);
    b[6] = 48;
    tick(b, 10000);
    assert(!sent[3].buttons);
    b[6] = 32;
    tick(b, 200000);
    assert(sent[3].buttons == DS4_BUTTON_TOUCHPAD);
    b[6] = 0;
    tick(b, 100000);
    assert(!sent[3].buttons && !closed);

    // Missing reports cancel a hold. Port 1 remains active throughout.
    b[6] = 48;
    tick(b, 10000);
    tick(a, 5100000);
    tick(b, 10000);
    for (int i = 0; i < 49; ++i) {
        tick(a, 50000);
        tick(b, 50000);
        assert(!closed && !sent[3].buttons);
    }
    tick(b, 99999);
    assert(!closed);
    tick(b, 1);
    assert(disconnects[3] == 1 && closed == (1 << 3));
    assert(writes == old_writes + 1 && !memcmp(packet, (uint8_t[]){2,0,0,0,0}, 5));
    assert(s_secondary.slot == -1 && s_primary.slot == 1);
    assert(sent[1].buttons == DS4_BUTTON_CROSS);
    tick(b, 200000);
    b[6] = 16;
    tick(b, 10000);
    b[6] = 0;
    tick(b, 10000);
    b[5] = 2; // a direction alone must not rejoin
    tick(b, 10000);
    assert(s_secondary.slot == -1 && s_secondary.state == PORT_DEFAULT && attempts == old_attempts);
    // A bounced Select/Start release and an ordinary Cross tap stay asleep.
    b[5] = 15;
    b[6] = 32;
    tick(b, 10000);
    b[6] = 0;
    tick(b, 10000);
    b[5] = 0x4f;
    for (int i = 0; i < 10; i++) tick(b, 10000);
    assert(attempts == old_attempts && s_secondary.slot == -1);
    hold_cross(b);
    busy = 1;
    tick(b, 10000);
    assert(s_secondary.state == PORT_JOINING && s_secondary.slot == -1);
    busy = 0;
    tick(b, 250000);
    assert(s_secondary.slot == 3 && !sent[3].buttons);
    b[5] = 15;
    tick(b, 10000);
    b[5] = 0x2f;
    tick(b, 10000);
    assert(sent[3].buttons == DS4_BUTTON_CIRCLE);

    // Close port 1, then both. Rejoin port 2 first, independent of port 1.
    a[5] = 15;
    a[6] = 48;
    tick(a, 10000);
    for (int i = 0; i < 50; ++i) {
        tick(b, 50000);
        tick(a, 50000);
    }
    assert(s_primary.slot == -1 && s_primary.state == PORT_WAIT_RELEASE);
    assert(!primary_needs_slot());
    assert(packet[0] == 1 && sent[3].buttons == DS4_BUTTON_CIRCLE);
    a[6] = 0;
    tick(a, 10000);
    b[5] = 15;
    b[6] = 48;
    tick(b, 10000);
    for (int i = 0; i < 50; ++i) tick(b, 100000);
    b[6] = 0;
    tick(b, 10000);
    assert(s_primary.slot == -1 && s_secondary.slot == -1);
    assert(!primary_needs_slot());
    assert(disconnects[1] == 1 && disconnects[3] == 2);
    b[5] = 4;
    b[6] = 16;
    tick(b, 10000);
    tick(b, 10000);
    assert(s_primary.slot == -1 && s_secondary.slot == -1);
    hold_cross(b);
    tick(b, 10000);
    assert(s_primary.slot == -1 && s_secondary.slot == 3 && !sent[3].buttons);
    hold_cross(a);
    tick(a, 10000);
    assert(s_primary.slot == 1 && !sent[1].buttons && s_secondary.slot == 3);
}

static void test_gain(void) {
    const char *profiles[] = {
        "rumble=auto\nrumble_gain=150\n",
        "[Rumble]\r\nrumble_gain = 150 ; percent\r\nrumble = 01 00 00 l r\r\n"
    };
    for (int mode = 0; mode < 2; ++mode) {
        profile = profiles[mode];
        generic_hid_reload(0x0810, 1);
        int before = writes;
        for (int key = 0; key < 2; ++key) {
            for (int left = 0; left <= 255; ++left) {
                for (int right = 0; right <= 255; ++right) {
                    send_usb_rumble(key, left, right);
                    assert(packet[0] == key + 1 && packet[1] == 0 && packet[2] == 0);
                    assert(packet[3] == (left >= 170 ? 127 : left * 3 / 4));
                    assert(packet[4] == (right >= 170 ? 127 : right * 3 / 4));
                }
            }
        }
        assert(writes - before == 2 * 256 * 256);
    }

    profile = "rumble_gain=200\n";
    generic_hid_reload(0x0810, 1);
    send_usb_rumble(1, 255, 100);
    assert(packet[3] == 127 && packet[4] == 100);
    profile = "rumble_gain=0\n";
    generic_hid_reload(0x0810, 1);
    send_usb_rumble(1, 255, 128);
    assert(!packet[3] && !packet[4]);

    const char *fallbacks[] = {"rumble=auto\n", "rumble_gain=-1\n", "rumble_gain=201\n",
                               "rumble_gain=150xyz\n", "rumble_gain=\n", ""};
    for (size_t i = 0; i < sizeof(fallbacks) / sizeof(fallbacks[0]); i++) {
        profile = fallbacks[i];
        generic_hid_reload(0x0810, 1);
        send_usb_rumble(0, 128, 64);
        assert(packet[3] == 64 && packet[4] == 32);
    }
}

static void test_idle_adapter(void) {
    uint8_t a[] = {1,127,127,127,127,15,0,0};
    uint8_t b[] = {2,127,127,127,127,15,0,0};
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    assert(!primary_needs_slot());
    int before = attempts;
    // Already held at plug-in, invalid all-button reports and a long gap.
    a[5] = 0x4f;
    for (int i = 0; i < 80; ++i) tick(a, 10000);
    assert(attempts == before && s_primary.slot < 0);
    a[5] = a[6] = 0xff;
    for (int i = 0; i < 80; ++i) tick(a, 10000);
    a[5] = 15;
    a[6] = 0;
    tick(a, 10000);
    a[5] = 0x4f;
    tick(a, 10000);
    tick(a, 600000);
    for (int i = 0; i < 80; ++i) tick(a, 10000);
    assert(attempts == before && s_primary.slot < 0);
    a[5] = 15;
    for (int i = 0; i < 500; ++i) {
        a[3] = i % 256;
        b[5] = i % 16;
        tick(a, 10000);
        tick(b, 10000);
    }
    assert(attempts == before && s_primary.slot == -1 && s_secondary.slot == -1);

    int idle_writes = writes;
    usb_driver_send_rumble(128, 64);
    assert(writes == idle_writes);

    // Port 2 wins the first free slot even with both presses queued.
    reverse_slots = true;
    busy = 1;
    a[5] = b[5] = 15;
    tick(b, 5000);
    tick(a, 5000);
    a[5] = b[5] = 0x4f;
    for (int i = 0; i < 50; ++i) {
        tick(b, 5000);
        tick(a, 5000);
        assert(attempts == before);
    }
    tick(b, 5000);
    tick(a, 5000);
    assert(s_secondary.state == PORT_JOINING && s_primary.state == PORT_JOINING);
    busy = 0;
    tick(b, 250000);
    assert(s_secondary.slot == 1 && s_primary.slot < 0 && !sent[1].buttons);
    tick(a, 10000);
    assert(s_primary.slot == 3 && !sent[3].buttons);
    a[5] = b[5] = 15;
    tick(a, 10000);
    tick(b, 10000);
    b[5] = 0x4f;
    tick(b, 10000);
    assert(sent[1].buttons == DS4_BUTTON_CROSS && !sent[3].buttons);
    usb_driver_send_rumble(64, 128);
    assert(packet[0] == 2 && packet[3] == 32 && packet[4] == 64);
    send_usb_rumble(1, 128, 255);
    assert(packet[0] == 2 && packet[3] == 64 && packet[4] == 127);
    close_usb_pads();
    generic_hid_reset();

    // A fresh plug with only port 1. Disconnect it while port 2 stays idle.
    reverse_slots = false;
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    hold_cross(a);
    tick(a, 10000);
    assert(s_primary.slot == 1 && s_secondary.slot == -1 && !sent[1].buttons);
    a[5] = 15;
    tick(a, 10000);

    // On a solo pad, hold PS for three seconds, release and navigate again.
    before = attempts;
    a[6] = 16;
    tick(a, 10000);
    a[5] = 4;
    for (int i = 0; i < 300; ++i) {
        tick(a, 10000);
        assert(sent[1].buttons == DS4_BUTTON_PS);
    }
    a[6] = 0;
    a[5] = 15;
    tick(a, 10000);
    assert(!sent[1].buttons);
    a[5] = 2;
    tick(a, 10000);
    assert(sent[1].buttons == DS4_BUTTON_DPAD_RIGHT);
    assert(s_primary.slot == 1 && attempts == before && reactivations[1] == 0);
    a[5] = 15;
    tick(a, 10000);
    a[6] = 48;
    for (int i = 0; i <= 50; ++i) tick(a, 100000);
    assert(s_primary.slot == -1 && s_secondary.slot == -1 && !primary_needs_slot());
    before = attempts;
    a[6] = 0;
    for (int i = 0; i < 100; ++i) tick(a, 20000);
    assert(attempts == before && !primary_needs_slot());
    b[5] = 0x2f;
    tick(b, 10000);
    tick(b, 10000);
    assert(s_secondary.slot < 0 && attempts == before);
    hold_cross(b);
    tick(b, 10000);
    assert(s_primary.slot == -1 && s_secondary.slot == 3);
    close_usb_pads();
    generic_hid_reset();
}

int main(void) {
    uint8_t a[] = {1, 127, 127, 0, 127, 0x4f, 1, 0}; // Cross + L2 + left
    uint8_t b[] = {2, 127, 127, 127, 127, 15, 0, 0};
    g_dev_handle = (libusb_device_handle *)&g_usb_state;
    g_usb_state.connected = true;
    g_usb_state.type = CONTROLLER_GENERIC_HID;
    g_usb_state.vid = 0x0810;
    g_usb_state.pid = 1;
    p_sceUsbdControlTransfer = control;
    p_sceUsbdInterruptTransfer = interrupt_out;
    g_daemon_config.touchpad_combo_modifier = CONFIG_COMBO_MOD_SHARE;
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    assert(generic_hid_get_nbuttons() == 12);
    s_primary.slot = 1;
    handle_generic_report(a, 8);
    handle_generic_report(b, 8);
    assert(s_secondary.state != PORT_JOINING && sent[1].buttons == (DS4_BUTTON_CROSS | DS4_BUTTON_L2));
    assert(sent[1].analogButtons.l2 == 255 && sent[1].leftStick.x == 0);

    b[5] = 0x2f; // Circle
    b[0] = 3;
    handle_generic_report(b, 8);
    b[0] = 2;
    handle_generic_report(b, 7);
    assert(s_secondary.state != PORT_JOINING);
    hold_cross(b);
    poll_twin_pads(now);
    assert(attempts == 1 && s_secondary.slot < 0);
    b[5] = 15;
    handle_generic_report(b, 8);
    poll_twin_pads(now);
    assert(attempts == 1);
    now += 250000;
    poll_twin_pads(now);
    assert(attempts == 2 && s_secondary.slot == 3 && sent[3].buttons == 0);
    b[5] = 0x2f;
    b[2] = 255;
    handle_generic_report(b, 8);
    assert(sent[3].buttons == DS4_BUTTON_CIRCLE && sent[3].analogButtons.l2 == 0);
    assert(sent[3].rightStick.x == 255 && sent[1].rightStick.x != 255);
    assert(sent[1].buttons == (DS4_BUTTON_CROSS | DS4_BUTTON_L2));

    // Alternate full reports for several seconds with both pads held.
    for (int i = 0; i < 700; ++i) {
        now += 8000;
        poll_twin_pads(now);
        handle_generic_report(i % 2 ? a : b, 8);
        assert(sent[1].buttons == (DS4_BUTTON_CROSS | DS4_BUTTON_L2));
        assert(sent[3].buttons == DS4_BUTTON_CIRCLE);
    }
    assert(attempts == 2);

    // A deferred Share tap on port 1 must survive a PS combo on port 2.
    a[5] = 15;
    a[6] = 16;
    handle_generic_report(a, 8);
    b[5] = 4;
    b[6] = 16;
    handle_generic_report(b, 8);
    assert(sent[3].buttons == DS4_BUTTON_PS);
    a[6] = 0;
    handle_generic_report(a, 8);
    assert(sent[1].buttons == DS4_BUTTON_SHARE);
    now += 90000;
    keep_usb_pad_alive(&s_primary, now, false);
    assert(!sent[1].buttons && sent[3].buttons == DS4_BUTTON_PS);
    now += 1000000;
    a[5] = 0x4f;
    handle_generic_report(a, 8);
    poll_twin_pads(now);
    assert(!sent[3].buttons && sent[3].rightStick.x == 128);
    assert(sent[1].buttons == DS4_BUTTON_CROSS);

    usb_driver_send_rumble(254, 32);
    assert(writes == 1 && !memcmp(packet, (uint8_t[]){1,0,0,127,16}, 5));
    send_usb_rumble(1, 10, 100);
    assert(writes == 2 && !memcmp(packet, (uint8_t[]){2,0,0,5,50}, 5));
    send_usb_rumble(1, 0, 0);
    assert(writes == 3 && !memcmp(packet, (uint8_t[]){2,0,0,0,0}, 5));
    profile = "button2=circle\nbutton3=cross\nrumble=auto\n";
    generic_hid_reload(0x0810, 1);
    send_usb_rumble(1, 255, 64);
    assert(writes == 4 && !memcmp(packet, (uint8_t[]){2,0,0,127,32}, 5));
    test_power();
    test_gain();
    int before_disabled = writes;
    profile = "rumble=none\nrumble_gain=150\n";
    generic_hid_reload(0x0810, 1);
    send_usb_rumble(1, 255, 255);
    assert(writes == before_disabled);

    int before_stale = attempts;
    closed = 0;
    close_usb_pads();
    generic_hid_reset();
    assert(primary_needs_slot());
    assert(closed == 10 && s_secondary.state != PORT_JOINING && s_primary.slot == -1 && s_secondary.slot == -1);
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    s_primary.slot = 1;
    hold_cross(b);
    assert(s_secondary.state == PORT_JOINING);
    now += 1000001;
    poll_twin_pads(now);
    assert(s_secondary.state != PORT_JOINING && attempts == before_stale);
    close_usb_pads();
    generic_hid_reset();

    profile = "button2=circle\nbutton3=cross\nbutton9=create\nbutton10=options\nrumble=auto\n";
    test_idle_adapter();
    profile = "rumble=01 00 00 l r\nrumble_gain=150\n";
    collections = 1;
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    OrbisPadData out;
    assert(!generic_hid_is_twin() && primary_needs_slot());
    send_usb_rumble(0, 128, 64);
    assert(packet[3] == 64 && packet[4] == 32);
    assert(generic_hid_parse_report(a, 8, &out, &s_trans_cfg) == 1);
    assert(generic_hid_parse_report(b, 8, &out, &s_trans_cfg) == 0);
    collections = 2;
    // Other devices with two identical collections are two-player encoders (#144):
    // player 1 needs no Cross hold and player 2 is reported as port 2.
    assert(generic_hid_setup(g_dev_handle, 0x1234, 1, 0, control));
    assert(!generic_hid_is_twin() && generic_hid_is_dual() && primary_needs_slot());
    assert(generic_hid_parse_report(a, 8, &out, &s_trans_cfg) == 1);
    assert(generic_hid_parse_report(b, 8, &out, &s_trans_cfg) == 2);
    puts("Twin USB tests passed");
}
