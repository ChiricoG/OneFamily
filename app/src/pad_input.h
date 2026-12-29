#pragma once

#include <stdlib.h>
#include <orbis/Pad.h>

// Turns the state of up to 4 controllers into commands for the app: which buttons were just pressed, by whom.
// No system calls here, so tests/app_input.cpp can drive it on Linux.

static const uint32_t PAD_VERTICAL = ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN;
static const uint32_t PAD_HORIZONTAL = ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
static const uint32_t PAD_INTERCEPTED = 0x80000000; // a PS4 menu is open and owns the controller

struct PadSample {
    bool connected;
    uint32_t buttons;   // everything pressed since the last frame, also very short taps
    OrbisPadData data;  // newest state
};

class PadInput {
public:
    uint32_t pressed;   // real buttons that went down in this frame, on any controller
    uint32_t nav;       // the same plus the left stick as a D-pad
    uint32_t held;
    int activeSlot;     // controller that was used last
    bool slotChanged;   // another controller was used in this frame

    PadInput() : pressed(0), nav(0), held(0), activeSlot(0), slotChanged(false), stickNav(0), stickWait(true), repeatFrames(0) {
        for (int i = 0; i < 4; i++) slots[i] = Slot();
    }

    void update(const PadSample in[4], bool stickNavigation) {
        pressed = held = 0;
        int previous = activeSlot, used = -1;
        for (int i = 0; i < 4; i++) {
            Slot& s = slots[i];
            uint32_t now = in[i].buttons;
            // A button that is already down when the app starts, the controller connects or a PS4 menu closes
            // is not a command: it counts again after its release.
            if (!in[i].connected || (now & PAD_INTERCEPTED)) {
                s.ignored = ~0u;
                now = 0;
            } else {
                s.ignored &= now;
                now &= ~s.ignored;
            }
            uint32_t edge = now & ~s.held;
            bool moved = in[i].connected && is_moved(in[i].data, s.moved);
            if (edge || (moved && !s.moved)) {
                if (used < 0) used = i;
            }
            s.moved = moved;
            s.held = now;

            // One direction axis at a time: a diagonal must not change a value on the way to another row
            if (!(now & s.axis)) s.axis = (now & PAD_VERTICAL) ? PAD_VERTICAL : (now & PAD_HORIZONTAL) ? PAD_HORIZONTAL : 0;
            if (s.axis) edge &= ~((PAD_VERTICAL | PAD_HORIZONTAL) & ~s.axis);

            pressed |= edge;
            held |= now;
        }
        if (used >= 0) activeSlot = used;
        for (int i = 0; i < 4 && !in[activeSlot].connected; i++) {
            if (in[i].connected) activeSlot = i;
        }
        slotChanged = activeSlot != previous;
        nav = pressed | update_stick(in[activeSlot], stickNavigation, slotChanged);
    }

private:
    struct Slot {
        uint32_t held, ignored, axis;
        bool moved;
        Slot() : held(0), ignored(~0u), axis(0), moved(false) {}
    };
    Slot slots[4];
    uint32_t stickNav;
    bool stickWait;     // do nothing until the stick is back in the middle
    int repeatFrames;

    static int off_center(uint8_t v) { return abs((int)v - 128); }

    static bool is_moved(const OrbisPadData& d, bool wasMoved) {
        int stick = wasMoved ? 14 : 20, trigger = wasMoved ? 20 : 30; // lower to stop: no flicker at the limit
        return off_center(d.leftStick.x) > stick || off_center(d.leftStick.y) > stick ||
               off_center(d.rightStick.x) > stick || off_center(d.rightStick.y) > stick ||
               d.analogButtons.l2 > trigger || d.analogButtons.r2 > trigger;
    }

    uint32_t update_stick(const PadSample& in, bool enabled, bool changed) {
        const int THRESHOLD = 64;
        int x = (int)in.data.leftStick.x - 128, y = (int)in.data.leftStick.y - 128;
        bool centered = !in.connected || (abs(x) <= THRESHOLD && abs(y) <= THRESHOLD);
        if (centered || !enabled || (in.buttons & PAD_INTERCEPTED)) {
            stickNav = 0;
            stickWait = !centered;
            return 0;
        }
        if (changed) stickNav = 0;
        if (stickWait) return 0;

        // The axis of the first movement stays until the stick is back in the middle
        bool vertical = stickNav ? (stickNav & PAD_VERTICAL) != 0 : abs(y) >= abs(x);
        int v = vertical ? y : x;
        if (abs(v) <= THRESHOLD) return 0;
        uint32_t dir = vertical ? (v < 0 ? ORBIS_PAD_BUTTON_UP : ORBIS_PAD_BUTTON_DOWN)
                                : (v < 0 ? ORBIS_PAD_BUTTON_LEFT : ORBIS_PAD_BUTTON_RIGHT);
        if (dir != stickNav) {
            stickNav = dir;
            repeatFrames = 20; // ~330 ms before the first repeat
            return dir;
        }
        if (repeatFrames-- > 0) return 0;
        repeatFrames = 8;      // then every ~130 ms
        return dir;
    }
};

// Test mode: no button controls the app. R3 enters, only a long press of R3 leaves, so R3 can be tested too.
static const int TEST_MODE_LEAVE_FRAMES = 60; // 1 s

// Returns true when the mode changed
static inline bool update_test_mode(bool& on, int& leaveFrames, const PadInput& input) {
    if (!on) {
        leaveFrames = 0;
        on = (input.pressed & ORBIS_PAD_BUTTON_R3) != 0;
        return on;
    }
    // The press that entered does not count: a new one is needed
    if (input.pressed & ORBIS_PAD_BUTTON_R3) leaveFrames = 1;
    else if (leaveFrames > 0) leaveFrames = (input.held & ORBIS_PAD_BUTTON_R3) ? leaveFrames + 1 : 0;
    if (leaveFrames < TEST_MODE_LEAVE_FRAMES) return false;
    on = false;
    leaveFrames = 0;
    return true;
}
