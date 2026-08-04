/* pc_3ds_inventory.h - read the current player's pockets for the free screen.
 *
 * Bridges the decompiled game's inventory save state (Now_Private->inventory)
 * and item name table into plain-C structs. Mod files only include this header;
 * pc_3ds_inventory.c does the game-side work. Item categories mirror the
 * original ITEM1_CAT_* set (plus furniture). Slots are ordered in the game's
 * pocket order (row-major, 5 wide x 3 tall).
 */
#ifndef PC_3DS_INVENTORY_H
#define PC_3DS_INVENTORY_H

#ifdef __cplusplus
extern "C" {
#endif

#define PC3DS_INV_SLOTS 15
#define PC3DS_INV_MAIL_SLOTS 10
#define PC3DS_INV_NAME_LEN 16

enum {
    PC3DS_INV_CAT_PAPER,
    PC3DS_INV_CAT_MONEY,
    PC3DS_INV_CAT_TOOL,
    PC3DS_INV_CAT_FISH,
    PC3DS_INV_CAT_CLOTH,
    PC3DS_INV_CAT_ETC,
    PC3DS_INV_CAT_CARPET,
    PC3DS_INV_CAT_WALL,
    PC3DS_INV_CAT_FRUIT,
    PC3DS_INV_CAT_PLANT,
    PC3DS_INV_CAT_MINIDISK,
    PC3DS_INV_CAT_DIARY,
    PC3DS_INV_CAT_TICKET,
    PC3DS_INV_CAT_INSECT,
    PC3DS_INV_CAT_PRESENT,
    PC3DS_INV_CAT_KABU,
    PC3DS_INV_CAT_FURNITURE,
    PC3DS_INV_CAT_NUM /* also used for empty slots */
};

/* Item condition, mirroring mPr_ITEM_COND_*. */
enum {
    PC3DS_INV_COND_NORMAL,
    PC3DS_INV_COND_PRESENT, /* wrapped as a present */
    PC3DS_INV_COND_QUEST
};

/* Letter icon variants, mirroring mSM_MAIL_* in m_submenu_ovl.c. */
enum {
    PC3DS_INV_MAIL_NORMAL,       /* received letter (unread) */
    PC3DS_INV_MAIL_PRESENT,      /* received letter with a present attached */
    PC3DS_INV_MAIL_SEND,         /* player-written letter (to send) */
    PC3DS_INV_MAIL_SEND_PRESENT, /* send letter with a present attached */
    PC3DS_INV_MAIL_NORMAL2,      /* received + read letter */
    PC3DS_INV_MAIL_PRESENT2,     /* received + read letter with a present */

    PC3DS_INV_MAIL_NUM
};

typedef struct {
    unsigned short present; /* item attached to the letter, or EMPTY_NO */
    unsigned char  icon;    /* PC3DS_INV_MAIL_* */
} Pc3dsMailSlot;

typedef struct {
    unsigned short item;   /* mActor_name_t */
    unsigned char  cat;    /* PC3DS_INV_CAT_* */
    unsigned char  cond;   /* PC3DS_INV_COND_* */
    unsigned char  article; /* 0 none, 1 a/an/the/some (mIN_ARTICLE_*+1) */
    char           name[PC3DS_INV_NAME_LEN]; /* NUL-terminated */
} Pc3dsInvSlot;

typedef struct {
    int ready;             /* a playable character exists */
    unsigned int bells;    /* wallet amount */
    char player_name[9];   /* player name, NUL-terminated */
    char land_name[9];     /* town name, NUL-terminated */
    Pc3dsInvSlot slots[PC3DS_INV_SLOTS];
    Pc3dsInvSlot hand;     /* item held in the player's hand (saved) */
    Pc3dsMailSlot mail[PC3DS_INV_MAIL_SLOTS];
} Pc3dsInvState;

/* Refill 'st' from the current player. Safe to call every frame. If there is
 * no playable character yet, 'st->ready' is 0. */
void pc_3ds_inventory_update(Pc3dsInvState* st);

/* Swap the items (and their item conditions) between pocket slots 'a' and 'b'.
 * No-op when there is no playable character, for out-of-range slots, or when
 * a == b. Mirrors the in-game "move item in pockets" action: an empty slot is
 * a valid destination, so this both relocates and swaps items. */
void pc_3ds_inventory_move(int a, int b);

/* Move the item in pocket slot 'idx' to the player's hand, bringing whatever
 * was held back into that pocket slot. No-op when there is no playable
 * character, for out-of-range slots, or when 'idx' holds a present or quest
 * item (only ordinary items can be held, matching the real game). */
void pc_3ds_inventory_hand_from_pocket(int idx);

/* Move the item held in the player's hand into pocket slot 'idx', bringing
 * whatever was in that slot into the hand. No-op when there is no playable
 * character, for out-of-range slots, or when 'idx' holds a present or quest
 * item. */
void pc_3ds_inventory_hand_to_pocket(int idx);

#define PC3DS_INV_ICON_W 32
#define PC3DS_INV_ICON_H 32

/* Decode the real in-game 32x32 icon for 'item' (RGBA8, top-left origin) into
 * 'rgba' (PC3DS_INV_ICON_W*PC3DS_INV_ICON_H*4 bytes). Mirrors the original
 * mSM_draw_item selection: haniwa/fossil/unknown/furniture specials, per-item
 * icon via the category tables, or the wrapped-present icon when 'present' is
 * set. Returns 1 on success, 0 if the asset data is not loaded yet. */
int pc_3ds_inventory_icon(unsigned short item, int present, unsigned char* rgba);

#define PC3DS_INV_MAIL_ICON_W 32
#define PC3DS_INV_MAIL_ICON_H 32

/* Decode the real in-game letter icon (RGBA8, top-left origin) for the given
 * PC3DS_INV_MAIL_* variant into 'rgba'. Mirrors the original mSM_draw_mail
 * letter_tex_data_table. Returns 1 on success, 0 if not loaded yet. */
int pc_3ds_inventory_mail_icon(int icon, unsigned char* rgba);

#ifdef __cplusplus
}
#endif
#endif /* PC_3DS_INVENTORY_H */
