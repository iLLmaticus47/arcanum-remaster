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

// How many tiles ahead of the character the walk target is kept. The target
// moves along as the character does, so walking never pauses; on release the
// character stops within a tile.
#define WASD_MOVE_LOOKAHEAD 3

// Rotation (as `location_in_dir` uses it) for a screen direction, indexed by
// [dy + 1][dx + 1] (dx: -1 left, 1 right; dy: -1 up, 1 down). On the
// isometric grid screen x is 40 * (y - x) and screen y 20 * (y + x).
static const int wasd_move_rotations[3][3] = {
    { 7, 0, 1 },
    { 6, -1, 2 },
    { 5, 4, 3 },
};

// The view follows the character with this lag (ms) ...
#define WASD_MOVE_CAMERA_LAG 140.0
// ... and keeps following this long (ms) after the keys are let go.
#define WASD_MOVE_CAMERA_SETTLE 1200

static void wasd_move_update(int64_t pc_obj);

// Whether the last frame had a WASD order going, where it was headed and the
// rotation it was walking.
static bool wasd_move_active;
static int64_t wasd_move_target;
static int wasd_move_rot;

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
            || object_traversal_is_blocked(pc_obj, *end_ptr, rot, 0, NULL)) {
            break;
        }

        *end_ptr = next;
        steps++;
    }

    return steps;
}

// Whether the character is still carrying out our last order.
static bool wasd_move_is_current(int64_t pc_obj)
{
    AnimID anim_id;
    AnimRunInfo* run_info;

    if (!anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, &anim_id)
        && !anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, &anim_id)) {
        return false;
    }

    return anim_id_to_run_info(&anim_id, &run_info)
        && run_info->goals[0].params[AGDATA_TARGET_TILE].loc == wasd_move_target;
}

static void wasd_move_issue(int64_t pc_obj, int64_t target, bool run)
{
    if (run) {
        anim_goal_run_to_tile(pc_obj, target);
    } else {
        anim_goal_move_to_tile(pc_obj, target);
    }

    wasd_move_target = target;
}

// Called when the keys are let go: shorten the walk so the character stops
// on the next tile instead of finishing the lookahead.
static void wasd_move_release(int64_t pc_obj)
{
    int64_t loc;
    int64_t end;
    AnimID anim_id;

    if (!wasd_move_is_current(pc_obj)) {
        return;
    }

    loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    if (wasd_move_probe(pc_obj, loc, wasd_move_rot, 1, &end) == 1) {
        wasd_move_issue(pc_obj,
            end,
            anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, &anim_id));
    }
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

static void wasd_move_update(int64_t pc_obj)
{
    int dx;
    int dy;
    int rot;
    int64_t loc;
    int64_t target;
    bool run;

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
    loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);

    // Straight ahead; if that is blocked right away, slide along the
    // obstacle by trying the two neighbouring directions.
    if (wasd_move_probe(pc_obj, loc, rot, WASD_MOVE_LOOKAHEAD, &target) == 0) {
        int64_t ccw_target;
        int64_t cw_target;
        int ccw_steps = wasd_move_probe(pc_obj, loc, (rot + 7) % 8, WASD_MOVE_LOOKAHEAD, &ccw_target);
        int cw_steps = wasd_move_probe(pc_obj, loc, (rot + 1) % 8, WASD_MOVE_LOOKAHEAD, &cw_target);

        if (ccw_steps == 0 && cw_steps == 0) {
            // Nowhere to go: just face that way and wait.
            wasd_move_active = false;
            return;
        }

        if (ccw_steps >= cw_steps) {
            target = ccw_target;
            rot = (rot + 7) % 8;
        } else {
            target = cw_target;
            rot = (rot + 1) % 8;
        }
    }

    run = get_always_run(pc_obj)
        || tig_kb_is_key_pressed(SDL_SCANCODE_LSHIFT)
        || tig_kb_is_key_pressed(SDL_SCANCODE_RSHIFT);

    if (!wasd_move_active
        || target != wasd_move_target
        || !wasd_move_is_current(pc_obj)) {
        wasd_move_issue(pc_obj, target, run);
    }

    wasd_move_active = true;
    wasd_move_rot = rot;
}
