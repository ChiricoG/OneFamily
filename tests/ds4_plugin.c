// Linux host test for the GoldHEN plugin of the original DualShock 4: the real plugin with the real hook code on
// simulated ScePad functions, and the settings file shared with the app. See tests/README.md.
#include "../plugin/onefamily_dualshock4.c"
#include <assert.h>
#include <sys/mman.h>
#undef assert
#define assert(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

/* ---- The console ---- */
static char s_config[OF_DS4_MAX_FILE], s_status[4096], s_log[8192];
static int s_reading, s_has_status = 1, s_pad_loaded = 1;
static size_t s_at;
static const char *s_title = "CUSA00419";
int32_t sceKernelOpen(const char *p, int32_t flags, OrbisKernelMode mode) {
    s_at = 0;
    if (strcmp(p, OF_LOG_FILE) == 0) { if (flags & O_TRUNC) s_log[0] = 0; return 3; }
    if (strcmp(p, OF_DS4_FILE) == 0 && s_config[0]) return s_reading = 4;
    if (strcmp(p, OF_STATUS_FILE) == 0 && s_has_status) return s_reading = 5;
    return -1;
}
size_t sceKernelRead(int fd, void *b, size_t n) {
    const char *text = (fd == 4 ? s_config : s_status) + s_at;
    if (n > 100) n = 100;               // in pieces
    if (n > strlen(text)) n = strlen(text);
    memcpy(b, text, n); s_at += n;
    return n;
}
size_t sceKernelWrite(int fd, const void *b, size_t n) { strncat(s_log, b, n); return n; }
int32_t sceKernelClose(int32_t fd) { return 0; }
int32_t sceKernelUsleep(uint32_t us) { return 0; }
int32_t sceKernelMprotect(const void *a, size_t n, int32_t prot) {
    uintptr_t from = (uintptr_t)a & ~4095ul;
    return mprotect((void *)from, ((uintptr_t)a + n + 4095 & ~4095ul) - from, PROT_READ | PROT_WRITE | PROT_EXEC);
}
int sceKernelMmap(void *a, size_t n, int p, int f, int fd, off_t o, void **out) {
    *out = mmap(NULL, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return *out == MAP_FAILED ? -1 : 0;
}
int32_t sceKernelMunmap(void *a, size_t n) { return munmap((void *)((uintptr_t)a & ~4095ul), n); }
int32_t scePthreadCreate(OrbisPthread *t, const OrbisPthreadAttr *a, void *(*f)(void *), void *arg, const char *name) { return 0; }
int32_t scePthreadJoin(OrbisPthread t, void **r) { return 0; }
OrbisPthread scePthreadSelf(void) { return (OrbisPthread)1; }
int sys_sdk_proc_info(struct proc_info *i) { strcpy(i->titleid, s_title); return 0; }
int32_t sceKernelGetModuleList(OrbisKernelModule *l, size_t n, size_t *count) { l[0] = 1; *count = 1; return 0; }
int orbis_syscall(int n, ...) { return -1; }
int sys_dynlib_dlsym(int32_t m, const char *name, void *out) { return -1; }

/* ---- libScePad ---- */
#define PAD __attribute__((noinline, noclone, aligned(64)))
static OrbisPadData s_pad[16];
static OrbisPadVibeParam s_vibe[16];
static int s_nested;                    // scePadRead uses scePadReadState inside
PAD int scePadOpen(int user, int type, int index, void *p) { volatile int h = 1 + (user & 7); return h; }
PAD int scePadOpenExt(int user, int type, int index, OrbisPadExtParam *p) { volatile int h = 1 + (user & 7) + 0; return h ? h : -1; }
PAD int scePadGetHandle(int user, unsigned type, unsigned index) { volatile int h = user & 7; return h + 1; }
PAD int scePadClose(int h) { volatile int ok = h; return ok ? 0 : 0; }
PAD int scePadReadState(int h, OrbisPadData *d) { volatile int at = h; *d = s_pad[at]; return 0; }
PAD int scePadRead(int h, OrbisPadData *d, int count) {
    volatile int n = count < 2 ? count : 2;
    if (s_nested) { ((int (*volatile)(int, OrbisPadData *))scePadReadState)(h, d); return 1; }
    for (int i = 0; i < n; i++) d[i] = s_pad[h];
    return n;
}
PAD int scePadSetVibration(int h, const OrbisPadVibeParam *v) { volatile int at = h; s_vibe[at] = *v; return 0; }
int32_t sceKernelDlsym(int32_t m, const char *name, void **out) {
    static const struct { const char *name; void *fn; } all[] = { { "scePadOpen", scePadOpen }, { "scePadOpenExt", scePadOpenExt },
        { "scePadGetHandle", scePadGetHandle }, { "scePadClose", scePadClose }, { "scePadRead", scePadRead },
        { "scePadReadState", scePadReadState }, { "scePadSetVibration", scePadSetVibration } };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (s_pad_loaded && !strcmp(all[i].name, name)) { *out = all[i].fn; return 0; }
    return -1;
}

/* ---- Tests ---- */
enum { CROSS = ORBIS_PAD_BUTTON_CROSS, CIRCLE = ORBIS_PAD_BUTTON_CIRCLE, L1 = ORBIS_PAD_BUTTON_L1, L2 = ORBIS_PAD_BUTTON_L2,
       R2 = ORBIS_PAD_BUTTON_R2, UP = ORBIS_PAD_BUTTON_UP };
static OrbisPadData pad(uint32_t buttons, int l2, int r2) {
    OrbisPadData d;
    memset(&d, 0, sizeof(d));
    d.buttons = buttons; d.analogButtons.l2 = l2; d.analogButtons.r2 = r2; d.connected = 1;
    d.leftStick.x = d.leftStick.y = d.rightStick.x = d.rightStick.y = 128;
    return d;
}
static void parse(OfDs4Config *c, const char *text) { static char copy[OF_DS4_MAX_FILE]; strcpy(copy, text); of_ds4_parse(c, copy); }
static OrbisPadData applied(const OfDs4Settings *s, OrbisPadData d) { of_ds4_apply(s, &d); return d; }

static void test_settings(void) {
    OfDs4Config c, again;
    parse(&c, ""); assert(!c.enabled && c.count == 1);
    // Without changes a game gets exactly what the controller sent
    for (int v = 0; v < 256; v++) {
        OrbisPadData d = pad(v * 0x01010101u & 0x7FFFFFFF, v, 255 - v);
        d.buttons = (d.buttons & ~(L2 | R2)) | (v ? L2 : 0) | (v < 255 ? R2 : 0);
        d.leftStick.x = v; d.rightStick.y = 255 - v; d.touch.fingers = 1;
        OrbisPadData same = applied(&c.s[0], d);
        assert(memcmp(&same, &d, sizeof(d)) == 0);
    }
    parse(&c, "enabled = 1\r\n[all]\r\n r2 = none \r\nleft_deadzone = 12\n# comment\nunknown = 3\n[0x10000002]\ncross = circle\ncircle = cross\nvibration = 35\nr2_deadzone=400\nl1 = nothing\n[0x0]\nl1 = none\n[0x10000002]\ncross = l2\n");
    assert(c.enabled && c.count == 2 && c.s[0].left == 12 && c.s[0].to[of_ds4_button("r2")] == 0 && c.s[0].to[of_ds4_button("l1")] == L1);
    assert(!of_ds4_own(&c, 0x10000001) && of_ds4_own(&c, 0x10000002)->to[0] == L2 && of_ds4_own(&c, 0x10000002)->vibration == 100);

    // A broken R2 is off, digital and analog, and the rest stays
    OrbisPadData d = applied(&c.s[0], pad(R2 | CROSS | 1, 0, 200)); assert(d.buttons == (CROSS | 1) && d.analogButtons.r2 == 0);
    // Analog value: it follows the button, a digital button is fully pressed
    parse(&c, "[all]\nl2 = r2\nr2 = l1\nl1 = l2\n");
    d = applied(&c.s[0], pad(L2, 90, 0)); assert(d.buttons == R2 && d.analogButtons.l2 == 0 && d.analogButtons.r2 == 90);
    d = applied(&c.s[0], pad(L1 | R2, 0, 30)); assert(d.buttons == (L2 | L1) && d.analogButtons.l2 == 255 && d.analogButtons.r2 == 0);
    // Two buttons on one, a swap, a PS4 menu
    parse(&c, "[all]\ncross = circle\ncircle = cross\nup = circle\n");
    assert(applied(&c.s[0], pad(CROSS, 0, 0)).buttons == CIRCLE && applied(&c.s[0], pad(UP | CIRCLE, 0, 0)).buttons == (CIRCLE | CROSS));
    assert(applied(&c.s[0], pad(0x80000000u | CROSS, 0, 0)).buttons == (0x80000000u | CROSS));

    // Deadzones: nothing in the middle, everything at the end, never back
    for (int p = 0; p <= 90; p++) {
        int last = -1, last_trigger = -1;
        for (int v = 0; v < 256; v++) {
            int s = of_ds4_stick(v, p), t = of_ds4_trigger(v, p);
            assert(s >= last && t >= last_trigger); last = s; last_trigger = t;
            if (abs(v - 128) <= 127 * p / 100) assert(s == 128);
            if (p > 0 && v <= 255 * p / 100) assert(t == 0); else assert(v == 0 || t > 0);
        }
        assert(of_ds4_stick(0, p) == 0 && last == 255 && last_trigger == 255);
    }
    parse(&c, "[all]\nr2_deadzone = 20\n");
    d = applied(&c.s[0], pad(R2, 0, 40)); assert(d.buttons == 0 && d.analogButtons.r2 == 0);
    d = applied(&c.s[0], pad(R2, 0, 255)); assert(d.buttons == R2 && d.analogButtons.r2 == 255);

    // Users: the first change copies "all users", they can go back, and the file keeps everything
    parse(&c, "enabled = 1\n[all]\nleft_deadzone = 5\n");
    for (int u = 1; u < OF_DS4_MAX; u++) {
        OfDs4Settings *s = of_ds4_add(&c, 0x10000000 + u); assert(s && s->left == 5);
        s->right = s->l2 = s->r2 = 50; s->vibration = 0;
        for (int b = 0; b < OF_DS4_BUTTONS; b++) s->to[b] = OF_DS4_NAMES[(b + u) % OF_DS4_BUTTONS].bit;
    }
    assert(!of_ds4_add(&c, 0x20000000) && of_ds4_add(&c, 0) == &c.s[0]);
    char text[OF_DS4_MAX_FILE];
    assert(of_ds4_print(&c, text, sizeof(text)) > 0 && of_ds4_print(&c, text, 500) == 0);
    of_ds4_print(&c, text, sizeof(text)); parse(&again, text); assert(memcmp(&c, &again, sizeof(c)) == 0);
    of_ds4_remove(&c, 0x10000003); assert(c.count == OF_DS4_MAX - 1 && !of_ds4_own(&c, 0x10000003) && of_ds4_own(&c, 0x10000010));
}

#define ALICE 0x10000001
#define BOB   0x10000002
static OrbisPadData read_one(int h) { OrbisPadData d; assert(scePadReadState(h, &d) == 0); return d; }

static void test_hooks(void) {
    strcpy(s_config, "enabled = 1\n[all]\nr2 = none\n[0x10000002]\ncross = circle\ncircle = cross\nvibration = 50\n");
    strcpy(s_status, "format = 2\n[pad]\nslot = 0\nplayer = 0\nuser_id = 0x00000000\nend = 1\n");
    for (int i = 0; i < 16; i++) s_pad[i] = pad(CROSS | R2, 0, 255);

    // libScePad is not there at the start, the worker finds it later
    s_pad_loaded = 0; assert(plugin_load(0, NULL) == 0 && g_hooks_missing);
    s_pad_loaded = 1; assert(of_install_all());
    printf("%s", s_log); for (int i = 0; i < H_COUNT; i++) assert(g_active[i]);
    int a = scePadOpen(ALICE, 0, 0, NULL), b = scePadGetHandle(BOB, 0, 0); assert(a == 2 && b == 3);
    assert(read_one(a).buttons == CROSS && read_one(a).analogButtons.r2 == 0);          // all users
    assert(read_one(b).buttons == (CIRCLE | R2) && read_one(b).analogButtons.r2 == 255); // own settings
    OrbisPadData many[4]; assert(scePadRead(b, many, 4) == 2 && many[0].buttons == (CIRCLE | R2) && many[1].buttons == (CIRCLE | R2));
    // One function inside the other: changed once, not swapped back
    s_nested = 1; assert(scePadRead(b, many, 4) == 1 && many[0].buttons == (CIRCLE | R2)); s_nested = 0;
    assert(read_one(b).buttons == (CIRCLE | R2));
    OrbisPadVibeParam v = { 200, 100 }; scePadSetVibration(b, &v); assert(s_vibe[b].lgMotor == 100 && s_vibe[b].smMotor == 50);
    scePadSetVibration(a, &v); assert(s_vibe[a].lgMotor == 200 && v.lgMotor == 200);
    // A handle that nobody opened, a remote control, a closed one: nothing changes
    assert(read_one(5).buttons == (CROSS | R2)); int r = scePadOpen(0xFF, 16, 0, NULL); assert(read_one(r).buttons == (CROSS | R2));
    scePadClose(a); assert(read_one(a).buttons == (CROSS | R2)); assert(scePadOpenExt(ALICE, 0, 0, NULL) == a && read_one(a).buttons == CROSS);

    // Bob now plays with a controller of OneFamily, which has its own settings. While the payload writes, nothing changes
    strcpy(s_status, "format = 2\n[pad]\nslot = 1\nplayer = 1\nuser_id = 0x10000002\n"); assert(!of_load_settings());
    strcat(s_status, "user = Bob\nend = 1\n"); assert(of_load_settings());
    assert(read_one(b).buttons == (CROSS | R2) && read_one(a).buttons == CROSS);
    // An older payload does not tell the users: leave all the controllers alone
    strcpy(s_status, "format = 2\n[pad]\nslot = 1\nplayer = 1\nuser = Bob\nend = 1\n"); assert(of_load_settings());
    assert(read_one(a).buttons == (CROSS | R2));
    s_has_status = 0; assert(of_load_settings() && read_one(a).buttons == CROSS && read_one(b).buttons == (CIRCLE | R2));
    assert(!of_load_settings());
    strcpy(s_config, "enabled = 0\n[all]\nr2 = none\n"); assert(of_load_settings() && read_one(a).buttons == (CROSS | R2));
    // Many opens do not fill the list
    for (int i = 0; i < 100; i++) { scePadOpen(ALICE, 0, 0, NULL); scePadOpen(ALICE + i % 8, 0, 0, NULL); }
    int used = 0; for (int i = 0; i < OF_MAX_HANDLES; i++) used += g_handles[i].used != 0;
    assert(used <= 8);

    // Another plugin is already there: hands off. Then everything goes back
    s_log[0] = 0; of_install_all(); assert(strstr(s_log, "belongs to another plugin"));
    plugin_unload(0, NULL); strcpy(s_config, "enabled = 1\n[all]\ncross = none\n"); of_load_settings();
    assert(read_one(a).buttons == (CROSS | R2) && scePadRead(b, many, 4) == 2 && many[0].buttons == (CROSS | R2));
}

static int start_as(const char *title, const char *config) {
    s_title = title; strcpy(s_config, config); s_log[0] = 0;
    plugin_load(0, NULL);
    int hooked = 0;
    for (int i = 0; i < H_COUNT; i++) hooked += g_active[i];
    return hooked;
}

int main(int argc, char **argv) {
    // The plugin starts once in each process
    if (argc > 1) return start_as(argv[1], argv[2]);
    test_settings();
    test_hooks();
    char cmd[512];
    static const struct { const char *title, *config; int hooks; } starts[] = {
        { "CUSA00419", "enabled = 1\n", H_COUNT }, { "CUSA00419", "enabled = 0\n", 0 }, { "CUSA00419", "", 0 },
        { "XBOX00001", "enabled = 1\n", 0 }, { "NPXS20001", "enabled = 1\n", 0 } };
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        snprintf(cmd, sizeof(cmd), "'%s' '%s' '%s'", argv[0], starts[i].title, starts[i].config);
        int rc = system(cmd); assert(rc >> 8 == starts[i].hooks && (rc & 255) == 0);
    }
    puts("ds4_plugin: OK");
    return 0;
}
