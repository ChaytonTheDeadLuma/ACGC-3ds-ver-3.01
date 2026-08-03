/* pc_3ds_map.h - read the live town's field/save state for the free-screen map.
 *
 * The original in-game Map submenu (src/game/m_map_ovl.c) builds its display
 * from the current field's acre data plus the save game. That state lives in
 * decompiled-game globals (g_block_type_p, g_block_kind_p, Save_Get(...)) that
 * mod files must not include. pc_3ds_map.c bridges those globals into the
 * plain-C structs below; the demo (or any mod) only includes this header.
 *
 * Coordinate space: the town is a 5x6 grid of interior acres
 * (FG_BLOCK_X_NUM x FG_BLOCK_Z_NUM). (bx, bz) are 0-based interior acres,
 * bx 0..4 left-to-right, bz 0..5 top-to-bottom.
 */
#ifndef PC_3DS_MAP_H
#define PC_3DS_MAP_H

#ifdef __cplusplus
extern "C" {
#endif

#define PC3DS_MAP_X 5
#define PC3DS_MAP_Z 6
#define PC3DS_MAP_HOUSES_MAX 19 /* 4 players + 15 villagers */

enum {
    PC3DS_TERRAIN_OCEAN,
    PC3DS_TERRAIN_BEACH,
    PC3DS_TERRAIN_RIVER,
    PC3DS_TERRAIN_GRASS,
    PC3DS_TERRAIN_BUILDING, /* public building acre (label drawn over it) */
    PC3DS_TERRAIN_BRIDGE,
    PC3DS_TERRAIN_NUM
};

/* Building labels, mirroring the original mMP_LABEL_* set. */
enum {
    PC3DS_LABEL_NONE,
    PC3DS_LABEL_SHOP,
    PC3DS_LABEL_POLICE,
    PC3DS_LABEL_POST,
    PC3DS_LABEL_SHRINE,
    PC3DS_LABEL_STATION,
    PC3DS_LABEL_DUMP,
    PC3DS_LABEL_MUSEUM,
    PC3DS_LABEL_TAILOR,
    PC3DS_LABEL_DOCK,
    PC3DS_LABEL_PLAYER, /* player houses */
    PC3DS_LABEL_NPC,    /* villager houses */
    PC3DS_LABEL_NUM
};

typedef struct {
    unsigned char terrain;  /* PC3DS_TERRAIN_* */
    unsigned char label;    /* PC3DS_LABEL_*, PC3DS_LABEL_NONE if none */
    unsigned char pad[2];
} Pc3dsMapAcre;

typedef struct {
    unsigned char bx;        /* interior acre, 0..PC3DS_MAP_X-1 */
    unsigned char bz;        /* interior acre, 0..PC3DS_MAP_Z-1 */
    unsigned char is_player; /* 1 = player house, 0 = villager */
    unsigned char slot;      /* sub-acre slot 0..2 (offset for stacked icons) */
    char name[8];            /* resident name, NUL-terminated */
} Pc3dsMapHouse;

typedef struct {
    int ready;               /* field/save data valid this frame */
    int player_x;            /* player's current acre */
    int player_z;
    char town_name[9];       /* town name, NUL-terminated */
    Pc3dsMapAcre acres[PC3DS_MAP_Z][PC3DS_MAP_X];
    int house_count;
    Pc3dsMapHouse houses[PC3DS_MAP_HOUSES_MAX];
} Pc3dsMapState;

/* Refill 'st' from the current game state. Safe to call every frame; cheap.
 * If the field isn't loaded yet, 'st->ready' is 0 and the rest is unchanged. */
void pc_3ds_map_update(Pc3dsMapState* st);

#ifdef __cplusplus
}
#endif
#endif /* PC_3DS_MAP_H */
