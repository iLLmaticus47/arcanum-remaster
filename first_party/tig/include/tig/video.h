#ifndef TIG_VIDEO_H_
#define TIG_VIDEO_H_

#include "tig/color.h"
#include "tig/rect.h"
#include "tig/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned TigFadeFlags;

#define TIG_FADE_OUT 0x0u
#define TIG_FADE_IN 0x1u

typedef unsigned int TigVideoBufferCreateFlags;

#define TIG_VIDEO_BUFFER_CREATE_COLOR_KEY 0x0001
#define TIG_VIDEO_BUFFER_CREATE_VIDEO_MEMORY 0x0002
#define TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY 0x0004
#define TIG_VIDEO_BUFFER_CREATE_RENDER_TARGET 0x0008
#define TIG_VIDEO_BUFFER_CREATE_TEXTURE 0x0010

typedef unsigned int TigVideoBufferFlags;

#define TIG_VIDEO_BUFFER_LOCKED 0x0001
#define TIG_VIDEO_BUFFER_COLOR_KEY 0x0002
#define TIG_VIDEO_BUFFER_VIDEO_MEMORY 0x0004
#define TIG_VIDEO_BUFFER_SYSTEM_MEMORY 0x0008
#define TIG_VIDEO_BUFFER_RENDER_TARGET 0x0010
#define TIG_VIDEO_BUFFER_TEXTURE 0x0020

typedef unsigned int TigVideoBufferBlitFlags;

#define TIG_VIDEO_BUFFER_BLIT_FLIP_X 0x0001
#define TIG_VIDEO_BUFFER_BLIT_FLIP_Y 0x0002
#define TIG_VIDEO_BUFFER_BLIT_BLEND_ADD 0x0004
#define TIG_VIDEO_BUFFER_BLIT_BLEND_MUL 0x0010
#define TIG_VIDEO_BUFFER_BLIT_BLEND_ALPHA_AVG 0x0020
#define TIG_VIDEO_BUFFER_BLIT_BLEND_ALPHA_CONST 0x0040
#define TIG_VIDEO_BUFFER_BLIT_BLEND_ALPHA_SRC 0x0080
#define TIG_VIDEO_BUFFER_BLIT_BLEND_ALPHA_LERP 0x0100
#define TIG_VIDEO_BUFFER_BLIT_BLEND_COLOR_CONST 0x0200
#define TIG_VIDEO_BUFFER_BLIT_BLEND_COLOR_LERP 0x0400

// CE: Special case - use linear filtering instead of nearest pixel sampling.
// This is only required when creating save-game thumbnails. Default nearest
// pixel sampling produces ugly blank lines when a PC is inside a structure
// (which makes walls semitransparent).
#define TIG_VIDEO_BUFFER_BLIT_SCALE_LINEAR 0x80000000u

#define TIG_VIDEO_BUFFER_BLIT_FLIP_ANY (TIG_VIDEO_BUFFER_BLIT_FLIP_X | TIG_VIDEO_BUFFER_BLIT_FLIP_Y)

// Opaque handle.
typedef struct TigVideoBuffer TigVideoBuffer;

typedef struct TigVideoBufferCreateInfo {
    /* 0000 */ TigVideoBufferCreateFlags flags;
    /* 0004 */ int width;
    /* 0008 */ int height;
    /* 000C */ unsigned int background_color;
    /* 0010 */ unsigned int color_key;
} TigVideoBufferCreateInfo;

typedef struct TigVideoBufferData {
    /* 0000 */ TigVideoBufferFlags flags;
    /* 0004 */ int width;
    /* 0008 */ int height;
    /* 000C */ int pitch;
    /* 0010 */ int background_color;
    /* 0014 */ int color_key;
    /* 0018 */ int bpp;
    /* 001C */ void* pixels;
} TigVideoBufferData;

typedef struct TigVideoBufferBlitInfo {
    /* 0000 */ TigVideoBufferBlitFlags flags;
    /* 0004 */ TigVideoBuffer* src_video_buffer;
    /* 0008 */ TigRect* src_rect;
    /* 000C */ uint8_t alpha[4];
    /* 0010 */ tig_color_t lerp_colors[4];
    /* 0020 */ TigRect* lerp_rect;
    /* 0024 */ TigVideoBuffer* dst_video_buffer;
    /* 0028 */ TigRect* dst_rect;
} TigVideoBufferBlitInfo;

typedef struct TigVideoScreenshotSettings {
    /* 0000 */ int key;
    /* 0004 */ int field_4;
} TigVideoScreenshotSettings;

typedef enum TigVideoBufferTintMode {
    TIG_VIDEO_BUFFER_TINT_MODE_ADD,
    TIG_VIDEO_BUFFER_TINT_MODE_SUB,
    TIG_VIDEO_BUFFER_TINT_MODE_MUL,
    TIG_VIDEO_BUFFER_TINT_MODE_GRAYSCALE,
    TIG_VIDEO_BUFFER_TINT_MODE_COUNT,
} TigVideoBufferTintMode;

typedef struct TigVideoBufferSaveToBmpInfo {
    /* 0000 */ unsigned int flags;
    /* 0004 */ TigVideoBuffer* video_buffer;
    /* 0008 */ char path[TIG_MAX_PATH];
    /* 010C */ TigRect* rect;
} TigVideoBufferSaveToBmpInfo;

int tig_video_init(TigInitInfo* init_info);
void tig_video_exit(void);
int tig_video_window_get(SDL_Window** window_ptr);
int tig_video_renderer_get(SDL_Renderer** renderer_ptr);
void tig_video_display_fps(void);
int tig_video_blit(TigVideoBuffer* src_video_buffer, TigRect* src_rect, TigRect* dst_rect);
int tig_video_fill(const TigRect* rect, tig_color_t color);
int tig_video_flip(void);

// REMASTER: Layered rendering (world layer below the interface layer).
#define TIG_VIDEO_MAX_WORLD_LIGHTS 32

typedef struct TigVideoWorldLight {
    float x;       // center X in normalized world coordinates (0..1)
    float y;       // center Y in normalized world coordinates (0..1)
    float rx;      // horizontal radius in normalized world coordinates
    float ry;      // vertical radius in normalized world coordinates
    float r;       // light color R (0..1)
    float g;       // light color G (0..1)
    float b;       // light color B (0..1)
    float flicker; // 1.0 if animated light, else 0.0
} TigVideoWorldLight;

bool tig_video_is_layered(void);
void tig_video_world_size(int* width_ptr, int* height_ptr);
void tig_video_world_buffer_set(TigVideoBuffer* video_buffer);
TigVideoBuffer* tig_video_world_buffer_get(void);
void tig_video_world_visible_set(bool visible);
void tig_video_world_suppress(bool suppress);
void tig_video_world_invalidate(const TigRect* rect); // REMASTER: changed part of the world buffer
void tig_video_world_lights_set(const TigVideoWorldLight* lights, int count, float outdoor_r, float outdoor_g, float outdoor_b);
void tig_video_capture_request(const char* path);

// REMASTER: GPU 2x HD world rendering (WorldHD), live graphics settings, water mask & camera zoom.
typedef bool (*TigVideoWaterChecker)(tig_art_id_t art_id);
bool tig_video_world_hd_active(void);
void tig_video_world_hd_fill(const TigRect* rect, tig_color_t color);
void tig_video_world_hd_scroll(int dx, int dy);
void tig_video_world_hd_art_blit(const TigArtBlitInfo* blit_info);
void tig_video_world_hd_vbuf_blit(TigVideoBuffer* src_vbuf, const TigRect* src_rect, const TigRect* dst_rect, uint8_t alpha);
void tig_video_world_water_checker_set(TigVideoWaterChecker checker);
void tig_video_post_settings_set(float sharpen, float bloom, float atmosphere, float vignette, float relief, float water_fx, float fog_fx);
void tig_video_world_hd_set(bool enabled, unsigned int category_mask);
void tig_video_world_zoom_step(int wheel_dy);
void tig_video_world_zoom_set_target(float zoom);
void tig_video_world_zoom_reset(void);
float tig_video_world_zoom_get(void);
float tig_video_world_zoom_get_target(void);

// REMASTER: HD interface layer.
int tig_video_ui_hd_scale_get(void);
int tig_video_buffer_copy_scaled(TigVideoBuffer* src, const TigRect* src_rect, TigVideoBuffer* dst, const TigRect* dst_rect);
int tig_video_buffer_blit_surface(TigVideoBuffer* dst, SDL_Surface* src, const TigRect* src_rect, const TigRect* dst_rect);
int tig_video_buffer_blend_mask(TigVideoBuffer* dst, int x, int y, const uint8_t* mask, int width, int height, tig_color_t color);

int tig_video_screenshot_set_settings(TigVideoScreenshotSettings* settings);
int tig_video_screenshot_make(void);
int tig_video_get_palette(unsigned int* colors);
int tig_video_3d_check_initialized(void);
int tig_video_3d_check_hardware(void);
int tig_video_3d_begin_scene(void);
int tig_video_3d_end_scene(void);
int tig_video_check_gamma_control(void);
int tig_video_fade(tig_color_t color, int steps, float duration, TigFadeFlags flags);
int tig_video_set_gamma(float gamma);
int tig_video_buffer_create(TigVideoBufferCreateInfo* vb_create_info, TigVideoBuffer** video_buffer);
int tig_video_buffer_destroy(TigVideoBuffer* video_buffer);
int tig_video_buffer_data(TigVideoBuffer* video_buffer, TigVideoBufferData* video_buffer_data);
int tig_video_buffer_set_color_key(TigVideoBuffer* video_buffer, int color_key);
int tig_video_buffer_lock(TigVideoBuffer* video_buffer);
int tig_video_buffer_unlock(TigVideoBuffer* video_buffer);
int tig_video_buffer_outline(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t color);
int tig_video_buffer_fill(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t color);
int tig_video_buffer_line(TigVideoBuffer* video_buffer, TigLine* line, TigRect* a3, tig_color_t color);
int sub_520FB0(TigVideoBuffer* video_buffer, unsigned int flags);
int tig_video_buffer_blit(TigVideoBufferBlitInfo* blit_info);
int tig_video_buffer_get_pixel_color(TigVideoBuffer* video_buffer, int x, int y, unsigned int* color);
int tig_video_buffer_tint(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t tint_color, TigVideoBufferTintMode mode);
int tig_video_buffer_save_to_bmp(TigVideoBufferSaveToBmpInfo* save_info);
int tig_video_buffer_load_from_bmp(const char* filename, TigVideoBuffer** video_buffer_ptr, unsigned int flags);

#ifdef __cplusplus
}
#endif

#endif /* TIG_VIDEO_H_ */
