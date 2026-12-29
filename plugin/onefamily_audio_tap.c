/*
 * OneFamily DualSense audio tap (GoldHEN plugin)
 *
 * Hooks the game's SceAudioOut calls and forwards the controller-speaker
 * (PADSPK) PCM stream to the OneFamily daemon over loopback UDP.
 * Only PADSPK (port type 4) is tapped, so TV audio and headsets are unchanged.
 *
 * The OneFamily daemon encodes the PCM to Opus and sends it to a DualSense
 * over Bluetooth. The marker /data/onefamily/dualsense_audio tells the plugin
 * that a supported controller is ready; without it hooks are pass-through.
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
#include <orbis/Sysmodule.h>
#include <orbis/_types/net.h>
#include <orbis/_types/audio_out.h>
#include <orbis/libkernel.h>
#include "onefamily_audio.h"

#define OF_AUDIO_PORT        OF_AUDIO_UDP_PORT
#define OF_AUDIO_MARKER      OF_AUDIO_MARKER_FILE
#define OF_AUDIO_LOG         "/data/onefamily/audio_plugin.log"

#define OF_PADSPK_PORT       4
#define OF_RATE              OF_AUDIO_FRAME_RATE
#define OF_MAX_SOURCES       4
#define OF_FIFO_FRAMES       8192u   /* ~170 ms per source, power of two */
#define OF_FIFO_MASK         (OF_FIFO_FRAMES - 1u)
#define OF_FRAME_FRAMES      OF_AUDIO_FRAME_FRAMES
#define OF_MAX_GRAIN         2048u

#define OF_PACKET_MAGIC      OF_AUDIO_PACKET_MAGIC
#define OF_PACKET_VERSION    OF_AUDIO_PACKET_VERSION

#define OF_NET_AF_INET       2
#define OF_NET_SOCK_DGRAM    2
#define OF_NET_SOL_SOCKET    0xFFFF
#define OF_NET_SO_NBIO       0x1200

#define OF_ATTR_PUBLIC __attribute__((visibility("default")))
#define OF_ATTR_HIDDEN __attribute__((weak)) __attribute__((visibility("hidden")))

OF_ATTR_PUBLIC const char *g_pluginName = "onefamily_audio_tap";
OF_ATTR_PUBLIC const char *g_pluginDesc = "OneFamily DualSense controller-speaker audio tap";
OF_ATTR_PUBLIC const char *g_pluginAuth = "OneFamily";
OF_ATTR_PUBLIC uint32_t g_pluginVersion = 0x00010000;

typedef int32_t (*audio_open_fn)(int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t);
typedef int32_t (*audio_close_fn)(int32_t);
typedef int32_t (*audio_out_fn)(int32_t, const void *);
typedef int32_t (*audio_outs_fn)(OrbisAudioOutOutputParam *, uint32_t);

typedef int (*net_socket_fn)(const char *, int32_t, int32_t, int32_t);
typedef int (*net_setsockopt_fn)(int32_t, int32_t, int32_t, const void *, uint32_t);
typedef int (*net_sendto_fn)(int32_t, const void *, size_t, int32_t, const void *, uint32_t);
typedef int (*net_close_fn)(int32_t);

typedef struct __attribute__((packed)) {
    uint8_t  sin_len;
    uint8_t  sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    char     sin_zero[8];
} of_sockaddr_in;

typedef OneFamilyAudioHeader of_audio_header;

typedef struct {
    volatile int32_t handle;     /* 0 = free */
    uint32_t user_id;
    uint32_t grain;
    uint32_t fmt;
    uint16_t seq;
    volatile uint32_t head;
    volatile uint32_t tail;
    uint32_t dropped;
    int16_t conv[OF_MAX_GRAIN * 2u];   // private conversion buffer: two ports must not share one
    int16_t pcm[OF_FIFO_FRAMES * 2u];
} of_source;

static of_source g_sources[OF_MAX_SOURCES];
static volatile int32_t g_running;
static volatile int32_t g_marker;
static int32_t g_worker_started;
static OrbisPthread g_worker;
static int32_t g_logged_socket_error;
static int32_t g_logged_marker;

static void of_log(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n >= sizeof(line)) n = (int)sizeof(line) - 1;
    int fd = sceKernelOpen(OF_AUDIO_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        (void)sceKernelWrite(fd, line, (size_t)n);
        sceKernelClose(fd);
    }
}

static int of_marker_exists(void) {
    int fd = sceKernelOpen(OF_AUDIO_MARKER, O_RDONLY, 0);
    if (fd < 0) return 0;
    sceKernelClose(fd);
    return 1;
}

/* ---- PCM conversion to interleaved stereo S16LE ---- */

static inline int16_t of_f32_to_s16(float v) {
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return (int16_t)(v * 32767.0f);
}

static inline int16_t of_clamp_s16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

/* SceAudioOut formats: 0=S16 mono, 1=S16 stereo, 2=S16 8ch,
 * 3=float mono, 4=float stereo, 5=float 8ch, 6=S16 8ch std, 7=float 8ch std. */
static void of_convert_to_stereo(uint32_t fmt, const void *ptr, uint32_t frames, int16_t *dst) {
    if (fmt == 0u) {
        const int16_t *s = (const int16_t *)ptr;
        for (uint32_t i = 0; i < frames; i++) {
            dst[2u * i] = dst[2u * i + 1u] = s[i];
        }
    } else if (fmt == 1u) {
        memcpy(dst, ptr, (size_t)frames * 4u);
    } else if (fmt == 2u || fmt == 6u) {
        const int16_t *s = (const int16_t *)ptr;
        for (uint32_t i = 0; i < frames; i++) {
            const int16_t *f = s + 8u * i;
            int32_t l = (int32_t)f[0] + ((int32_t)f[2] * 7) / 10 + (int32_t)f[4] / 2 + (int32_t)f[6] / 2;
            int32_t r = (int32_t)f[1] + ((int32_t)f[2] * 7) / 10 + (int32_t)f[5] / 2 + (int32_t)f[7] / 2;
            dst[2u * i] = of_clamp_s16(l);
            dst[2u * i + 1u] = of_clamp_s16(r);
        }
    } else if (fmt == 3u) {
        const float *s = (const float *)ptr;
        for (uint32_t i = 0; i < frames; i++) {
            int16_t v = of_f32_to_s16(s[i]);
            dst[2u * i] = dst[2u * i + 1u] = v;
        }
    } else if (fmt == 4u) {
        const float *s = (const float *)ptr;
        for (uint32_t i = 0; i < frames * 2u; i++) dst[i] = of_f32_to_s16(s[i]);
    } else {
        const float *s = (const float *)ptr;
        for (uint32_t i = 0; i < frames; i++) {
            const float *f = s + 8u * i;
            float l = f[0] + 0.707f * f[2] + 0.5f * f[4] + 0.5f * f[6];
            float r = f[1] + 0.707f * f[2] + 0.5f * f[5] + 0.5f * f[7];
            dst[2u * i] = of_f32_to_s16(l);
            dst[2u * i + 1u] = of_f32_to_s16(r);
        }
    }
}

static of_source *of_find_source(int32_t handle) {
    if (handle <= 0) return NULL;
    for (int i = 0; i < OF_MAX_SOURCES; i++) {
        if (__atomic_load_n(&g_sources[i].handle, __ATOMIC_ACQUIRE) == handle) return &g_sources[i];
    }
    return NULL;
}

static of_source *of_register_source(int32_t handle, int32_t user_id, uint32_t grain, uint32_t freq, uint32_t param) {
    if (handle <= 0 || grain == 0 || grain > OF_MAX_GRAIN || freq != OF_RATE || (param & 0xFFu) > 7u) return NULL;
    for (int i = 0; i < OF_MAX_SOURCES; i++) {
        of_source *s = &g_sources[i];
        int32_t empty = 0;
        if (!__atomic_compare_exchange_n(&s->handle, &empty, handle, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
        s->user_id = (uint32_t)user_id;
        s->grain = grain;
        s->fmt = param & 0xFFu;
        s->seq = 0;
        s->head = 0;
        s->tail = 0;
        s->dropped = 0;
        return s;
    }
    return NULL;
}

static void of_unregister_source(of_source *s) {
    if (!s) return;
    int32_t h = __atomic_load_n(&s->handle, __ATOMIC_ACQUIRE);
    __atomic_compare_exchange_n(&s->handle, &h, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static void of_push_source(of_source *s, const void *ptr) {
    if (!s || !ptr || !__atomic_load_n(&g_marker, __ATOMIC_RELAXED)) return;
    uint32_t grain = s->grain;
    if (grain == 0 || grain > OF_MAX_GRAIN) return;
    of_convert_to_stereo(s->fmt, ptr, grain, s->conv);

    uint32_t head = __atomic_load_n(&s->head, __ATOMIC_RELAXED);
    uint32_t tail = __atomic_load_n(&s->tail, __ATOMIC_ACQUIRE);
    if (OF_FIFO_FRAMES - (head - tail) < grain) {
        s->dropped++;
        return;
    }
    uint32_t at = head & OF_FIFO_MASK;
    uint32_t first = OF_FIFO_FRAMES - at;
    if (first > grain) first = grain;
    memcpy(&s->pcm[at * 2u], s->conv, (size_t)first * 4u);
    if (grain > first) {
        memcpy(&s->pcm[0], s->conv + first * 2u, (size_t)(grain - first) * 4u);
    }
    __atomic_store_n(&s->head, head + grain, __ATOMIC_RELEASE);
}

/* ---- Network IPC ---- */

static net_socket_fn p_socket;
static net_setsockopt_fn p_setsockopt;
static net_sendto_fn p_sendto;
static net_close_fn p_sockclose;
static int32_t g_sock = -1;

static int of_resolve_net(void) {
    if (p_sendto) return 1;
    (void)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    uint32_t mod = sceKernelLoadStartModule("libSceNet.sprx", 0, NULL, 0, NULL, NULL);
    if ((int32_t)mod < 0) mod = sceKernelLoadStartModule("/system/common/lib/libSceNet.sprx", 0, NULL, 0, NULL, NULL);
    if ((int32_t)mod < 0) return 0;
    if (sceKernelDlsym((int32_t)mod, "sceNetSocket", (void **)&p_socket) != 0 ||
        sceKernelDlsym((int32_t)mod, "sceNetSetsockopt", (void **)&p_setsockopt) != 0 ||
        sceKernelDlsym((int32_t)mod, "sceNetSendto", (void **)&p_sendto) != 0 ||
        sceKernelDlsym((int32_t)mod, "sceNetSocketClose", (void **)&p_sockclose) != 0 ||
        !p_socket || !p_setsockopt || !p_sendto || !p_sockclose) {
        p_sendto = NULL;
        return 0;
    }
    return 1;
}

static void of_network_close(void) {
    if (g_sock >= 0 && p_sockclose) p_sockclose(g_sock);
    g_sock = -1;
}

static int of_network_open(void) {
    if (g_sock >= 0) return 1;
    if (!of_resolve_net()) return 0;
    int32_t s = p_socket("onefamily_audio_tap", OF_NET_AF_INET, OF_NET_SOCK_DGRAM, 0);
    if (s < 0) return 0;
    int32_t nbio = 1;
    (void)p_setsockopt(s, OF_NET_SOL_SOCKET, OF_NET_SO_NBIO, &nbio, sizeof(nbio));
    g_sock = s;
    g_logged_socket_error = 0;
    return 1;
}

static void *of_worker(void *arg) {
    (void)arg;
    static uint8_t pkt[sizeof(of_audio_header) + OF_FRAME_FRAMES * 4u];
    of_sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_len = (uint8_t)sizeof(dst);
    dst.sin_family = OF_NET_AF_INET;
    dst.sin_port = __builtin_bswap16(OF_AUDIO_PORT);
    dst.sin_addr = __builtin_bswap32(0x7F000001u);

    uint64_t next_marker_check = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        uint64_t now = sceKernelGetProcessTime();
        int marker = __atomic_load_n(&g_marker, __ATOMIC_RELAXED);
        if (now >= next_marker_check) {
            next_marker_check = now + 250000ULL;
            marker = of_marker_exists();
        }
        if (marker != __atomic_load_n(&g_marker, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_marker, marker, __ATOMIC_RELEASE);
            if (marker != g_logged_marker) {
                g_logged_marker = marker;
                of_log("audio: marker=%d\n", marker);
            }
            if (!marker) of_network_close();
        }

        int sent_any = 0;
        if (marker) {
            if (of_network_open()) {
                for (int i = 0; i < OF_MAX_SOURCES; i++) {
                    of_source *s = &g_sources[i];
                    int32_t h = __atomic_load_n(&s->handle, __ATOMIC_ACQUIRE);
                    if (h <= 0) continue;
                    for (int burst = 0; burst < 4; burst++) {
                        uint32_t head = __atomic_load_n(&s->head, __ATOMIC_ACQUIRE);
                        uint32_t tail = __atomic_load_n(&s->tail, __ATOMIC_RELAXED);
                        if (head - tail < OF_FRAME_FRAMES) break;
                        of_audio_header *hdr = (of_audio_header *)pkt;
                        hdr->magic = OF_PACKET_MAGIC;
                        hdr->version = OF_PACKET_VERSION;
                        hdr->frames = OF_FRAME_FRAMES;
                        hdr->user_id = s->user_id;
                        hdr->seq = ++s->seq;
                        hdr->flags = 0;
                        int16_t *out = (int16_t *)(pkt + sizeof(*hdr));
                        uint32_t at = tail & OF_FIFO_MASK;
                        uint32_t first = OF_FIFO_FRAMES - at;
                        if (first > OF_FRAME_FRAMES) first = OF_FRAME_FRAMES;
                        memcpy(out, &s->pcm[at * 2u], (size_t)first * 4u);
                        if (OF_FRAME_FRAMES > first) {
                            memcpy(out + first * 2u, &s->pcm[0], (size_t)(OF_FRAME_FRAMES - first) * 4u);
                        }
                        int len = (int)(sizeof(*hdr) + OF_FRAME_FRAMES * 4u);
                        int sr = p_sendto(g_sock, pkt, (size_t)len, 0, &dst, (uint32_t)sizeof(dst));
                        __atomic_store_n(&s->tail, tail + OF_FRAME_FRAMES, __ATOMIC_RELEASE);
                        if (sr != len) {
                            if (!g_logged_socket_error) {
                                g_logged_socket_error = 1;
                                of_log("audio: UDP send failed rc=%d\n", sr);
                            }
                            break;
                        }
                        sent_any = 1;
                    }
                }
            }
        }
        if (!sent_any) sceKernelUsleep(2000u);
    }
    of_network_close();
    return NULL;
}

static void of_ensure_worker(void) {
    if (__atomic_load_n(&g_worker_started, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
    if (scePthreadCreate(&g_worker, NULL, of_worker, NULL, "of_audio") != 0) {
        __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&g_worker_started, 1, __ATOMIC_RELEASE);
}

/* ---- SceAudioOut hooks ---- */

static Detour d_open, d_close, d_output, d_outputs;
static int8_t orig_open[16], orig_close[16], orig_output[16], orig_outputs[16];
static size_t len_open, len_close, len_output, len_outputs;
static int active_open, active_close, active_output, active_outputs;

static int32_t hook_audio_open(int32_t user_id, int32_t type, int32_t index, uint32_t len, uint32_t freq, uint32_t param) {
    audio_open_fn orig = (audio_open_fn)d_open.StubPtr;
    int32_t h = orig(user_id, type, index, len, freq, param);
    if (h > 0 && type == OF_PADSPK_PORT) {
        of_source *s = of_register_source(h, user_id, len, freq, param);
        of_log("audio: open h=%d type=%d grain=%u freq=%u fmt=%u tapped=%d\n",
               h, type, len, freq, param & 0xFFu, s != NULL);
        if (s) of_ensure_worker();
    }
    return h;
}

static int32_t hook_audio_close(int32_t handle) {
    audio_close_fn orig = (audio_close_fn)d_close.StubPtr;
    int32_t rc = orig(handle);
    of_source *s = of_find_source(handle);
    if (s) {
        of_unregister_source(s);
        of_log("audio: close h=%d dropped=%u\n", handle, s->dropped);
    }
    return rc;
}

static int32_t hook_audio_output(int32_t handle, const void *ptr) {
    audio_out_fn orig = (audio_out_fn)d_output.StubPtr;
    of_source *s = of_find_source(handle);
    if (s && ptr) of_push_source(s, ptr);
    return orig(handle, ptr);
}

static int32_t hook_audio_outputs(OrbisAudioOutOutputParam *param, uint32_t num) {
    audio_outs_fn orig = (audio_outs_fn)d_outputs.StubPtr;
    if (param && num <= 32u) {
        for (uint32_t i = 0; i < num; i++) {
            of_source *s = of_find_source(param[i].handle);
            if (s && param[i].pointer) of_push_source(s, param[i].pointer);
        }
    }
    return orig(param, num);
}

/* ---- Hooking (GoldHEN x32 detours with RIP-relative relocation) ---- */

static int of_find_symbol(const char *name, void **out) {
    OrbisKernelModule list[256];
    size_t count = 0;
    *out = NULL;
    if (orbis_syscall(592, list, (size_t)256, &count) != 0 || count == 0) {
        if (sceKernelGetModuleList(list, 256, &count) != 0 || count == 0) return 0;
    }
    if (count > 256) count = 256;
    for (size_t i = 0; i < count; i++) {
        void *addr = NULL;
        if (sceKernelDlsym(list[i], name, &addr) == 0 && addr) {
            *out = addr;
            return 1;
        }
        addr = NULL;
        if (sys_dynlib_dlsym((int)list[i], name, &addr) == 0 && addr) {
            *out = addr;
            return 1;
        }
    }
    return 0;
}

static const uint8_t *of_follow_jumps(const uint8_t *fn) {
    for (int i = 0; i < 4 && fn[0] == 0xE9; i++) {
        int32_t rel;
        memcpy(&rel, fn + 1, sizeof(rel));
        fn += 5 + (intptr_t)rel;
    }
    return fn;
}

static int of_rel32_reaches(uint64_t at, uint64_t target) {
    int64_t d = (int64_t)(target - (at + 5u));
    return d >= INT32_MIN && d <= INT32_MAX;
}

static int of_install_hook(const char *name, void *target, void *hook, Detour *d, int8_t *orig, size_t *orig_len) {
    if (!target) return 0;
    const uint8_t *fn = of_follow_jumps((const uint8_t *)target);
    target = (void *)(uintptr_t)fn;

    size_t off = 0;
    int has_rip_rel = 0;
    size_t rip_disp_off = 0, rip_insn_end = 0;
    uint64_t rip_abs = 0;
    uint64_t tail_e9_target = 0;
    size_t tail_e9_off = 0;
    int has_tail_e9 = 0;

    while (off < 5) {
        hde64s hs;
        memset(&hs, 0, sizeof(hs));
        unsigned len = hde64_disasm((void *)(fn + off), &hs);
        if ((hs.flags & F_ERROR) || len == 0) {
            of_log("hook: skip %s disasm\n", name);
            return 0;
        }
        if (hs.opcode == 0xE9 && len == 5 && off + len >= 5) {
            int32_t rel;
            memcpy(&rel, fn + off + 1, sizeof(rel));
            has_tail_e9 = 1;
            tail_e9_off = off;
            tail_e9_target = (uint64_t)(uintptr_t)(fn + off + 5) + (int64_t)rel;
            off += len;
            break;
        }
        if ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5 &&
            (hs.flags & F_DISP32) && !has_rip_rel) {
            unsigned imm = (hs.flags & F_IMM64) ? 8u : (hs.flags & F_IMM32) ? 4u :
                           (hs.flags & F_IMM16) ? 2u : (hs.flags & F_IMM8) ? 1u : 0u;
            if (len >= 4u + imm) {
                has_rip_rel = 1;
                rip_disp_off = off + (len - 4u - imm);
                rip_insn_end = off + len;
                rip_abs = (uint64_t)(uintptr_t)(fn + off + len) + (int64_t)(int32_t)hs.disp.disp32;
                off += len;
                continue;
            }
        }
        if ((hs.flags & F_RELATIVE) || ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5)) {
            of_log("hook: skip %s rel_insn op=%02x\n", name, (unsigned)hs.opcode);
            return 0;
        }
        off += len;
    }
    if (off > 16u) {
        of_log("hook: skip %s prologue=%zu\n", name, off);
        return 0;
    }
    memcpy(orig, fn, off);
    *orig_len = off;

    void *near_stub = NULL;
    if (has_rip_rel) {
        near_stub = malloc(off + 14u);
        if (!near_stub) return 0;
        int64_t new_disp = (int64_t)(rip_abs - ((uint64_t)(uintptr_t)near_stub + rip_insn_end));
        if (new_disp < INT32_MIN || new_disp > INT32_MAX) {
            free(near_stub);
            of_log("hook: skip %s rip range\n", name);
            return 0;
        }
        memcpy(near_stub, fn, off);
        int32_t d32 = (int32_t)new_disp;
        memcpy((uint8_t *)near_stub + rip_disp_off, &d32, sizeof(d32));
        uint8_t j64[14] = { 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        uint64_t resume = (uint64_t)(uintptr_t)(fn + off);
        memcpy(j64 + 6, &resume, sizeof(resume));
        memcpy((uint8_t *)near_stub + off, j64, sizeof(j64));
        sceKernelMprotect(near_stub, off + 14u, VM_PROT_ALL);
    }

    Detour_Construct(d, DetourMode_x32);
    if (!Detour_DetourFunction(d, (uint64_t)(uintptr_t)target, hook)) {
        if (near_stub) free(near_stub);
        of_log("hook: skip %s detour32\n", name);
        return 0;
    }
    if (!of_rel32_reaches((uint64_t)(uintptr_t)d->FunctionPtr, (uint64_t)(uintptr_t)d->TrampolinePtr)) {
        sceKernelMprotect(d->FunctionPtr, *orig_len, VM_PROT_ALL);
        memcpy(d->FunctionPtr, orig, *orig_len);
        sceKernelMunmap(d->StubPtr, d->StubSize);
        free(d->TrampolinePtr);
        if (near_stub) free(near_stub);
        of_log("hook: skip %s trampoline range\n", name);
        return 0;
    }
    if (near_stub) {
        sceKernelMunmap(d->StubPtr, d->StubSize);
        d->StubPtr = near_stub;
    } else if (has_tail_e9 && d->StubPtr && tail_e9_off + 14u <= d->StubSize) {
        uint8_t j64[14] = { 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        memcpy(j64 + 6, &tail_e9_target, sizeof(tail_e9_target));
        sceKernelMprotect(d->StubPtr, d->StubSize, VM_PROT_ALL);
        memcpy((uint8_t *)d->StubPtr + tail_e9_off, j64, sizeof(j64));
    }
    return 1;
}

static int of_install_all(void) {
    void *fn = NULL;
    if (of_find_symbol("sceAudioOutOpen", &fn))
        active_open = of_install_hook("sceAudioOutOpen", fn, (void *)hook_audio_open, &d_open, orig_open, &len_open);
    if (of_find_symbol("sceAudioOutClose", &fn))
        active_close = of_install_hook("sceAudioOutClose", fn, (void *)hook_audio_close, &d_close, orig_close, &len_close);
    if (of_find_symbol("sceAudioOutOutput", &fn))
        active_output = of_install_hook("sceAudioOutOutput", fn, (void *)hook_audio_output, &d_output, orig_output, &len_output);
    if (of_find_symbol("sceAudioOutOutputs", &fn))
        active_outputs = of_install_hook("sceAudioOutOutputs", fn, (void *)hook_audio_outputs, &d_outputs, orig_outputs, &len_outputs);
    of_log("load: hooks open=%d close=%d output=%d outputs=%d\n",
           active_open, active_close, active_output, active_outputs);
    return active_open && active_output;
}

static void of_remove_hook(Detour *d, int active, int8_t *orig, size_t len) {
    if (!active || !d->FunctionPtr || !len) return;
    sceKernelMprotect(d->FunctionPtr, len, VM_PROT_ALL);
    memcpy(d->FunctionPtr, orig, len);
    if (d->StubPtr) sceKernelMunmap(d->StubPtr, d->StubSize);
}

static int of_game_title(void) {
    struct proc_info pi;
    memset(&pi, 0, sizeof(pi));
    if (sys_sdk_proc_info(&pi) != 0) return 0;
    const char *t = pi.titleid;
    if (strlen(t) != 9) return 0;
    for (int i = 0; i < 4; i++) if (t[i] < 'A' || t[i] > 'Z') return 0;
    for (int i = 4; i < 9; i++) if (t[i] < '0' || t[i] > '9') return 0;
    if (strncmp(t, "NPXS", 4) == 0) return 0;
    return 1;
}

OF_ATTR_PUBLIC int32_t plugin_load(int32_t argc, const char *argv[]) {
    (void)argc; (void)argv;
    static int loaded = 0;
    if (loaded) return 0;
    loaded = 1;
    if (!of_game_title()) return 0;
    of_log("load: plugin starting\n");
    (void)g_pluginName;
    (void)g_pluginVersion;
    of_install_all();
    return 0;
}

OF_ATTR_PUBLIC int32_t plugin_unload(int32_t argc, const char *argv[]) {
    (void)argc; (void)argv;
    if (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
        if (__atomic_load_n(&g_worker_started, __ATOMIC_ACQUIRE)) {
            scePthreadJoin(g_worker, NULL);
            __atomic_store_n(&g_worker_started, 0, __ATOMIC_RELEASE);
        }
    }
    of_remove_hook(&d_outputs, active_outputs, orig_outputs, len_outputs);
    of_remove_hook(&d_output, active_output, orig_output, len_output);
    of_remove_hook(&d_close, active_close, orig_close, len_close);
    of_remove_hook(&d_open, active_open, orig_open, len_open);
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
