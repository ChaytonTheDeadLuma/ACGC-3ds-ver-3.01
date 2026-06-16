/* pc_3ds_pad.c - GC controller input via 3DS HID (libctru-free; reads globals
 * populated by pc_3ds_main.c's pc_platform_poll_events). This file must NOT
 * include <3ds.h> — type collisions with dolphin typedefs. */
#include <string.h>
#include <dolphin/pad.h>
#include "pc_3ds_backend.h"

/* -- 3DS HID button bit indices (duplicated to avoid <3ds.h>) ------------ */
#define HID_A      (1 << 0)
#define HID_B      (1 << 1)
#define HID_SELECT (1 << 2)
#define HID_START  (1 << 3)
#define HID_DRIGHT (1 << 4)
#define HID_DLEFT  (1 << 5)
#define HID_DUP    (1 << 6)
#define HID_DDOWN  (1 << 7)
#define HID_R      (1 << 8)
#define HID_L      (1 << 9)
#define HID_X      (1 << 10)
#define HID_Y      (1 << 11)

/* -- PADClamp parameters (from src/static/dolphin/pad/Padclamp.c) ------- */
typedef struct {
    u8  minTrigger;
    u8  maxTrigger;
    s8  minStick;
    s8  maxStick;
    s8  xyStick;
    s8  minSubstick;
    s8  maxSubstick;
    s8  xySubstick;
} PADClampRegion;

static const PADClampRegion sClampRegion = {
    30, 180,   /* triggers */
    15,  72, 40,  /* left stick */
    15,  59, 31,  /* right stick (C-stick) */
};

static void clampStick(s8* px, s8* py, s8 max, s8 xy, s8 min) {
    int x = *px, y = *py;
    int signX = x >= 0 ? 1 : -1;
    int signY = y >= 0 ? 1 : -1;
    if (x < 0) x = -x;
    if (y < 0) y = -y;

    if (x <= min) x = 0; else x -= min;
    if (y <= min) y = 0; else y -= min;

    if (x == 0 && y == 0) { *px = 0; *py = 0; return; }

    int d;
    if (xy * y <= xy * x) {
        d = xy * x + (max - xy) * y;
        if (xy * max < d) {
            x = (s8)(xy * max * x / d);
            y = (s8)(xy * max * y / d);
        }
    } else {
        d = xy * y + (max - xy) * x;
        if (xy * max < d) {
            x = (s8)(xy * max * x / d);
            y = (s8)(xy * max * y / d);
        }
    }
    *px = (s8)(signX * x);
    *py = (s8)(signY * y);
}

static void clampTrigger(u8* trigger) {
    if (*trigger <= sClampRegion.minTrigger)
        *trigger = 0;
    else {
        if (*trigger > sClampRegion.maxTrigger)
            *trigger = sClampRegion.maxTrigger;
        *trigger -= sClampRegion.minTrigger;
    }
}

/* -- Button mapping ------------------------------------------------------- */
static u16 mapButtons(u32 held) {
    u16 b = 0;
    if (held & HID_A)      b |= PAD_BUTTON_A;
    if (held & HID_B)      b |= PAD_BUTTON_B;
    if (held & HID_X)      b |= PAD_BUTTON_X;
    if (held & HID_Y)      b |= PAD_BUTTON_Y;
    if (held & HID_START)  b |= PAD_BUTTON_START;
    if (held & HID_SELECT) b |= PAD_TRIGGER_Z;
    if (held & HID_L)      b |= PAD_TRIGGER_L;
    if (held & HID_R)      b |= PAD_TRIGGER_R;
    if (held & HID_DUP)    b |= PAD_BUTTON_UP;
    if (held & HID_DDOWN)  b |= PAD_BUTTON_DOWN;
    if (held & HID_DLEFT)  b |= PAD_BUTTON_LEFT;
    if (held & HID_DRIGHT) b |= PAD_BUTTON_RIGHT;
    return b;
}

/* -- PAD public API ------------------------------------------------------- */

BOOL PADInit(void) {
    return TRUE;
}

u32 PADRead(PADStatus* status) {
    memset(status, 0, sizeof(PADStatus) * PAD_MAX_CONTROLLERS);

    u32 held = g_hid_keys_held;
    status[0].button = mapButtons(held);

    status[0].stickX = (s8)(g_hid_circle_x * 128 / 160);
    status[0].stickY = (s8)(g_hid_circle_y * 128 / 160);

    status[0].substickX = (s8)(g_hid_cstick_x * 128 / 160);
    status[0].substickY = (s8)(g_hid_cstick_y * 128 / 160);

    status[0].triggerLeft  = (held & HID_L) ? 255 : 0;
    status[0].triggerRight = (held & HID_R) ? 255 : 0;

    status[0].err = PAD_ERR_NONE;
    return PAD_CHAN0_BIT;
}

void PADClamp(PADStatus* status) {
    for (s32 i = 0; i < PAD_MAX_CONTROLLERS; i++, status++) {
        if (status->err != PAD_ERR_NONE)
            continue;
        clampStick(&status->stickX, &status->stickY,
                   sClampRegion.maxStick, sClampRegion.xyStick, sClampRegion.minStick);
        clampStick(&status->substickX, &status->substickY,
                   sClampRegion.maxSubstick, sClampRegion.xySubstick, sClampRegion.minSubstick);
        clampTrigger(&status->triggerLeft);
        clampTrigger(&status->triggerRight);
    }
}

BOOL PADReset(u32 mask)    { (void)mask; return TRUE; }
BOOL PADRecalibrate(u32 mask) { (void)mask; return TRUE; }
BOOL PADSync(void)         { return TRUE; }
void PADSetSpec(u32 spec)  { (void)spec; }
void PADSetAnalogMode(u32 mode) { (void)mode; }
BOOL PADGetType(s32 chan, u32* type) { (void)chan; if (type) *type = 0x09000000; return TRUE; }
void PADControlMotor(s32 chan, u32 command) { (void)chan; (void)command; }
void PADControlAllMotors(const u32* commands) { (void)commands; }
void PADSetSamplingRate(u32 msec) { (void)msec; }
PADSamplingCallback PADSetSamplingCallback(PADSamplingCallback cb) { return cb; }
