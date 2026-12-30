#ifndef PLUGIN_HOOK_H
#define PLUGIN_HOOK_H

// Hooks for the OneFamily GoldHEN plugins. Include it after of_log().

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

#endif
