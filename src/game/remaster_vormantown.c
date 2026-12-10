// REMASTER: Module integration (Vormantown, Dusty Dunes, Time, Hellgate,
// Buried Secrets, Lost Dungeon of Souls), game side.
//
// Enemy scaling: the modules were made for multiplayer parties or new
// characters, and in the single-player campaign the player may come at any
// level. A module is scaled to the player's level on the first arrival in it,
// and stays at that level: the player outgrows it as in any other place. The
// level is kept in a script global variable (1990 and up, one per module;
// Arcanum's own are 1000-1093), so it goes in the save as it is; 0 means not
// there yet. Each time the player arrives on one of the module's maps
// (`teleport_process`), every living enemy in memory below that level is
// raised to it. Enemies kept in sector files come into memory only with their
// sector, so a sector raises its own as it loads (`sector_load_game`).
// An enemy is an NPC that attacks on sight (`ONF_KOS`) or is a monster, undead,
// demon or machine, and is nobody's follower; townsfolk and named characters
// keep their own stats. Enemies at or above that level stay as they are.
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
// player has been everywhere in the module, a save goes through the save test
// unchanged.

#include "game/remaster_vormantown.h"

#include <tig/tig.h>

#include <stdio.h>
#include <string.h>

#include "game/critter.h"
#include "game/map.h"
#include "game/obj.h"
#include "game/obj_find.h"
#include "game/obj_id.h"
#include "game/player.h"
#include "game/script.h"
#include "game/skill.h"
#include "game/stat.h"

// The integrated module maps whose enemies are scaled, by maplist.mes name,
// with the module each belongs to (its level variable is 1990 + module).
// Dusty Dunes was made for a new level 1 character, Time for a low-level one,
// Hellgate, Buried Secrets and Lost Dungeon of Souls for multiplayer parties.
typedef struct RemasterModuleMap {
    const char* name;
    int module;
} RemasterModuleMap;

#define REMASTER_MODULE_LEVEL_VAR 1990

static const RemasterModuleMap remaster_vormantown_maps[] = {
    { "vormantown", 0 },
    { "dusty dunes", 1 },
    { "time present", 2 },
    { "time past", 2 },
    { "time future", 2 },
    { "hellgate", 3 },
    { "buried secrets", 4 },
    { "lost dungeon", 5 },
};

// Returns the module of the current map, or -1 when it is not a module map.
static int remaster_vormantown_current_module(void)
{
    char* name;
    size_t idx;

    if (!map_get_name(map_current_map(), &name) || name == NULL) {
        return -1;
    }

    for (idx = 0; idx < sizeof(remaster_vormantown_maps) / sizeof(remaster_vormantown_maps[0]); idx++) {
        if (SDL_strcasecmp(name, remaster_vormantown_maps[idx].name) == 0) {
            return remaster_vormantown_maps[idx].module;
        }
    }

    return -1;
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
// on a module map, in a multiplayer game, or without a player yet. On the
// first arrival in a module it is the player's level, kept from then on.
static int remaster_vormantown_target_level(void)
{
    int64_t pc_obj;
    int module;
    int level;

    if (tig_net_is_active()) {
        return 0;
    }

    module = remaster_vormantown_current_module();
    if (module < 0) {
        return 0;
    }

    level = script_global_var_get(REMASTER_MODULE_LEVEL_VAR + module);
    if (level > 0) {
        return level;
    }

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL) {
        return 0;
    }

    level = stat_base_get(pc_obj, STAT_LEVEL);
    script_global_var_set(REMASTER_MODULE_LEVEL_VAR + module, level);
    tig_debug_printf("Module map: module %d scaled to level %d from now on\n", module, level);
    return level;
}

// An NPC as the module made it: from `maps\<map>\remaster_enemies.txt`, which
// the map converter writes (see remaster_vtdump.c).
typedef struct RemasterModuleNpc {
    char oid[OID_STR_LEN];
    int level;
    int strength;
    int dexterity;
    int skills[4];
} RemasterModuleNpc;

static const int remaster_vormantown_skills[4] = {
    BASIC_SKILL_MELEE,
    BASIC_SKILL_DODGE,
    BASIC_SKILL_BOW,
    BASIC_SKILL_THROWING,
};

static RemasterModuleNpc* remaster_vormantown_npcs;
static int remaster_vormantown_npcs_count;
static int remaster_vormantown_npcs_map;

// Reads the current map's NPC table once per map. A map without one (a patch
// made before it) lowers nobody.
static void remaster_vormantown_load_npcs(void)
{
    char* name;
    char path[TIG_MAX_PATH];
    char line[256];
    TigFile* stream;
    int capacity = 0;
    int map = map_current_map();

    if (map == remaster_vormantown_npcs_map) {
        return;
    }

    remaster_vormantown_npcs_map = map;
    remaster_vormantown_npcs_count = 0;

    if (!map_get_name(map, &name) || name == NULL) {
        return;
    }

    snprintf(path, sizeof(path), "maps\\%s\\remaster_enemies.txt", name);
    stream = tig_file_fopen(path, "rt");
    if (stream == NULL) {
        return;
    }

    while (tig_file_fgets(line, sizeof(line), stream) != NULL) {
        RemasterModuleNpc npc;

        if (sscanf(line, "%63s %d %d %d %d %d %d %d",
                npc.oid,
                &npc.level,
                &npc.strength,
                &npc.dexterity,
                &npc.skills[0],
                &npc.skills[1],
                &npc.skills[2],
                &npc.skills[3])
            != 8) {
            continue;
        }

        if (remaster_vormantown_npcs_count == capacity) {
            capacity = capacity != 0 ? capacity * 2 : 256;
            remaster_vormantown_npcs = (RemasterModuleNpc*)REALLOC(remaster_vormantown_npcs, sizeof(*remaster_vormantown_npcs) * capacity);
        }
        remaster_vormantown_npcs[remaster_vormantown_npcs_count++] = npc;
    }

    tig_file_fclose(stream);
    tig_debug_printf("Module map: %d NPCs in %s\n", remaster_vormantown_npcs_count, path);
}

static RemasterModuleNpc* remaster_vormantown_find_npc(int64_t obj)
{
    char oid[OID_STR_LEN];
    int idx;

    objid_id_to_str(oid, obj_get_id(obj));
    for (idx = 0; idx < remaster_vormantown_npcs_count; idx++) {
        if (strcmp(remaster_vormantown_npcs[idx].oid, oid) == 0) {
            return &(remaster_vormantown_npcs[idx]);
        }
    }

    return NULL;
}

// Brings an enemy to the module's level: raises a weaker one, and lowers one
// raised above it (by an earlier, higher level of the module, or by the old
// rule that followed the player's level) back to what the module made it, then
// up to the level. One the module itself made stronger stays as it is.
static bool remaster_vormantown_fit(int64_t obj, int target)
{
    RemasterModuleNpc* npc;
    int level;
    int idx;

    if (!remaster_vormantown_is_enemy(obj)) {
        return false;
    }

    level = stat_base_get(obj, STAT_LEVEL);
    if (level == target) {
        return false;
    }

    if (level < target) {
        remaster_vormantown_scale(obj, level, target);
        return true;
    }

    npc = remaster_vormantown_find_npc(obj);
    if (npc == NULL || npc->level >= level) {
        return false;
    }

    stat_base_set(obj, STAT_LEVEL, npc->level);
    stat_base_set(obj, STAT_STRENGTH, npc->strength);
    stat_base_set(obj, STAT_DEXTERITY, npc->dexterity);
    for (idx = 0; idx < 4; idx++) {
        basic_skill_points_set(obj, remaster_vormantown_skills[idx], npc->skills[idx]);
    }

    if (npc->level < target) {
        remaster_vormantown_scale(obj, npc->level, target);
    }

    return true;
}

void remaster_vormantown_scale_enemies(void)
{
    int64_t obj;
    int iter;
    int target;
    int count = 0;

    target = remaster_vormantown_target_level();
    if (target == 0) {
        return;
    }

    remaster_vormantown_load_npcs();
    if (obj_inst_first(&obj, &iter)) {
        do {
            if (remaster_vormantown_fit(obj, target)) {
                count++;
            }
        } while (obj_inst_next(&obj, &iter));
    }

    tig_debug_printf("Module map: %d enemies brought to level %d\n", count, target);
}

void remaster_vormantown_scale_sector(int64_t sector_id)
{
    int64_t obj;
    FindNode* iter;
    int target;
    int count = 0;

    target = remaster_vormantown_target_level();
    if (target == 0) {
        return;
    }

    remaster_vormantown_load_npcs();
    if (obj_find_walk_first(sector_id, &obj, &iter)) {
        do {
            if (remaster_vormantown_fit(obj, target)) {
                count++;
            }
        } while (obj_find_walk_next(&obj, &iter));
    }

    if (count != 0) {
        tig_debug_printf("Module map: sector %I64d, %d enemies brought to level %d\n", sector_id, count, target);
    }
}

// Sets a module's level (`ARCANUM_DEV_MODULE_LEVEL=<module>,<level>`, see
// remaster_vtdump.c) and brings the current map's enemies to it if it is one
// of the module's maps; the others follow when the player arrives there.
void remaster_vormantown_set_module_level(int module, int level)
{
    script_global_var_set(REMASTER_MODULE_LEVEL_VAR + module, level);
    tig_debug_printf("dev module level: module %d at level %d\n", module, level);
    remaster_vormantown_scale_enemies();
}
