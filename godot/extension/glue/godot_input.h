/* godot_input.h -- keyboard and controllers from Godot instead of Windows. Included by our copy of cellPad.c (which
 * defines GODOT_INPUT_IMPL) and by jsp_godot.cpp. While g_godot_input is 0 cellPad reads Windows as before. PAD_FILE
 * and PAD_SCRIPT are added later, in cellPadGetData, so they work either way and need no focus. */
#ifndef GODOT_INPUT_H
#define GODOT_INPUT_H
#include <windows.h>
#include <xinput.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { GIN_PADS = 4 };

extern volatile LONG g_godot_input; /* 1 = Godot delivers the input */
extern volatile LONG g_godot_focus; /* Godot's window has the focus */
extern volatile unsigned char g_godot_key[256]; /* by Windows virtual-key code, mouse buttons too */
void godot_pad_set(int port, const XINPUT_GAMEPAD* gp); /* NULL = no controller there */
int godot_pad_rumble(int port, unsigned short* low, unsigned short* high); /* 1 = changed since the last call */
#ifdef __cplusplus
}
#endif
#endif
#ifdef GODOT_INPUT_IMPL
volatile LONG g_godot_input = 0, g_godot_focus = 0;
volatile unsigned char g_godot_key[256];
static SRWLOCK s_gin_lock = SRWLOCK_INIT;

static struct {
    int on;
    XINPUT_GAMEPAD gp;
    WORD lo, hi; /* rumble the game asked for: strong and weak motor */
    int rumble_new; /* changed since Godot last asked */
} s_gin[GIN_PADS];

void godot_pad_set(int port, const XINPUT_GAMEPAD* gp)
{
    if (port < 0 || port >= GIN_PADS) return;
    AcquireSRWLockExclusive(&s_gin_lock);
    s_gin[port].on = gp != NULL;
    if (gp)
        s_gin[port].gp = *gp;
    else
        s_gin[port].lo = s_gin[port].hi = 0, s_gin[port].rumble_new = 0; /* the next one there starts at rest */
    ReleaseSRWLockExclusive(&s_gin_lock);
}

int godot_pad_rumble(int port, unsigned short* low, unsigned short* high)
{
    if (port < 0 || port >= GIN_PADS) return 0;
    AcquireSRWLockExclusive(&s_gin_lock);
    const int n = s_gin[port].rumble_new;
    s_gin[port].rumble_new = 0;
    *low = s_gin[port].lo;
    *high = s_gin[port].hi;
    ReleaseSRWLockExclusive(&s_gin_lock);
    return n;
}

/* the next three stand in for XInputGetState, XInputSetState and GetAsyncKeyState in cellPad.c */
static DWORD godot_pad_get(DWORD port, XINPUT_STATE* st)
{
    DWORD rc = ERROR_DEVICE_NOT_CONNECTED;
    if (port >= GIN_PADS) return rc;
    AcquireSRWLockShared(&s_gin_lock);
    if (s_gin[port].on) {
        st->Gamepad = s_gin[port].gp;
        rc = ERROR_SUCCESS;
    }
    ReleaseSRWLockShared(&s_gin_lock);
    return rc;
}

static void godot_pad_vibrate(DWORD port, const XINPUT_VIBRATION* v)
{
    if (port >= GIN_PADS) return;
    AcquireSRWLockExclusive(&s_gin_lock);
    if (s_gin[port].lo != v->wLeftMotorSpeed || s_gin[port].hi != v->wRightMotorSpeed) {
        s_gin[port].lo = v->wLeftMotorSpeed;
        s_gin[port].hi = v->wRightMotorSpeed;
        s_gin[port].rumble_new = 1;
    }
    ReleaseSRWLockExclusive(&s_gin_lock);
}

static SHORT godot_key_state(int vk)
{
    return g_godot_input ? (SHORT)(g_godot_key[vk & 255] ? 0x8000 : 0) : GetAsyncKeyState(vk);
}
#endif
