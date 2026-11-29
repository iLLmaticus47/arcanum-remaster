#include "ui/town_marks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game/critter.h"
#include "game/gamelib.h"
#include "game/item.h"
#include "game/location.h"
#include "game/obj.h"
#include "game/object.h"
#include "game/player.h"
#include "game/sector.h"
#include "game/townmap.h"

#define TOWN_MARKS_PATH "townmarks.ini"
#define TOWN_MARKS_MAX 1024
#define TOWN_MARKS_SCAN_INTERVAL 1500

// Two sightings of the same kind of place closer than this (in tiles) are the
// same place (merchants walk around their shop).
#define TOWN_MARKS_SAME_PLACE 12

typedef enum TownMarkType {
    TOWN_MARK_NONE,
    TOWN_MARK_STORE,
    TOWN_MARK_TRADER,
    TOWN_MARK_HERBALIST,
    TOWN_MARK_JUNK,
    TOWN_MARK_INVENTOR,
    TOWN_MARK_TAILOR,
    TOWN_MARK_SMITH,
    TOWN_MARK_GUNSMITH,
    TOWN_MARK_MAGIC,
    TOWN_MARK_BLACK_MARKET,
    TOWN_MARK_GYPSY,
    TOWN_MARK_INN,
    TOWN_MARK_HEALER,
    TOWN_MARK_COUNT,
} TownMarkType;

static const char* town_mark_labels[TOWN_MARK_COUNT] = {
    "",
    "Store",
    "Trader",
    "Herbalist",
    "Junk Dealer",
    "Inventor",
    "Tailor",
    "Smith",
    "Gunsmith",
    "Magick",
    "Black Market",
    "Gypsy",
    "Inn",
    "Healer",
};

typedef struct TownMark {
    int townmap;
    int type;
    int64_t loc;
} TownMark;

static TownMark town_marks[TOWN_MARKS_MAX];
static int town_marks_num;
static bool town_marks_dirty;
static Uint64 town_marks_last_scan;

// Kind of shop by inventory source set (Rules\InvenSource.mes).
static int town_marks_type_by_source(int source)
{
    switch (source) {
    case 1: // General Store Rural
    case 2: // General Store City
    case 112: // Multi-General Store
        return TOWN_MARK_STORE;
    case 3: // Gnomish Merchant
    case 4: // Elven Trader
    case 94: // Elven Trader
        return TOWN_MARK_TRADER;
    case 5: // Herbalist
    case 109: // Apoth
    case 113: // Multi-Herbalist
        return TOWN_MARK_HERBALIST;
    case 6: // Junk Dealer
    case 114:
        return TOWN_MARK_JUNK;
    case 7: // Inventor
    case 115:
        return TOWN_MARK_INVENTOR;
    case 8: // Tailor(City)
    case 9: // Tailor(Rural)
        return TOWN_MARK_TAILOR;
    case 10: // Smith(Rural)
    case 11: // Smith(Quality)
    case 12: // Smith(Magical)
    case 13: // Smith(Dwarven)
    case 105: // WheelClanSmith
    case 116:
    case 117:
    case 119:
        return TOWN_MARK_SMITH;
    case 14: // Gun Smith
    case 120:
        return TOWN_MARK_GUNSMITH;
    case 15: // Magic(General)
    case 16: // Magic(Light)
    case 17: // Magic(Dark)
    case 121:
    case 122:
    case 123:
        return TOWN_MARK_MAGIC;
    case 18: // Black Market
        return TOWN_MARK_BLACK_MARKET;
    case 111: // Gypsy
    case 118:
        return TOWN_MARK_GYPSY;
    }

    return TOWN_MARK_NONE;
}

static bool town_marks_name_has(const char* name, const char* word)
{
    return SDL_strcasestr(name, word) != NULL;
}

static int town_marks_classify(int64_t npc_obj, int64_t pc_obj)
{
    int type;
    int64_t substitute_obj;
    char name[256];

    if (critter_is_dead(npc_obj) || critter_leader_get(npc_obj) != OBJ_HANDLE_NULL) {
        return TOWN_MARK_NONE;
    }

    // Goods on the merchant, or in the shop's container they sell from.
    type = town_marks_type_by_source(item_inventory_source(npc_obj));
    if (type == TOWN_MARK_NONE) {
        substitute_obj = critter_substitute_inventory_get(npc_obj);
        if (substitute_obj != OBJ_HANDLE_NULL) {
            type = town_marks_type_by_source(item_inventory_source(substitute_obj));
        }
    }

    if (type != TOWN_MARK_NONE) {
        return type;
    }

    name[0] = '\0';
    object_examine(npc_obj, pc_obj, name);

    if (town_marks_name_has(name, "Innkeeper")
        || town_marks_name_has(name, "Bartender")
        || town_marks_name_has(name, "Barkeep")
        || town_marks_name_has(name, "Barmaid")) {
        return TOWN_MARK_INN;
    }

    if (town_marks_name_has(name, "Healer")
        || town_marks_name_has(name, "Doctor")
        || town_marks_name_has(name, "Physician")) {
        return TOWN_MARK_HEALER;
    }

    return TOWN_MARK_NONE;
}

static void town_marks_save(void)
{
    FILE* stream;
    int index;

    stream = fopen(TOWN_MARKS_PATH, "wt");
    if (stream == NULL) {
        return;
    }

    fputs("; Arcanum Remaster - shops and services seen in towns, for the town map\n"
          "; labels (townmap, type, location). Safe to delete; it fills up again.\n",
        stream);

    for (index = 0; index < town_marks_num; index++) {
        fprintf(stream, "%d %d %lld\n",
            town_marks[index].townmap,
            town_marks[index].type,
            (long long)town_marks[index].loc);
    }

    fclose(stream);
    town_marks_dirty = false;
}

static void town_marks_load(void)
{
    FILE* stream;
    char line[128];

    town_marks_num = 0;

    stream = fopen(TOWN_MARKS_PATH, "rt");
    if (stream == NULL) {
        return;
    }

    while (fgets(line, sizeof(line), stream) != NULL && town_marks_num < TOWN_MARKS_MAX) {
        int townmap;
        int type;
        long long loc;

        if (sscanf(line, "%d %d %lld", &townmap, &type, &loc) == 3
            && townmap > 0
            && type > TOWN_MARK_NONE
            && type < TOWN_MARK_COUNT) {
            town_marks[town_marks_num].townmap = townmap;
            town_marks[town_marks_num].type = type;
            town_marks[town_marks_num].loc = (int64_t)loc;
            town_marks_num++;
        }
    }

    fclose(stream);
}

static void town_marks_add(int townmap, int type, int64_t loc)
{
    int64_t x = LOCATION_GET_X(loc);
    int64_t y = LOCATION_GET_Y(loc);
    int index;

    for (index = 0; index < town_marks_num; index++) {
        TownMark* mark = &(town_marks[index]);

        if (mark->townmap == townmap
            && mark->type == type
            && SDL_abs((int)(LOCATION_GET_X(mark->loc) - x)) <= TOWN_MARKS_SAME_PLACE
            && SDL_abs((int)(LOCATION_GET_Y(mark->loc) - y)) <= TOWN_MARKS_SAME_PLACE) {
            return;
        }
    }

    if (town_marks_num < TOWN_MARKS_MAX) {
        town_marks[town_marks_num].townmap = townmap;
        town_marks[town_marks_num].type = type;
        town_marks[town_marks_num].loc = loc;
        town_marks_num++;
        town_marks_dirty = true;
    }
}

void town_marks_init(void)
{
    settings_register(&settings, TOWN_MARKS_ENABLED_KEY, "1", NULL);
    town_marks_load();
    town_marks_last_scan = 0;
}

void town_marks_exit(void)
{
    if (town_marks_dirty) {
        town_marks_save();
    }
}

void town_marks_ping(void)
{
    Uint64 now = SDL_GetTicks();
    int64_t pc_obj;
    int64_t pc_loc;
    int townmap;
    ObjectList objects;
    ObjectNode* node;

    if (now - town_marks_last_scan < TOWN_MARKS_SCAN_INTERVAL) {
        return;
    }
    town_marks_last_scan = now;

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL) {
        return;
    }

    pc_loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    townmap = townmap_get(sector_id_from_loc(pc_loc));
    if (townmap == TOWNMAP_NONE) {
        return;
    }

    object_list_vicinity(pc_obj, OBJ_TM_NPC, &objects);
    for (node = objects.head; node != NULL; node = node->next) {
        int type = town_marks_classify(node->obj, pc_obj);
        if (type != TOWN_MARK_NONE) {
            int64_t loc = obj_field_int64_get(node->obj, OBJ_F_LOCATION);

            // Only places within this town.
            if (townmap_get(sector_id_from_loc(loc)) == townmap) {
                town_marks_add(townmap, type, loc);
            }
        }
    }
    object_list_destroy(&objects);

    if (town_marks_dirty) {
        town_marks_save();
    }
}

bool town_marks_enabled(void)
{
    return settings_get_value(&settings, TOWN_MARKS_ENABLED_KEY) != 0;
}

int town_marks_count(void)
{
    return town_marks_num;
}

bool town_marks_get(int index, int townmap, int64_t* loc_ptr, const char** label_ptr)
{
    if (index < 0 || index >= town_marks_num || town_marks[index].townmap != townmap) {
        return false;
    }

    *loc_ptr = town_marks[index].loc;
    *label_ptr = town_mark_labels[town_marks[index].type];
    return true;
}
