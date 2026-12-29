#pragma once
#include <stdint.h>
enum { ORBIS_PAD_BUTTON_CROSS = 0x4000, ORBIS_PAD_BUTTON_CIRCLE = 0x2000, ORBIS_PAD_BUTTON_SQUARE = 0x8000,
       ORBIS_PAD_BUTTON_TRIANGLE = 0x1000, ORBIS_PAD_BUTTON_L1 = 0x400, ORBIS_PAD_BUTTON_R1 = 0x800,
       ORBIS_PAD_BUTTON_L2 = 0x100, ORBIS_PAD_BUTTON_R2 = 0x200, ORBIS_PAD_BUTTON_OPTIONS = 8,
       ORBIS_PAD_BUTTON_TOUCH_PAD = 0x100000, ORBIS_PAD_BUTTON_L3 = 2, ORBIS_PAD_BUTTON_R3 = 4,
       ORBIS_PAD_BUTTON_UP = 0x10, ORBIS_PAD_BUTTON_RIGHT = 0x20, ORBIS_PAD_BUTTON_DOWN = 0x40, ORBIS_PAD_BUTTON_LEFT = 0x80 };
// Only the fields used by the interface
struct OrbisPadData {
    uint32_t buttons;
    struct { uint8_t x, y; } leftStick, rightStick;
    struct { uint8_t l2, r2; } analogButtons;
    uint8_t connected;
};
struct OrbisPadVibeParam { uint8_t lgMotor, smMotor; };
int scePadInit();
int scePadOpen(int user, int type, int index, void* param);
int scePadClose(int handle);
int scePadRead(int handle, OrbisPadData* data, int count);
int scePadReadState(int handle, OrbisPadData* data);
int scePadSetVibration(int handle, const OrbisPadVibeParam* param);
