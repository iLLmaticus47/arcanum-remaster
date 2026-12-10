#include "game/rarity.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_stdinc.h>

#include "game/item.h"
#include "game/obj.h"

#define RARITY_PATH "rarity.ini"
#define RARITY_MAX_ENTRIES 2048

typedef struct RarityEntry {
    int description;
    ItemRarity rarity;
} RarityEntry;

static int rarity_compare(const void* va, const void* vb);
static ItemRarity rarity_parse_tier(const char* str);

static RarityEntry rarity_entries[RARITY_MAX_ENTRIES];
static int rarity_num_entries;

static const char* rarity_names[ITEM_RARITY_COUNT] = {
    "",
    "Common",
    "Rare",
    "Epic",
    "Legendary",
    "Divine",
};

// Reads `rarity.ini`: one `<description number> = <tier>` per line, `;` or
// `#` starts a comment. Tiers: common, rare, epic, legendary, divine.
void rarity_load(void)
{
    FILE* stream;
    char line[512];
    char* comment;
    char* sep;
    char* end;
    long description;
    ItemRarity rarity;

    rarity_num_entries = 0;

    stream = fopen(RARITY_PATH, "rt");
    if (stream == NULL) {
        return;
    }

    while (fgets(line, sizeof(line), stream) != NULL
        && rarity_num_entries < RARITY_MAX_ENTRIES) {
        comment = strpbrk(line, ";#");
        if (comment != NULL) {
            *comment = '\0';
        }

        sep = strchr(line, '=');
        if (sep == NULL) {
            continue;
        }
        *sep = '\0';

        description = strtol(line, &end, 10);
        if (end == line || description <= 0) {
            continue;
        }

        rarity = rarity_parse_tier(sep + 1);
        if (rarity == ITEM_RARITY_NONE) {
            continue;
        }

        rarity_entries[rarity_num_entries].description = (int)description;
        rarity_entries[rarity_num_entries].rarity = rarity;
        rarity_num_entries++;
    }

    fclose(stream);

    qsort(rarity_entries, rarity_num_entries, sizeof(*rarity_entries), rarity_compare);
}

void rarity_unload(void)
{
    rarity_num_entries = 0;
}

// Tier of the item's description, whether or not it is identified.
static ItemRarity rarity_lookup(int64_t item_obj)
{
    RarityEntry key;
    RarityEntry* found;

    key.description = obj_field_int32_get(item_obj, OBJ_F_DESCRIPTION);
    found = bsearch(&key, rarity_entries, rarity_num_entries, sizeof(*rarity_entries), rarity_compare);

    return found != NULL ? found->rarity : ITEM_RARITY_NONE;
}

bool rarity_is_indestructible(int64_t item_obj)
{
    if (item_obj == OBJ_HANDLE_NULL || rarity_num_entries == 0) {
        return false;
    }

    switch (obj_field_int32_get(item_obj, OBJ_F_TYPE)) {
    case OBJ_TYPE_WEAPON:
    case OBJ_TYPE_ARMOR:
        break;
    default:
        return false;
    }

    return rarity_lookup(item_obj) == ITEM_RARITY_DIVINE;
}

ItemRarity rarity_get(int64_t item_obj)
{
    if (item_obj == OBJ_HANDLE_NULL || rarity_num_entries == 0) {
        return ITEM_RARITY_NONE;
    }

    if (!item_is_item(item_obj)) {
        return ITEM_RARITY_NONE;
    }

    // Unidentified magick items show a generic name; keep their tier hidden.
    if (obj_field_int32_get(item_obj, OBJ_F_ITEM_MAGIC_TECH_COMPLEXITY) > 0
        && !item_is_identified(item_obj)) {
        return ITEM_RARITY_NONE;
    }

    return rarity_lookup(item_obj);
}

const char* rarity_name(ItemRarity rarity)
{
    if (rarity < 0 || rarity >= ITEM_RARITY_COUNT) {
        return "";
    }

    return rarity_names[rarity];
}

int rarity_compare(const void* va, const void* vb)
{
    const RarityEntry* a = (const RarityEntry*)va;
    const RarityEntry* b = (const RarityEntry*)vb;

    return (a->description > b->description) - (a->description < b->description);
}

ItemRarity rarity_parse_tier(const char* str)
{
    char tier[32];
    size_t len = 0;

    while (isspace((unsigned char)*str)) {
        str++;
    }

    while (str[len] != '\0' && !isspace((unsigned char)str[len]) && len < sizeof(tier) - 1) {
        tier[len] = str[len];
        len++;
    }
    tier[len] = '\0';

    if (SDL_strcasecmp(tier, "common") == 0) return ITEM_RARITY_COMMON;
    if (SDL_strcasecmp(tier, "rare") == 0) return ITEM_RARITY_RARE;
    if (SDL_strcasecmp(tier, "epic") == 0) return ITEM_RARITY_EPIC;
    if (SDL_strcasecmp(tier, "legendary") == 0) return ITEM_RARITY_LEGENDARY;
    if (SDL_strcasecmp(tier, "divine") == 0) return ITEM_RARITY_DIVINE;

    return ITEM_RARITY_NONE;
}
