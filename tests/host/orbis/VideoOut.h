// Stand-in for the OpenOrbis header, used by ui_preview.cpp: the frame stays in RAM and is never shown.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>
typedef void* OrbisKernelEqueue;
struct OrbisKernelEvent { int unused; };
struct OrbisVideoOutBufferAttribute { int unused; };
struct OrbisVideoOutFlipStatus { int64_t flipArg; };
enum { ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, ORBIS_VIDEO_OUT_FLIP_VSYNC, ORBIS_SYSMODULE_FREETYPE_OL };
static inline int sceVideoOutOpen(int, int, int, const void*) { return 1; }
static inline int sceVideoOutAddFlipEvent(OrbisKernelEqueue, int, void*) { return 0; }
static inline void sceVideoOutSetFlipRate(int, int) {}
static inline void sceVideoOutSetBufferAttribute(OrbisVideoOutBufferAttribute*, unsigned, int, int, int, int, int) {}
static inline int sceVideoOutRegisterBuffers(int, int, void**, int, OrbisVideoOutBufferAttribute*) { return 0; }
static inline int sceVideoOutSubmitFlip(int, int, int, int64_t) { return 0; }
static inline int sceVideoOutGetFlipStatus(int, OrbisVideoOutFlipStatus*) { return 0; }
static inline int sceKernelCreateEqueue(OrbisKernelEqueue*, const char*) { return 0; }
static inline int sceKernelWaitEqueue(OrbisKernelEqueue, OrbisKernelEvent*, int, int*, void*) { return 1; }
static inline int sceSysmoduleLoadModule(int) { return 0; }
static inline size_t sceKernelGetDirectMemorySize() { return 0; }
static inline int sceKernelAllocateDirectMemory(off_t, off_t, size_t, size_t, int, off_t* out) { *out = 0; return 0; }
static inline int sceKernelMapDirectMemory(void** out, size_t len, int, int, off_t, size_t) { *out = calloc(1, len); return *out ? 0 : -1; }
static inline int sceKernelReleaseDirectMemory(off_t, size_t) { return 0; }
