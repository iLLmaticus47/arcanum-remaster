#ifndef GAME_RARITY_H_
#define GAME_RARITY_H_

#include <stdbool.h>
#include <stdint.h>

// REMASTER: Item rarity tiers.
//
// The tier of an item is looked up by its (identified) description number in
// `rarity.ini` next to the executable. Nothing is stored in saves. Magickal
// items reveal their tier only once identified, like their other magick
// properties.

typedef enum ItemRarity {
    ITEM_RARITY_NONE,
    ITEM_RARITY_COMMON,
    ITEM_RARITY_RARE,
    ITEM_RARITY_EPIC,
    ITEM_RARITY_LEGENDARY,
    ITEM_RARITY_DIVINE,
    ITEM_RARITY_COUNT,
} ItemRarity;

void rarity_load(void);
void rarity_unload(void);
ItemRarity rarity_get(int64_t item_obj);
const char* rarity_name(ItemRarity rarity);

// REMASTER: Divine weapons and armor cannot be damaged, broken or destroyed.
// This holds whether or not the item is identified.
bool rarity_is_indestructible(int64_t item_obj);

#endif /* GAME_RARITY_H_ */
