// Linux host test for the virtual pads next to other controllers (Issues #152, #157): scePadSetConnection is used only
// for a lone pad. The system libraries are replaced; what the PS4 does with the calls can be seen only on a console.
#include <assert.h>
#include <stdarg.h>
#include "../daemon/src/vpad.c"

DaemonConfig g_daemon_config;
PluginConfig g_config;
static uint64_t now = 10000000;
static char all_log[1 << 16];
void daemon_log(int l, const char *f, ...) { char t[512]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); assert(strlen(all_log) + strlen(t) + 2 < sizeof all_log); strcat(strcat(all_log, t), "\n"); if (getenv("VERBOSE")) puts(t); }
void app_link_output(int slot, uint8_t large, uint8_t small) {}
void app_link_input(int slot, uint32_t pressed) {}
bool app_link_is_muted(int slot) { return false; }
void daemon_notify(const char *f, ...) {}
uint64_t daemon_sys_time_us(void) { return now; }
int daemon_sys_usleep(uint32_t us) { now += us; return 0; }
long daemon_syscall(long n, ...) { return -1; }
int daemon_sys_load_prx(const char *p, int *h) { return -1; }
int daemon_kernel_load_start_module(const char *p, int *h) { return -1; }
int daemon_kernel_is_module_loaded(const char *n) { return 1; }
int daemon_sys_dlsym(int h, const char *n, void **o) { return -1; }

// One controller for each user: 0 = none, 1 = original DualShock 4, 2 = virtual pad
static struct { int kind, late; } user[4];
static int users, opened, connects, disconnects, added, binds, list_rc, open_rc;
static unsigned gone; // users who logged out, by number
static int warm_up, warm_rc;
static int login_list(SceUserServiceLoginUserIdList *l) { int n = 0; if (warm_up > 0) { warm_up--; memset(l, 0, sizeof *l); return warm_rc; } for (int i = 0; i < 4; i++) l->userId[i] = -1; for (int i = 0; i < users; i++) if (!(gone >> i & 1)) l->userId[n++] = 0x10000001 + i; return list_rc; }
static int32_t get_handle(int32_t u, uint32_t t, uint32_t i) { return -1; }
static int32_t pad_open(int32_t u, int32_t t, int32_t i, void *p) { if (open_rc) return open_rc; opened++; return 0x100 + (u - 0x10000001); }
static int32_t pad_close(int32_t h) { opened--; return 0; }
static OrbisPadData inserted[8]; // the last state of each virtual pad, by the order in which it was added
static int virtual_of[4] = { -1, -1, -1, -1 }; // the virtual pad that a user chose, -1 = an original DualShock 4
static int32_t read_state(int32_t h, void *p) { int u = h - 0x100; assert(u >= 0 && u < 4 && opened > 0); if (user[u].late-- > 0) return 0;
    if (virtual_of[u] >= 0) *(OrbisPadData *)p = inserted[virtual_of[u] % 8]; else { OrbisPadData *d = p; d->leftStick.x = 127 + now / 3000 % 3; d->leftStick.y = 128; d->rightStick.x = 126 + now / 7000 % 4; d->rightStick.y = 129; }
    ((OrbisPadData *)p)->connected = user[u].kind != 0; return 0; }
static int add_device(const ScePadVirtualDeviceParam *p, int *h) { *h = 0x6030D + 0x60000 * added++; return 0; }
static int delete_device(int h) { return 0; }
static int insert_data(int h, const void *d) { inserted[(h - 0x6030D) / 0x60000 % 8] = *(const OrbisPadData *)d; return 0; }
static int set_connection(int h, int on) { if (on) connects++; else disconnects++; return 0; }
static int bind_user(int d, int32_t u) { binds++; return 0; }
static int log_has(const char *t) { return strstr(all_log, t) != NULL; }

static void start(int mode, int logged_in, int first, int second) {
    memset(g_slots, 0, sizeof g_slots); memset(user, 0, sizeof user); all_log[0] = 0; connects = disconnects = binds = list_rc = open_rc = 0;
    s_last_login_count = -1; g_daemon_config.mode = mode; users = logged_in; user[0].kind = first; user[1].kind = second; now += 5000000;
}
static unsigned off; // the virtual pads that were to be turned off
static void play(double seconds) { // the main loop
    for (uint64_t end = now + (uint64_t)(seconds * 1e6); now < end; now += 4000) {
        OrbisPadData d; memset(&d, 0, sizeof d); d.leftStick.x = d.rightStick.x = d.rightStick.y = 128; d.leftStick.y = 127 + now / 9000 % 3; d.connected = 1;
        for (int i = 0; i < VPAD_MAX_SLOTS; i++) if (g_slots[i].active) vpad_send_data_slot(i, &d);
        unsigned m = vpad_poll_logout(now); off |= m;
        for (int i = 0; i < VPAD_MAX_SLOTS; i++) if (m >> i & 1) vpad_slot_close(i);
    }
}
static void login_start(int mode, int logged_in) { start(mode, logged_in, 1, 1); user[2].kind = user[3].kind = 1; gone = off = 0; now += 60000000; for (int i = 0; i < 4; i++) virtual_of[i] = -1; memset(&s_users, 0, sizeof s_users); memset(&s_mark, 0, sizeof s_mark); added = 0; }
static void log_out(int n) { gone |= 1u << n; user[n].kind = 0; virtual_of[n] = -1; }

static int open_pad(uint64_t key) { int slot = -1; now += 5000000; assert(vpad_slot_open_dev(VPAD_SOURCE_BT, key, &slot) == 0 && slot >= 0 && !opened); return slot; }

int main(void) {
    g_hMbus = g_hPad = g_hUserService = g_hHidControl = 1;
    p_sceUserServiceGetLoginUserIdList = (sceUserServiceGetLoginUserIdList_t)login_list; p_scePadGetHandle = get_handle; p_scePadOpen = pad_open; p_scePadClose = pad_close;
    p_scePadReadState = read_state; p_scePadVirtualDeviceAddDevice = add_device; p_scePadVirtualDeviceDeleteDevice = delete_device; p_scePadVirtualDeviceInsertData = insert_data;
    p_scePadSetConnection = set_connection; p_sceMbusBindDeviceWithUserId = bind_user;

    // Alone: as before
    start(CONFIG_MODE_AUTO, 1, 0, 0); int a = open_pad(1); assert(connects == 1 && log_has("Users: 1 logged in (0x00000000), 0 with a connected controller (0x00000000)")); user[0].kind = 2; vpad_slot_close(a); assert(disconnects == 1);
    // Nobody logged in yet, or the list cannot be read: as before
    start(CONFIG_MODE_AUTO, 0, 0, 0); a = open_pad(1); assert(connects == 1); vpad_slot_close(a); assert(disconnects == 1);
    start(CONFIG_MODE_AUTO, 1, 1, 0); list_rc = -1; a = open_pad(1); assert(connects == 1); vpad_slot_close(a);
    start(CONFIG_MODE_AUTO, 1, 1, 0); open_rc = -1; a = open_pad(1); assert(connects == 1); vpad_slot_close(a);

    // Issue #157: a DualShock 4 is player 1, the DualSense joins and leaves
    start(CONFIG_MODE_AUTO, 1, 1, 0); a = open_pad(1); assert(!connects && log_has("skipped: another controller is connected"));
    users = 2; user[1].kind = 2; vpad_slot_close(a); assert(!disconnects && !opened);
    start(CONFIG_MODE_AUTO, 2, 0, 1); a = open_pad(1); assert(!connects); vpad_slot_close(a); assert(!disconnects);       // it is player 2
    start(CONFIG_MODE_AUTO, 1, 1, 0); user[0].late = 2; a = open_pad(1); assert(!connects); vpad_slot_close(a);            // its first states are empty
    start(CONFIG_MODE_SECONDARY, 2, 1, 0); a = open_pad(1); assert(!connects && binds == 1); vpad_slot_close(a);
    // The DualShock 4 joins later: the DualSense must not silence it when it leaves
    start(CONFIG_MODE_AUTO, 1, 0, 0); a = open_pad(1); assert(connects == 1); users = 2; user[0].kind = 2; user[1].kind = 1; vpad_slot_close(a); assert(!disconnects);
    // Merge mode replaces the controller of the first user: as before
    start(CONFIG_MODE_MERGE, 1, 1, 0); a = open_pad(1); assert(connects == 1 && binds == 1); vpad_slot_close(a); assert(disconnects == 1);

    // The user service was just started by OneFamily: its list is empty, or an error, for a moment (Issue #157)
    for (int error = 0; error < 2; error++) {
        start(CONFIG_MODE_AUTO, 1, 1, 0); warm_up = 3; warm_rc = error ? -1 : 0; a = -1; now += 5000000; s_user_service_us = now;
        assert(!vpad_slot_open_dev(VPAD_SOURCE_BT, 1, &a) && !warm_up && !connects); vpad_slot_close(a);
    }
    start(CONFIG_MODE_AUTO, 0, 0, 0); now += 5000000; s_user_service_us = now; uint64_t before = now; assert(!vpad_slot_open_dev(VPAD_SOURCE_BT, 1, &a) && connects == 1 && now - before < 300000); vpad_slot_close(a);
    s_user_service_us = 0;

    // Issue #152: several virtual pads
    start(CONFIG_MODE_AUTO, 1, 0, 0); a = open_pad(1); int b = open_pad(2); assert(connects == 1 && a != b && log_has("another virtual pad is active"));
    vpad_slot_close(a); assert(!disconnects); user[0].kind = 2; vpad_slot_close(b); assert(disconnects == 1);

    // A user logs in or out: in AUTO mode OneFamily never presses PS by itself (Issue #101)
    start(CONFIG_MODE_AUTO, 1, 0, 0); a = open_pad(1); vpad_check_user_rebind(CONFIG_MODE_AUTO); users = 0; vpad_check_user_rebind(CONFIG_MODE_AUTO); assert(connects == 1 && !g_slots[a].ps_pulse_active);
    vpad_slot_close(a);
    start(CONFIG_MODE_MERGE, 1, 0, 0); a = open_pad(1); vpad_check_user_rebind(CONFIG_MODE_MERGE); users = 2; vpad_check_user_rebind(CONFIG_MODE_MERGE); assert(connects == 2 && binds == 2);
    vpad_slot_close(a);
    // Issue #166: somebody logs out. Alone: turned off within three seconds, without looking at the controllers
    login_start(CONFIG_MODE_AUTO, 1); a = open_pad(1); virtual_of[0] = 0; play(20); assert(!off && !s_mark.tries); log_out(0); play(3); assert(off == 1u << a && !g_slots[a].active && !opened);
    // Nobody logged in since the start, or the list is wrong once: nothing happens
    login_start(CONFIG_MODE_AUTO, 0); a = open_pad(1); play(20); assert(!off); users = 1; play(20); assert(!off);
    gone = 1; play(1); gone = 0; play(5); assert(!off); list_rc = -1; gone = 1; play(10); assert(!off); vpad_slot_close(a);
    // Rest Mode: the list is different afterwards, but nobody logged out
    login_start(CONFIG_MODE_AUTO, 1); a = open_pad(1); play(5); now += 60000000; gone = 1; play(10); assert(!off); vpad_slot_close(a);

    // A DualShock 4 and a DualSense. Only the one of who leaves is turned off
    for (int who = 0; who < 2; who++) {
        login_start(CONFIG_MODE_AUTO, 2); a = open_pad(1); virtual_of[1] = 0; play(10); assert(g_slots[a].owner == 0x10000002 && !opened && !off);
        log_out(who); play(5); assert(off == (who ? 1u << a : 0) && !opened); if (!who) vpad_slot_close(a);
    }
    // Four users with four virtual pads, chosen in another order
    for (int who = 0; who < 4; who++) {
        login_start(CONFIG_MODE_AUTO, 4); for (int i = 0; i < 4; i++) { open_pad(i + 1); virtual_of[i] = 3 - i; }
        play(10); for (int i = 0; i < 4; i++) assert(g_slots[3 - i].owner == 0x10000001 + i);
        log_out(who); play(5); assert(off == 1u << (3 - who)); users = 0; play(5); assert(off == 15 && !opened);
    }
    // The user is chosen only after some time. Before that nobody knows whose it is, and it stays on
    login_start(CONFIG_MODE_AUTO, 3); a = open_pad(1); play(30); assert(!g_slots[a].owner); log_out(2); play(5); assert(!off && !g_slots[a].owner);
    virtual_of[1] = 0; play(10); assert(g_slots[a].owner == 0x10000002); log_out(1); play(5); assert(off == 1u << a);
    // The pad moved to another user: it stays on when the first one leaves
    login_start(CONFIG_MODE_AUTO, 3); a = open_pad(1); virtual_of[0] = 0; play(10); assert(g_slots[a].owner == 0x10000001); virtual_of[0] = -1; virtual_of[1] = 0; log_out(0); play(5); assert(!off && g_slots[a].owner == 0x10000002);
    log_out(1); play(5); assert(off == 1u << a);
    // It moved, and OneFamily notices it when somebody else logs in
    login_start(CONFIG_MODE_AUTO, 3); gone = 4; a = open_pad(1); virtual_of[0] = 0; play(10); virtual_of[0] = -1; virtual_of[1] = 0; gone = 0; play(10); assert(g_slots[a].owner == 0x10000002); vpad_slot_close(a);
    // The controllers of the users cannot be read: nobody is turned off until everybody has left
    login_start(CONFIG_MODE_AUTO, 2); open_rc = -1; a = open_pad(1); virtual_of[1] = 0; play(100); assert(s_mark.tries == MARK_TRIES); log_out(1); play(5); assert(!off); log_out(0); play(5); assert(off == 1u << a);
    // USB controllers keep their virtual pad
    login_start(CONFIG_MODE_AUTO, 1); now += 5000000; assert(!vpad_slot_open_dev(VPAD_SOURCE_USB, 7, &a)); play(5); log_out(0); play(5); assert(!off && g_slots[a].active); vpad_slot_close(a);
    // Another mode: OneFamily chose the user. The one who stays is not bound again before the pad is released
    login_start(CONFIG_MODE_SECONDARY, 2); a = open_pad(1); play(5); assert(g_slots[a].bound_user_id == 0x10000002 && !s_mark.tries); binds = 0; log_out(1); vpad_check_user_rebind(CONFIG_MODE_SECONDARY); assert(!binds && !g_slots[a].ps_pulse_active); play(5); assert(off == 1u << a);
    puts("vpad_connection: OK");
    return 0;
}
