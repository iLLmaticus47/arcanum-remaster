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
    remaster_config.camera_zoom = true; // REMASTER: smooth camera zoom in/out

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

RemasterConfig* remaster_config_get_mut(void)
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

    if (SDL_strcasecmp(key, "CameraZoom") == 0) {
        if (SDL_strcasecmp(value, "on") == 0 || SDL_strcmp(value, "1") == 0) {
            remaster_config.camera_zoom = true;
        } else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcmp(value, "0") == 0) {
            remaster_config.camera_zoom = false;
        }
        return;
    }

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
          "; UiHD: draw the interface at twice its size internally (sharp text, and\n"
          "; HD interface art if you built it). on / off\n"
          "UiHD = off\n"
          "\n"
          "; TextScale: how many times larger the dialogue options are drawn\n"
          "; (1 = original size, up to 3). Default 1.5.\n"
          "TextScale = 1.5\n"
          "\n"
          "; CameraZoom: smooth mouse-wheel camera zoom in/out over the world.\n"
          "CameraZoom = on\n",
        stream);

    fclose(stream);
}
