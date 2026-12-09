#include <stdio.h>

#include <SDL3/SDL_main.h>

#ifdef SDL_PLATFORM_WINDOWS
#include <direct.h>
#else
#include <unistd.h>
#endif

#include <tig/tig.h>

#include "game/a_name.h"
#include "game/ai.h"
#include "game/anim.h"
#include "game/combat.h"
#include "game/critter.h"
#include "game/descriptions.h"
#include "game/dialog.h"
#include "game/gamelib.h"
#include "game/gmovie.h"
#include "game/gsound.h"
#include "game/highres_config.h"
#include "game/hrp.h"
#include "game/quest_items.h"
#include "ui/town_marks.h"
#include "ui/wasd_move.h"
#include "game/rarity.h"
#include "game/remaster_config.h"
#include "game/remaster_vtdump.h"
#include "game/item.h"
#include "game/level.h"
#include "game/light_scheme.h"
#include "game/location.h"
#include "game/magictech.h"
#include "game/map.h"
#include "game/name.h"
#include "game/obj.h"
#include "game/object.h"
#include "game/path.h"
#include "game/player.h"
#include "game/proto.h"
#include "game/roof.h"
#include "game/script.h"
#include "game/scroll.h"
#include "game/spell.h"
#include "game/stat.h"
#include "game/tech.h"
#include "game/wallcheck.h"
#include "ui/charedit_ui.h"
#include "ui/dialog_ui.h"
#include "ui/gameuilib.h"
#include "ui/intgame.h"
#include "ui/iso.h"
#include "ui/logbook_ui.h"
#include "ui/mainmenu_ui.h"
#include "ui/textedit_ui.h"
#include "ui/wmap_rnd.h"
#include "ui/wmap_ui.h"

static void main_loop(void);
static void handle_mouse_scroll(void);
static void handle_keyboard_scroll(void);
static void build_cmd_line(char* dst, size_t size, int argc, char** argv);

// REMASTER: Permanent object highlighting, switched with Tab.
static bool highlight_toggled;

// REMASTER: Developer switch `-autoshot:<seconds>`: saves the final rendered
// picture to autoshot.bmp once that many seconds of play have passed.
static int autoshot_seconds;
static int autoshot_count;
static int autoshot_interval = 250;

// REMASTER: Save roundtrip test mode state (see `-roundtrip:` in `main`).
static const char* roundtrip_arg;
static FILE* roundtrip_log;

static void SDLCALL roundtrip_log_output(void* userdata, int category, SDL_LogPriority priority, const char* message)
{
    (void)userdata;
    (void)category;
    (void)priority;

    fputs(message, roundtrip_log);
    fputc('\n', roundtrip_log);
    fflush(roundtrip_log);
}

// 0x59A040
static float gamma = 1.0f;

// 0x5CFF00
static int dword_5CFF00;

// 0x401000
int main(int argc, char** argv)
{
    TigInitInfo init_info;
    TigVideoScreenshotSettings screenshotter;
    GameInitInfo game_init_info;
    const HighResConfig* highres_config;
    const RemasterConfig* remaster_config;
    char* pch;
    int value;
    tig_art_id_t cursor_art_id;
    int64_t pc_starting_location;
    char msg[80];

#if SDL_PLATFORM_MACOS
    chdir(SDL_GetBasePath());
#elif SDL_PLATFORM_IOS
    chdir(SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS));
#elif SDL_PLATFORM_ANDROID
    chdir(SDL_GetPrefPath("com.alexbatalov", "arcanumce"));
#endif

    // Convert args array to WinMain-like lpCmdLine.
    char lpCmdLine[260];
    build_cmd_line(lpCmdLine, sizeof(lpCmdLine), argc, argv);

    highres_config_load();
    highres_config = highres_config_get();

    // REMASTER: Remaster settings (remaster.ini) and item rarity (rarity.ini).
    remaster_config_load();
    remaster_config = remaster_config_get();
    rarity_load();
    quest_items_load(); // REMASTER: questitems.ini

    init_info.texture_width = 1024;
    init_info.texture_height = 1024;
    init_info.flags = 0;

    if (highres_config->show_fps) {
        init_info.flags |= TIG_INITIALIZE_FPS;
    }

    pch = lpCmdLine;
    while (*pch != '\0') {
        *pch = (char)(unsigned char)SDL_tolower(*(unsigned char*)pch);
        pch++;
    }

    // REMASTER: In roundtrip mode, send the engine's debug log to a file so
    // the test script can see what each save module wrote.
    roundtrip_arg = strstr(lpCmdLine, "-roundtrip:");
    if (roundtrip_arg != NULL) {
        roundtrip_arg += 11;
        roundtrip_log = fopen("roundtrip.log", "w");
        if (roundtrip_log != NULL) {
            SDL_SetLogOutputFunction(roundtrip_log_output, NULL);
        }
    } else if (strstr(lpCmdLine, "-debuglog") != NULL) {
        // REMASTER: Developer switch: the engine's debug log to debug.log.
        roundtrip_log = fopen("debug.log", "w");
        if (roundtrip_log != NULL) {
            SDL_SetLogOutputFunction(roundtrip_log_output, NULL);
        }
    }

    pch = strstr(lpCmdLine, "-autoshot:");
    if (pch != NULL) {
        autoshot_seconds = atoi(pch + 10);
    }

    pch = strstr(lpCmdLine, "-autoshotcount:");
    if (pch != NULL) {
        autoshot_count = atoi(pch + 15);
    }

    pch = strstr(lpCmdLine, "-autoshotms:");
    if (pch != NULL) {
        autoshot_interval = atoi(pch + 12);
    }

    if (strstr(lpCmdLine, "-fps") != NULL) {
        init_info.flags |= TIG_INITIALIZE_FPS;
    }

    if (strstr(lpCmdLine, "-nosound") != NULL) {
        init_info.flags |= TIG_INITIALIZE_NO_SOUND;
    }

    pch = strstr(lpCmdLine, "-vidfreed");
    if (pch != NULL) {
        value = atoi(pch + 8);
        if (value > 0) {
            tig_art_cache_set_video_memory_fullness(value);
        }
    }

    if (strstr(lpCmdLine, "-animcatchup") != NULL) {
        anim_catch_up_enable();
    }

    if (strstr(lpCmdLine, "-animdebug") != NULL) {
        anim_debug_enable();
    }

    if (strstr(lpCmdLine, "-norandom") != NULL) {
        wmap_rnd_disable();
    }

    sub_549A70();

    // NOTE: These were original switches to set cheat level. They were removed
    // from Arcanum release version.
    if (strstr(lpCmdLine, "-2680") != NULL) {
        gamelib_cheat_level_set(1);
    }

    if (strstr(lpCmdLine, "-0897") != NULL) {
        gamelib_cheat_level_set(2);
    }

    if (strstr(lpCmdLine, "-4637") != NULL) {
        gamelib_cheat_level_set(3);
    }

    pch = strstr(lpCmdLine, "-pathlimit");
    if (pch != NULL) {
        value = atoi(pch + 10);
        if (value > 0) {
            path_set_limit(value);
        }
    }

    pch = strstr(lpCmdLine, "-pathtimelimit");
    if (pch != NULL) {
        value = atoi(pch + 14); // FIX: Length was wrong (10).
        if (value > 0) {
            path_set_time_limit(value);
        }
    }

    if (strstr(lpCmdLine, "-fullscreen") != NULL) {
        intgame_set_fullscreen();
        intgame_toggle_interface();
    }

    pch = strstr(lpCmdLine, "-patchlvl");
    if (pch != NULL) {
        gamelib_patch_lvl_set(pch + 9);
    }

    init_info.width = highres_config->width;
    init_info.height = highres_config->height;
    init_info.bpp = 32;
    init_info.art_file_path_resolver = name_resolve_path;
    init_info.art_id_reset_func = name_normalize_aid;
    init_info.sound_file_path_resolver = gsound_resolve_path;

    if (highres_config->windowed) {
        init_info.flags |= TIG_INITIALIZE_WINDOWED;
    }

    // NOTE: The `window` switch is borrowed from ToEE.
    if (strstr(lpCmdLine, "-window") != NULL) {
        init_info.flags |= TIG_INITIALIZE_WINDOWED;
    }

    // NOTE: The `geometry` switch is also borrowed from ToEE, but the
    // implementation is different (original implementaion is wrong).
    pch = strstr(lpCmdLine, "-geometry");
    if (pch != NULL) {
        int width;
        int height;

        if (sscanf(pch + 10, "%dx%d", &width, &height) == 2) {
            init_info.width = width;
            init_info.height = height;
        }
    }

    // REMASTER: Interface scaling. The configured resolution is the world
    // view; the interface is drawn on its own layer and magnified on screen
    // by `UiScale` from remaster.ini (tig computes the interface space from
    // the real output size).
    //   -uiscale:<number|auto|off>  overrides remaster.ini
    //   -nouiscale                  same as -uiscale:off
    {
        float ui_scale = remaster_config->ui_scale;

        pch = strstr(lpCmdLine, "-uiscale:");
        if (pch != NULL) {
            if (strncmp(pch + 9, "auto", 4) == 0) {
                ui_scale = REMASTER_UI_SCALE_AUTO;
            } else if (strncmp(pch + 9, "off", 3) == 0) {
                ui_scale = REMASTER_UI_SCALE_OFF;
            } else {
                float number = strtof(pch + 9, NULL);
                if (number >= 0.5f && number <= 4.0f) {
                    ui_scale = number;
                }
            }
        }

        if (strstr(lpCmdLine, "-nouiscale") != NULL) {
            ui_scale = REMASTER_UI_SCALE_OFF;
        }

        init_info.ui_scale = ui_scale;

        // REMASTER: Stretch filter (remaster.ini `Filter`, `-filter:sharp|smooth`).
        init_info.upscale_filter = remaster_config->filter;
        if (strstr(lpCmdLine, "-filter:sharp") != NULL) {
            init_info.upscale_filter = 0;
        } else if (strstr(lpCmdLine, "-filter:smooth") != NULL) {
            init_info.upscale_filter = 1;
        }

        // REMASTER: World sharpening (remaster.ini `Sharpen`, `-sharpen:<0..1>`).
        init_info.sharpen = remaster_config->sharpen;
        {
            const char* sharpen_arg = strstr(lpCmdLine, "-sharpen:");
            if (sharpen_arg != NULL) {
                init_info.sharpen = SDL_clamp((float)atof(sharpen_arg + 9), 0.0f, 1.0f);
            }
        }

        // REMASTER: World post-processing (remaster.ini `Bloom`, `Atmosphere`,
        // `Vignette`, overridden by `-bloom:`, `-atmosphere:`, `-vignette:`).
        init_info.bloom = remaster_config->bloom;
        {
            const char* arg = strstr(lpCmdLine, "-bloom:");
            if (arg != NULL) {
                init_info.bloom = strncmp(arg + 7, "off", 3) == 0 ? 0.0f : SDL_clamp((float)atof(arg + 7), 0.0f, 1.0f);
            }
        }
        init_info.atmosphere = remaster_config->atmosphere;
        {
            const char* arg = strstr(lpCmdLine, "-atmosphere:");
            if (arg != NULL) {
                init_info.atmosphere = strncmp(arg + 12, "off", 3) == 0 ? 0.0f : SDL_clamp((float)atof(arg + 12), 0.0f, 1.0f);
            }
        }
        init_info.vignette = remaster_config->vignette;
        {
            const char* arg = strstr(lpCmdLine, "-vignette:");
            if (arg != NULL) {
                init_info.vignette = strncmp(arg + 10, "off", 3) == 0 ? 0.0f : SDL_clamp((float)atof(arg + 10), 0.0f, 1.0f);
            }
        }
        init_info.relief = remaster_config->relief;
        {
            const char* arg = strstr(lpCmdLine, "-relief:");
            if (arg != NULL) {
                init_info.relief = strncmp(arg + 8, "off", 3) == 0 ? 0.0f : SDL_clamp((float)atof(arg + 8), 0.0f, 1.0f);
            }
        }
        init_info.water_fx = remaster_config->water_fx;
        {
            const char* arg = strstr(lpCmdLine, "-waterfx:");
            if (arg != NULL) {
                init_info.water_fx = strncmp(arg + 9, "off", 3) == 0 ? 0.0f : SDL_clamp((float)atof(arg + 9), 0.0f, 1.0f);
            }
        }
        init_info.fog_fx = remaster_config->fog_fx;
        {
            const char* arg = strstr(lpCmdLine, "-fogfx:");
            if (arg != NULL) {
                init_info.fog_fx = strncmp(arg + 7, "off", 3) == 0 ? 0.0f : SDL_clamp((float)atof(arg + 7), 0.0f, 1.0f);
            }
        }
        {
            RemasterConfig* mcfg = remaster_config_get_mut();
            if (strstr(lpCmdLine, "-camerazoom:on") != NULL) mcfg->camera_zoom = true;
            else if (strstr(lpCmdLine, "-camerazoom:off") != NULL) mcfg->camera_zoom = false;
        }

        // REMASTER: GPU 2x HD world rendering & per-category HD art toggles.
        init_info.world_hd = remaster_config->world_hd;
        if (strstr(lpCmdLine, "-worldhd:on") != NULL) {
            init_info.world_hd = true;
        } else if (strstr(lpCmdLine, "-worldhd:off") != NULL) {
            init_info.world_hd = false;
        }
        {
            unsigned int mask = 0;
            bool tiles = remaster_config->hd_tiles;
            bool walls = remaster_config->hd_walls;
            bool scenery = remaster_config->hd_scenery;
            bool critters = remaster_config->hd_critters;

            if (strstr(lpCmdLine, "-hdtiles:on") != NULL) tiles = true;
            else if (strstr(lpCmdLine, "-hdtiles:off") != NULL) tiles = false;
            if (strstr(lpCmdLine, "-hdwalls:on") != NULL) walls = true;
            else if (strstr(lpCmdLine, "-hdwalls:off") != NULL) walls = false;
            if (strstr(lpCmdLine, "-hdscenery:on") != NULL) scenery = true;
            else if (strstr(lpCmdLine, "-hdscenery:off") != NULL) scenery = false;
            if (strstr(lpCmdLine, "-hdcritters:on") != NULL) critters = true;
            else if (strstr(lpCmdLine, "-hdcritters:off") != NULL) critters = false;

            if (tiles) mask |= TIG_WORLD_HD_TILES;
            if (walls) mask |= TIG_WORLD_HD_WALLS;
            if (scenery) mask |= TIG_WORLD_HD_SCENERY;
            if (critters) mask |= TIG_WORLD_HD_CRITTERS;
            init_info.world_hd_mask = mask;
        }

        // REMASTER: HD interface buffers (remaster.ini `UiHD`, `-uihd:on|off`).
        init_info.ui_hd = remaster_config->ui_hd;
        if (strstr(lpCmdLine, "-uihd:on") != NULL) {
            init_info.ui_hd = true;
        } else if (strstr(lpCmdLine, "-uihd:off") != NULL) {
            init_info.ui_hd = false;
        }
        if (ui_scale != REMASTER_UI_SCALE_OFF) {
            init_info.world_width = init_info.width;
            init_info.world_height = init_info.height;
        } else {
            init_info.world_width = 0;
            init_info.world_height = 0;
        }
    }

    // Specify window name.
    init_info.flags |= TIG_INITIALIZE_SET_WINDOW_NAME;
    init_info.window_name = "Arcanum: Of Steamworks & Magick Obscura - Community Edition";

    if (tig_init(&init_info) != TIG_OK) {
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    // REMASTER: Register water tile checker for animated GPU water mask and optional `-zoom:` CLI test switch.
    tig_video_world_water_checker_set(a_name_tile_is_water);
    {
        const char* zarg = strstr(lpCmdLine, "-zoom:");
        if (zarg != NULL) {
            float z = (float)atof(zarg + 6);
            if (z >= 1.0f && z <= 2.0f) {
                tig_video_world_zoom_set_target(z);
            }
        }
    }

    screenshotter.key = SDL_SCANCODE_F12;
    screenshotter.field_4 = 0;
    tig_video_screenshot_set_settings(&screenshotter);

    // REMASTER: With interface scaling the world window keeps the configured
    // resolution and lives on the world layer.
    if (init_info.world_width > 0) {
        intgame_set_iso_window_width(init_info.world_width);
        intgame_set_iso_window_height(init_info.world_height);
    } else {
        intgame_set_iso_window_width(init_info.width);
        intgame_set_iso_window_height(init_info.height);
    }
    if (!intgame_create_iso_window(&(game_init_info.iso_window_handle))) {
        tig_exit();
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    tig_mouse_hide();

    game_init_info.editor = false;
    game_init_info.invalidate_rect_func = iso_invalidate_rect;
    game_init_info.draw_func = iso_redraw;

    if (!gamelib_init(&game_init_info)) {
        tig_window_destroy(game_init_info.iso_window_handle);
        tig_exit();
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    if (strstr(lpCmdLine, "-dialogcheck") != NULL) {
        dialog_check();
    }

    if (strstr(lpCmdLine, "-dialognumber") != NULL) {
        dialog_enable_numbers();
    }

    if (strstr(lpCmdLine, "-gendercheck") != NULL) {
        map_enable_gender_check();
    }

    pch = strstr(lpCmdLine, "-scrollfps:");
    if (pch != NULL) {
        value = atoi(pch + 11);
        scroll_fps_set(value);
    } else {
        scroll_fps_set(highres_config->scroll_fps);
    }

    pch = strstr(lpCmdLine, "-scrolldist:");
    if (pch != NULL) {
        value = atoi(pch + 12);
        scroll_distance_set(value);
    } else {
        scroll_distance_set(highres_config->scroll_dist);
    }

    pch = strstr(lpCmdLine, "-mod:");
    if (pch != NULL) {
        gamelib_default_module_name_set(pch + 5);
    }

    tig_art_interface_id_create(0, 0, 0, 0, &cursor_art_id);
    tig_mouse_cursor_set_art_id(cursor_art_id);

    if (!gameuilib_init(&game_init_info)) {
        gameuilib_exit();
        tig_window_destroy(game_init_info.iso_window_handle);
        tig_exit();
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    if (!gamelib_mod_load(gamelib_default_module_name_get())) {
        tig_debug_printf("Error loading default module %s\n",
            gamelib_default_module_name_get());
        // FIXME: Missing graceful shutdown sequence.
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    if (!gameuilib_mod_load()) {
        tig_debug_printf("Error loading UI module data\n");
        // FIXME: Missing graceful shutdown sequence.
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    // REMASTER: `-roundtrip:<dst slot>:<gsi name>` loads that save, writes it
    // back as `<dst slot>` (8 characters, e.g. `Slot9999`) and exits (exit
    // code 0 = success). Used by the save compatibility test script. Must be
    // the last switch on the command line because save descriptions may
    // contain spaces.
    if (roundtrip_arg != NULL) {
        char dst_slot[9];
        bool ok = false;

        if (strlen(roundtrip_arg) > 9 && roundtrip_arg[8] == ':') {
            memcpy(dst_slot, roundtrip_arg, 8);
            dst_slot[8] = '\0';
            ok = mainmenu_ui_roundtrip_save(roundtrip_arg + 9, dst_slot);
        } else {
            tig_debug_printf("roundtrip: bad argument, expected -roundtrip:<dst slot>:<gsi name>\n");
        }

        gameuilib_mod_unload();
        gamelib_mod_unload();
        gameuilib_exit();
        gamelib_exit();
        tig_exit();

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    // REMASTER: `-vtdump:<map dir>` (developer switch, use with `-mod:`)
    // dumps the map's objects and sectors to vtdump*.tsv and exits. Used to
    // plan the Vormantown integration mod.
    // `-vtconvert:<src map dir>:<dst map dir>` writes the renumbered map to
    // .\vtconvert\maps\<dst map dir> (see remaster_vtdump.c).
    pch = strstr(lpCmdLine, "-vtdump:");
    if (pch == NULL) {
        pch = strstr(lpCmdLine, "-vtconvert:");
    }
    if (pch != NULL) {
        char map_dir[TIG_MAX_PATH];
        char dst_dir[TIG_MAX_PATH];
        bool ok;

        if (pch[3] == 'd') {
            sscanf(pch + 8, "%259s", map_dir);
            ok = remaster_vtdump(map_dir);
        } else if (sscanf(pch + 11, "%259[^:]:%259s", map_dir, dst_dir) == 2) {
            ok = remaster_vtconvert(map_dir, dst_dir);
        } else {
            tig_debug_printf("vtconvert: expected -vtconvert:<src map dir>:<dst map dir>\n");
            ok = false;
        }

        gameuilib_mod_unload();
        gamelib_mod_unload();
        gameuilib_exit();
        gamelib_exit();
        tig_exit();

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    // REMASTER: `-autoload:<gsi name>` (developer switch, must be last) skips
    // the intro and loads that save straight from the main menu.
    pch = strstr(lpCmdLine, "-autoload:");
    if (pch != NULL) {
        mainmenu_ui_set_autoload(pch + 10);
    } else if (highres_config->intro) {
        gmovie_play(8, GAME_MOVIE_NO_FINAL_FLIP, 0);
    }

    if (!mainmenu_ui_handle()) {
        gameuilib_exit();
        gamelib_exit();
        tig_exit();
        tig_memory_print_stats(TIG_MEMORY_STATS_PRINT_ALL_BLOCKS);
        return EXIT_SUCCESS; // FIXME: Should be `EXIT_FAILURE`.
    }

    if (strstr(lpCmdLine, "-logcheck") != NULL) {
        logbook_ui_check();
    }

    tig_debug_printf("[Beginning Game]\n");

    pc_starting_location = obj_field_int64_get(player_get_local_pc_obj(), OBJ_F_LOCATION);
    snprintf(msg, sizeof(msg),
        "Player Start Position: x: %d, y: %d",
        (int)LOCATION_GET_X(pc_starting_location),
        (int)LOCATION_GET_Y(pc_starting_location));
    tig_debug_printf("%s\n", msg);

    // REMASTER: Developer spell cast and talk after autoload (`ARCANUM_DEV_CAST`,
    // `ARCANUM_DEV_TALK`), then `ARCANUM_DEV_TALK_PICK=<pick>[;<pick>...]` picks
    // those dialog options one after the other: each is the option's number
    // (1-based) or the start of its text.
    remaster_dev_before_main_loop();
    {
        const char* picks = SDL_getenv("ARCANUM_DEV_TALK_PICK");
        while (picks != NULL && *picks != '\0') {
            const char* end = strchr(picks, ';');
            size_t len = end != NULL ? (size_t)(end - picks) : strlen(picks);
            if (!dialog_ui_dev_pick(picks, len)) {
                break;
            }
            picks = end != NULL ? end + 1 : NULL;
        }
    }

    main_loop();

    gameuilib_mod_unload();
    gamelib_mod_unload();
    gameuilib_exit();
    gamelib_exit();
    tig_exit();
    tig_memory_print_stats(TIG_MEMORY_STATS_PRINT_ALL_BLOCKS);

    return EXIT_SUCCESS;
}

// 0x401560
void main_loop(void)
{
    int64_t location;
    int64_t pc_obj;
    tig_art_id_t art_id;
    bool enable_profiler = false;
    bool disable_profiler = false;
    bool output_profile_data = false;
    TigMessage message;
    int index;
    TigMouseState mouse_state;
    int64_t mouse_loc;
    char version_str[80];
    char mouse_state_str[20];
    char story_state_str[80];

    // TODO: Figure out if this is really needed.
#if 0
    if (!location_at(400, 200, &location)) {
        return;
    }
#endif

    pc_obj = player_get_local_pc_obj();
    location = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    sub_43E770(pc_obj, location, 0, 0);
    location_origin_set(location);

    art_id = obj_field_int32_get(pc_obj, OBJ_F_CURRENT_AID);
    art_id = tig_art_id_frame_set(art_id, 0);
    art_id = tig_art_id_anim_set(art_id, 0);
    object_set_current_aid(pc_obj, art_id);

    object_flags_unset(pc_obj, OF_OFF);
    sub_430460();
    iso_interface_refresh();
    intgame_draw_bar(INTGAME_BAR_HEALTH);
    intgame_draw_bar(INTGAME_BAR_FATIGUE);

    while (1) {
        if (enable_profiler) {
            intgame_message_window_display_str(-1, "Enabling profiler...\n");
            enable_profiler = false;
        }

        if (disable_profiler) {
            intgame_message_window_display_str(-1, "Disabling profiler...\n");
            disable_profiler = false;
        }

        if (output_profile_data) {
            intgame_message_window_display_str(-1, "Outputing profile data...\n");
            output_profile_data = false;
        }

        tig_ping();
        gamelib_ping();
        iso_redraw();
        intgame_shimmer_update(); // REMASTER: shimmering divine item names
        town_marks_ping(); // REMASTER: town map labels
        wmap_ui_town_route_ping(); // REMASTER: town map routes
        wasd_move_ping(); // REMASTER: WASD movement

        // REMASTER: `-autoshot:` developer screenshot.
        if (autoshot_seconds > 0) {
            static tig_timestamp_t autoshot_start;
            tig_timestamp_t autoshot_now;

            tig_timer_now(&autoshot_now);
            if (autoshot_start == 0) {
                autoshot_start = autoshot_now;
            } else if (tig_timer_between(autoshot_start, autoshot_now) >= autoshot_seconds * 1000) {
                // `-autoshotcount:<n>` takes n pictures 250 ms apart
                // (autoshot_0.bmp ...).
                static int autoshot_taken;
                static tig_timestamp_t autoshot_last;

                if (autoshot_count <= 1) {
                    tig_video_capture_request("autoshot.bmp");
                    autoshot_seconds = 0;
                } else if (autoshot_taken == 0 || tig_timer_between(autoshot_last, autoshot_now) >= autoshot_interval) {
                    char autoshot_path[32];

                    snprintf(autoshot_path, sizeof(autoshot_path), "autoshot_%d.bmp", autoshot_taken);
                    tig_video_capture_request(autoshot_path);
                    autoshot_last = autoshot_now;
                    if (++autoshot_taken >= autoshot_count) {
                        autoshot_seconds = 0;
                    }
                }
            }
        }

        tig_window_display();

        pc_obj = player_get_local_pc_obj();

        while (tig_message_dequeue(&message) == TIG_OK) {
            if (message.type == TIG_MESSAGE_QUIT
                && mainmenu_ui_confirm_quit() == TIG_WINDOW_MODAL_DIALOG_CHOICE_OK) {
                mainmenu_ui_reset();
                return;
            }

            if (message.type == TIG_MESSAGE_REDRAW) {
                gamelib_redraw();
            }

            intgame_process_event(&message);

            if (gameuilib_wants_mainmenu()) {
                mainmenu_ui_start(MM_TYPE_DEFAULT);
                if (!mainmenu_ui_handle()) {
                    return;
                }
            }

            if (intgame_mode_supports_scrolling(intgame_mode_get())) {
                handle_keyboard_scroll();
            }

            if (message.type == TIG_MESSAGE_KEYBOARD) {
                // CE: Toggle highlight mode when Left Alt is pressed.
                // REMASTER: Holding Left Alt highlights temporarily; releasing
                // it goes back to the state chosen with Tab.
                if (message.data.keyboard.scancode == SDL_SCANCODE_LALT) {
                    object_highlight_mode_set(message.data.keyboard.pressed || highlight_toggled);
                }

                // REMASTER: Tab switches permanent highlighting on and off.
                if (message.data.keyboard.scancode == SDL_SCANCODE_TAB
                    && !message.data.keyboard.pressed
                    && !textedit_ui_is_focused()) {
                    UiMessage ui_message;

                    highlight_toggled = !highlight_toggled;
                    object_highlight_mode_set(highlight_toggled);

                    ui_message.type = UI_MSG_TYPE_FEEDBACK;
                    ui_message.str = highlight_toggled ? "Highlighting: on" : "Highlighting: off";
                    ui_display_msg(&ui_message);
                }

                if (!message.data.keyboard.pressed) {
                    switch (message.data.keyboard.scancode) {
                    case SDL_SCANCODE_ESCAPE: {
                        IntgameMode esc_mode = intgame_mode_get();
                        if (esc_mode != INTGAME_MODE_MAIN
                            && esc_mode != INTGAME_MODE_DIALOG
                            && esc_mode != INTGAME_MODE_BARTER) {
                            intgame_mode_set(INTGAME_MODE_MAIN);
                            break;
                        }
                        if (dialog_ui_is_local_pc_in_dialog()
                            || wmap_ui_is_created()
                            || (combat_turn_based_is_active()
                                && player_get_local_pc_obj() != combat_turn_based_whos_turn_get())) {
                            mainmenu_ui_start(MM_TYPE_IN_PLAY_LOCKED);
                        } else {
                            mainmenu_ui_start(MM_TYPE_IN_PLAY);
                        }
                        if (!mainmenu_ui_handle()) {
                            return;
                        }
                        break;
                    }
                    case SDL_SCANCODE_F10:
                        intgame_toggle_interface();
                        tig_debug_printf("iso_redraw...");
                        iso_redraw();
                        tig_debug_printf("tig_window_display...");
                        tig_window_display();
                        tig_debug_printf("completed.\n");
                        break;
                    case SDL_SCANCODE_O:
                        if (!textedit_ui_is_focused()) {
                            mainmenu_ui_start(MM_TYPE_OPTIONS);
                            if (!mainmenu_ui_handle()) {
                                return;
                            }
                        }
                        break;
                    case SDL_SCANCODE_F7:
                        if (!critter_is_dead(player_get_local_pc_obj())) {
                            if (wmap_ui_is_created()) {
                                wmap_ui_close();
                                tig_ping();
                                gamelib_ping();
                                iso_redraw();
                                tig_window_display();
                            }

                            if (!combat_turn_based_is_active() || player_get_local_pc_obj() == combat_turn_based_whos_turn_get()) {
                                intgame_mode_set(INTGAME_MODE_MAIN);
                                intgame_mode_set(INTGAME_MODE_MAIN);
                                mainmenu_ui_feedback_saving();
                                gamelib_save("SlotAuto", "Auto-Save");
                                mainmenu_ui_feedback_saving_completed();
                            } else {
                                mainmenu_ui_feedback_cannot_save_in_tb();
                            }
                        }
                        break;
                    case SDL_SCANCODE_F8:
                        mainmenu_ui_feedback_loading();
                        sub_543220();
                        mainmenu_ui_feedback_loading_completed();
                        break;
                    case SDL_SCANCODE_F11:
                        if (gamelib_cheat_level_get() >= 3) {
                            for (index = 0; index < SPELL_COUNT; index++) {
                                spell_add(pc_obj, index, true);
                            }

                            stat_base_set(pc_obj, STAT_INTELLIGENCE, 20);
                            stat_base_set(pc_obj, STAT_WILLPOWER, 20);

                            for (index = 0; index < SPELL_COUNT; index++) {
                                spell_add(pc_obj, index, true);
                            }

                            magictech_cheat_mode_on();

                            critter_fatigue_damage_set(pc_obj, 0);
                            iso_interface_refresh();
                            intgame_draw_bar(INTGAME_BAR_HEALTH);
                            intgame_draw_bar(INTGAME_BAR_FATIGUE);
                        }
                        break;
                    default:
                        break;
                    }

                    if (!textedit_ui_is_focused()) {
                        if (gamelib_cheat_level_get() >= 3) {
                            switch (message.data.keyboard.scancode) {
                            case SDL_SCANCODE_H:
                                timeevent_inc_milliseconds(3600000);
                                break;
                            case SDL_SCANCODE_N:
                                object_hp_damage_set(pc_obj, 0);
                                critter_fatigue_damage_set(pc_obj, 0);
                                object_flags_unset(pc_obj, OF_NO_BLOCK | OF_FLAT);
                                critter_decay_timeevent_cancel(pc_obj);
                                break;
                            case SDL_SCANCODE_GRAVE:
                                stat_base_set(pc_obj, STAT_INTELLIGENCE, 20);
                                for (index = 0; index < 8; index++) {
                                    tech_degree_inc(pc_obj, index);
                                }
                                charedit_refresh();
                                break;
                            case SDL_SCANCODE_P:
                                ai_npc_fighting_toggle();
                                break;
                            default:
                                break;
                            }
                        }

                        if (gamelib_cheat_level_get() >= 2) {
                            switch (message.data.keyboard.scancode) {
                            case SDL_SCANCODE_D:
                                if (light_scheme_get() == LIGHT_SCHEME_DEFAULT_LIGHTING) {
                                    light_scheme_set(dword_5CFF00, light_scheme_get_hour());
                                } else {
                                    dword_5CFF00 = light_scheme_get();
                                    light_scheme_set(LIGHT_SCHEME_DEFAULT_LIGHTING, light_scheme_get_hour());
                                }
                                break;
                            case SDL_SCANCODE_Y:
                                critter_give_xp(pc_obj, level_experience_points_to_next_level(pc_obj));
                                break;
                            case SDL_SCANCODE_4:
                                if (tig_kb_get_modifier(SDL_KMOD_SHIFT)) {
                                    UiMessage ui_message;

                                    ui_message.type = UI_MSG_TYPE_FEEDBACK;
                                    ui_message.str = "Cheater! Here's $1000!";
                                    ui_display_msg(&ui_message);

                                    int64_t gold_obj;
                                    object_create(sub_4685A0(BP_GOLD),
                                        obj_field_int64_get(pc_obj, OBJ_F_LOCATION),
                                        &gold_obj);
                                    obj_field_int32_set(gold_obj, OBJ_F_GOLD_QUANTITY, 1000);
                                    item_transfer(gold_obj, pc_obj);
                                    sub_4605D0();
                                }
                                break;
                            default:
                                break;
                            }
                        }

                        if (gamelib_cheat_level_get() >= 1) {
                            switch (message.data.keyboard.scancode) {
                            case SDL_SCANCODE_V:
                                gamelib_copy_version(version_str, NULL, NULL);
                                if (tig_video_3d_check_hardware() == TIG_OK) {
                                    strcat(version_str, " [hardware renderer");
                                } else {
                                    strcat(version_str, " [software renderer");
                                }

                                if (tig_video_check_gamma_control() == TIG_OK) {
                                    strcat(version_str, " with gamma support]");
                                } else {
                                    strcat(version_str, " without gamma support]");
                                }
                                intgame_message_window_display_str(-1, version_str);
                                break;
                            case SDL_SCANCODE_E:
                                critter_debug_obj(player_get_local_pc_obj());
                                timeevent_debug_lists();
                                magictech_debug_lists();
                                anim_stats();
                                break;
                            case SDL_SCANCODE_X:
                                tig_mouse_get_state(&mouse_state);
                                // REMASTER: Mouse is in interface space.
                                tig_window_screen_to_world(&(mouse_state.x), &(mouse_state.y));
                                location_at(mouse_state.x, mouse_state.y, &mouse_loc);
                                snprintf(mouse_state_str, sizeof(mouse_state_str),
                                    "x: %d, y: %d",
                                    (int)LOCATION_GET_X(mouse_loc),
                                    (int)LOCATION_GET_Y(mouse_loc));
                                tig_debug_printf("%s\n", mouse_state_str);
                                intgame_message_window_display_str(-1, mouse_state_str);
                                break;
                            case SDL_SCANCODE_U:
                                snprintf(story_state_str, sizeof(story_state_str),
                                    "Current Story State: %d",
                                    script_story_state_get());
                                intgame_message_window_display_str(-1, story_state_str);
                                break;
                            case SDL_SCANCODE_LEFTBRACKET:
                                switch (object_blit_flags_get()) {
                                case 0:
                                    object_blit_flags_set(TIG_ART_BLT_BLEND_ALPHA_CONST);
                                    break;
                                case TIG_ART_BLT_BLEND_ALPHA_CONST:
                                    object_blit_flags_set(TIG_ART_BLT_BLEND_ALPHA_STIPPLE_S);
                                    break;
                                case TIG_ART_BLT_BLEND_ALPHA_STIPPLE_S:
                                    object_blit_flags_set(0);
                                    break;
                                }
                                break;
                            case SDL_SCANCODE_RIGHTBRACKET:
                                switch (roof_blit_flags_get()) {
                                case 0:
                                    roof_blit_flags_set(TIG_ART_BLT_BLEND_ALPHA_CONST);
                                    break;
                                case TIG_ART_BLT_BLEND_ALPHA_CONST:
                                    roof_blit_flags_set(TIG_ART_BLT_BLEND_ALPHA_STIPPLE_S);
                                    break;
                                case TIG_ART_BLT_BLEND_ALPHA_STIPPLE_S:
                                    roof_blit_flags_set(0);
                                    break;
                                }
                                break;
                            case SDL_SCANCODE_APOSTROPHE:
                                settings_set_value(&settings, SHADOWS_KEY, 1 - settings_get_value(&settings, SHADOWS_KEY));
                                break;
                            case SDL_SCANCODE_BACKSLASH:
                                wallcheck_set_enabled(!wallcheck_is_enabled());
                                break;
                            case SDL_SCANCODE_KP_7:
                                if (tig_kb_get_modifier(SDL_KMOD_CTRL)) {
                                    disable_profiler = true;
                                }
                                break;
                            case SDL_SCANCODE_KP_8:
                                if (tig_kb_get_modifier(SDL_KMOD_CTRL)) {
                                    enable_profiler = true;
                                }
                                break;
                            case SDL_SCANCODE_KP_9:
                                if (tig_kb_get_modifier(SDL_KMOD_CTRL)) {
                                    output_profile_data = true;
                                }
                                break;
                            case SDL_SCANCODE_G:
                                if (tig_kb_get_modifier(SDL_KMOD_CTRL)) {
                                    gamma = 1.0f;
                                    tig_video_set_gamma(gamma);
                                } else if (tig_kb_get_modifier(SDL_KMOD_SHIFT)) {
                                    if (gamma > 0.1f) {
                                        gamma -= 0.1f;
                                        tig_video_set_gamma(gamma);
                                    }
                                } else {
                                    if (gamma < 1.9f) {
                                        gamma += 0.1f;
                                        tig_video_set_gamma(gamma);
                                    }
                                }
                                break;
                            default:
                                break;
                            }
                        }
                    }
                }
            } else {
                if (mainmenu_ui_is_active()) {
                    if (!mainmenu_ui_handle()) {
                        return;
                    }
                }
            }
        }

        if (intgame_mode_supports_scrolling(intgame_mode_get())) {
            handle_mouse_scroll();
        }
    }
}

// 0x401F50
void handle_mouse_scroll(void)
{
    TigMouseState mouse_state;
    int width;
    int height;
    int tolerance;

    if (!tig_get_active()) {
        scroll_stop();
        return;
    }

    tig_mouse_get_state(&mouse_state);
    width = hrp_iso_window_width_get();
    height = hrp_iso_window_height_get();
    tolerance = 8;

    if (mouse_state.x < tolerance) {
        if (mouse_state.y < tolerance) {
            scroll_start(SCROLL_DIRECTION_UP_LEFT);
        } else if (mouse_state.y >= height - tolerance) {
            scroll_start(SCROLL_DIRECTION_DOWN_LEFT);
        } else {
            scroll_start(SCROLL_DIRECTION_LEFT);
        }
    } else if (mouse_state.x >= width - tolerance) {
        if (mouse_state.y < tolerance) {
            scroll_start(SCROLL_DIRECTION_UP_RIGHT);
        } else if (mouse_state.y >= height - tolerance) {
            scroll_start(SCROLL_DIRECTION_DOWN_RIGHT);
        } else {
            scroll_start(SCROLL_DIRECTION_RIGHT);
        }
    } else {
        if (mouse_state.y < tolerance) {
            scroll_start(SCROLL_DIRECTION_UP);
        } else if (mouse_state.y >= height - tolerance) {
            scroll_start(SCROLL_DIRECTION_DOWN);
        } else {
            scroll_stop();
        }
    }
}

// 0x402010
void handle_keyboard_scroll(void)
{
    if (tig_kb_is_key_pressed(SDL_SCANCODE_UP)) {
        if (tig_kb_is_key_pressed(SDL_SCANCODE_LEFT)) {
            scroll_start(SCROLL_DIRECTION_UP_LEFT);
        } else if (tig_kb_is_key_pressed(SDL_SCANCODE_RIGHT)) {
            scroll_start(SCROLL_DIRECTION_UP_RIGHT);
        } else {
            scroll_start(SCROLL_DIRECTION_UP);
        }
    } else if (tig_kb_is_key_pressed(SDL_SCANCODE_DOWN)) {
        if (tig_kb_is_key_pressed(SDL_SCANCODE_LEFT)) {
            scroll_start(SCROLL_DIRECTION_DOWN_LEFT);
        } else if (tig_kb_is_key_pressed(SDL_SCANCODE_RIGHT)) {
            scroll_start(SCROLL_DIRECTION_DOWN_RIGHT);
        } else {
            scroll_start(SCROLL_DIRECTION_DOWN);
        }
    } else if (tig_kb_is_key_pressed(SDL_SCANCODE_LEFT)) {
        scroll_start(SCROLL_DIRECTION_LEFT);
    } else if (tig_kb_is_key_pressed(SDL_SCANCODE_RIGHT)) {
        scroll_start(SCROLL_DIRECTION_RIGHT);
    }
}

void build_cmd_line(char* dst, size_t size, int argc, char** argv)
{
    int idx;
    char* src;

    for (idx = 1; idx < argc && size > 1; idx++) {
        if (idx != 1) {
            *dst++ = ' ';
            size--;
        }

        src = argv[idx];
        while (*src != '\0' && size > 1) {
            *dst++ = *src++;
            size--;
        }
    }

    *dst = '\0';
}
