#include "game/remaster_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_stdinc.h>

#include "tig/types.h"
#include "tig/video.h"

#define REMASTER_CONFIG_PATH "remaster.ini"

static void remaster_config_parse_line(char* line);
static char* remaster_config_trim(char* str);
static void remaster_config_write_file(const RemasterConfig* cfg);

static RemasterConfig remaster_config;

void remaster_config_load(void)
{
    FILE* stream;
    char line[512];

    remaster_config.ui_scale = 1.5f;
    remaster_config.filter = 1;
    remaster_config.ui_hd = false;
    remaster_config.sharpen = 0.6f;
    remaster_config.text_scale = 1.5f;
    remaster_config.bloom = 0.65f;
    remaster_config.atmosphere = 0.65f;
    remaster_config.vignette = 0.35f;
    remaster_config.relief = 0.75f;
    remaster_config.water_fx = 0.65f;
    remaster_config.fog_fx = 0.45f;
    remaster_config.camera_zoom = true;
    remaster_config.world_hd = true;
    remaster_config.hd_tiles = true;
    remaster_config.hd_walls = true;
    remaster_config.hd_scenery = true;
    remaster_config.hd_critters = true;
    remaster_config.hd_portraits = true;

    stream = fopen(REMASTER_CONFIG_PATH, "rt");
    if (stream == NULL) {
        remaster_config_write_file(&remaster_config);
        return;
    }

    while (fgets(line, sizeof(line), stream) != NULL) {
        remaster_config_parse_line(line);
    }

    fclose(stream);
}

void remaster_config_save(void)
{
    remaster_config_write_file(&remaster_config);
}

const RemasterConfig* remaster_config_get(void)
{
    return &remaster_config;
}

RemasterConfig* remaster_config_get_mut(void)
{
    return &remaster_config;
}

void remaster_config_apply_live(void)
{
    unsigned int mask = 0u;
    if (remaster_config.hd_tiles) mask |= TIG_WORLD_HD_TILES;
    if (remaster_config.hd_walls) mask |= TIG_WORLD_HD_WALLS;
    if (remaster_config.hd_scenery) mask |= TIG_WORLD_HD_SCENERY;
    if (remaster_config.hd_critters) mask |= TIG_WORLD_HD_CRITTERS;

    tig_video_post_settings_set(
        remaster_config.sharpen,
        remaster_config.bloom,
        remaster_config.atmosphere,
        remaster_config.vignette,
        remaster_config.relief,
        remaster_config.water_fx,
        remaster_config.fog_fx);
    tig_video_world_hd_set(remaster_config.world_hd, mask);
    if (!remaster_config.camera_zoom) {
        tig_video_world_zoom_reset();
    }
}

void remaster_config_parse_line(char* line)
{
    char* comment;
    char* sep;
    char* key;
    char* value;
    char* end;
    float number;

    comment = strpbrk(line, ";#");
    if (comment != NULL) {
        *comment = '\0';
    }

    sep = strchr(line, '=');
    if (sep == NULL) {
        return;
    }

    *sep = '\0';
    key = remaster_config_trim(line);
    value = remaster_config_trim(sep + 1);

    if (SDL_strcasecmp(key, "UiHD") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.ui_hd = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.ui_hd = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "TextScale") == 0) {
        number = strtof(value, &end);
        if (end != value && number >= 1.0f && number <= 3.0f) {
            remaster_config.text_scale = number;
        }
        return;
    }

    if (SDL_strcasecmp(key, "Sharpen") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.sharpen = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.sharpen = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "Bloom") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.bloom = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.bloom = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "Atmosphere") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.atmosphere = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.atmosphere = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "Vignette") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.vignette = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.vignette = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "Relief") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.relief = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.relief = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "WaterFX") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.water_fx = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.water_fx = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "FogFX") == 0) {
        if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.fog_fx = 0.0f;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.0f && number <= 1.0f) {
                remaster_config.fog_fx = number;
            }
        }
        return;
    }

    if (SDL_strcasecmp(key, "CameraZoom") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.camera_zoom = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.camera_zoom = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "WorldHD") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.world_hd = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.world_hd = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "HdTiles") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.hd_tiles = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.hd_tiles = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "HdWalls") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.hd_walls = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.hd_walls = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "HdScenery") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.hd_scenery = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.hd_scenery = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "HdCritters") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.hd_critters = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.hd_critters = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "HdPortraits") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.hd_portraits = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.hd_portraits = false;
        }
        return;
    }

    if (SDL_strcasecmp(key, "Filter") == 0) {
        if (SDL_strcasecmp(value, "smooth") == 0) {
            remaster_config.filter = 1;
        } else if (SDL_strcasecmp(value, "sharp") == 0) {
            remaster_config.filter = 0;
        }
        return;
    }

    if (SDL_strcasecmp(key, "UiScale") == 0) {
        if (SDL_strcasecmp(value, "auto") == 0) {
            remaster_config.ui_scale = REMASTER_UI_SCALE_AUTO;
        } else if (SDL_strcasecmp(value, "off") == 0) {
            remaster_config.ui_scale = REMASTER_UI_SCALE_OFF;
        } else {
            number = strtof(value, &end);
            if (end != value && number >= 0.5f && number <= 4.0f) {
                remaster_config.ui_scale = number;
            }
        }
    }
}

char* remaster_config_trim(char* str)
{
    char* end;

    while (isspace((unsigned char)*str)) {
        str++;
    }

    end = str + strlen(str);
    while (end > str && isspace((unsigned char)end[-1])) {
        end--;
    }
    *end = '\0';

    return str;
}

void remaster_config_write_file(const RemasterConfig* cfg)
{
    FILE* stream;

    stream = fopen(REMASTER_CONFIG_PATH, "wt");
    if (stream == NULL) {
        return;
    }

    fputs("; Arcanum Remaster settings (editable here or in-game via Options -> Video)\n"
          ";\n"
          "; UiScale: how many times the interface (bars, inventory, dialogue,\n"
          "; menus, text) is magnified on screen, independently of the world.\n"
          ";   1.5  = 150% (default), auto = 800x600 fills height, off = 1:1\n",
        stream);
    if (cfg->ui_scale == REMASTER_UI_SCALE_AUTO) {
        fputs("UiScale = auto\n\n", stream);
    } else if (cfg->ui_scale == REMASTER_UI_SCALE_OFF) {
        fputs("UiScale = off\n\n", stream);
    } else {
        fprintf(stream, "UiScale = %.2f\n\n", cfg->ui_scale);
    }

    fprintf(stream,
        "; Filter: smooth (GPU shader, default) or sharp (pixel scaling)\n"
        "Filter = %s\n\n"
        "; World post-processing (0 = off .. 1 = strongest; smooth GPU filter only):\n"
        "Sharpen = %.2f\n"
        "Bloom = %.2f\n"
        "Atmosphere = %.2f\n"
        "Vignette = %.2f\n"
        "Relief = %.2f\n"
        "WaterFX = %.2f\n"
        "FogFX = %.2f\n\n"
        "; CameraZoom: smooth mouse-wheel camera zoom over the isometric world.\n"
        "CameraZoom = %s\n\n"
        "; WorldHD: GPU 2x HD world rendering & smooth cutaway walls.\n"
        "WorldHD = %s\n\n"
        "; Per-category HD texture toggles (mix and match; off keeps original art):\n"
        "HdTiles = %s\n"
        "HdWalls = %s\n"
        "HdScenery = %s\n"
        "HdCritters = %s\n"
        "HdPortraits = %s\n\n"
        "; UiHD & dialogue text scaling:\n"
        "UiHD = %s\n"
        "TextScale = %.2f\n",
        cfg->filter == 1 ? "smooth" : "sharp",
        cfg->sharpen,
        cfg->bloom,
        cfg->atmosphere,
        cfg->vignette,
        cfg->relief,
        cfg->water_fx,
        cfg->fog_fx,
        cfg->camera_zoom ? "on" : "off",
        cfg->world_hd ? "on" : "off",
        cfg->hd_tiles ? "on" : "off",
        cfg->hd_walls ? "on" : "off",
        cfg->hd_scenery ? "on" : "off",
        cfg->hd_critters ? "on" : "off",
        cfg->hd_portraits ? "on" : "off",
        cfg->ui_hd ? "on" : "off",
        cfg->text_scale);

    fclose(stream);
}
