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
static OrbisPadData sent[VPAD_MAX_SLOTS];
static const char *profile =
    "button2=circle\nbutton3=cross\nbutton5=l2\nbutton9=create\n"
    "lx=x\nly=y\nrx=rz\nry=z\nrumble=01 00 00 l r\n";
static uint8_t packet[5];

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
    assert(source == VPAD_SOURCE_USB && key == 1);
    if (++attempts == 1) return -16; // Login picker settle guard
    *slot = 3;
    return 0;
}
bool vpad_slot_is_active(int slot) { return slot == 1 || slot == 3; }
void vpad_slot_close(int slot) { closed |= 1 << slot; }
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
    assert(!s_join_pending && sent[1].buttons == (DS4_BUTTON_CROSS | DS4_BUTTON_L2));
    assert(sent[1].analogButtons.l2 == 255 && sent[1].leftStick.x == 0);

    b[5] = 0x2f; // Circle
    b[0] = 3;
    handle_generic_report(b, 8);
    b[0] = 2;
    handle_generic_report(b, 7);
    assert(!s_join_pending);
    handle_generic_report(b, 8);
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
    profile = "rumble=auto\n";
    generic_hid_reload(0x0810, 1);
    send_usb_rumble(1, 255, 64);
    assert(writes == 4 && !memcmp(packet, (uint8_t[]){2,0,0,127,32}, 5));
    profile = "rumble=none\n";
    generic_hid_reload(0x0810, 1);
    send_usb_rumble(1, 255, 255);
    assert(writes == 4);

    close_usb_pads();
    generic_hid_reset();
    assert(closed == 10 && !s_join_pending && s_primary.slot == -1 && s_secondary.slot == -1);
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    s_primary.slot = 1;
    handle_generic_report(b, 8);
    assert(s_join_pending);
    now += 1000001;
    poll_twin_pads(now);
    assert(!s_join_pending && attempts == 2);
    close_usb_pads();
    generic_hid_reset();

    collections = 1;
    assert(generic_hid_setup(g_dev_handle, 0x0810, 1, 0, control));
    OrbisPadData out;
    assert(generic_hid_parse_report(a, 8, &out, &s_trans_cfg) == 1);
    assert(generic_hid_parse_report(b, 8, &out, &s_trans_cfg) == 0);
    collections = 2;
    assert(generic_hid_setup(g_dev_handle, 0x1234, 1, 0, control));
    assert(generic_hid_parse_report(b, 8, &out, &s_trans_cfg) == 0);
    puts("Twin USB tests passed");
}
