#ifndef KBM_H
#define KBM_H

#include <stdbool.h>
#include <stdint.h>
#include <libusb.h>

// USB mouse and keyboard as one virtual DualShock 4. Off until the user turns it on in the Companion App.
// The settings and the conversion are in include/onefamily_kbm.h.

typedef struct {
    bool keyboard, mouse;       // connected, also while the PS4 uses them
    bool ready;                 // OneFamily reads them
    bool failed;                // turned on, but the PS4 did not give them
    int slot;                   // virtual pad, -1 = nobody pressed a key yet
    bool paused, driving;
} KbmAppState;

void kbm_init(int usbd_module);
void kbm_reload(void);          // the settings changed
void kbm_poll(void);            // main loop, after usb_driver_poll_step()
void kbm_shutdown(void);

bool kbm_in_use(void);          // a virtual pad depends on them: the main loop must be fast
bool kbm_uses_device(libusb_device *dev);
void kbm_app_state(KbmAppState *state);

// "Press the key you want" of the Companion App: the answer goes to app_link_answer()
void kbm_learn(int id);
void kbm_learn_cancel(void);

#endif // KBM_H
