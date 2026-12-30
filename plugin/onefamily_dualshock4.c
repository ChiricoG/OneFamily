/*
 * OneFamily DualShock 4 settings (GoldHEN plugin)
 *
 * The PS4 reads its own controllers without OneFamily. This plugin changes what a game gets from them: buttons,
 * deadzones and vibration, for each PS4 user. Settings: include/onefamily_ds4.h.
 *
 * The controllers of OneFamily have their own settings in the payload. Their users are in onefamily.status, and
 * the plugin leaves them alone. When it is not sure whose controller it is, it changes nothing.
 *
 * Build: see build.sh (uses the bundled GoldHEN Plugins SDK, MIT).
 */
#include "Common.h"
#include "HDE64.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/Pad.h>
#include <orbis/libkernel.h>
#include "onefamily_ds4.h"

#define OF_LOG_FILE         "/data/onefamily/ds4_plugin.log"
#define OF_STATUS_FILE      "/data/onefamily/onefamily.status"
#define OF_STATUS_USER_FILE "/user/data/onefamily/onefamily.status"
#define OF_APP_TITLE        "XBOX00001"     // the Companion App shows the real buttons
#define OF_MAX_HANDLES      16
#define OF_MAX_VIRTUAL      8

#define OF_ATTR_PUBLIC __attribute__((visibility("default")))
#define OF_ATTR_HIDDEN __attribute__((weak)) __attribute__((visibility("hidden")))

OF_ATTR_PUBLIC const char *g_pluginName = "onefamily_dualshock4";
OF_ATTR_PUBLIC const char *g_pluginDesc = "OneFamily settings for the original DualShock 4";
OF_ATTR_PUBLIC const char *g_pluginAuth = "OneFamily";
OF_ATTR_PUBLIC uint32_t g_pluginVersion = 0x00010000;

// ScePadData: scePadRead fills an array of these
_Static_assert(sizeof(OrbisPadData) == 120, "wrong size of ScePadData");

static int g_log_flags = O_TRUNC;           // only the last game

static void of_log(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n >= sizeof(line)) n = (int)sizeof(line) - 1;
    int fd = sceKernelOpen(OF_LOG_FILE, O_WRONLY | O_CREAT | g_log_flags, 0666);
    if (fd < 0) return;
    g_log_flags = O_APPEND;
    (void)sceKernelWrite(fd, line, (size_t)n);
    sceKernelClose(fd);
}

#include "plugin_hook.h"

/* ---- Settings ---- */

typedef struct {
    OfDs4Config config;
    int unknown;                            // the payload is older and does not tell the users
    int virtual_count;
    int32_t virtual_users[OF_MAX_VIRTUAL];  // their controller belongs to OneFamily
} of_state;

// The worker fills the one that is not in use, then switches. The next change is at least a second later
static of_state g_states[2];
static volatile int32_t g_current;
static char g_text[OF_DS4_MAX_FILE], g_seen_config[OF_DS4_MAX_FILE], g_seen_status[OF_DS4_MAX_FILE];

// -1 = no such file
static int of_read(const char *path, char *out, int size) {
    int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    int n = 0;
    while (n < size - 1) {
        int r = (int)sceKernelRead(fd, out + n, (size_t)(size - 1 - n));
        if (r <= 0) break;
        n += r;
    }
    sceKernelClose(fd);
    out[n] = '\0';
    return n;
}

static int of_read_either(const char *a, const char *b, char *out, int size) {
    int n = of_read(a, out, size);
    return n >= 0 ? n : of_read(b, out, size);
}

static void of_parse_virtual(of_state *s, const char *status) {
    s->virtual_count = 0;
    for (const char *p = status; (p = strstr(p, "\nuser_id = ")) != NULL && s->virtual_count < OF_MAX_VIRTUAL;) {
        p += strlen("\nuser_id = ");
        int32_t user = (int32_t)strtoul(p, NULL, 16);
        if (user != 0 && user != -1) s->virtual_users[s->virtual_count++] = user;
    }
    s->unknown = strstr(status, "\n[pad]") && !strstr(status, "\nuser_id = ");
}

// Returns 1 when something changed
static int of_load_settings(void) {
    int changed = 0;
    if (of_read_either(OF_DS4_FILE, OF_DS4_USER_FILE, g_text, sizeof(g_text)) > 0 && strcmp(g_text, g_seen_config) != 0) {
        strcpy(g_seen_config, g_text);
        changed = 1;
    }
    // Without the last line the payload is still writing it. No file: OneFamily has no controllers
    int n = of_read_either(OF_STATUS_FILE, OF_STATUS_USER_FILE, g_text, sizeof(g_text));
    if (n < 0) g_text[0] = '\0';
    if ((n < 0 || strstr(g_text, "\nend = 1")) && strcmp(g_text, g_seen_status) != 0) {
        strcpy(g_seen_status, g_text);
        changed = 1;
    }
    if (!changed) return 0;
    int next = 1 - __atomic_load_n(&g_current, __ATOMIC_RELAXED);
    of_parse_virtual(&g_states[next], g_seen_status);
    strcpy(g_text, g_seen_config);
    of_ds4_parse(&g_states[next].config, g_text);
    __atomic_store_n(&g_current, next, __ATOMIC_RELEASE);
    return 1;
}

static volatile int32_t g_running, g_worker_started;
static OrbisPthread g_worker;

static volatile int32_t g_hooks_missing;     // the game has not loaded libScePad yet
static int of_install_all(void);

static void *of_worker(void *arg) {
    (void)arg;
    for (int i = 1; __atomic_load_n(&g_running, __ATOMIC_ACQUIRE); i++) {
        sceKernelUsleep(100000u);
        if (g_hooks_missing && of_install_all()) g_hooks_missing = 0;
        if (i % 20 == 0) of_load_settings();
    }
    return NULL;
}

static void of_ensure_worker(void) {
    if (__atomic_exchange_n(&g_worker_started, 1, __ATOMIC_ACQ_REL)) return;
    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
    if (scePthreadCreate(&g_worker, NULL, of_worker, NULL, "of_ds4") != 0) {
        __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE); // the settings stay as they were at the start
        of_log("load: no worker\n");
    }
}

/* ---- Whose controller is it ---- */

static struct { volatile int32_t used, handle, user; } g_handles[OF_MAX_HANDLES];

static void of_forget(int32_t handle) {
    for (int i = 0; i < OF_MAX_HANDLES; i++) {
        if (__atomic_load_n(&g_handles[i].used, __ATOMIC_ACQUIRE) == 2 && g_handles[i].handle == handle)
            __atomic_store_n(&g_handles[i].used, 0, __ATOMIC_RELEASE);
    }
}

static void of_remember(int32_t handle, int32_t user, int32_t type) {
    if (handle < 0) return;
    int32_t old = 0;
    for (int i = 0; i < OF_MAX_HANDLES; i++) {
        if (__atomic_load_n(&g_handles[i].used, __ATOMIC_ACQUIRE) != 2 || g_handles[i].handle != handle) continue;
        if (g_handles[i].user == user && type == ORBIS_PAD_PORT_TYPE_STANDARD) return;
        old = 1;
    }
    if (old) of_forget(handle);
    if (type != ORBIS_PAD_PORT_TYPE_STANDARD || user <= 0xFF) return; // guitars, remote controls, "any user"
    for (int i = 0; i < OF_MAX_HANDLES; i++) {
        int32_t free_slot = 0;
        if (!__atomic_compare_exchange_n(&g_handles[i].used, &free_slot, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
        g_handles[i].handle = handle;
        g_handles[i].user = user;
        __atomic_store_n(&g_handles[i].used, 2, __ATOMIC_RELEASE);
        break;
    }
    of_ensure_worker();
    of_log("pad: handle=0x%X user=0x%08X\n", (unsigned)handle, (unsigned)user);
}

// NULL = leave it alone
static const OfDs4Settings *of_settings_of(int32_t handle) {
    for (int i = 0; i < OF_MAX_HANDLES; i++) {
        if (__atomic_load_n(&g_handles[i].used, __ATOMIC_ACQUIRE) != 2 || g_handles[i].handle != handle) continue;
        of_state *s = &g_states[__atomic_load_n(&g_current, __ATOMIC_ACQUIRE)];
        int32_t user = g_handles[i].user;
        if (!s->config.enabled || s->unknown) return NULL;
        for (int v = 0; v < s->virtual_count; v++) {
            if (s->virtual_users[v] == user) return NULL;
        }
        const OfDs4Settings *own = of_ds4_own(&s->config, user);
        return own ? own : &s->config.s[0];
    }
    return NULL;
}

/* ---- ScePad hooks ---- */

typedef int32_t (*pad_open_fn)(int32_t, int32_t, int32_t, void *);
typedef int32_t (*pad_handle_fn)(int32_t, uint32_t, uint32_t);
typedef int32_t (*pad_close_fn)(int32_t);
typedef int32_t (*pad_read_fn)(int32_t, OrbisPadData *, int32_t);
typedef int32_t (*pad_state_fn)(int32_t, OrbisPadData *);
typedef int32_t (*pad_vibration_fn)(int32_t, const OrbisPadVibeParam *);

enum { H_OPEN, H_OPEN_EXT, H_GET_HANDLE, H_CLOSE, H_READ, H_READ_STATE, H_VIBRATION, H_COUNT };
static Detour g_detour[H_COUNT];
static int8_t g_original[H_COUNT][16];
static size_t g_length[H_COUNT];
static int g_active[H_COUNT];
#define ORIGINAL(type, id) ((type)g_detour[id].StubPtr)

// libScePad may use one of these functions inside another one: only the outer call may change the buttons
#define OF_NESTED (-1)
static OrbisPthread g_inside[8];

static int of_enter(void) {
    OrbisPthread me = scePthreadSelf();
    for (int i = 0; i < 8; i++) if (__atomic_load_n(&g_inside[i], __ATOMIC_ACQUIRE) == me) return OF_NESTED;
    for (int i = 0; i < 8; i++) {
        OrbisPthread nobody = 0;
        if (__atomic_compare_exchange_n(&g_inside[i], &nobody, me, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return i;
    }
    return 8;
}

static void of_leave(int place) {
    if (place >= 0 && place < 8) __atomic_store_n(&g_inside[place], (OrbisPthread)0, __ATOMIC_RELEASE);
}

static int32_t hook_open(int32_t user, int32_t type, int32_t index, void *param) {
    int32_t h = ORIGINAL(pad_open_fn, H_OPEN)(user, type, index, param);
    of_remember(h, user, type);
    return h;
}

static int32_t hook_open_ext(int32_t user, int32_t type, int32_t index, void *param) {
    int32_t h = ORIGINAL(pad_open_fn, H_OPEN_EXT)(user, type, index, param);
    of_remember(h, user, type);
    return h;
}

static int32_t hook_get_handle(int32_t user, uint32_t type, uint32_t index) {
    int32_t h = ORIGINAL(pad_handle_fn, H_GET_HANDLE)(user, type, index);
    of_remember(h, user, (int32_t)type);
    return h;
}

static int32_t hook_close(int32_t handle) {
    of_forget(handle);
    return ORIGINAL(pad_close_fn, H_CLOSE)(handle);
}

static int32_t hook_read(int32_t handle, OrbisPadData *data, int32_t count) {
    int place = of_enter();
    int32_t n = ORIGINAL(pad_read_fn, H_READ)(handle, data, count);
    of_leave(place);
    const OfDs4Settings *s = n > 0 && data && place != OF_NESTED ? of_settings_of(handle) : NULL;
    for (int32_t i = 0; s && i < n && i < count; i++) of_ds4_apply(s, &data[i]);
    return n;
}

static int32_t hook_read_state(int32_t handle, OrbisPadData *data) {
    int place = of_enter();
    int32_t rc = ORIGINAL(pad_state_fn, H_READ_STATE)(handle, data);
    of_leave(place);
    const OfDs4Settings *s = rc == 0 && data && place != OF_NESTED ? of_settings_of(handle) : NULL;
    if (s) of_ds4_apply(s, data);
    return rc;
}

static int32_t hook_vibration(int32_t handle, const OrbisPadVibeParam *param) {
    const OfDs4Settings *s = param ? of_settings_of(handle) : NULL;
    if (!s || s->vibration >= 100) return ORIGINAL(pad_vibration_fn, H_VIBRATION)(handle, param);
    OrbisPadVibeParam less = *param;
    less.lgMotor = (uint8_t)(param->lgMotor * s->vibration / 100);
    less.smMotor = (uint8_t)(param->smMotor * s->vibration / 100);
    return ORIGINAL(pad_vibration_fn, H_VIBRATION)(handle, &less);
}

static const struct { const char *name; void *hook; } g_hooks[H_COUNT] = {
    { "scePadOpen", (void *)hook_open }, { "scePadOpenExt", (void *)hook_open_ext }, { "scePadGetHandle", (void *)hook_get_handle },
    { "scePadClose", (void *)hook_close }, { "scePadRead", (void *)hook_read }, { "scePadReadState", (void *)hook_read_state },
    { "scePadSetVibration", (void *)hook_vibration }
};

// Another plugin was here first, its hooks start with "jmp [next 8 bytes]": two changes of the same buttons would add up
static int of_already_hooked(const uint8_t *fn) {
    static const uint8_t jump[6] = { 0xFF, 0x25, 0, 0, 0, 0 };
    return memcmp(of_follow_jumps(fn), jump, sizeof(jump)) == 0;
}

// Returns 0 when the game has not loaded libScePad yet
static int of_install_all(void) {
    void *fn[H_COUNT];
    for (int i = 0; i < H_COUNT; i++) {
        if (!of_find_symbol(g_hooks[i].name, &fn[i])) fn[i] = NULL;
        if (!fn[i]) continue;
        fn[i] = (void *)(uintptr_t)of_follow_jumps((const uint8_t *)fn[i]);
        if (of_already_hooked((const uint8_t *)fn[i])) {
            of_log("load: %s belongs to another plugin, nothing changed\n", g_hooks[i].name);
            return 1;
        }
        for (int o = 0; o < i; o++) if (fn[o] == fn[i]) fn[i] = NULL; // two names of one function
    }
    if (!fn[H_READ] && !fn[H_READ_STATE]) return 0;
    for (int i = 0; i < H_COUNT; i++) {
        if (fn[i]) g_active[i] = of_install_hook(g_hooks[i].name, fn[i], g_hooks[i].hook, &g_detour[i], g_original[i], &g_length[i]);
    }
    of_log("load: open=%d ext=%d handle=%d close=%d read=%d state=%d vibration=%d\n", g_active[H_OPEN], g_active[H_OPEN_EXT],
           g_active[H_GET_HANDLE], g_active[H_CLOSE], g_active[H_READ], g_active[H_READ_STATE], g_active[H_VIBRATION]);
    return 1;
}

OF_ATTR_PUBLIC int32_t plugin_load(int32_t argc, const char *argv[]) {
    (void)argc; (void)argv;
    static int loaded = 0;
    if (loaded) return 0;
    loaded = 1;
    struct proc_info pi;
    memset(&pi, 0, sizeof(pi));
    if (!of_game_title() || sys_sdk_proc_info(&pi) != 0 || strcmp(pi.titleid, OF_APP_TITLE) == 0) return 0;
    of_load_settings();
    const of_state *s = &g_states[g_current];
    if (!s->config.enabled) return 0;
    of_log("load: %s, users with own settings: %d, controllers of OneFamily: %d\n", pi.titleid, s->config.count - 1, s->virtual_count);
    (void)g_pluginName;
    (void)g_pluginVersion;
    if (s->unknown) of_log("load: restart the PS4, the old OneFamily payload is still running\n");
    if (!of_install_all()) {
        of_log("load: libScePad is not there yet\n");
        g_hooks_missing = 1;
        of_ensure_worker();
    }
    return 0;
}

OF_ATTR_PUBLIC int32_t plugin_unload(int32_t argc, const char *argv[]) {
    (void)argc; (void)argv;
    if (__atomic_exchange_n(&g_running, 0, __ATOMIC_ACQ_REL)) scePthreadJoin(g_worker, NULL);
    for (int i = H_COUNT - 1; i >= 0; i--) of_remove_hook(&g_detour[i], g_active[i], g_original[i], g_length[i]);
    return 0;
}

OF_ATTR_HIDDEN int32_t module_start(int64_t argc, const void *args) {
    (void)argc; (void)args;
    return 0;
}

OF_ATTR_HIDDEN int32_t module_stop(int64_t argc, const void *args) {
    (void)argc; (void)args;
    return 0;
}
