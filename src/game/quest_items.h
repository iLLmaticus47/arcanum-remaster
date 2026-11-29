#ifndef GAME_QUEST_ITEMS_H_
#define GAME_QUEST_ITEMS_H_

#include <stdbool.h>
#include <stdint.h>

// REMASTER: Quest items.
//
// Items whose own name (OBJ_F_NAME) is checked for, handed over or taken by
// the game's dialogues and scripts, listed in `questitems.ini` next to the
// executable (built by remaster/tools/Find-QuestItems.ps1). Nothing is stored
// in saves.

void quest_items_load(void);
bool quest_item_is(int64_t item_obj);

#endif /* GAME_QUEST_ITEMS_H_ */
