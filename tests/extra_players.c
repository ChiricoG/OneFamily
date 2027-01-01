// Linux host test for USB devices with several controllers (Issue #163): two-player arcade sticks and the Xbox 360
// wireless receiver. Runs the real driver on a simulated bus where every interface has its own reports.
#define main multi_usb_main
#include "multi_usb.c"
#undef main

typedef struct { uint8_t type[3]; uint8_t in, out, interval, packet; } Plan;     // one interface
typedef struct { uint16_t vid, pid; int n; Plan i[8]; } Model;
#define XIN(n, proto) { { 0xFF, 0x5D, proto }, 0x81 + n, 0x01 + n, 1, 32 }
#define HID(n, sub, proto) { { 3, sub, proto }, 0x81 + n, 0, 6, 8 }
enum { ARCADE_X, ARCADE_HID, WIRELESS, WIRED, GAMEPAD_KEYS, SAME_HID, SINGLE, MODELS };
static const Model models[MODELS] = {
    { 0x045E, 0x0719, 2, { { { 0xFF, 0x5D, 0x81 }, 0x81, 0x02, 1, 32 }, { { 0xFF, 0x5D, 0x81 }, 0x83, 0x04, 1, 32 } } },    // as in the report
    { 0xAA55, 0x0701, 3, { HID(0, 0, 0), HID(1, 0, 0), HID(2, 1, 2) } },                                                    // the same, and its trackball
    { 0x045E, 0x0719, 8, { XIN(0, 0x81), XIN(1, 0x82), XIN(2, 0x81), XIN(3, 0x82), XIN(4, 0x81), XIN(5, 0x82), XIN(6, 0x81), XIN(7, 0x82) } },
    { 0x045E, 0x028E, 4, { XIN(0, 1), XIN(1, 3), XIN(2, 2), { { 0xFF, 0xFD, 0x13 } } } },                                   // one controller, headset
    { 0x1234, 0x0001, 3, { HID(0, 0, 0), HID(1, 1, 1), HID(2, 0, 0) } },                                                    // one controller, keys, media keys
    { 0x1234, 0x0002, 2, { HID(0, 0, 0), HID(1, 0, 0) } },
    { 0x3537, 0x1098, 1, { XIN(0, 1) } },
};
static const uint8_t lever[] = { 0x05,0x01, 0x09,0x04, 0xA1,0x01, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02,
    0x05,0x09, 0x19,0x01, 0x29,0x0C, 0x25,0x01, 0x75,0x01, 0x95,0x0C, 0x81,0x02, 0x95,0x04, 0x81,0x01, 0xC0 };

typedef struct {
    bool plugged, broken[8];
    int model, open, closed, taken[8], given[8];
    uint8_t address, next_in[8][4][24];
    int next_n[8][4], queued[8], reads[8], writes[8];
    uint8_t out[8][12];
} Dev;
static Dev devs[5];
static const Model *model_of(Dev *d) { return &models[d->model]; }
static ssize_t x_list(libusb_device ***out) { int n = 0; for (int i = 0; i < 5; i++) if (devs[i].plugged) listed[n++] = (libusb_device *)&devs[i]; *out = listed; return n; }
static int32_t x_desc(libusb_device *d, struct libusb_device_descriptor *o) { memset(o, 0, sizeof *o); o->idVendor = model_of((Dev *)d)->vid; o->idProduct = model_of((Dev *)d)->pid; return 0; }
static int32_t x_cfg(libusb_device *d, struct libusb_config_descriptor **o) {
    static struct libusb_endpoint_descriptor e[8][2]; static struct libusb_interface_descriptor a[8]; static struct libusb_interface f[8]; static struct libusb_config_descriptor c;
    const Model *m = model_of((Dev *)d);
    for (int i = 0; i < m->n; i++) {
        e[i][0] = (struct libusb_endpoint_descriptor){ .bEndpointAddress = m->i[i].in, .bmAttributes = 3, .wMaxPacketSize = m->i[i].packet, .bInterval = m->i[i].interval };
        e[i][1] = (struct libusb_endpoint_descriptor){ .bEndpointAddress = m->i[i].out, .bmAttributes = 3, .wMaxPacketSize = 8, .bInterval = 8 };
        a[i] = (struct libusb_interface_descriptor){ .bInterfaceNumber = i, .bNumEndpoints = m->i[i].in ? m->i[i].out ? 2 : 1 : 0, .bInterfaceClass = m->i[i].type[0],
            .bInterfaceSubClass = m->i[i].type[1], .bInterfaceProtocol = m->i[i].type[2], .endpoint = e[i] };
        f[i] = (struct libusb_interface){ &a[i], 1 };
    }
    c = (struct libusb_config_descriptor){ .bNumInterfaces = m->n, .interface = f };
    *o = &c; return 0;
}
static uint8_t x_addr(libusb_device *d) { return ((Dev *)d)->address; }
static int32_t x_open(libusb_device *d, libusb_device_handle **h) { Dev *v = (Dev *)d; assert(v->plugged && !v->open); v->open++; *h = (libusb_device_handle *)d; return 0; }
static void x_close(libusb_device_handle *h) { Dev *v = (Dev *)h; assert(v->open == 1); for (int i = 0; i < 8; i++) assert(v->taken[i] == v->given[i]); v->open = 0; v->closed++; }
static int32_t x_claim(libusb_device_handle *h, int32_t i) { Dev *v = (Dev *)h; assert(v->open && v->taken[i] == v->given[i]); v->taken[i]++; return 0; }
static int32_t x_release(libusb_device_handle *h, int32_t i) { Dev *v = (Dev *)h; assert(v->open && v->taken[i] == v->given[i] + 1); v->given[i]++; return 0; }
static int32_t x_connected(libusb_device_handle *h) { return ((Dev *)h)->plugged ? 0 : 1; }
static int32_t x_control(libusb_device_handle *h, uint8_t t, uint8_t r, uint16_t v, uint16_t i, unsigned char *d, uint16_t n, uint32_t to) {
    Dev *f = (Dev *)h; assert(f->open);
    if (r != 6 || v != 0x2200 || t != 0x81) return -1;
    const Plan *p = &model_of(f)->i[i]; assert(p->type[0] == 3 && !p->type[2]); // keyboards and mice are not asked
    bool keys = f->model == GAMEPAD_KEYS && i == 2;
    memcpy(d, keys ? media : lever, keys ? sizeof media : sizeof lever); return keys ? sizeof media : sizeof lever;
}
static int32_t x_interrupt(libusb_device_handle *h, uint8_t ep, uint8_t *d, int32_t n, int32_t *done, uint32_t to) {
    Dev *f = (Dev *)h; int i = 0; *done = 0; assert(f->open);
    if (!f->plugged) return (int32_t)0x80240004;
    while ((ep & 0x80 ? model_of(f)->i[i].in : model_of(f)->i[i].out) != ep) assert(++i < 8);
    assert(f->taken[i] == f->given[i] + 1); // only interfaces that are ours
    if (!(ep & 0x80)) { f->writes[i]++; memset(f->out[i], 0, 12); memcpy(f->out[i], d, n < 12 ? n : 12); *done = n; return 0; }
    f->reads[i]++; if (to > max_timeout) max_timeout = to;
    if (f->broken[i]) { now += 500; return (int32_t)0x802400FF; }
    if (!f->queued[i]) { now += to * 1000; return (int32_t)0x80240007; }
    assert(n >= f->next_n[i][0]); memcpy(d, f->next_in[i][0], f->next_n[i][0]); *done = f->next_n[i][0]; now += 500;
    f->queued[i]--; memmove(f->next_in[i], f->next_in[i][1], 3 * 24); memmove(f->next_n[i], f->next_n[i] + 1, 3 * sizeof(int));
    return 0;
}

static void send(int v, int i, const uint8_t *d, int n) { Dev *f = &devs[v]; if (f->queued[i] == 4) return; memset(f->next_in[i][f->queued[i]], 0, 24); memcpy(f->next_in[i][f->queued[i]], d, n); f->next_n[i][f->queued[i]++] = n; }
static void wireless(int v, int i, uint8_t buttons) { uint8_t r[24] = { 0, 1, 0, 0xF0, 0, 0x13, 0, buttons }; send(v, i, r, 24); }
static void presence(int v, int i, bool there) { send(v, i, (uint8_t[]){ 0x08, there ? 0x80 : 0 }, 2); }
static void hid(int v, int i, uint8_t x, uint16_t buttons) { send(v, i, (uint8_t[]){ x, 128, (uint8_t)buttons, (uint8_t)(buttons >> 8) }, 4); }
static void insert(int v, int model) { static uint8_t address = 40; devs[v] = (Dev){ .plugged = true, .model = model, .address = address++ }; if (!address) address = 40; }
static void unplug(int v) { devs[v].plugged = false; run(1000000); assert(!devs[v].open); }
static int ours(int v) { int n = 0; for (int i = 0; i < 8; i++) n += devs[v].taken[i] - devs[v].given[i]; return n; }
#define A DS4_BUTTON_CROSS
#define B DS4_BUTTON_CIRCLE

static void test_arcade_xinput(void) {
    insert(0, ARCADE_X); run(5000000);
    assert(ours(0) == 2 && pad_count() == 1 && listed_pads() == 1 && usb_active_count() == 1 && devs[0].open == 1);
    assert(devs[0].out[0][3] == 0x42 && devs[0].writes[1] == 1 && !memcmp(devs[0].out[1], "\x08\x00\x0F\xC0", 4)); // LED 1, and "is somebody there?"
    // Alone: player 2 is only looked at now and then
    memset(devs[0].reads, 0, sizeof devs[0].reads); max_timeout = 0; run(1000000); assert(devs[0].reads[1] <= 20 && devs[0].reads[1] >= 14 && devs[0].reads[0] >= 80 && max_timeout == 8);
    wireless(0, 0, 0x10); run(200000); assert(pads[0].data.buttons == A && pad_count() == 1);
    wireless(0, 0, 0); run(200000);

    // One press and player 2 is there, with its own buttons, vibration and light
    presence(0, 1, true); wireless(0, 1, 0); run(200000); assert(pad_count() == 1);
    wireless(0, 1, 0x20); run(200000);
    assert(pad_count() == 2 && pads[1].key == 2 && pads[1].data.buttons == B && !pads[0].data.buttons && devs[0].out[1][3] == 0x43 && notes == 2);
    wireless(0, 0, 0x10); run(30000); assert(pads[0].data.buttons == A && pads[1].data.buttons == B);
    wireless(0, 1, 0x10); wireless(0, 0, 0); run(50000); assert(!pads[0].data.buttons && pads[1].data.buttons == A);
    wireless(0, 1, 0); run(50000);
    int w0 = devs[0].writes[0], w1 = devs[0].writes[1];
    rumble(pads[1].key, 200, 100); assert(devs[0].writes[0] == w0 && devs[0].writes[1] == w1 + 1 && devs[0].out[1][5] == 200);
    usb_driver_send_rumble_slot(0, 90, 90); assert(devs[0].writes[0] == w0 + 1 && devs[0].writes[1] == w1 + 1);
    assert(listed_pads() == 2 && strstr(status, "player = 2\n"));
    ask("50 2\n"); wireless(0, 0, 0x10); run(50000); assert(!learned[0]); wireless(0, 1, 0x40); run(50000); assert(!strcmp(learned, "50 16\n"));
    wireless(0, 0, 0); wireless(0, 1, 0); run(50000);

    // Out of range for a moment: still there. Turned off: player 2 leaves, and comes back with a button
    presence(0, 1, false); run(5000000); presence(0, 1, true); run(8000000); assert(pad_count() == 2);
    presence(0, 1, false); run(9000000); assert(pad_count() == 2); run(2000000); assert(pad_count() == 1 && pads[0].active && ours(0) == 2 && listed_pads() == 1);
    presence(0, 1, true); run(3000000); assert(pad_count() == 1); wireless(0, 1, 0x10); run(200000); assert(pad_count() == 2);

    // Firmware that does not tell the USB address: two players, but one device to look for on the bus
    for (int s = 0; s < 2; s++) { s_devices[s].address = 0; s_devices[s].dev = NULL; }
    run(3000000); assert(pad_count() == 2 && devs[0].closed == 0);

    // Errors on the second interface do not touch player 1
    devs[0].broken[1] = true; run(3000000); assert(pad_count() == 1 && pads[0].active && ours(0) == 1 && devs[0].open && usb_active_count() == 1);
    wireless(0, 0, 0x10); run(50000); assert(pads[0].data.buttons == A);
    unplug(0); assert(!pad_count() && !usb_active_count());
    // Both leave together, the device is closed once, and both come back
    insert(0, ARCADE_X); run(5000000); wireless(0, 1, 0); run(100000); wireless(0, 1, 0x10); run(200000); assert(pad_count() == 2);
    unplug(0); assert(devs[0].closed == 1 && !pad_count() && !listed_pads());
}

static void test_arcade_hid(void) {
    notes = 0; insert(0, ARCADE_HID); run(5000000);
    assert(ours(0) == 2 && !devs[0].taken[2] && pad_count() == 1 && listed_pads() == 1);    // the trackball stays with the PS4
    // A stick that sends something only when it changes: the first report is the press. The player joins when it is released
    hid(0, 1, 128, 2); run(200000); assert(pad_count() == 1);
    hid(0, 1, 128, 0); run(200000); assert(pad_count() == 2 && !pads[1].data.buttons);
    hid(0, 1, 0, 2); hid(0, 0, 255, 4); run(50000);
    assert(pads[1].data.buttons == A && pads[1].data.leftStick.x == 0 && pads[0].data.buttons == B && pads[0].data.leftStick.x == 255);
    assert(listed_pads() == 2); hid(0, 1, 128, 0); run(50000); ask("51 2\n"); hid(0, 1, 128, 0x10); run(50000); assert(!strcmp(learned, "51 5\n"));
    // The profile is the one of the model, for both
    assert(usb_driver_reload_hid_profiles() && generic_hid_get_nbuttons() == 12);
    unplug(0); assert(!pad_count());

    // A button that is always down is not a person
    insert(0, ARCADE_HID); run(5000000); hid(0, 1, 128, 8); run(5000000); assert(pad_count() == 1); unplug(0);
    // The same buttons on both interfaces, a moment later, and not read in order: one player
    insert(0, SAME_HID); run(5000000); assert(ours(0) == 2);
    for (int i = 0; i < 300; i++) {
        uint16_t b = i & 1 ? 0 : 1 << (i / 2 % 12);
        hid(0, i % 3 ? 1 : 0, 128, b); run(3000 + i * 37 % 9000); hid(0, i % 3 ? 0 : 1, 128, b); run(20000 + i * 7919 % 200000);
        assert(pad_count() == 1);
    }
    // Another button: a second player after all
    hid(0, 1, 128, 0); hid(0, 0, 128, 0); run(200000); hid(0, 0, 128, 1); hid(0, 1, 128, 2); run(300000); assert(pad_count() == 2);
    unplug(0);
}

static void test_receiver(void) {
    insert(0, WIRELESS); run(5000000); assert(ours(0) == 4 && devs[0].taken[6] && !devs[0].taken[1] && pad_count() == 1);
    // Controllers that are not there take no place from others
    for (int i = 1; i < 4; i++) { insert(i, SINGLE); run(9000000); assert(usb_active_count() == i + 1 && pad_count() == i + 1); }
    wireless(0, 2, 0); run(300000); wireless(0, 2, 0x10); run(300000); wireless(0, 2, 0); run(9000000); assert(pad_count() == 4 && listed_pads() == 4); // no free virtual pad
    unplug(3); assert(pad_count() == 3); run(3000000); assert(pad_count() == 3);
    wireless(0, 2, 0x10); run(300000); assert(pad_count() == 4 && devs[0].out[2][3] == 0x43); wireless(0, 2, 0); run(50000);
    for (int i = 1; i < 3; i++) unplug(i);
    for (int i = 4; i < 7; i += 2) { wireless(0, i, 0); run(300000); wireless(0, i, 0x10); run(3000000); wireless(0, i, 0); run(50000); }
    assert(pad_count() == 4 && devs[0].out[6][3] == 0x45 && listed_pads() == 4);
    max_timeout = 0; run(200000); assert(max_timeout == 3);
    unplug(0); assert(!pad_count());
}

static void test_one_controller(void) {
    for (int m = 0; m < 2; m++) { // only the keyboard of a gamepad is taken, as before
        insert(0, m ? GAMEPAD_KEYS : WIRED); run(5000000); assert(ours(0) == 1 + m && !devs[0].taken[2] && devs[0].taken[1] == m && pad_count() == 1); unplug(0);
    }
    g_daemon_config.multi_usb = 0; insert(0, ARCADE_X); run(5000000); assert(ours(0) == 1 && pad_count() == 1); unplug(0); g_daemon_config.multi_usb = 1;
}

// Anything in any order: interfaces are given back, no virtual pad is lost, nothing is read after it is closed
static void test_random(void) {
    srand(163);
    for (int step = 0; step < 60000; step++) {
        int v = rand() % 5, i = rand() % 8, what = rand() % 40;
        if (what == 0 && !devs[v].open) insert(v, rand() % MODELS);
        else if (what == 1 && rand() % 4 == 0) { if (devs[v].plugged && rand() & 1) devs[v].plugged = false; else unplug(v); }
        else if (what == 2 && rand() % 8 == 0) devs[v].broken[i] = true;
        else if (what < 20 && devs[v].plugged && i < models[devs[v].model].n) {
            if (models[devs[v].model].i[i].type[0] == 3) hid(v, i, (uint8_t)rand(), (uint16_t)(rand() & rand() & 0xFFF));
            else if (devs[v].model == ARCADE_X || devs[v].model == WIRELESS) { if (rand() % 6) wireless(v, i, rand() & rand() & 0xF0); else presence(v, i, rand() & 1); }
            else { uint8_t r[20] = { 0, 0x14, 0, (uint8_t)(rand() & rand() & 0xF0) }; send(v, i, r, 20); }
        }
        run(rand() % 60000);
        int used = 0; for (int s = 0; s < USB_MAX_CONTROLLERS; s++) used += usb_in_use(s) && s_devices[s].primary.slot >= 0;
        assert(used == pad_count() && usb_active_count() <= USB_MAX_DEVICES);
    }
    for (int v = 0; v < 5; v++) unplug(v);
    run(1000000); assert(!pad_count() && !usb_active_count() && !listed_pads());
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    p_sceUsbdGetDeviceList = x_list; p_sceUsbdFreeDeviceList = free_list; p_sceUsbdGetDeviceDescriptor = x_desc; p_sceUsbdGetActiveConfigDescriptor = x_cfg;
    p_sceUsbdOpen = x_open; p_sceUsbdClose = x_close; p_sceUsbdClaimInterface = x_claim; p_sceUsbdReleaseInterface = x_release; p_sceUsbdDetachKernelDriver = detach;
    p_sceUsbdCheckConnected = x_connected; p_sceUsbdControlTransfer = x_control; p_sceUsbdInterruptTransfer = x_interrupt; p_sceUsbdGetBusNumber = get_bus; p_sceUsbdGetDeviceAddress = x_addr;
    g_daemon_config.enable_rumble = g_daemon_config.multi_usb = 1; g_daemon_config.trigger_threshold = 30; g_daemon_config.stick_deadzone = 15;
    translator_init(&s_trans_cfg); vpad_set_rumble_callback(send_usb_rumble);
    test_arcade_xinput();
    test_arcade_hid();
    test_receiver();
    test_one_controller();
    test_random();
    usb_driver_shutdown();
    puts("extra_players: OK");
    return 0;
}
