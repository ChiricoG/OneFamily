/*
 * Virtual DualShock 4 Device Handler for OneFamily Daemon
 * Creates native Virtual DualShock 4 (Device Type 1) via libScePad
 * Compatible with XMB, PS4 games, homebrew, and system overlays
 * Supports Multi-User & Player Slot binding via libSceUserService & libSceMbus
 */

#include "vpad.h"
#include "app_link.h"
#include "bt_driver.h"
#include "usb_driver.h"
#include "config.h"
#include "log.h"
#include "daemon_syscalls.h"
#include "ds4.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t size;
    uint32_t type;
    uint32_t flags;
    uint32_t reserved;
} ScePadVirtualDeviceParam;

// libScePad APIs
typedef int (*scePadInit_t)(void);
typedef int (*scePadMbusInit_t)(void);
typedef int (*scePadSetProcessPrivilege_t)(int);
typedef int (*scePadSetConnection_t)(int handle, int connection);
typedef int (*scePadVirtualDeviceAddDevice_t)(const ScePadVirtualDeviceParam *param, int *out_handle);
typedef int (*scePadVirtualDeviceInsertData_t)(int handle, const void *data);
typedef int (*scePadVirtualDeviceDeleteDevice_t)(int handle);
typedef int (*scePadVirtualDeviceGetRemoteSetting_t)(int handle, void *out_setting);
typedef int32_t (*scePadGetHandle_t)(int32_t userId, uint32_t type, uint32_t index);
typedef int32_t (*scePadOpen_t)(int32_t userId, int32_t type, int32_t index, void *param);
typedef int32_t (*scePadClose_t)(int32_t handle);
typedef int32_t (*scePadReadState_t)(int32_t handle, void *pData);
typedef int32_t (*scePadGetControllerInformation_t)(int32_t handle, void *pInfo);
typedef int32_t (*scePadGetDeviceId_t)(int32_t handle, int64_t *outDeviceId);
typedef int32_t (*scePadDisconnectPort_t)(int32_t handle);
typedef int32_t (*scePadDisconnectDevice_t)(int32_t handle_or_devId);

// libSceMbus APIs
typedef int (*sceMbusInit_t)(void);
typedef int (*sceMbusBindDeviceWithUserId_t)(int deviceId, int32_t userId);
typedef int (*sceMbusDisconnectDevice_t)(int deviceId);
typedef int32_t (*sceMbusResolveByHandle_t)(int32_t handle, int64_t *outDeviceId);

// libSceHidControl APIs
typedef int32_t (*sceHidControlInit_t)(void);
typedef int32_t (*sceHidControlGetDeviceId_t)(int32_t handle, int64_t *outDeviceId);
typedef int32_t (*sceHidControlDisconnectPort_t)(int32_t handle);
typedef int32_t (*sceHidControlDisconnectDevice_t)(int32_t deviceId);
typedef int32_t (*sceHidControlDisconnectHandle_t)(int32_t handle);

// libSceUserService APIs
#define SCE_USER_SERVICE_MAX_LOGIN_USERS 4
#define SCE_USER_SERVICE_USER_ID_INVALID (-1)

typedef int32_t SceUserServiceUserId;

typedef struct {
    SceUserServiceUserId userId[SCE_USER_SERVICE_MAX_LOGIN_USERS];
} SceUserServiceLoginUserIdList;

typedef int (*sceUserServiceInitialize_t)(void *params);
typedef int (*sceUserServiceGetInitialUser_t)(SceUserServiceUserId *userId);
typedef int (*sceUserServiceGetLoginUserIdList_t)(SceUserServiceLoginUserIdList *userIdList);
typedef int (*sceUserServiceGetUserName_t)(SceUserServiceUserId userId, char *userName, size_t size);

static int g_hMbus = 0;
static int g_hPad = 0;
static int g_hUserService = 0;
static int g_hHidControl = 0;
static int g_vpad_handle = -1;
static bool g_vpad_active = false;
static vpad_rumble_cb_t g_rumble_cb = NULL;

typedef struct {
    int handle;
    bool active;
    VPadSource source;
    uint64_t last_send_time_us;
    OrbisPadData last_sent_data;
    bool has_sent_first;
    int last_ps_state;
    uint32_t last_logged_buttons;
    int logged_insert_packets;
    int logged_ps_transitions;
    uint8_t last_rumble_lg;
    uint8_t last_rumble_sm;
    uint8_t last_raw_rumble_lg;
    uint8_t last_raw_rumble_sm;
    uint64_t last_rumble_change_us;
    uint8_t last_color_r;
    uint8_t last_color_g;
    uint8_t last_color_b;
    uint64_t last_rumble_send_us;
    int stop_retries_remaining;
    bool beside_other_pad; // a user already had a connected controller, for example an original DualShock 4
    int assigned_slot;
    char assigned_username[64];
    uint8_t packet_counter;
    uint64_t device_key;
    SceUserServiceUserId bound_user_id;
    SceUserServiceUserId owner; // Auto mode: the user who chose this pad in the menu of the PS4, 0 = not known
    bool owner_old;             // users changed since then: look again
    bool needs_user_picker;
    uint64_t ps_pulse_until_us;
    bool ps_pulse_active;
    uint8_t synth_touch_id;
    // Rumble path diagnostics (Issue #155)
    bool remote_logged;
    int last_remote_ret;
    uint8_t last_remote[32];
    uint8_t logged_motor_changes;
    uint8_t logged_other_changes;
} VPadSlotState;

static VPadSlotState g_slots[VPAD_MAX_SLOTS];

static scePadInit_t                          p_scePadInit = NULL;
static scePadMbusInit_t                      p_scePadMbusInit = NULL;
static scePadSetProcessPrivilege_t           p_scePadSetProcessPrivilege = NULL;
static scePadSetConnection_t                 p_scePadSetConnection = NULL;
static scePadVirtualDeviceAddDevice_t        p_scePadVirtualDeviceAddDevice = NULL;
static scePadVirtualDeviceInsertData_t       p_scePadVirtualDeviceInsertData = NULL;
static scePadVirtualDeviceDeleteDevice_t     p_scePadVirtualDeviceDeleteDevice = NULL;
static scePadVirtualDeviceGetRemoteSetting_t p_scePadVirtualDeviceGetRemoteSetting = NULL;
static scePadGetHandle_t                     p_scePadGetHandle = NULL;
static scePadOpen_t                          p_scePadOpen = NULL;
static scePadClose_t                         p_scePadClose = NULL;
static scePadReadState_t                     p_scePadReadState = NULL;
static scePadGetControllerInformation_t      p_scePadGetControllerInformation = NULL;
static scePadGetDeviceId_t                   p_scePadGetDeviceId = NULL;
static scePadDisconnectPort_t                p_scePadDisconnectPort = NULL;
static scePadDisconnectDevice_t              p_scePadDisconnectDevice = NULL;

static sceMbusInit_t                         p_sceMbusInit = NULL;
static sceMbusBindDeviceWithUserId_t         p_sceMbusBindDeviceWithUserId = NULL;
static sceMbusDisconnectDevice_t             p_sceMbusDisconnectDevice = NULL;
static sceMbusResolveByHandle_t              p_sceMbusResolveByHandle = NULL;

static sceHidControlInit_t                   p_sceHidControlInit = NULL;
static sceHidControlGetDeviceId_t            p_sceHidControlGetDeviceId = NULL;
static sceHidControlDisconnectPort_t         p_sceHidControlDisconnectPort = NULL;
static sceHidControlDisconnectDevice_t       p_sceHidControlDisconnectDevice = NULL;
static sceHidControlDisconnectHandle_t       p_sceHidControlDisconnectHandle = NULL;

static sceUserServiceInitialize_t           p_sceUserServiceInitialize = NULL;
static sceUserServiceGetInitialUser_t       p_sceUserServiceGetInitialUser = NULL;
static sceUserServiceGetLoginUserIdList_t   p_sceUserServiceGetLoginUserIdList = NULL;
static sceUserServiceGetUserName_t          p_sceUserServiceGetUserName = NULL;

static int s_assigned_slot = 1;
static char s_assigned_username[64] = "Player 1";
static int s_last_login_count = -1;
static uint64_t s_last_add_device_us = 0;

struct ElevateArgs {
    uint64_t target_authid;
    uint64_t original_authid;
    uint8_t target_caps[16];
    uint8_t original_caps[16];
    uint8_t original_attr;
    int restore;
    int rc;
};

struct ElevateKexecArgs {
    void* fn;
    struct ElevateArgs* req;
};

static int kernel_elevate_ucred(void* thread, void* uap) {
    if (!thread || !uap) return 22;
    struct ElevateKexecArgs* ka = (struct ElevateKexecArgs*)uap;
    struct ElevateArgs* args = ka->req;
    if (!args) return 22;

    uint8_t* td = (uint8_t*)thread;
    uint8_t* proc = *(uint8_t**)(td + 8); // td->td_proc
    if (!proc || ((uint64_t)proc >> 48) != 0xFFFF) return 2;

    // In FreeBSD 9 / Orbis OS struct proc, p_ucred is at offset 0x40
    uint8_t* ucred = *(uint8_t**)(proc + 0x40);
    if (!ucred || ((uint64_t)ucred >> 48) != 0xFFFF) {
        ucred = *(uint8_t**)(td + 0x130); // td->td_ucred fallback
    }
    if (!ucred || ((uint64_t)ucred >> 48) != 0xFFFF) {
        ucred = *(uint8_t**)(td + 0x138);
    }
    if (!ucred || ((uint64_t)ucred >> 48) != 0xFFFF) {
        ucred = *(uint8_t**)(td + 0x140);
    }
    if (!ucred || ((uint64_t)ucred >> 48) != 0xFFFF) {
        ucred = *(uint8_t**)(proc + 0x140);
        if (!ucred || ((uint64_t)ucred >> 48) != 0xFFFF) return 3;
    }

    uint64_t* authid_ptr = (uint64_t*)(ucred + 0x58);
    uint64_t* caps_ptr   = (uint64_t*)(ucred + 0x60);
    uint8_t*  attr_ptr   = (uint8_t*)(ucred + 0x83);

    if (args->restore) {
        if (args->original_authid != 0) {
            *authid_ptr = args->original_authid;
            memcpy(caps_ptr, args->original_caps, 16);
            *attr_ptr = args->original_attr;
        }
    } else {
        args->original_authid = *authid_ptr;
        memcpy(args->original_caps, caps_ptr, 16);
        args->original_attr = *attr_ptr;
        if (args->target_authid != 0) {
            *authid_ptr = args->target_authid;
        }
        caps_ptr[0] = 0xFFFFFFFFFFFFFFFFULL;
        caps_ptr[1] = 0xFFFFFFFFFFFFFFFFULL;
        *attr_ptr |= 0x80;
    }
    args->rc = 0;
    return 0;
}

static int vpad_elevate_creds(int restore) {
    static uint64_t s_orig_authid = 0;
    static uint8_t s_orig_caps[16];
    static uint8_t s_orig_attr = 0;
    static bool s_is_elevated = false;

    if (restore) {
        if (!s_is_elevated) return 0;
        struct ElevateArgs args;
        memset(&args, 0, sizeof(args));
        args.restore = 1;
        args.original_authid = s_orig_authid;
        memcpy(args.original_caps, s_orig_caps, 16);
        args.original_attr = s_orig_attr;
        long ret = daemon_syscall(11 /* SYS_KEXEC */, (long)kernel_elevate_ucred, (long)&args, 0);
        if (ret == 0 && args.rc == 0) {
            s_is_elevated = false;
            daemon_log(LOG_LEVEL_INFO, "vpad: Original credentials restored (authid=0x%llX)", (unsigned long long)s_orig_authid);
            return 0;
        }
        return -1;
    }

    if (s_is_elevated) return 0;

    struct ElevateArgs args;
    memset(&args, 0, sizeof(args));
    args.target_authid = 0x3800000000010003ULL; // SceShellCore system service authority
    args.restore = 0;
    long ret = daemon_syscall(11 /* SYS_KEXEC */, (long)kernel_elevate_ucred, (long)&args, 0);
    if (ret == 0 && args.rc == 0) {
        s_orig_authid = args.original_authid;
        memcpy(s_orig_caps, args.original_caps, 16);
        s_orig_attr = args.original_attr;
        s_is_elevated = true;
        daemon_log(LOG_LEVEL_INFO, "vpad: Credentials elevated to system service (orig_authid=0x%llX -> 0x%llX)",
                   (unsigned long long)s_orig_authid, (unsigned long long)args.target_authid);
        return 0;
    }
    daemon_log(LOG_LEVEL_WARN, "vpad: Credential elevation returned ret=%ld rc=%d", ret, args.rc);
    return -1;
}

static inline int abs_diff(int a, int b) {
    int d = a - b;
    return d < 0 ? -d : d;
}

// Set when the host process lacks the IPC libraries (nexHEN). Raw syscall 594 maps a module without
// running its module_start, so every library is then loaded through sceKernelLoadStartModule instead.
static bool s_use_load_start = false;

static int load_prx(const char *name, int *out_h) {
    char path[256];
    int h = 0;

    // 1. Try full system library path
    snprintf(path, sizeof(path), "/system/common/lib/%s", name);
    if (s_use_load_start && daemon_kernel_load_start_module(path, &h) == 0) {
        *out_h = h;
        return 0;
    }
    if (daemon_sys_load_prx(path, &h) >= 0 && h != 0) {
        *out_h = h;
        return 0;
    }

    // 2. Try raw library name
    if (daemon_sys_load_prx(name, &h) >= 0 && h != 0) {
        *out_h = h;
        return 0;
    }

    return -1;
}

// libSceMbus, libScePad and libSceUserService talk to system services through libSceIpmi and read
// libSceRegMgr. GoldHEN's ScePartyDaemon host already has both mapped, but under nexHEN they are missing
// and sceMbusInit() never returns (Issues #140, #153 - root cause and original fix by @ItsJokerZz).
static void ensure_ipc_dependencies(void) {
    static const char *const names[] = { "libSceIpmi", "libSceRegMgr" };
    static bool s_checked = false;
    if (s_checked) return;
    s_checked = true;

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        int present = daemon_kernel_is_module_loaded(names[i]);
        daemon_log(LOG_LEVEL_INFO, "Dependency %s: %s", names[i],
                   present > 0 ? "already loaded" : (present == 0 ? "missing, loading" : "unknown, loading"));
        if (present > 0) continue;

        s_use_load_start = true;
        char file[64];
        int h = 0;
        snprintf(file, sizeof(file), "%s.sprx", names[i]);
        if (load_prx(file, &h) != 0) {
            daemon_log(LOG_LEVEL_WARN, "Failed to load %s", file);
        }
    }
}

static uint64_t s_user_service_us = 0; // when OneFamily started the user service itself

static void init_user_service(void) {
    if (g_hUserService == 0) {
        ensure_ipc_dependencies();
        if (load_prx("libSceUserService.sprx", &g_hUserService) == 0 && g_hUserService != 0) {
            daemon_log(LOG_LEVEL_INFO, "libSceUserService.sprx loaded successfully (handle=0x%X)", g_hUserService);
            daemon_sys_dlsym(g_hUserService, "sceUserServiceInitialize", (void**)&p_sceUserServiceInitialize);
            daemon_sys_dlsym(g_hUserService, "sceUserServiceGetInitialUser", (void**)&p_sceUserServiceGetInitialUser);
            daemon_sys_dlsym(g_hUserService, "sceUserServiceGetLoginUserIdList", (void**)&p_sceUserServiceGetLoginUserIdList);
            daemon_sys_dlsym(g_hUserService, "sceUserServiceGetUserName", (void**)&p_sceUserServiceGetUserName);
            if (p_sceUserServiceInitialize) {
                int r = p_sceUserServiceInitialize(NULL);
                if (r == 0) s_user_service_us = daemon_sys_time_us();
                daemon_log(LOG_LEVEL_INFO, "sceUserServiceInitialize() = 0x%08X", r);
            }
        } else {
            daemon_log(LOG_LEVEL_WARN, "Failed to load libSceUserService.sprx");
        }
    }
}

static void init_hid_control(void) {
    if (g_hHidControl == 0) {
        if (load_prx("libSceHidControl.sprx", &g_hHidControl) == 0 && g_hHidControl != 0) {
            daemon_log(LOG_LEVEL_INFO, "libSceHidControl.sprx loaded successfully (handle=0x%X)", g_hHidControl);
            daemon_sys_dlsym(g_hHidControl, "sceHidControlInit", (void**)&p_sceHidControlInit);
            daemon_sys_dlsym(g_hHidControl, "sceHidControlGetDeviceId", (void**)&p_sceHidControlGetDeviceId);
            daemon_sys_dlsym(g_hHidControl, "sceHidControlDisconnectPort", (void**)&p_sceHidControlDisconnectPort);
            daemon_sys_dlsym(g_hHidControl, "sceHidControlDisconnectDevice", (void**)&p_sceHidControlDisconnectDevice);
            daemon_sys_dlsym(g_hHidControl, "sceHidControlDisconnectHandle", (void**)&p_sceHidControlDisconnectHandle);
            if (p_sceHidControlInit) {
                int r = p_sceHidControlInit();
                daemon_log(LOG_LEVEL_INFO, "sceHidControlInit() = 0x%08X", r);
            }
        }
    }
}

static inline bool is_valid_dev_id(int64_t id) {
    return (id > 0 && (uint32_t)id != 0xFFFFFFFFU);
}

static void mark_stop(void);
// Finds out whose virtual pad it is, see "Users who log out"
static struct {
    bool     active;
    int      step, tries;
    uint64_t step_us, next_us;
    unsigned verify;          // virtual pads of somebody who logged out: turned off if no other user has them
    int32_t  pad[SCE_USER_SERVICE_MAX_LOGIN_USERS];
    bool     opened[SCE_USER_SERVICE_MAX_LOGIN_USERS];
    unsigned match[SCE_USER_SERVICE_MAX_LOGIN_USERS]; // virtual pads that still follow the pattern
} s_mark;

static struct {
    SceUserServiceUserId known[SCE_USER_SERVICE_MAX_LOGIN_USERS];
    bool     valid, leaving;  // leaving: somebody was not in the last list, the next one must confirm it
    uint64_t last_us;
} s_users;

static bool real_user(SceUserServiceUserId user) {
    return user != SCE_USER_SERVICE_USER_ID_INVALID && user != 0;
}

static bool user_in(const SceUserServiceUserId *list, SceUserServiceUserId user) {
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        if (real_user(user) && list[i] == user) return true;
    }
    return false;
}

static bool another_vpad_active(int slot) {
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (i != slot && g_slots[i].active) return true;
    }
    return false;
}

// How many of the logged in users have a connected controller, of any kind. A pad that this process has not opened
// yet is opened for a moment; its first states can still say "not connected".
static int count_user_pads(void) {
    init_user_service();
    if (!p_sceUserServiceGetLoginUserIdList || !p_scePadReadState) return 0;
    SceUserServiceLoginUserIdList list;
    int users = 0, rc = 0, open_rc = 0;
    // On a console where OneFamily started the service itself, this function ended at once without finding the user who
    // was there (Issue #157). On another one, where the service was already running, it worked. Give it some time
    for (int attempt = 0; attempt < 6; attempt++) {
        if (attempt) daemon_sys_usleep(20000);
        memset(&list, 0, sizeof(list));
        rc = p_sceUserServiceGetLoginUserIdList(&list);
        for (int i = 0; rc == 0 && i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) users += real_user(list.userId[i]);
        if (users || !s_user_service_us || daemon_sys_time_us() - s_user_service_us > 1000000ULL) break;
    }

    int connected = 0;
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        SceUserServiceUserId user = list.userId[i];
        if (!users || !real_user(user)) continue;
        bool opened = false;
        int32_t pad = p_scePadGetHandle ? p_scePadGetHandle(user, 0, 0) : -1;
        if (pad < 0 && p_scePadOpen && p_scePadClose) {
            pad = p_scePadOpen(user, 0, 0, NULL);
            opened = pad >= 0;
        }
        if (pad < 0) open_rc = pad;
        if (pad < 0) continue;
        for (int attempt = 0; attempt < 3; attempt++) {
            union { OrbisPadData data; uint8_t room[256]; } state;
            memset(&state, 0, sizeof(state));
            if (p_scePadReadState(pad, &state) == 0 && state.data.connected) {
                connected++;
                break;
            }
            if (opened) daemon_sys_usleep(10000);
        }
        if (opened) p_scePadClose(pad);
    }
    static int s_last[4] = { -1 };
    static int s_logged = 0;
    const int seen[4] = { users, connected, rc, open_rc };
    if (memcmp(s_last, seen, sizeof(seen)) != 0 && s_logged++ < 30) {
        memcpy(s_last, seen, sizeof(seen));
        daemon_log(LOG_LEVEL_INFO, "Users: %d logged in (0x%08X), %d with a connected controller (0x%08X)", users, rc, connected, open_rc);
    }
    return connected;
}

// scePadSetConnection acts on more than the given handle when there are other controllers: on FW 14.00
// (h, 0) silences the remaining pad and (h, 1) routes the new pad to the first user (Issue #152, found
// by @pedrond654), and on FW 11.00 an original DualShock 4 stops responding when a DualSense joins (Issue
// #157). It stays in use for a lone pad, whose user picker depends on it (Issues #74, #76). In MERGE mode the
// virtual pad replaces the one of the first user, so another controller does not matter there.
static void set_connection_if_alone(int slot, int handle, int connected) {
    if (!p_scePadSetConnection) return;
    const char *other = another_vpad_active(slot) ? "another virtual pad is active" : NULL;
    if (!other && g_daemon_config.mode != CONFIG_MODE_MERGE) {
        // Once the virtual pad has a user it can be one of those counted
        if (g_slots[slot].beside_other_pad || count_user_pads() > 1) other = "another controller is connected";
    }
    if (other) {
        daemon_log(LOG_LEVEL_INFO, "scePadSetConnection(0x%X, %d) skipped: %s", handle, connected, other);
        return;
    }
    int r = p_scePadSetConnection(handle, connected);
    daemon_log(LOG_LEVEL_INFO, "scePadSetConnection(0x%X, %d) = 0x%08X", handle, connected, r);
}

static bool is_our_virtual_handle(int32_t h) {
    if (h < 0) return false;
    if (h == g_vpad_handle) return true;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active && g_slots[i].handle == h) {
            return true;
        }
    }
    return false;
}

static void vpad_poweroff_physical_ds4(void) {
    // Power off is active in MERGE mode unconditionally, and in AUTO mode only when
    // exactly 1 user is logged in (i.e. the USB controller will take Player 1 slot).
    // In AUTO mode with 2+ users the USB controller goes to Player 2: leave DS4 on Player 1 alone.
    if (g_daemon_config.mode == CONFIG_MODE_SECONDARY) {
        daemon_log(LOG_LEVEL_INFO, "Skipping physical DS4 power-off (CONFIG_MODE_SECONDARY)");
        return;
    }

    init_user_service();
    init_hid_control();

    if (g_daemon_config.mode == CONFIG_MODE_AUTO) {
        // Count currently logged-in users to decide
        SceUserServiceLoginUserIdList chk;
        memset(&chk, 0, sizeof(chk));
        for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) chk.userId[i] = SCE_USER_SERVICE_USER_ID_INVALID;
        if (p_sceUserServiceGetLoginUserIdList) p_sceUserServiceGetLoginUserIdList(&chk);
        int chk_logged = 0;
        for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
            if (chk.userId[i] != SCE_USER_SERVICE_USER_ID_INVALID && chk.userId[i] != 0 && (uint32_t)chk.userId[i] != 0xFFFFFFFFU)
                chk_logged++;
        }
        if (chk_logged >= 2) {
            daemon_log(LOG_LEVEL_INFO, "Skipping physical DS4 power-off (AUTO mode, %d users logged in — USB controller goes to Player 2)", chk_logged);
            return;
        }
        daemon_log(LOG_LEVEL_INFO, "Physical DS4 power-off: AUTO mode with %d user logged in, treating as Player 1 (MERGE-equivalent)", chk_logged);
    }

    SceUserServiceLoginUserIdList list;
    memset(&list, 0, sizeof(list));
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        list.userId[i] = SCE_USER_SERVICE_USER_ID_INVALID;
    }

    if (p_sceUserServiceGetLoginUserIdList) {
        p_sceUserServiceGetLoginUserIdList(&list);
    }
    if (list.userId[0] == SCE_USER_SERVICE_USER_ID_INVALID && p_sceUserServiceGetInitialUser) {
        p_sceUserServiceGetInitialUser(&list.userId[0]);
    }

    bool any_disconnected = false;
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        SceUserServiceUserId uid = list.userId[i];
        if (uid == SCE_USER_SERVICE_USER_ID_INVALID || uid == 0 || (uint32_t)uid == 0xFFFFFFFFU) {
            continue;
        }

        int32_t pad_handle = -1;
        bool opened_temp = false;
        if (p_scePadGetHandle) {
            pad_handle = p_scePadGetHandle(uid, 0, 0);
        }
        if (pad_handle < 0 && p_scePadOpen) {
            pad_handle = p_scePadOpen(uid, 0, 0, NULL);
            if (pad_handle >= 0) {
                opened_temp = true;
            }
        }

        if (pad_handle >= 0 && !is_our_virtual_handle(pad_handle)) {
            uint8_t dummy_state[256];
            if (p_scePadReadState) {
                memset(dummy_state, 0, sizeof(dummy_state));
                p_scePadReadState(pad_handle, dummy_state);
            }
            if (p_scePadGetControllerInformation) {
                memset(dummy_state, 0, sizeof(dummy_state));
                p_scePadGetControllerInformation(pad_handle, dummy_state);
            }

            int64_t dev_id[4] = {0, 0, 0, 0};
            if (p_scePadGetDeviceId) {
                int r_id = p_scePadGetDeviceId(pad_handle, dev_id);
                if (!is_valid_dev_id(dev_id[0]) && p_scePadReadState) {
                    daemon_sys_usleep(10000);
                    memset(dummy_state, 0, sizeof(dummy_state));
                    p_scePadReadState(pad_handle, dummy_state);
                    r_id = p_scePadGetDeviceId(pad_handle, dev_id);
                }
                daemon_log(LOG_LEVEL_INFO, "Physical DS4 [user=0x%X, handle=0x%X]: scePadGetDeviceId() = 0x%08X, dev_id=0x%llX",
                           uid, pad_handle, r_id, (unsigned long long)dev_id[0]);
            }
            if (!is_valid_dev_id(dev_id[0]) && p_sceHidControlGetDeviceId) {
                dev_id[0] = 0;
                int r_hid = p_sceHidControlGetDeviceId(pad_handle, dev_id);
                daemon_log(LOG_LEVEL_INFO, "Physical DS4 [user=0x%X, handle=0x%X]: sceHidControlGetDeviceId() = 0x%08X, dev_id=0x%llX",
                           uid, pad_handle, r_hid, (unsigned long long)dev_id[0]);
            }
            if (!is_valid_dev_id(dev_id[0]) && p_sceMbusResolveByHandle) {
                dev_id[0] = 0;
                int r_mbus = p_sceMbusResolveByHandle(pad_handle, dev_id);
                daemon_log(LOG_LEVEL_INFO, "Physical DS4 [user=0x%X, handle=0x%X]: sceMbusResolveByHandle() = 0x%08X, dev_id=0x%llX",
                           uid, pad_handle, r_mbus, (unsigned long long)dev_id[0]);
            }

            // Always attempt direct handle-based disconnect APIs first
            if (p_scePadDisconnectPort) {
                int r = p_scePadDisconnectPort(pad_handle);
                daemon_log(LOG_LEVEL_INFO, "scePadDisconnectPort(handle=0x%X) = 0x%08X", pad_handle, r);
                if (r == 0) any_disconnected = true;
            }
            if (p_sceHidControlDisconnectPort) {
                int r = p_sceHidControlDisconnectPort(pad_handle);
                daemon_log(LOG_LEVEL_INFO, "sceHidControlDisconnectPort(handle=0x%X) = 0x%08X", pad_handle, r);
                if (r == 0) any_disconnected = true;
            }
            if (p_sceHidControlDisconnectHandle) {
                int r = p_sceHidControlDisconnectHandle(pad_handle);
                daemon_log(LOG_LEVEL_INFO, "sceHidControlDisconnectHandle(handle=0x%X) = 0x%08X", pad_handle, r);
                if (r == 0) any_disconnected = true;
            }
            if (p_scePadDisconnectDevice) {
                int r = p_scePadDisconnectDevice(pad_handle);
                daemon_log(LOG_LEVEL_INFO, "scePadDisconnectDevice(handle=0x%X) = 0x%08X", pad_handle, r);
                if (r == 0) any_disconnected = true;
            }

            if (is_valid_dev_id(dev_id[0])) {
                daemon_log(LOG_LEVEL_INFO, "Powering off physical DS4 for user 0x%X (handle=0x%X, dev_id=0x%X)...",
                           uid, pad_handle, (int32_t)dev_id[0]);
                if (p_sceMbusDisconnectDevice) {
                    int r = p_sceMbusDisconnectDevice((int32_t)dev_id[0]);
                    daemon_log(LOG_LEVEL_INFO, "sceMbusDisconnectDevice(0x%X) = 0x%08X", (int32_t)dev_id[0], r);
                }
                if (p_sceHidControlDisconnectDevice) {
                    int r = p_sceHidControlDisconnectDevice((int32_t)dev_id[0]);
                    daemon_log(LOG_LEVEL_INFO, "sceHidControlDisconnectDevice(0x%X) = 0x%08X", (int32_t)dev_id[0], r);
                }
                if (p_scePadDisconnectDevice && (int32_t)dev_id[0] != pad_handle) {
                    int r = p_scePadDisconnectDevice((int32_t)dev_id[0]);
                    daemon_log(LOG_LEVEL_INFO, "scePadDisconnectDevice(dev_id=0x%X) = 0x%08X", (int32_t)dev_id[0], r);
                }
                any_disconnected = true;
            }

            if (opened_temp && p_scePadClose) {
                p_scePadClose(pad_handle);
            }
        }
    }

    if (any_disconnected) {
        // Wait 100ms for Bluetooth/Mbus stack to complete physical DS4 power-off
        daemon_sys_usleep(100000);
    }
}

static int vpad_bind_user_slot(int slot_idx, ConfigMode mode, int *out_slot, char *out_username, size_t username_len) {
    if (slot_idx < 0 || slot_idx >= VPAD_MAX_SLOTS || !g_slots[slot_idx].active || g_slots[slot_idx].handle < 0) {
        return -1;
    }

    init_user_service();

    SceUserServiceLoginUserIdList list;
    memset(&list, 0, sizeof(list));
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        list.userId[i] = SCE_USER_SERVICE_USER_ID_INVALID;
    }

    if (p_sceUserServiceGetLoginUserIdList) {
        int r = p_sceUserServiceGetLoginUserIdList(&list);
        daemon_log(LOG_LEVEL_INFO, "sceUserServiceGetLoginUserIdList() = 0x%08X (u0=0x%X, u1=0x%X, u2=0x%X, u3=0x%X)",
                   r, list.userId[0], list.userId[1], list.userId[2], list.userId[3]);
    }

    SceUserServiceUserId valid_users[SCE_USER_SERVICE_MAX_LOGIN_USERS];
    int num_logged_in = 0;
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        if (list.userId[i] != SCE_USER_SERVICE_USER_ID_INVALID &&
            list.userId[i] != 0 &&
            (uint32_t)list.userId[i] != 0xFFFFFFFFU) {
            valid_users[num_logged_in++] = list.userId[i];
        }
    }
    s_last_login_count = num_logged_in;

    // In AUTO mode, never force sceMbusBindDeviceWithUserId:
    // always let the user choose the profile via the native Orbis OS "Who is using this controller?" screen.
    if (mode == CONFIG_MODE_AUTO) {
        int player_slot = slot_idx + 1;
        g_slots[slot_idx].assigned_slot = player_slot;
        if (g_slots[slot_idx].assigned_username[0] == '\0') {
            snprintf(g_slots[slot_idx].assigned_username, sizeof(g_slots[slot_idx].assigned_username), "User %d", player_slot);
        }
        if (slot_idx == 0) {
            s_assigned_slot = player_slot;
            strncpy(s_assigned_username, g_slots[slot_idx].assigned_username, sizeof(s_assigned_username) - 1);
            s_assigned_username[sizeof(s_assigned_username) - 1] = '\0';
        }
        if (out_slot) *out_slot = player_slot;
        if (out_username && username_len > 0) {
            strncpy(out_username, g_slots[slot_idx].assigned_username, username_len - 1);
            out_username[username_len - 1] = '\0';
        }
        return 0;
    }

    SceUserServiceUserId target_user = SCE_USER_SERVICE_USER_ID_INVALID;
    int player_slot = slot_idx + 1;
    bool open_picker = false;

    if (mode == CONFIG_MODE_SECONDARY) {
        // Explicitly forced to Player 2 (coexistence with physical DS4 on Player 1)
        int user_idx = slot_idx + 1;
        if (num_logged_in > user_idx) {
            target_user = valid_users[user_idx];
            player_slot = user_idx + 1;
        } else if (num_logged_in >= 2) {
            target_user = valid_users[1];
            player_slot = 2;
        } else {
            // Only 1 user logged in: leave unbound and trigger user picker so P2 can log in
            target_user = SCE_USER_SERVICE_USER_ID_INVALID;
            player_slot = 2;
            open_picker = true;
        }
    } else if (mode == CONFIG_MODE_MERGE) {
        // Explicitly forced to Player 1
        if (num_logged_in >= 1) {
            target_user = valid_users[0];
            player_slot = 1;
        }
    }

    if (!open_picker && target_user == SCE_USER_SERVICE_USER_ID_INVALID && p_sceUserServiceGetInitialUser) {
        p_sceUserServiceGetInitialUser(&target_user);
        player_slot = 1;
    }

    g_slots[slot_idx].assigned_slot = player_slot;
    g_slots[slot_idx].bound_user_id = target_user;
    g_slots[slot_idx].needs_user_picker = open_picker;
    g_slots[slot_idx].assigned_username[0] = '\0';

    if (target_user != SCE_USER_SERVICE_USER_ID_INVALID && p_sceUserServiceGetUserName) {
        p_sceUserServiceGetUserName(target_user, g_slots[slot_idx].assigned_username, sizeof(g_slots[slot_idx].assigned_username));
    }
    if (g_slots[slot_idx].assigned_username[0] == '\0') {
        snprintf(g_slots[slot_idx].assigned_username, sizeof(g_slots[slot_idx].assigned_username), "User %d", player_slot);
    }

    if (slot_idx == 0) {
        s_assigned_slot = player_slot;
        strncpy(s_assigned_username, g_slots[slot_idx].assigned_username, sizeof(s_assigned_username) - 1);
        s_assigned_username[sizeof(s_assigned_username) - 1] = '\0';
    }

    if (target_user != SCE_USER_SERVICE_USER_ID_INVALID && p_sceMbusBindDeviceWithUserId) {
        int r = p_sceMbusBindDeviceWithUserId(g_slots[slot_idx].handle, target_user);
        daemon_log(LOG_LEVEL_INFO, "sceMbusBindDeviceWithUserId(slot=%d, handle=0x%X, user=0x%08X, player=%d, name='%s') = 0x%08X",
                   slot_idx, g_slots[slot_idx].handle, target_user, player_slot, g_slots[slot_idx].assigned_username, r);
        if (r < 0) {
            daemon_log(LOG_LEVEL_WARN, "sceMbusBindDeviceWithUserId failed (0x%08X) — falling back to PS button pulse", r);
            vpad_pulse_ps_button_slot(slot_idx);
        }
    } else {
        daemon_log(LOG_LEVEL_INFO, "Virtual DS4 slot %d awaiting user selection (mode=%d, player=%d)",
                   slot_idx, mode, player_slot);
        if (mode != CONFIG_MODE_AUTO) {
            vpad_pulse_ps_button_slot(slot_idx);
        }
    }

    if (out_slot) *out_slot = player_slot;
    if (out_username && username_len > 0) {
        strncpy(out_username, g_slots[slot_idx].assigned_username, username_len - 1);
        out_username[username_len - 1] = '\0';
    }

    return 0;
}

int vpad_bind_user(ConfigMode mode, int *out_slot, char *out_username, size_t username_len) {
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active) {
            return vpad_bind_user_slot(i, mode, out_slot, out_username, username_len);
        }
    }
    return -1;
}

void vpad_pulse_ps_button_slot(int slot) {
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !g_slots[slot].active || g_slots[slot].handle < 0 || !p_scePadVirtualDeviceInsertData) {
        return;
    }
    daemon_log(LOG_LEVEL_INFO, "vpad_pulse_ps_button_slot(%d): Scheduling non-blocking PS button pulse (120ms)...", slot);

    uint64_t now = daemon_sys_time_us();
    g_slots[slot].ps_pulse_until_us = now + 120000ULL;
    g_slots[slot].ps_pulse_active = true;

    if (++g_slots[slot].packet_counter == 0) {
        g_slots[slot].packet_counter = 1;
    }

    OrbisPadData pulse;
    memset(&pulse, 0, sizeof(pulse));
    pulse.leftStick.x = 128;
    pulse.leftStick.y = 128;
    pulse.rightStick.x = 128;
    pulse.rightStick.y = 128;
    pulse.connected = 1;
    pulse.count = 1;
    pulse.buttons = DS4_BUTTON_PS;
    pulse.timestamp = now;
    pulse.quat.w = 1.0f;
    pulse.vel.z = 1.0f;

    // Send initial PS button press frame without blocking the polling thread
    p_scePadVirtualDeviceInsertData(g_slots[slot].handle, &pulse);
    g_slots[slot].last_send_time_us = now;
    g_slots[slot].last_sent_data = pulse;
    g_slots[slot].has_sent_first = true;
}

void vpad_pulse_ps_button(void) {
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active) {
            vpad_pulse_ps_button_slot(i);
            return;
        }
    }
}

int vpad_get_assigned_slot(void) {
    return s_assigned_slot;
}

const char* vpad_get_assigned_user(void) {
    return s_assigned_username;
}

void vpad_check_user_rebind(ConfigMode mode) {
    // In AUTO mode the PS4 asks who uses the controller; never press PS by itself there (Issue #101)
    if (mode == CONFIG_MODE_AUTO) return;
    if (!g_vpad_active || g_vpad_handle < 0 || !p_sceUserServiceGetLoginUserIdList) {
        return;
    }

    SceUserServiceLoginUserIdList list;
    memset(&list, 0, sizeof(list));
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        list.userId[i] = SCE_USER_SERVICE_USER_ID_INVALID;
    }
    if (p_sceUserServiceGetLoginUserIdList(&list) == 0) {
        // First vpad_poll_logout() releases the pads of a user who logged out
        for (int i = 0; s_users.valid && i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
            if (real_user(s_users.known[i]) && !user_in(list.userId, s_users.known[i])) return;
        }
        int num_logged_in = 0;
        for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
            if (list.userId[i] != SCE_USER_SERVICE_USER_ID_INVALID && list.userId[i] != 0 && (uint32_t)list.userId[i] != 0xFFFFFFFFU) {
                num_logged_in++;
            }
        }
        if (s_last_login_count == -1) {
            s_last_login_count = num_logged_in;
        } else if (num_logged_in != s_last_login_count) {
            int prev_count = s_last_login_count;
            daemon_log(LOG_LEVEL_INFO, "Logged in user count changed (%d -> %d), updating virtual pad state...",
                       prev_count, num_logged_in);
            s_last_login_count = num_logged_in;
            for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
                if (g_slots[i].active && g_slots[i].handle >= 0) {
                    set_connection_if_alone(i, g_slots[i].handle, 1);
                    vpad_bind_user_slot(i, mode, NULL, NULL, 0);
                }
            }
        }
    }
}

int vpad_ensure_subsystem(void) {
    ensure_ipc_dependencies();

    // 1. Mandatory: libSceMbus must be loaded prior to libScePad
    if (g_hMbus == 0) {
        if (load_prx("libSceMbus.sprx", &g_hMbus) < 0) {
            daemon_log(LOG_LEVEL_WARN, "Failed to load libSceMbus.sprx");
        } else {
            daemon_log(LOG_LEVEL_INFO, "libSceMbus.sprx loaded successfully (handle=0x%X)", g_hMbus);
            daemon_sys_dlsym(g_hMbus, "sceMbusInit", (void**)&p_sceMbusInit);
            daemon_sys_dlsym(g_hMbus, "sceMbusBindDeviceWithUserId", (void**)&p_sceMbusBindDeviceWithUserId);
            daemon_sys_dlsym(g_hMbus, "sceMbusDisconnectDevice", (void**)&p_sceMbusDisconnectDevice);
            daemon_sys_dlsym(g_hMbus, "sceMbusResolveByHandle", (void**)&p_sceMbusResolveByHandle);
            if (p_sceMbusInit) {
                int r = p_sceMbusInit();
                daemon_log(LOG_LEVEL_INFO, "sceMbusInit() = 0x%08X", r);
            }
        }
    }

    // 2. Load libScePad and initialize Pad/Mbus once
    if (g_hPad == 0) {
        if (load_prx("libScePad.sprx", &g_hPad) < 0) {
            daemon_log(LOG_LEVEL_ERROR, "Failed to load libScePad.sprx");
            return -1;
        }
        daemon_log(LOG_LEVEL_INFO, "libScePad.sprx loaded successfully (handle=0x%X)", g_hPad);

        // 3. Resolve Pad Symbols
        daemon_sys_dlsym(g_hPad, "scePadInit", (void**)&p_scePadInit);
        daemon_sys_dlsym(g_hPad, "scePadMbusInit", (void**)&p_scePadMbusInit);
        daemon_sys_dlsym(g_hPad, "scePadSetProcessPrivilege", (void**)&p_scePadSetProcessPrivilege);
        daemon_sys_dlsym(g_hPad, "scePadSetConnection", (void**)&p_scePadSetConnection);
        daemon_sys_dlsym(g_hPad, "scePadVirtualDeviceAddDevice", (void**)&p_scePadVirtualDeviceAddDevice);
        daemon_sys_dlsym(g_hPad, "scePadVirtualDeviceInsertData", (void**)&p_scePadVirtualDeviceInsertData);
        daemon_sys_dlsym(g_hPad, "scePadVirtualDeviceDeleteDevice", (void**)&p_scePadVirtualDeviceDeleteDevice);
        daemon_sys_dlsym(g_hPad, "scePadVirtualDeviceGetRemoteSetting", (void**)&p_scePadVirtualDeviceGetRemoteSetting);
        daemon_sys_dlsym(g_hPad, "scePadGetHandle", (void**)&p_scePadGetHandle);
        daemon_sys_dlsym(g_hPad, "scePadOpen", (void**)&p_scePadOpen);
        daemon_sys_dlsym(g_hPad, "scePadClose", (void**)&p_scePadClose);
        daemon_sys_dlsym(g_hPad, "scePadReadState", (void**)&p_scePadReadState);
        daemon_sys_dlsym(g_hPad, "scePadGetControllerInformation", (void**)&p_scePadGetControllerInformation);
        daemon_sys_dlsym(g_hPad, "scePadGetDeviceId", (void**)&p_scePadGetDeviceId);
        daemon_sys_dlsym(g_hPad, "scePadDisconnectPort", (void**)&p_scePadDisconnectPort);
        daemon_sys_dlsym(g_hPad, "scePadDisconnectDevice", (void**)&p_scePadDisconnectDevice);

        // Fallback: check if sceMbusBindDeviceWithUserId is exported from libScePad
        if (!p_sceMbusBindDeviceWithUserId) {
            daemon_sys_dlsym(g_hPad, "sceMbusBindDeviceWithUserId", (void**)&p_sceMbusBindDeviceWithUserId);
        }

        if (p_scePadInit) {
            int r = p_scePadInit();
            daemon_log(LOG_LEVEL_INFO, "scePadInit() = 0x%08X", r);
            if (r != 0 && (uint32_t)r != 0x80920004U) {
                // Fallback: temporarily elevate only if native credentials were rejected
                daemon_log(LOG_LEVEL_WARN, "scePadInit failed (0x%08X), retrying with temporary credential elevation...", r);
                if (vpad_elevate_creds(0) == 0) {
                    r = p_scePadInit();
                    daemon_log(LOG_LEVEL_INFO, "scePadInit() with elevated creds = 0x%08X", r);
                    vpad_elevate_creds(1);
                }
            }
        }
        if (p_scePadMbusInit) {
            int r = p_scePadMbusInit();
            daemon_log(LOG_LEVEL_INFO, "scePadMbusInit() = 0x%08X", r);
        }
        if (p_scePadSetProcessPrivilege) {
            int r = p_scePadSetProcessPrivilege(1);
            daemon_log(LOG_LEVEL_INFO, "scePadSetProcessPrivilege(1) = 0x%08X", r);
        }
    }

    init_user_service(); // well before the first controller, see count_user_pads()

    if (!p_scePadVirtualDeviceAddDevice || !p_scePadVirtualDeviceInsertData) {
        daemon_log(LOG_LEVEL_ERROR, "VirtualDevice APIs not exported by libScePad");
        return -2;
    }

    return 0;
}

int vpad_slot_open_dev(VPadSource source, uint64_t device_key, int *out_slot) {
    if (vpad_ensure_subsystem() != 0) {
        return -1;
    }

    // Check if this physical device already holds a slot
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active && g_slots[i].source == source && g_slots[i].device_key == device_key) {
            if (out_slot) *out_slot = i;
            return 0;
        }
    }

    // Find first free slot
    int slot = -1;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (!g_slots[i].active) {
            slot = i;
            break;
        }
    }

    if (slot < 0) {
        daemon_log(LOG_LEVEL_WARN, "vpad_slot_open: All %d virtual pad slots are occupied", VPAD_MAX_SLOTS);
        return -1;
    }

    // Settle guard (Issue #110): prevent consecutive AddDevice calls while SceLoginMgr opens the user picker
    uint64_t now_open = daemon_sys_time_us();
    if (s_last_add_device_us != 0 && (now_open - s_last_add_device_us) < 2500000ULL) {
        return -16; // EBUSY: defer until SceLoginMgr settles
    }

    // Power off physical DS4 before opening the first virtual pad only when explicitly in MERGE mode.
    // In AUTO mode, the native "Who is using this controller?" user picker handles profile selection
    // and automatically replaces Player 1's DS4 only if the user chooses Player 1's account.
    bool any_prior_active = false;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active) { any_prior_active = true; break; }
    }
    if (!any_prior_active && g_daemon_config.mode == CONFIG_MODE_MERGE && source == VPAD_SOURCE_USB) {
        vpad_poweroff_physical_ds4();
    }

    mark_stop();
    s_mark.tries = 0; // somebody will choose it soon
    // Before the virtual pad exists: a connected controller is certainly not this one (Issue #157)
    bool beside_other_pad = !any_prior_active && g_daemon_config.mode != CONFIG_MODE_MERGE && count_user_pads() > 0;

    ScePadVirtualDeviceParam param;
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.type = 1; // Device Type 1 = DualShock 4
    param.flags = 0;

    int vHandle = -1;
    int ret = p_scePadVirtualDeviceAddDevice(&param, &vHandle);
    if (ret < 0 || vHandle < 0) {
        daemon_log(LOG_LEVEL_WARN, "scePadVirtualDeviceAddDevice(type 1) failed for slot %d (0x%08X), retrying with temporary elevation...", slot, ret);
        if (vpad_elevate_creds(0) == 0) {
            ret = p_scePadVirtualDeviceAddDevice(&param, &vHandle);
            vpad_elevate_creds(1);
        }
    }
    if (ret < 0 || vHandle < 0) {
        daemon_log(LOG_LEVEL_ERROR, "scePadVirtualDeviceAddDevice(type 1) failed for slot %d: 0x%08X", slot, ret);
        return ret;
    }
    s_last_add_device_us = daemon_sys_time_us();

    memset(&g_slots[slot], 0, sizeof(VPadSlotState));
    g_slots[slot].handle = vHandle;
    g_slots[slot].active = true;
    g_slots[slot].source = source;
    g_slots[slot].device_key = device_key;
    g_slots[slot].beside_other_pad = beside_other_pad;
    g_slots[slot].assigned_slot = slot + 1;
    snprintf(g_slots[slot].assigned_username, sizeof(g_slots[slot].assigned_username), "User %d", slot + 1);

    g_vpad_active = true;
    g_vpad_handle = vHandle;

    daemon_log(LOG_LEVEL_INFO, "Virtual DS4 Slot %d (%s, dev_key=0x%llX) registered with handle=0x%X",
               slot, source == VPAD_SOURCE_BT ? "Bluetooth" : "USB", (unsigned long long)device_key, vHandle);

    set_connection_if_alone(slot, vHandle, 1);

    // In AUTO mode, SceLoginMgr opens "Who is using this controller?" natively on SCE_MBUS_EVENT_DEVICE_ADDED;
    // never emit an automatic PS button pulse here (Issue #101).
    if (g_daemon_config.mode != CONFIG_MODE_AUTO) {
        vpad_bind_user_slot(slot, g_daemon_config.mode, NULL, NULL, 0);
    }

    if (out_slot) *out_slot = slot;
    return 0;
}

int vpad_slot_open(VPadSource source, int *out_slot) {
    return vpad_slot_open_dev(source, 0, out_slot);
}

void vpad_slot_close_dev(VPadSource source, uint64_t device_key) {
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active && g_slots[i].source == source && g_slots[i].device_key == device_key) {
            vpad_slot_close(i);
            return;
        }
    }
}

void vpad_slot_close(int slot) {
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !g_slots[slot].active) {
        return;
    }

    mark_stop();
    s_mark.verify &= ~(1u << slot);
    int handle = g_slots[slot].handle;
    daemon_log(LOG_LEVEL_INFO, "Closing Virtual Pad Slot %d (handle=0x%X, source=%d)",
               slot, handle, g_slots[slot].source);

    if (handle >= 0) {
        // Flush a neutral frame before detaching so SceShellCore never latches a held button/PS state
        if (p_scePadVirtualDeviceInsertData) {
            OrbisPadData neutral;
            memset(&neutral, 0, sizeof(neutral));
            neutral.leftStick.x = 128;
            neutral.leftStick.y = 128;
            neutral.rightStick.x = 128;
            neutral.rightStick.y = 128;
            neutral.connected = 1;
            neutral.count = 1;
            neutral.timestamp = daemon_sys_time_us();
            neutral.quat.w = 1.0f;
            neutral.vel.z = 1.0f;
            p_scePadVirtualDeviceInsertData(handle, &neutral);
        }
        set_connection_if_alone(slot, handle, 0);
        // Issue #118: Do NOT call sceMbusDisconnectDevice(handle) here — handle is a libScePad
        // virtual handle rather than an Mbus deviceId, and calling sceMbusDisconnectDevice with it
        // disrupts native DualShock 4 PS button routing on FW 13.50+.
        // scePadVirtualDeviceDeleteDevice(handle) cleanly tears down the virtual port in Mbus.
        daemon_sys_usleep(30000);
        if (p_scePadVirtualDeviceDeleteDevice) {
            p_scePadVirtualDeviceDeleteDevice(handle);
        }
    }

    memset(&g_slots[slot], 0, sizeof(VPadSlotState));
    g_slots[slot].handle = -1;

    bool any_active = false;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active) {
            any_active = true;
            g_vpad_handle = g_slots[i].handle;
            break;
        }
    }
    if (!any_active) {
        g_vpad_active = false;
        g_vpad_handle = -1;
    }
}

bool vpad_slot_is_active(int slot) {
    if (slot >= 0 && slot < VPAD_MAX_SLOTS) {
        return g_slots[slot].active;
    }
    return false;
}

int vpad_get_assigned_slot_num(int slot) {
    if (slot >= 0 && slot < VPAD_MAX_SLOTS && g_slots[slot].active) {
        return g_slots[slot].assigned_slot;
    }
    return 1;
}

const char* vpad_get_slot_user(int slot) {
    return vpad_slot_is_active(slot) ? g_slots[slot].assigned_username : "";
}

int32_t vpad_get_slot_user_id(int slot) {
    return (slot >= 0 && slot < VPAD_MAX_SLOTS && g_slots[slot].active) ? g_slots[slot].bound_user_id : -1;
}

int vpad_init(void) {
    int slot = -1;
    return vpad_slot_open(VPAD_SOURCE_USB, &slot);
}

void vpad_shutdown(void) {
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active) {
            vpad_slot_close(i);
        }
    }
    g_vpad_active = false;
    g_vpad_handle = -1;
    vpad_elevate_creds(1);
}

bool vpad_is_active(void) {
    return g_vpad_active;
}

// -------------------------------------------------------------
// Users who log out (Issue #166)
// -------------------------------------------------------------
// In Auto mode the PS4 asks who uses a controller and does not tell OneFamily the answer. With one user it does not
// matter. With more, OneFamily finds it out: for 200 ms the lowest bit of the four stick values follows a pattern, another
// one for each virtual pad, and OneFamily looks in whose controller the same pattern arrives. A game cannot notice it.
#define USERS_CHECK_US   1000000ULL
#define USERS_STALE_US   5000000ULL  // no check for so long: Rest Mode, or the console was busy. Start from the beginning
#define MARK_STEPS       4
#define MARK_STEP_US     50000ULL    // a pad at rest is sent every 16.6 ms
#define MARK_TRIES       12
static const uint8_t s_mark_codes[VPAD_MAX_SLOTS] = { 0x5, 0xA, 0x3, 0xC }; // one bit for each step

static unsigned active_pads(VPadSource source) {
    unsigned mask = 0;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active && (source == VPAD_SOURCE_NONE || g_slots[i].source == source)) mask |= 1u << i;
    }
    return mask;
}

// Also when a virtual pad opens or closes: the next round starts again
static void mark_stop(void) {
    for (int i = 0; s_mark.active && i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        if (s_mark.opened[i] && p_scePadClose) p_scePadClose(s_mark.pad[i]);
        s_mark.opened[i] = false;
    }
    s_mark.active = false;
}

static void mark_start(uint64_t now) {
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        SceUserServiceUserId user = s_users.known[i];
        s_mark.pad[i] = -1;
        s_mark.opened[i] = false;
        s_mark.match[i] = 0;
        if (!real_user(user)) continue;
        if (p_scePadGetHandle) s_mark.pad[i] = p_scePadGetHandle(user, 0, 0);
        if (s_mark.pad[i] < 0 && p_scePadOpen && p_scePadClose) {
            s_mark.pad[i] = p_scePadOpen(user, 0, 0, NULL);
            s_mark.opened[i] = s_mark.pad[i] >= 0;
        }
        if (s_mark.pad[i] >= 0) s_mark.match[i] = active_pads(VPAD_SOURCE_NONE);
    }
    s_mark.step = 0;
    s_mark.step_us = now;
    s_mark.active = true;
}

static void mark_pad(int slot, OrbisPadData *data) {
    if (!s_mark.active) return;
    uint8_t bit = (s_mark_codes[slot] >> s_mark.step) & 1;
    data->leftStick.x = (data->leftStick.x & 0xFE) | bit;
    data->leftStick.y = (data->leftStick.y & 0xFE) | bit;
    data->rightStick.x = (data->rightStick.x & 0xFE) | bit;
    data->rightStick.y = (data->rightStick.y & 0xFE) | bit;
}

// True when all steps are done
static bool mark_step(uint64_t now) {
    if (now - s_mark.step_us < MARK_STEP_US) return false;
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        if (!s_mark.match[i]) continue;
        union { OrbisPadData data; uint8_t room[256]; } state;
        memset(&state, 0, sizeof(state));
        if (p_scePadReadState(s_mark.pad[i], &state) != 0 || !state.data.connected) {
            s_mark.match[i] = 0;
            continue;
        }
        for (int slot = 0; slot < VPAD_MAX_SLOTS; slot++) {
            uint8_t bit = (s_mark_codes[slot] >> s_mark.step) & 1;
            if ((state.data.leftStick.x & 1) != bit || (state.data.leftStick.y & 1) != bit ||
                (state.data.rightStick.x & 1) != bit || (state.data.rightStick.y & 1) != bit) s_mark.match[i] &= ~(1u << slot);
        }
    }
    s_mark.step_us = now;
    if (++s_mark.step < MARK_STEPS) return false;
    mark_stop();
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        for (int slot = 0; slot < VPAD_MAX_SLOTS; slot++) {
            if (!(s_mark.match[i] >> slot & 1) || !g_slots[slot].active) continue;
            if (g_slots[slot].owner != s_users.known[i]) {
                daemon_log(LOG_LEVEL_INFO, "Virtual DS4 Slot %d belongs to user 0x%X", slot, s_users.known[i]);
            }
            g_slots[slot].owner = s_users.known[i];
            g_slots[slot].owner_old = false;
            s_mark.verify &= ~(1u << slot);
        }
    }
    return true;
}

unsigned vpad_poll_logout(uint64_t now) {
    if (!p_sceUserServiceGetLoginUserIdList) return 0; // loaded with the first virtual pad
    bool automatic = g_daemon_config.mode == CONFIG_MODE_AUTO;
    unsigned bluetooth = active_pads(VPAD_SOURCE_BT);
    s_mark.verify &= bluetooth;

    if (s_mark.active) {
        if (!mark_step(now)) return 0;
        unsigned off = s_mark.verify;
        s_mark.verify = 0;
        return off;
    }
    if (s_mark.verify) {
        mark_start(now);
        return 0;
    }
    if (s_users.valid && now - s_users.last_us < USERS_CHECK_US) return 0;
    if (now - s_users.last_us > USERS_STALE_US) s_users.valid = false;
    s_users.last_us = now;

    SceUserServiceLoginUserIdList list;
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) list.userId[i] = SCE_USER_SERVICE_USER_ID_INVALID;
    int rc = p_sceUserServiceGetLoginUserIdList(&list);
    static int s_last_rc = 0;
    if (rc != s_last_rc) daemon_log(LOG_LEVEL_INFO, "Users: list of who is logged in = 0x%08X", rc);
    s_last_rc = rc;
    if (rc != 0) return 0;

    int users = 0, left = 0, joined = 0;
    for (int i = 0; i < SCE_USER_SERVICE_MAX_LOGIN_USERS; i++) {
        users += real_user(list.userId[i]);
        joined += real_user(list.userId[i]) && !user_in(s_users.known, list.userId[i]);
        left += real_user(s_users.known[i]) && !user_in(list.userId, s_users.known[i]);
    }
    if (s_users.valid && left && !s_users.leaving) {
        s_users.leaving = true;
        return 0;
    }
    s_users.leaving = false;
    if (!s_users.valid || left || joined) {
        for (int i = 0; i < VPAD_MAX_SLOTS; i++) g_slots[i].owner_old = true;
        s_mark.tries = 0;
        s_mark.next_us = now;
    }
    bool was_valid = s_users.valid;
    memcpy(s_users.known, list.userId, sizeof(s_users.known));
    s_users.valid = true;

    if (was_valid && left) {
        unsigned off = 0;
        for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
            SceUserServiceUserId owner = automatic ? g_slots[i].owner : g_slots[i].bound_user_id;
            if ((bluetooth >> i & 1) && real_user(owner) && !user_in(list.userId, owner)) off |= 1u << i;
        }
        daemon_log(LOG_LEVEL_INFO, "Log out: %d users left, %d still here, Bluetooth pads 0x%X, of who left 0x%X", left, users, bluetooth, off);
        if (!users) return bluetooth; // nobody is left: as with a DualShock 4, all of them
        if (!automatic) return off;
        s_mark.verify = off; // one of them may have moved to another user in the meantime
        return 0;
    }

    // Whose pads are they? Only needed when there is a choice
    unsigned unknown = 0;
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if ((bluetooth >> i & 1) && (!g_slots[i].owner || g_slots[i].owner_old)) unknown |= 1u << i;
    }
    if (automatic && users > 1 && unknown && now >= s_mark.next_us && p_scePadReadState) {
        if (s_mark.tries < MARK_TRIES && ++s_mark.tries == MARK_TRIES) {
            daemon_log(LOG_LEVEL_INFO, "Users: nobody has the virtual pads 0x%X yet, looking once a minute", unknown);
        }
        s_mark.next_us = now + (s_mark.tries < MARK_TRIES ? 5000000ULL : 60000000ULL);
        mark_start(now);
    }
    return 0;
}

int vpad_send_data_slot(int slot, const OrbisPadData *data) {
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !g_slots[slot].active || g_slots[slot].handle < 0 || !p_scePadVirtualDeviceInsertData || !data) {
        return -1;
    }

    VPadSlotState *s = &g_slots[slot];
    uint64_t now = daemon_sys_time_us();

    // The Companion App is waiting for a button of this controller: it must not do anything else
    OrbisPadData muted;
    if (app_link_is_muted(slot)) {
        memset(&muted, 0, sizeof(muted));
        muted.leftStick.x = muted.leftStick.y = muted.rightStick.x = muted.rightStick.y = 128;
        muted.connected = data->connected;
        muted.count = data->count;
        muted.timestamp = data->timestamp;
        data = &muted;
    }

    // Check for active touch or motion inputs (angular velocity in ScePadData offset 0x2C / OpenOrbis 'acell')
    bool has_touch = (data->touch.fingers > 0) || ((data->buttons & DS4_BUTTON_TOUCHPAD) != 0);
    bool has_motion = (data->acell.x > 0.05f || data->acell.x < -0.05f ||
                       data->acell.y > 0.05f || data->acell.y < -0.05f ||
                       data->acell.z > 0.05f || data->acell.z < -0.05f);

    // Determine if pad is in neutral / resting state
    bool is_neutral = (data->buttons == 0 &&
                       !has_touch && !has_motion &&
                       data->analogButtons.l2 <= 4 &&
                       data->analogButtons.r2 <= 4 &&
                       abs_diff(data->leftStick.x, 128) <= 4 &&
                       abs_diff(data->leftStick.y, 128) <= 4 &&
                       abs_diff(data->rightStick.x, 128) <= 4 &&
                       abs_diff(data->rightStick.y, 128) <= 4);

    bool state_changed = false;
    if (!s->has_sent_first) {
        state_changed = true;
    } else if (data->buttons != s->last_sent_data.buttons) {
        state_changed = true;
    } else if (abs_diff(data->leftStick.x, s->last_sent_data.leftStick.x) > 1 ||
               abs_diff(data->leftStick.y, s->last_sent_data.leftStick.y) > 1 ||
               abs_diff(data->rightStick.x, s->last_sent_data.rightStick.x) > 1 ||
               abs_diff(data->rightStick.y, s->last_sent_data.rightStick.y) > 1) {
        state_changed = true;
    } else if (abs_diff(data->analogButtons.l2, s->last_sent_data.analogButtons.l2) > 2 ||
               abs_diff(data->analogButtons.r2, s->last_sent_data.analogButtons.r2) > 2) {
        state_changed = true;
    } else if (data->touch.fingers != s->last_sent_data.touch.fingers ||
               (data->touch.fingers > 0 && (data->touch.touch[0].x != s->last_sent_data.touch.touch[0].x ||
                                            data->touch.touch[0].y != s->last_sent_data.touch.touch[0].y))) {
        state_changed = true;
    } else if (has_motion) {
        state_changed = true;
    }

    // Rate-limiting: throttle neutral idle frames at 60 Hz (~16.6ms) to keep SceMbus alive.
    // Deliver button/touch transitions immediately (0 ms lag), while pacing continuous analog-only updates at 250 Hz (4 ms).
    bool urgent_change = (!s->has_sent_first ||
                          data->buttons != s->last_sent_data.buttons ||
                          data->touch.fingers != s->last_sent_data.touch.fingers ||
                          s->ps_pulse_active);
    if (is_neutral && !state_changed) {
        if ((now - s->last_send_time_us) < 16666ULL) {
            return 0; // Throttled cleanly when idle
        }
    } else if (!urgent_change && (now - s->last_send_time_us) < 4000ULL) {
        return 0; // Pace continuous analog-only updates at 250 Hz
    }

    // Sequential rolling counter (1..255, wrapping to 1) adhering to DualShock 4 hardware spec
    if (++s->packet_counter == 0) {
        s->packet_counter = 1;
    }

    OrbisPadData send_data = *data;
    if (s->ps_pulse_active) {
        if (now < s->ps_pulse_until_us) {
            send_data.buttons |= DS4_BUTTON_PS;
        } else {
            s->ps_pulse_active = false;
            daemon_log(LOG_LEVEL_INFO, "vpad_pulse_ps_button_slot(%d): PS button pulse complete, native user picker launched", slot);
        }
    }
    mark_pad(slot, &send_data);
    // ScePadData offset 104 is connectedCount (must be 1 for valid connected state)
    send_data.count = 1;
    if (send_data.timestamp == 0) {
        send_data.timestamp = now;
    }

    // Identity orientation quaternion and downward resting gravity (OpenOrbis vel = linear accel)
    if (send_data.quat.x == 0.0f && send_data.quat.y == 0.0f &&
        send_data.quat.z == 0.0f && send_data.quat.w == 0.0f) {
        send_data.quat.w = 1.0f;
    }
    if (send_data.vel.x == 0.0f && send_data.vel.y == 0.0f && send_data.vel.z == 0.0f) {
        send_data.vel.z = 1.0f;
    }

    // Capacitive Touchpad Emulation for Touchpad Click (Issues #121, #122):
    // On official DualShock 4 hardware, clicking the touchpad microswitch physically requires
    // resting a finger on the capacitive touch surface with a tracking ID (0..127) that increments
    // on each new press. Games like Ghost of Tsushima, Horizon, God of War, Spider-Man, The Last
    // of Us, The Witcher 3, and PS2 Classics verify touch.fingers > 0 and track touch[0].finger
    // transitions when ORBIS_PAD_BUTTON_TOUCH_PAD is pressed.
    if ((send_data.buttons & DS4_BUTTON_TOUCHPAD) && send_data.touch.fingers == 0) {
        if (s->last_sent_data.touch.fingers == 0) {
            s->synth_touch_id = (uint8_t)((s->synth_touch_id + 1) & 0x7F);
            if (s->synth_touch_id == 0) s->synth_touch_id = 1;
        }
        send_data.touch.fingers = 1;
        send_data.touch.touch[0].finger = s->synth_touch_id;
        send_data.touch.touch[0].x = 960;
        send_data.touch.touch[0].y = 470;
    } else if (send_data.touch.fingers == 1 && (send_data.buttons & DS4_BUTTON_TOUCHPAD) &&
               send_data.touch.touch[0].finger == 1 && s->source == VPAD_SOURCE_USB) {
        if (s->last_sent_data.touch.fingers == 0) {
            s->synth_touch_id = (uint8_t)((s->synth_touch_id + 1) & 0x7F);
            if (s->synth_touch_id == 0) s->synth_touch_id = 1;
        }
        send_data.touch.touch[0].finger = s->synth_touch_id;
    }

    int ret = p_scePadVirtualDeviceInsertData(s->handle, &send_data);
    s->last_send_time_us = now;
    s->last_sent_data = send_data;
    s->has_sent_first = true;

    int ps_now = (data->buttons & DS4_BUTTON_PS) ? 1 : 0;
    if (ps_now != s->last_ps_state) {
        s->last_ps_state = ps_now;
        if (s->logged_ps_transitions < 10) {
            daemon_log(LOG_LEVEL_INFO, "vpad_send_data_slot(%d): PS Button %s (btn=0x%08X, ret=0x%08X)",
                       slot, ps_now ? "ACTIVE" : "RELEASED", data->buttons, ret);
            s->logged_ps_transitions++;
        }
    }

    if (s->logged_insert_packets < 5 || (ret != 0 && s->logged_insert_packets < 25) ||
        (data->buttons != s->last_logged_buttons && s->logged_insert_packets < 60)) {
        daemon_log(LOG_LEVEL_INFO, "InsertData(slot=%d, h=0x%X, btn=0x%08X, lx=%d, ly=%d) -> 0x%08X",
                   slot, s->handle, data->buttons, data->leftStick.x, data->leftStick.y, ret);
        s->last_logged_buttons = data->buttons;
        s->logged_insert_packets++;
    }

    return ret;
}

int vpad_send_data(const OrbisPadData *data) {
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active) {
            return vpad_send_data_slot(i, data);
        }
    }
    return -1;
}

void vpad_set_rumble_callback(vpad_rumble_cb_t cb) {
    g_rumble_cb = cb;
}

// Logs what the OS delivers to the virtual pad: the return code whenever it changes, the first motor
// transitions and the first changes of any other byte (in case a firmware uses different offsets).
static void log_remote_setting(int slot, int ret, const uint8_t *setting) {
    VPadSlotState *s = &g_slots[slot];
    bool ret_changed = !s->remote_logged || ret != s->last_remote_ret;
    bool motors = setting[3] != s->last_remote[3] || setting[4] != s->last_remote[4];
    bool other = memcmp(setting, s->last_remote, sizeof(s->last_remote)) != 0;
    if (!ret_changed && !other) return;

    bool log = ret_changed;
    if (motors && s->logged_motor_changes < 20) {
        s->logged_motor_changes++;
        log = true;
    } else if (!motors && other && s->logged_other_changes < 10) {
        s->logged_other_changes++;
        log = true;
    }
    if (log) {
        char hex[sizeof(s->last_remote) * 2 + 1];
        for (size_t i = 0; i < sizeof(s->last_remote); i++) {
            snprintf(hex + i * 2, 3, "%02X", setting[i]);
        }
        daemon_log(LOG_LEVEL_INFO, "GetRemoteSetting(slot=%d) = 0x%08X, motors large=%u small=%u, raw=%s",
                   slot, ret, setting[3], setting[4], hex);
    }
    s->remote_logged = true;
    s->last_remote_ret = ret;
    memcpy(s->last_remote, setting, sizeof(s->last_remote));
}

void vpad_poll_rumble(void) {
    uint64_t now_pulse = daemon_sys_time_us();
    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (g_slots[i].active && g_slots[i].ps_pulse_active && now_pulse >= g_slots[i].ps_pulse_until_us) {
            g_slots[i].ps_pulse_active = false;
            daemon_log(LOG_LEVEL_INFO, "vpad_pulse_ps_button_slot(%d): PS button pulse complete, native user picker active", i);
            if (p_scePadVirtualDeviceInsertData && g_slots[i].handle >= 0) {
                OrbisPadData rel = g_slots[i].last_sent_data;
                rel.buttons &= ~DS4_BUTTON_PS;
                rel.count = 1;
                rel.timestamp = now_pulse;
                if (rel.quat.x == 0.0f && rel.quat.y == 0.0f &&
                    rel.quat.z == 0.0f && rel.quat.w == 0.0f) {
                    rel.quat.w = 1.0f;
                }
                if (rel.vel.x == 0.0f && rel.vel.y == 0.0f && rel.vel.z == 0.0f) {
                    rel.vel.z = 1.0f;
                }
                p_scePadVirtualDeviceInsertData(g_slots[i].handle, &rel);
                g_slots[i].last_send_time_us = now_pulse;
                g_slots[i].last_sent_data = rel;
            }
        }
    }

    if (!p_scePadVirtualDeviceGetRemoteSetting) return;

    for (int i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (!g_slots[i].active || g_slots[i].handle < 0) continue;

        uint8_t setting[128];
        memset(setting, 0, sizeof(setting));
        int ret = p_scePadVirtualDeviceGetRemoteSetting(g_slots[i].handle, setting);
        log_remote_setting(i, ret, setting);
        if (ret == 0) {
            uint8_t lg = setting[3];
            uint8_t sm = setting[4];
            uint8_t cr = setting[5];
            uint8_t cg = setting[6];
            uint8_t cb = setting[7];
            uint64_t now = daemon_sys_time_us();

            // Track raw setting changes from libScePad to guard against stale non-zero rumble
            // left in the GetRemoteSetting buffer when a game is closed or suspended via the PS button.
            if (lg != g_slots[i].last_raw_rumble_lg || sm != g_slots[i].last_raw_rumble_sm) {
                g_slots[i].last_raw_rumble_lg = lg;
                g_slots[i].last_raw_rumble_sm = sm;
                g_slots[i].last_rumble_change_us = now;
            }
            if (g_slots[i].last_ps_state == 1 ||
                ((lg > 0 || sm > 0) && g_slots[i].last_rumble_change_us != 0 &&
                 (now - g_slots[i].last_rumble_change_us >= 4000000ULL))) {
                lg = 0;
                sm = 0;
            }

            if (lg > 0 || sm > 0) {
                g_slots[i].stop_retries_remaining = 0;
            }

            bool rumble_changed = (lg != g_slots[i].last_rumble_lg || sm != g_slots[i].last_rumble_sm);
            bool color_changed = (g_slots[i].source == VPAD_SOURCE_BT &&
                                 (cr != g_slots[i].last_color_r || cg != g_slots[i].last_color_g || cb != g_slots[i].last_color_b));
            bool keepalive = ((lg > 0 || sm > 0) && (now - g_slots[i].last_rumble_send_us >= 100000ULL));

            // Stop condition (lg=0, sm=0): send immediately so vibration cuts off without latency.
            // When stopping, trigger up to 3 additional repeats spaced by 50ms so a dropped packet
            // or busy transfer never leaves the motors vibrating indefinitely.
            bool should_send = false;
            if (rumble_changed) {
                if (lg == 0 && sm == 0) {
                    should_send = true;
                    g_slots[i].stop_retries_remaining = 3;
                } else if (now - g_slots[i].last_rumble_send_us >= 20000ULL) {
                    should_send = true;
                }
            } else if (lg == 0 && sm == 0 && g_slots[i].stop_retries_remaining > 0) {
                if (now - g_slots[i].last_rumble_send_us >= 50000ULL) {
                    should_send = true;
                    g_slots[i].stop_retries_remaining--;
                }
            } else if (color_changed) {
                if (now - g_slots[i].last_rumble_send_us >= 20000ULL) {
                    should_send = true;
                }
            } else if (keepalive) {
                should_send = true;
            }

            if (should_send) {
                g_slots[i].last_rumble_lg = lg;
                g_slots[i].last_rumble_sm = sm;
                g_slots[i].last_color_r = cr;
                g_slots[i].last_color_g = cg;
                g_slots[i].last_color_b = cb;
                g_slots[i].last_rumble_send_us = now;

                if (g_slots[i].source == VPAD_SOURCE_BT) {
                    if (g_daemon_config.enable_rumble || (lg == 0 && sm == 0) || color_changed) {
                        uint8_t out_lg = g_daemon_config.enable_rumble ? lg : 0;
                        uint8_t out_sm = g_daemon_config.enable_rumble ? sm : 0;
                        uint8_t color[3] = {
                            cr > 63 ? 255 : (uint8_t)(cr * 4),
                            cg > 63 ? 255 : (uint8_t)(cg * 4),
                            cb > 63 ? 255 : (uint8_t)(cb * 4)
                        };
                        bt_driver_send_rumble_slot(i, out_lg, out_sm, color);
                    }
                } else if (g_slots[i].source == VPAD_SOURCE_USB) {
                    if (g_daemon_config.enable_rumble || (lg == 0 && sm == 0)) {
                        if (g_rumble_cb) {
                            g_rumble_cb(g_slots[i].device_key, lg, sm);
                        } else if (g_slots[i].device_key == 0) {
                            usb_driver_send_rumble(lg, sm);
                        }
                    }
                }
            }
        }
    }
}
