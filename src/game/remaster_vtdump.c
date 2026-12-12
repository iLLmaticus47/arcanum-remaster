// REMASTER: Developer tool for the Vormantown integration mod.
//
// `-vtdump:<map dir>` (run with `-mod:<module>`) reads every object of a map
// in editor form (`maps\<dir>\*.mob` and the objects stored in `*.sec`) with
// the engine's own readers and writes `vtdump.tsv` (objects) and
// `vtdump_sectors.tsv` (sector scripts, townmap, sounds) in the game folder.
// It lists every number that may need renumbering when the map is moved into
// another module: descriptions, keys, scripts, written text, generators,
// factions and teleports. A trailing `*` marks a value the object overrides
// (differs from its prototype).

#include "game/remaster_vtdump.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_filesystem.h>
#include <tig/tig.h>

#include "game/location.h"
#include "game/magictech.h"
#include "game/obj.h"
#include "game/obj_file.h"
#include "game/ai.h"
#include "game/combat.h"
#include "game/critter.h"
#include "game/item.h"
#include "game/map.h"
#include "game/obj_id.h"
#include "game/object.h"
#include "game/proto.h"
#include "game/remaster_vormantown.h"
#include "game/script.h"
#include "game/player.h"
#include "game/sector.h"
#include "game/skill.h"
#include "game/stat.h"
#include "game/teleport.h"
#include "ui/inven_ui.h"
#include "ui/town_route.h"

typedef struct VtDumpObject {
    int64_t obj;
    char src[32];
} VtDumpObject;

static VtDumpObject* vtdump_objects;
static int vtdump_objects_count;
static int vtdump_objects_capacity;

static void vtdump_add(int64_t obj, const char* src)
{
    if (vtdump_objects_count == vtdump_objects_capacity) {
        vtdump_objects_capacity = vtdump_objects_capacity != 0 ? vtdump_objects_capacity * 2 : 1024;
        vtdump_objects = (VtDumpObject*)realloc(vtdump_objects, sizeof(*vtdump_objects) * vtdump_objects_capacity);
    }

    vtdump_objects[vtdump_objects_count].obj = obj;
    snprintf(vtdump_objects[vtdump_objects_count].src, sizeof(vtdump_objects[0].src), "%s", src);
    vtdump_objects_count++;
}

static void vtdump_int(FILE* out, int64_t obj, int64_t proto, const char* name, int fld)
{
    int value = obj_field_int32_get(obj, fld);
    bool overridden = proto != OBJ_HANDLE_NULL && obj_field_int32_get(proto, fld) != value;

    if (value != 0 || overridden) {
        fprintf(out, "\t%s=%d%s", name, value, overridden ? "*" : "");
    }
}

static void vtdump_object(FILE* out, VtDumpObject* entry)
{
    int64_t obj = entry->obj;
    int64_t proto;
    int type;
    int64_t loc;
    char oid_str[OID_STR_LEN];
    int cnt;
    int idx;

    type = obj_field_int32_get(obj, OBJ_F_TYPE);
    proto = obj_field_handle_get(obj, OBJ_F_PROTOTYPE_HANDLE);
    loc = obj_field_int64_get(obj, OBJ_F_LOCATION);
    objid_id_to_str(oid_str, obj_get_id(obj));

    fprintf(out, "%s\t%s\t%d\t%d\t%d\t%d",
        entry->src,
        oid_str,
        proto != OBJ_HANDLE_NULL ? sub_49B290(obj) : -1,
        type,
        (int)LOCATION_GET_X(loc),
        (int)LOCATION_GET_Y(loc));

    vtdump_int(out, obj, proto, "name", OBJ_F_NAME);
    vtdump_int(out, obj, proto, "desc", OBJ_F_DESCRIPTION);

    // The script array is sparse (indexed by attachment point), so its
    // length is the number of stored entries, not the highest index.
    cnt = obj_arrayfield_length_get(obj, OBJ_F_SCRIPTS_IDX);
    for (idx = 0; cnt > 0 && idx <= SAP_CRITICAL_MISS; idx++) {
        Script scr;

        obj_arrayfield_script_get(obj, OBJ_F_SCRIPTS_IDX, idx, &scr);
        if (scr.num != 0) {
            fprintf(out, "\tscr%d=%d", idx, scr.num);
        }
    }

    switch (type) {
    case OBJ_TYPE_PORTAL:
        vtdump_int(out, obj, proto, "portal_key", OBJ_F_PORTAL_KEY_ID);
        break;
    case OBJ_TYPE_CONTAINER:
        vtdump_int(out, obj, proto, "container_key", OBJ_F_CONTAINER_KEY_ID);
        break;
    case OBJ_TYPE_KEY:
        vtdump_int(out, obj, proto, "key", OBJ_F_KEY_KEY_ID);
        break;
    case OBJ_TYPE_WRITTEN:
        vtdump_int(out, obj, proto, "written_subtype", OBJ_F_WRITTEN_SUBTYPE);
        vtdump_int(out, obj, proto, "written_start", OBJ_F_WRITTEN_TEXT_START_LINE);
        vtdump_int(out, obj, proto, "written_end", OBJ_F_WRITTEN_TEXT_END_LINE);
        break;
    }

    if (obj_type_is_item(type)) {
        int64_t parent = obj_field_handle_get(obj, OBJ_F_ITEM_PARENT);

        vtdump_int(out, obj, proto, "desc_unknown", OBJ_F_ITEM_DESCRIPTION_UNKNOWN);
        vtdump_int(out, obj, proto, "desc_effects", OBJ_F_ITEM_DESCRIPTION_EFFECTS);
        if (parent != OBJ_HANDLE_NULL) {
            objid_id_to_str(oid_str, obj_get_id(parent));
            fprintf(out, "\tparent=%s", oid_str);
        }
    }

    if (obj_type_is_critter(type)) {
        int64_t dest = obj_field_int64_get(obj, OBJ_F_CRITTER_TELEPORT_DEST);

        vtdump_int(out, obj, proto, "desc_unknown", OBJ_F_CRITTER_DESCRIPTION_UNKNOWN);
        vtdump_int(out, obj, proto, "teleport_map", OBJ_F_CRITTER_TELEPORT_MAP);
        if (dest != 0) {
            fprintf(out, "\tteleport_dest=%d,%d", (int)LOCATION_GET_X(dest), (int)LOCATION_GET_Y(dest));
        }
    }

    if (type == OBJ_TYPE_NPC) {
        unsigned int gen = (unsigned int)obj_field_int32_get(obj, OBJ_F_NPC_GENERATOR_DATA);

        vtdump_int(out, obj, proto, "faction", OBJ_F_NPC_FACTION);
        vtdump_int(out, obj, proto, "origin", OBJ_F_NPC_ORIGIN);
        vtdump_int(out, obj, proto, "ai", OBJ_F_NPC_AI_DATA);
        fprintf(out, "\tlevel=%d\tkos=%d\tstr=%d\twp=%d",
            stat_base_get(obj, STAT_LEVEL),
            (obj_field_int32_get(obj, OBJ_F_NPC_FLAGS) & ONF_KOS) != 0,
            stat_base_get(obj, STAT_STRENGTH),
            stat_base_get(obj, STAT_WILLPOWER));
        if (gen != 0) {
            fprintf(out, "\tgen_id=%u\tgen_flags=%u\tgen_max_conc=%u\tgen_max_total=%u",
                (gen >> 19) & 0xFF,
                (gen >> 27) & 0x1F,
                (gen >> 14) & 0x1F,
                (gen >> 7) & 0x7F);
        }
    }

    fputc('\n', out);
}

// Where the parts of a sector file that the converter rewrites are.
typedef struct VtSectorInfo {
    int townmap_pos; // -1 if the file has no townmap field
    int tile_scripts_pos; // -1 if the file has no tile scripts
    int sector_script_pos; // -1 if the file has no sector script
    int townmap;
    int objects_pos;
    int objects_first; // index into vtdump_objects
    int objects_count;
} VtSectorInfo;

static bool vtdump_sector(FILE* out, const char* path, int64_t sector_id, VtSectorInfo* info)
{
    Sector* sector;
    TigFile* stream;
    int placeholder;
    int cnt;
    int idx;
    int64_t obj;
    char src[32];
    bool ok = false;

    sector = (Sector*)calloc(1, sizeof(*sector));
    sector_light_list_init(&(sector->lights));
    {
        tig_art_id_t blank_tile = TIG_ART_ID_INVALID;
        sector_tile_list_init(&(sector->tiles), &blank_tile);
    }
    sector_roof_list_init(&(sector->roofs));
    tile_script_list_init(&(sector->tile_scripts));
    sector_script_list_init(&(sector->sector_scripts));
    sector_sound_list_init(&(sector->sounds));
    sector_block_list_init(&(sector->blocks));

    info->townmap_pos = -1;
    info->tile_scripts_pos = -1;
    info->sector_script_pos = -1;
    info->townmap = 0;
    info->objects_pos = 0;
    info->objects_first = vtdump_objects_count;
    info->objects_count = 0;

    stream = tig_file_fopen(path, "rb");
    if (stream == NULL) {
        tig_debug_printf("vtdump: cannot open %s\n", path);
        free(sector);
        return false;
    }

    do {
        if (!sector_light_list_load(&(sector->lights), stream, -1)
            || !sector_tile_list_load(&(sector->tiles), stream)
            || !sector_roof_list_load(&(sector->roofs), stream)) {
            break;
        }

        if (tig_file_fread(&placeholder, sizeof(placeholder), 1, stream) != 1
            || placeholder < 0xAA0000 || placeholder > 0xAA0004) {
            break;
        }

        if (placeholder != 0xAA0000) {
            info->tile_scripts_pos = tig_file_ftell(stream);
            if (!tile_script_list_load(&(sector->tile_scripts), stream)) {
                break;
            }

            if (placeholder >= 0xAA0002) {
                info->sector_script_pos = tig_file_ftell(stream);
            }
            if (placeholder >= 0xAA0002
                && !sector_script_list_load(&(sector->sector_scripts), stream)) {
                break;
            }

            if (placeholder >= 0xAA0003) {
                info->townmap_pos = tig_file_ftell(stream);
                if (tig_file_fread(&(sector->townmap_info), sizeof(sector->townmap_info), 1, stream) != 1
                    || tig_file_fread(&(sector->aptitude_adj), sizeof(sector->aptitude_adj), 1, stream) != 1
                    || tig_file_fread(&(sector->light_scheme), sizeof(sector->light_scheme), 1, stream) != 1
                    || !sector_sound_list_load(&(sector->sounds), stream)) {
                    break;
                }
            }

            if (placeholder >= 0xAA0004
                && !sector_block_list_load(&(sector->blocks), stream)) {
                break;
            }
        }

        info->townmap = sector->townmap_info;

        if (out != NULL) fprintf(out, "%lld\t%d\t%d\tplaceholder=%X\ttownmap=%d\taptitude=%d\tlight_scheme=%d\tmusic=%d\tambient=%d\tsector_script=%d",
            (long long)sector_id,
            (int)SECTOR_X(sector_id),
            (int)SECTOR_Y(sector_id),
            placeholder,
            sector->townmap_info,
            sector->aptitude_adj,
            sector->light_scheme,
            sector->sounds.music_scheme_idx,
            sector->sounds.ambient_scheme_idx,
            sector->sector_scripts.scr.num);

        if (out != NULL) {
            TileScriptListNode* node = sector->tile_scripts.head;
            while (node != NULL) {
                if (node->scr.num != 0) {
                    fprintf(out, "\ttile%u=%d", node->id, node->scr.num);
                }
                node = node->next;
            }
        }

        // Object block: objects, then the count (also stored at the end).
        {
            int pos = tig_file_ftell(stream);
            info->objects_pos = pos;
            if (tig_file_fseek(stream, -(int)sizeof(int), SEEK_END) != 0
                || tig_file_fread(&cnt, sizeof(cnt), 1, stream) != 1
                || tig_file_fseek(stream, pos, SEEK_SET) != 0) {
                break;
            }
        }

        if (out != NULL) fprintf(out, "\tobjects=%d\n", cnt);
        info->objects_count = cnt;

        snprintf(src, sizeof(src), "sec:%lld", (long long)sector_id);
        for (idx = 0; idx < cnt; idx++) {
            if (!obj_read(stream, &obj)) {
                break;
            }
            vtdump_add(obj, src);
        }

        ok = idx == cnt;
    } while (0);

    if (!ok) {
        tig_debug_printf("vtdump: error reading sector %s\n", path);
    }

    tig_file_fclose(stream);

    sector_light_list_exit(&(sector->lights));
    sector_tile_list_exit(&(sector->tiles));
    sector_roof_list_exit(&(sector->roofs));
    tile_script_list_exit(&(sector->tile_scripts));
    sector_script_list_exit(&(sector->sector_scripts));
    sector_sound_list_exit(&(sector->sounds));
    sector_block_list_exit(&(sector->blocks));
    free(sector);

    return ok;
}

bool remaster_vtdump(const char* map_dir)
{
    char pattern[TIG_MAX_PATH];
    char path[TIG_MAX_PATH];
    TigFileList file_list;
    unsigned int idx;
    int64_t obj;
    FILE* out;
    FILE* sec_out;
    bool ok = true;
    int i;

    out = fopen("vtdump.tsv", "w");
    sec_out = fopen("vtdump_sectors.tsv", "w");
    if (out == NULL || sec_out == NULL) {
        if (out != NULL) fclose(out);
        if (sec_out != NULL) fclose(sec_out);
        return false;
    }

    vtdump_objects_count = 0;

    snprintf(pattern, sizeof(pattern), "maps\\%s\\*.mob", map_dir);
    tig_file_list_create(&file_list, pattern);
    for (idx = 0; idx < file_list.count; idx++) {
        snprintf(path, sizeof(path), "maps\\%s\\%s", map_dir, file_list.entries[idx].path);
        if (objf_solitary_read(&obj, path)) {
            vtdump_add(obj, "mob");
        } else {
            tig_debug_printf("vtdump: cannot read %s\n", path);
            ok = false;
        }
    }
    tig_file_list_destroy(&file_list);
    tig_debug_printf("vtdump: %d mobile objects\n", vtdump_objects_count);

    snprintf(pattern, sizeof(pattern), "maps\\%s\\*.sec", map_dir);
    tig_file_list_create(&file_list, pattern);
    for (idx = 0; idx < file_list.count; idx++) {
        snprintf(path, sizeof(path), "maps\\%s\\%s", map_dir, file_list.entries[idx].path);
        VtSectorInfo info;

        if (!vtdump_sector(sec_out, path, SDL_strtoll(file_list.entries[idx].path, NULL, 10), &info)) {
            ok = false;
        }
    }
    tig_file_list_destroy(&file_list);
    tig_debug_printf("vtdump: %d objects in total\n", vtdump_objects_count);

    // Same order as a map load: read everything, then turn ids into handles.
    for (i = 0; i < vtdump_objects_count; i++) {
        obj_load_postprocess(vtdump_objects[i].obj);
    }

    fprintf(out, "src\toid\tproto\ttype\tx\ty\tfields\n");
    for (i = 0; i < vtdump_objects_count; i++) {
        vtdump_object(out, &(vtdump_objects[i]));
    }

    for (i = 0; i < vtdump_objects_count; i++) {
        obj_deallocate(vtdump_objects[i].obj);
    }

    free(vtdump_objects);
    vtdump_objects = NULL;
    vtdump_objects_count = 0;
    vtdump_objects_capacity = 0;

    fclose(out);
    fclose(sec_out);

    tig_debug_printf("vtdump: done (%s)\n", ok ? "ok" : "with errors");
    return ok;
}

// -----------------------------------------------------------------------------
// REMASTER: `-vtconvert:<src map dir>:<dst map dir>[:<remap file>]` rewrites a
// module map for use inside the Arcanum campaign. Objects and sectors are read
// exactly as `-vtdump` does, the numbers that would collide with Arcanum's are
// moved to free ranges, and the result is written to
// `.\vtconvert\maps\<dst map dir>` (game folder). Everything else in the files
// is copied unchanged: objects go back through `obj_write` in the id form they
// were read in, and the parts of a sector file before its objects are copied
// byte for byte, except for the numbers moved.
//
// The remap file (a plain file in the game folder) has one rule per line:
//   <kind> <first> <last> <delta> [<written subtype>]
// with `#` starting a comment. Kinds:
//   desc     descriptions (gamedesc.mes): OBJ_F_DESCRIPTION and the item and
//            critter "unknown" descriptions
//   key      key ids (gamekey.mes): portals, containers, keys
//   written  written text start/end lines (gamebook.mes, gamenote.mes, ...);
//            with a subtype (0 book, 1 note, 2 newspaper, ...) only that kind
//   townmap  sector town maps (townmap.mes)
//   script   script numbers: object scripts, tile scripts, sector scripts
//   ai       NPC AI packets (gameai.mes)
//   map      critter teleport maps (maplist.mes)
//   name     object names (OBJ_F_NAME), which scripts and dialogs test
//   gen      monster generator ids (OBJ_F_NPC_GENERATOR_DATA bits 19-26)
//   light    sector light schemes (Lighting Schemes.mes)
//   effect   item effect descriptions (OBJ_F_ITEM_DESCRIPTION_EFFECTS,
//            gameitemeffect.mes)
// and one fix that is not a renumbering:
//   off <x> <y> <proto>  turns off (OF_OFF: not drawn, does not block) the
//            sector object of that prototype at that tile. The object stays
//            in the sector: a saved game's sector difs refer to objects by
//            their place in the sector's list, so removing one would shift
//            them.
// Without a remap file the Vormantown rules apply (see REMASTER.md):
//   descriptions 30000-30039 -> 31800-31839, keys 2-3 -> 69-70,
//   book text 1000-1021 -> 1700-1721, townmaps 1-11 -> 145-155.
// Scripts, dialogs and message files are converted by remaster/tools/modules
// (they are plain data files).
// -----------------------------------------------------------------------------

typedef enum VtRemapKind {
    VT_REMAP_DESC,
    VT_REMAP_KEY,
    VT_REMAP_WRITTEN,
    VT_REMAP_TOWNMAP,
    VT_REMAP_SCRIPT,
    VT_REMAP_AI,
    VT_REMAP_MAP,
    VT_REMAP_NAME,
    VT_REMAP_GEN,
    VT_REMAP_LIGHT,
    VT_REMAP_EFFECT,
    VT_REMAP_OFF,
    VT_REMAP_KIND_COUNT,
} VtRemapKind;

static const char* vtconvert_kind_names[VT_REMAP_KIND_COUNT] = {
    "desc",
    "key",
    "written",
    "townmap",
    "script",
    "ai",
    "map",
    "name",
    "gen",
    "light",
    "effect",
    "off",
};

typedef struct VtRemap {
    VtRemapKind kind;
    int first;
    int last;
    int delta;
    int subtype; // written subtype, -1 for any
} VtRemap;

#define VT_REMAP_MAX 64

static const VtRemap vtconvert_vormantown[] = {
    { VT_REMAP_DESC, 30000, 30039, 1800, -1 },
    { VT_REMAP_KEY, 2, 3, 67, -1 },
    { VT_REMAP_WRITTEN, 1000, 1021, 700, -1 },
    { VT_REMAP_TOWNMAP, 1, 11, 144, -1 },
};

static VtRemap vtconvert_rules[VT_REMAP_MAX];
static int vtconvert_rules_count;
static int vtconvert_changes;

// The NPCs' own level, strength, dexterity and melee, dodge, bow and throwing
// points, one line per NPC (`remaster_enemies.txt` in the converted map
// folder): what the module scaling lowers a raised enemy back to (see
// remaster_vormantown.c).
static FILE* vtconvert_enemies;
static int vtconvert_kind_changes[VT_REMAP_KIND_COUNT];

static bool vtconvert_load_rules(const char* path)
{
    FILE* stream;
    char line[256];
    int line_num = 0;

    vtconvert_rules_count = 0;

    if (path == NULL) {
        memcpy(vtconvert_rules, vtconvert_vormantown, sizeof(vtconvert_vormantown));
        vtconvert_rules_count = (int)(sizeof(vtconvert_vormantown) / sizeof(vtconvert_vormantown[0]));
        return true;
    }

    stream = fopen(path, "r");
    if (stream == NULL) {
        tig_debug_printf("vtconvert: cannot open remap file %s\n", path);
        return false;
    }

    while (fgets(line, sizeof(line), stream) != NULL) {
        char kind_name[32];
        VtRemap rule;
        char* hash;
        int fields;
        int kind;

        line_num++;
        hash = strchr(line, '#');
        if (hash != NULL) {
            *hash = '\0';
        }

        rule.subtype = -1;
        fields = sscanf(line, "%31s %d %d %d %d", kind_name, &(rule.first), &(rule.last), &(rule.delta), &(rule.subtype));
        if (fields <= 0) {
            continue;
        }

        for (kind = 0; kind < VT_REMAP_KIND_COUNT; kind++) {
            if (strcmp(kind_name, vtconvert_kind_names[kind]) == 0) {
                break;
            }
        }

        // An `off` rule keeps the tile in first/last and the prototype in
        // delta, so first may be above last.
        if (fields < 4
            || kind == VT_REMAP_KIND_COUNT
            || (kind != VT_REMAP_OFF && rule.first > rule.last)
            || vtconvert_rules_count == VT_REMAP_MAX) {
            tig_debug_printf("vtconvert: %s line %d is not a rule\n", path, line_num);
            fclose(stream);
            return false;
        }

        rule.kind = (VtRemapKind)kind;
        vtconvert_rules[vtconvert_rules_count++] = rule;
        if (kind == VT_REMAP_OFF) {
            tig_debug_printf("vtconvert: off: prototype %d at %d,%d\n", rule.delta, rule.first, rule.last);
            continue;
        }
        tig_debug_printf("vtconvert: %s %d-%d -> %d-%d%s\n",
            kind_name,
            rule.first,
            rule.last,
            rule.first + rule.delta,
            rule.last + rule.delta,
            rule.subtype >= 0 ? " (one written subtype)" : "");
    }

    fclose(stream);
    return true;
}

static int vtconvert_remap(VtRemapKind kind, int value, int subtype)
{
    int idx;

    for (idx = 0; idx < vtconvert_rules_count; idx++) {
        const VtRemap* rule = &(vtconvert_rules[idx]);
        if (rule->kind == kind
            && value >= rule->first
            && value <= rule->last
            && (rule->subtype < 0 || rule->subtype == subtype)) {
            return value + rule->delta;
        }
    }

    return value;
}

// Only values the object sets itself are moved: a value inherited from an
// Arcanum prototype already means the same thing in Arcanum.
static void vtconvert_field(int64_t obj, int64_t proto, int fld, VtRemapKind kind, int subtype)
{
    int value = obj_field_int32_get(obj, fld);
    int new_value;

    if (proto != OBJ_HANDLE_NULL && obj_field_int32_get(proto, fld) == value) {
        return;
    }

    new_value = vtconvert_remap(kind, value, subtype);
    if (new_value != value) {
        obj_field_int32_set(obj, fld, new_value);
        vtconvert_changes++;
        vtconvert_kind_changes[kind]++;
    }
}

// Object scripts are moved whether or not the prototype has the same one:
// the module's script numbers mean nothing in Arcanum.
static void vtconvert_scripts(int64_t obj)
{
    int cnt;
    int idx;

    cnt = obj_arrayfield_length_get(obj, OBJ_F_SCRIPTS_IDX);
    for (idx = 0; cnt > 0 && idx <= SAP_CRITICAL_MISS; idx++) {
        Script scr;
        int num;

        obj_arrayfield_script_get(obj, OBJ_F_SCRIPTS_IDX, idx, &scr);
        num = vtconvert_remap(VT_REMAP_SCRIPT, scr.num, -1);
        if (scr.num != 0 && num != scr.num) {
            scr.num = num;
            obj_arrayfield_script_set(obj, OBJ_F_SCRIPTS_IDX, idx, &scr);
            vtconvert_changes++;
            vtconvert_kind_changes[VT_REMAP_SCRIPT]++;
        }
    }
}

// A monster generator's id (bits 19-26 of its generator data) indexes the
// generator state every save keeps for all maps: a module's ids must not be
// the ones Arcanum's generators use.
static void vtconvert_generator(int64_t obj)
{
    unsigned int data = (unsigned int)obj_field_int32_get(obj, OBJ_F_NPC_GENERATOR_DATA);
    int id = (data >> 19) & 0xFF;
    int new_id;

    if (data == 0) {
        return;
    }

    new_id = vtconvert_remap(VT_REMAP_GEN, id, -1);
    if (new_id != id && new_id >= 0 && new_id <= 0xFF) {
        data = (data & ~(0xFFu << 19)) | ((unsigned int)new_id << 19);
        obj_field_int32_set(obj, OBJ_F_NPC_GENERATOR_DATA, (int)data);
        vtconvert_changes++;
        vtconvert_kind_changes[VT_REMAP_GEN]++;
    }
}

static void vtconvert_object(int64_t obj)
{
    int64_t proto = obj_field_handle_get(obj, OBJ_F_PROTOTYPE_HANDLE);
    int type = obj_field_int32_get(obj, OBJ_F_TYPE);

    vtconvert_field(obj, proto, OBJ_F_DESCRIPTION, VT_REMAP_DESC, -1);
    vtconvert_field(obj, proto, OBJ_F_NAME, VT_REMAP_NAME, -1);
    vtconvert_scripts(obj);

    if (obj_type_is_item(type)) {
        vtconvert_field(obj, proto, OBJ_F_ITEM_DESCRIPTION_UNKNOWN, VT_REMAP_DESC, -1);
        vtconvert_field(obj, proto, OBJ_F_ITEM_DESCRIPTION_EFFECTS, VT_REMAP_EFFECT, -1);
    }

    if (obj_type_is_critter(type)) {
        vtconvert_field(obj, proto, OBJ_F_CRITTER_DESCRIPTION_UNKNOWN, VT_REMAP_DESC, -1);
        vtconvert_field(obj, proto, OBJ_F_CRITTER_TELEPORT_MAP, VT_REMAP_MAP, -1);
    }

    if (type == OBJ_TYPE_NPC) {
        vtconvert_field(obj, proto, OBJ_F_NPC_AI_DATA, VT_REMAP_AI, -1);
        vtconvert_generator(obj);
        if (vtconvert_enemies != NULL) {
            char oid_str[OID_STR_LEN];

            objid_id_to_str(oid_str, obj_get_id(obj));
            fprintf(vtconvert_enemies, "%s %d %d %d %d %d %d %d\n",
                oid_str,
                stat_base_get(obj, STAT_LEVEL),
                stat_base_get(obj, STAT_STRENGTH),
                stat_base_get(obj, STAT_DEXTERITY),
                basic_skill_points_get(obj, BASIC_SKILL_MELEE),
                basic_skill_points_get(obj, BASIC_SKILL_DODGE),
                basic_skill_points_get(obj, BASIC_SKILL_BOW),
                basic_skill_points_get(obj, BASIC_SKILL_THROWING));
        }
    }

    switch (type) {
    case OBJ_TYPE_PORTAL:
        vtconvert_field(obj, proto, OBJ_F_PORTAL_KEY_ID, VT_REMAP_KEY, -1);
        break;
    case OBJ_TYPE_CONTAINER:
        vtconvert_field(obj, proto, OBJ_F_CONTAINER_KEY_ID, VT_REMAP_KEY, -1);
        break;
    case OBJ_TYPE_KEY:
        vtconvert_field(obj, proto, OBJ_F_KEY_KEY_ID, VT_REMAP_KEY, -1);
        break;
    case OBJ_TYPE_WRITTEN: {
        int subtype = obj_field_int32_get(obj, OBJ_F_WRITTEN_SUBTYPE);
        vtconvert_field(obj, proto, OBJ_F_WRITTEN_TEXT_START_LINE, VT_REMAP_WRITTEN, subtype);
        vtconvert_field(obj, proto, OBJ_F_WRITTEN_TEXT_END_LINE, VT_REMAP_WRITTEN, subtype);
        break;
    }
    }
}


static bool vtconvert_copy_file(const char* src, const char* dst)
{
    TigFile* in;
    FILE* out;
    char buffer[4096];
    size_t n;

    in = tig_file_fopen(src, "rb");
    if (in == NULL) {
        return false;
    }

    out = fopen(dst, "wb");
    if (out == NULL) {
        tig_file_fclose(in);
        return false;
    }

    while ((n = tig_file_fread(buffer, 1, sizeof(buffer), in)) > 0) {
        fwrite(buffer, 1, n, out);
    }

    fclose(out);
    tig_file_fclose(in);
    return true;
}

// The `off` rules (see above).
static void vtconvert_off(int64_t obj)
{
    int64_t loc;
    int idx;

    if (obj_field_handle_get(obj, OBJ_F_PROTOTYPE_HANDLE) == OBJ_HANDLE_NULL) {
        return;
    }

    loc = obj_field_int64_get(obj, OBJ_F_LOCATION);
    for (idx = 0; idx < vtconvert_rules_count; idx++) {
        const VtRemap* rule = &(vtconvert_rules[idx]);
        if (rule->kind == VT_REMAP_OFF
            && (int)LOCATION_GET_X(loc) == rule->first
            && (int)LOCATION_GET_Y(loc) == rule->last
            && sub_49B290(obj) == rule->delta
            && (obj_field_int32_get(obj, OBJ_F_FLAGS) & OF_OFF) == 0) {
            obj_field_int32_set(obj, OBJ_F_FLAGS, obj_field_int32_get(obj, OBJ_F_FLAGS) | OF_OFF);
            tig_debug_printf("vtconvert: off: prototype %d at %d,%d turned off\n", rule->delta, rule->first, rule->last);
            vtconvert_changes++;
            vtconvert_kind_changes[VT_REMAP_OFF]++;
        }
    }
}

static bool vtconvert_sector(const char* src_path, const char* dst_path, VtSectorInfo* info)
{
    TigFile* in;
    TigFile* out;
    unsigned char* prefix;
    int idx;
    bool ok;

    prefix = (unsigned char*)malloc(info->objects_pos);
    in = tig_file_fopen(src_path, "rb");
    if (in == NULL) {
        free(prefix);
        return false;
    }
    ok = tig_file_fread(prefix, 1, info->objects_pos, in) == (size_t)info->objects_pos;
    tig_file_fclose(in);
    if (!ok) {
        free(prefix);
        return false;
    }

    if (info->townmap_pos >= 0) {
        int townmap;
        int new_townmap;

        memcpy(&townmap, prefix + info->townmap_pos, sizeof(townmap));
        new_townmap = vtconvert_remap(VT_REMAP_TOWNMAP, townmap, -1);
        if (new_townmap != townmap) {
            memcpy(prefix + info->townmap_pos, &new_townmap, sizeof(new_townmap));
            vtconvert_changes++;
            vtconvert_kind_changes[VT_REMAP_TOWNMAP]++;
        }
    }

    // The light scheme follows the townmap and the aptitude adjustment.
    if (info->townmap_pos >= 0) {
        int light_pos = info->townmap_pos + 2 * (int)sizeof(int);
        int light;
        int new_light;

        memcpy(&light, prefix + light_pos, sizeof(light));
        new_light = vtconvert_remap(VT_REMAP_LIGHT, light, -1);
        if (new_light != light) {
            memcpy(prefix + light_pos, &new_light, sizeof(new_light));
            vtconvert_changes++;
            vtconvert_kind_changes[VT_REMAP_LIGHT]++;
        }
    }

    // Tile scripts: a count, then 0x18-byte nodes (flags, id, Script, next);
    // the script number is the last int of the Script (after its header).
    if (info->tile_scripts_pos >= 0) {
        int cnt;
        int i;

        memcpy(&cnt, prefix + info->tile_scripts_pos, sizeof(cnt));
        for (i = 0; i < cnt; i++) {
            unsigned char* at = prefix + info->tile_scripts_pos + 4 + i * 0x18 + 8 + sizeof(ScriptHeader);
            int num;
            int new_num;

            memcpy(&num, at, sizeof(num));
            new_num = vtconvert_remap(VT_REMAP_SCRIPT, num, -1);
            if (num != 0 && new_num != num) {
                memcpy(at, &new_num, sizeof(new_num));
                vtconvert_changes++;
                vtconvert_kind_changes[VT_REMAP_SCRIPT]++;
            }
        }
    }

    // The sector script: one Script.
    if (info->sector_script_pos >= 0) {
        unsigned char* at = prefix + info->sector_script_pos + sizeof(ScriptHeader);
        int num;
        int new_num;

        memcpy(&num, at, sizeof(num));
        new_num = vtconvert_remap(VT_REMAP_SCRIPT, num, -1);
        if (num != 0 && new_num != num) {
            memcpy(at, &new_num, sizeof(new_num));
            vtconvert_changes++;
            vtconvert_kind_changes[VT_REMAP_SCRIPT]++;
        }
    }

    // A leading "." makes tig open a plain file in the game folder.
    out = tig_file_fopen(dst_path, "wb");
    if (out == NULL) {
        free(prefix);
        return false;
    }

    ok = tig_file_fwrite(prefix, 1, info->objects_pos, out) == (size_t)info->objects_pos;
    free(prefix);

    for (idx = 0; ok && idx < info->objects_count; idx++) {
        int64_t obj = vtdump_objects[info->objects_first + idx].obj;

        vtconvert_object(obj);
        vtconvert_off(obj);
        ok = obj_write(out, obj);
    }

    if (ok) {
        ok = tig_file_fwrite(&(info->objects_count), sizeof(info->objects_count), 1, out) == 1;
    }

    tig_file_fclose(out);
    return ok;
}

bool remaster_vtconvert(const char* src_dir, const char* dst_dir, const char* remap_path)
{
    static const char* map_files[] = { "map.prp", "map.jmp", "terrain.tdf", "startloc.txt", "mapinfo.txt" };
    char pattern[TIG_MAX_PATH];
    char path[TIG_MAX_PATH];
    char dst_path[TIG_MAX_PATH];
    char out_dir[TIG_MAX_PATH];
    TigFileList file_list;
    unsigned int idx;
    int64_t obj;
    bool ok = true;
    int mobs = 0;
    int sectors = 0;
    int i;

    if (!vtconvert_load_rules(remap_path)) {
        return false;
    }

    snprintf(out_dir, sizeof(out_dir), ".\\vtconvert\\maps\\%s", dst_dir);
    if (!SDL_CreateDirectory(out_dir)) {
        tig_debug_printf("vtconvert: cannot create %s\n", out_dir);
        return false;
    }

    snprintf(path, sizeof(path), "%s\\remaster_enemies.txt", out_dir);
    vtconvert_enemies = fopen(path, "w");
    if (vtconvert_enemies == NULL) {
        tig_debug_printf("vtconvert: cannot write %s\n", path);
        return false;
    }

    vtdump_objects_count = 0;
    vtconvert_changes = 0;
    memset(vtconvert_kind_changes, 0, sizeof(vtconvert_kind_changes));

    // Mobile objects: one solitary file per object.
    snprintf(pattern, sizeof(pattern), "maps\\%s\\*.mob", src_dir);
    tig_file_list_create(&file_list, pattern);
    for (idx = 0; idx < file_list.count; idx++) {
        snprintf(path, sizeof(path), "maps\\%s\\%s", src_dir, file_list.entries[idx].path);
        if (!objf_solitary_read(&obj, path)) {
            tig_debug_printf("vtconvert: cannot read %s\n", path);
            ok = false;
            continue;
        }

        vtconvert_object(obj);
        if (!objf_solitary_write(obj, out_dir, ".mob")) {
            tig_debug_printf("vtconvert: cannot write object from %s\n", path);
            ok = false;
        }
        obj_deallocate(obj);
        mobs++;
    }
    tig_file_list_destroy(&file_list);

    // Sectors: copy up to the objects, then rewrite the objects.
    snprintf(pattern, sizeof(pattern), "maps\\%s\\*.sec", src_dir);
    tig_file_list_create(&file_list, pattern);
    for (idx = 0; idx < file_list.count; idx++) {
        VtSectorInfo info;

        snprintf(path, sizeof(path), "maps\\%s\\%s", src_dir, file_list.entries[idx].path);
        snprintf(dst_path, sizeof(dst_path), "%s\\%s", out_dir, file_list.entries[idx].path);

        if (!vtdump_sector(NULL, path, SDL_strtoll(file_list.entries[idx].path, NULL, 10), &info)
            || !vtconvert_sector(path, dst_path, &info)) {
            tig_debug_printf("vtconvert: sector %s failed\n", path);
            ok = false;
        }

        for (i = 0; i < info.objects_count; i++) {
            obj_deallocate(vtdump_objects[info.objects_first + i].obj);
        }
        vtdump_objects_count = 0;
        sectors++;
    }
    tig_file_list_destroy(&file_list);

    free(vtdump_objects);
    vtdump_objects = NULL;
    vtdump_objects_capacity = 0;

    fclose(vtconvert_enemies);
    vtconvert_enemies = NULL;

    // The rest of the map folder is copied as is.
    for (i = 0; i < (int)(sizeof(map_files) / sizeof(map_files[0])); i++) {
        snprintf(path, sizeof(path), "maps\\%s\\%s", src_dir, map_files[i]);
        snprintf(dst_path, sizeof(dst_path), "%s\\%s", out_dir, map_files[i]);
        if (tig_file_exists(path, NULL) && !vtconvert_copy_file(path, dst_path)) {
            tig_debug_printf("vtconvert: cannot copy %s\n", path);
            ok = false;
        }
    }

    for (i = 0; i < VT_REMAP_KIND_COUNT; i++) {
        if (vtconvert_kind_changes[i] != 0) {
            tig_debug_printf("vtconvert: %s: %d values changed\n", vtconvert_kind_names[i], vtconvert_kind_changes[i]);
        }
    }

    tig_debug_printf("vtconvert: %d objects, %d sectors, %d values changed (%s)\n",
        mobs,
        sectors,
        vtconvert_changes,
        ok ? "ok" : "with errors");
    return ok;
}

// -----------------------------------------------------------------------------
// REMASTER: Developer test hook. With the environment variable
// `ARCANUM_DEV_TELEPORT=<map>,<x>,<y>` set (map as in maplist.mes, e.g. 5081),
// a save loaded with `-autoload:` puts the player there right away. Used to
// test the Vormantown map and the ship captains without walking there.
// `ARCANUM_DEV_SCRIPT=<script>` then runs that script from its first line with
// the player as triggerer and attachee, as a timed call would (`SAT_CALL_SCRIPT_IN`),
// e.g. 46 for Vormantown's ending without fighting Oren Vorman;
// `<script>:<line>` starts at that line.
// `ARCANUM_DEV_USE=<x>,<y>` has the player use the objects on that tile of the
// current map that have a use script (`object_script_execute`, `SAP_USE`), as a
// click on them would: e.g. Vormantown's zone exits, from a save made there.
// `ARCANUM_DEV_CLEAR=list` logs every NPC in memory on the current map;
// `ARCANUM_DEV_CLEAR=kill` kills those that would attack the player on sight
// (`ai_check_kos`), with the player as the killer: death scripts, experience,
// alignment and the logbook as after a fight. Followers are never touched.
// `ARCANUM_DEV_CAST=<spell>` casts that spell (spell.mes number, e.g. 8 for
// Sense Hidden) on the player, free and as a scroll would (see
// remaster_dev_before_main_loop).
// `ARCANUM_DEV_TALK=<x>,<y>` has the player talk to the NPC with a dialog
// script nearest to that tile (within 5 tiles), as a click on them would;
// `ARCANUM_DEV_TALK=<x>,<y>@<x2>,<y2>` first moves that NPC to x2,y2.
// `ARCANUM_DEV_MODULE_LEVEL=<module>,<level>` sets the level an integrated
// module's enemies are kept at (module 0 Vormantown, 1 Dusty Dunes, 2 Time,
// 3 Hellgate, 4 Buried Secrets, 5 Lost Dungeon of Souls; level 0: the level
// of the next arrival), e.g. to set it in a save made before the rule.
// `ARCANUM_DEV_TAKE=<description>` moves every item with that description
// number on the save's map into the player's inventory (before
// ARCANUM_DEV_TELEPORT, so the same run can go back to where the player was).
// `ARCANUM_DEV_PUT=<description>,<x>,<y>` moves the player's item with that
// description into the container or NPC at x,y (also before the teleport).
// `ARCANUM_DEV_WALK=<x>,<y>[;<x>,<y>...]` walks the player there, as a town map
// route through those places would (town_route.c).
// `ARCANUM_DEV_TRADE=<n>` opens the exchange with the player's n-th follower.
// -----------------------------------------------------------------------------

static void remaster_dev_clear(bool kill)
{
    int64_t pc_obj = player_get_local_pc_obj();
    int64_t obj;
    int64_t loc;
    int iter;
    int npcs = 0;
    int hostile = 0;
    int killed = 0;
    int xp_before;
    char name[2000];

    if (pc_obj == OBJ_HANDLE_NULL) {
        return;
    }

    xp_before = stat_base_get(pc_obj, STAT_EXPERIENCE_POINTS);

    if (obj_inst_first(&obj, &iter)) {
        do {
            bool dead;
            bool follower;
            int kos;

            if (obj_field_int32_get(obj, OBJ_F_TYPE) != OBJ_TYPE_NPC
                || (obj_field_int32_get(obj, OBJ_F_FLAGS) & (OF_DESTROYED | OF_OFF)) != 0) {
                continue;
            }

            npcs++;
            dead = critter_is_dead(obj);
            follower = critter_pc_leader_get(obj) != OBJ_HANDLE_NULL;
            // The faction part of `ai_check_kos`, without its "can see the
            // player" test, so enemies anywhere on the map count.
            kos = !dead
                && !follower
                && (((obj_field_int32_get(obj, OBJ_F_NPC_FLAGS) & ONF_KOS) != 0
                        && (obj_field_int32_get(obj, OBJ_F_NPC_FLAGS) & ONF_KOS_OVERRIDE) == 0
                        && !critter_faction_same(obj, pc_obj))
                    || ai_shitlist_has(obj, pc_obj));
            loc = obj_field_int64_get(obj, OBJ_F_LOCATION);
            object_examine(obj, pc_obj, name);

            tig_debug_printf("dev clear: %-30s at %d,%d level %d faction %d npcflags %08x%s%s%s\n",
                name,
                (int)location_get_x(loc),
                (int)location_get_y(loc),
                stat_level_get(obj, STAT_LEVEL),
                critter_faction_get(obj),
                obj_field_int32_get(obj, OBJ_F_NPC_FLAGS),
                dead ? " dead" : "",
                follower ? " follower" : "",
                kos != 0 ? " HOSTILE" : "");

            if (kos != 0) {
                hostile++;
                if (kill) {
                    CombatContext combat;

                    sub_4B2210(pc_obj, obj, &combat);
                    combat.dam_flags |= CDF_DEATH;
                    combat_dmg(&combat);
                    if (critter_is_dead(obj)) {
                        killed++;
                    }
                }
            }
        } while (obj_inst_next(&obj, &iter));
    }

    tig_debug_printf("dev clear: %d NPCs, %d hostile, %d killed, experience %d -> %d\n",
        npcs,
        hostile,
        killed,
        xp_before,
        stat_base_get(pc_obj, STAT_EXPERIENCE_POINTS));
}

// Moves every item with description `description` on the current map (lying
// on the ground, in a container or carried by an NPC) into the player's
// inventory, as picking it up would. The item leaves the world for good: the
// save keeps it as the player's. Also logs where the player is, to teleport
// back afterwards.
static void remaster_dev_take(int description)
{
    int64_t pc_obj = player_get_local_pc_obj();
    int64_t pc_loc;
    int64_t obj;
    int64_t parent_obj;
    int64_t loc;
    int iter;
    int found = 0;

    if (pc_obj == OBJ_HANDLE_NULL) {
        return;
    }

    pc_loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    tig_debug_printf("dev take: player on map %d at %d,%d\n",
        map_current_map() + 4999,
        (int)location_get_x(pc_loc),
        (int)location_get_y(pc_loc));

    if (obj_inst_first(&obj, &iter)) {
        do {
            if (!item_is_item(obj)
                || (obj_field_int32_get(obj, OBJ_F_FLAGS) & OF_DESTROYED) != 0
                || obj_field_int32_get(obj, OBJ_F_DESCRIPTION) != description) {
                continue;
            }

            if (item_parent(obj, &parent_obj) && parent_obj == pc_obj) {
                tig_debug_printf("dev take: %d is already the player's\n", description);
                found++;
                continue;
            }

            loc = item_parent(obj, &parent_obj)
                ? obj_field_int64_get(parent_obj, OBJ_F_LOCATION)
                : obj_field_int64_get(obj, OBJ_F_LOCATION);
            tig_debug_printf("dev take: %d at %d,%d (%s): %s\n",
                description,
                (int)location_get_x(loc),
                (int)location_get_y(loc),
                item_parent(obj, NULL) ? "carried or in a container" : "on the ground",
                item_transfer(obj, pc_obj) ? "taken" : "failed");
            found++;
        } while (obj_inst_next(&obj, &iter));
    }

    if (found == 0) {
        tig_debug_printf("dev take: no item %d on this map\n", description);
    }
}

// Moves the player's item with description `description` into the container
// (or NPC) at x,y on the current map: the reverse of `remaster_dev_take`.
static void remaster_dev_put(int description, int x, int y)
{
    int64_t pc_obj = player_get_local_pc_obj();
    int64_t item_obj = OBJ_HANDLE_NULL;
    int64_t target_obj = OBJ_HANDLE_NULL;
    int64_t parent_obj;
    int64_t obj;
    int iter;
    ObjectList objects;

    if (pc_obj == OBJ_HANDLE_NULL) {
        return;
    }

    if (obj_inst_first(&obj, &iter)) {
        do {
            if (item_is_item(obj)
                && (obj_field_int32_get(obj, OBJ_F_FLAGS) & OF_DESTROYED) == 0
                && obj_field_int32_get(obj, OBJ_F_DESCRIPTION) == description
                && item_parent(obj, &parent_obj)
                && parent_obj == pc_obj) {
                item_obj = obj;
                break;
            }
        } while (obj_inst_next(&obj, &iter));
    }

    if (item_obj == OBJ_HANDLE_NULL) {
        tig_debug_printf("dev put: the player has no item %d\n", description);
        return;
    }

    object_list_location(location_make(x, y), OBJ_TM_CONTAINER | OBJ_TM_NPC, &objects);
    if (objects.head != NULL) {
        target_obj = objects.head->obj;
    }
    object_list_destroy(&objects);

    if (target_obj == OBJ_HANDLE_NULL) {
        tig_debug_printf("dev put: no container or NPC at %d,%d\n", x, y);
        return;
    }

    tig_debug_printf("dev put: %d into type %d at %d,%d: %s\n",
        description,
        obj_field_int32_get(target_obj, OBJ_F_TYPE),
        x,
        y,
        item_transfer(item_obj, target_obj) ? "done" : "failed");
}

void remaster_dev_after_autoload(void)
{
    const char* value;
    int map;
    int x;
    int y;
    int num;

    // Runs before ARCANUM_DEV_TELEPORT, so one run can take an item from the
    // map the save is on and then go back to where the player was.
    value = SDL_getenv("ARCANUM_DEV_TAKE");
    if (value != NULL && sscanf(value, "%d", &num) == 1) {
        remaster_dev_take(num);
    }

    value = SDL_getenv("ARCANUM_DEV_PUT");
    if (value != NULL && sscanf(value, "%d,%d,%d", &num, &x, &y) == 3) {
        remaster_dev_put(num, x, y);
    }

    value = SDL_getenv("ARCANUM_DEV_TELEPORT");
    if (value != NULL && sscanf(value, "%d,%d,%d", &map, &x, &y) == 3) {
        TeleportData teleport_data;

        memset(&teleport_data, 0, sizeof(teleport_data));
        teleport_data.flags = 0;
        teleport_data.obj = player_get_local_pc_obj();
        teleport_data.map = map - 4999;
        teleport_data.loc = location_make(x, y);
        tig_debug_printf("dev teleport: map %d at %d,%d: %s\n", map, x, y, teleport_do(&teleport_data) ? "ok" : "failed");
    }

    value = SDL_getenv("ARCANUM_DEV_SCRIPT");
    if (value != NULL && sscanf(value, "%d", &num) == 1) {
        Script scr;
        ScriptInvocation invocation;

        memset(&scr, 0, sizeof(scr));
        scr.num = num;
        script_load_hdr(&scr);

        invocation.script = &scr;
        invocation.triggerer_obj = player_get_local_pc_obj();
        invocation.attachee_obj = invocation.triggerer_obj;
        invocation.attachment_point = SAP_USE;
        invocation.extra_obj = OBJ_HANDLE_NULL;
        // `<script>:<line>` starts at that line instead of line 0.
        invocation.line = strchr(value, ':') != NULL ? atoi(strchr(value, ':') + 1) : 0;
        tig_debug_printf("dev script %d line %d: %s\n",
            num,
            invocation.line,
            script_execute(&invocation) ? "ran" : "failed");
    }

    value = SDL_getenv("ARCANUM_DEV_USE");
    if (value != NULL && sscanf(value, "%d,%d", &x, &y) == 2) {
        int64_t pc_obj = player_get_local_pc_obj();
        int64_t loc = location_make(x, y);
        ObjectList objects;
        ObjectNode* node;
        Script scr;
        int used = 0;

        tig_debug_printf("dev use: player at %d,%d\n",
            (int)location_get_x(obj_field_int64_get(pc_obj, OBJ_F_LOCATION)),
            (int)location_get_y(obj_field_int64_get(pc_obj, OBJ_F_LOCATION)));

        object_list_location(loc, OBJ_TM_ALL, &objects);
        for (node = objects.head; node != NULL; node = node->next) {
            obj_arrayfield_script_get(node->obj, OBJ_F_SCRIPTS_IDX, SAP_USE, &scr);
            if (scr.num == 0) {
                continue;
            }
            tig_debug_printf("dev use: %d,%d type %d script %d: %s\n",
                x,
                y,
                obj_field_int32_get(node->obj, OBJ_F_TYPE),
                scr.num,
                object_script_execute(pc_obj, node->obj, OBJ_HANDLE_NULL, SAP_USE, 0) ? "default" : "handled");
            used++;
        }
        object_list_destroy(&objects);

        if (used == 0) {
            tig_debug_printf("dev use: nothing with a use script at %d,%d\n", x, y);
        }
    }

    value = SDL_getenv("ARCANUM_DEV_CLEAR");
    if (value != NULL) {
        remaster_dev_clear(SDL_strcasecmp(value, "kill") == 0);
    }
}

// The NPC with a dialog script nearest to x,y (within adius tiles: NPCs
// wander), or null. With script_num, only an NPC with that dialog script.
static int64_t remaster_dev_find_talker(int x, int y, int radius, int script_num)
{
    int64_t best = OBJ_HANDLE_NULL;
    int best_dist = radius + 1;
    int dx;
    int dy;
    ObjectList objects;
    ObjectNode* node;
    Script scr;

    for (dy = -radius; dy <= radius; dy++) {
        for (dx = -radius; dx <= radius; dx++) {
            int dist = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
            if (dist >= best_dist) {
                continue;
            }
            object_list_location(location_make(x + dx, y + dy), OBJ_TM_NPC, &objects);
            for (node = objects.head; node != NULL; node = node->next) {
                obj_arrayfield_script_get(node->obj, OBJ_F_SCRIPTS_IDX, SAP_DIALOG, &scr);
                if (scr.num != 0
                    && (script_num == 0 || scr.num == script_num)
                    && !critter_is_dead(node->obj)) {
                    best = node->obj;
                    best_dist = dist;
                    break;
                }
            }
            object_list_destroy(&objects);
        }
    }

    return best;
}

// REMASTER: `ARCANUM_DEV_CAST` and `ARCANUM_DEV_TALK` run here, once the
// main menu has closed and the game has started, so the casting animation
// and the dialog window open in the running game.
void remaster_dev_before_main_loop(void)
{
    const char* value;
    int64_t pc_obj;
    int64_t npc_by_script = OBJ_HANDLE_NULL;
    int x;
    int y;
    int num;

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL) {
        return;
    }

    value = SDL_getenv("ARCANUM_DEV_MODULE_LEVEL");
    if (value != NULL) {
        int module;
        int level;

        if (sscanf(value, "%d,%d", &module, &level) == 2 && module >= 0 && module <= 9 && level >= 0) {
            remaster_vormantown_set_module_level(module, level);
        }
    }

    value = SDL_getenv("ARCANUM_DEV_CAST");
    if (value != NULL) {
        int spell = atoi(value);
        MagicTechInvocation mt_invocation;

        // As a scroll would: the player is the parent, but not the source, so
        // the spell's minimum Intelligence and Willpower do not apply.
        magictech_invocation_init(&mt_invocation, pc_obj, spell);
        sub_4440E0(OBJ_HANDLE_NULL, &(mt_invocation.source_obj));
        sub_4440E0(pc_obj, &(mt_invocation.target_obj));
        mt_invocation.flags |= MAGICTECH_INVOCATION_FREE;
        magictech_invocation_run(&mt_invocation);
        tig_debug_printf("dev cast: spell %d on the player\n", spell);
    }

    value = SDL_getenv("ARCANUM_DEV_WALK");
    if (value != NULL) {
        static int64_t locs[TOWN_ROUTE_MAX_STEPS];
        int64_t from = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);

        town_route_reset_map();
        town_route_begin(from);
        while (value != NULL && sscanf(value, "%d,%d", &x, &y) == 2) {
            int count = town_route_find(from, location_make(x, y), locs, TOWN_ROUTE_MAX_STEPS);
            if (count > 0) {
                town_route_add(locs, count);
                from = locs[count - 1];
            }
            value = strchr(value, ';');
            if (value != NULL) {
                value++;
            }
        }
        town_route_go();
    }

    value = SDL_getenv("ARCANUM_DEV_TRADE");
    if (value != NULL) {
        ObjectList followers;
        ObjectNode* node;

        num = atoi(value);
        object_list_all_followers(pc_obj, &followers);
        for (node = followers.head; node != NULL && num > 1; node = node->next) {
            num--;
        }
        if (node != NULL) {
            inven_ui_open(pc_obj, node->obj, INVEN_UI_MODE_BARTER);
        }
        object_list_destroy(&followers);
    }

    // #<script>: the NPC with that dialog script nearest to the player
    // (within 60 tiles) instead of the one nearest to a tile.
    value = SDL_getenv("ARCANUM_DEV_TALK");
    if (value != NULL && value[0] == '#' && sscanf(value + 1, "%d", &num) == 1) {
        int64_t pc_loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
        npc_by_script = remaster_dev_find_talker((int)location_get_x(pc_loc), (int)location_get_y(pc_loc), 60, num);
        if (npc_by_script == OBJ_HANDLE_NULL) {
            tig_debug_printf("dev talk: nobody with dialog script %d near the player\n", num);
            return;
        }
        x = (int)location_get_x(obj_field_int64_get(npc_by_script, OBJ_F_LOCATION));
        y = (int)location_get_y(obj_field_int64_get(npc_by_script, OBJ_F_LOCATION));
    }
    if (value != NULL && (npc_by_script != OBJ_HANDLE_NULL || sscanf(value, "%d,%d", &x, &y) == 2)) {
        int64_t npc_obj = npc_by_script != OBJ_HANDLE_NULL ? npc_by_script : remaster_dev_find_talker(x, y, 20, 0);
        char name[2000];
        int64_t loc;
        Script scr;
        const char* at;
        int to_x;
        int to_y;

        if (npc_obj == OBJ_HANDLE_NULL) {
            tig_debug_printf("dev talk: nobody with a dialog script near %d,%d\n", x, y);
            return;
        }

        // `@<x>,<y>`: move the NPC there first (e.g. next to the player after
        // ARCANUM_DEV_TELEPORT), to test dialog that depends on where they are.
        at = strchr(value, '@');
        if (at != NULL && sscanf(at + 1, "%d,%d", &to_x, &to_y) == 2) {
            sub_43E770(npc_obj, location_make(to_x, to_y), 0, 0);
        }

        object_examine(npc_obj, pc_obj, name);
        loc = obj_field_int64_get(npc_obj, OBJ_F_LOCATION);
        obj_arrayfield_script_get(npc_obj, OBJ_F_SCRIPTS_IDX, SAP_DIALOG, &scr);
        tig_debug_printf("dev talk: %s at %d,%d script %d: %s\n",
            name,
            (int)location_get_x(loc),
            (int)location_get_y(loc),
            scr.num,
            // As a click on the NPC does (tb_ui.c): the dialog script from line
            // 0, which opens the dialog window through SAT_DIALOG.
            object_script_execute(pc_obj, npc_obj, OBJ_HANDLE_NULL, SAP_DIALOG, 0) ? "default" : "handled");
    }
}
