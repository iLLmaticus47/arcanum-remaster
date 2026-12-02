#ifndef ARCANUM_UI_WASD_MOVE_H_
#define ARCANUM_UI_WASD_MOVE_H_

#include <stdbool.h>

#include <SDL3/SDL.h>

// REMASTER: WASD movement.
//
// While W, A, S or D is held the player character walks that way on screen
// (two keys give the diagonals); Shift runs. In turn-based combat it steps one
// tile at a time on the character's turn, for action points like a click on
// that tile. The original W (world map),
// A (repeat last hotkey) and S (sleep) shortcuts are taken over while the
// option is on; those are still reachable through the interface buttons.
// It can be turned off in Options ("WASD Movement").

#define WASD_MOVE_ENABLED_KEY "wasd movement"

void wasd_move_init(void);
void wasd_move_ping(void);
bool wasd_move_enabled(void);
bool wasd_move_owns_key(SDL_Scancode scancode);

#endif /* ARCANUM_UI_WASD_MOVE_H_ */
