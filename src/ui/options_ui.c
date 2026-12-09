#include "ui/options_ui.h"

#include "game/anim.h"
#include "game/combat.h"
#include "game/gamelib.h"
#include "game/location.h"
#include "game/mes.h"
#include "game/obj.h"
#include "game/player.h"
#include "game/remaster_config.h"
#include "game/skill.h"
#include "game/tf.h"
#include "ui/cyclic_ui.h"
#include "ui/gameuilib.h"
#include "ui/town_marks.h"
#include "ui/wasd_move.h"

#define MAX_CONTROLS 8
#define OPTIONS_UI_VIDEO_PAGE_COUNT 4

typedef void (*OptionsUiControlValueGetter)(int* value_ptr, bool* enabled_ptr);
typedef void (*OptionsUiControlValueSetter)(int value);

typedef struct OptionsUiControlInfo {
    /* 0000 */ bool active;
    /* 0004 */ CyclicUiControlType type;
    /* 0008 */ int max_value;
    /* 000C */ const char* debug_name;
    /* 0010 */ const char* mes;
    /* 0014 */ OptionsUiControlValueGetter getter;
    /* 0018 */ OptionsUiControlValueSetter setter;
} OptionsUiControlInfo;

typedef struct OptionsUiControlData {
    /* 0000 */ int id;
    /* 0004 */ bool initialized;
} OptionsUiControlData;

static void options_ui_module_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_difficulty_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_difficutly_set(int value);
static void options_ui_violence_filter_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_violence_filter_set(int value);
static void options_ui_combat_mode_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_combat_mode_set(int value);
static void options_ui_auto_attack_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_auto_attack_set(int value);
static void options_ui_auto_switch_weapons_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_auto_switch_weapons_set(int value);
static void options_ui_awlays_run_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_always_run_set(int value);
static void options_ui_follower_skills_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_follower_skills_set(int value);
static void options_ui_brightness_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_brightness_set(int value);
static void options_ui_text_duration_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_text_duration_set(int value);
static void options_ui_floats_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_floats_set(int value);
static void options_ui_float_speed_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_float_speed_set(int value);
static void options_ui_combat_taunts_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_combat_taunts_set(int value);
static void options_ui_effects_volume_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_effects_volume_set(int value);
static void options_ui_voice_volume_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_voice_volume_set(int value);
static void options_ui_music_volume_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_music_volume_set(int value);
static void options_ui_town_map_labels_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_town_map_labels_set(int value);
static void options_ui_interface_theme_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_interface_theme_set(int value);
static void options_ui_wasd_movement_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_wasd_movement_set(int value);
static void options_ui_video_page_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_video_page_set(int value);
static void options_ui_gfx_preset_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_gfx_preset_set(int value);
static void options_ui_bloom_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_bloom_set(int value);
static void options_ui_atmosphere_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_atmosphere_set(int value);
static void options_ui_relief_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_relief_set(int value);
static void options_ui_vignette_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_vignette_set(int value);
static void options_ui_water_fx_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_water_fx_set(int value);
static void options_ui_fog_fx_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_fog_fx_set(int value);
static void options_ui_world_hd_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_world_hd_set(int value);
static void options_ui_hd_tiles_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_hd_tiles_set(int value);
static void options_ui_hd_walls_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_hd_walls_set(int value);
static void options_ui_hd_scenery_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_hd_scenery_set(int value);
static void options_ui_hd_critters_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_hd_critters_set(int value);
static void options_ui_hd_portraits_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_hd_portraits_set(int value);
static void options_ui_sharpen_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_sharpen_set(int value);
static void options_ui_camera_zoom_get(int* value_ptr, bool* enabled_ptr);
static void options_ui_camera_zoom_set(int value);

// REMASTER: Values of custom cyclic selectors on the Video tab.
static const char* const options_ui_interface_theme_names[] = { "Light", "Dark" };
static const char* const options_ui_video_page_names[] = { "General 1/4", "Effects 2/4", "HD Pack 3/4", "Camera 4/4" };
static const char* const options_ui_gfx_preset_names[] = { "Custom", "Remaster", "Original" };

static int options_ui_video_page;
static OptionsUiTab options_ui_current_tab;
static tig_window_handle_t options_ui_window_handle = TIG_WINDOW_HANDLE_INVALID;
static bool options_ui_pending_refresh;

/**
 * 0x5CCD38
 */
static int options_ui_controls_x[MAX_CONTROLS] = {
    261,
    261,
    261,
    261,
    531,
    531,
    531,
    531,
};

/**
 * 0x5CCD58
 */
static int options_ui_controls_y[MAX_CONTROLS] = {
    122,
    197,
    272,
    347,
    122,
    197,
    272,
    347,
};

/**
 * Defines controls metadata.
 *
 * 0x5CCD78
 */
static OptionsUiControlInfo options_ui_tab_controls_meta[OPTIONS_UI_TAB_COUNT][MAX_CONTROLS] = {
    {
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Module", "", options_ui_module_get, NULL },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Difficulty", "mes\\OptionsDifficulty.mes", options_ui_difficulty_get, options_ui_difficutly_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Violence Filter", "mes\\OptionsOffOn.mes", options_ui_violence_filter_get, options_ui_violence_filter_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Default Combat Mode", "mes\\OptionsCombatMode.mes", options_ui_combat_mode_get, options_ui_combat_mode_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Auto Attack", "mes\\OptionsOffOn.mes", options_ui_auto_attack_get, options_ui_auto_attack_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Auto Switch Weapons", "mes\\OptionsOffOn.mes", options_ui_auto_switch_weapons_get, options_ui_auto_switch_weapons_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Always Run", "mes\\OptionsOffOn.mes", options_ui_awlays_run_get, options_ui_always_run_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Follower Skills", "mes\\OptionsOffOn.mes", options_ui_follower_skills_get, options_ui_follower_skills_set },
    },
    {
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 9, "Brightness", "", options_ui_brightness_get, options_ui_brightness_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Text Duration", "", options_ui_text_duration_get, options_ui_text_duration_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Floats", "mes\\OptionsFloats.mes", options_ui_floats_get, options_ui_floats_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Float Speed", "", options_ui_float_speed_get, options_ui_float_speed_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Combat Taunts", "mes\\OptionsOffOn.mes", options_ui_combat_taunts_get, options_ui_combat_taunts_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Town Map Labels", "mes\\OptionsOffOn.mes", options_ui_town_map_labels_get, options_ui_town_map_labels_set }, // REMASTER
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Interface", "", options_ui_interface_theme_get, options_ui_interface_theme_set }, // REMASTER
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Video Page", "", options_ui_video_page_get, options_ui_video_page_set }, // REMASTER
    },
    {
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Effects", "", options_ui_effects_volume_get, options_ui_effects_volume_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Voice", "", options_ui_voice_volume_get, options_ui_voice_volume_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Music", "", options_ui_music_volume_get, options_ui_music_volume_set },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
    },
};

// REMASTER: Extra pages on the Video tab (pages 1..3; page 0 uses tab_controls_meta[OPTIONS_UI_TAB_VIDEO]).
static OptionsUiControlInfo options_ui_video_extra_pages[OPTIONS_UI_VIDEO_PAGE_COUNT - 1][MAX_CONTROLS] = {
    // Page 2/4: Remaster FX
    {
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Graphics Mode", "", options_ui_gfx_preset_get, options_ui_gfx_preset_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Bloom", "", options_ui_bloom_get, options_ui_bloom_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Atmosphere", "", options_ui_atmosphere_get, options_ui_atmosphere_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "2.5D Relief", "", options_ui_relief_get, options_ui_relief_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Vignette", "", options_ui_vignette_get, options_ui_vignette_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Animated Water", "", options_ui_water_fx_get, options_ui_water_fx_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "Victorian Fog", "", options_ui_fog_fx_get, options_ui_fog_fx_set },
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Video Page", "", options_ui_video_page_get, options_ui_video_page_set },
    },
    // Page 3/4: HD Textures
    {
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "World HD (2x)", "mes\\OptionsOffOn.mes", options_ui_world_hd_get, options_ui_world_hd_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "HD Ground Tiles", "mes\\OptionsOffOn.mes", options_ui_hd_tiles_get, options_ui_hd_tiles_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "HD Walls", "mes\\OptionsOffOn.mes", options_ui_hd_walls_get, options_ui_hd_walls_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "HD Scenery", "mes\\OptionsOffOn.mes", options_ui_hd_scenery_get, options_ui_hd_scenery_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "HD Critters", "mes\\OptionsOffOn.mes", options_ui_hd_critters_get, options_ui_hd_critters_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "HD Portraits", "mes\\OptionsOffOn.mes", options_ui_hd_portraits_get, options_ui_hd_portraits_set },
        { true, CYCLIC_UI_CONTROL_NUMERIC_BAR, 0, "World Sharpen", "", options_ui_sharpen_get, options_ui_sharpen_set },
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Video Page", "", options_ui_video_page_get, options_ui_video_page_set },
    },
    // Page 4/4: Camera & Input
    {
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "WASD Movement", "mes\\OptionsOffOn.mes", options_ui_wasd_movement_get, options_ui_wasd_movement_set },
        { true, CYCLIC_UI_CONTROL_MESSAGE_FILE, 0, "Mouse Zoom", "mes\\OptionsOffOn.mes", options_ui_camera_zoom_get, options_ui_camera_zoom_set },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { false, 0, 0, "", "", NULL, NULL },
        { true, CYCLIC_UI_CONTROL_TEXT_ARRAY, 0, "Video Page", "", options_ui_video_page_get, options_ui_video_page_set },
    },
};

/**
 * Flag indicating if the options UI is displayed in-game.
 *
 * This flag controls availability of the "Module" control.
 *
 * 0x687260
 */
static bool options_ui_in_play;

/**
 * List of available game modules.
 *
 * 0x687268
 */
static GameModuleList options_ui_modlist;

/**
 * "options_ui.mes"
 *
 * 0x687274
 */
static mes_file_handle_t options_ui_mes_file;

/**
 * Runtime data for controls.
 *
 * 0x687278
 */
static OptionsUiControlData options_ui_controls[MAX_CONTROLS];

/**
 * Flag indicating whether the options UI has been started.
 *
 * 0x6872B8
 */
static bool options_ui_started;

/**
 * Flag indicating if the module list is initialized.
 *
 * 0x6872BC
 */
static bool options_ui_modlist_initialized;

/**
 * Opens the options UI at a specified tab.
 *
 * NOTE: This function and entire module is a little bit strange, it's
 * implementation does not match other UI modules. This function does not create
 * its own window to display options, instead the window handle is passed by the
 * caller. The caller is responsible for drawing the background. This function
 * only deals with controls.
 *
 * 0x589280
 */
void options_ui_start(OptionsUiTab tab, tig_window_handle_t window_handle, bool in_play)
{
    int index;
    CyclicUiControlInfo control_info;
    OptionsUiControlInfo* meta;
    MesFileEntry mes_file_entry;
    int value;

    // Close fate UI if it's currently visible.
    if (options_ui_started) {
        options_ui_close();
    }

    options_ui_in_play = in_play;
    options_ui_current_tab = tab;
    options_ui_window_handle = window_handle;
    options_ui_pending_refresh = false;

    // Load control titles.
    mes_load("mes\\options_ui.mes", &options_ui_mes_file);

    for (index = 0; index < MAX_CONTROLS; index++) {
        if (tab == OPTIONS_UI_TAB_VIDEO && options_ui_video_page > 0 && options_ui_video_page < OPTIONS_UI_VIDEO_PAGE_COUNT) {
            meta = &(options_ui_video_extra_pages[options_ui_video_page - 1][index]);
        } else {
            meta = &(options_ui_tab_controls_meta[tab][index]);
        }
        if (!meta->active) {
            continue;
        }

        // Initialize cyclic UI control.
        cyclic_ui_control_init(&control_info);

        // Special case - the "Module" control must be turned off when options
        // are opened in the middle of the game.
        if (tab == OPTIONS_UI_TAB_GAME && index == 0) {
            if (options_ui_in_play) {
                options_ui_modlist_initialized = false;
                continue;
            }

            // Load available modules and configure control appropriately.
            gamelib_modlist_create(&options_ui_modlist, 0);
            control_info.text_array = (const char* const*)options_ui_modlist.paths;
            control_info.text_array_size = options_ui_modlist.count;

            options_ui_modlist_initialized = true;
        }

        // REMASTER: Text array bindings for custom Video controls.
        if (meta->getter == options_ui_interface_theme_get) {
            control_info.text_array = options_ui_interface_theme_names;
            control_info.text_array_size = SDL_arraysize(options_ui_interface_theme_names);
        } else if (meta->getter == options_ui_video_page_get) {
            control_info.text_array = options_ui_video_page_names;
            control_info.text_array_size = SDL_arraysize(options_ui_video_page_names);
        } else if (meta->getter == options_ui_gfx_preset_get) {
            control_info.text_array = options_ui_gfx_preset_names;
            control_info.text_array_size = SDL_arraysize(options_ui_gfx_preset_names);
        }

        // Set up control.
        control_info.type = meta->type;
        control_info.window_handle = window_handle;
        control_info.max_value = meta->max_value;

        // Load control title from the message file.
        mes_file_entry.num = index + 100 * (tab + 1);
        control_info.title = mes_search(options_ui_mes_file, &mes_file_entry)
            ? mes_file_entry.str
            : NULL;

        // REMASTER: Controls added by the remaster are titled here: their
        // slots have no title in options_ui.mes, or an unused one (205 is
        // "Dynamic Shadows"). All extra Video pages use their own English titles.
        if (tab == OPTIONS_UI_TAB_VIDEO && (options_ui_video_page > 0 || index >= 5)) {
            control_info.title = meta->debug_name;
        }

        // Finish control set up.
        control_info.mes_file_path = meta->mes;
        control_info.value_changed_callback = meta->setter;
        control_info.x = options_ui_controls_x[index];
        control_info.y = options_ui_controls_y[index];

        // Query initial value.
        if (meta->getter != NULL) {
            meta->getter(&value, &(control_info.enabled));
        } else {
            value = 0;
            control_info.enabled = false;
        }

        // Create the control and set its initial value.
        if (cyclic_ui_control_create(&control_info, &(options_ui_controls[index].id))) {
            options_ui_controls[index].initialized = true;
            cyclic_ui_control_set(options_ui_controls[index].id, value);
        } else {
            options_ui_controls[index].initialized = false;
        }
    }

    // Special case - when options are opened in the middle of the game, center
    // viewport on the player, so that PC lens displays correct surroundings.
    if (options_ui_in_play) {
        location_origin_set(obj_field_int64_get(player_get_local_pc_obj(), OBJ_F_LOCATION));
    }

    options_ui_started = true;
}

/**
 * Loads the selected game module.
 *
 * 0x589430
 */
bool options_ui_load_module(void)
{
    unsigned int selected;

    if (!options_ui_started
        || !options_ui_modlist_initialized
        || options_ui_in_play) {
        return true;
    }

    selected = cyclic_ui_control_get(options_ui_controls[0].id);
    if (selected == options_ui_modlist.selected) {
        return true;
    }

    if (!gamelib_mod_load(options_ui_modlist.paths[selected])
        || !gameuilib_mod_load()) {
        tig_debug_printf("Can't load module %s\n", options_ui_modlist.paths[selected]);
        return false;
    }

    return true;
}

/**
 * Closes the options UI.
 *
 * 0x5894C0
 */
void options_ui_close(void)
{
    int index;

    if (!options_ui_started) {
        return;
    }

    // Destroy initialized controls.
    for (index = 0; index < MAX_CONTROLS; index++) {
        if (options_ui_controls[index].initialized) {
            cyclic_ui_control_destroy(options_ui_controls[index].id, false);
            options_ui_controls[index].initialized = false;
        }
    }

    // Destroy module list.
    if (options_ui_modlist_initialized) {
        gamelib_modlist_destroy(&options_ui_modlist);
        options_ui_modlist_initialized = false;
    }

    mes_unload(options_ui_mes_file);

    options_ui_started = false;
}

/**
 * Handles button press event for the options UI.
 *
 * This function delegates handling to the cyclic UI system. Returns `true`
 * if the specified button is one of left/right buttons (in this case the
 * event should be considered as processed), `false` otherwise.
 *
 * 0x589530
 */
bool options_ui_handle_button_pressed(tig_button_handle_t button_handle)
{
    bool handled = cyclic_ui_handle_button_pressed(button_handle);

    // REMASTER: Deferred page/preset rebuild so the cyclic control that fired
    // the callback is not destroyed while `cycle_left`/`cycle_right` still uses it.
    if (options_ui_pending_refresh && options_ui_started && options_ui_window_handle != TIG_WINDOW_HANDLE_INVALID) {
        options_ui_pending_refresh = false;
        options_ui_start(options_ui_current_tab, options_ui_window_handle, options_ui_in_play);
    }

    return handled;
}

/**
 * Called to retrieve the initial value and state of "Module".
 *
 * 0x589540
 */
void options_ui_module_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_modlist.selected;
    *enabled_ptr = !options_ui_in_play;
}

/**
 * Called to retrieve the initial value and state of "Difficulty".
 *
 * 0x589560
 */
void options_ui_difficulty_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, DIFFICULTY_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Difficulty" is changed.
 *
 * 0x589580
 */
void options_ui_difficutly_set(int value)
{
    settings_set_value(&settings, DIFFICULTY_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Violence Filter".
 *
 * 0x5895A0
 */
void options_ui_violence_filter_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, VIOLENCE_FILTER_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Violence Filter" is changed.
 *
 * 0x5895D0
 */
void options_ui_violence_filter_set(int value)
{
    settings_set_value(&settings, VIOLENCE_FILTER_KEY, value ? 1 : 0);
}

/**
 * Called to retrieve the initial value and state of "Combat Mode".
 *
 * 0x589610
 */
void options_ui_combat_mode_get(int* value_ptr, bool* enabled_ptr)
{
    if (combat_is_turn_based()) {
        *value_ptr = settings_get_value(&settings, FAST_TURN_BASED_KEY) ? 2 : 1;
    } else {
        *value_ptr = 0;
    }
    *enabled_ptr = true;
}

/**
 * Called when the value of "Combat Mode" is changed.
 *
 * 0x5896A0
 */
void options_ui_combat_mode_set(int value)
{
    switch (value) {
    case 0:
        settings_set_value(&settings, TURN_BASED_KEY, 0);
        settings_set_value(&settings, FAST_TURN_BASED_KEY, 0);
        break;
    case 1:
        settings_set_value(&settings, TURN_BASED_KEY, 1);
        settings_set_value(&settings, FAST_TURN_BASED_KEY, 0);
        break;
    case 2:
        settings_set_value(&settings, TURN_BASED_KEY, 1);
        settings_set_value(&settings, FAST_TURN_BASED_KEY, 1);
        break;
    }
}

/**
 * Called to retrieve the initial value and state of "Auto Attack".
 *
 * 0x589710
 */
void options_ui_auto_attack_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = combat_auto_attack_get(player_get_local_pc_obj());
    *enabled_ptr = true;
}

/**
 * Called when the value of "Auto Attack" is changed.
 *
 * 0x589740
 */
void options_ui_auto_attack_set(int value)
{
    combat_auto_attack_set(value);
}

/**
 * Called to retrieve the initial value and state of "Auto Switch Weapons".
 *
 * 0x589750
 */
void options_ui_auto_switch_weapons_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = combat_auto_switch_weapons_get(player_get_local_pc_obj());
    *enabled_ptr = true;
}

/**
 * Called when the value of "Auto Switch Weapons" is changed.
 *
 * 0x589780
 */
void options_ui_auto_switch_weapons_set(int value)
{
    combat_auto_switch_weapons_set(value);
}

/**
 * Called to retrieve the initial value and state of "Always Run".
 *
 * 0x589790
 */
void options_ui_awlays_run_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = get_always_run(player_get_local_pc_obj());
    *enabled_ptr = true;
}

/**
 * Called when the value of "Always Run" is changed.
 *
 * 0x5897C0
 */
void options_ui_always_run_set(int value)
{
    set_always_run(value);
}

/**
 * Called to retrieve the initial value and state of "Follower Skills".
 *
 * 0x5897D0
 */
void options_ui_follower_skills_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = get_follower_skills(player_get_local_pc_obj());
    *enabled_ptr = true;
}

/**
 * Called when the value of "Follower Skills" is changed.
 *
 * 0x589800
 */
void options_ui_follower_skills_set(int value)
{
    set_follower_skills(value);
}

/**
 * Called to retrieve the initial value and state of "Brightness".
 *
 * 0x589810
 */
void options_ui_brightness_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, BRIGHTNESS_KEY);
    *enabled_ptr = tig_video_check_gamma_control() == TIG_OK;
}

/**
 * Called when the value of "Brightness" is changed.
 *
 * 0x589840
 */
void options_ui_brightness_set(int value)
{
    settings_set_value(&settings, BRIGHTNESS_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Text Duration".
 *
 * 0x589860
 */
void options_ui_text_duration_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, TEXT_DURATION_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Text Duration" is changed.
 *
 * 0x589880
 */
void options_ui_text_duration_set(int value)
{
    settings_set_value(&settings, TEXT_DURATION_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Floats".
 *
 * 0x5898A0
 */
void options_ui_floats_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = tf_level_get();
    *enabled_ptr = true;
}

/**
 * Called when the value of "Floats" is changed.
 *
 * 0x5898C0
 */
void options_ui_floats_set(int value)
{
    if (tf_level_get() != value) {
        tf_level_set(value);
    }
}

/**
 * Called to retrieve the initial value and state of "Float Speed".
 *
 * 0x5898E0
 */
void options_ui_float_speed_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, FLOAT_SPEED_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Float Speed" is changed.
 *
 * 0x589900
 */
void options_ui_float_speed_set(int value)
{
    settings_set_value(&settings, FLOAT_SPEED_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Combat Taunts".
 *
 * 0x589920
 */
void options_ui_combat_taunts_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, COMBAT_TAUNTS_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Combat Taunts" is changed.
 *
 * 0x589940
 */
void options_ui_combat_taunts_set(int value)
{
    settings_set_value(&settings, COMBAT_TAUNTS_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Effects".
 *
 * 0x589960
 */
void options_ui_effects_volume_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, EFFECTS_VOLUME_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Effects" is changed.
 *
 * 0x589980
 */
void options_ui_effects_volume_set(int value)
{
    settings_set_value(&settings, EFFECTS_VOLUME_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Voice".
 *
 * 0x5899A0
 */
void options_ui_voice_volume_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, VOICE_VOLUME_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Voice" is changed.
 *
 * 0x5899C0
 */
void options_ui_voice_volume_set(int value)
{
    settings_set_value(&settings, VOICE_VOLUME_KEY, value);
}

/**
 * Called to retrieve the initial value and state of "Music".
 *
 * 0x5899E0
 */
void options_ui_music_volume_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, MUSIC_VOLUME_KEY);
    *enabled_ptr = true;
}

/**
 * Called when the value of "Music" is changed.
 *
 * 0x589A00
 */
void options_ui_music_volume_set(int value)
{
    settings_set_value(&settings, MUSIC_VOLUME_KEY, value);
}

// REMASTER: "Town Map Labels" (see ui/town_marks.h).
void options_ui_town_map_labels_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, TOWN_MARKS_ENABLED_KEY) ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_town_map_labels_set(int value)
{
    settings_set_value(&settings, TOWN_MARKS_ENABLED_KEY, value ? 1 : 0);
}

// REMASTER: "Interface": Light (the original look) or Dark (see
// `tig_art_interface_dark_set`).
void options_ui_interface_theme_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = settings_get_value(&settings, INTERFACE_THEME_KEY) == 1 ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_interface_theme_set(int value)
{
    settings_set_value(&settings, INTERFACE_THEME_KEY, value ? 1 : 0);
}

// REMASTER: "WASD Movement" (see ui/wasd_move.h).
void options_ui_wasd_movement_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = wasd_move_enabled() ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_wasd_movement_set(int value)
{
    settings_set_value(&settings, WASD_MOVE_ENABLED_KEY, value ? 1 : 0);
}

// REMASTER: Apply live graphics changes, persist `remaster.ini`, and refresh world if in-game.
static void options_ui_remaster_commit(bool redraw_world)
{
    remaster_config_apply_live();
    remaster_config_save();
    if (redraw_world && options_ui_in_play) {
        gamelib_redraw();
    }
}

static int options_ui_float_to_bar(float v)
{
    int b = (int)(v * 10.0f + 0.5f);
    return SDL_clamp(b, 0, 10);
}

static float options_ui_bar_to_float(int v)
{
    return SDL_clamp((float)v * 0.1f, 0.0f, 1.0f);
}

void options_ui_video_page_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_video_page;
    *enabled_ptr = true;
}

void options_ui_video_page_set(int value)
{
    if (value < 0 || value >= OPTIONS_UI_VIDEO_PAGE_COUNT) {
        value = 0;
    }
    options_ui_video_page = value;
    options_ui_pending_refresh = true;
}

void options_ui_gfx_preset_get(int* value_ptr, bool* enabled_ptr)
{
    const RemasterConfig* cfg = remaster_config_get();
    bool all_off = !cfg->world_hd && !cfg->hd_portraits
        && cfg->bloom <= 0.001f && cfg->atmosphere <= 0.001f
        && cfg->relief <= 0.001f && cfg->vignette <= 0.001f
        && cfg->water_fx <= 0.001f && cfg->fog_fx <= 0.001f
        && cfg->sharpen <= 0.001f;
    bool is_remaster = cfg->world_hd && cfg->hd_tiles && cfg->hd_walls && cfg->hd_scenery
        && cfg->bloom >= 0.55f && cfg->atmosphere >= 0.55f && cfg->relief >= 0.65f
        && cfg->water_fx >= 0.55f && cfg->fog_fx >= 0.35f;

    if (all_off) {
        *value_ptr = 2; // Original
    } else if (is_remaster) {
        *value_ptr = 1; // Remaster
    } else {
        *value_ptr = 0; // Custom
    }
    *enabled_ptr = true;
}

void options_ui_gfx_preset_set(int value)
{
    RemasterConfig* cfg = remaster_config_get_mut();
    if (value == 2) {
        // Original 2001 visuals (all graphical enhancements off).
        cfg->world_hd = false;
        cfg->hd_tiles = false;
        cfg->hd_walls = false;
        cfg->hd_scenery = false;
        cfg->hd_critters = false;
        cfg->hd_portraits = false;
        cfg->sharpen = 0.0f;
        cfg->bloom = 0.0f;
        cfg->atmosphere = 0.0f;
        cfg->vignette = 0.0f;
        cfg->relief = 0.0f;
        cfg->water_fx = 0.0f;
        cfg->fog_fx = 0.0f;
        options_ui_remaster_commit(true);
        options_ui_pending_refresh = true;
    } else if (value == 1) {
        // Recommended Remaster visuals (all enhancements enabled).
        cfg->world_hd = true;
        cfg->hd_tiles = true;
        cfg->hd_walls = true;
        cfg->hd_scenery = true;
        cfg->hd_critters = true;
        cfg->hd_portraits = true;
        cfg->sharpen = 0.60f;
        cfg->bloom = 0.65f;
        cfg->atmosphere = 0.65f;
        cfg->vignette = 0.35f;
        cfg->relief = 0.75f;
        cfg->water_fx = 0.65f;
        cfg->fog_fx = 0.45f;
        options_ui_remaster_commit(true);
        options_ui_pending_refresh = true;
    }
}

void options_ui_bloom_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->bloom);
    *enabled_ptr = true;
}

void options_ui_bloom_set(int value)
{
    remaster_config_get_mut()->bloom = options_ui_bar_to_float(value);
    options_ui_remaster_commit(false);
}

void options_ui_atmosphere_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->atmosphere);
    *enabled_ptr = true;
}

void options_ui_atmosphere_set(int value)
{
    remaster_config_get_mut()->atmosphere = options_ui_bar_to_float(value);
    options_ui_remaster_commit(false);
}

void options_ui_relief_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->relief);
    *enabled_ptr = true;
}

void options_ui_relief_set(int value)
{
    remaster_config_get_mut()->relief = options_ui_bar_to_float(value);
    options_ui_remaster_commit(false);
}

void options_ui_vignette_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->vignette);
    *enabled_ptr = true;
}

void options_ui_vignette_set(int value)
{
    remaster_config_get_mut()->vignette = options_ui_bar_to_float(value);
    options_ui_remaster_commit(false);
}

void options_ui_water_fx_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->water_fx);
    *enabled_ptr = true;
}

void options_ui_water_fx_set(int value)
{
    remaster_config_get_mut()->water_fx = options_ui_bar_to_float(value);
    options_ui_remaster_commit(true);
}

void options_ui_fog_fx_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->fog_fx);
    *enabled_ptr = true;
}

void options_ui_fog_fx_set(int value)
{
    remaster_config_get_mut()->fog_fx = options_ui_bar_to_float(value);
    options_ui_remaster_commit(false);
}

void options_ui_world_hd_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->world_hd ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_world_hd_set(int value)
{
    remaster_config_get_mut()->world_hd = (value != 0);
    options_ui_remaster_commit(true);
}

void options_ui_hd_tiles_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->hd_tiles ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_hd_tiles_set(int value)
{
    remaster_config_get_mut()->hd_tiles = (value != 0);
    options_ui_remaster_commit(true);
}

void options_ui_hd_walls_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->hd_walls ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_hd_walls_set(int value)
{
    remaster_config_get_mut()->hd_walls = (value != 0);
    options_ui_remaster_commit(true);
}

void options_ui_hd_scenery_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->hd_scenery ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_hd_scenery_set(int value)
{
    remaster_config_get_mut()->hd_scenery = (value != 0);
    options_ui_remaster_commit(true);
}

void options_ui_hd_critters_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->hd_critters ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_hd_critters_set(int value)
{
    remaster_config_get_mut()->hd_critters = (value != 0);
    options_ui_remaster_commit(true);
}

void options_ui_hd_portraits_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->hd_portraits ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_hd_portraits_set(int value)
{
    remaster_config_get_mut()->hd_portraits = (value != 0);
    options_ui_remaster_commit(false);
}

void options_ui_sharpen_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = options_ui_float_to_bar(remaster_config_get()->sharpen);
    *enabled_ptr = true;
}

void options_ui_sharpen_set(int value)
{
    remaster_config_get_mut()->sharpen = options_ui_bar_to_float(value);
    options_ui_remaster_commit(false);
}

void options_ui_camera_zoom_get(int* value_ptr, bool* enabled_ptr)
{
    *value_ptr = remaster_config_get()->camera_zoom ? 1 : 0;
    *enabled_ptr = true;
}

void options_ui_camera_zoom_set(int value)
{
    remaster_config_get_mut()->camera_zoom = (value != 0);
    options_ui_remaster_commit(false);
}