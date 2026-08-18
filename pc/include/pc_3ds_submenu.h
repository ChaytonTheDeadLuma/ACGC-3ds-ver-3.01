#ifndef PC_3DS_SUBMENU_H
#define PC_3DS_SUBMENU_H

/* pc_3ds_submenu.h - bridge from the decompiled game's submenu state to the
 * platform layer (pc_3ds_platform.c), which must not include decomp headers.
 *
 * The game exposes the currently-open submenu overlay through
 * gamePT->(GAME_PLAY).submenu.current_menu_type (mSM_OVL_*). We surface that
 * here as plain ints so pc_plat_frame_begin can route the real game-rendered
 * submenu to the bottom (touch) screen while it is open.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Submenu overlay ids (subset of mSM_OVL_*). Kept as plain enums so the
 * platform layer never pulls in decomp headers. */
enum {
    PC_3DS_OVL_NONE = 0,
    PC_3DS_OVL_INVENTORY = 1,
    PC_3DS_OVL_HBOARD = 2,
    PC_3DS_OVL_TIMEIN = 3,
    PC_3DS_OVL_LEDIT = 4,
    PC_3DS_OVL_MAP = 5,
    PC_3DS_OVL_NOTICE = 6,
    PC_3DS_OVL_REPAY = 7,
    PC_3DS_OVL_MSCORE = 8,
    PC_3DS_OVL_BIRTHDAY = 9,
    PC_3DS_OVL_EDITOR = 10,
    PC_3DS_OVL_MAILBOX = 11,
};

/* Returns the currently-open submenu overlay (PC_3DS_OVL_*) as read from the
 * live game state, or PC_3DS_OVL_NONE when none is open or the current scene
 * is not a gameplay (store) scene. */
int pc_3ds_submenu_current(void);

/* 1 if the given overlay should be routed to the second (touch) screen.
 * Currently true only for Inventory and Map. */
int pc_3ds_submenu_route_to_bottom(int overlay);

/* 1 if any whitelisted submenu is currently open (i.e. we should draw the
 * frozen world backdrop on the primary screen instead of the mod overlay). */
int pc_3ds_submenu_on_bottom(void);

/* Day/night brightness factor (0..1) for UI that should darken at night,
 * mirroring the game's field shadow time_adjust curve. 1.0 in daylight, 0.4 at
 * night, smooth ramps at dawn/dusk. Falls back to 1.0 before the game clock
 * runs. Safe to call every frame; cheap. */
float pc_3ds_day_night_brightness(void);

#ifdef __cplusplus
}
#endif

#endif /* PC_3DS_SUBMENU_H */