#ifndef ARCANUM_UI_TOWN_ROUTE_H_
#define ARCANUM_UI_TOWN_ROUTE_H_

#include <stdbool.h>
#include <stdint.h>

// REMASTER: Town routes.
//
// The way the player character goes when sent somewhere on the town map. The
// engine's own path search only reaches 32 tiles, and when it finds nothing it
// walks the character straight at the target until something stops them. Here
// the whole way is worked out first, on the same rules the engine walks by
// (walls, doors, scenery, windows, known traps), from any place to any other:
// out of a house, round the block, across the town. The character then follows
// it tile by tile, walks round people in the way, and if the way turns out to
// be closed, looks for another one.

// The longest way, in tiles.
#define TOWN_ROUTE_MAX_STEPS 16000

// Forgets what is known about the map around (doors may have been opened or
// closed since).
void town_route_reset_map(void);

// Finds the way from `from` to `to`, or when `to` cannot be reached, to the
// reachable tile nearest to it. Writes every tile after `from` to `locs` and
// returns their number (0: no way to get any closer).
int town_route_find(int64_t from, int64_t to, int64_t* locs, int max);

// Starts over: an empty route from the tile `from`.
void town_route_begin(int64_t from);

// Adds tiles (as from `town_route_find`) up to the next stop of the route.
void town_route_add(const int64_t* locs, int count);

// Sends the character along the route.
void town_route_go(void);

// Leaves the route.
void town_route_stop(void);

// Keeps the character on the route (called once per frame).
void town_route_ping(void);

#endif /* ARCANUM_UI_TOWN_ROUTE_H_ */
