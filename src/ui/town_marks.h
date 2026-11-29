#ifndef ARCANUM_UI_TOWN_MARKS_H_
#define ARCANUM_UI_TOWN_MARKS_H_

#include <stdbool.h>
#include <stdint.h>

// REMASTER: Town map labels.
//
// While the player walks through a town, the shops and services seen nearby
// (merchants by the kind of goods they stock, innkeepers and healers by name)
// are remembered in `townmarks.ini` next to the executable, so they can be
// labelled on that town's map (only where the map has been explored). Nothing
// is stored in saves. The labels can be turned off in Options ("Town Map
// Labels").

#define TOWN_MARKS_ENABLED_KEY "town map labels"

void town_marks_init(void);
void town_marks_exit(void);

// Looks around the player every few seconds (called once per frame).
void town_marks_ping(void);

bool town_marks_enabled(void);
int town_marks_count(void);
bool town_marks_get(int index, int townmap, int64_t* loc_ptr, const char** label_ptr);

#endif /* ARCANUM_UI_TOWN_MARKS_H_ */
