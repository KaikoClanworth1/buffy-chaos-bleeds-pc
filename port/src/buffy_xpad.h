/* The Xbox controller's state as the game's input API (XInputGetState and
 * friends, answered in buffy_input.c) hands it over. */
#ifndef BUFFY_XPAD_H
#define BUFFY_XPAD_H

#include <stdint.h>

/* wButtons */
#define XBOX_GAMEPAD_DPAD_UP        0x0001
#define XBOX_GAMEPAD_DPAD_DOWN      0x0002
#define XBOX_GAMEPAD_DPAD_LEFT      0x0004
#define XBOX_GAMEPAD_DPAD_RIGHT     0x0008
#define XBOX_GAMEPAD_START          0x0010
#define XBOX_GAMEPAD_BACK           0x0020
#define XBOX_GAMEPAD_LEFT_THUMB     0x0040
#define XBOX_GAMEPAD_RIGHT_THUMB    0x0080

/* bAnalogButtons[] */
#define XBOX_BUTTON_A           0
#define XBOX_BUTTON_B           1
#define XBOX_BUTTON_X           2
#define XBOX_BUTTON_Y           3
#define XBOX_BUTTON_BLACK       4
#define XBOX_BUTTON_WHITE       5
#define XBOX_BUTTON_LTRIGGER    6
#define XBOX_BUTTON_RTRIGGER    7

typedef struct XBOX_GAMEPAD {
    uint16_t wButtons;              /* digital buttons */
    uint8_t  bAnalogButtons[8];     /* A, B, X, Y, Black, White, left and right trigger (0-255) */
    int16_t  sThumbLX, sThumbLY;    /* left stick (-32768 to 32767) */
    int16_t  sThumbRX, sThumbRY;    /* right stick */
} XBOX_GAMEPAD;

typedef struct XBOX_INPUT_STATE {
    uint32_t dwPacketNumber;
    XBOX_GAMEPAD Gamepad;
} XBOX_INPUT_STATE;

#endif
