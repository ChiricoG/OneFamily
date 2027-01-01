// Linux host test for the INI parser of the daemon and the stick deadzone.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../daemon/src/config.c"
#include "translator.h"

DaemonConfig g_daemon_config;
static const char *ini;     // NULL = no file
static int refreshed;
void daemon_log(int l, const char *f, ...) {}
void bt_driver_refresh_settings(void) { refreshed++; }
int daemon_sys_open(const char *p, int flags, int mode) { return ini ? 5 : -1; }
int daemon_sys_close(int fd) { return 0; }
int daemon_sys_read(int fd, void *b, size_t n) { size_t l = strlen(ini); if (l > n) l = n; memcpy(b, ini, l); return (int)l; }

int main(void) {
    DaemonConfig c;
    memset(&c, 0xFF, sizeof c);
    ini = ""; daemon_config_load(&c);                       // empty at the first start: defaults
    assert(c.dualsense_bt_mode == 1 && c.stick_deadzone == 15 && g_config.multi_usb == 1 && c.dualsense_game_audio == 0 && c.dualsense_pairing_fix == 1 && c.dualsense_reconnect_fix == 1 && c.dualsense_vibration == 100 && c.dualsense_usb_pair == 1);

    ini = "[DualSense]\r\ndualsense_bt_mode = 0\r\nguide_action = share # comment\n trigger_threshold=0\nstick_deadzone = 300 ; x";
    daemon_config_load(&c);
    assert(c.dualsense_bt_mode == 0 && c.guide_action == CONFIG_GUIDE_SHARE && c.trigger_threshold == 1 && c.stick_deadzone == 127);

    ini = "[DualSense]\ndualsense_bt_mode = 2\n"; DaemonConfig old; daemon_config_load(&old); assert(old.dualsense_bt_mode == 1 && !g_config.dualsense_edge); ini = "[General]\ndualsense_edge = 1\n"; daemon_config_load(&old); assert(g_config.dualsense_edge == 1); // "Experimental" of older versions
    ini = "dualsense_vibration = 50\n"; daemon_config_load(&old); assert(old.dualsense_vibration == 50); ini = "dualsense_vibration = 900\n"; daemon_config_load(&old); assert(old.dualsense_vibration == 100);
    ini = "dualsense_vibration = -1\n"; daemon_config_check_reload(&old); assert(old.dualsense_vibration == 0 && refreshed == 1); refreshed = 0; daemon_config_check_reload(&old); assert(!refreshed);
    ini = "[DualSense]\ndualsense_game_audio = 1\n[Advanced]\ndualsense_pairing_fix = 0\ndualsense_reconnect_fix = 0\ndualsense_usb_pair = 0\n"; DaemonConfig o; daemon_config_load(&o);
    assert(o.dualsense_game_audio == 1 && o.dualsense_pairing_fix == 0 && o.dualsense_reconnect_fix == 0 && o.dualsense_usb_pair == 0); g_config = c;

    ini = "stick_deadzone = 99999999999999999999\nback_button_action = -99999999999\n"; daemon_config_load(&old); assert(old.stick_deadzone == 127); g_config = c; // no overflow

    // The app is rewriting the file: nothing changes, Safe Mode stays on
    ini = ""; daemon_config_check_reload(&c);
    assert(c.dualsense_bt_mode == 0 && g_config.dualsense_bt_mode == 0 && refreshed == 0);
    ini = NULL; daemon_config_check_reload(&c);             // file deleted: defaults
    assert(c.dualsense_bt_mode == 1 && g_config.guide_action == CONFIG_GUIDE_NONE && refreshed == 1);

    // Deadzone: monotonic, never on the opposite side, full range, for every setting
    for (int dz = 0; dz < 256; dz++) {
        int last = 0;
        for (int v = 0; v < 256; v++) {
            int out = translator_apply_deadzone((uint8_t)v, (uint8_t)dz);
            assert(out >= last && (v <= 128 ? out <= 128 : out >= 128));
            last = out;
        }
        if (dz < 127) assert(translator_apply_deadzone(0, dz) <= 1 && translator_apply_deadzone(255, dz) == 255);
    }
    puts("config_test: OK");
    return 0;
}
