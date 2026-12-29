// Minimal stand-in for the OpenOrbis header, used by app_config.cpp on Linux. Paths go below a test folder.
#pragma once
#include <fcntl.h>
#include <stdint.h>
#include <string>
#include <strings.h>
#include <unistd.h>
#include <stdio.h>
#include <sys/stat.h>
extern std::string g_root;
extern bool g_fail_write;
static inline std::string host_path(const char* p) { return g_root + p; }
static inline int sceKernelOpen(const char* p, int f, int m) { return open(host_path(p).c_str(), f, m); }
static inline int sceKernelClose(int fd) { return close(fd); }
static inline ssize_t sceKernelRead(int fd, void* b, size_t n) { return read(fd, b, n); }
static inline ssize_t sceKernelWrite(int fd, const void* b, size_t n) { return g_fail_write ? -1 : write(fd, b, n); }
static inline off_t sceKernelLseek(int fd, off_t o, int w) { return lseek(fd, o, w); }
static inline int sceKernelGetdents(int, char*, int) { return 0; } // directories look empty
static inline int sceKernelUnlink(const char* p) { return unlink(host_path(p).c_str()); }
static inline int host_rename(const char* a, const char* b) { return rename(host_path(a).c_str(), host_path(b).c_str()); }
static inline int host_mkdir(const char* p, mode_t m) { return mkdir(host_path(p).c_str(), m); }
int sceKernelClockGettime(int id, void* time); // each test has its own console
typedef struct {
    size_t Size;
    char VersionString[0x1C];
    uint32_t Version;
} OrbisKernelSwVersion;
extern uint32_t g_host_sw_version;
static inline int sceKernelGetSystemSwVersion(OrbisKernelSwVersion* v) {
    if (!v) return -1;
    v->Size = sizeof(*v);
    v->Version = g_host_sw_version;
    v->VersionString[0] = 0;
    return 0;
}
#define rename host_rename
#define mkdir host_mkdir
