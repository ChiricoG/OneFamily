// Linux host test for the HID parser, the button settings and the PS4-format check.
// Runs the real driver code with a simulated controller.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../daemon/src/usb_driver.c"

bool kbm_in_use(void) { return false; }
bool kbm_uses_device(libusb_device *dev) { return false; }

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static const char *ini;       // controller profile, NULL = no file

void daemon_log(int level, const char *fmt, ...) {}
void app_link_input(int slot, uint32_t pressed) {}
void app_link_axes(int slot, int known, const uint8_t values[APP_LINK_AXES]) {}
void daemon_notify(const char *fmt, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
uint64_t sceKernelGetProcessTime(void) { return now; }
int daemon_sys_usleep(uint32_t us) { return 0; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
int daemon_sys_open(const char *path, int flags, int mode) { return ini && strstr(path, "/data/onefamily/controllers/") ? 5 : -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { size_t l = strlen(ini); assert(l < n); memcpy(b, ini, l); return (int)l; }
int daemon_sys_write(int fd, const void *b, size_t n) { return (int)n; }
int daemon_sys_load_prx(const char *n, int *h) { return -1; }
int daemon_sys_dlsym(int h, const char *s, void **o) { return -1; }
bool bt_driver_is_connected(void) { return false; }
void vpad_set_rumble_callback(vpad_rumble_cb_t cb) {}
int vpad_get_assigned_slot_num(int slot) { return slot + 1; }
const char *vpad_get_assigned_user(void) { return "User"; }
bool vpad_slot_is_active(int slot) { return slot >= 0; }
int vpad_slot_open_dev(VPadSource source, uint64_t key, int *slot) { *slot = 0; return 0; }
void vpad_slot_close(int slot) {}
static OrbisPadData sent;
int vpad_send_data_slot(int slot, const OrbisPadData *d) { sent = *d; return 0; }

// Android layout: report ID 3, D-pad, 16 buttons, X Y Z Rz, Accelerator, Brake
static const uint8_t android_pad[] = {
    0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x85,0x03, 0x09,0x39, 0x15,0x00, 0x25,0x07, 0x75,0x04, 0x95,0x01, 0x81,0x42,
    0x75,0x04, 0x95,0x01, 0x81,0x03, 0x05,0x09, 0x19,0x01, 0x29,0x10, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x10, 0x81,0x02,
    0x05,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x04, 0x09,0x30, 0x09,0x31, 0x09,0x32, 0x09,0x35, 0x81,0x02,
    0x05,0x02, 0x09,0xC4, 0x09,0xC5, 0x95,0x02, 0x81,0x02, 0xC0 };
// PC layout: no report ID, X Y Z Rz, D-pad, 12 buttons
static const uint8_t pc_pad[] = {
    0x05,0x01, 0x09,0x04, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x04, 0x09,0x30, 0x09,0x31, 0x09,0x32, 0x09,0x35, 0x81,0x02,
    0x09,0x39, 0x25,0x07, 0x75,0x04, 0x95,0x01, 0x81,0x42, 0x05,0x09, 0x19,0x01, 0x29,0x0C, 0x25,0x01, 0x75,0x01, 0x95,0x0C, 0x81,0x02, 0xC0 };

static const uint8_t *desc; static int desc_len, asked;
static int32_t control(libusb_device_handle *h, uint8_t t, uint8_t r, uint16_t v, uint16_t i, unsigned char *b, uint16_t n, uint32_t to) {
    asked++;
    if (r != 6 || v != 0x2200 || !desc) return -1;
    int l = desc_len < n ? desc_len : n; memcpy(b, desc, l); return l;
}
static uint8_t next_report[64]; static int next_len;
static uint8_t last_out[64];
static int32_t interrupt(libusb_device_handle *h, uint8_t ep, uint8_t *d, int32_t n, int32_t *done, uint32_t to) {
    *done = 0;
    if (!(ep & 0x80)) { memcpy(last_out, d, n < 64 ? n : 64); *done = n; return 0; }
    if (!next_len) { now += to * 1000; return (int32_t)0x80240007; }
    memcpy(d, next_report, next_len); *done = next_len; next_len = 0; now += 5000; return 0;
}
static int32_t is_connected(libusb_device_handle *h) { return 0; }

static OrbisPadData report(const uint8_t *r, int n) {
    OrbisPadData o = {0}; assert(generic_hid_parse_report(r, n, &o, &s_trans_cfg) == 1); return o;
}
#define ANDROID(b0, b1, lx, accel, brake) report((uint8_t[]){ 3, 8, b0, b1, lx, 128, 128, 128, accel, brake }, 10)
static int setup(uint16_t vid, uint16_t pid, const uint8_t *d, int n) {
    desc = d; desc_len = n; asked = 0;
    return generic_hid_setup((libusb_device_handle *)1, vid, pid, 0, control);
}

// The axes of the profile file: with a descriptor, and on the controllers with a fixed layout
static void test_axes(void) {
    static const struct { uint16_t vid, pid; const uint8_t *d; int n, id; } t[] = {
        { 0x1111, 0x2222, pc_pad, sizeof pc_pad, 0 }, { 0x046D, 0xC218, NULL, 0, 0 }, { 0x046D, 0xC216, NULL, 0, 0 },
        { 0x2563, 0x0575, NULL, 0, 1 }, { 0x20BC, 0x5500, NULL, 0, 1 }, { 0x20BC, 0x5501, NULL, 0, 1 }, { 0x2DC8, 0x3012, NULL, 0, 0 } };
    for (int i = 0; i < 7; i++) {
        #define STICKS(a, b, c, d) report((uint8_t[]){ 1, a, b, c, d, 0x08, 0, 0 } + !t[i].id, 7 + t[i].id)
        #define IS(p, a, b, c, d) (p.leftStick.x == a && p.leftStick.y == b && p.rightStick.x == c && p.rightStick.y == d)
        ini = NULL; assert(setup(t[i].vid, t[i].pid, t[i].d, t[i].n));
        assert(IS(STICKS(0, 255, 0, 255), 0, 255, 0, 255) && IS(STICKS(128, 128, 255, 128), 128, 128, 255, 128));
        AppLinkPad p; uint8_t raw[APP_LINK_AXES];
        generic_hid_describe(&p); assert(p.axes == (1 << 0 | 1 << 1 | 1 << 2 | 1 << 5) && !memcmp(p.role_defaults, "\x00\x01\x02\x05", 4));
        assert(generic_hid_axes(raw) == p.axes && raw[2] == 255 && raw[5] == 128);
        // The right stick is swapped, and one side inverted. The defaults for the app stay
        ini = "[Axes]\nrx = rz\nry = z\n[Invert]\ninvert_ry = 1\n"; generic_hid_reload(t[i].vid, t[i].pid);
        assert(IS(STICKS(255, 128, 255, 128), 255, 128, 128, 0) && IS(STICKS(128, 255, 128, 0), 128, 255, 0, 128));
        generic_hid_describe(&p); assert(!memcmp(p.role_defaults, "\x00\x01\x02\x05", 4)); generic_hid_axes(raw); assert(raw[2] == 128 && raw[5] == 0);
        // An axis that the controller does not have changes nothing, "none" turns it off
        ini = "rx = slider\nry = hat\nly = none\n"; generic_hid_reload(t[i].vid, t[i].pid);
        assert(IS(STICKS(0, 0, 255, 0), 0, 128, 255, 0));
        ini = NULL; generic_hid_reload(t[i].vid, t[i].pid); assert(IS(STICKS(0, 255, 0, 255), 0, 255, 0, 255));
        generic_hid_reset(); assert(generic_hid_axes(raw) == 0);
    }
    // X Y Z Rx Ry, no Rz: Z is a trigger and the right stick is on Rx and Ry, also with the shipped profile, which says otherwise
    static const uint8_t xy_rxry[] = { 0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x05, 0x09,0x30, 0x09,0x31, 0x09,0x32, 0x09,0x33, 0x09,0x34,
        0x81,0x02, 0x05,0x09, 0x19,0x01, 0x29,0x08, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02, 0xC0 };
    static const char *profiles[] = { NULL, "rx = z\nry = rz\nl2 = rx\nr2 = ry\n", "rx = z\nry = rz\n", "l2 = rx\nr2 = ry\nry = rz\n" };
    for (int i = 0; i < 4; i++) {
        ini = profiles[i]; assert(setup(0x1111, 0x3333, xy_rxry, sizeof xy_rxry));
        OrbisPadData o = report((uint8_t[]){ 128, 128, 0, 255, 0, 0 }, 6);
        assert(o.rightStick.x == 255 && o.rightStick.y == 0 && o.analogButtons.l2 == 0 && o.analogButtons.r2 == 0 && !o.buttons);
        o = report((uint8_t[]){ 128, 128, 200, 128, 128, 0 }, 6); assert(o.rightStick.x == 128 && o.analogButtons.l2 == 200 && o.buttons == DS4_BUTTON_L2);
    }
    ini = "rx = ry\nry = rx\n"; generic_hid_reload(0x1111, 0x3333); assert(IS(report((uint8_t[]){ 128, 128, 0, 255, 128, 0 }, 6), 128, 128, 128, 255)); ini = NULL;
    // No right stick, Accelerator and Brake are the triggers. "none" stays, also next to the right stick of the shipped profile,
    // and the last line for an axis counts
    static const uint8_t no_right[] = { 0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02,
        0x05,0x02, 0x09,0xC4, 0x09,0xC5, 0x81,0x02, 0x05,0x09, 0x19,0x01, 0x29,0x08, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02, 0xC0 };
    ini = "rx = z\nry = rz\nr2 = none\n"; assert(setup(0x1111, 0x4444, no_right, sizeof no_right));
    OrbisPadData one = report((uint8_t[]){ 128, 128, 255, 200, 0 }, 5); assert(!one.analogButtons.r2 && one.analogButtons.l2 == 200);
    ini = "r2 = rz\nrx = z\nrx = none\nl2 = accel\n"; generic_hid_reload(0x1111, 0x4444);
    one = report((uint8_t[]){ 128, 128, 255, 200, 0 }, 5); assert(one.analogButtons.l2 == 255 && one.analogButtons.r2 == 255);
    // The triggers of this one are Accelerator and Brake
    assert(setup(0x1111, 0x2222, android_pad, sizeof android_pad)); ANDROID(0, 0, 128, 200, 7);
    uint8_t raw[APP_LINK_AXES]; assert(generic_hid_axes(raw) == 0x327 && raw[9] == 200 && raw[8] == 7 && raw[0] == 128);
    AppLinkPad p; generic_hid_describe(&p); assert(p.axes == 0x327 && p.role_defaults[4] == 8 && p.role_defaults[5] == 9);
}

static void test_known_controllers(void) {
    // Known by ID or not, the layout comes from the controller. With the shipped profile too, which
    // names trigger axes (Rx / Ry) that this controller does not have.
    static const char profile[] = "[Buttons]\nbutton1 = cross\nbutton9 = l2\nbutton10 = r2\nbutton13 = ps\n[Axes]\nlx = x\nly = y\nrx = z\nry = rz\nl2 = rx\nr2 = ry\n";
    static const uint16_t ids[][2] = { { 0x1111, 0x2222 }, { 0x2DC8, 0x3012 }, { 0x3537, 0x1022 }, { 0x2717, 0x3144 }, { 0x1949, 0x0402 } };
    for (int p = 0; p < 2; p++) for (int i = 0; i < 5; i++) {
        ini = p ? profile : NULL;
        assert(setup(ids[i][0], ids[i][1], android_pad, sizeof android_pad) && asked >= 1);
        OrbisPadData o = ANDROID(0, 0, 128, 0, 0);
        assert(!o.buttons && o.leftStick.x == 128 && o.leftStick.y == 128 && o.rightStick.x == 128 && o.rightStick.y == 128);
        assert(ANDROID(1, 0, 128, 0, 0).buttons == DS4_BUTTON_CROSS);
        assert(ANDROID(0, 0x40, 128, 0, 0).buttons == DS4_BUTTON_R3);
        assert(ANDROID(0, 0, 0, 0, 0).leftStick.x == 0);
        o = ANDROID(0, 0, 128, 200, 0); assert(o.buttons == DS4_BUTTON_R2 && o.analogButtons.r2 == 200 && !o.analogButtons.l2);
        o = ANDROID(0, 0, 128, 0, 200); assert(o.buttons == DS4_BUTTON_L2 && o.analogButtons.l2 == 200);
    }
    ini = NULL;
    // The controller does not answer: still accepted, as before
    assert(setup(0x2DC8, 0x3012, NULL, 0) && !setup(0x1111, 0x2222, NULL, 0));
    // Fragile chipsets are never asked anything
    assert(setup(0x046D, 0xC218, android_pad, sizeof android_pad) && asked == 0);
    assert(setup(0x2563, 0x0575, android_pad, sizeof android_pad) && asked == 0);
    assert(setup(0x20BC, 0x5500, android_pad, sizeof android_pad) && asked == 0);
}

static void test_settings(void) {
    // Home button of generic controllers, with every way of declaring it
    for (int p = 0; p < 2; p++) {
        ini = p ? "button13 = ps\nbutton1 = ps\n" : NULL;
        assert(setup(0x2DC8, 0x3012, android_pad, sizeof android_pad));
        g_config.guide_action = CONFIG_GUIDE_NONE;     assert(ANDROID(0, 0x10, 128, 0, 0).buttons == DS4_BUTTON_PS);
        g_config.guide_action = CONFIG_GUIDE_SHARE;    assert(ANDROID(0, 0x10, 128, 0, 0).buttons == DS4_BUTTON_SHARE);
        ANDROID(0, 0, 128, 0, 0);
        g_config.guide_action = CONFIG_GUIDE_TOUCHPAD; assert(ANDROID(0, 0x10, 128, 0, 0).buttons == DS4_BUTTON_TOUCHPAD);
        assert(ANDROID(1, 0, 128, 0, 0).buttons == (p ? DS4_BUTTON_PS : DS4_BUTTON_CROSS));  // chosen by the user
    }
    ini = "button9 = ps\n"; // 12 buttons: no default Home, the profile names it
    assert(setup(0x1111, 0x2222, pc_pad, sizeof pc_pad));
    assert(report((uint8_t[]){ 128, 128, 128, 128, 0x08, 0x10 }, 6).buttons == DS4_BUTTON_TOUCHPAD);
    ini = NULL;
    assert(setup(0x2563, 0x0575, NULL, 0));
    assert(report((uint8_t[]){ 1, 128, 128, 128, 128, 8, 0, 1 }, 8).buttons == DS4_BUTTON_TOUCHPAD);
    g_config.guide_action = CONFIG_GUIDE_NONE;

    // Trigger sensitivity and swapped triggers
    assert(setup(0x2DC8, 0x3012, android_pad, sizeof android_pad));
    s_trans_cfg.trigger_threshold = 100;
    assert(!ANDROID(0, 0, 128, 99, 0).buttons && ANDROID(0, 0, 128, 100, 0).buttons == DS4_BUTTON_R2);
    s_trans_cfg.trigger_threshold = 30;
    ANDROID(0, 0, 128, 0, 0);
    g_config.swap_triggers_bumpers = 1;
    OrbisPadData o = ANDROID(0x40, 0, 128, 0, 0); assert(o.buttons == DS4_BUTTON_L2 && o.analogButtons.l2 == 255);
    o = ANDROID(0, 0, 128, 0, 200); assert(o.buttons == DS4_BUTTON_L1 && !o.analogButtons.l2);
    o = ANDROID(0x80, 0, 128, 200, 0); assert(o.buttons == (DS4_BUTTON_R1 | DS4_BUTTON_R2) && o.analogButtons.r2 == 255);
    g_config.swap_triggers_bumpers = 0;

    // Back / View applies to Minus, on short and full reports
    SwitchInputOnlyReport shrt = { 0, SWITCH_BTN_MINUS, 8, 128, 128, 128, 128 };
    SwitchFullReport full = {0}; full.report_id = 0x30; full.btn_shared = 0x01;
    for (int t = 0; t < 2; t++) {
        uint32_t want = t ? DS4_BUTTON_TOUCHPAD : DS4_BUTTON_SHARE;
        g_config.back_button_action = t ? CONFIG_BACK_TOUCHPAD : CONFIG_BACK_SHARE;
        translator_convert_switch(&shrt, &o, &s_trans_cfg); assert(o.buttons == want);
        translator_convert_switch_pro(&full, &o, &s_trans_cfg); assert(o.buttons == want);
    }
    g_config.back_button_action = CONFIG_BACK_SHARE;

    // Capture clicks the touchpad on both
    shrt.buttons1 = SWITCH_BTN_CAPTURE; full.btn_shared = 0x20;
    translator_convert_switch(&shrt, &o, &s_trans_cfg); assert(o.buttons == DS4_BUTTON_TOUCHPAD);
    translator_convert_switch_pro(&full, &o, &s_trans_cfg); assert(o.buttons == DS4_BUTTON_TOUCHPAD);
}

static void test_held_buttons(void) {
    // Home both as button 13 and as a consumer key
    uint8_t two_homes[sizeof android_pad + 18];
    memcpy(two_homes, android_pad, sizeof android_pad - 1);
    memcpy(two_homes + sizeof android_pad - 1, "\x05\x0C\x0A\x23\x02\x15\x00\x25\x01\x75\x01\x95\x01\x81\x02\x95\x07\x81\x03\xC0", 19);
    assert(setup(0x1111, 0x2222, two_homes, sizeof two_homes));
    uint8_t r[11] = { 3, 8, 0, 0, 128, 128, 128, 128 };
    assert(!report(r, 11).buttons);
    r[3] = 0x10; assert(report(r, 11).buttons == DS4_BUTTON_PS);
    r[3] = 0; r[10] = 1; assert(report(r, 11).buttons == DS4_BUTTON_PS);
    r[10] = 0; assert(!report(r, 11).buttons);

    // A profile saved while its button is held must not leave the old action pressed
    assert(ANDROID(1, 0, 128, 0, 0).buttons == DS4_BUTTON_CROSS);
    ini = "button1 = square\n"; generic_hid_reload(0x1111, 0x2222); ini = NULL;
    assert(ANDROID(1, 0, 128, 0, 0).buttons == DS4_BUTTON_SQUARE && !ANDROID(0, 0, 128, 0, 0).buttons);
}

static void test_switch_rumble(void) {
    uint8_t p[4], last = 0;
    encode_switch_rumble(p, 0, 0); assert(!memcmp(p, "\x00\x01\x40\x40", 4));
    for (int v = 0; v < 256; v++) for (int side = 0; side < 2; side++) {
        encode_switch_rumble(p, side ? v : 0, side ? 0 : v);
        if (!v) continue;
        int high = p[1] / 2, low = (p[3] - 0x40) * 2 + (p[2] >> 7);
        assert(p[0] == 0x74 && !(p[1] & 1) && (p[2] & 0x7F) == 0x3D && p[3] >= 0x40 && p[3] <= 0x72);
        int step = side ? low : high; assert(!(side ? high : low) && step >= 1 && step <= 100);
        if (side) { assert(step >= last); last = (uint8_t)step; }
        // Same speed as the motor asked for, within the 32 levels
        if (step >= 32) assert(fabs(pow(2, step / 32.0) / 8.7 * 255 - v) <= 9);
    }
    encode_switch_rumble(p, 255, 255); assert(!memcmp(p, "\x74\xC8\x3D\x72", 4));

    // The strong motor is on the left, the light one on the right (Issue #132)
    p_sceUsbdInterruptTransfer = interrupt;
    g_dev_handle = (libusb_device_handle *)1; g_usb_state.connected = true; g_usb_state.type = CONTROLLER_SWITCH_PRO;
    g_usb_state.endpoint_out = 0x02; s_switch_pro_full_mode = true;
    send_device_rumble(1, 255, 0); assert(last_out[0] == 0x10 && !memcmp(last_out + 2, "\x74\xC8\x3D\x72\x00\x01\x40\x40", 8));
    send_device_rumble(1, 0, 255); assert(!memcmp(last_out + 2, "\x00\x01\x40\x40\x74\xC8\x3D\x72", 8));
    send_device_rumble(1, 0, 0); assert(!memcmp(last_out + 2, "\x00\x01\x40\x40\x00\x01\x40\x40", 8));
    s_switch_pro_full_mode = false; g_usb_state.connected = false; g_dev_handle = NULL; g_usb_state.type = CONTROLLER_NONE;
}

static void send(const uint8_t *r, int n) { memcpy(next_report, r, n); next_len = n; poll_controller(1); }

static void test_ds4_format(void) {
    p_sceUsbdControlTransfer = control; p_sceUsbdInterruptTransfer = interrupt; p_sceUsbdCheckConnected = is_connected;
    static const uint8_t pc[8] = { 128, 128, 128, 128, 0x28 };        // Cross in the PC layout
    uint8_t ps4[64] = { 0x01, 128, 128, 128, 128, 0x28 };             // Cross in the PS4 layout
    struct { uint16_t vid, pid; const uint8_t *d; int n; bool ps4_first; ControllerType after; } t[] = {
        { 0x146B, 0x0902, pc_pad, sizeof pc_pad, false, CONTROLLER_GENERIC_HID },
        { 0x146B, 0x0902, pc_pad, sizeof pc_pad, true, CONTROLLER_DS4 },      // real PS4 controller: never touched
        { 0x146B, 0x0902, NULL, 0, false, CONTROLLER_DS4 },                   // no answer: nothing to fall back to
        { 0x054C, 0x05C4, pc_pad, sizeof pc_pad, false, CONTROLLER_DS4 },     // clone changing personality
    };
    for (int i = 0; i < 4; i++) {
        desc = t[i].d; desc_len = t[i].n; asked = 0;
        g_dev_handle = (libusb_device_handle *)1; g_claimed_interface = 0; s_primary.slot = 0;
        g_usb_state.connected = true; g_usb_state.type = CONTROLLER_DS4; g_usb_state.vid = t[i].vid; g_usb_state.pid = t[i].pid;
        g_usb_state.endpoint_in = 0x81; g_usb_state.endpoint_out = 0x03; g_usb_state.bInterval = 4;
        for (int k = 0; k < 40; k++) {
            if (t[i].ps4_first && k % 9 == 0) { send(ps4, 64); assert(sent.buttons == DS4_BUTTON_CROSS); }
            else send(pc, 8);
            if (k < 9) assert(g_usb_state.type == CONTROLLER_DS4 && !asked);
        }
        assert(g_usb_state.type == t[i].after);
        if (t[i].after == CONTROLLER_GENERIC_HID) assert(sent.buttons == DS4_BUTTON_CROSS && sent.leftStick.x == 128);
        close_controller();
        assert(!s_usb->ds4_foreign_reports);
        memset(&sent, 0, sizeof sent);
    }
}

int main(void) {
    translator_init(&s_trans_cfg); s_trans_cfg.stick_deadzone = 15; s_trans_cfg.trigger_threshold = 30;
    g_daemon_config.trigger_threshold = 30; g_daemon_config.stick_deadzone = 15;
    test_known_controllers();
    test_axes();
    test_settings();
    test_held_buttons();
    test_switch_rumble();
    test_ds4_format();
    puts("generic_hid: OK");
    return 0;
}
