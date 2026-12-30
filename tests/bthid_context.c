// Linux host test for the bthid context resolver and the Extended (Experimental) crash guard
// (Issues #107, #117, #128, #133, #149). Kernel calls are simulated on a synthetic code image laid
// out like the FW 9.00 disassembly of Issue #99.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../daemon/src/bt_driver.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 1000000;
static uint8_t image[AOB_SAFE_SCAN_END + 0x1000];
static bool pending, blocked, readonly_disk;
static int synced, capacity_calls, notified;
static uint32_t kernel_pid;
static uint32_t last_ctx;

void daemon_log(int l, const char *f, ...) { if (getenv("VERBOSE")) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); } }
void app_link_input(int slot, uint32_t pressed) {}
void daemon_notify(const char *f, ...) { notified++; }
uint64_t sceKernelGetProcessTime(void) { return 1; }
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_mkdir(const char *p, int m) { return 0; }
static bool requested;
static uint32_t exported;
static bool *marker(const char *p) { return strstr(p, "pending") ? &pending : strstr(p, "blocked") ? &blocked : strstr(p, "request") ? &requested : NULL; }
static int bt_opens;
int daemon_sys_open(const char *p, int flags, int mode) {
    if (!strcmp(p, "/dev/bt")) { bt_opens++; return -1; }
    if (strstr(p, "bthid_1100.bin")) return 9;
    bool *m = marker(p);
    if (!m) return -1;
    if (flags & 0x0200) { if (readonly_disk) return -1; *m = true; return 5; }
    return *m ? 5 : -1;
}
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_write(int fd, const void *b, size_t n) {
    if (fd == 9) { assert(!memcmp(b, image + AOB_SAFE_SCAN_START + exported, n)); exported += n; }
    return (int)n;
}
int daemon_sys_unlink(const char *p) { bool *m = marker(p); if (m) *m = false; return 0; }
void usb_driver_load_remap_for_bt(void) {}
void usb_driver_apply_bt_remap(OrbisPadData *d, uint16_t vid, uint16_t pid) {}
int daemon_sys_read(int fd, void *b, size_t n) { return -35; }
long daemon_sys_call6(long n, long a, long b, long c, long d, long e, long f) { return 0; }
int daemon_kernel_get_handle(void) { return 1; }
static int sw_version(void *p) { ((uint32_t *)p)[9] = s_current_fw_bcd << 16; return 0; }
int daemon_sys_dlsym(int h, const char *n, void **o) { *o = sw_version; return 0; }
int vpad_ensure_subsystem(void) { return 0; }
int vpad_get_assigned_slot_num(int s) { return 1; }
int32_t vpad_get_slot_user_id(int s) { (void)s; return -1; }
int daemon_sys_load_prx(const char *n, int *h) { (void)n; (void)h; return -1; }
int daemon_kernel_load_start_module(const char *p, int *h) { (void)p; (void)h; return -1; }
void vpad_reactivate_slot(int s) {}
int vpad_slot_open_dev(VPadSource s, uint64_t k, int *slot) { return -1; }
int vpad_send_data_slot(int s, const OrbisPadData *d) { return 0; }
void vpad_slot_close(int s) {}
long daemon_syscall(long n, ...) {
    va_list v; va_start(v, n); long a = va_arg(v, long), b = va_arg(v, long); va_end(v);
    if (n == SYS_SYNC || n == SYS_FSYNC) { synced++; return 0; }
    assert(n == SYS_KEXEC);
    if (a == (long)read_bthid_context) return find_bthid_context(image, (struct ContextRequest *)b);
    if (a == (long)read_code_chunk) return copy_code_chunk(image, (struct CodeReadRequest *)b);
    if (a == (long)controller_capacity) {
        struct CapacityRequest *r = (struct CapacityRequest *)b;
        // The marker must already be on disk whenever a derived offset is used for the first time
        if ((r->ctx_off != verified_ctx_off(s_current_fw_bcd) || s_current_fw_bcd == 0x1001) && !r->restore && !s_ext_proven) assert(pending && synced);
        capacity_calls++; last_ctx = r->ctx_off; r->pid = kernel_pid; if (!r->original) r->original = 22; return 0;
    }
    assert(!"unexpected kexec"); return -1;
}

static void put32(uint32_t at, uint32_t v) { memcpy(image + at, &v, 4); }
static void build(uint32_t vid0, uint32_t ctx, uint32_t lookup) {
    memset(image, 0x90, sizeof image);
    memcpy(image + vid0 - 0x43, "\x48\x8D\x05", 3); put32(vid0 - 0x40, ctx - (vid0 - 0x43 + 7));
    memcpy(image + vid0 - 0x34, "\x48\x8B\x38", 3);
    image[vid0 - 0x31] = 0xE8; put32(vid0 - 0x30, lookup - (vid0 - 0x31 + 5));
    memcpy(image + lookup + 0x20, "\x48\x81\xC3", 3); put32(lookup + 0x23, 0x1588);
    put32(vid0 + 0x900, 0x1574);
}
static const uint32_t deltas[5] = { 0, 0x870, 0x4642, 0x49F7, 0x4A75 };
static uint32_t resolve(uint32_t vid0, uint32_t fw, bool extra_pair) {
    uint32_t o[12]; int n = 0;
    if (extra_pair) { o[n++] = 0x59C869; o[n++] = 0x59C8C0; }
    for (int i = 0; i < 5; i++) { o[n++] = vid0 + deltas[i]; o[n++] = vid0 + deltas[i] + 0x30; }
    resolve_bthid_context(o, n / 2, fw);
    return s_derived_ctx_off;
}

static int reported_try(void) {
    BtDevice dev; bt_device_init_entry(&dev); dev.address = 0x112233445566;
    return apply_controller_capacity(&dev, 0);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) { // start after a crash: marker left on disk
        pending = true; g_daemon_config.dualsense_bt_mode = 2;
        ext_guard_refresh();
        assert(!pending && blocked && s_ext_blocked && notified == 1);
        // FW 10.01 crashed without the experimental choice: Safe Mode until the user selects it
        s_current_fw_bcd = 0x1001; g_daemon_config.dualsense_bt_mode = 1;
        build(0x5A5C46, 0x2611010, 0x5AB610); resolve(0x5A5C46, 0x1001, false);
        ext_guard_refresh(); assert(blocked && !verified_ctx_off(0x1001) && reported_try() == -1 && !capacity_calls);
        g_daemon_config.dualsense_bt_mode = 2; ext_guard_refresh(); assert(blocked && reported_try() == -1);
        g_daemon_config.dualsense_bt_mode = 0; ext_guard_refresh(); assert(!blocked);
        g_daemon_config.dualsense_bt_mode = 1; ext_guard_refresh(); assert(reported_try() == 0 && pending && last_ctx == 0x2611010);
        puts("bthid_context (after crash): OK");
        return 0;
    }
    // The displacement published for FW 9.00 (0x206DF96) gives the verified offset
    build(0x5A5E56, 0x2613DB0, 0x5AB840);
    assert(code_u32(image + 0x5A5E16) == 0x206DF96);
    assert(resolve(0x5A5E56, 0x0900, false) == 0x2613DB0);
    // FW 13.52 table starts with an isolated pair
    build(0x5B1616, 0x2612550, 0x5B7000);
    assert(resolve(0x5B1616, 0x1352, true) == 0x2612550);

    // Anything unexpected is refused
    build(0x5A4206, 0x2612550, 0x5A9BF0); image[0x5A4206 - 0x34] = 0x49; assert(!resolve(0x5A4206, 0x1100, false));
    build(0x5A4206, 0x2612554, 0x5A9BF0); assert(!resolve(0x5A4206, 0x1100, false));  // not pointer aligned
    build(0x5A4206, 0x0600000, 0x5A9BF0); assert(!resolve(0x5A4206, 0x1100, false));  // not in the data segment
    build(0x5A4206, 0x2612550, 0x100000); assert(!resolve(0x5A4206, 0x1100, false));  // call leaves the window
    build(0x5A4206, 0x2612550, 0x5A9BF0); put32(0x5A9BF0 + 0x23, 0); assert(!resolve(0x5A4206, 0x1100, false)); // other function
    build(0x5A4206, 0x2612550, 0x5A9BF0);
    memcpy(image + 0x5A4206 - 0x7C, image + 0x5A4206 - 0x43, 0x18);                   // two candidates
    put32(0x5A4206 - 0x79, 0x2612550 - (0x5A4206 - 0x7C + 7)); assert(!resolve(0x5A4206, 0x1100, false));

    // Code export: only on request, exactly the scan window, once
    export_bthid_code(0x1100); assert(!exported);
    requested = true; export_bthid_code(0x1100);
    assert(exported == AOB_SAFE_SCAN_END - AOB_SAFE_SCAN_START && !requested);
    export_bthid_code(0x1100); assert(exported == AOB_SAFE_SCAN_END - AOB_SAFE_SCAN_START);
    static struct CodeReadRequest out; out.offset = AOB_SAFE_SCAN_END - 1; assert(copy_code_chunk(image, &out) == 22);

    // Unverified firmware: nothing is written unless the user opted in
    BtDevice dev; bt_device_init_entry(&dev); dev.address = 0x112233445566;
    s_current_fw_bcd = 0x1100;
    build(0x5A4206, 0x2612550, 0x5A9BF0); assert(resolve(0x5A4206, 0x1100, false) == 0x2612550);
    g_daemon_config.dualsense_bt_mode = 1; ext_guard_refresh();
    assert(apply_controller_capacity(&dev, 0) == -1 && capacity_calls == 0 && !pending);

    // Opt-in: marker first, then the write; removed once stable
    g_daemon_config.dualsense_bt_mode = 2;
    readonly_disk = true; assert(apply_controller_capacity(&dev, 0) == -1 && capacity_calls == 0); readonly_disk = false;
    assert(apply_controller_capacity(&dev, 0) == 0 && last_ctx == 0x2612550 && pending && dev.original_capacity == 22);
    now += 10000000; ext_guard_poll(now); assert(pending);
    now += 25000000; ext_guard_poll(now); assert(!pending && s_ext_proven);
    assert(apply_controller_capacity(&dev, 0) == 0 && !pending);
    // Restoring works even after the user leaves the mode
    g_daemon_config.dualsense_bt_mode = 0; int c = capacity_calls;
    assert(apply_controller_capacity(&dev, 1) == 0 && capacity_calls == c + 1);

    // Verified firmware: same behaviour as before, no marker
    s_current_fw_bcd = 0x0900; g_daemon_config.dualsense_bt_mode = 1; s_ext_proven = false;
    assert(apply_controller_capacity(&dev, 0) == 0 && last_ctx == 0x2613DB0 && !pending);

    // FW 10.01, address of another project: used without a choice, but only if the console gives the same one, and guarded
    s_current_fw_bcd = 0x1001;
    build(0x5A5C46, 0x2611018, 0x5AB610); resolve(0x5A5C46, 0x1001, false);
    c = capacity_calls; assert(!verified_ctx_off(0x1001) && reported_try() == -1 && capacity_calls == c && !pending);
    image[0x5A5C46 - 0x34] = 0x49; assert(!resolve(0x5A5C46, 0x1001, false) && reported_try() == -1 && capacity_calls == c);
    build(0x5A5C46, 0x2611010, 0x5AB610); assert(resolve(0x5A5C46, 0x1001, false) == 0x2611010);
    assert(!verified_ctx_off(0x0960) && !verified_ctx_off(0x1000) && !verified_ctx_off(0x1070));
    readonly_disk = true; assert(reported_try() == -1 && capacity_calls == c); readonly_disk = false;
    assert(reported_try() == 0 && last_ctx == 0x2611010 && pending);
    AppLinkBluetooth state; bt_driver_app_state(&state); assert(state.verified && !state.experimental);
    now += 35000000; ext_guard_poll(now); assert(!pending && s_ext_proven);
    s_ext_proven = false; build(0x5A4206, 0x2612550, 0x5A9BF0); resolve(0x5A4206, 0x1100, false);

    // Marker writes are independent from the selected mode
    s_ext_blocked = blocked = true; s_current_fw_bcd = 0x1100; g_daemon_config.dualsense_bt_mode = 2;
    ext_guard_refresh(); assert(blocked && apply_controller_capacity(&dev, 0) == -1);   // stays off
    g_daemon_config.dualsense_bt_mode = 1; ext_guard_refresh(); assert(!blocked);       // user changed the option
    g_daemon_config.dualsense_bt_mode = 2; ext_guard_refresh();
    assert(apply_controller_capacity(&dev, 0) == 0 && pending);

    // Kernel code for the search of Bluetooth Low Energy: only inside the known part, also at its end
    uint8_t part[4096]; bt_driver_kernel_code(0x5A4206, part, 16); assert(!memcmp(part, image + 0x5A4206, 16));
    assert(bt_driver_kernel_code(BT_CODE_END - 100, part, 100) && !memcmp(part, image + BT_CODE_END - 100, 100) && bt_driver_kernel_code(BT_CODE_START, part, 4096));
    assert(!bt_driver_kernel_code(BT_CODE_END - 100, part, 101) && !bt_driver_kernel_code(BT_CODE_START - 1, part, 1) && !bt_driver_kernel_code(BT_CODE_START, part, 4097) && !bt_driver_kernel_code(0xFFFFFFF0u, part, 32));
    uint32_t place, lock; s_current_fw_bcd = 0x0900; bt_driver_kernel_places(&place, &lock); assert(place == 0x2613DB0);
    s_current_fw_bcd = 0x1100; bt_driver_kernel_places(&place, &lock); assert(place == s_derived_ctx_off && lock == s_discovered_lock);

    // /dev/bt not ready: a limited number of new attempts, 3 s apart, none after a shutdown
    s_current_fw_bcd = 0x0900;
    assert(bt_driver_init() == -2 && bt_opens == 1);
    for (int i = 0; i < 1000; i++) { bt_driver_poll_step(); now += 1000; }
    assert(bt_opens == 1);
    for (int i = 0; i < 100; i++) { bt_driver_poll_step(); now += 1000000; }
    assert(bt_opens == 1 + BT_RETRY_COUNT);
    assert(bt_driver_init() == -2); bt_driver_shutdown(); now += 10000000; bt_driver_poll_step();
    assert(bt_opens == 2 + BT_RETRY_COUNT);
    s_current_fw_bcd = 0x0505; assert(bt_driver_init() == -1); now += 10000000; bt_driver_poll_step();
    assert(bt_opens == 2 + BT_RETRY_COUNT);
    puts("bthid_context: OK");
    return 0;
}
