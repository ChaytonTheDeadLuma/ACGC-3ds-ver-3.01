/* pc_3ds_ovl_demo.c - Animal Crossing town-map mod on the free screen.
 *
 * Reference mod: the "Map" tab renders the real town map (like the original
 * in-game Map submenu, src/game/m_map_ovl.c) from the live field/save state:
 * terrain tiles, public buildings, villager/player houses and the player's
 * current acre. A stylus drag moves the selection cursor; the info strip shows
 * the selected acre's coordinates and label (building name / residents).
 * The other tabs are placeholders. Uses the pc_3ds_ui toolkit.
 *
 * Delete this file (and its call in pc_3ds_main.c) once real mods exist.
 */
#include <stdio.h>
#include "pc_3ds_overlay.h"
#include "pc_3ds_ui.h"
#include "pc_3ds_map.h"
#include "pc_3ds_inventory.h"

#define TAB_COUNT 5
#define TAB_INV 0
#define TAB_MAP (TAB_COUNT - 1)

static unsigned int s_paper;
static int s_tab = TAB_MAP;
static int s_sel_bx = 2;
static int s_sel_bz = 3;
static int s_frame = 0;
static char s_info[96];

static const char* const s_tabs[TAB_COUNT] = {
    "Inventory", "Letters", "Fish", "Bugs", "Map"
};

static const unsigned int s_tab_cols[TAB_COUNT] = {
    0x66CC33FF, 0xFF6666FF, 0x66CCCCFF, 0xFFCC33FF, 0xFF9933FF
};

/* Terrain -> tile colour (0xRRGGBBAA). */
static const unsigned int s_terrain_col[PC3DS_TERRAIN_NUM] = {
    0x4A8FD9FF, /* ocean   */
    0xEBD9A5FF, /* beach   */
    0x7FC7EBFF, /* river   */
    0x66C34AFF, /* grass   */
    0xC9A96BFF, /* building pad */
    0xA5733FFF  /* bridge  */
};

/* Building label -> text (single- or two-word names). */
static const char* const s_label_words[PC3DS_LABEL_NUM] = {
    NULL,           /* NONE */
    "Shop",         /* SHOP */
    "Police St.",   /* POLICE */
    "Post Office",  /* POST */
    "Wishing Well", /* SHRINE */
    "Train St.",    /* STATION */
    "Dump",         /* DUMP */
    "Museum",       /* MUSEUM */
    "Tailor",       /* TAILOR */
    "Dock",         /* DOCK */
    NULL,           /* PLAYER (resident names) */
    NULL            /* NPC (resident names) */
};

/* Deterministic PRNG so the procedural textures look identical every boot. */
static unsigned int s_rng = 0x9E3779B9u;
static unsigned int rng_next(void) {
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static void make_paper(unsigned char* px, int w, int h) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int n = (int)(rng_next() & 0x1F) - 16;
            int o = (y * w + x) * 4;
            px[o + 0] = (unsigned char)clamp255(0xED + n);
            px[o + 1] = (unsigned char)clamp255(0xDC + n);
            px[o + 2] = (unsigned char)clamp255(0xC0 + n);
            px[o + 3] = 0xFF;
        }
}

static Pc3dsMapState s_map;

/* Draw a small house icon (roof + body) centred on (cx, cy). */
static void draw_house_icon(float cx, float cy, unsigned int col) {
    pc_ovl_rect(cx - 4, cy - 3, 9, 7, col);              /* body */
    pc_ovl_rect(cx - 5, cy - 6, 11, 3, 0x00000080);      /* roof shadow */
    pc_ovl_rect(cx - 4, cy - 5, 9, 3, col);              /* roof */
    pc_ovl_rect(cx - 1, cy + 1, 3, 3, 0x000000AA);       /* door */
}

/* Draw a small upward location pin under (cx, cy). */
static void draw_pin(float cx, float cy, unsigned int col) {
    pc_ovl_rect(cx - 1, cy - 7, 3, 8, col);              /* stalk */
    pc_ovl_rect(cx - 4, cy - 7, 9, 3, col);              /* head */
    pc_ovl_rect(cx - 6, cy - 4, 13, 4, col);             /* base */
}

static void build_info(void) {
    const Pc3dsMapAcre* a = &s_map.acres[s_sel_bz][s_sel_bx];
    char* p = s_info;
    int first = 1;
    int n;
    int i;

    n = snprintf(p, sizeof(s_info), "%d-%c", s_sel_bx + 1, 'A' + s_sel_bz);
    p += n;

    switch (a->label) {
        case PC3DS_LABEL_PLAYER:
        case PC3DS_LABEL_NPC:
            /* List the residents whose house sits on this acre. */
            for (i = 0; i < s_map.house_count; i++) {
                if (s_map.houses[i].bx == s_sel_bx && s_map.houses[i].bz == s_sel_bz) {
                    n = snprintf(p, (size_t)(s_info + sizeof(s_info) - p), "%s%s",
                                 first ? ": " : ", ", s_map.houses[i].name);
                    p += n;
                    first = 0;
                }
            }
            break;
        case PC3DS_LABEL_NONE:
            break;
        default:
            n = snprintf(p, (size_t)(s_info + sizeof(s_info) - p), ": %s",
                         s_label_words[a->label] != NULL ? s_label_words[a->label] : "");
            p += n;
            break;
    }

    if (s_sel_bx == s_map.player_x && s_sel_bz == s_map.player_z) {
        n = snprintf(p, (size_t)(s_info + sizeof(s_info) - p), "  (you are here)");
        p += n;
    }
}

static void draw_map(int W, int H) {
    int cell;
    int gw;
    int gh;
    int gx;
    int gy;
    int tx;
    int ty;
    int bz;
    int bx;
    int i;

    pc_3ds_map_update(&s_map);
    if (!s_map.ready) {
        pc_ovl_text(8, 60, "field not loaded yet", 1.0f, 0x5B3A1EFF);
        return;
    }

    /* Title: town name. */
    {
        float tw;
        pc_ovl_text_size(s_map.town_name, 1.0f, &tw, NULL);
        pc_ovl_text(((float)W - tw) * 0.5f, 22.0f, s_map.town_name, 1.0f, 0x5B3A1EFF);
    }

    /* Map grid layout (info strip at the bottom). */
    cell = (H - 62) / PC3DS_MAP_Z;
    if (cell < 10) cell = 10;
    gw = cell * PC3DS_MAP_X;
    gh = cell * PC3DS_MAP_Z;
    gx = (W - gw) / 2;
    gy = 44;

    /* Acre coordinate labels: numbers across the top, letters down the left. */
    for (bx = 0; bx < PC3DS_MAP_X; bx++) {
        char n[2];
        float tw;
        n[0] = (char)('1' + bx);
        n[1] = '\0';
        pc_ovl_text_size(n, 1.0f, &tw, NULL);
        pc_ovl_text((float)(gx + bx * cell) + cell * 0.5f - tw * 0.5f,
                    (float)gy - 12.0f, n, 1.0f, 0x5B3A1EFF);
    }
    for (bz = 0; bz < PC3DS_MAP_Z; bz++) {
        char n[2];
        float th;
        n[0] = (char)('A' + bz);
        n[1] = '\0';
        pc_ovl_text_size(n, 1.0f, NULL, &th);
        pc_ovl_text((float)gx - 10.0f,
                    (float)(gy + bz * cell) + cell * 0.5f - th * 0.5f, n, 1.0f,
                    0x5B3A1EFF);
    }

    /* Selection follows the stylus. */
    pc_ui_touch_pos(&tx, &ty);
    if (pc_ui_touch_down() && tx >= gx && tx < gx + gw && ty >= gy && ty < gy + gh) {
        int c = (tx - gx) / cell;
        int r = (ty - gy) / cell;
        if (c >= 0 && c < PC3DS_MAP_X) s_sel_bx = c;
        if (r >= 0 && r < PC3DS_MAP_Z) s_sel_bz = r;
    }

    /* Terrain tiles. */
    pc_ovl_rect((float)gx - 2, (float)gy - 2, (float)gw + 4, (float)gh + 4, 0x6B4A2BFF);
    for (bz = 0; bz < PC3DS_MAP_Z; bz++) {
        for (bx = 0; bx < PC3DS_MAP_X; bx++) {
            const Pc3dsMapAcre* a = &s_map.acres[bz][bx];
            float x = (float)(gx + bx * cell);
            float y = (float)(gy + bz * cell);
            pc_ovl_rect(x + 1, y + 1, (float)cell - 2, (float)cell - 2,
                        s_terrain_col[a->terrain]);
        }
    }

    /* Public building icons. */
    for (bz = 0; bz < PC3DS_MAP_Z; bz++) {
        for (bx = 0; bx < PC3DS_MAP_X; bx++) {
            const Pc3dsMapAcre* a = &s_map.acres[bz][bx];
            if (a->label > PC3DS_LABEL_NONE && a->label <= PC3DS_LABEL_DOCK) {
                float cx = (float)(gx + bx * cell) + cell * 0.5f;
                float cy = (float)(gy + bz * cell) + cell * 0.5f;
                pc_ovl_rect(cx - 6, cy - 5, 12, 9, 0x7A4A22FF); /* shop body */
                pc_ovl_rect(cx - 7, cy - 8, 14, 3, 0x7A4A22FF); /* roof */
            }
        }
    }

    /* Houses (players + villagers). Select an acre to see who lives there in
     * the info strip below. */
    for (i = 0; i < s_map.house_count; i++) {
        const Pc3dsMapHouse* h = &s_map.houses[i];
        static const float sox[3] = { 0.0f, 6.0f, -6.0f };
        static const float soy[3] = { 0.0f, -4.0f, 4.0f };
        float hx = (float)(gx + h->bx * cell) + cell * 0.5f + sox[h->slot];
        float hy = (float)(gy + h->bz * cell) + cell * 0.5f + soy[h->slot];

        draw_house_icon(hx, hy, h->is_player ? 0xFFB6C1FF : 0xFFFFFFE8);
    }

    /* Player location pin. */
    {
        float cx = (float)(gx + s_map.player_x * cell) + cell * 0.5f;
        float cy = (float)(gy + s_map.player_z * cell) + cell * 0.5f;
        int blink = (s_frame >> 3) & 1;
        if (blink)
            draw_pin(cx, cy, 0xFF3333FF);
    }

    /* Selection cursor: gently pulsing box outline (slow alpha cycle,
     * mirroring the original 18-frame cursor animation). */
    {
        float x = (float)(gx + s_sel_bx * cell);
        float y = (float)(gy + s_sel_bz * cell);
        int ph = s_frame % 20;
        int alpha = 0x70 + (ph < 10 ? ph * 14 : (19 - ph) * 14);
        if (alpha > 0xFF) alpha = 0xFF;
        unsigned int c = (unsigned int)(0xFFFFFF00 | alpha);
        pc_ovl_rect(x, y, (float)cell, 2.0f, c);
        pc_ovl_rect(x, y + (float)cell - 2, (float)cell, 2.0f, c);
        pc_ovl_rect(x, y, 2.0f, (float)cell, c);
        pc_ovl_rect(x + (float)cell - 2, y, 2.0f, (float)cell, c);
    }

    /* Info strip: selected acre coordinates + label. */
    build_info();
    pc_ovl_rect(4, (float)H - 18, (float)W - 8, 16, 0x00000099);
    pc_ovl_text(8, (float)H - 17, s_info, 1.0f, 0xFFFFFFFF);
}

/* ---- Inventory tab ---- */

static int s_inv_sel = 0;      /* 0..14 pockets, 15..24 letters */
static Pc3dsInvState s_inv;

static const char* const s_inv_cat_name[PC3DS_INV_CAT_NUM] = {
    "Letter", "Money", "Tool", "Fish", "Clothing", "Item", "Carpet",
    "Wallpaper", "Fruit", "Flower", "Music", "Diary", "Ticket",
    "Insect", "Present", "Turnip", "Furniture"
};

static const char* const s_inv_article[6] = {
    "", "A ", "An ", "The ", "Some ", ""
};

static const char* const s_mail_desc[PC3DS_INV_MAIL_NUM] = {
    "Letter", "Letter + present", "Send letter", "Send letter + present",
    "Read letter", "Read letter + present"
};

/* Per-slot cached icon textures (real 32x32 ROM icons, decoded once per item). */
static unsigned int s_slot_tex[PC3DS_INV_SLOTS];
static unsigned short s_slot_item[PC3DS_INV_SLOTS];
static unsigned char s_slot_cond[PC3DS_INV_SLOTS];

/* Per-letter cached icon textures. */
static unsigned int s_mail_tex[PC3DS_INV_MAIL_SLOTS];
static unsigned char s_mail_icon[PC3DS_INV_MAIL_SLOTS];

static void draw_inventory(int W, int H) {
    const int SZ = 42, GAP = 5, ROWS = 3, COLS = 5;
    const int gw = COLS * SZ + (COLS - 1) * GAP;
    const int gh = ROWS * SZ + (ROWS - 1) * GAP;
    const int gx = 9;
    const int gy = 50;
    const int MAIL_SZ = 28, MAIL_GAP = 4, MAIL_COLS = 2, MAIL_ROWS = 5;
    const int mgw = MAIL_COLS * MAIL_SZ + (MAIL_COLS - 1) * MAIL_GAP;
    const int mgh = MAIL_ROWS * MAIL_SZ + (MAIL_ROWS - 1) * MAIL_GAP;
    const int mgx = gx + gw + 9;
    const int mgy = 40;
    char b[64];
    float tw;
    int i, tx, ty;

    pc_3ds_inventory_update(&s_inv);

    /* Header: town + player name on the left, wallet on the right. */
    snprintf(b, sizeof(b), "%s of %s", s_inv.player_name, s_inv.land_name);
    pc_ovl_text(8, 22, b, 1.0f, 0x5B3A1EFF);
    snprintf(b, sizeof(b), "Bells: %u", s_inv.bells);
    pc_ovl_text_size(b, 1.0f, &tw, NULL);
    pc_ovl_text((float)W - tw - 8, 22, b, 1.0f, 0xE8A800FF);

    if (!s_inv.ready) {
        pc_ovl_text(8, 60, "no player yet", 1.0f, 0x5B3A1EFF);
        return;
    }

    /* Select via touch: pockets grid or letters grid. */
    pc_ui_touch_pos(&tx, &ty);
    if (pc_ui_touch_down()) {
        if (tx >= gx && tx < gx + gw && ty >= gy && ty < gy + gh) {
            int c = (tx - gx) / (SZ + GAP);
            int r = (ty - gy) / (SZ + GAP);
            if (c >= 0 && c < COLS && r >= 0 && r < ROWS) s_inv_sel = r * COLS + c;
        } else if (tx >= mgx && tx < mgx + mgw && ty >= mgy && ty < mgy + mgh) {
            int c = (tx - mgx) / (MAIL_SZ + MAIL_GAP);
            int r = (ty - mgy) / (MAIL_SZ + MAIL_GAP);
            if (c >= 0 && c < MAIL_COLS && r >= 0 && r < MAIL_ROWS) s_inv_sel = PC3DS_INV_SLOTS + r * MAIL_COLS + c;
        }
    }

    /* Pockets slot grid (5x3, left side). */
    for (i = 0; i < PC3DS_INV_SLOTS; i++) {
        const Pc3dsInvSlot* s = &s_inv.slots[i];
        float x = (float)(gx + (i % COLS) * (SZ + GAP));
        float y = (float)(gy + (i / COLS) * (SZ + GAP));
        float cx = x + SZ * 0.5f;
        int present = (s->cond == PC3DS_INV_COND_PRESENT);

        pc_ovl_rect(x, y, SZ, SZ, 0x6B4A2BFF);
        pc_ovl_rect(x + 1, y + 1, SZ - 2, SZ - 2, 0xF0E4C8FF);

        if (s->cat == PC3DS_INV_CAT_NUM) {
            if (s_slot_tex[i]) {
                pc_ovl_tex_release(s_slot_tex[i]);
                s_slot_tex[i] = 0;
            }
            s_slot_item[i] = 0;
            s_slot_cond[i] = 0;
            continue;
        }

        /* (Re)decode + upload the real icon when the slot content changed. */
        if (s_slot_item[i] != s->item || s_slot_cond[i] != present) {
            unsigned char px[PC3DS_INV_ICON_W * PC3DS_INV_ICON_H * 4];
            if (s_slot_tex[i]) {
                pc_ovl_tex_release(s_slot_tex[i]);
                s_slot_tex[i] = 0;
            }
            if (pc_3ds_inventory_icon(s->item, present, px)) {
                s_slot_tex[i] = pc_ovl_tex_register(px, PC3DS_INV_ICON_W, PC3DS_INV_ICON_H);
            }
            s_slot_item[i] = s->item;
            s_slot_cond[i] = (unsigned char)present;
        }

        if (s_slot_tex[i]) {
            const float ISZ = 40.0f;
            pc_ovl_tex_rect(s_slot_tex[i], cx - ISZ * 0.5f, y + (SZ - ISZ) * 0.5f, ISZ, ISZ,
                            0, 0, 1, 1, 0xFFFFFFFF);
        }
    }

    /* Letter grid (2x5, right side). */
    for (i = 0; i < PC3DS_INV_MAIL_SLOTS; i++) {
        const Pc3dsMailSlot* m = &s_inv.mail[i];
        float x = (float)(mgx + (i % MAIL_COLS) * (MAIL_SZ + MAIL_GAP));
        float y = (float)(mgy + (i / MAIL_COLS) * (MAIL_SZ + MAIL_GAP));
        float cx = x + MAIL_SZ * 0.5f;

        pc_ovl_rect(x, y, MAIL_SZ, MAIL_SZ, 0x6B4A2BFF);
        pc_ovl_rect(x + 1, y + 1, MAIL_SZ - 2, MAIL_SZ - 2, 0xFFFFFFF0);

        if (m->icon == 0xFF) {
            if (s_mail_tex[i]) {
                pc_ovl_tex_release(s_mail_tex[i]);
                s_mail_tex[i] = 0;
            }
            s_mail_icon[i] = 0xFF;
            continue;
        }

        /* (Re)decode + upload the letter icon when it changed. */
        if (s_mail_icon[i] != m->icon) {
            unsigned char px[PC3DS_INV_MAIL_ICON_W * PC3DS_INV_MAIL_ICON_H * 4];
            if (s_mail_tex[i]) {
                pc_ovl_tex_release(s_mail_tex[i]);
                s_mail_tex[i] = 0;
            }
            if (pc_3ds_inventory_mail_icon(m->icon, px)) {
                s_mail_tex[i] = pc_ovl_tex_register(px, PC3DS_INV_MAIL_ICON_W, PC3DS_INV_MAIL_ICON_H);
            }
            s_mail_icon[i] = m->icon;
        }

        if (s_mail_tex[i]) {
            const float ISZ = 26.0f;
            pc_ovl_tex_rect(s_mail_tex[i], cx - ISZ * 0.5f, y + (MAIL_SZ - ISZ) * 0.5f, ISZ, ISZ,
                            0, 0, 1, 1, 0xFFFFFFFF);
        }
    }

    /* Selected slot: pulsing white outline. */
    if (s_inv_sel < PC3DS_INV_SLOTS) {
        float x = (float)(gx + (s_inv_sel % COLS) * (SZ + GAP));
        float y = (float)(gy + (s_inv_sel / COLS) * (SZ + GAP));
        int ph = s_frame % 20;
        int alpha = 0x70 + (ph < 10 ? ph * 14 : (19 - ph) * 14);
        unsigned int c;
        if (alpha > 0xFF) alpha = 0xFF;
        c = (unsigned int)(0xFFFFFF00 | alpha);
        pc_ovl_rect(x, y, SZ, 2, c);
        pc_ovl_rect(x, y + SZ - 2, SZ, 2, c);
        pc_ovl_rect(x, y, 2, SZ, c);
        pc_ovl_rect(x + SZ - 2, y, 2, SZ, c);
    } else {
        int mi = s_inv_sel - PC3DS_INV_SLOTS;
        float x = (float)(mgx + (mi % MAIL_COLS) * (MAIL_SZ + MAIL_GAP));
        float y = (float)(mgy + (mi / MAIL_COLS) * (MAIL_SZ + MAIL_GAP));
        int ph = s_frame % 20;
        int alpha = 0x70 + (ph < 10 ? ph * 14 : (19 - ph) * 14);
        unsigned int c;
        if (alpha > 0xFF) alpha = 0xFF;
        c = (unsigned int)(0xFFFFFF00 | alpha);
        pc_ovl_rect(x, y, MAIL_SZ, 2, c);
        pc_ovl_rect(x, y + MAIL_SZ - 2, MAIL_SZ, 2, c);
        pc_ovl_rect(x, y, 2, MAIL_SZ, c);
        pc_ovl_rect(x + MAIL_SZ - 2, y, 2, MAIL_SZ, c);
    }

    /* Info strip: article + name + category of the selected slot. */
    if (s_inv_sel < PC3DS_INV_SLOTS) {
        const Pc3dsInvSlot* s = &s_inv.slots[s_inv_sel];
        const char* art = s->article < 5 ? s_inv_article[s->article] : "";
        if (s->cat == PC3DS_INV_CAT_NUM) {
            snprintf(b, sizeof(b), "Pocket %d - empty", s_inv_sel + 1);
        } else if (s->cond == PC3DS_INV_COND_PRESENT) {
            snprintf(b, sizeof(b), "%s%s - Present", art, s->name);
        } else if (s->cond == PC3DS_INV_COND_QUEST) {
            snprintf(b, sizeof(b), "%s%s - %s (quest item)", art, s->name,
                     s_inv_cat_name[s->cat]);
        } else {
            snprintf(b, sizeof(b), "%s%s - %s", art, s->name,
                     s_inv_cat_name[s->cat]);
        }
    } else {
        int mi = s_inv_sel - PC3DS_INV_SLOTS;
        const Pc3dsMailSlot* m = &s_inv.mail[mi];
        if (m->icon == 0xFF) {
            snprintf(b, sizeof(b), "Letter %d - empty", mi + 1);
        } else if (m->present != 0) {
            snprintf(b, sizeof(b), "Letter %d - %s (item %d)", mi + 1,
                     s_mail_desc[m->icon], m->present);
        } else {
            snprintf(b, sizeof(b), "Letter %d - %s", mi + 1, s_mail_desc[m->icon]);
        }
    }
    pc_ovl_rect(4, (float)H - 18, (float)W - 8, 16, 0x00000099);
    pc_ovl_text(8, (float)H - 17, b, 1.0f, 0xFFFFFFFF);
}

static void draw_placeholder(int W, int H) {
    char buf[48];
    float tw;
    snprintf(buf, sizeof(buf), "%s - not implemented yet", s_tabs[s_tab]);
    pc_ovl_text_size(buf, 1.0f, &tw, NULL);
    pc_ovl_text(((float)W - tw) * 0.5f, 60.0f, buf, 1.0f, 0x5B3A1EFF);
    pc_ovl_text_size("select the Map tab", 1.0f, &tw, NULL);
    pc_ovl_text(((float)W - tw) * 0.5f, 72.0f, "select the Map tab", 1.0f, 0x888888FF);
}

static void ovl_demo_draw(void) {
    int W, H;
    int t;

    pc_ovl_screen_size(&W, &H);
    pc_ui_begin();
    s_frame++;

    pc_ovl_tex_rect(s_paper, 0, 0, (float)W, (float)H, 0, 0, 1, 1, 0xFFFFFFFF);

    t = pc_ui_tabs(s_tabs, s_tab_cols, TAB_COUNT, 0, 0, (float)W, 20.0f, s_tab,
                   0xFFFFFFFF, 1.0f);
    if (t >= 0) s_tab = t;

    if (s_tab == TAB_MAP) {
        draw_map(W, H);
    } else if (s_tab == TAB_INV) {
        draw_inventory(W, H);
    } else {
        draw_placeholder(W, H);
    }
}

void pc_3ds_ovl_demo_init(void) {
    static unsigned char paper_px[128 * 128 * 4];
    s_rng = 0x9E3779B9u;
    make_paper(paper_px, 128, 128);
    s_paper = pc_ovl_tex_register(paper_px, 128, 128);
    pc_ovl_add_draw_callback(ovl_demo_draw);
}
