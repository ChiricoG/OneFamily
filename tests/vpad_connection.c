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
static int login_list(SceUserServiceLoginUserIdList *l) { for (int i = 0; i < 4; i++) l->userId[i] = i < users ? 0x10000001 + i : -1; return list_rc; }
static int32_t get_handle(int32_t u, uint32_t t, uint32_t i) { return -1; }
static int32_t pad_open(int32_t u, int32_t t, int32_t i, void *p) { if (open_rc) return open_rc; opened++; return 0x100 + (u - 0x10000001); }
static int32_t pad_close(int32_t h) { opened--; return 0; }
static int32_t read_state(int32_t h, void *p) { int u = h - 0x100; assert(u >= 0 && u < 4 && opened > 0); if (user[u].late-- > 0) return 0; ((OrbisPadData *)p)->connected = user[u].kind != 0; return 0; }
static int add_device(const ScePadVirtualDeviceParam *p, int *h) { *h = 0x6030D + 0x60000 * added++; return 0; }
static int delete_device(int h) { return 0; }
static int insert_data(int h, const void *d) { return 0; }
static int set_connection(int h, int on) { if (on) connects++; else disconnects++; return 0; }
static int bind_user(int d, int32_t u) { binds++; return 0; }
static int log_has(const char *t) { return strstr(all_log, t) != NULL; }

static void start(int mode, int logged_in, int first, int second) {
    memset(g_slots, 0, sizeof g_slots); memset(user, 0, sizeof user); all_log[0] = 0; connects = disconnects = binds = list_rc = open_rc = 0;
    s_last_login_count = -1; g_daemon_config.mode = mode; users = logged_in; user[0].kind = first; user[1].kind = second; now += 5000000;
}
static int open_pad(uint64_t key) { int slot = -1; now += 5000000; assert(vpad_slot_open_dev(VPAD_SOURCE_BT, key, &slot) == 0 && slot >= 0 && !opened); return slot; }

int main(void) {
    g_hMbus = g_hPad = g_hUserService = g_hHidControl = 1;
    p_sceUserServiceGetLoginUserIdList = (sceUserServiceGetLoginUserIdList_t)login_list; p_scePadGetHandle = get_handle; p_scePadOpen = pad_open; p_scePadClose = pad_close;
    p_scePadReadState = read_state; p_scePadVirtualDeviceAddDevice = add_device; p_scePadVirtualDeviceDeleteDevice = delete_device; p_scePadVirtualDeviceInsertData = insert_data;
    p_scePadSetConnection = set_connection; p_sceMbusBindDeviceWithUserId = bind_user;

    // Alone: as before
    start(CONFIG_MODE_AUTO, 1, 0, 0); int a = open_pad(1); assert(connects == 1); user[0].kind = 2; vpad_slot_close(a); assert(disconnects == 1);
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

    // Issue #152: several virtual pads
    start(CONFIG_MODE_AUTO, 1, 0, 0); a = open_pad(1); int b = open_pad(2); assert(connects == 1 && a != b && log_has("another virtual pad is active"));
    vpad_slot_close(a); assert(!disconnects); user[0].kind = 2; vpad_slot_close(b); assert(disconnects == 1);

    // A user logs in or out: in AUTO mode OneFamily never presses PS by itself (Issue #101)
    start(CONFIG_MODE_AUTO, 1, 0, 0); a = open_pad(1); vpad_check_user_rebind(CONFIG_MODE_AUTO); users = 0; vpad_check_user_rebind(CONFIG_MODE_AUTO); assert(connects == 1 && !g_slots[a].ps_pulse_active);
    vpad_slot_close(a);
    start(CONFIG_MODE_MERGE, 1, 0, 0); a = open_pad(1); vpad_check_user_rebind(CONFIG_MODE_MERGE); users = 2; vpad_check_user_rebind(CONFIG_MODE_MERGE); assert(connects == 2 && binds == 2);
    vpad_slot_close(a);
    puts("vpad_connection: OK");
    return 0;
}
