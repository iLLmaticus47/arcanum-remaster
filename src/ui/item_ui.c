#include "ui/item_ui.h"

#include <stdio.h>
#include <string.h>

#include "game/anim.h"
#include "game/combat.h"
#include "game/critter.h"
#include "game/item.h"
#include "game/magictech.h"
#include "game/location.h"
#include "game/mt_item.h"
#include "game/object.h"
#include "game/obj.h"
#include "game/player.h"
#include "game/skill.h"
#include "game/target.h"
#include "game/trap.h"
#include "ui/dialog_ui.h"
#include "ui/intgame.h"
#include "ui/inven_ui.h"
#include "ui/spell_ui.h"

static void sub_5719F0(int64_t item_obj, uint64_t** tgt_ptr);

// 0x5CAC40
static uint64_t qword_5CAC40 = TGT_OBJECT;

// 0x5CAC48
static uint64_t qword_5CAC48 = TGT_OBJECT | TGT_OBJ_INVEN;

// 0x5CAC50
static uint64_t qword_5CAC50 = TGT_OBJECT | TGT_TILE;

// 0x6810D8
static int64_t qword_6810D8;

// 0x5719D0
bool item_ui_init(GameInitInfo* init_info)
{
    (void)init_info;

    return true;
}

// 0x5719E0
void item_ui_exit(void)
{
}

// 0x5719F0
void sub_5719F0(int64_t item_obj, uint64_t** tgt_ptr)
{
    int mana_store;
    unsigned int flags;
    int spl;

    *tgt_ptr = 0;

    if (item_obj != OBJ_HANDLE_NULL) {
        mana_store = obj_field_int32_get(item_obj, OBJ_F_ITEM_SPELL_MANA_STORE);
        flags = obj_field_int32_get(item_obj, OBJ_F_ITEM_FLAGS);
        spl = mt_item_spell(item_obj, 0);
        if (mana_store != 0 || (flags & OIF_IS_MAGICAL) != 0) {
            sub_459F20(spl, tgt_ptr);
        } else if (trap_is_trap_device(item_obj)) {
            *tgt_ptr = &qword_5CAC50;
        } else if (spl == -1) {
            *tgt_ptr = &qword_5CAC40;
        } else {
            sub_459F20(spl, tgt_ptr);
        }
    }
}

// 0x571AA0
void item_ui_activate(int64_t owner_obj, int64_t item_obj)
{
    uint64_t* tgt_ptr;
    TargetDescriptor td;

    if (item_obj == OBJ_HANDLE_NULL) {
        return;
    }

    if ((obj_field_int32_get(owner_obj, OBJ_F_FLAGS) & OF_OFF) != 0
        && !critter_is_dead(owner_obj)
        && !critter_is_unconscious(owner_obj)) {
        return;
    }

    if (intgame_mode_get() == INTGAME_MODE_ITEM) {
        item_ui_deactivate();
    }

    qword_6810D8 = item_obj;

    sub_5719F0(item_obj, &tgt_ptr);

    if ((*tgt_ptr & TGT_OBJ_INVEN) == 0) {
        inven_ui_destroy();

        if (!intgame_mode_set(INTGAME_MODE_MAIN)) {
            return;
        }
    }

    // TODO: Check, probably wrong.
    if (*tgt_ptr == TGT_NONE
        || ((*tgt_ptr & TGT_SELF) != 0
            && (*tgt_ptr & TGT_TILE) == 0)
        || *tgt_ptr == TGT_OBJ_RADIUS) {
        target_descriptor_set_loc(&td, obj_field_int64_get(owner_obj, OBJ_F_LOCATION));
        // REMASTER: The original (0x571AA0) applies the item here. The
        // decompiled code called `spell_ui_apply`, which casts the spell last
        // picked in the spell book instead, so untargeted scrolls and other
        // magick items did nothing.
        item_ui_apply(&td);
        return;
    }

    if (combat_check_action_points(owner_obj, 4)) {
        target_flags_set(*tgt_ptr);
        if (intgame_mode_set(INTGAME_MODE_ITEM)) {
            target_flags_set(*tgt_ptr);
            if (obj_field_int32_get(qword_6810D8, OBJ_F_ITEM_MAGIC_TECH_COMPLEXITY) < 0) {
                intgame_item_mode_cursor_set(620);
                intgame_refresh_cursor();
            }

            if ((*tgt_ptr & TGT_OBJECT) != 0
                && tig_kb_get_modifier(SDL_KMOD_SHIFT)) {
                target_descriptor_set_obj(&td, player_get_local_pc_obj());
                item_ui_apply(&td);
            }
        }
    }
}

// 0x571C80
void item_ui_deactivate(void)
{
    intgame_mode_set(INTGAME_MODE_MAIN);
    qword_6810D8 = OBJ_HANDLE_NULL;
    intgame_item_mode_cursor_set(21);
}

// 0x571CB0
void item_ui_apply(TargetDescriptor* td)
{
    int64_t pc_obj;
    SkillInvocation skill_invocation;
    int spell_mana_store = 0;
    unsigned int item_flags = 0;
    int range = -1;
    int64_t item_obj;
    char str[1000];

    pc_obj = player_get_local_pc_obj();

    if (critter_is_dead(pc_obj)) {
        return;
    }

    if (critter_is_unconscious(pc_obj)) {
        return;
    }

    if (obj_field_int32_get(qword_6810D8, OBJ_F_TYPE) == OBJ_TYPE_GENERIC
        && !tig_kb_get_modifier(SDL_KMOD_LCTRL)
        && (obj_field_int32_get(qword_6810D8, OBJ_F_GENERIC_FLAGS) & OGF_IS_LOCKPICK) != 0) {
        skill_invocation_init(&skill_invocation);
        sub_4440E0(pc_obj, &(skill_invocation.source));
        if (!td->is_loc) {
            sub_4440E0(td->obj, &(skill_invocation.target));
        }
        skill_invocation.skill = SKILL_PICK_LOCKS;
        skill_invocation.item.obj = item_find_first_generic(skill_invocation.source.obj, OGF_IS_LOCKPICK);
        skill_pick_best_follower(&skill_invocation);

        if (pc_obj == skill_invocation.source.obj) {
            item_obj = qword_6810D8;
        } else {
            item_obj = item_find_first_generic(skill_invocation.source.obj, OGF_IS_LOCKPICK);
            dialog_copy_npc_let_me_handle_msg(skill_invocation.source.obj, pc_obj, str);
            dialog_ui_float_line(skill_invocation.source.obj, pc_obj, str, 0);
            if (item_obj == OBJ_HANDLE_NULL) {
                anim_goal_use_item_on_obj_with_skill(skill_invocation.source.obj,
                    OBJ_HANDLE_NULL,
                    skill_invocation.target.obj,
                    SKILL_PICK_LOCKS,
                    0);
                item_ui_deactivate();
                return;
            }
        }
    } else {
        item_obj = qword_6810D8;
    }

    if (item_obj != OBJ_HANDLE_NULL) {
        spell_mana_store = obj_field_int32_get(item_obj, OBJ_F_ITEM_SPELL_MANA_STORE);
        item_flags = obj_field_int32_get(item_obj, OBJ_F_ITEM_FLAGS);
    }

    if (td->is_loc) {
        if (spell_mana_store != 0 || (item_flags & OIF_IS_MAGICAL) != 0) {
            item_use_on_loc(pc_obj, item_obj, td->loc);
        } else if (trap_is_trap_device(item_obj)) {
            anim_goal_use_item_on_loc(pc_obj, td->loc, item_obj, 0);
        } else {
            anim_goal_throw_item(pc_obj, item_obj, td->loc);
        }
    } else {
        if (spell_mana_store != 0 || (item_flags & OIF_IS_MAGICAL) != 0) {
            range = magictech_get_range(obj_field_int32_get(item_obj, OBJ_F_ITEM_SPELL_1));
            if (range < object_dist(pc_obj, td->obj)) {
                range = -1;
            }
        }

        // TODO: Too many conditions merged with previous block, probably wrong.
        if ((spell_mana_store != 0
                && range != -1
                && (item_flags & OIF_NO_RANGED_USE) == 0)
            || ((item_flags & OIF_IS_MAGICAL) == 0
                && range == -1
                && (item_flags & OIF_NO_RANGED_USE) == 0)
            || ((item_flags & OIF_IS_MAGICAL) != 0
                && range != -1
                && (item_flags & OIF_NO_RANGED_USE) == 0)) {
            item_use_on_obj(pc_obj, item_obj, td->obj);
            item_ui_deactivate();
            return;
        }

        anim_goal_use_item_on_obj(pc_obj, td->obj, item_obj, 0);
        if (tig_kb_get_modifier(SDL_KMOD_LSHIFT)) {
            sub_436C80();
            item_ui_deactivate();
            return;
        }

        if (tig_kb_get_modifier(SDL_KMOD_LCTRL)
            || !tig_kb_get_modifier(SDL_KMOD_NUM)
            || (get_always_run(pc_obj) && !tig_kb_get_modifier(SDL_KMOD_LCTRL))) {
            sub_436C20();
            item_ui_deactivate();
            return;
        }
    }

    item_ui_deactivate();
}

// REMASTER: Developer switch `ARCANUM_DEV_USE_ITEM=<name>[@<x>,<y>]` (see
// main.c): the player uses the first item in their inventory whose name starts
// with <name>, as a right-click on it would (`item_ui_activate`); with
// `@<x>,<y>` the targeting cursor is then applied to the critter (alive or
// dead) nearest to that tile, as a click on it would (`item_ui_apply`).
// A `!` after the tile first moves that critter two tiles from the player, a
// `#` first kills it (to test resurrection), e.g. `Scroll of Resurrect@x,y!#`.
// Without the item, the inventory is logged.
bool item_ui_dev_use(const char* spec)
{
    int64_t pc_obj;
    int64_t item_obj = OBJ_HANDLE_NULL;
    int64_t target_obj = OBJ_HANDLE_NULL;
    const char* at;
    size_t len;
    int cnt;
    int idx;
    char name[2000];

    pc_obj = player_get_local_pc_obj();
    if (pc_obj == OBJ_HANDLE_NULL) {
        return false;
    }

    at = strchr(spec, '@');
    len = at != NULL ? (size_t)(at - spec) : strlen(spec);

    cnt = obj_field_int32_get(pc_obj, OBJ_F_CRITTER_INVENTORY_NUM);
    for (idx = 0; idx < cnt; idx++) {
        int64_t obj = obj_arrayfield_handle_get(pc_obj, OBJ_F_CRITTER_INVENTORY_LIST_IDX, idx);
        object_examine(obj, pc_obj, name);
        if (SDL_strncasecmp(name, spec, len) == 0) {
            item_obj = obj;
            break;
        }
    }

    if (item_obj == OBJ_HANDLE_NULL) {
        tig_debug_printf("dev use item %.*s: not in the inventory, which holds:\n", (int)len, spec);
        for (idx = 0; idx < cnt; idx++) {
            object_examine(obj_arrayfield_handle_get(pc_obj, OBJ_F_CRITTER_INVENTORY_LIST_IDX, idx), pc_obj, name);
            tig_debug_printf("dev use item:   %s\n", name);
        }
        return false;
    }

    if (at != NULL) {
        int x;
        int y;
        int64_t obj;
        int iter;
        int64_t best = -1;

        if (sscanf(at + 1, "%d,%d", &x, &y) == 2 && obj_inst_first(&obj, &iter)) {
            do {
                int64_t loc;
                int64_t d;

                if (!obj_type_is_critter(obj_field_int32_get(obj, OBJ_F_TYPE))
                    || obj == pc_obj
                    || (obj_field_int32_get(obj, OBJ_F_FLAGS) & (OF_DESTROYED | OF_OFF)) != 0) {
                    continue;
                }

                loc = obj_field_int64_get(obj, OBJ_F_LOCATION);
                d = SDL_abs((int)(location_get_x(loc) - x)) + SDL_abs((int)(location_get_y(loc) - y));
                if (d <= 6 && (best < 0 || d < best)) {
                    best = d;
                    target_obj = obj;
                }
            } while (obj_inst_next(&obj, &iter));
        }

        if (target_obj == OBJ_HANDLE_NULL) {
            tig_debug_printf("dev use item %s: no critter near the tile\n", spec);
            return false;
        }

        // `!` at the end: move the target two tiles from the player first.
        if (strchr(at, '!') != NULL) {
            int64_t pc_loc = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
            sub_43E770(target_obj, location_make(location_get_x(pc_loc) + 2, location_get_y(pc_loc)), 0, 0);
        }

        // `#` at the end: kill the target first (to test resurrection).
        if (strchr(at, '#') != NULL && !critter_is_dead(target_obj)) {
            critter_kill(target_obj);
        }
    }

    tig_debug_printf("dev use item: %s (type %d, spell %d, flags 0x%X)\n",
        name,
        obj_field_int32_get(item_obj, OBJ_F_TYPE),
        mt_item_spell(item_obj, 0),
        obj_field_int32_get(item_obj, OBJ_F_ITEM_FLAGS));

    item_ui_activate(pc_obj, item_obj);
    tig_debug_printf("dev use item: activated, mode %d\n", intgame_mode_get());

    if (target_obj != OBJ_HANDLE_NULL) {
        TargetDescriptor td;

        object_examine(target_obj, pc_obj, name);
        tig_debug_printf("dev use item: on %s (dead %d)\n", name, critter_is_dead(target_obj));
        if (intgame_mode_get() != INTGAME_MODE_ITEM) {
            tig_debug_printf("dev use item: no targeting cursor\n");
            return false;
        }
        target_descriptor_set_obj(&td, target_obj);
        item_ui_apply(&td);
        tig_debug_printf("dev use item: applied, mode %d\n", intgame_mode_get());
    }

    return true;
}
