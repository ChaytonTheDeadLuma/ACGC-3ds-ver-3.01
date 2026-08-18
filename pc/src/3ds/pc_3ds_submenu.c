/* pc_3ds_submenu.c - bridge from the decompiled game's submenu state to the
 * 3DS platform layer.
 *
 * This TU intentionally includes decompiled-game headers (types.h, game.h,
 * m_*.h) so it can read gamePT->(GAME_PLAY).submenu.current_menu_type and tell
 * the render backend when the player has the Inventory/Map (or any other)
 * submenu open. The platform layer (pc_3ds_platform.c) uses it to route the
 * real game-rendered submenu to the bottom (touch) screen. It MUST NOT include
 * libctru (type collisions), and must not be included from mod files - they
 * should use pc_3ds_submenu.h only.
 */
#include "types.h"
#include "game.h"
#include "m_play.h"
#include "m_submenu.h"
#include "m_common_data.h"
#include "pc_3ds_submenu.h"
#include "pc_settings.h"

/* The game only fills GAME_PLAY fields (submenu among them) while the active
 * game class is a store scene. Outside gameplay this memory is stale/garbage,
 * so we gate on the enum being a valid, currently-defined overlay id before
 * trusting it. */
static int overlay_valid(int ovl) {
    return ovl > mSM_OVL_NONE && ovl < mSM_OVL_NUM;
}

int pc_3ds_submenu_current(void) {
    if (gamePT == NULL) {
        return mSM_OVL_NONE;
    }
    int ovl = ((GAME_PLAY*)gamePT)->submenu.current_menu_type;
    if (!overlay_valid(ovl)) {
        return mSM_OVL_NONE;
    }
    return ovl;
}

/* Submenus the port's mouse/touch interface knows how to drive. These are
 * the ones routed to the bottom (touch) screen in "full" placement mode so
 * the touchscreen can reach them. */
static int submenu_mouse_capable(int overlay) {
    switch (overlay) {
        case mSM_OVL_INVENTORY:
        case mSM_OVL_MAILBOX:
        case mSM_OVL_HANIWA:
        case mSM_OVL_CPMAIL:
        case mSM_OVL_CPEDIT:
        case mSM_OVL_CATALOG:
        case mSM_OVL_MUSIC:
        case mSM_OVL_NEEDLEWORK:
        case mSM_OVL_CPORIGINAL:
        case mSM_OVL_DESIGN:
            return 1;
        default:
            return 0;
    }
}

int pc_3ds_submenu_route_to_bottom(int overlay) {
    switch (g_pc_settings.pc_3ds_submenu_mode) {
        case 0:   /* minimal: inventory only (matches the original port) */
            switch (overlay) {
                case mSM_OVL_INVENTORY:
                    return 1;
                default:
                    return 0;
            }
        case 1:   /* full: everything the touch/mouse interface can drive */
            return submenu_mouse_capable(overlay);
        default:  /* none: everything stays on the top screen */
            return 0;
    }
}

int pc_3ds_submenu_on_bottom(void) {
    return pc_3ds_submenu_route_to_bottom(pc_3ds_submenu_current());
}

/* Day/night brightness for the bottom-screen submenu backdrop, mirroring the
 * game's field shadow time_adjust curve in m_kankyo.c (mEnv_MakeShadowInfo):
 *   06:00..18:00  -> 1.00 (full daylight)
 *   18:00..19:59  -> 1.00 -> 0.40 (dusk fade)
 *   20:00..04:00  -> 0.40 (night)
 *   04:00..06:00  -> 0.40 -> 1.00 (dawn rise)
 * Returns 0..1; falls back to 1.0 when the game clock isn't running yet. */
float pc_3ds_day_night_brightness(void) {
#define DN_TIME_TO_SECS(hour, min, sec) ((hour) * 3600 + (min) * 60 + (sec))
    int now_sec = Common_Get(time).now_sec;
    float rate;

    if (now_sec <= 0) return 1.0f;

    if (now_sec > DN_TIME_TO_SECS(6, 0, 0) && now_sec < DN_TIME_TO_SECS(18, 0, 0)) {
        rate = 1.0f;
    } else if (now_sec < DN_TIME_TO_SECS(3, 59, 30) || now_sec > DN_TIME_TO_SECS(20, 0, 3)) {
        rate = 0.4f;
    } else if (now_sec >= DN_TIME_TO_SECS(4, 0, 3) && now_sec <= DN_TIME_TO_SECS(6, 0, 0)) {
        rate = 0.4f + (float)(now_sec - DN_TIME_TO_SECS(4, 0, 3)) /
                          (float)(DN_TIME_TO_SECS(6, 0, 0) - DN_TIME_TO_SECS(4, 0, 3)) * 0.6f;
    } else if (now_sec >= DN_TIME_TO_SECS(18, 0, 0) && now_sec <= DN_TIME_TO_SECS(19, 59, 30)) {
        rate = 0.4f + (1.0f - (float)(now_sec - DN_TIME_TO_SECS(18, 0, 0)) /
                              (float)(DN_TIME_TO_SECS(19, 59, 30) - DN_TIME_TO_SECS(18, 0, 0))) * 0.6f;
    } else {
        rate = 0.4f;
    }

    return rate;
#undef DN_TIME_TO_SECS
}
