/* pc_3ds_inventory.c - bridge from the decompiled game's inventory save state
 * to the plain-C structs in pc_3ds_inventory.h.
 *
 * Reads Now_Private->inventory (pockets, item conditions, wallet) and resolves
 * each item's category and name via the game's own helpers (ITEM_NAME_GET_*
 * macros and mIN_copy_name_str). It also exposes the real 32x32 in-game item
 * icons: the icon tables below mirror the ones in mSM_draw_item (src/game/
 * m_submenu_ovl.c) and reference the inv_mwin_*_pal/_tex arrays in
 * src/data/model/inv_mwin2.c, which on TARGET_PC builds are filled at runtime
 * from the disc image by pc_assets_init(). CI4 + RGB5A3 -> RGBA8 is decoded
 * the same way the GX texture path does it (pc_3ds_tex.c).
 *
 * This TU intentionally includes decompiled-game headers (types.h, m_*.h) and
 * must not include libctru (type collisions). Mod files should use
 * pc_3ds_inventory.h only.
 */
#include <string.h>
#include "types.h"
#include "m_common_data.h"
#include "m_private.h"
#include "m_name_table.h"
#include "m_item_name.h"
#include "pc_3ds_inventory.h"

/* ===================================================================== */
/* Icon asset tables (mirror of mSM_draw_item in src/game/m_submenu_ovl.c) */
/* ===================================================================== */

typedef struct {
    u16* pal;
    u8* tex;
} Pc3dsIcon;

/* --- externs for the inv_mwin_*_pal/_tex globals (src/data/model/inv_mwin2.c) --- */

extern u16 inv_mwin_leaf_pal[];
extern u8 inv_mwin_leaf_tex[];
extern u16 inv_mwin_haniwa_pal[];
extern u8 inv_mwin_haniwa_tex[];
extern u16 inv_mwin_kaseki2_pal[];
extern u8 inv_mwin_kaseki2_tex[];
extern u16 inv_mwin_unknown_pal[];
extern u8 inv_mwin_unknown_tex[];

extern u16 inv_mwin_pbox2_pal[];
extern u8 inv_mwin_pbox_tex[];
extern u16 inv_mwin_pbox1_tex_rgb_ci4_pal[];
extern u8 inv_mwin_pbox1_tex_rgb_ci4[];
extern u16 inv_mwin_pbox2_tex_rgb_ci4_pal[];
extern u8 inv_mwin_pbox2_tex_rgb_ci4[];
extern u16 inv_mwin_pbox3_tex_rgb_ci4_pal[];
extern u8 inv_mwin_pbox3_tex_rgb_ci4[];
extern u16 inv_mwin_pbox4_tex_rgb_ci4_pal[];
extern u8 inv_mwin_pbox4_tex_rgb_ci4[];
extern u16 inv_mwin_pbox5_tex_rgb_ci4_pal[];
extern u8 inv_mwin_pbox5_tex_rgb_ci4[];

extern u16 inv_mwin_binsen1_pal[];
extern u8 inv_mwin_binsen1_tex[];
extern u8 inv_mwin_binsen2_tex[];
extern u8 inv_mwin_binsen3_tex[];
extern u8 inv_mwin_binsen4_tex[];

extern u16 inv_mwin_okane1_pal[];
extern u8 inv_mwin_okane1_tex[];
extern u8 inv_mwin_okane2_tex[];
extern u8 inv_mwin_okane3_tex[];
extern u8 inv_mwin_okane4_tex[];

extern u16 inv_mwin_mushi_pal[];
extern u8 inv_mwin_mushi_tex[];
extern u16 inv_mwin_ono_pal[];
extern u8 inv_mwin_ono_tex[];
extern u8 inv_mwin_ono2_tex[];
extern u8 inv_mwin_ono3_tex[];
extern u16 inv_mwin_scoop_pal[];
extern u8 inv_mwin_scoop_tex[];
extern u16 inv_mwin_turi_tex_pal[];
extern u8 inv_mwin_turi_tex[];
extern u16 inv_mwin_unbrella_pal[];
extern u8 inv_mwin_unbrella_tex[];
extern u16 inv_mwin_gmushi_pal[];
extern u8 inv_mwin_gmushi_tex[];
extern u16 inv_mwin_gono_pal[];
extern u8 inv_mwin_gono_tex[];
extern u16 inv_mwin_gscoop_pal[];
extern u8 inv_mwin_gscoop_tex[];
extern u16 inv_mwin_gturi_pal[];
extern u8 inv_mwin_gturi_tex[];
extern u16 inv_mwin_fuusen_pal[];
extern u8 inv_mwin_fuusen_tex[];
extern u16 inv_mwin_kazaguruma_pal[];
extern u8 inv_mwin_kazaguruma_tex[];
extern u16 inv_mwin_utiwa_pal[];
extern u8 inv_mwin_utiwa_tex[];

extern u16 inv_mwin_fuku3_pal[];
extern u8 inv_mwin_fuku3_tex[];
extern u16 inv_mwin_mtegami_pal[];
extern u8 inv_mwin_mtegami_tex[];
extern u16 inv_mwin_video_pal[];
extern u8 inv_mwin_video_tex[];
extern u16 inv_mwin_tetyou_pal[];
extern u8 inv_mwin_tetyou_tex[];
extern u16 inv_mwin_pokepi_pal[];
extern u8 inv_mwin_pokepi_tex[];
extern u16 inv_mwin_manga_pal[];
extern u8 inv_mwin_manga_tex[];
extern u16 inv_mwin_ehon_pal[];
extern u8 inv_mwin_ehon_tex[];
extern u16 inv_mwin_GB_pal[];
extern u8 inv_mwin_GB_tex[];
extern u16 inv_mwin_camera2_pal[];
extern u8 inv_mwin_camera_tex[];
extern u16 inv_mwin_tokei_pal[];
extern u8 inv_mwin_tokei_tex[];
extern u16 inv_mwin_hankati_pal[];
extern u8 inv_mwin_hankati_tex[];
extern u16 inv_mwin_glasses_pal[];
extern u8 inv_mwin_glasses_tex[];
extern u16 inv_mwin_aki_pal[];
extern u8 inv_mwin_akikan_tex[];
extern u16 inv_mwin_kutu_pal[];
extern u8 inv_mwin_kutu_tex[];
extern u8 inv_mwin_taiya_tex[];
extern u16 inv_mwin_kaseki_pal[];
extern u8 inv_mwin_kaseki_tex[];
extern u16 inv_mwin_ana_pal[];
extern u8 inv_mwin_ana_tex[];
extern u16 inv_mwin_hiougi_pal[];
extern u8 inv_mwin_hiougi_tex[];
extern u16 inv_mwin_hirako_pal[];
extern u8 inv_mwin_hirako_tex[];
extern u16 inv_mwin_hone_pal[];
extern u8 inv_mwin_hone_tex[];
extern u16 inv_mwin_hoshida_pal[];
extern u8 inv_mwin_hoshida_tex[];
extern u16 inv_mwin_sanddollar_pal[];
extern u8 inv_mwin_sanddollar_tex[];
extern u16 inv_mwin_syako_pal[];
extern u8 inv_mwin_syako_tex[];
extern u16 inv_mwin_hora_pal[];
extern u8 inv_mwin_hora_tex[];
extern u16 inv_mwin_sango_pal[];
extern u8 inv_mwin_sango_tex[];
extern u16 inv_mwin_kanban_pal[];
extern u8 inv_mwin_kanban_tex[];
extern u16 inv_mwin_taisou_pal[];
extern u8 inv_mwin_taisou_tex[];
extern u16 inv_mwin_fork_pal[];
extern u8 inv_mwin_fork_tex[];

extern u16 inv_mwin_jyuutan_pal[];
extern u8 inv_mwin_jyuutan_tex[];
extern u16 inv_mwin_kabe2_pal[];
extern u8 inv_mwin_kabe_tex[];
extern u16 inv_mwin_onpu_pal[];
extern u8 inv_mwin_onpu_tex[];
extern u16 inv_mwin_nittki_pal[];
extern u8 inv_mwin_nittki_tex[];

extern u16 inv_mwin_apple_pal[];
extern u8 inv_mwin_apple_tex[];
extern u16 inv_mwin_nuts_pal[];
extern u8 inv_mwin_nuts_tex[];
extern u16 inv_mwin_pear_pal[];
extern u8 inv_mwin_pear_tex[];
extern u16 inv_mwin_peach_pal[];
extern u8 inv_mwin_peach_tex[];
extern u16 inv_mwin_orange_pal[];
extern u8 inv_mwin_orange_tex[];
extern u16 inv_mwin_matutake2_pal[];
extern u8 inv_mwin_matutake_tex[];
extern u16 inv_mwin_ame_pal[];
extern u8 inv_mwin_ame_tex[];
extern u16 inv_mwin_yashi_pal[];
extern u8 inv_mwin_yashi_tex[];

extern u16 inv_mwin_naegi_pal[];
extern u8 inv_mwin_naegi_tex[];
extern u16 inv_mwin_cnaegi_pal[];
extern u8 inv_mwin_cnaegi_tex[];
extern u16 inv_mwin_seed_pal[];
extern u8 inv_mwin_seed_tex[];

extern u16 inv_mwin_fukubukuro_pal[];
extern u8 inv_mwin_fukubukuro_tex[];
extern u16 inv_mwin_fukubukuro2_pal[];
extern u8 inv_mwin_fukubukuro_tex_rgb_ci4[];

/* Letters (mSM_draw_mail's letter_tex_data_table). */
extern u16 inv_mwin_mtegami_pal[];
extern u8 inv_mwin_mtegami_tex[];
extern u8 inv_mwin_pmtegami_tex[];
extern u16 inv_mwin_otegami_pal[];
extern u8 inv_mwin_otegami_tex[];
extern u8 inv_mwin_potegami_tex[];
extern u16 inv_mwin_mtegami2_pal[];
extern u8 inv_mwin_mtegami2_tex[];
extern u8 inv_mwin_pmtegami2_tex[];
extern u16 inv_mwin_fukubukuro2_tex_rgb_ci4_pal[];
extern u8 inv_mwin_fukubukuro2_tex_rgb_ci4[];

extern u16 inv_mwin_cabu1_pal[];
extern u8 inv_mwin_cabu1_tex[];
extern u8 inv_mwin_cabu2_tex[];
extern u8 inv_mwin_cabu3_tex[];
extern u16 inv_mwin_2cabu1_pal[];
extern u8 inv_mwin_2cabu1_tex[];

extern u16 inv_mwin_1fukubiki_pal[];
extern u16 inv_mwin_2fukubiki_pal[];
extern u16 inv_mwin_3fukubiki_pal[];
extern u16 inv_mwin_4fukubiki_pal[];
extern u16 inv_mwin_5fukubiki_pal[];
extern u16 inv_mwin_6fukubiki_pal[];
extern u16 inv_mwin_7fukubiki_pal[];
extern u16 inv_mwin_8fukubiki_pal[];
extern u16 inv_mwin_9fukubiki_pal[];
extern u16 inv_mwin_10fukubiki_pal[];
extern u16 inv_mwin_11fukubiki_pal[];
extern u16 inv_mwin_12fukubiki_pal[];
extern u8 inv_mwin_1biki1_tex[];
extern u8 inv_mwin_1biki2_tex[];
extern u8 inv_mwin_1biki3_tex[];
extern u8 inv_mwin_1biki4_tex[];
extern u8 inv_mwin_1biki5_tex[];

extern u16 inv_mwin_hitodama_pal[];
extern u8 inv_mwin_hitodama1_tex[];
extern u8 inv_mwin_hitodama2_tex[];
extern u8 inv_mwin_hitodama3_tex[];
extern u8 inv_mwin_hitodama4_tex[];
extern u8 inv_mwin_hitodama5_tex[];

#define PC3DS_ICON_EXT(n) extern u16 inv_mwin_##n##_pal[]; extern u8 inv_mwin_##n##_tex[]

PC3DS_ICON_EXT(01funa);
PC3DS_ICON_EXT(02masu);
PC3DS_ICON_EXT(03koi);
PC3DS_ICON_EXT(04nishiki);
PC3DS_ICON_EXT(07namazu);
PC3DS_ICON_EXT(13bass);
PC3DS_ICON_EXT(14bassm);
PC3DS_ICON_EXT(15bassl);
PC3DS_ICON_EXT(12gill);
PC3DS_ICON_EXT(08oonamazu);
PC3DS_ICON_EXT(16raigyo);
PC3DS_ICON_EXT(05nigoi);
PC3DS_ICON_EXT(06ugui);
PC3DS_ICON_EXT(09oikawa);
PC3DS_ICON_EXT(10tanago);
PC3DS_ICON_EXT(11dojyou);
PC3DS_ICON_EXT(19wakasagi);
PC3DS_ICON_EXT(20ayu);
PC3DS_ICON_EXT(21yamame);
PC3DS_ICON_EXT(23iwana);
PC3DS_ICON_EXT(22niji);
PC3DS_ICON_EXT(24itou);
PC3DS_ICON_EXT(25sake);
PC3DS_ICON_EXT(26kingyo);
PC3DS_ICON_EXT(30pirania);
PC3DS_ICON_EXT(31aroana);
PC3DS_ICON_EXT(17unagi);
PC3DS_ICON_EXT(18donko);
PC3DS_ICON_EXT(29angel);
PC3DS_ICON_EXT(28gupi);
PC3DS_ICON_EXT(27demekin);
PC3DS_ICON_EXT(32kaseki);
PC3DS_ICON_EXT(33zarigani);
PC3DS_ICON_EXT(34kaeru);
PC3DS_ICON_EXT(35medaka);
PC3DS_ICON_EXT(36kurage);
PC3DS_ICON_EXT(37suzuki);
PC3DS_ICON_EXT(38tai);
PC3DS_ICON_EXT(39ishidai);
PC3DS_ICON_EXT(40piraruku);

PC3DS_ICON_EXT(01monshiro);
PC3DS_ICON_EXT(02monki);
PC3DS_ICON_EXT(03kiageha);
PC3DS_ICON_EXT(04ohmurasaki);
PC3DS_ICON_EXT(06minmin);
PC3DS_ICON_EXT(07tukutuku);
PC3DS_ICON_EXT(08higurashi);
PC3DS_ICON_EXT(05abura);
PC3DS_ICON_EXT(23hati);
PC3DS_ICON_EXT(10shiokara);
PC3DS_ICON_EXT(09akiakane);
PC3DS_ICON_EXT(11ginyanma);
PC3DS_ICON_EXT(12oniyanma);
PC3DS_ICON_EXT(20syouryou);
PC3DS_ICON_EXT(21tonosama);
PC3DS_ICON_EXT(13koorogi);
PC3DS_ICON_EXT(14kirigirisu);
PC3DS_ICON_EXT(16suzumushi);
PC3DS_ICON_EXT(15matumushi);
PC3DS_ICON_EXT(25kanabun);
PC3DS_ICON_EXT(28kabuto);
PC3DS_ICON_EXT(29hirata);
PC3DS_ICON_EXT(27tamamushi);
PC3DS_ICON_EXT(26gomadara);
PC3DS_ICON_EXT(17tentou);
PC3DS_ICON_EXT(18nanahoshi);
PC3DS_ICON_EXT(19kamakiri);
PC3DS_ICON_EXT(24genji);
PC3DS_ICON_EXT(22danna);
PC3DS_ICON_EXT(30nokogiri);
PC3DS_ICON_EXT(31miyama);
PC3DS_ICON_EXT(32okuwa);
PC3DS_ICON_EXT(33maimai);
PC3DS_ICON_EXT(34kera);
PC3DS_ICON_EXT(35amenbo);
PC3DS_ICON_EXT(36mino);
PC3DS_ICON_EXT(37dango);
PC3DS_ICON_EXT(38kumo);
PC3DS_ICON_EXT(39ari);
PC3DS_ICON_EXT(40ka);

#undef PC3DS_ICON_EXT

/* --- special icons (haniwa / fossil / unknown / furniture / present) --- */

static const Pc3dsIcon s_furniture = { inv_mwin_leaf_pal, inv_mwin_leaf_tex };
static const Pc3dsIcon s_haniwa = { inv_mwin_haniwa_pal, inv_mwin_haniwa_tex };
static const Pc3dsIcon s_fossil = { inv_mwin_kaseki2_pal, inv_mwin_kaseki2_tex };
static const Pc3dsIcon s_unknown = { inv_mwin_unknown_pal, inv_mwin_unknown_tex };

/* The wrapped-present icon (frame 0 of the game's opening animation). */
static const Pc3dsIcon s_present_table[2] = {
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
};

/* Letter icons (copied verbatim from mSM_draw_mail's letter_tex_data_table). */
static const Pc3dsIcon s_mail_table[PC3DS_INV_MAIL_NUM] = {
    { inv_mwin_mtegami_pal, inv_mwin_mtegami_tex },      /* NORMAL */
    { inv_mwin_mtegami_pal, inv_mwin_pmtegami_tex },     /* PRESENT */
    { inv_mwin_otegami_pal, inv_mwin_otegami_tex },      /* SEND */
    { inv_mwin_otegami_pal, inv_mwin_potegami_tex },     /* SEND_PRESENT */
    { inv_mwin_mtegami2_pal, inv_mwin_mtegami2_tex },    /* NORMAL2 */
    { inv_mwin_mtegami2_pal, inv_mwin_pmtegami2_tex },   /* PRESENT2 */
};

/* --- per-category icon tables (copied verbatim from mSM_draw_item) --- */

static const Pc3dsIcon s_binsen_table[] = {
    { inv_mwin_binsen1_pal, inv_mwin_binsen1_tex },
    { inv_mwin_binsen1_pal, inv_mwin_binsen2_tex },
    { inv_mwin_binsen1_pal, inv_mwin_binsen3_tex },
    { inv_mwin_binsen1_pal, inv_mwin_binsen4_tex },
};

static const Pc3dsIcon s_money_table[] = {
    { inv_mwin_okane1_pal, inv_mwin_okane1_tex },
    { inv_mwin_okane1_pal, inv_mwin_okane2_tex },
    { inv_mwin_okane1_pal, inv_mwin_okane3_tex },
    { inv_mwin_okane1_pal, inv_mwin_okane4_tex },
};

static const Pc3dsIcon s_tool_table[] = {
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_ono_pal, inv_mwin_ono_tex },
    { inv_mwin_scoop_pal, inv_mwin_scoop_tex },
    { inv_mwin_turi_tex_pal, inv_mwin_turi_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_unbrella_pal, inv_mwin_unbrella_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_mushi_pal, inv_mwin_mushi_tex },
    { inv_mwin_gmushi_pal, inv_mwin_gmushi_tex },
    { inv_mwin_gono_pal, inv_mwin_gono_tex },
    { inv_mwin_gscoop_pal, inv_mwin_gscoop_tex },
    { inv_mwin_gturi_pal, inv_mwin_gturi_tex },
    { inv_mwin_ono_pal, inv_mwin_ono_tex },
    { inv_mwin_ono_pal, inv_mwin_ono2_tex },
    { inv_mwin_ono_pal, inv_mwin_ono2_tex },
    { inv_mwin_ono_pal, inv_mwin_ono2_tex },
    { inv_mwin_ono_pal, inv_mwin_ono3_tex },
    { inv_mwin_ono_pal, inv_mwin_ono3_tex },
    { inv_mwin_ono_pal, inv_mwin_ono3_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_fuusen_pal, inv_mwin_fuusen_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_kazaguruma_pal, inv_mwin_kazaguruma_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
    { inv_mwin_utiwa_pal, inv_mwin_utiwa_tex },
};

static const Pc3dsIcon s_fish_table[] = {
    { inv_mwin_01funa_pal, inv_mwin_01funa_tex },
    { inv_mwin_02masu_pal, inv_mwin_02masu_tex },
    { inv_mwin_03koi_pal, inv_mwin_03koi_tex },
    { inv_mwin_04nishiki_pal, inv_mwin_04nishiki_tex },
    { inv_mwin_07namazu_pal, inv_mwin_07namazu_tex },
    { inv_mwin_13bass_pal, inv_mwin_13bass_tex },
    { inv_mwin_14bassm_pal, inv_mwin_14bassm_tex },
    { inv_mwin_15bassl_pal, inv_mwin_15bassl_tex },
    { inv_mwin_12gill_pal, inv_mwin_12gill_tex },
    { inv_mwin_08oonamazu_pal, inv_mwin_08oonamazu_tex },
    { inv_mwin_16raigyo_pal, inv_mwin_16raigyo_tex },
    { inv_mwin_05nigoi_pal, inv_mwin_05nigoi_tex },
    { inv_mwin_06ugui_pal, inv_mwin_06ugui_tex },
    { inv_mwin_09oikawa_pal, inv_mwin_09oikawa_tex },
    { inv_mwin_10tanago_pal, inv_mwin_10tanago_tex },
    { inv_mwin_11dojyou_pal, inv_mwin_11dojyou_tex },
    { inv_mwin_19wakasagi_pal, inv_mwin_19wakasagi_tex },
    { inv_mwin_20ayu_pal, inv_mwin_20ayu_tex },
    { inv_mwin_21yamame_pal, inv_mwin_21yamame_tex },
    { inv_mwin_23iwana_pal, inv_mwin_23iwana_tex },
    { inv_mwin_22niji_pal, inv_mwin_22niji_tex },
    { inv_mwin_24itou_pal, inv_mwin_24itou_tex },
    { inv_mwin_25sake_pal, inv_mwin_25sake_tex },
    { inv_mwin_26kingyo_pal, inv_mwin_26kingyo_tex },
    { inv_mwin_30pirania_pal, inv_mwin_30pirania_tex },
    { inv_mwin_31aroana_pal, inv_mwin_31aroana_tex },
    { inv_mwin_17unagi_pal, inv_mwin_17unagi_tex },
    { inv_mwin_18donko_pal, inv_mwin_18donko_tex },
    { inv_mwin_29angel_pal, inv_mwin_29angel_tex },
    { inv_mwin_28gupi_pal, inv_mwin_28gupi_tex },
    { inv_mwin_27demekin_pal, inv_mwin_27demekin_tex },
    { inv_mwin_32kaseki_pal, inv_mwin_32kaseki_tex },
    { inv_mwin_33zarigani_pal, inv_mwin_33zarigani_tex },
    { inv_mwin_34kaeru_pal, inv_mwin_34kaeru_tex },
    { inv_mwin_35medaka_pal, inv_mwin_35medaka_tex },
    { inv_mwin_36kurage_pal, inv_mwin_36kurage_tex },
    { inv_mwin_37suzuki_pal, inv_mwin_37suzuki_tex },
    { inv_mwin_38tai_pal, inv_mwin_38tai_tex },
    { inv_mwin_39ishidai_pal, inv_mwin_39ishidai_tex },
    { inv_mwin_40piraruku_pal, inv_mwin_40piraruku_tex },
};

static const Pc3dsIcon s_cloth_table[1] = {
    { inv_mwin_fuku3_pal, inv_mwin_fuku3_tex },
};

static const Pc3dsIcon s_etc_table[] = {
    { inv_mwin_mtegami_pal, inv_mwin_mtegami_tex },
    { inv_mwin_fuku3_pal, inv_mwin_fuku3_tex },
    { inv_mwin_okane1_pal, inv_mwin_okane1_tex },
    { inv_mwin_video_pal, inv_mwin_video_tex },
    { inv_mwin_tetyou_pal, inv_mwin_tetyou_tex },
    { inv_mwin_pokepi_pal, inv_mwin_pokepi_tex },
    { inv_mwin_manga_pal, inv_mwin_manga_tex },
    { inv_mwin_ehon_pal, inv_mwin_ehon_tex },
    { inv_mwin_GB_pal, inv_mwin_GB_tex },
    { inv_mwin_camera2_pal, inv_mwin_camera_tex },
    { inv_mwin_tokei_pal, inv_mwin_tokei_tex },
    { inv_mwin_hankati_pal, inv_mwin_hankati_tex },
    { inv_mwin_glasses_pal, inv_mwin_glasses_tex },
    { inv_mwin_okane1_pal, inv_mwin_okane1_tex },
    { inv_mwin_aki_pal, inv_mwin_akikan_tex },
    { inv_mwin_kutu_pal, inv_mwin_kutu_tex },
    { inv_mwin_kutu_pal, inv_mwin_taiya_tex },
    { inv_mwin_kaseki_pal, inv_mwin_kaseki_tex },
    { inv_mwin_ana_pal, inv_mwin_ana_tex },
    { inv_mwin_ana_pal, inv_mwin_ana_tex },
    { inv_mwin_hiougi_pal, inv_mwin_hiougi_tex },
    { inv_mwin_hirako_pal, inv_mwin_hirako_tex },
    { inv_mwin_hone_pal, inv_mwin_hone_tex },
    { inv_mwin_hoshida_pal, inv_mwin_hoshida_tex },
    { inv_mwin_sanddollar_pal, inv_mwin_sanddollar_tex },
    { inv_mwin_syako_pal, inv_mwin_syako_tex },
    { inv_mwin_hora_pal, inv_mwin_hora_tex },
    { inv_mwin_sango_pal, inv_mwin_sango_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_kanban_pal, inv_mwin_kanban_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_pbox2_pal, inv_mwin_pbox_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_taisou_pal, inv_mwin_taisou_tex },
    { inv_mwin_fork_pal, inv_mwin_fork_tex },
};

static const Pc3dsIcon s_carpet_table[1] = {
    { inv_mwin_jyuutan_pal, inv_mwin_jyuutan_tex },
};

static const Pc3dsIcon s_wall_table[1] = {
    { inv_mwin_kabe2_pal, inv_mwin_kabe_tex },
};

static const Pc3dsIcon s_food_table[] = {
    { inv_mwin_apple_pal, inv_mwin_apple_tex },
    { inv_mwin_nuts_pal, inv_mwin_nuts_tex },
    { inv_mwin_pear_pal, inv_mwin_pear_tex },
    { inv_mwin_peach_pal, inv_mwin_peach_tex },
    { inv_mwin_orange_pal, inv_mwin_orange_tex },
    { inv_mwin_matutake2_pal, inv_mwin_matutake_tex },
    { inv_mwin_ame_pal, inv_mwin_ame_tex },
    { inv_mwin_yashi_pal, inv_mwin_yashi_tex },
};

static const Pc3dsIcon s_plant_table[] = {
    { inv_mwin_naegi_pal, inv_mwin_naegi_tex },
    { inv_mwin_cnaegi_pal, inv_mwin_cnaegi_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
    { inv_mwin_seed_pal, inv_mwin_seed_tex },
};

static const Pc3dsIcon s_minidisk_table[1] = {
    { inv_mwin_onpu_pal, inv_mwin_onpu_tex },
};

static const Pc3dsIcon s_etc2_table[] = {
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
    { inv_mwin_nittki_pal, inv_mwin_nittki_tex },
};

static const Pc3dsIcon s_ticket_table[] = {
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_1fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_2fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_3fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_4fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_5fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_6fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_7fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_8fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_9fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_10fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_11fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki2_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki3_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki4_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki5_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki1_tex },
    { inv_mwin_12fukubiki_pal, inv_mwin_1biki1_tex },
};

static const Pc3dsIcon s_insect_table[] = {
    { inv_mwin_01monshiro_pal, inv_mwin_01monshiro_tex },
    { inv_mwin_02monki_pal, inv_mwin_02monki_tex },
    { inv_mwin_03kiageha_pal, inv_mwin_03kiageha_tex },
    { inv_mwin_04ohmurasaki_pal, inv_mwin_04ohmurasaki_tex },
    { inv_mwin_06minmin_pal, inv_mwin_06minmin_tex },
    { inv_mwin_07tukutuku_pal, inv_mwin_07tukutuku_tex },
    { inv_mwin_08higurashi_pal, inv_mwin_08higurashi_tex },
    { inv_mwin_05abura_pal, inv_mwin_05abura_tex },
    { inv_mwin_23hati_pal, inv_mwin_23hati_tex },
    { inv_mwin_10shiokara_pal, inv_mwin_10shiokara_tex },
    { inv_mwin_09akiakane_pal, inv_mwin_09akiakane_tex },
    { inv_mwin_11ginyanma_pal, inv_mwin_11ginyanma_tex },
    { inv_mwin_12oniyanma_pal, inv_mwin_12oniyanma_tex },
    { inv_mwin_20syouryou_pal, inv_mwin_20syouryou_tex },
    { inv_mwin_21tonosama_pal, inv_mwin_21tonosama_tex },
    { inv_mwin_13koorogi_pal, inv_mwin_13koorogi_tex },
    { inv_mwin_14kirigirisu_pal, inv_mwin_14kirigirisu_tex },
    { inv_mwin_16suzumushi_pal, inv_mwin_16suzumushi_tex },
    { inv_mwin_15matumushi_pal, inv_mwin_15matumushi_tex },
    { inv_mwin_25kanabun_pal, inv_mwin_25kanabun_tex },
    { inv_mwin_28kabuto_pal, inv_mwin_28kabuto_tex },
    { inv_mwin_29hirata_pal, inv_mwin_29hirata_tex },
    { inv_mwin_27tamamushi_pal, inv_mwin_27tamamushi_tex },
    { inv_mwin_26gomadara_pal, inv_mwin_26gomadara_tex },
    { inv_mwin_17tentou_pal, inv_mwin_17tentou_tex },
    { inv_mwin_18nanahoshi_pal, inv_mwin_18nanahoshi_tex },
    { inv_mwin_19kamakiri_pal, inv_mwin_19kamakiri_tex },
    { inv_mwin_24genji_pal, inv_mwin_24genji_tex },
    { inv_mwin_22danna_pal, inv_mwin_22danna_tex },
    { inv_mwin_30nokogiri_pal, inv_mwin_30nokogiri_tex },
    { inv_mwin_31miyama_pal, inv_mwin_31miyama_tex },
    { inv_mwin_32okuwa_pal, inv_mwin_32okuwa_tex },
    { inv_mwin_33maimai_pal, inv_mwin_33maimai_tex },
    { inv_mwin_34kera_pal, inv_mwin_34kera_tex },
    { inv_mwin_35amenbo_pal, inv_mwin_35amenbo_tex },
    { inv_mwin_36mino_pal, inv_mwin_36mino_tex },
    { inv_mwin_37dango_pal, inv_mwin_37dango_tex },
    { inv_mwin_38kumo_pal, inv_mwin_38kumo_tex },
    { inv_mwin_39ari_pal, inv_mwin_39ari_tex },
    { inv_mwin_40ka_pal, inv_mwin_40ka_tex },
    { inv_mwin_hitodama_pal, inv_mwin_hitodama1_tex },
    { inv_mwin_hitodama_pal, inv_mwin_hitodama2_tex },
    { inv_mwin_hitodama_pal, inv_mwin_hitodama3_tex },
};

static const Pc3dsIcon s_hukuro_table[] = {
    { inv_mwin_fukubukuro_pal, inv_mwin_fukubukuro_tex },
    { inv_mwin_fukubukuro_pal, inv_mwin_fukubukuro_tex },
    { inv_mwin_fukubukuro2_pal, inv_mwin_fukubukuro_tex_rgb_ci4 },
    { inv_mwin_fukubukuro2_pal, inv_mwin_fukubukuro_tex_rgb_ci4 },
    { inv_mwin_fukubukuro2_tex_rgb_ci4_pal, inv_mwin_fukubukuro2_tex_rgb_ci4 },
    { inv_mwin_fukubukuro2_tex_rgb_ci4_pal, inv_mwin_fukubukuro2_tex_rgb_ci4 },
};

static const Pc3dsIcon s_kabu_table[] = {
    { inv_mwin_cabu1_pal, inv_mwin_cabu1_tex },
    { inv_mwin_cabu1_pal, inv_mwin_cabu2_tex },
    { inv_mwin_cabu1_pal, inv_mwin_cabu3_tex },
    { inv_mwin_2cabu1_pal, inv_mwin_2cabu1_tex },
};

static const Pc3dsIcon* s_item_tex_table[ITEM1_CAT_NUM] = {
    s_binsen_table,
    s_money_table,
    s_tool_table,
    s_fish_table,
    s_cloth_table,
    s_etc_table,
    s_carpet_table,
    s_wall_table,
    s_food_table,
    s_plant_table,
    s_minidisk_table,
    s_etc2_table,
    s_ticket_table,
    s_insect_table,
    s_hukuro_table,
    s_kabu_table,
};

static const int s_item_tex_size[ITEM1_CAT_NUM] = {
    (int)(sizeof(s_binsen_table) / sizeof(s_binsen_table[0])),
    (int)(sizeof(s_money_table) / sizeof(s_money_table[0])),
    (int)(sizeof(s_tool_table) / sizeof(s_tool_table[0])),
    (int)(sizeof(s_fish_table) / sizeof(s_fish_table[0])),
    (int)(sizeof(s_cloth_table) / sizeof(s_cloth_table[0])),
    (int)(sizeof(s_etc_table) / sizeof(s_etc_table[0])),
    (int)(sizeof(s_carpet_table) / sizeof(s_carpet_table[0])),
    (int)(sizeof(s_wall_table) / sizeof(s_wall_table[0])),
    (int)(sizeof(s_food_table) / sizeof(s_food_table[0])),
    (int)(sizeof(s_plant_table) / sizeof(s_plant_table[0])),
    (int)(sizeof(s_minidisk_table) / sizeof(s_minidisk_table[0])),
    (int)(sizeof(s_etc2_table) / sizeof(s_etc2_table[0])),
    (int)(sizeof(s_ticket_table) / sizeof(s_ticket_table[0])),
    (int)(sizeof(s_insect_table) / sizeof(s_insect_table[0])),
    (int)(sizeof(s_hukuro_table) / sizeof(s_hukuro_table[0])),
    (int)(sizeof(s_kabu_table) / sizeof(s_kabu_table[0])),
};

/* ===================================================================== */
/* CI4 + RGB5A3 -> RGBA8 decode (same formats as the GX texture path)     */
/* ===================================================================== */

static void pc3ds_decode_icon(const Pc3dsIcon* ic, u8* rgba) {
    u8 pal[256][4];
    int i;

    if (ic == NULL || ic->tex == NULL || (unsigned long)ic->tex < 0x10000) return;

    for (i = 0; i < 256; i++) {
        pal[i][0] = pal[i][1] = pal[i][2] = (u8)i;
        pal[i][3] = 255;
    }
    if (ic->pal != NULL) {
        const u16* pw = ic->pal; /* native LE RGB5A3 (byteswapped on load) */
        for (i = 0; i < 16; i++) {
            u16 v = pw[i];
            if (v & 0x8000) {
                pal[i][0] = (u8)(((v >> 10) & 0x1F) * 255 / 31);
                pal[i][1] = (u8)(((v >> 5) & 0x1F) * 255 / 31);
                pal[i][2] = (u8)((v & 0x1F) * 255 / 31);
                pal[i][3] = 255;
            } else {
                pal[i][3] = (u8)(((v >> 12) & 0x7) * 255 / 7);
                pal[i][0] = (u8)(((v >> 8) & 0xF) * 255 / 15);
                pal[i][1] = (u8)(((v >> 4) & 0xF) * 255 / 15);
                pal[i][2] = (u8)((v & 0xF) * 255 / 15);
            }
        }
    }

    /* 32x32 CI4, tiled in 8x8 blocks. */
    {
        const u8* src = ic->tex;
        int by, bx, y, x;
        for (by = 0; by < 4; by++)
            for (bx = 0; bx < 4; bx++)
                for (y = 0; y < 8; y++)
                    for (x = 0; x < 8; x += 2) {
                        u8 val = *src++;
                        int px0 = bx * 8 + x, py = by * 8 + y;
                        int c0 = (val >> 4) & 0xF, c1 = val & 0xF;
                        int i0 = (py * PC3DS_INV_ICON_W + px0) * 4, i1 = i0 + 4;
                        rgba[i0] = pal[c0][0];
                        rgba[i0 + 1] = pal[c0][1];
                        rgba[i0 + 2] = pal[c0][2];
                        rgba[i0 + 3] = pal[c0][3];
                        rgba[i1] = pal[c1][0];
                        rgba[i1 + 1] = pal[c1][1];
                        rgba[i1 + 2] = pal[c1][2];
                        rgba[i1 + 3] = pal[c1][3];
                    }
    }
}

int pc_3ds_inventory_icon(mActor_name_t item, int present, u8* rgba) {
    const Pc3dsIcon* icon = NULL;
    int cat;

    if (rgba == NULL) return 0;
    memset(rgba, 0, PC3DS_INV_ICON_W * PC3DS_INV_ICON_H * 4);

    if (present) {
        icon = &s_present_table[0];
    } else if (IS_ITEM_HANIWA(item)) {
        icon = &s_haniwa;
    } else if (item >= FTR_DINO_START && item <= FTR_DINO_END) {
        icon = &s_fossil;
    } else if (mNT_check_unknown(item) == TRUE) {
        icon = &s_unknown;
    } else if (ITEM_IS_FTR(item)) {
        icon = &s_furniture;
    } else {
        int idx;

        cat = ITEM_NAME_GET_CAT(item);
        if (cat < 0 || cat >= ITEM1_CAT_NUM || s_item_tex_table[cat] == NULL) return 0;

        switch (cat) {
            case ITEM1_CAT_PAPER:
                idx = PAPER2STACK(item - ITM_PAPER_START);
                break;
            case ITEM1_CAT_CLOTH:
            case ITEM1_CAT_CARPET:
            case ITEM1_CAT_WALL:
            case ITEM1_CAT_MINIDISK:
            case ITEM1_CAT_DUMMY:
            case ITEM1_CAT_HUKUBUKURO:
                idx = 0;
                break;
            default:
                idx = ITEM_NAME_GET_INDEX(item);
                break;
        }
        if (idx < 0) idx = 0;
        if (idx >= s_item_tex_size[cat]) idx = 0;
        icon = &s_item_tex_table[cat][idx];
    }

    if (icon == NULL) return 0;
    pc3ds_decode_icon(icon, rgba);
    return 1;
}

int pc_3ds_inventory_mail_icon(int icon, u8* rgba) {
    if (rgba == NULL || icon < 0 || icon >= PC3DS_INV_MAIL_NUM) return 0;
    memset(rgba, 0, PC3DS_INV_MAIL_ICON_W * PC3DS_INV_MAIL_ICON_H * 4);
    pc3ds_decode_icon(&s_mail_table[icon], rgba);
    return 1;
}

/* ===================================================================== */
/* Inventory state                                                        */
/* ===================================================================== */

void pc_3ds_inventory_move(int a, int b) {
    if (Now_Private == NULL) return;
    if (a < 0 || a >= PC3DS_INV_SLOTS || b < 0 || b >= PC3DS_INV_SLOTS) return;
    if (a == b) return;

    /* Swap the item and its 2-bit condition together so presents and quest
     * items keep their state when relocated. */
    mActor_name_t item_a = Now_Private->inventory.pockets[a];
    mActor_name_t item_b = Now_Private->inventory.pockets[b];
    u32 cond_a = mPr_GET_ITEM_COND(Now_Private->inventory.item_conditions, a);
    u32 cond_b = mPr_GET_ITEM_COND(Now_Private->inventory.item_conditions, b);

    Now_Private->inventory.pockets[a] = item_b;
    Now_Private->inventory.pockets[b] = item_a;
    Now_Private->inventory.item_conditions = mPr_SET_ITEM_COND(Now_Private->inventory.item_conditions, a, cond_b);
    Now_Private->inventory.item_conditions = mPr_SET_ITEM_COND(Now_Private->inventory.item_conditions, b, cond_a);
}

static int pc3ds_hand_swap(int idx) {
    if (Now_Private == NULL) return 0;
    if (idx < 0 || idx >= PC3DS_INV_SLOTS) return 0;
    /* Only ordinary items can be held; presents and quest items stay in the
     * pocket (the real game does the same). */
    if (mPr_GET_ITEM_COND(Now_Private->inventory.item_conditions, idx) != mPr_ITEM_COND_NORMAL) return 0;

    mActor_name_t held = Now_Private->equipment;
    Now_Private->equipment = Now_Private->inventory.pockets[idx];
    Now_Private->inventory.pockets[idx] = held;
    return 1;
}

void pc_3ds_inventory_hand_from_pocket(int idx) {
    pc3ds_hand_swap(idx);
}

void pc_3ds_inventory_hand_to_pocket(int idx) {
    pc3ds_hand_swap(idx);
}

static void pc3ds_fix_name(char* name) {
    int i;
    for (i = PC3DS_INV_NAME_LEN - 1; i > 0; i--) {
        if (name[i] == ' ' || name[i] == '\0') {
            name[i] = '\0';
        } else {
            break;
        }
    }
}

static void pc3ds_fill_slot(Pc3dsInvSlot* s, mActor_name_t item, u32 cond) {
    s->item = item;
    s->cond = (unsigned char)(cond < PC3DS_INV_COND_QUEST ? cond : PC3DS_INV_COND_QUEST);

    if (item == EMPTY_NO) {
        s->cat = PC3DS_INV_CAT_NUM;
        s->article = 0;
        return;
    }

    switch (ITEM_NAME_GET_TYPE(item)) {
        case NAME_TYPE_ITEM1: {
            int c = ITEM_NAME_GET_CAT(item);
            s->cat = (unsigned char)(c >= 0 && c < ITEM1_CAT_NUM ? c : PC3DS_INV_CAT_ETC);
            break;
        }
        case NAME_TYPE_FTR0:
        case NAME_TYPE_FTR1:
            s->cat = PC3DS_INV_CAT_FURNITURE;
            break;
        default:
            s->cat = PC3DS_INV_CAT_ETC;
            break;
    }

    s->article = (unsigned char)(mIN_get_item_article(item) + 1);
    mIN_copy_name_str((u8*)s->name, item);
    pc3ds_fix_name(s->name);
}

void pc_3ds_inventory_update(Pc3dsInvState* st) {
    int i;

    if (st == NULL) return;
    memset(st, 0, sizeof(*st));

    if (Now_Private == NULL) {
        st->ready = 0;
        return;
    }

    st->ready = 1;
    st->bells = Now_Private->inventory.wallet;

    memset(st->player_name, 0, sizeof(st->player_name));
    memset(st->land_name, 0, sizeof(st->land_name));
    memcpy(st->player_name, Now_Private->player_ID.player_name, sizeof(st->player_name) - 1);
    memcpy(st->land_name, Now_Private->player_ID.land_name, sizeof(st->land_name) - 1);
    pc3ds_fix_name(st->player_name);
    pc3ds_fix_name(st->land_name);

    for (i = 0; i < PC3DS_INV_SLOTS; i++) {
        pc3ds_fill_slot(&st->slots[i], Now_Private->inventory.pockets[i],
                        mPr_GET_ITEM_COND(Now_Private->inventory.item_conditions, i));
    }

    pc3ds_fill_slot(&st->hand, Now_Private->equipment, mPr_ITEM_COND_NORMAL);

    /* Letters in the player's inventory. */
    for (i = 0; i < PC3DS_INV_MAIL_SLOTS; i++) {
        Mail_c* mail = &Now_Private->mail[i];
        Pc3dsMailSlot* m = &st->mail[i];
        int icon;

        if (mMl_check_not_used_mail(mail) == TRUE) {
            m->icon = 0xFF; /* unused */
            continue;
        }

        if (mMl_check_send_mail(mail) == TRUE) {
            icon = PC3DS_INV_MAIL_SEND;
        } else if (mail->content.font == mMl_FONT_RECV_PLAYER_PRESENT_READ ||
                   mail->content.font == mMl_FONT_RECV_READ) {
            icon = PC3DS_INV_MAIL_NORMAL2;
        } else {
            icon = PC3DS_INV_MAIL_NORMAL;
        }

        if (mail->present != EMPTY_NO) {
            icon++;
        }

        m->icon = (unsigned char)icon;
        m->present = mail->present;
    }
}
