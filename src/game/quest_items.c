#include "game/quest_items.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#include "game/obj.h"

#define QUEST_ITEMS_PATH "questitems.ini"
#define QUEST_ITEMS_MAX 1024

static int quest_item_names[QUEST_ITEMS_MAX];
static int quest_item_count;

static int quest_items_compare(const void* va, const void* vb)
{
    int a = *(const int*)va;
    int b = *(const int*)vb;

    return (a > b) - (a < b);
}

void quest_items_load(void)
{
    FILE* stream;
    char line[256];

    quest_item_count = 0;

    stream = fopen(QUEST_ITEMS_PATH, "rt");
    if (stream == NULL) {
        return;
    }

    // One item name number per line; ';' starts a comment.
    while (fgets(line, sizeof(line), stream) != NULL && quest_item_count < QUEST_ITEMS_MAX) {
        char* pos = line;
        char* end;
        long name;

        while (isspace((unsigned char)*pos)) {
            pos++;
        }

        if (!isdigit((unsigned char)*pos)) {
            continue;
        }

        name = strtol(pos, &end, 10);
        if (end != pos && name > 0) {
            quest_item_names[quest_item_count++] = (int)name;
        }
    }

    fclose(stream);

    qsort(quest_item_names, quest_item_count, sizeof(*quest_item_names), quest_items_compare);
}

bool quest_item_is(int64_t item_obj)
{
    int name;

    if (item_obj == OBJ_HANDLE_NULL || quest_item_count == 0) {
        return false;
    }

    name = obj_field_int32_get(item_obj, OBJ_F_NAME);

    return bsearch(&name, quest_item_names, quest_item_count, sizeof(*quest_item_names), quest_items_compare) != NULL;
}
