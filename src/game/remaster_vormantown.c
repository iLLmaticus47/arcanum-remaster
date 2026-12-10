// REMASTER: Module integration (Vormantown, Dusty Dunes), game side.
//
// Enemy scaling: the modules were made for multiplayer parties or new
// characters, and in the single-player campaign the player may come at any
// level. Each time the player arrives on one of their maps
// (`teleport_process`) or gains a level there (`level_recalc`), every living
// enemy in memory below the player's level is raised to it. Enemies kept in
// sector files come into memory only with their sector, so a sector raises
// its own as it loads (`sector_load_game`).
// An enemy is an NPC that attacks on sight (`ONF_KOS`) or is a monster, undead,
// demon or machine, and is nobody's follower; townsfolk and named characters
// keep their own stats. Enemies at or above the player's level stay as they are.
//
// Per level gained: +2 hit points through the level itself (`sub_43D630`), and
// in steps of the new level against the old one +1 strength per 4 levels, +1
// dexterity per 6 levels and +1 point of melee, dodge, bow and throwing per 3
// levels (a point the key stat doesn't allow is left out, as for the player).
// The steps telescope: raising 5 -> 9 -> 13 gives the same as 5 -> 13.
//
// Everything lands in ordinary object fields, which the map keeps in the save
// like any other change: the save format is untouched. Loading a save scales
// nothing that was scaled before, so outside these maps, and in them once the
// player has been everywhere at the current level, a save goes through the
// save test unchanged.

#include "game/remaster_vormantown.h"

#include <tig/tig.h>

#include "game/critter.h"
#include "game/map.h"
#include "game/obj.h"
#include "game/obj_find.h"
#include "game/player.h"
#include "game/skill.h"
#include "game/stat.h"

// The integrated module maps whose enemies are scaled, by maplist.mes name.
// Dusty Dunes was made for a new level 1 character, Time for a low-level one,
// Hellgate, Buried Secrets and Lost Dungeon of Souls for multiplayer parties.
static const char* remaster_vormantown_maps[] = {
    "vormantown",
    "dusty dunes",
    "time present",
    "time past",
    "time future",
    "hellgate",
    "buried secrets",
    "lost dungeon",
};

static bool remaster_vormantown_is_current_map(void)
{
    char* name;
    size_t idx;

    if (!map_get_name(map_current_map(), &name) || name == NULL) {
        return false;
    }

    for (idx = 0; idx < sizeof(remaster_vormantown_maps) / sizeof(remaster_vormantown_maps[0]); idx++) {
        if (SDL_strcasecmp(name, remaster_vormantown_maps[idx]) == 0) {
            return true;
        }
    }

    return false;
}

static bool remaster_vormantown_is_enemy(int64_t obj)
{
    unsigned int npc_flags;
    unsigned int critter_flags;

    if (obj_field_int32_get(obj, OBJ_F_TYPE) != OBJ_TYPE_NPC
        || (obj_field_int32_get(obj, OBJ_F_FLAGS) & OF_DESTROYED) != 0) {
        return false;
    }

    if (critter_is_dead(obj) || critter_pc_leader_get(obj) != OBJ_HANDLE_NULL) {
        return false;
    }

    npc_flags = obj_field_int32_get(obj, OBJ_F_NPC_FLAGS);
    critter_flags = obj_field_int32_get(obj, OBJ_F_CRITTER_FLAGS);

    return (npc_flags & ONF_KOS) != 0
        || (critter_flags & (OCF_MONSTER | OCF_UNDEAD | OCF_DEMON | OCF_MECHANICAL)) != 0;
}

static void remaster_vormantown_raise_stat(int64_t obj, int stat, int amount)
{
    int value;
    int max;

    if (amount <= 0) {
        return;
    }

    value = stat_base_get(obj, stat) + amount;
    max = stat_level_max(obj, stat);
    if (value > max) {
        value = max;
    }
    stat_base_set(obj, stat, value);
}

static void remaster_vormantown_raise_skill(int64_t obj, int bs, int amount)
{
    while (amount-- > 0) {
        int points = basic_skill_points_get(obj, bs);

        // `basic_skill_points_set` refuses a point the key stat doesn't allow.
        if (basic_skill_points_set(obj, bs, points + 1) != points + 1) {
            break;
        }
    }
}

static void remaster_vormantown_scale(int64_t obj, int old_level, int new_level)
{
    stat_base_set(obj, STAT_LEVEL, new_level);

    // Stats first: they set the skill caps.
    remaster_vormantown_raise_stat(obj, STAT_STRENGTH, new_level / 4 - old_level / 4);
    remaster_vormantown_raise_stat(obj, STAT_DEXTERITY, new_level / 6 - old_level / 6);

    remaster_vormantown_raise_skill(obj, BASIC_SKILL_MELEE, new_level / 3 - old_level / 3);
    remaster_vormantown_raise_skill(obj, BASIC_SKILL_DODGE, new_level / 3 - old_level / 3);
    remaster_vormantown_raise_skill(obj, BASIC_SKILL_BOW, new_level / 3 - old_level / 3);
    remaster_vormantown_raise_skill(obj, BASIC_SKILL_THROWING, new_level / 3 - old_level / 3);
}

// Returns the level enemies are raised to, or 0 when there is no scaling: not
// on a module map, in a multiplayer game, or without a player yet.
static int remaster_vormantown_target_level(void)
{
    int64_t pc_obj;

    if (tig_net_is_active() || !remaster_vormantown_is_current_map()) {
        return 0;
    }

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL) {
        return 0;
    }

    return stat_base_get(pc_obj, STAT_LEVEL);
}

static bool remaster_vormantown_scale_if_weaker(int64_t obj, int pc_level)
{
    int level;

    if (!remaster_vormantown_is_enemy(obj)) {
        return false;
    }

    level = stat_base_get(obj, STAT_LEVEL);
    if (level >= pc_level) {
        return false;
    }

    remaster_vormantown_scale(obj, level, pc_level);
    return true;
}

void remaster_vormantown_scale_enemies(void)
{
    int64_t obj;
    int iter;
    int pc_level;
    int count = 0;

    pc_level = remaster_vormantown_target_level();
    if (pc_level == 0) {
        return;
    }

    if (obj_inst_first(&obj, &iter)) {
        do {
            if (remaster_vormantown_scale_if_weaker(obj, pc_level)) {
                count++;
            }
        } while (obj_inst_next(&obj, &iter));
    }

    tig_debug_printf("Module map: %d enemies raised to level %d\n", count, pc_level);
}

void remaster_vormantown_scale_sector(int64_t sector_id)
{
    int64_t obj;
    FindNode* iter;
    int pc_level;
    int count = 0;

    pc_level = remaster_vormantown_target_level();
    if (pc_level == 0) {
        return;
    }

    if (obj_find_walk_first(sector_id, &obj, &iter)) {
        do {
            if (remaster_vormantown_scale_if_weaker(obj, pc_level)) {
                count++;
            }
        } while (obj_find_walk_next(&obj, &iter));
    }

    if (count != 0) {
        tig_debug_printf("Module map: sector %I64d, %d enemies raised to level %d\n", sector_id, count, pc_level);
    }
}
