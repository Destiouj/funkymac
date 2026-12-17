/* Mac OS 9 Keyboard -> PS1 Pad input mapper for FunkyMac.
 *
 * Default controls:
 *   Left:   Left Arrow / A / D
 *   Down:   Down Arrow / S / F
 *   Up:     Up Arrow   / W / J
 *   Right:  Right Arrow/ D / K
 *   Accept: Return / Enter / Z / Space
 *   Back:   Backspace / X
 *   Pause:  Escape / P */
#include "mac_sys.h"
#include "../pad.h"

#include <string.h>

Pad pad_state, pad_state_2;

/* Classic Mac OS virtual keycodes (ADB / USB HID translated by OS 9) */
enum {
    kVK_A = 0x00,
    kVK_S = 0x01,
    kVK_D = 0x02,
    kVK_F = 0x03,
    kVK_Z = 0x06,
    kVK_X = 0x07,
    kVK_W = 0x0D,
    kVK_R = 0x0F,
    kVK_P = 0x23,
    kVK_Return = 0x24,
    kVK_J = 0x26,
    kVK_K = 0x28,
    kVK_L = 0x25,
    kVK_Space = 0x31,
    kVK_Delete = 0x33,
    kVK_Escape = 0x35,
    kVK_Enter = 0x4C,
    kVK_Left = 0x7B,
    kVK_Right = 0x7C,
    kVK_Down = 0x7D,
    kVK_Up = 0x7E
};

static bool key_down(const KeyMap km, int vk)
{
    const unsigned char *bytes = (const unsigned char *)km;
    return (bytes[vk >> 3] & (1u << (vk & 7))) != 0;
}

void Pad_Init(void)
{
    memset(&pad_state, 0, sizeof pad_state);
    memset(&pad_state_2, 0, sizeof pad_state_2);
}

void Pad_Quit(void) {}

void Pad_Update(void)
{
    KeyMap km;
    GetKeys(km);

    uint16_t cur = 0;
    if (key_down(km, kVK_Left) || key_down(km, kVK_A))
        cur |= PAD_LEFT;
    if (key_down(km, kVK_Down) || key_down(km, kVK_S) || key_down(km, kVK_F))
        cur |= PAD_DOWN;
    if (key_down(km, kVK_Up) || key_down(km, kVK_W) || key_down(km, kVK_J))
        cur |= PAD_UP;
    if (key_down(km, kVK_Right) || key_down(km, kVK_D) || key_down(km, kVK_K))
        cur |= PAD_RIGHT;

    if (key_down(km, kVK_Return) || key_down(km, kVK_Enter) || key_down(km, kVK_Space) || key_down(km, kVK_Z))
        cur |= PAD_CROSS;
    if (key_down(km, kVK_Delete) || key_down(km, kVK_X))
        cur |= PAD_CIRCLE;
    if (key_down(km, kVK_Escape) || key_down(km, kVK_P))
        cur |= PAD_START;
    if (key_down(km, kVK_R))
        cur |= PAD_SELECT;

    pad_state.press = (uint16_t)(cur & ~pad_state.held);
    pad_state.held = cur;
    pad_state.left_x = 0x80;
    pad_state.left_y = 0x80;
    pad_state.right_x = 0x80;
    pad_state.right_y = 0x80;

    pad_state_2.press = 0;
    pad_state_2.held = 0;
}
