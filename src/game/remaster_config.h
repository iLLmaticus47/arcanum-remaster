#ifndef GAME_REMASTER_CONFIG_H_
#define GAME_REMASTER_CONFIG_H_

#include <stdbool.h>

// REMASTER: Settings of the remaster, kept in `remaster.ini` next to the
// executable so they never interfere with the original game's files.

#define REMASTER_UI_SCALE_AUTO (-1.0f)
#define REMASTER_UI_SCALE_OFF 0.0f

typedef struct RemasterConfig {
    // How many times the interface is magnified on screen (e.g. 1.3).
    // `REMASTER_UI_SCALE_AUTO` fills the screen height with the original
    // 800x600 layout, `REMASTER_UI_SCALE_OFF` draws the interface at the same
    // scale as the world.
    float ui_scale;

    // How the picture is stretched to the screen: 0 = sharp, 1 = smooth.
    int filter;

    // Draw the interface at twice its size internally (for HD interface art).
    bool ui_hd;

    // Strength of the contrast-adaptive sharpening applied to the world after
    // stretching (0 = off, 1 = strongest).
    float sharpen;

    // How many times larger the dialogue options are drawn (1 = original).
    float text_scale;

    // World post-processing (GPU smooth filter only, 0 = off .. 1 = strongest).
    float bloom;
    float atmosphere;
    float vignette;
    float relief;
    float water_fx;
    float fog_fx;

    // Smooth mouse-wheel camera zoom in the isometric world.
    bool camera_zoom;

    // Opt-in HD texture packs (loaded from local `hd\` folder when present).
    bool world_hd;
    bool hd_tiles;
    bool hd_walls;
    bool hd_scenery;
    bool hd_critters;
    bool hd_portraits;
} RemasterConfig;

void remaster_config_load(void);
void remaster_config_save(void);
const RemasterConfig* remaster_config_get(void);
RemasterConfig* remaster_config_get_mut(void);
void remaster_config_apply_live(void);

#endif /* GAME_REMASTER_CONFIG_H_ */
