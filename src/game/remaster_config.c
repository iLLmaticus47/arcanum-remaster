#include "game/remaster_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_stdinc.h>

#define REMASTER_CONFIG_PATH "remaster.ini"

static void remaster_config_parse_line(char* line);
static char* remaster_config_trim(char* str);
static void remaster_config_write_default(void);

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
    remaster_config.world_hd = true;
    remaster_config.hd_tiles = true;
    remaster_config.hd_walls = true;
    remaster_config.hd_scenery = true;
    remaster_config.hd_critters = true;
    remaster_config.hd_portraits = true;

    stream = fopen(REMASTER_CONFIG_PATH, "rt");
    if (stream == NULL) {
        remaster_config_write_default();
        return;
    }

    while (fgets(line, sizeof(line), stream) != NULL) {
        remaster_config_parse_line(line);
    }

    fclose(stream);
}

const RemasterConfig* remaster_config_get(void)
{
    return &remaster_config;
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

void remaster_config_write_default(void)
{
    FILE* stream;

    stream = fopen(REMASTER_CONFIG_PATH, "wt");
    if (stream == NULL) {
        return;
    }

    fputs("; Arcanum Remaster settings\n"
          ";\n"
          "; UiScale: how many times the interface (bars, inventory, dialogue,\n"
          "; menus, text) is magnified on screen, independently of the world.\n"
          ";   1.5  = 150% (default)\n"
          ";   auto = original 800x600 layout fills the screen height\n"
          ";   off  = interface at the same scale as the world\n"
          "UiScale = 1.5\n"
          "\n"
          "; Filter: how the picture is stretched to the screen.\n"
          ";   smooth = high-quality resampling on the GPU (default)\n"
          ";   sharp  = crisp pixel scaling\n"
          "Filter = smooth\n"
          "\n"
          "; Sharpen: restores detail lost when the world is stretched (smooth filter\n"
          "; only). 0 = off, 1 = strongest; 0.6 is the default.\n"
          "Sharpen = 0.6\n"
          "\n"
          "; Bloom: light-aware glow for lamps, fire and spells (smooth filter only).\n"
          "; 0 = off, 1 = strongest; 0.65 is the default.\n"
          "Bloom = 0.65\n"
          "\n"
          "; Atmosphere: subtle contrast, vibrance, steampunk split-tone and debanding\n"
          "; on the world layer (smooth filter only). 0 = off, 1 = strongest; 0.65 default.\n"
          "Atmosphere = 0.65\n"
          "\n"
          "; Vignette: gentle edge darkening on the world viewport (smooth filter only).\n"
          "; 0 = off, 1 = strongest; 0.35 is the default.\n"
          "Vignette = 0.35\n"
          "\n"
          "; Relief: real-time 2.5D normal-map lighting, micro-AO cavity depth and\n"
          "; specular glints from lights (smooth filter only). 0 = off .. 1; 0.75 default.\n"
          "Relief = 0.75\n"
          "\n"
          "; WorldHD: GPU 2x HD world rendering (uses locally built textures from hd\\,\n"
          "; smooth filter only). Set to off to use the original 1x world.\n"
          "WorldHD = on\n"
          "\n"
          "; Per-category HD texture toggles (mix and match; off keeps original art):\n"
          "HdTiles = on\n"
          "HdWalls = on\n"
          "HdScenery = on\n"
          "HdCritters = on\n"
          "HdPortraits = on\n"
          "\n"
          "; UiHD: draw the interface at twice its size internally (sharp text, and\n"
          "; HD interface art if you built it). on / off\n"
          "UiHD = off\n"
          "\n"
          "; TextScale: how many times larger the dialogue options are drawn\n"
          "; (1 = original size, up to 3). Default 1.5.\n"
          "TextScale = 1.5\n",
        stream);

    fclose(stream);
}
