#ifndef ARCANUM_UI_WASD_MOVE_H_
#define ARCANUM_UI_WASD_MOVE_H_

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "game/anim_private.h"

// REMASTER: WASD movement.
//
// While W, A, S or D is held the player character walks that way on screen
// (two keys give the diagonals); Shift runs (walks with Always Run on), and
// switches gait without stopping. In turn-based combat it steps one
// tile at a time on the character's turn, for action points like a click on
// that tile. While the option is on, the original W (world map), A (repeat
// last hotkey) and S (sleep) shortcuts move to G, Q and Z.
// It can be turned off in Options ("WASD Movement").

#define WASD_MOVE_ENABLED_KEY "wasd movement"

void wasd_move_init(void);
void wasd_move_ping(void);
bool wasd_move_enabled(void);
bool wasd_move_owns_key(SDL_Scancode scancode);

// Steering a walk that is already going (town routes use these too).

// A walk is restarted (a new path from the current tile) once this many of the
// 200 steps its path has room for are used up.
#define WASD_MOVE_PATH_LIMIT 190

AnimRunInfo* wasd_move_current_walk(int64_t pc_obj, bool* run_ptr);
int64_t wasd_move_step_end(int64_t pc_obj, AnimRunInfo* run_info);
void wasd_move_set_target(AnimRunInfo* run_info, int64_t loc);

#endif /* ARCANUM_UI_WASD_MOVE_H_ */
