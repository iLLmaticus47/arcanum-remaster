#include "ui/wasd_move.h"

#include "game/anim.h"
#include "game/combat.h"
#include "game/critter.h"
#include "game/gamelib.h"
#include "game/location.h"
#include "game/obj.h"
#include "game/object.h"
#include "game/player.h"
#include "game/scroll.h"
#include "game/tile.h"
#include "ui/dialog_ui.h"
#include "ui/intgame.h"
#include "ui/textedit_ui.h"
#include "ui/wmap_ui.h"

// REMASTER: WASD movement (see wasd_move.h).
//
// The character is not sent to a new target every time the keys change:
// that makes the game look for a new path, stop the walk and turn on the
// spot, which feels sluggish. Instead the first key press starts an ordinary
// walk, and from then on the steps still ahead in that walk's path are
// rewritten every frame to go the way the keys point. The engine reads the
// next step only when the character reaches a tile, so the character turns
// there without stopping, like on any curved path.

// How many steps ahead of the current one the path is kept.
#define WASD_MOVE_LOOKAHEAD 4

// Keep the path this far from the end of its array (200 steps); past it the
// walk is restarted (a new path from the current tile).
#define WASD_MOVE_PATH_LIMIT (200 - 2 * WASD_MOVE_LOOKAHEAD - 2)

// Rotation (as `location_in_dir` uses it) for a screen direction, indexed by
// [dy + 1][dx + 1] (dx: -1 left, 1 right; dy: -1 up, 1 down). On the
// isometric grid screen x is 40 * (y - x) and screen y 20 * (y + x).
static const int wasd_move_rotations[3][3] = {
    { 7, 0, 1 },
    { 6, -1, 2 },
    { 5, 4, 3 },
};

// The view follows the character with this lag (ms) ...
#define WASD_MOVE_CAMERA_LAG 90.0
// ... and keeps following this long (ms) after the keys are let go.
#define WASD_MOVE_CAMERA_SETTLE 1200

// A walk that has not moved for this long (ms) while the keys are held is
// waiting for something (someone in the way): it is restarted.
#define WASD_MOVE_STUCK_MS 250

// Whether the last frame had a WASD walk going.
static bool wasd_move_active;

// The way the keys point, and which side the character slides along an
// obstacle in the way (-1 left of it, 1 right, 0 not sliding).
static int wasd_move_intent = -1;
static int wasd_move_slide;

// Since when the character, while the keys are held, has had no walk going.
static Uint64 wasd_move_idle_since;

// Camera: last frame's time and until when to keep following.
static Uint64 wasd_move_camera_tick;
static Uint64 wasd_move_follow_until;

void wasd_move_init(void)
{
    settings_register(&settings, WASD_MOVE_ENABLED_KEY, "1", NULL);
    wasd_move_active = false;
}

bool wasd_move_enabled(void)
{
    return settings_get_value(&settings, WASD_MOVE_ENABLED_KEY) != 0;
}

bool wasd_move_owns_key(SDL_Scancode scancode)
{
    if (!wasd_move_enabled()) {
        return false;
    }

    return scancode == SDL_SCANCODE_W
        || scancode == SDL_SCANCODE_A
        || scancode == SDL_SCANCODE_S
        || scancode == SDL_SCANCODE_D;
}

// Whether someone else (a follower, a passer-by) stands on `loc`. Walking into
// them makes the engine wait a second for them to move, so such tiles are
// walked around instead.
static bool wasd_move_occupied(int64_t pc_obj, int64_t loc)
{
    ObjectList objects;
    ObjectNode* node;
    bool occupied = false;

    object_list_location(loc, OBJ_TM_CRITTER, &objects);
    for (node = objects.head; node != NULL; node = node->next) {
        if (node->obj != pc_obj && !critter_is_dead(node->obj)) {
            occupied = true;
            break;
        }
    }
    object_list_destroy(&objects);

    return occupied;
}

// Walks from `loc` towards `rot` for up to `max_steps` tiles, stopping before
// anything the character cannot pass (walls, scenery, other critters, locked
// doors; doors the character can open do not stop it). Returns the number of
// steps and the tile reached.
static int wasd_move_probe(int64_t pc_obj, int64_t loc, int rot, int max_steps, int64_t* end_ptr)
{
    int steps = 0;
    int64_t next;

    *end_ptr = loc;

    while (steps < max_steps) {
        if (!location_in_dir(*end_ptr, rot, &next)) {
            break;
        }

        if (tile_is_blocking(next, false)
            || object_traversal_is_blocked(pc_obj, *end_ptr, rot, 0, NULL)
            || wasd_move_occupied(pc_obj, next)) {
            break;
        }

        *end_ptr = next;
        steps++;
    }

    return steps;
}

// Picks the way to go from `loc`: straight towards `rot`, or if that is
// blocked right away, along the obstacle (the neighbouring direction with
// more room). Returns the number of steps that way (0: no way at all).
static int wasd_move_choose(int64_t pc_obj, int64_t loc, int* rot_ptr, int64_t* end_ptr)
{
    int rot = *rot_ptr;
    int steps;
    int64_t ccw_end;
    int64_t cw_end;
    int ccw_steps;
    int cw_steps;

    steps = wasd_move_probe(pc_obj, loc, rot, WASD_MOVE_LOOKAHEAD, end_ptr);
    if (steps > 0) {
        wasd_move_slide = 0;
        return steps;
    }

    ccw_steps = wasd_move_probe(pc_obj, loc, (rot + 7) % 8, WASD_MOVE_LOOKAHEAD, &ccw_end);
    cw_steps = wasd_move_probe(pc_obj, loc, (rot + 1) % 8, WASD_MOVE_LOOKAHEAD, &cw_end);
    if (ccw_steps == 0 && cw_steps == 0) {
        return 0;
    }

    // Keep sliding to the same side as before (no zig-zag), unless that side
    // is closed; otherwise take the side with more room.
    if (cw_steps == 0
        || (ccw_steps > 0 && wasd_move_slide < 0)
        || (wasd_move_slide == 0 && ccw_steps >= cw_steps)) {
        wasd_move_slide = -1;
        *rot_ptr = (rot + 7) % 8;
        *end_ptr = ccw_end;
        return ccw_steps;
    }

    wasd_move_slide = 1;
    *rot_ptr = (rot + 1) % 8;
    *end_ptr = cw_end;
    return cw_steps;
}

// The character's walk (or run) to a tile, if one is going and its path is
// ready. `*run_ptr` tells which of the two it is.
static AnimRunInfo* wasd_move_current_walk(int64_t pc_obj, bool* run_ptr)
{
    AnimID anim_id;
    AnimRunInfo* run_info;

    if (anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, &anim_id)) {
        *run_ptr = true;
    } else if (anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, &anim_id)) {
        *run_ptr = false;
    } else {
        return NULL;
    }

    if (!anim_id_to_run_info(&anim_id, &run_info)) {
        return NULL;
    }

    // Bit 0x01: the path is being (re)made.
    if ((run_info->path.flags & 0x01) != 0
        || run_info->path.curr < 0
        || run_info->path.curr >= run_info->path.max) {
        return NULL;
    }

    return run_info;
}

// The tile the character stands on once the current step is done.
static int64_t wasd_move_step_end(int64_t pc_obj, AnimRunInfo* run_info)
{
    int64_t loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    int rot = run_info->path.rotations[run_info->path.curr];
    int64_t next;

    // A diagonal step (even rotation) crosses a corner and remembers where
    // it ends.
    if ((rot & 1) == 0 && run_info->extra_target_tile != 0) {
        return run_info->extra_target_tile;
    }

    // Bit 0x02: the character has already entered the step's tile and is
    // finishing the step on it.
    if ((run_info->path.flags & 0x02) != 0) {
        return loc;
    }

    if (!location_in_dir(loc, rot, &next)) {
        return loc;
    }

    return next;
}

// Points every goal of the walk at `loc` (where the path now ends), so the
// walk ends there and does not look for a new path to an old target.
static void wasd_move_set_target(AnimRunInfo* run_info, int64_t loc)
{
    int index;

    for (index = 0; index <= run_info->current_goal && index < 8; index++) {
        run_info->goals[index].params[AGDATA_TARGET_TILE].loc = loc;
    }
}

// Rewrites the steps after the current one: `steps` steps towards `rot`
// ending at `end` (0 steps: stop once the current step is done).
static void wasd_move_steer(AnimRunInfo* run_info, int rot, int steps, int64_t end)
{
    int index;

    for (index = 1; index <= steps; index++) {
        run_info->path.rotations[run_info->path.curr + index] = (int8_t)rot;
    }

    run_info->path.max = run_info->path.curr + 1 + steps;
    wasd_move_set_target(run_info, end);
}

static void wasd_move_start(int64_t pc_obj, int64_t target, bool run)
{
    if (run) {
        anim_goal_run_to_tile(pc_obj, target);
    } else {
        anim_goal_move_to_tile(pc_obj, target);
    }
}

// Called when the keys are let go: the character stops on the tile its
// current step ends on.
static void wasd_move_release(int64_t pc_obj)
{
    AnimRunInfo* run_info;
    bool run;

    run_info = wasd_move_current_walk(pc_obj, &run);
    if (run_info != NULL) {
        wasd_move_steer(run_info, 0, 0, wasd_move_step_end(pc_obj, run_info));
    }
}

static void wasd_move_update(int64_t pc_obj)
{
    int dx;
    int dy;
    int rot;
    int steps;
    int64_t from;
    int64_t end;
    bool run;
    bool walk_run;
    AnimRunInfo* run_info;

    dx = 0;
    dy = 0;

    if (wasd_move_enabled()
        && intgame_mode_get() == INTGAME_MODE_MAIN
        && !textedit_ui_is_focused()
        && !wmap_ui_is_created()
        && !dialog_ui_is_local_pc_in_dialog()
        && !combat_turn_based_is_active()
        && !tig_kb_is_key_pressed(SDL_SCANCODE_LCTRL)
        && !tig_kb_is_key_pressed(SDL_SCANCODE_RCTRL)
        && !tig_kb_is_key_pressed(SDL_SCANCODE_LALT)) {
        if (tig_kb_is_key_pressed(SDL_SCANCODE_W)) {
            dy--;
        }
        if (tig_kb_is_key_pressed(SDL_SCANCODE_S)) {
            dy++;
        }
        if (tig_kb_is_key_pressed(SDL_SCANCODE_A)) {
            dx--;
        }
        if (tig_kb_is_key_pressed(SDL_SCANCODE_D)) {
            dx++;
        }
    }

    if (dx == 0 && dy == 0) {
        if (wasd_move_active) {
            wasd_move_active = false;
            wasd_move_release(pc_obj);
        }
        return;
    }

    rot = wasd_move_rotations[dy + 1][dx + 1];
    if (rot != wasd_move_intent) {
        wasd_move_intent = rot;
        wasd_move_slide = 0;
    }

    run = get_always_run(pc_obj)
        || tig_kb_is_key_pressed(SDL_SCANCODE_LSHIFT)
        || tig_kb_is_key_pressed(SDL_SCANCODE_RSHIFT);

    run_info = wasd_move_current_walk(pc_obj, &walk_run);

    // Already walking the right way (walk or run): steer it.
    if (run_info != NULL
        && walk_run == run
        && run_info->path.curr < WASD_MOVE_PATH_LIMIT) {
        from = wasd_move_step_end(pc_obj, run_info);
        steps = wasd_move_choose(pc_obj, from, &rot, &end);
        wasd_move_steer(run_info, rot, steps, end);
        wasd_move_idle_since = SDL_GetTicks();
        wasd_move_active = true;
        return;
    }

    // Standing (or switching between walking and running, or the path is
    // used up): start a walk from here.
    from = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    if (run_info != NULL) {
        from = wasd_move_step_end(pc_obj, run_info);
    }

    steps = wasd_move_choose(pc_obj, from, &rot, &end);
    if (steps == 0) {
        // Nowhere to go.
        if (run_info != NULL) {
            wasd_move_steer(run_info, rot, 0, from);
        }
        wasd_move_active = false;
        return;
    }

    if (run_info == NULL
        && (anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, NULL)
            || anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, NULL))) {
        // A walk is there but not moving: its path is still being made (a
        // moment), or it waits for someone in the way (up to a second).
        // Give it a moment, then cut the wait short.
        if (SDL_GetTicks() - wasd_move_idle_since < WASD_MOVE_STUCK_MS) {
            return;
        }

        sub_424070(pc_obj, 3, false, false);
    }

    wasd_move_start(pc_obj, end, run);
    wasd_move_idle_since = SDL_GetTicks();
    wasd_move_active = true;
}

// Glides the view so the character stays in the middle of the screen while
// walking with the keys (and a moment after, until it settles).
static void wasd_move_camera(int64_t pc_obj)
{
    Uint64 now = SDL_GetTicks();
    Uint64 elapsed = now - wasd_move_camera_tick;
    int64_t dx;
    int64_t dy;
    int64_t step_x;
    int64_t step_y;
    double fraction;

    wasd_move_camera_tick = now;

    if (now >= wasd_move_follow_until) {
        return;
    }

    if (elapsed > 100) {
        elapsed = 100;
    }

    // How far the view must move to put the character's feet in the middle.
    location_calc_dist_from_screen_center(obj_field_int64_get(pc_obj, OBJ_F_LOCATION), &dx, &dy);
    dx -= obj_field_int32_get(pc_obj, OBJ_F_OFFSET_X);
    dy -= obj_field_int32_get(pc_obj, OBJ_F_OFFSET_Y);

    // Close a share of the gap every frame (the same speed at any frame rate).
    fraction = 1.0 - SDL_exp(-(double)elapsed / WASD_MOVE_CAMERA_LAG);
    step_x = (int64_t)((double)dx * fraction);
    step_y = (int64_t)((double)dy * fraction);
    if (step_x == 0 && dx != 0) {
        step_x = dx > 0 ? 1 : -1;
    }
    if (step_y == 0 && dy != 0) {
        step_y = dy > 0 ? 1 : -1;
    }

    scroll_view_by(step_x, step_y);
}

void wasd_move_ping(void)
{
    int64_t pc_obj;

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL || critter_is_dead(pc_obj)) {
        wasd_move_active = false;
        return;
    }

    wasd_move_update(pc_obj);

    if (wasd_move_active) {
        wasd_move_follow_until = SDL_GetTicks() + WASD_MOVE_CAMERA_SETTLE;
    }

    if (intgame_mode_get() == INTGAME_MODE_MAIN) {
        wasd_move_camera(pc_obj);
    }
}
