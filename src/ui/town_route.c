#include "ui/town_route.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "game/ai.h"
#include "game/anim.h"
#include "game/anim_private.h"
#include "game/combat.h"
#include "game/critter.h"
#include "game/item.h"
#include "game/location.h"
#include "game/map.h"
#include "game/obj.h"
#include "game/object.h"
#include "game/player.h"
#include "game/portal.h"
#include "game/script.h"
#include "game/sector.h"
#include "game/tile.h"
#include "game/trap.h"
#include "ui/dialog_ui.h"
#include "ui/intgame.h"
#include "ui/wasd_move.h"

// REMASTER: Town routes (see town_route.h).

// Map --------------------------------------------------------------------------
//
// What the search needs to know about each tile, read once per sector from
// its objects. Walls and doors stand on the edges between tiles; the four
// edges of a tile are numbered by the rotation that crosses them (1, 3, 5, 7)
// divided by two.

#define TR_TILE 0x00000001u // the ground itself cannot be walked on
#define TR_OCCUPIED 0x00000002u // scenery, a container...
#define TR_TRAP 0x00000004u // a trap the character knows about
#define TR_FIRE 0x00000008u
#define TR_TEMP 0x00000010u // someone stands there (one search only)
#define TR_WALL(edge) (0x00000100u << (edge))
#define TR_WINDOW(edge) (0x00001000u << (edge))
#define TR_DOOR(edge) (0x00010000u << (edge)) // closed
#define TR_DOOR_OUT(edge) (0x00100000u << (edge)) // ...and locked going out
#define TR_DOOR_IN(edge) (0x01000000u << (edge)) // ...and locked coming in
#define TR_DOOR_SCRIPT(edge) (0x10000000u << (edge)) // ...with its own rules

// Sectors the search may look at, and the size of the table that finds them.
#define TR_MAX_SECTORS 512
#define TR_HASH_SIZE 2048

// Costs. A step along the grid is 10, a diagonal one 14.
#define TR_COST_TURN 1
// Going through a closed door: houses are walked into when the way leads
// there, not to cut a corner.
#define TR_COST_DOOR 200
// A door with a script of its own may refuse; whether it does shows only at
// the door.
#define TR_COST_DOOR_SCRIPT 1000
#define TR_COST_DANGER 500
#define TR_COST_WINDOW 3000

// How far (tiles) the search may go outside the box around both ends, and how
// many tiles it may look at (fewer when only going round people).
#define TR_MARGIN 192
#define TR_MAX_NODES 600000
#define TR_MAX_NODES_PEOPLE 100000

typedef struct TownRouteSector {
    int base_x;
    int base_y;
    // Which search `cost`, `came` and `closed` belong to.
    int search;
    uint32_t info[4096];
    // Steps (one bit per rotation) that turned out to be closed.
    uint8_t bad[4096];
    int cost[4096];
    int8_t came[4096];
    uint8_t closed[4096];
} TownRouteSector;

typedef struct TownRouteNode {
    int total;
    int rest;
    int key;
} TownRouteNode;

// The way each rotation goes, as in `location_in_dir`.
static const int tr_dx[8] = { -1, -1, -1, 0, 1, 1, 1, 0 };
static const int tr_dy[8] = { -1, 0, 1, 1, 1, 0, -1, -1 };

static TownRouteSector* tr_sectors[TR_MAX_SECTORS];
static int tr_num_sectors;
static int tr_hash[TR_HASH_SIZE]; // index + 1
static int tr_map;
static int tr_search;

static TownRouteNode* tr_heap;
static int tr_heap_size;
static int tr_heap_capacity;

static bool tr_windows;

void town_route_reset_map(void)
{
    int index;

    for (index = 0; index < tr_num_sectors; index++) {
        free(tr_sectors[index]);
        tr_sectors[index] = NULL;
    }

    tr_num_sectors = 0;
    memset(tr_hash, 0, sizeof(tr_hash));
    tr_map = map_current_map();
}

// Whether the character may open a closed door, going towards `rot`. The same
// rules as `ai_attempt_open_portal`, except that the door's script is not run:
// the search looks at doors all over the town, and scripts talk, set flags...
static bool tr_door_opens(int64_t pc_obj, int64_t portal_obj, int rot)
{
    unsigned int flags;

    if (object_is_busted(portal_obj)) {
        return true;
    }

    flags = obj_field_int32_get(portal_obj, OBJ_F_PORTAL_FLAGS);
    if ((flags & (OPF_JAMMED | OPF_MAGICALLY_HELD)) != 0) {
        return false;
    }

    if ((flags & OPF_ALWAYS_LOCKED) == 0
        && ai_is_indoor_to_outdoor_transition(portal_obj, rot)) {
        return true;
    }

    return !object_locked_get(portal_obj)
        || sub_463370(pc_obj, obj_field_int32_get(portal_obj, OBJ_F_PORTAL_KEY_ID));
}

// What an object means for walking over its tile (as in
// `object_calc_traversal_cost_func`).
static uint32_t tr_read_object(int64_t pc_obj, int64_t obj, bool can_open)
{
    unsigned int flags = obj_field_int32_get(obj, OBJ_F_FLAGS);
    int type = obj_field_int32_get(obj, OBJ_F_TYPE);
    tig_art_id_t art_id;
    Script script;
    uint32_t info = 0;
    int rot;
    int edge;

    if ((flags & (OF_OFF | OF_DESTROYED)) != 0) {
        return 0;
    }

    switch (type) {
    case OBJ_TYPE_WALL:
    case OBJ_TYPE_PORTAL:
        art_id = obj_field_int32_get(obj, OBJ_F_CURRENT_AID);
        rot = tig_art_id_rotation_get(art_id) | 1;
        edge = rot >> 1;

        if (type == OBJ_TYPE_WALL) {
            switch (tig_art_wall_id_p_piece_get(art_id)) {
            case 10:
            case 13:
            case 14:
            case 17:
            case 18:
            case 19:
                return TR_WINDOW(edge);
            case 22:
            case 25:
            case 26:
            case 29:
            case 30:
            case 31:
            case 32:
                // A doorway, or a wall broken down.
                return 0;
            default:
                return (obj_field_int32_get(obj, OBJ_F_SPELL_FLAGS) & OSF_PASSWALLED) == 0
                    ? TR_WALL(edge)
                    : 0;
            }
        }

        if (tig_art_id_damaged_get(art_id) == 512 || portal_is_open(obj)) {
            return 0;
        }

        info = TR_DOOR(edge);
        if (!can_open || !tr_door_opens(pc_obj, obj, rot)) {
            info |= TR_DOOR_OUT(edge);
        }
        if (!can_open || !tr_door_opens(pc_obj, obj, (rot + 4) % 8)) {
            info |= TR_DOOR_IN(edge);
        }

        obj_arrayfield_script_get(obj, OBJ_F_SCRIPTS_IDX, SAP_UNLOCK, &script);
        if (script.num != 0) {
            info |= TR_DOOR_SCRIPT(edge);
        }
        return info;
    case OBJ_TYPE_TRAP:
        if (trap_is_spotted(pc_obj, obj)) {
            info |= TR_TRAP;
        }
        break;
    case OBJ_TYPE_SCENERY:
        if (anim_is_current_goal_type(obj, AG_EYE_CANDY_FIRE_DMG, NULL)
            || anim_is_current_goal_type(obj, AG_ANIMATE_LOOP_FIRE_DMG, NULL)) {
            info |= TR_FIRE;
        }
        break;
    case OBJ_TYPE_CONTAINER:
        break;
    default:
        return 0;
    }

    if ((flags & OF_NO_BLOCK) == 0) {
        info |= TR_OCCUPIED;
    }

    return info;
}

// The sector that holds the tile (read in on first use), as an index into
// `tr_sectors`, or -1.
static int tr_sector_at(int x, int y)
{
    int sector_x = x >> 6;
    int sector_y = y >> 6;
    unsigned int slot = ((unsigned int)sector_x * 73856093u ^ (unsigned int)sector_y * 19349663u) % TR_HASH_SIZE;
    int64_t pc_obj;
    int64_t id;
    Sector* sector;
    TownRouteSector* entry;
    bool can_open;
    int tile;

    while (tr_hash[slot] != 0) {
        entry = tr_sectors[tr_hash[slot] - 1];
        if (entry->base_x >> 6 == sector_x && entry->base_y >> 6 == sector_y) {
            return tr_hash[slot] - 1;
        }
        slot = (slot + 1) % TR_HASH_SIZE;
    }

    if (tr_num_sectors == TR_MAX_SECTORS) {
        return -1;
    }

    id = sector_id_from_loc(location_make(x, y));
    if (!sector_lock(id, &sector)) {
        return -1;
    }

    entry = (TownRouteSector*)calloc(1, sizeof(*entry));
    if (entry == NULL) {
        sector_unlock(id);
        return -1;
    }

    pc_obj = player_get_local_pc_obj();
    can_open = critter_can_open_portals(pc_obj)
        && (obj_field_int32_get(pc_obj, OBJ_F_SPELL_FLAGS) & OSF_POLYMORPHED) == 0;

    entry->base_x = sector_x << 6;
    entry->base_y = sector_y << 6;

    for (tile = 0; tile < 4096; tile++) {
        ObjectNode* node;

        if (tile_is_blocking(location_make(entry->base_x + (tile & 63), entry->base_y + (tile >> 6)), false)) {
            entry->info[tile] |= TR_TILE;
        }

        for (node = sector->objects.heads[tile]; node != NULL; node = node->next) {
            entry->info[tile] |= tr_read_object(pc_obj, node->obj, can_open);
        }
    }

    sector_unlock(id);

    tr_sectors[tr_num_sectors++] = entry;
    tr_hash[slot] = tr_num_sectors;

    return tr_num_sectors - 1;
}

// A tile's key (its sector and place in it), or -1.
static int tr_key_at(int x, int y)
{
    int index;

    if (x < 0 || y < 0) {
        return -1;
    }

    index = tr_sector_at(x, y);
    if (index == -1) {
        return -1;
    }

    return (index << 12) | ((y & 63) << 6) | (x & 63);
}

static int tr_key_of(int64_t loc)
{
    return tr_key_at((int)LOCATION_GET_X(loc), (int)LOCATION_GET_Y(loc));
}

static uint32_t* tr_info(int key)
{
    return &(tr_sectors[key >> 12]->info[key & 4095]);
}

static bool tr_is_marked(int64_t loc, uint32_t info)
{
    int key = tr_key_of(loc);
    return key != -1 && (*tr_info(key) & info) != 0;
}

// The cost of crossing the edge from one tile to the next along the grid
// (odd `rot`), or -1 when it is closed. `diagonal`: half of a diagonal step,
// which goes neither through windows nor through closed doors.
static int tr_cross(uint32_t from, uint32_t to, int rot, bool diagonal)
{
    int out = rot >> 1;
    int in = ((rot + 4) & 7) >> 1;
    int cost = 0;

    if ((from & (TR_WALL(out) | TR_DOOR_OUT(out))) != 0
        || (to & (TR_WALL(in) | TR_DOOR_IN(in) | TR_OCCUPIED | TR_TEMP)) != 0) {
        return -1;
    }

    if ((from & TR_WINDOW(out)) != 0 || (to & TR_WINDOW(in)) != 0) {
        if (diagonal || !tr_windows) {
            return -1;
        }
        cost += TR_COST_WINDOW;
    }

    if ((from & TR_DOOR(out)) != 0 || (to & TR_DOOR(in)) != 0) {
        if (diagonal) {
            return -1;
        }
        cost += TR_COST_DOOR;
        if ((from & TR_DOOR_SCRIPT(out)) != 0 || (to & TR_DOOR_SCRIPT(in)) != 0) {
            cost += TR_COST_DOOR_SCRIPT;
        }
    }

    return cost;
}

// The cost of a step and the key of the tile it ends on, or -1.
static int tr_step(int key, int x, int y, int rot, int* next_ptr)
{
    uint32_t from = *tr_info(key);
    uint32_t to;
    int next;
    int cost;

    if ((tr_sectors[key >> 12]->bad[key & 4095] & (1 << rot)) != 0) {
        return -1;
    }

    next = tr_key_at(x + tr_dx[rot], y + tr_dy[rot]);
    if (next == -1) {
        return -1;
    }

    to = *tr_info(next);
    if ((to & (TR_TILE | TR_OCCUPIED | TR_TEMP)) != 0) {
        return -1;
    }

    if ((rot & 1) != 0) {
        cost = tr_cross(from, to, rot, false);
        if (cost == -1) {
            return -1;
        }
        cost += 10;
    } else {
        // Across a corner: the tiles on both sides of it must be free too.
        int side;

        for (side = 1; side <= 7; side += 6) {
            int first = (rot + side) & 7;
            int second = (rot + 8 - side) & 7;
            int corner = tr_key_at(x + tr_dx[first], y + tr_dy[first]);
            uint32_t info;

            if (corner == -1) {
                return -1;
            }

            info = *tr_info(corner);
            if (tr_cross(from, info, first, true) == -1
                || tr_cross(info, to, second, true) == -1) {
                return -1;
            }
        }
        cost = 14;
    }

    if ((to & (TR_TRAP | TR_FIRE)) != 0) {
        cost += TR_COST_DANGER;
    }

    *next_ptr = next;
    return cost;
}

// Search -----------------------------------------------------------------------

static bool tr_heap_less(const TownRouteNode* a, const TownRouteNode* b)
{
    return a->total != b->total ? a->total < b->total : a->rest < b->rest;
}

static bool tr_heap_push(int total, int rest, int key)
{
    TownRouteNode node = { total, rest, key };
    int index;

    if (tr_heap_size == tr_heap_capacity) {
        int capacity = tr_heap_capacity != 0 ? tr_heap_capacity * 2 : 4096;
        TownRouteNode* heap = (TownRouteNode*)realloc(tr_heap, sizeof(*heap) * capacity);
        if (heap == NULL) {
            return false;
        }
        tr_heap = heap;
        tr_heap_capacity = capacity;
    }

    index = tr_heap_size++;
    while (index > 0 && tr_heap_less(&node, &(tr_heap[(index - 1) / 2]))) {
        tr_heap[index] = tr_heap[(index - 1) / 2];
        index = (index - 1) / 2;
    }
    tr_heap[index] = node;

    return true;
}

static TownRouteNode tr_heap_pop(void)
{
    TownRouteNode top = tr_heap[0];
    TownRouteNode last = tr_heap[--tr_heap_size];
    int index = 0;

    for (;;) {
        int child = index * 2 + 1;
        if (child >= tr_heap_size) {
            break;
        }
        if (child + 1 < tr_heap_size && tr_heap_less(&(tr_heap[child + 1]), &(tr_heap[child]))) {
            child++;
        }
        if (!tr_heap_less(&(tr_heap[child]), &last)) {
            break;
        }
        tr_heap[index] = tr_heap[child];
        index = child;
    }
    tr_heap[index] = last;

    return top;
}

static int tr_rest(int x, int y, int to_x, int to_y)
{
    int dx = abs(x - to_x);
    int dy = abs(y - to_y);

    return dx > dy ? 10 * dx + 4 * dy : 10 * dy + 4 * dx;
}

static void tr_key_xy(int key, int* x_ptr, int* y_ptr)
{
    *x_ptr = tr_sectors[key >> 12]->base_x + (key & 63);
    *y_ptr = tr_sectors[key >> 12]->base_y + ((key >> 6) & 63);
}

// This search's numbers of the sector `key` is in.
static TownRouteSector* tr_numbers(int key)
{
    TownRouteSector* entry = tr_sectors[key >> 12];

    if (entry->search != tr_search) {
        entry->search = tr_search;
        memset(entry->cost, 0, sizeof(entry->cost));
        memset(entry->closed, 0, sizeof(entry->closed));
    }

    return entry;
}

// A* over the tiles. `exact`: only `to` itself will do, otherwise the
// reachable tile nearest to it is fine.
static int tr_find(int64_t from, int64_t to, int64_t* locs, int max, int max_nodes, bool exact)
{
    int from_x = (int)LOCATION_GET_X(from);
    int from_y = (int)LOCATION_GET_Y(from);
    int to_x = (int)LOCATION_GET_X(to);
    int to_y = (int)LOCATION_GET_Y(to);
    int min_x = SDL_min(from_x, to_x) - TR_MARGIN;
    int max_x = SDL_max(from_x, to_x) + TR_MARGIN;
    int min_y = SDL_min(from_y, to_y) - TR_MARGIN;
    int max_y = SDL_max(from_y, to_y) + TR_MARGIN;
    int start;
    int best;
    int best_rest;
    int nodes = 0;
    int count;
    int key;
    int x;
    int y;
    int rot;

    if (from == to) {
        return 0;
    }

    start = tr_key_at(from_x, from_y);
    if (start == -1) {
        return 0;
    }

    tr_windows = critter_can_jump_window(player_get_local_pc_obj());
    tr_search++;
    tr_heap_size = 0;

    tr_numbers(start)->cost[start & 4095] = 1;
    tr_sectors[start >> 12]->came[start & 4095] = -1;
    best = start;
    best_rest = tr_rest(from_x, from_y, to_x, to_y);
    if (!tr_heap_push(best_rest + 1, best_rest, start)) {
        return 0;
    }

    while (tr_heap_size > 0 && nodes < max_nodes) {
        TownRouteNode node = tr_heap_pop();
        TownRouteSector* entry = tr_numbers(node.key);
        int tile = node.key & 4095;
        int cost = entry->cost[tile];
        int came = entry->came[tile];

        if (entry->closed[tile]) {
            continue;
        }
        entry->closed[tile] = 1;
        nodes++;

        if (node.rest < best_rest) {
            best = node.key;
            best_rest = node.rest;
            if (best_rest == 0) {
                break;
            }
        }

        tr_key_xy(node.key, &x, &y);

        for (rot = 0; rot < 8; rot++) {
            int next_x = x + tr_dx[rot];
            int next_y = y + tr_dy[rot];
            int next;
            int step;
            int rest;
            int next_cost;

            if (next_x < min_x || next_x > max_x || next_y < min_y || next_y > max_y) {
                continue;
            }

            step = tr_step(node.key, x, y, rot, &next);
            if (step == -1) {
                continue;
            }

            if (came != -1 && came != rot) {
                step += TR_COST_TURN;
            }

            entry = tr_numbers(next);
            next_cost = entry->cost[next & 4095];
            if (entry->closed[next & 4095]
                || (next_cost != 0 && next_cost <= cost + step)) {
                continue;
            }

            entry->cost[next & 4095] = cost + step;
            entry->came[next & 4095] = (int8_t)rot;
            rest = tr_rest(next_x, next_y, to_x, to_y);
            if (!tr_heap_push(cost + step + rest, rest, next)) {
                return 0;
            }
        }
    }

    if (exact && best_rest != 0) {
        return 0;
    }

    // Back from the end: first how many steps, then the steps.
    count = 0;
    for (key = best; key != start; count++) {
        rot = tr_sectors[key >> 12]->came[key & 4095];
        tr_key_xy(key, &x, &y);
        key = tr_key_at(x - tr_dx[rot], y - tr_dy[rot]);
    }

    if (count > max) {
        return 0;
    }

    int index = count;
    for (key = best; key != start;) {
        rot = tr_sectors[key >> 12]->came[key & 4095];
        tr_key_xy(key, &x, &y);
        locs[--index] = location_make(x, y);
        key = tr_key_at(x - tr_dx[rot], y - tr_dy[rot]);
    }

    return count;
}

int town_route_find(int64_t from, int64_t to, int64_t* locs, int max)
{
    Uint64 start = SDL_GetTicks();
    int64_t end;
    int count;

    if (player_get_local_pc_obj() == OBJ_HANDLE_NULL || to == 0 || to == -1) {
        return 0;
    }

    if (tr_map != map_current_map()) {
        town_route_reset_map();
    }

    count = tr_find(from, to, locs, max, TR_MAX_NODES, false);
    end = count > 0 ? locs[count - 1] : from;

    tig_debug_printf("TownRoute: %d,%d to %d,%d: %d steps, ends at %d,%d (%d ms, %d sectors)\n",
        (int)LOCATION_GET_X(from),
        (int)LOCATION_GET_Y(from),
        (int)LOCATION_GET_X(to),
        (int)LOCATION_GET_Y(to),
        count,
        (int)LOCATION_GET_X(end),
        (int)LOCATION_GET_Y(end),
        (int)(SDL_GetTicks() - start),
        tr_num_sectors);

    return count;
}

// Follower ---------------------------------------------------------------------
//
// The character gets an ordinary walk to the next tile of the route, and from
// then on the steps ahead in that walk's path are written from the route every
// frame (as WASD movement does), so the walk goes on without stopping and the
// engine never looks for a way of its own.

// How many steps ahead the walk's path is kept, and how many of them are
// checked for people in the way.
#define TR_LOOKAHEAD 5
#define TR_CHECK_AHEAD 3

// The longest way round people in the way, and how many tiles of the route it
// may skip.
#define TR_DETOUR_STEPS 40
#define TR_DETOUR_SKIP 14
#define TR_DETOUR_NODES 1500

// After standing still for this long (ms): followers count as in the way; the
// step ahead counts as closed. After getting nowhere for this long the route
// is given up.
#define TR_FOLLOWERS_BLOCK_MS 700
#define TR_STUCK_MS 2500
#define TR_GIVE_UP_MS 20000

#define TR_MAX_STOPS 32

static bool tr_walking;

// The route: the tile it starts on, then the tile after each step. `tr_pos` is
// the one the character is on (or finishing a step onto).
static int64_t tr_locs[TOWN_ROUTE_MAX_STEPS];
static int tr_count;
static int tr_pos;

// Indexes in `tr_locs` the route must pass (the places clicked on the map);
// the last one is the end.
static int tr_stops[TR_MAX_STOPS];
static int tr_num_stops;

// The tile the walk was last sent to: if the walk goes elsewhere, the player
// gave another order.
static int64_t tr_target;

static int64_t tr_last_loc;
static int tr_last_offset_x;
static int tr_last_offset_y;
static Uint64 tr_tick;
static int tr_idle_ms; // standing still
static int tr_stalled_ms; // no new tile of the route reached
static int tr_stalled_pos;
static Uint64 tr_detour_tick;
static Uint64 tr_push_tick;

void town_route_begin(int64_t from)
{
    tr_walking = false;
    tr_locs[0] = from;
    tr_count = 1;
    tr_pos = 0;
    tr_num_stops = 0;
}

void town_route_add(const int64_t* locs, int count)
{
    if (count <= 0
        || tr_count + count > TOWN_ROUTE_MAX_STEPS
        || tr_num_stops == TR_MAX_STOPS) {
        return;
    }

    memcpy(&(tr_locs[tr_count]), locs, sizeof(*locs) * count);
    tr_count += count;
    tr_stops[tr_num_stops++] = tr_count - 1;
}

// The target of the walk the character is on, or 0.
static int64_t tr_walk_target(int64_t pc_obj)
{
    AnimID anim_id;
    AnimRunInfo* run_info;

    if ((anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, &anim_id)
            || anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, &anim_id))
        && anim_id_to_run_info(&anim_id, &run_info)) {
        return run_info->goals[0].params[AGDATA_TARGET_TILE].loc;
    }

    return 0;
}

void town_route_go(void)
{
    int64_t pc_obj = player_get_local_pc_obj();

    if (tr_count < 2 || tr_num_stops == 0) {
        return;
    }

    // Whatever the character was doing ends here, as with a click.
    sub_424070(pc_obj, 3, false, false);

    tr_walking = true;
    tr_target = tr_walk_target(pc_obj);
    tr_last_loc = 0;
    tr_tick = SDL_GetTicks();
    tr_idle_ms = 0;
    tr_stalled_ms = 0;
    tr_stalled_pos = 0;
    tr_detour_tick = 0;
    tr_push_tick = 0;
}

void town_route_stop(void)
{
    tr_walking = false;
}

static int tr_rot_between(int64_t from, int64_t to)
{
    int dx = (int)(LOCATION_GET_X(to) - LOCATION_GET_X(from));
    int dy = (int)(LOCATION_GET_Y(to) - LOCATION_GET_Y(from));
    int rot;

    for (rot = 0; rot < 8; rot++) {
        if (tr_dx[rot] == dx && tr_dy[rot] == dy) {
            return rot;
        }
    }

    return -1;
}

// Whether someone stands on `loc`. The character's own followers step aside
// when asked, so they count only when they have not.
static bool tr_someone_at(int64_t pc_obj, int64_t loc)
{
    ObjectList objects;
    ObjectNode* node;
    bool found = false;

    object_list_location(loc, OBJ_TM_CRITTER, &objects);
    for (node = objects.head; node != NULL; node = node->next) {
        if (node->obj != pc_obj
            && !critter_is_dead(node->obj)
            && (tr_idle_ms >= TR_FOLLOWERS_BLOCK_MS
                || critter_leader_get(node->obj) != pc_obj)) {
            found = true;
            break;
        }
    }
    object_list_destroy(&objects);

    return found;
}

// Asks whoever stands on `loc` to step aside (`anyone`: not only followers).
static void tr_ask_to_move(int64_t pc_obj, int64_t loc, bool anyone)
{
    ObjectList objects;
    ObjectNode* node;

    object_list_location(loc, OBJ_TM_CRITTER, &objects);
    for (node = objects.head; node != NULL; node = node->next) {
        if (node->obj != pc_obj
            && !critter_is_dead(node->obj)
            && (anyone || critter_leader_get(node->obj) == pc_obj)) {
            anim_goal_please_move(pc_obj, node->obj);
        }
    }
    object_list_destroy(&objects);
}

// The tiles the step that ends on tile `index` of the route goes over: that
// tile and, for a diagonal step, the two beside it. Returns their number.
static int tr_step_tiles(int index, int64_t* tiles)
{
    int64_t from = tr_locs[index - 1];
    int rot = tr_rot_between(from, tr_locs[index]);
    int count = 0;

    tiles[count++] = tr_locs[index];
    if (rot != -1 && (rot & 1) == 0) {
        if (location_in_dir(from, (rot + 7) % 8, &(tiles[count]))) {
            count++;
        }
        if (location_in_dir(from, (rot + 1) % 8, &(tiles[count]))) {
            count++;
        }
    }

    return count;
}

// The first step ahead someone is in the way of, or 0.
static int tr_blocked_step(int64_t pc_obj)
{
    int index;

    for (index = tr_pos + 1; index <= tr_pos + TR_CHECK_AHEAD && index < tr_count; index++) {
        int64_t tiles[3];
        int count = tr_step_tiles(index, tiles);

        while (count > 0) {
            if (tr_someone_at(pc_obj, tiles[--count])) {
                return index;
            }
        }
    }

    return 0;
}

// Asks those in the way of the next steps to step aside.
static void tr_clear_way(int64_t pc_obj, bool anyone)
{
    Uint64 now = SDL_GetTicks();
    int index;

    if (now - tr_push_tick < 250) {
        return;
    }
    tr_push_tick = now;

    for (index = tr_pos + 1; index <= tr_pos + TR_CHECK_AHEAD && index < tr_count; index++) {
        int64_t tiles[3];
        int count = tr_step_tiles(index, tiles);

        while (count > 0) {
            tr_ask_to_move(pc_obj, tiles[--count], anyone);
        }
    }
}

// Marks the tiles near `loc` someone stands on, for the next search (`loc` 0:
// takes the marks away).
static void tr_mark_people(int64_t pc_obj, int64_t loc)
{
    static int keys[128];
    static int num_keys;
    int x;
    int y;

    while (num_keys > 0) {
        *tr_info(keys[--num_keys]) &= ~TR_TEMP;
    }

    if (loc == 0) {
        return;
    }

    for (y = -12; y <= 12; y++) {
        for (x = -12; x <= 12; x++) {
            int tile_x = (int)LOCATION_GET_X(loc) + x;
            int tile_y = (int)LOCATION_GET_Y(loc) + y;
            int key;

            if ((x == 0 && y == 0)
                || tile_x < 0
                || tile_y < 0
                || num_keys == SDL_arraysize(keys)
                || !tr_someone_at(pc_obj, location_make(tile_x, tile_y))) {
                continue;
            }

            key = tr_key_at(tile_x, tile_y);
            if (key != -1) {
                *tr_info(key) |= TR_TEMP;
                keys[num_keys++] = key;
            }
        }
    }
}

// Puts `count` new tiles between tiles `tr_pos` and `join` of the route; the
// last of them is tile `join` itself.
static void tr_splice(const int64_t* locs, int count, int join)
{
    int shift = tr_pos + count - join;
    int index;

    if (tr_count + shift > TOWN_ROUTE_MAX_STEPS) {
        return;
    }

    memmove(&(tr_locs[join + 1 + shift]), &(tr_locs[join + 1]), sizeof(*tr_locs) * (tr_count - join - 1));
    if (count > 0) {
        memcpy(&(tr_locs[tr_pos + 1]), locs, sizeof(*locs) * count);
    }
    tr_count += shift;

    for (index = 0; index < tr_num_stops; index++) {
        if (tr_stops[index] >= join) {
            tr_stops[index] += shift;
        } else if (tr_stops[index] > tr_pos) {
            tr_stops[index] = join + shift;
        }
    }
}

// Goes round whoever stands in the way: leaves the route and comes back to it
// behind them.
static bool tr_detour(int64_t pc_obj, int blocked)
{
    int64_t locs[TR_DETOUR_STEPS];
    int limit = SDL_min(blocked + TR_DETOUR_SKIP, tr_count - 1);
    int tries = 0;
    int join;
    bool done = false;

    // The route comes back over the tile the character is on: they stand at a
    // place on the way the route only calls at, and this is near enough.
    for (join = blocked; join <= limit; join++) {
        if (tr_locs[join] == tr_locs[tr_pos]) {
            tr_splice(NULL, 0, join);
            return true;
        }
    }

    tr_mark_people(pc_obj, tr_locs[tr_pos]);

    for (join = blocked; join <= limit && tries < 4 && !done; join++) {
        int count;

        if (tr_is_marked(tr_locs[join], TR_TEMP)) {
            continue;
        }

        count = tr_find(tr_locs[tr_pos], tr_locs[join], locs, TR_DETOUR_STEPS, TR_DETOUR_NODES, true);
        if (count > 0) {
            tr_splice(locs, count, join);
            done = true;
        }

        // Next time a little farther along.
        tries++;
        join += tries;
    }

    tr_mark_people(pc_obj, 0);

    return done;
}

// Looks for the whole way again, from `from` through the stops still ahead.
// `people`: keep clear of those standing around now; if that is not possible
// the route stays as it was. Returns false when there is nowhere to go.
static bool tr_rebuild(int64_t pc_obj, int64_t from, bool people)
{
    static int64_t locs[TOWN_ROUTE_MAX_STEPS];
    int64_t stops[TR_MAX_STOPS];
    int ends[TR_MAX_STOPS];
    int num_stops = 0;
    int num_ends = 0;
    int total = 0;
    int64_t end = from;
    int index;

    for (index = 0; index < tr_num_stops; index++) {
        if (tr_stops[index] > tr_pos || index == tr_num_stops - 1) {
            stops[num_stops++] = tr_locs[tr_stops[index]];
        }
    }

    if (people) {
        tr_mark_people(pc_obj, from);
    }

    for (index = 0; index < num_stops; index++) {
        int count;

        if (people) {
            count = tr_find(end, stops[index], &(locs[total]), TOWN_ROUTE_MAX_STEPS - 1 - total, TR_MAX_NODES_PEOPLE, true);
            if (count == 0 && end != stops[index]) {
                tr_mark_people(pc_obj, 0);
                return true;
            }
        } else {
            count = town_route_find(end, stops[index], &(locs[total]), TOWN_ROUTE_MAX_STEPS - 1 - total);
        }

        if (count > 0) {
            total += count;
            end = locs[total - 1];
            ends[num_ends++] = total;
        }
    }

    if (people) {
        tr_mark_people(pc_obj, 0);
    }

    town_route_begin(from);
    for (index = 0, total = 0; index < num_ends; index++) {
        town_route_add(&(locs[total]), ends[index] - total);
        total = ends[index];
    }

    tr_walking = true;
    tr_stalled_pos = 0;

    return tr_count > 1;
}

// Finds `loc` on the route, near where the character was last. Ahead first: the
// route may come back the same way from a place it calls at.
static bool tr_locate(int64_t loc)
{
    int index;

    for (index = tr_pos; index < tr_pos + 12 && index < tr_count; index++) {
        if (tr_locs[index] == loc) {
            tr_pos = index;
            return true;
        }
    }

    for (index = tr_pos - 1; index >= tr_pos - 4 && index >= 0; index--) {
        if (tr_locs[index] == loc) {
            tr_pos = index;
            return true;
        }
    }

    return false;
}

// Whether the character is busy with something else the player told them to do.
static bool tr_other_order(int64_t pc_obj)
{
    // What happens to the character by itself.
    static const int harmless[] = {
        AG_ANIMATE,
        AG_ANIMATE_LOOP,
        AG_ANIM_FIDGET,
        AG_MOVE_TO_TILE,
        AG_RUN_TO_TILE,
        AG_HIT_BY_SPELL,
        AG_HIT_BY_WEAPON,
        AG_KNOCKBACK,
        AG_KNOCK_DOWN,
        AG_ANIM_GET_UP,
        AG_FLOATING,
        AG_EYE_CANDY,
        AG_EYE_CANDY_REVERSE,
        AG_EYE_CANDY_CALLBACK,
        AG_EYE_CANDY_REVERSE_CALLBACK,
        AG_EYE_CANDY_END_CALLBACK,
        AG_EYE_CANDY_REVERSE_END_CALLBACK,
        AG_EYE_CANDY_FIRE_DMG,
        AG_EYE_CANDY_REVERSE_FIRE_DMG,
        AG_ANIMATE_LOOP_FIRE_DMG,
        AG_ANIMATE_STUNNED,
        AG_ROTATE,
        AG_UNCONCEAL,
        AG_PLEASE_MOVE,
    };
    int slot;
    int prev = -1;

    for (slot = anim_find_first(pc_obj); slot != -1 && slot != prev; slot = anim_find_next(slot, pc_obj)) {
        AnimRunInfo* run_info = &(anim_run_info[slot]);
        int type = run_info->goals[0].type;
        int index;

        prev = slot;

        for (index = 0; index < SDL_arraysize(harmless); index++) {
            if (harmless[index] == type) {
                break;
            }
        }
        if (index == SDL_arraysize(harmless)) {
            tig_debug_printf("TownRoute: left for another order (%d)\n", type);
            return true;
        }

        if ((type == AG_MOVE_TO_TILE || type == AG_RUN_TO_TILE)
            && run_info->goals[0].params[AGDATA_TARGET_TILE].loc != tr_target) {
            tig_debug_printf("TownRoute: left for another walk\n");
            return true;
        }
    }

    return false;
}

static void tr_start_walk(int64_t pc_obj)
{
    AnimID anim_id;
    AnimRunInfo* run_info;

    // To the very next tile, so that the engine's own path search has
    // nothing to choose; the rest is written from the route.
    tr_target = tr_locs[tr_pos + 1];
    if (!anim_goal_move_to_tile(pc_obj, tr_target)) {
        return;
    }

    // Keep the view on the character (as the original does for town routes).
    if ((anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, &anim_id)
            || anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, &anim_id))
        && anim_id_to_run_info(&anim_id, &run_info)) {
        run_info->flags |= 0x80000;
    }
}

// Counts how long the character has been standing still or getting nowhere.
static void tr_update_timers(int64_t pc_obj)
{
    int64_t loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    int offset_x = obj_field_int32_get(pc_obj, OBJ_F_OFFSET_X);
    int offset_y = obj_field_int32_get(pc_obj, OBJ_F_OFFSET_Y);
    Uint64 now = SDL_GetTicks();
    int elapsed = (int)SDL_min(now - tr_tick, 100);

    tr_tick = now;

    if (loc != tr_last_loc || offset_x != tr_last_offset_x || offset_y != tr_last_offset_y) {
        tr_last_loc = loc;
        tr_last_offset_x = offset_x;
        tr_last_offset_y = offset_y;
        tr_idle_ms = 0;
    } else {
        tr_idle_ms += elapsed;
    }

    if (tr_pos > tr_stalled_pos) {
        tr_stalled_pos = tr_pos;
        tr_stalled_ms = 0;
    } else {
        tr_stalled_ms += elapsed;
    }
}

// Looks at the next tiles for fires and for traps spotted on the way. Returns
// true when there is a new one: the route has to be worked out again (it still
// goes over them when there is no other way).
static bool tr_new_danger(int64_t pc_obj)
{
    int index;

    for (index = tr_pos + 1; index <= tr_pos + TR_CHECK_AHEAD && index < tr_count; index++) {
        int64_t trap_obj = get_trap_at_location(tr_locs[index]);
        uint32_t found = 0;
        int key;

        if (trap_obj != OBJ_HANDLE_NULL && trap_is_spotted(pc_obj, trap_obj)) {
            found |= TR_TRAP;
        }
        if (get_fire_at_location(tr_locs[index]) != OBJ_HANDLE_NULL) {
            found |= TR_FIRE;
        }

        if (found != 0) {
            key = tr_key_of(tr_locs[index]);
            if (key != -1 && (*tr_info(key) & found) != found) {
                *tr_info(key) |= found;
                return true;
            }
        }
    }

    return false;
}

// The character should be walking and is not: the step it is on (or the next
// one) is closed after all, for example by a door that will not open. Marks
// the step, so the next search finds another way.
static void tr_mark_closed_step(int64_t loc)
{
    int64_t to = loc != tr_locs[tr_pos] || tr_pos + 1 >= tr_count
        ? tr_locs[tr_pos]
        : tr_locs[tr_pos + 1];
    int rot = tr_rot_between(loc, to);
    int key = tr_key_of(loc);

    tig_debug_printf("TownRoute: stuck at %d,%d (rot %d)\n",
        (int)LOCATION_GET_X(loc),
        (int)LOCATION_GET_Y(loc),
        rot);

    if (key != -1 && rot != -1) {
        tr_sectors[key >> 12]->bad[key & 4095] |= 1 << rot;
    }
}

static void tr_give_up(int64_t loc)
{
    char text[] = "The way is blocked.";

    tig_debug_printf("TownRoute: given up at %d,%d\n", (int)LOCATION_GET_X(loc), (int)LOCATION_GET_Y(loc));
    intgame_message_window_display_str(-1, text);
    tr_walking = false;
}

void town_route_ping(void)
{
    int64_t pc_obj;
    int64_t pc_loc;
    int64_t loc;
    AnimRunInfo* run_info;
    bool run;
    int ahead;
    int blocked;
    int index;

    if (!tr_walking) {
        return;
    }

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL
        || critter_is_dead(pc_obj)
        || critter_is_unconscious(pc_obj)
        || combat_critter_is_combat_mode_active(pc_obj)
        || tr_map != map_current_map()) {
        tig_debug_printf("TownRoute: left (dead, unconscious, in combat or on another map)\n");
        tr_walking = false;
        return;
    }

    pc_loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);

    // Moved somewhere else (another save, a teleport).
    if (tr_last_loc != 0 && location_dist(pc_loc, tr_last_loc) > 8) {
        tig_debug_printf("TownRoute: left, the character is somewhere else\n");
        tr_walking = false;
        return;
    }

    // Someone talks to the character: the walk goes on afterwards.
    if (dialog_ui_is_local_pc_in_dialog()) {
        tr_tick = SDL_GetTicks();
        return;
    }

    if (tr_other_order(pc_obj)) {
        tr_walking = false;
        return;
    }

    tr_update_timers(pc_obj);
    if (tr_stalled_ms >= TR_GIVE_UP_MS) {
        tr_give_up(pc_loc);
        return;
    }

    run_info = wasd_move_current_walk(pc_obj, &run);
    loc = run_info != NULL ? wasd_move_step_end(pc_obj, run_info) : pc_loc;

    // Pushed off the route, or something to avoid turned up on it.
    if ((!tr_locate(loc) || tr_new_danger(pc_obj))
        && !tr_rebuild(pc_obj, loc, false)) {
        tr_give_up(pc_loc);
        return;
    }

    // Someone in the way: round them, or wait until they move on.
    blocked = tr_blocked_step(pc_obj);
    if (blocked != 0 && SDL_GetTicks() - tr_detour_tick >= 200) {
        tr_detour_tick = SDL_GetTicks();
        if (tr_detour(pc_obj, blocked)) {
            blocked = tr_blocked_step(pc_obj);
        } else if (blocked == tr_count - 1) {
            // They stand right where the route ends: near enough.
            tr_count = tr_pos + 1;
            blocked = 0;
        } else if (tr_idle_ms >= TR_STUCK_MS) {
            tr_idle_ms = TR_FOLLOWERS_BLOCK_MS;
            tr_rebuild(pc_obj, loc, true);
            blocked = tr_blocked_step(pc_obj);
        }
    }
    tr_clear_way(pc_obj, blocked != 0 && tr_idle_ms >= TR_FOLLOWERS_BLOCK_MS);

    ahead = SDL_min(tr_count - 1 - tr_pos, TR_LOOKAHEAD);
    if (blocked != 0) {
        ahead = SDL_min(ahead, blocked - 1 - tr_pos);
    }

    if (blocked == 0 && tr_idle_ms >= TR_STUCK_MS && tr_pos + 1 < tr_count) {
        tr_mark_closed_step(pc_loc);
        tr_idle_ms = 0;
        sub_424070(pc_obj, 3, false, false);
        if (!tr_rebuild(pc_obj, pc_loc, false)) {
            tr_give_up(pc_loc);
        }
        return;
    }

    if (run_info != NULL) {
        if (run_info->path.curr >= WASD_MOVE_PATH_LIMIT) {
            // The path is used up: end it here, the next walk goes on.
            ahead = 0;
        }

        for (index = 1; index <= ahead; index++) {
            run_info->path.rotations[run_info->path.curr + index] = (int8_t)tr_rot_between(tr_locs[tr_pos + index - 1], tr_locs[tr_pos + index]);
        }
        run_info->path.max = run_info->path.curr + 1 + ahead;

        tr_target = tr_locs[tr_pos + ahead];
        wasd_move_set_target(run_info, tr_target);
        return;
    }

    if (tr_walk_target(pc_obj) != 0) {
        // Just starting, or stopping.
        return;
    }

    if (tr_pos >= tr_count - 1) {
        tig_debug_printf("TownRoute: arrived at %d,%d\n", (int)LOCATION_GET_X(loc), (int)LOCATION_GET_Y(loc));
        tr_walking = false;
        return;
    }

    if (ahead > 0) {
        tr_start_walk(pc_obj);
    }
}
