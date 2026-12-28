/*
 * Crash-Proof System Call and Dynamic Resolution Layer for OneFamily Daemon Payload
 * Avoids any dependency on unlinked PLT entries (__error, libkernel.so stubs).
 */

#include "daemon_syscalls.h"
#include "log.h"
#include <string.h>

__asm__(
    ".global _start\n"
    "_start:\n"
    "  pushq %rbp\n"
    "  movq %rsp, %rbp\n"
    "  andq $-16, %rsp\n"     /* 16-byte stack alignment */
    "  xorl %edi, %edi\n"     /* argc = 0 */
    "  xorl %esi, %esi\n"     /* argv = NULL */
    "  callq main\n"
    "  movq %rbp, %rsp\n"
    "  popq %rbp\n"
    "  retq\n"
    "\n"
    ".global daemon_syscall\n"
    "daemon_syscall:\n"
    "  movq %rdi, %rax\n"     /* rax = syscall number */
    "  movq %rsi, %rdi\n"     /* arg1 */
    "  movq %rdx, %rsi\n"     /* arg2 */
    "  movq %rcx, %rdx\n"     /* arg3 */
    "  movq %r8, %r10\n"      /* arg4 (rcx -> r10 for kernel syscall) */
    "  movq %r9, %r8\n"       /* arg5 */
    "  movq 8(%rsp), %r9\n"   /* arg6 */
    "  syscall\n"
    "  jnc 1f\n"
    "  negq %rax\n"           /* return negative error on failure */
    "1:\n"
    "  retq\n"
);

__attribute__((noinline)) long daemon_sys_call6(long number, long a, long b, long c, long d, long e, long f) {
    register long r10 __asm__("r10") = d;
    register long r8  __asm__("r8")  = e;
    register long r9  __asm__("r9")  = f;
    long result;
    __asm__ volatile("syscall; jnc 1f; neg %%rax; 1:"
        : "=a"(result), "+D"(a), "+S"(b), "+d"(c), "+r"(r10), "+r"(r8), "+r"(r9)
        : "a"(number) : "rcx", "r11", "cc", "memory");
    return result;
}

int daemon_sys_open(const char *path, int flags, int mode) {
    return (int)daemon_syscall(5, path, flags, mode);
}

int daemon_sys_read(int fd, void *buf, size_t count) {
    return (int)daemon_syscall(3, fd, buf, count);
}

int daemon_sys_write(int fd, const void *buf, size_t count) {
    return (int)daemon_syscall(4, fd, buf, count);
}

int daemon_sys_close(int fd) {
    return (int)daemon_syscall(6, fd);
}

int daemon_sys_unlink(const char *path) {
    return (int)daemon_syscall(10, path);
}

int daemon_sys_rename(const char *oldpath, const char *newpath) {
    return (int)daemon_syscall(128, oldpath, newpath);
}

int daemon_sys_mkdir(const char *path, int mode) {
    return (int)daemon_syscall(136, path, mode);
}

int daemon_sys_nanosleep(uint64_t ns) {
    struct {
        int64_t tv_sec;
        int64_t tv_nsec;
    } req;
    req.tv_sec = (int64_t)(ns / 1000000000ULL);
    req.tv_nsec = (int64_t)(ns % 1000000000ULL);
    return (int)daemon_syscall(240, &req, 0);
}

int daemon_sys_usleep(uint32_t us) {
    return daemon_sys_nanosleep((uint64_t)us * 1000ULL);
}

uint64_t daemon_sys_time_us(void) {
    struct {
        int64_t sec;
        long nsec;
    } ts;
    daemon_syscall(232, 4 /* CLOCK_MONOTONIC */, &ts);
    return (uint64_t)ts.sec * 1000000ULL + (uint64_t)ts.nsec / 1000ULL;
}

uint64_t sceKernelGetProcessTime(void) {
    return daemon_sys_time_us();
}

static int s_dummy_errno = 0;
int *__error(void) {
    return &s_dummy_errno;
}

void *__tls_get_addr(void *m) {
    (void)m;
    return NULL;
}

int daemon_sys_load_prx(const char *name, int *out_handle) {
    int h = 0;
    long ret = daemon_syscall(594, name, 0, &h, 0);
    if (ret >= 0 && h != 0) {
        if (out_handle) *out_handle = h;
        return 0;
    }
    return (int)ret;
}

int daemon_sys_dlsym(int handle, const char *symbol, void **out_addr) {
    void *addr = 0;
    long ret = daemon_syscall(591, handle, symbol, &addr);
    if (ret >= 0 && addr != 0) {
        if (out_addr) *out_addr = addr;
        return 0;
    }
    return (int)ret;
}

// -------------------------------------------------------------
// Runtime Resolution from libkernel.sprx
// -------------------------------------------------------------

typedef struct {
    int32_t type;
    int32_t reqId;
    int32_t priority;
    int32_t msgId;
    int32_t targetId;
    int32_t userId;
    int32_t unk1;
    int32_t unk2;
    int32_t appId;
    int32_t errorNum;
    int32_t unk3;
    unsigned char useIconImageUri;
    char message[1024];
    char iconUri[1024];
    char unk[1024];
} KernelNotificationRequest;

typedef int (*sceKernelSendNotificationRequest_t)(int, KernelNotificationRequest*, size_t, int);
typedef int (*scePthreadCreate_t)(void*, const void*, void* (*)(void*), void*, const char*);

static int s_hKernel = 0;
static sceKernelSendNotificationRequest_t p_send_notif = NULL;
static scePthreadCreate_t p_pthread_create = NULL;

void daemon_kernel_init(void) {
    if (s_hKernel != 0 && p_send_notif != NULL && p_pthread_create != NULL) return;

    // 1. Resolve from already-loaded modules via syscall 592 first (Issue #147).
    // ScePartyDaemon already runs on libkernel_sys.sprx; calling sceKernelLoadStartModule
    // on /system/common/lib/libkernel.sprx maps a second libkernel copy into the host
    // process and causes GoldHEN's payload launcher to SIGSEGV on subsequent payloads.
    int handles[64];
    int count = 0;
    if (daemon_syscall(592, handles, 64, &count) == 0 && count > 0) {
        for (int i = 0; i < count; i++) {
            if (!p_send_notif) {
                daemon_sys_dlsym(handles[i], "sceKernelSendNotificationRequest", (void**)&p_send_notif);
            }
            if (!p_pthread_create) {
                daemon_sys_dlsym(handles[i], "scePthreadCreate", (void**)&p_pthread_create);
            }
            if (p_send_notif && p_pthread_create) {
                s_hKernel = handles[i];
                break;
            }
        }
    }

    // 2. Fallback: load libkernel only if neither symbol was found in loaded modules
    if (!p_send_notif || !p_pthread_create) {
        int h = 0;
        daemon_sys_load_prx("/system/common/lib/libkernel_sys.sprx", &h);
        if (h == 0) daemon_sys_load_prx("libkernel_sys.sprx", &h);
        if (h == 0) daemon_sys_load_prx("/system/common/lib/libkernel.sprx", &h);
        if (h == 0) daemon_sys_load_prx("libkernel.sprx", &h);

        if (h != 0) {
            if (s_hKernel == 0) s_hKernel = h;
            if (!p_send_notif) {
                daemon_sys_dlsym(h, "sceKernelSendNotificationRequest", (void**)&p_send_notif);
            }
            if (!p_pthread_create) {
                daemon_sys_dlsym(h, "scePthreadCreate", (void**)&p_pthread_create);
            }
        }
    }

    daemon_log(LOG_LEVEL_INFO, "Kernel Subsystem: s_hKernel=0x%X, notif=%p, pthread=%p",
               s_hKernel, p_send_notif, p_pthread_create);
}

int daemon_kernel_get_handle(void) {
    daemon_kernel_init();
    return s_hKernel;
}

int daemon_kernel_is_module_loaded(const char *name) {
    // Layout of OrbisKernelModuleInfo (0x160 bytes)
    struct {
        uint64_t size;
        char     name[256];
        uint8_t  segments[4][16];
        uint32_t segment_count;
        uint8_t  fingerprint[20];
    } info;
    _Static_assert(sizeof(info) == 0x160, "sys_dynlib_get_info expects a 0x160 byte structure");

    static int handles[256];
    int count = 0;
    if (!name || daemon_syscall(592, handles, 256, &count) != 0 || count <= 0) return -1;
    if (count > 256) count = 256;

    size_t len = strlen(name);
    int readable = 0;
    for (int i = 0; i < count; i++) {
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (daemon_syscall(593, handles[i], &info) != 0) continue;
        readable++;
        // Match the base name with or without its .sprx / .prx extension
        if (strncmp(info.name, name, len) == 0 && (info.name[len] == '\0' || info.name[len] == '.')) {
            return 1;
        }
    }
    return readable > 0 ? 0 : -1;
}

int daemon_kernel_load_start_module(const char *path, int *out_handle) {
    static int (*p_load_start)(const char *, size_t, const void *, uint32_t, void *, int *) = NULL;

    int kernel = daemon_kernel_get_handle();
    if (!p_load_start && kernel != 0) {
        daemon_sys_dlsym(kernel, "sceKernelLoadStartModule", (void**)&p_load_start);
    }
    if (!p_load_start) return -1;

    int started = 0;
    int handle = p_load_start(path, 0, NULL, 0, NULL, &started);
    daemon_log(LOG_LEVEL_INFO, "sceKernelLoadStartModule(%s) = 0x%X (start result 0x%X)", path, handle, started);
    if (handle <= 0) return -1;
    if (out_handle) *out_handle = handle;
    return 0;
}

int daemon_kernel_notify(const char *message) {
    daemon_kernel_init();
    if (!p_send_notif || !message) return -1;

    KernelNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = 0; // NotificationRequest
    req.targetId = -1;
    strncpy(req.message, message, sizeof(req.message) - 1);

    return p_send_notif(0, &req, sizeof(req), 0);
}

int daemon_kernel_thread_create(void *out_thread, void *(*func)(void*), void *arg, const char *name) {
    daemon_kernel_init();
    if (!p_pthread_create) return -1;
    return p_pthread_create(out_thread, NULL, func, arg, name);
}
