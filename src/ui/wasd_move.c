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
// rewritten every frame to go the way the keys point. When the keys point
// another way than the step being walked, that step is turned at once, in the
// middle (`wasd_move_turn`), and the character is eased onto the new line over
// a few frames (`wasd_move_straighten`). The view glides after the character
// on a damped spring (`wasd_move_camera`).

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

// Screen offset (pixels) from a tile's centre to the centre of the tile the
// step towards each rotation ends on.
static const int wasd_move_step_x[8] = { 0, 40, 80, 40, 0, -40, -80, -40 };
static const int wasd_move_step_y[8] = { -40, -20, 0, 20, 40, 20, 0, -20 };

// After a turn in the middle of a step, the sideways part of the character's
// offset is taken away over about this long (ms), so it lines up with the new
// way without a jump.
#define WASD_MOVE_STRAIGHTEN_TIME 35.0

// The view glides after the character like a damped spring: it gets there in
// about this long (s) ...
#define WASD_MOVE_CAMERA_SMOOTH 0.28
// ... never faster than this (pixels per second) ...
#define WASD_MOVE_CAMERA_MAX_SPEED 2400.0
// ... and keeps following this long (ms) after the keys are let go.
#define WASD_MOVE_CAMERA_SETTLE 1500

// Dead zone: the view stays put while the character is within this far
// (pixels) of the middle of the screen, sideways and up or down (about a tile
// and a half each way); past it, the view follows so the character stays on its
// edge.
#define WASD_MOVE_CAMERA_DEAD_X 64.0
#define WASD_MOVE_CAMERA_DEAD_Y 32.0

// A walk that has not moved for this long (ms) while the keys are held is
// waiting for something (someone in the way): it is restarted.
#define WASD_MOVE_STUCK_MS 250

// How long (ms) followers count as in the way after one did not step aside.
#define WASD_MOVE_FOLLOWERS_BLOCK_MS 1500

// Whether the last frame had a WASD walk going.
static bool wasd_move_active;

// The way the keys point, and which side the character slides along an
// obstacle in the way (-1 left of it, 1 right, 0 not sliding).
static int wasd_move_intent = -1;
static int wasd_move_slide;

// Since when the character, while the keys are held, has had no walk going.
static Uint64 wasd_move_idle_since;

// Since when starting a walk has failed (0: it has not).
static Uint64 wasd_move_fail_since;

// The tile and way of the last turn made in the middle of a step, while its
// sideways offset is still being taken away.
static bool wasd_move_straightening;
static int64_t wasd_move_turn_loc;
static int wasd_move_turn_rot;

// Last frame's time and how long it took (ms).
static Uint64 wasd_move_tick;
static Uint64 wasd_move_elapsed;

// Camera: until when to keep following, the spring's speed (pixels per
// second) and the parts of a pixel not scrolled yet.
static Uint64 wasd_move_follow_until;
static double wasd_move_camera_vx;
static double wasd_move_camera_vy;
static double wasd_move_camera_rest_x;
static double wasd_move_camera_rest_y;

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

// Whether the character's own followers count as in the way. They do not:
// they are asked to step aside (`wasd_move_clear_way`). If one does not, and
// the walk gets stuck on it, they count as in the way for a moment, and the
// character goes round them.
static Uint64 wasd_move_followers_block_until;

static bool wasd_move_followers_block(void)
{
    // In turn-based combat followers act only on their own turn, so they
    // cannot step aside.
    return combat_turn_based_is_active()
        || SDL_GetTicks() < wasd_move_followers_block_until;
}

// Whether someone else stands on `loc` (a passer-by, or a follower when they
// count). Walking into them makes the engine wait a second for them to move,
// so such tiles are walked around instead.
static bool wasd_move_occupied(int64_t pc_obj, int64_t loc)
{
    ObjectList objects;
    ObjectNode* node;
    bool occupied = false;
    bool followers_block = wasd_move_followers_block();

    object_list_location(loc, OBJ_TM_CRITTER, &objects);
    for (node = objects.head; node != NULL; node = node->next) {
        if (node->obj != pc_obj
            && !critter_is_dead(node->obj)
            && (followers_block || critter_leader_get(node->obj) != pc_obj)) {
            occupied = true;
            break;
        }
    }
    object_list_destroy(&objects);

    return occupied;
}

// Whether the step from `loc` towards `rot` is blocked: by walls, scenery,
// doors the character cannot open, or someone in the way. A diagonal step
// (even rotation) crosses a corner, so it is blocked by someone on either
// tile beside it too.
static bool wasd_move_step_blocked(int64_t pc_obj, int64_t loc, int rot, int64_t next)
{
    int64_t side;

    if (tile_is_blocking(next, false)
        || object_traversal_is_blocked(pc_obj, loc, rot, OBJ_TRAVERSAL_IGNORE_CRITTERS, NULL)
        || wasd_move_occupied(pc_obj, next)) {
        return true;
    }

    if ((rot & 1) == 0) {
        if ((location_in_dir(loc, (rot + 7) % 8, &side) && wasd_move_occupied(pc_obj, side))
            || (location_in_dir(loc, (rot + 1) % 8, &side) && wasd_move_occupied(pc_obj, side))) {
            return true;
        }
    }

    return false;
}

// Asks the character's followers standing on `loc` to step aside.
static void wasd_move_push_followers(int64_t pc_obj, int64_t loc)
{
    ObjectList objects;
    ObjectNode* node;

    object_list_location(loc, OBJ_TM_CRITTER, &objects);
    for (node = objects.head; node != NULL; node = node->next) {
        if (node->obj != pc_obj
            && !critter_is_dead(node->obj)
            && critter_leader_get(node->obj) == pc_obj) {
            anim_goal_please_move(pc_obj, node->obj);
        }
    }
    object_list_destroy(&objects);
}

// Asks followers in the way of the next few steps from `loc` towards `rot`
// (and beside them, for diagonal steps) to step aside before the character
// gets there. A few times a second at most.
static void wasd_move_clear_way(int64_t pc_obj, int64_t loc, int rot, int steps)
{
    static Uint64 last;
    Uint64 now = SDL_GetTicks();
    int64_t side;
    int index;

    if (now - last < 200) {
        return;
    }
    last = now;

    for (index = 0; index < steps && index < 3; index++) {
        if ((rot & 1) == 0) {
            if (location_in_dir(loc, (rot + 7) % 8, &side)) {
                wasd_move_push_followers(pc_obj, side);
            }
            if (location_in_dir(loc, (rot + 1) % 8, &side)) {
                wasd_move_push_followers(pc_obj, side);
            }
        }

        if (!location_in_dir(loc, rot, &loc)) {
            break;
        }
        wasd_move_push_followers(pc_obj, loc);
    }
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

        if (wasd_move_step_blocked(pc_obj, *end_ptr, rot, next)) {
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
    int turn;

    steps = wasd_move_probe(pc_obj, loc, rot, WASD_MOVE_LOOKAHEAD, end_ptr);
    if (steps > 0) {
        wasd_move_slide = 0;
        return steps;
    }

    // Along the obstacle: first half a turn to either side, then (pushing
    // into a corner or square against a wall) a quarter turn.
    for (turn = 1; turn <= 2; turn++) {
        ccw_steps = wasd_move_probe(pc_obj, loc, (rot + 8 - turn) % 8, WASD_MOVE_LOOKAHEAD, &ccw_end);
        cw_steps = wasd_move_probe(pc_obj, loc, (rot + turn) % 8, WASD_MOVE_LOOKAHEAD, &cw_end);
        if (ccw_steps == 0 && cw_steps == 0) {
            continue;
        }

        // Keep sliding to the same side as before (no zig-zag), unless that
        // side is closed; otherwise take the side with more room.
        if (cw_steps == 0
            || (ccw_steps > 0 && wasd_move_slide < 0)
            || (wasd_move_slide == 0 && ccw_steps >= cw_steps)) {
            wasd_move_slide = -1;
            *rot_ptr = (rot + 8 - turn) % 8;
            *end_ptr = ccw_end;
            return ccw_steps;
        }

        wasd_move_slide = 1;
        *rot_ptr = (rot + turn) % 8;
        *end_ptr = cw_end;
        return cw_steps;
    }

    return 0;
}

// The character's walk (or run) to a tile, if one is going and its path is
// ready. `*run_ptr` tells whether it runs now.
static AnimRunInfo* wasd_move_current_walk(int64_t pc_obj, bool* run_ptr)
{
    AnimID anim_id;
    AnimRunInfo* run_info;

    if (!anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, &anim_id)
        && !anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, &anim_id)) {
        return NULL;
    }

    if (!anim_id_to_run_info(&anim_id, &run_info)) {
        return NULL;
    }

    // Bit 0x40: running (whichever goal started the walk).
    *run_ptr = (run_info->flags & 0x40) != 0;

    // Bit 0x01: the path is being (re)made.
    if ((run_info->path.flags & 0x01) != 0
        || run_info->path.curr < 0
        || run_info->path.curr >= run_info->path.max) {
        return NULL;
    }

    return run_info;
}

// Switches the walk going between walking and running without stopping it
// (as the engine does when a walk is told to run): the run flag is set or
// cleared, the frame of the walk is swapped for the same frame of the other
// gait, and the speed is worked out again on the next frame. Running is
// refused (and the walk goes on walking) when the character carries too much
// or is out of fatigue, as in the engine.
static void wasd_move_set_running(int64_t pc_obj, AnimRunInfo* run_info, bool run)
{
    tig_art_id_t art_id;
    tig_art_id_t new_art_id;
    TigArtFrameData frame_data;
    int anim;

    if (run) {
        if (critter_fatigue_current(pc_obj) <= 0) {
            return;
        }
        turn_on_running(run_info->id);
        if ((run_info->flags & 0x40) == 0) {
            return;
        }
    } else {
        run_info->flags &= ~0x40;
    }

    art_id = obj_field_int32_get(pc_obj, OBJ_F_CURRENT_AID);
    anim = tig_art_id_anim_get(art_id);
    if (anim == TIG_ART_ANIM_WALK || anim == TIG_ART_ANIM_RUN) {
        new_art_id = tig_art_id_anim_set(art_id, run ? TIG_ART_ANIM_RUN : TIG_ART_ANIM_WALK);
        if (tig_art_frame_data(new_art_id, &frame_data) != TIG_OK) {
            new_art_id = tig_art_id_frame_set(new_art_id, 0);
        }
        object_set_current_aid(pc_obj, new_art_id);
    }

    // Bit 0x80: work out the speed (frame time) again.
    run_info->flags |= 0x80;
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

static bool wasd_move_start(int64_t pc_obj, int64_t target, bool run)
{
    if (run) {
        return anim_goal_run_to_tile(pc_obj, target);
    }

    return anim_goal_move_to_tile(pc_obj, target);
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

// Turns the character towards `rot` at once, in the middle of its step. The
// engine walks a step in two halves: out from the tile the character stands
// on (its offset grows away from the tile's centre) and, once the character
// is over the next tile, in to that tile's centre. Either way the step being
// walked is changed into a step from the tile the character is over now,
// towards `rot`, and its offset is kept: the engine moves it on along the new
// way, and `wasd_move_straighten` takes the sideways part away.
static bool wasd_move_turn(int64_t pc_obj, AnimRunInfo* run_info, int rot)
{
    int64_t loc;
    int64_t next;
    tig_art_id_t art_id;
    ObjectList traps;
    bool trap;

    if ((obj_field_int32_get(pc_obj, OBJ_F_SPELL_FLAGS) & OSF_FLOATING) != 0) {
        return false;
    }

    loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    if (!location_in_dir(loc, rot, &next)) {
        return false;
    }

    // Bit 0x02: the character is over the step's tile and has not reached
    // its centre. The engine springs traps and slips there only once the
    // centre is reached, so on such a tile the step is finished first.
    if ((run_info->path.flags & 0x02) != 0) {
        if (tile_is_slippery(loc)) {
            return false;
        }

        object_list_location(loc, OBJ_TM_TRAP, &traps);
        trap = traps.head != NULL;
        object_list_destroy(&traps);
        if (trap) {
            return false;
        }
    }

    run_info->path.rotations[run_info->path.curr] = (int8_t)rot;
    run_info->path.flags &= ~0x02;

    // A diagonal step (even rotation) crosses a corner and remembers where
    // it ends.
    run_info->extra_target_tile = (rot & 1) != 0 ? 0 : next;

    // The same frame of the walk, facing the new way.
    art_id = obj_field_int32_get(pc_obj, OBJ_F_CURRENT_AID);
    object_set_current_aid(pc_obj, tig_art_id_rotation_set(art_id, rot));

    wasd_move_straightening = true;
    wasd_move_turn_loc = loc;
    wasd_move_turn_rot = rot;

    return true;
}

// After a turn in the middle of a step, moves the character a little towards
// the line from the centre of the tile it turned on along the new way, every
// frame, until it is on it (or turns again). The tiles it then walks over lie
// on that line, so this goes on over them if the step ends first.
static void wasd_move_straighten(int64_t pc_obj)
{
    AnimRunInfo* run_info;
    bool run;
    int offset_x;
    int offset_y;
    int64_t x;
    int64_t y;
    int64_t anchor_x;
    int64_t anchor_y;
    double px;
    double py;
    int vx;
    int vy;
    double along;
    double side_x;
    double side_y;
    double fraction;
    int move_x;
    int move_y;

    if (!wasd_move_straightening) {
        return;
    }

    run_info = wasd_move_current_walk(pc_obj, &run);
    if (run_info == NULL
        || run_info->path.rotations[run_info->path.curr] != wasd_move_turn_rot) {
        wasd_move_straightening = false;
        return;
    }

    // Where the character's feet are, from the centre of the tile it
    // turned on (both on the screen, so the view scrolling does not count).
    offset_x = obj_field_int32_get(pc_obj, OBJ_F_OFFSET_X);
    offset_y = obj_field_int32_get(pc_obj, OBJ_F_OFFSET_Y);
    location_xy(obj_field_int64_get(pc_obj, OBJ_F_LOCATION), &x, &y);
    location_xy(wasd_move_turn_loc, &anchor_x, &anchor_y);
    px = (double)(x - anchor_x + offset_x);
    py = (double)(y - anchor_y + offset_y);

    vx = wasd_move_step_x[wasd_move_turn_rot];
    vy = wasd_move_step_y[wasd_move_turn_rot];

    along = (px * vx + py * vy) / (double)(vx * vx + vy * vy);
    side_x = px - along * vx;
    side_y = py - along * vy;

    fraction = 1.0 - SDL_exp(-(double)wasd_move_elapsed / WASD_MOVE_STRAIGHTEN_TIME);
    move_x = (int)(side_x * fraction);
    move_y = (int)(side_y * fraction);

    // At least a pixel at a time, but never past the line.
    if (move_x == 0 && SDL_fabs(side_x) >= 1.0) {
        move_x = side_x > 0 ? 1 : -1;
    }
    if (move_y == 0 && SDL_fabs(side_y) >= 1.0) {
        move_y = side_y > 0 ? 1 : -1;
    }

    if (move_x == 0 && move_y == 0) {
        wasd_move_straightening = false;
        return;
    }

    object_set_offset(pc_obj, offset_x - move_x, offset_y - move_y);
}

// In turn-based combat, on the character's turn: one step at a time, to the
// next tile the keys point to, each an ordinary walk the engine charges action
// points for (as a click on that tile would). Holding the keys takes the next
// step once the last one is done, while the action points last.
static void wasd_move_update_turn_based(int64_t pc_obj, int rot, bool run)
{
    int64_t loc;
    int64_t end;
    int64_t target;

    if (combat_turn_based_whos_turn_get() != pc_obj) {
        wasd_move_active = false;
        return;
    }

    // Still on the last step (or doing something else).
    if (anim_is_current_goal_type(pc_obj, AG_MOVE_TO_TILE, NULL)
        || anim_is_current_goal_type(pc_obj, AG_RUN_TO_TILE, NULL)) {
        return;
    }

    loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    if (wasd_move_choose(pc_obj, loc, &rot, &end) == 0
        || !location_in_dir(loc, rot, &target)) {
        wasd_move_active = false;
        return;
    }

    // Not enough action points left: stand (the engine would stop the walk
    // before its first step anyway).
    if (!combat_check_move_to(pc_obj, target)) {
        wasd_move_active = false;
        return;
    }

    if (!wasd_move_start(pc_obj, target, run)) {
        wasd_move_active = false;
        return;
    }

    wasd_move_active = true;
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

    // Shift switches gait: it runs, or with Always Run on, it walks.
    run = get_always_run(pc_obj)
        != (tig_kb_is_key_pressed(SDL_SCANCODE_LSHIFT)
            || tig_kb_is_key_pressed(SDL_SCANCODE_RSHIFT));

    if (combat_turn_based_is_active()) {
        wasd_move_update_turn_based(pc_obj, rot, run);
        return;
    }

    run_info = wasd_move_current_walk(pc_obj, &walk_run);

    // Already walking: steer it (and switch between walking and running on
    // the go).
    if (run_info != NULL
        && run_info->path.curr < WASD_MOVE_PATH_LIMIT) {
        int turn_rot = rot;

        if (walk_run != run) {
            wasd_move_set_running(pc_obj, run_info, run);
        }

        // The keys point another way than the step being walked: turn now,
        // not once the step is done.
        if (wasd_move_choose(pc_obj, obj_field_int64_get(pc_obj, OBJ_F_LOCATION), &turn_rot, &end) > 0
            && turn_rot != run_info->path.rotations[run_info->path.curr]) {
            wasd_move_turn(pc_obj, run_info, turn_rot);
        }

        from = wasd_move_step_end(pc_obj, run_info);
        steps = wasd_move_choose(pc_obj, from, &rot, &end);
        wasd_move_steer(run_info, rot, steps, end);
        wasd_move_clear_way(pc_obj, obj_field_int64_get(pc_obj, OBJ_F_LOCATION), rot, steps + 1);
        wasd_move_idle_since = SDL_GetTicks();
        wasd_move_active = true;
        return;
    }

    // Standing (or the path is used up): start a walk from here.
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

        // Most likely a follower did not step aside: go round them for a
        // while.
        wasd_move_followers_block_until = SDL_GetTicks() + WASD_MOVE_FOLLOWERS_BLOCK_MS;
        sub_424070(pc_obj, 3, false, false);

        steps = wasd_move_choose(pc_obj, from, &rot, &end);
        if (steps == 0) {
            wasd_move_active = false;
            return;
        }
    }

    wasd_move_clear_way(pc_obj, from, rot, steps);

    if (!wasd_move_start(pc_obj, end, run)) {
        // No path there (someone in the way the probe let through, most
        // likely a follower that has not stepped aside yet). Try again next
        // frame; if it goes on, go round followers for a while.
        if (wasd_move_fail_since == 0) {
            wasd_move_fail_since = SDL_GetTicks();
        } else if (SDL_GetTicks() - wasd_move_fail_since >= WASD_MOVE_STUCK_MS) {
            wasd_move_followers_block_until = SDL_GetTicks() + WASD_MOVE_FOLLOWERS_BLOCK_MS;
            wasd_move_fail_since = 0;
        }
        wasd_move_active = false;
        return;
    }

    wasd_move_fail_since = 0;
    wasd_move_idle_since = SDL_GetTicks();
    wasd_move_active = true;
}

// One axis of the camera spring (critically damped, as in the usual "smooth
// damp"): `gap` is how far the view is from where it should be. Returns how
// far to move it this frame and updates the speed `*v_ptr`.
static double wasd_move_camera_spring(double gap, double* v_ptr, double seconds)
{
    double omega = 2.0 / WASD_MOVE_CAMERA_SMOOTH;
    double x = omega * seconds;
    double decay = 1.0 / (1.0 + x + 0.48 * x * x + 0.235 * x * x * x);
    double change = -gap;
    double max_change = WASD_MOVE_CAMERA_MAX_SPEED * WASD_MOVE_CAMERA_SMOOTH;
    double temp;
    double move;

    if (change > max_change) {
        change = max_change;
    } else if (change < -max_change) {
        change = -max_change;
    }

    temp = (*v_ptr + omega * change) * seconds;
    *v_ptr = (*v_ptr - omega * temp) * decay;
    move = -change + (change + temp) * decay;

    // Do not swing past the target.
    if ((gap > 0.0) == (move > gap)) {
        *v_ptr = 0.0;
        move = gap;
    }

    return move;
}

// How far the view must move along one axis to bring the character, `gap`
// away from the middle, back to the edge of the dead zone (0 inside it).
static double wasd_move_camera_dead_zone(double gap, double dead)
{
    if (gap > dead) {
        return gap - dead;
    }

    if (gap < -dead) {
        return gap + dead;
    }

    return 0.0;
}

// Glides the view after the character while walking with the keys (and a
// moment after, until it settles), so it stays near the middle of the screen.
static void wasd_move_camera(int64_t pc_obj)
{
    Uint64 now = SDL_GetTicks();
    double seconds;
    int64_t dx;
    int64_t dy;
    double move_x;
    double move_y;
    int64_t step_x;
    int64_t step_y;

    if (now >= wasd_move_follow_until) {
        wasd_move_camera_vx = 0.0;
        wasd_move_camera_vy = 0.0;
        wasd_move_camera_rest_x = 0.0;
        wasd_move_camera_rest_y = 0.0;
        return;
    }

    seconds = (double)wasd_move_elapsed / 1000.0;
    if (seconds <= 0.0) {
        return;
    }
    if (seconds > 0.1) {
        seconds = 0.1;
    }

    // How far the view must move to put the character's feet in the middle
    // (less the parts of a pixel it has moved already).
    location_calc_dist_from_screen_center(obj_field_int64_get(pc_obj, OBJ_F_LOCATION), &dx, &dy);
    dx -= obj_field_int32_get(pc_obj, OBJ_F_OFFSET_X);
    dy -= obj_field_int32_get(pc_obj, OBJ_F_OFFSET_Y);

    move_x = wasd_move_camera_rest_x
        + wasd_move_camera_spring(wasd_move_camera_dead_zone((double)dx - wasd_move_camera_rest_x, WASD_MOVE_CAMERA_DEAD_X),
            &wasd_move_camera_vx,
            seconds);
    move_y = wasd_move_camera_rest_y
        + wasd_move_camera_spring(wasd_move_camera_dead_zone((double)dy - wasd_move_camera_rest_y, WASD_MOVE_CAMERA_DEAD_Y),
            &wasd_move_camera_vy,
            seconds);

    step_x = (int64_t)move_x;
    step_y = (int64_t)move_y;
    wasd_move_camera_rest_x = move_x - (double)step_x;
    wasd_move_camera_rest_y = move_y - (double)step_y;

    scroll_view_by(step_x, step_y);
}

void wasd_move_ping(void)
{
    int64_t pc_obj;
    Uint64 now;

    now = SDL_GetTicks();
    wasd_move_elapsed = now - wasd_move_tick;
    wasd_move_tick = now;
    if (wasd_move_elapsed > 100) {
        wasd_move_elapsed = 100;
    }

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL || critter_is_dead(pc_obj)) {
        wasd_move_active = false;
        return;
    }

    wasd_move_update(pc_obj);
    wasd_move_straighten(pc_obj);

    if (wasd_move_active) {
        wasd_move_follow_until = SDL_GetTicks() + WASD_MOVE_CAMERA_SETTLE;
    }

    if (intgame_mode_get() == INTGAME_MODE_MAIN) {
        wasd_move_camera(pc_obj);
    }
}
