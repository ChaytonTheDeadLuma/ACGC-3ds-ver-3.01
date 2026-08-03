/* pc_3ds_map.c - bridge from the decompiled game's field/save state to the
 * plain-C structs in pc_3ds_map.h.
 *
 * This TU intentionally includes decompiled-game headers (types.h, m_*.h) so
 * it can reach g_block_type_p/g_block_kind_p, the save data (Save_Get/Common_Get)
 * and the field API. It mirrors the data-gathering logic of the original Map
 * submenu (mMP_set_init_data / mMP_set_field_data / mMP_set_house_data in
 * src/game/m_map_ovl.c). It MUST NOT include libctru (type collisions), and it
 * must not be included from mod files - they should use pc_3ds_map.h.
 */
#include <string.h>
#include "types.h"
#include "game.h"
#include "m_lib.h"
#include "m_field_make.h"
#include "m_field_info.h"
#include "m_random_field_h.h"
#include "m_common_data.h"
#include "m_player_lib.h"
#include "m_private.h"
#include "m_npc.h"
#include "pc_3ds_map.h"

/* --- terrain class from the acre's block type (mFM_BLOCK_TYPE_*) --- */

static unsigned char pc3ds_terrain(u8 type) {
    switch (type) {
        case mFM_BLOCK_TYPE_OCEAN:
        case mFM_BLOCK_TYPE_OCEAN_2:
        case mFM_BLOCK_TYPE_OCEAN_3:
        case mFM_BLOCK_TYPE_OCEAN_4:
        case mFM_BLOCK_TYPE_OCEAN_5:
        case mFM_BLOCK_TYPE_OCEAN_6:
        case mFM_BLOCK_TYPE_OCEAN_7:
        case mFM_BLOCK_TYPE_OCEAN_8:
        case mFM_BLOCK_TYPE_SEA_EXCEPTIONAL:
        case mFM_BLOCK_TYPE_ISLAND_LEFT:
        case mFM_BLOCK_TYPE_ISLAND_RIGHT:
        case mFM_BLOCK_TYPE_PORT:
        case mFM_BLOCK_TYPE_BORDER_CLIFF_OCEAN_LEFT:
        case mFM_BLOCK_TYPE_BORDER_CLIFF_OCEAN_RIGHT:
            return PC3DS_TERRAIN_OCEAN;

        case mFM_BLOCK_TYPE_BEACH:
        case mFM_BLOCK_TYPE_BEACH_RIVER:
        case mFM_BLOCK_TYPE_BEACH_RIVER_BRIDGE:
            return PC3DS_TERRAIN_BEACH;

        case mFM_BLOCK_TYPE_RIVER_SOUTH:
        case mFM_BLOCK_TYPE_RIVER_EAST:
        case mFM_BLOCK_TYPE_RIVER_WEST:
        case mFM_BLOCK_TYPE_RIVER_SOUTH_EAST:
        case mFM_BLOCK_TYPE_RIVER_EAST_SOUTH:
        case mFM_BLOCK_TYPE_RIVER_SOUTH_WEST:
        case mFM_BLOCK_TYPE_RIVER_WEST_SOUTH:
        case mFM_BLOCK_TYPE_RIVER_SOUTH_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_EAST_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_WEST_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_SOUTH_EAST_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_EAST_SOUTH_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_SOUTH_WEST_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_WEST_SOUTH_BRIDGE:
        case mFM_BLOCK_TYPE_POOL_SOUTH:
        case mFM_BLOCK_TYPE_POOL_EAST:
        case mFM_BLOCK_TYPE_POOL_WEST:
        case mFM_BLOCK_TYPE_POOL_SOUTH_EAST:
        case mFM_BLOCK_TYPE_POOL_EAST_SOUTH:
        case mFM_BLOCK_TYPE_POOL_SOUTH_WEST:
        case mFM_BLOCK_TYPE_POOL_WEST_SOUTH:
        case mFM_BLOCK_TYPE_TRACKS_RIVER:
        case mFM_BLOCK_TYPE_TRACKS_RIVER_BRIDGE:
        case mFM_BLOCK_TYPE_WATERFALL_STRAIGHT_CLIFF_HORIZONTAL:
        case mFM_BLOCK_TYPE_WATERFALL_STRAIGHT_CLIFF_BOTTOM_RIGHT_CORNER:
        case mFM_BLOCK_TYPE_WATERFALL_STRAIGHT_CLIFF_TOP_LEFT_CORNER:
        case mFM_BLOCK_TYPE_WATERFALL_EAST_CLIFF_BOTTOM_RIGHT_CORNER:
        case mFM_BLOCK_TYPE_WATERFALL_EAST_CLIFF_VERTICAL_RIGHT:
        case mFM_BLOCK_TYPE_WATERFALL_WEST_CLIFF_VERTICAL_LEFT:
        case mFM_BLOCK_TYPE_WATERFALL_WEST_CLIFF_BOTTOM_LEFT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_VERTICAL_RIGHT:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_TOP_RIGHT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_VERTICAL_LEFT:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_BOTTOM_LEFT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_HORIZONTAL:
        case mFM_BLOCK_TYPE_RIVER_EAST_CLIFF_TOP_RIGHT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_EAST_CLIFF_TOP_LEFT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_WEST_CLIFF_HORIZONTAL:
        case mFM_BLOCK_TYPE_RIVER_WEST_CLIFF_TOP_RIGHT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_WEST_CLIFF_TOP_LEFT_CORNER:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_HORIZONTAL_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_VERTICAL_RIGHT_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_TOP_RIGHT_CORNER_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_VERTICAL_LEFT_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_STRAIGHT_CLIFF_BOTTOM_LEFT_CORNER_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_EAST_CLIFF_TOP_RIGHT_CORNER_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_EAST_CLIFF_TOP_LEFT_CORNER_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_WEST_CLIFF_HORIZONTAL_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_WEST_CLIFF_TOP_RIGHT_CORNER_BRIDGE:
        case mFM_BLOCK_TYPE_RIVER_WEST_CLIFF_TOP_LEFT_CORNER_BRIDGE:
            return PC3DS_TERRAIN_RIVER;

        case mFM_BLOCK_TYPE_TRACKS_STATION:
        case mFM_BLOCK_TYPE_TRACKS_DUMP:
        case mFM_BLOCK_TYPE_TRACKS_SHOP:
        case mFM_BLOCK_TYPE_SHRINE:
        case mFM_BLOCK_TYPE_TRACKS_POST_OFFICE:
        case mFM_BLOCK_TYPE_POLICE_BOX:
        case mFM_BLOCK_TYPE_MUSEUM:
        case mFM_BLOCK_TYPE_NEEDLEWORK:
        case mFM_BLOCK_TYPE_PLAYER_HOUSE:
            return PC3DS_TERRAIN_BUILDING;

        default:
            return PC3DS_TERRAIN_GRASS;
    }
}

/* --- public update ------------------------------------------------------ */

static void pc3ds_trim_name(char* name) {
    int i;
    for (i = 7; i > 0; i--) {
        if (name[i - 1] == ' ' || name[i - 1] == '\0') {
            name[i - 1] = '\0';
        } else {
            break;
        }
    }
}

void pc_3ds_map_update(Pc3dsMapState* st) {
    int bx;
    int bz;
    int i;

    if (st == NULL || mFI_CheckFieldData() == FALSE || g_block_type_p == NULL ||
        g_block_kind_p == NULL) {
        if (st != NULL) st->ready = 0;
        return;
    }

    /* Interior acre grid (5 wide x 6 tall). */
    for (bz = 0; bz < PC3DS_MAP_Z; bz++) {
        for (bx = 0; bx < PC3DS_MAP_X; bx++) {
            int block = BLOCKXZ_2_BLOCKIDX(bx + 1, bz + 1);
            int kind = g_block_kind_p[block];
            Pc3dsMapAcre* acre = &st->acres[bz][bx];

            acre->terrain = pc3ds_terrain(g_block_type_p[block]);
            acre->label = PC3DS_LABEL_NONE;

            /* Extra bridge: a placed bridge swaps the river tile for a bridge
             * pad (mirrors mMP_make_max_no_table). */
            if (acre->terrain == PC3DS_TERRAIN_RIVER && Save_Get(bridge.exists) &&
                Save_Get(bridge.block_x) == bx + 1 && Save_Get(bridge.block_z) == bz + 1) {
                acre->terrain = PC3DS_TERRAIN_BRIDGE;
            }

            /* Building labels from the acre's kind bits (mMP_set_field_data). */
            if (kind & mRF_BLOCKKIND_SHOP) acre->label = PC3DS_LABEL_SHOP;
            else if (kind & mRF_BLOCKKIND_POLICE) acre->label = PC3DS_LABEL_POLICE;
            else if (kind & mRF_BLOCKKIND_POSTOFFICE) acre->label = PC3DS_LABEL_POST;
            else if (kind & mRF_BLOCKKIND_SHRINE) acre->label = PC3DS_LABEL_SHRINE;
            else if (kind & mRF_BLOCKKIND_STATION) acre->label = PC3DS_LABEL_STATION;
            else if (kind & mRF_BLOCKKIND_DUMP) acre->label = PC3DS_LABEL_DUMP;
            else if (kind & mRF_BLOCKKIND_MUSEUM) acre->label = PC3DS_LABEL_MUSEUM;
            else if (kind & mRF_BLOCKKIND_TAILORS) acre->label = PC3DS_LABEL_TAILOR;
            else if (kind & mRF_BLOCKKIND_DOCK) acre->label = PC3DS_LABEL_DOCK;
        }
    }

    /* Town name. */
    for (i = 0; i < 8; i++)
        st->town_name[i] = (char)Save_Get(land_info.name[i]);
    st->town_name[8] = '\0';
    for (i = 7; i >= 0 && (st->town_name[i] == ' ' || st->town_name[i] == '\0'); i--)
        st->town_name[i] = '\0';

    /* Player's current acre (mMP_set_init_data): use the exit door position
     * while in a building, else the player's world position. */
    if (Common_Get(field_type) != mFI_FIELDTYPE2_FG && Common_Get(door_data.next_scene_id) != 0) {
        xyz_t pos;
        xyz_t_move_s_xyz(&pos, Common_GetPointer(structure_exit_door_data.exit_position));
        mFI_Wpos2BlockNum(&bx, &bz, pos);
        st->player_x = bx - 1;
        st->player_z = bz - 1;
    } else {
        PLAYER_ACTOR* player = GET_PLAYER_ACTOR_NOW();
        if (player != NULL) {
            mFI_Wpos2BlockNum(&bx, &bz, player->actor_class.world.position);
            st->player_x = bx - 1;
            st->player_z = bz - 1;
        }
    }
    if (st->player_x < 0) st->player_x = 0;
    if (st->player_x >= PC3DS_MAP_X) st->player_x = PC3DS_MAP_X - 1;
    if (st->player_z < 0) st->player_z = 0;
    if (st->player_z >= PC3DS_MAP_Z) st->player_z = PC3DS_MAP_Z - 1;

    /* Houses (mMP_set_house_data). Player houses sit on the fixed player acre;
     * villager houses on their home acre. */
    st->house_count = 0;

    {
        int slot_count[PC3DS_MAP_Z][PC3DS_MAP_X] = { { 0 } };
        Private_c* priv = Save_Get(private_data);
        for (i = 0; i < PLAYER_NUM && st->house_count < PC3DS_MAP_HOUSES_MAX; i++, priv++) {
            if (mPr_CheckPrivate(priv) == TRUE) {
                Pc3dsMapHouse* h = &st->houses[st->house_count++];
                h->bx = 2;
                h->bz = 1;
                h->is_player = 1;
                h->slot = (unsigned char)(slot_count[1][2] < 3 ? slot_count[1][2] : 2);
                slot_count[1][2]++;
                mPr_CopyPlayerName((u8*)h->name, priv->player_ID.player_name);
                h->name[7] = '\0';
                pc3ds_trim_name(h->name);
            }
        }
    }

    {
        int slot_count[PC3DS_MAP_Z][PC3DS_MAP_X] = { { 0 } };
        Animal_c* animal = Save_Get(animals);
        for (i = 0; i < ANIMAL_NUM_MAX && st->house_count < PC3DS_MAP_HOUSES_MAX; i++, animal++) {
            if (mNpc_CheckFreeAnimalInfo(animal) == FALSE) {
                Pc3dsMapHouse* h = &st->houses[st->house_count++];
                Anmhome_c* home = &animal->home_info;
                int hb = home->block_z - 1;
                int hx = home->block_x - 1;
                h->bx = (unsigned char)hx;
                h->bz = (unsigned char)hb;
                h->is_player = 0;
                h->slot = (unsigned char)(slot_count[hb][hx] < 3 ? slot_count[hb][hx] : 2);
                slot_count[hb][hx]++;
                mNpc_GetNpcWorldNameAnm((u8*)h->name, &animal->id);
                h->name[7] = '\0';
                pc3ds_trim_name(h->name);
            }
        }
    }

    st->ready = 1;
}
