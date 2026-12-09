#include "tig/video.h"

#include <limits.h>
#include <stdio.h>

#include "tig/art.h"
#include "tig/color.h"
#include "tig/core.h"
#include "tig/debug.h"
#include "tig/draw.h"
#include "tig/file.h"
#include "tig/memory.h"
#include "tig/message.h"
#include "tig/mouse.h"
#include "tig/palette.h" // REMASTER: TigPalette for WorldHD override palette hashing
#include "tig/timer.h"
#include "tig/window.h"

#if SDL_PLATFORM_WINDOWS
// REMASTER: Precompiled GPU shaders (remaster/shaders).
#include "shaders/upscale.frag.dxil.h"
#include "shaders/bloom_extract.frag.dxil.h"
#include "shaders/bloom_blur.frag.dxil.h"
#include "shaders/world_normal.frag.dxil.h"
#include "shaders/world_post.frag.dxil.h"
#endif

typedef struct TigVideoBuffer {
    TigVideoBufferFlags flags;
    TigRect frame;
    int texture_width;
    int texture_height;
    unsigned int background_color;
    unsigned int color_key;
    SDL_Surface* surface;
    int lock_count;
} TigVideoBuffer;

typedef struct TigVideoState {
    SDL_Window* window;
    SDL_Renderer* renderer;
    SDL_Texture* texture;
    SDL_Surface* surface;
    int fps;

    // REMASTER: Layered rendering (see `TigInitInfo::world_width`). The
    // `surface`/`texture` pair above becomes the interface layer (with alpha,
    // transparent where no interface window covers the world).
    bool layered;
    int ui_width;
    int ui_height;
    int world_width;
    int world_height;
    SDL_Texture* world_texture;
    TigVideoBuffer* world_buffer;
    bool world_visible;
    int world_suppressed;

    // REMASTER: Internal scale of the interface layer (1, or 2 with UiHD). The
    // screen surface is that many times the interface space; coordinates given
    // to tig_video_blit / tig_video_fill stay in interface space.
    int ui_hd_scale;

    // REMASTER: "Smooth" upscaling & world post-processing (GPU renderer only).
    int upscale_filter;
    float sharpen;
    float bloom;
    float atmosphere;
    float vignette;
    float relief;
    float water_fx;
    float fog_fx;
    SDL_GPUShader* upscale_shader;
    SDL_GPURenderState* upscale_world_state;
    SDL_GPURenderState* upscale_ui_state;
    SDL_GPUShader* bloom_extract_shader;
    SDL_GPUShader* bloom_blur_shader;
    SDL_GPUShader* world_normal_shader;
    SDL_GPUShader* world_post_shader;
    SDL_GPUSampler* linear_clamp_sampler;
    SDL_GPURenderState* bloom_extract_state;
    SDL_GPURenderState* bloom_blur_state;
    SDL_GPURenderState* world_normal_state;
    SDL_GPURenderState* world_post_state;
    SDL_Texture* bloom_half;
    SDL_Texture* bloom_q1;
    SDL_Texture* bloom_q2;
    SDL_Texture* bloom_e1;
    SDL_Texture* bloom_e2;
    SDL_Texture* world_normal_tex;
    SDL_Texture* water_mask_tex;
    SDL_Texture* water_mask_scratch;
    int bloom_hw;
    int bloom_hh;
    int bloom_qw;
    int bloom_qh;
    int bloom_ew;
    int bloom_eh;
    TigVideoWorldLight world_lights[TIG_VIDEO_MAX_WORLD_LIGHTS];
    int world_light_count;
    float outdoor_color[3];

    // REMASTER: Smooth isometric camera zoom (1.0 = default .. 2.0 = zoomed in).
    float world_zoom;
    float world_zoom_target;
    Uint64 world_zoom_last_ns;

    // REMASTER: GPU 2x HD world renderer (WorldHD).
    bool world_hd;
    unsigned int world_hd_mask;
    SDL_Texture* world_hd_tex;
    SDL_Texture* world_hd_scratch;
    int world_hd_w;
    int world_hd_h;
    bool world_hd_has_drawn;
} TigVideoState;

typedef struct TigFadeState {
    bool enabled;
    SDL_Color color;
} TigFadeState;

static bool tig_video_window_create(TigInitInfo* init_info);
static void tig_video_window_destroy(void);
static bool tig_video_upscale_init(SDL_Renderer* renderer, SDL_Texture* ui_texture, SDL_Texture* world_texture, TigInitInfo* init_info);
static void tig_video_upscale_exit(void);
static void tig_video_world_bloom_render(float time_sec);
static void tig_video_world_normal_render(void);
static void tig_video_world_post_update_uniforms(float time_sec);
static void tig_video_world_hd_init(SDL_Renderer* renderer, TigInitInfo* init_info);
static void tig_video_world_hd_exit(void);
static void tig_video_world_hd_flush(void);
static bool sub_524830(void);
static int tig_video_screenshot_make_internal(int key);
static int tig_video_buffer_data_to_bmp(SDL_Surface* surface, TigRect* rect, const char* file_name);

// 0x5BF3D8
static int tig_video_screenshot_key = -1;

// 0x60F250
static TigVideoState tig_video_state;

// 0x60FEF8
static float tig_video_gamma;

// 0x61030C
static int tig_video_bpp;

// 0x61031C
static bool tig_video_3d_initialized;

// 0x610320
static bool tig_video_3d_is_hardware;

// 0x610358
static bool tig_video_3d_scene_started;

// 0x610388
static TigRect stru_610388;

// 0x61039C
static bool tig_video_initialized;

// 0x6103A0
static bool tig_video_show_fps;

// 0x6103A4
static int dword_6103A4;

static TigFadeState tig_fade_state;

// REMASTER: Pending screenshot of the final rendered picture (see
// `tig_video_capture_request`).
static char tig_video_capture_path[TIG_MAX_PATH];

// REMASTER: Saves the next presented frame (exactly what is on screen,
// including the upscaling shader) to `path` as BMP.
void tig_video_capture_request(const char* path)
{
    SDL_strlcpy(tig_video_capture_path, path, sizeof(tig_video_capture_path));
}

// 0x51F330
int tig_video_init(TigInitInfo* init_info)
{
    memset(&tig_video_state, 0, sizeof(tig_video_state));

    if (init_info->width < 800 || init_info->height < 600) {
        return TIG_ERR_GENERIC;
    }

    if (init_info->bpp != 32) {
        return TIG_ERR_GENERIC;
    }

    if (!tig_video_window_create(init_info)) {
        return TIG_ERR_GENERIC;
    }

    if (!sub_524830()) {
        tig_video_window_destroy();
        return TIG_ERR_GENERIC;
    }

    tig_video_show_fps = (init_info->flags & TIG_INITIALIZE_FPS) != 0;
    tig_video_bpp = init_info->bpp;

    SDL_HideCursor();

    tig_video_screenshot_key = -1;
    dword_6103A4 = 0;

    tig_video_initialized = true;

    return TIG_OK;
}

// 0x51F3F0
void tig_video_exit(void)
{
    tig_video_window_destroy();
    tig_video_initialized = false;
}

int tig_video_window_get(SDL_Window** window_ptr)
{
    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    *window_ptr = tig_video_state.window;

    return TIG_OK;
}

int tig_video_renderer_get(SDL_Renderer** renderer_ptr)
{
    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    *renderer_ptr = tig_video_state.renderer;

    return TIG_OK;
}

// 0x51F4A0
void tig_video_display_fps(void)
{
    // 0x60F248
    static tig_timestamp_t curr;

    // 0x610380
    static tig_timestamp_t prev;

    // 0x610384
    static unsigned int counter;

    tig_duration_t elapsed;

    if (tig_video_show_fps) {
        ++counter;
        if (counter >= 10) {
            tig_timer_now(&curr);
            elapsed = tig_timer_between(prev, curr);
            tig_video_state.fps = (int)((float)counter / ((float)elapsed / 1000.0f));
            prev = curr;
            counter = 0;
        }
    }
}

// REMASTER: Changed areas of the two layers since the last flip, so that
// `tig_video_flip` uploads only those to the GPU instead of both whole
// surfaces every frame (each upload allocates a GPU transfer buffer the size
// of the data). The interface surface is written only by `tig_video_blit` and
// `tig_video_fill`. The world buffer is drawn by the game, which reports every
// change through `tig_window_invalidate_rect` (see `tig_video_world_invalidate`).
typedef struct TigVideoDirty {
    bool full;
    bool any;
    SDL_Rect rect;
} TigVideoDirty;

static TigVideoDirty tig_video_ui_dirty = { true, false, { 0, 0, 0, 0 } };
static TigVideoDirty tig_video_world_dirty = { true, false, { 0, 0, 0, 0 } };

// Frames between full world uploads, a safety net for a change that was not
// reported.
#define TIG_VIDEO_WORLD_FULL_INTERVAL 60

static void tig_video_dirty_add(TigVideoDirty* dirty, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) {
        return;
    }

    if (!dirty->any) {
        dirty->rect.x = x;
        dirty->rect.y = y;
        dirty->rect.w = w;
        dirty->rect.h = h;
        dirty->any = true;
    } else {
        int x2 = SDL_max(dirty->rect.x + dirty->rect.w, x + w);
        int y2 = SDL_max(dirty->rect.y + dirty->rect.h, y + h);
        dirty->rect.x = SDL_min(dirty->rect.x, x);
        dirty->rect.y = SDL_min(dirty->rect.y, y);
        dirty->rect.w = x2 - dirty->rect.x;
        dirty->rect.h = y2 - dirty->rect.y;
    }
}

// Uploads the changed part of `surface` to `texture` and resets `dirty`.
static void tig_video_dirty_upload(TigVideoDirty* dirty, SDL_Texture* texture, SDL_Surface* surface)
{
    SDL_Rect bounds;
    SDL_Rect rect;

    if (dirty->full) {
        SDL_UpdateTexture(texture, NULL, surface->pixels, surface->pitch);
    } else if (dirty->any) {
        bounds.x = 0;
        bounds.y = 0;
        bounds.w = surface->w;
        bounds.h = surface->h;
        if (SDL_GetRectIntersection(&(dirty->rect), &bounds, &rect)) {
            SDL_UpdateTexture(texture,
                &rect,
                (const uint8_t*)surface->pixels + rect.y * surface->pitch + rect.x * SDL_BYTESPERPIXEL(surface->format),
                surface->pitch);
        }
    }

    dirty->full = false;
    dirty->any = false;
}

// Marks `rect` of the world buffer (NULL: all of it) as changed.
void tig_video_world_invalidate(const TigRect* rect)
{
    if (rect == NULL) {
        tig_video_world_dirty.full = true;
    } else {
        tig_video_dirty_add(&tig_video_world_dirty, rect->x, rect->y, rect->width, rect->height);
    }
}

// 0x51F600
int tig_video_blit(TigVideoBuffer* src_video_buffer, TigRect* src_rect, TigRect* dst_rect)
{
    int rc;
    TigRect clamped_dst_rect;
    SDL_Rect native_src_rect;
    SDL_Rect native_dst_rect;

    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    rc = tig_rect_intersection(dst_rect, &stru_610388, &clamped_dst_rect);
    if (rc != TIG_OK) {
        return rc;
    }

    // REMASTER: With an HD interface layer, `dst_rect` is in interface space
    // and is scaled to the surface. A source that already has the scaled size
    // (an HD window buffer) is copied as is, anything else (cursor, movies) is
    // stretched. SDL clips against the surface either way.
    if (tig_video_state.ui_hd_scale > 1) {
        int scale = tig_video_state.ui_hd_scale;

        native_src_rect.x = src_rect->x;
        native_src_rect.y = src_rect->y;
        native_src_rect.w = src_rect->width;
        native_src_rect.h = src_rect->height;

        native_dst_rect.x = dst_rect->x * scale;
        native_dst_rect.y = dst_rect->y * scale;
        native_dst_rect.w = dst_rect->width * scale;
        native_dst_rect.h = dst_rect->height * scale;

        tig_video_dirty_add(&tig_video_ui_dirty, native_dst_rect.x, native_dst_rect.y, native_dst_rect.w, native_dst_rect.h); // REMASTER

        if (native_src_rect.w == native_dst_rect.w && native_src_rect.h == native_dst_rect.h) {
            SDL_BlitSurface(src_video_buffer->surface, &native_src_rect, tig_video_state.surface, &native_dst_rect);
        } else {
            SDL_BlitSurfaceScaled(src_video_buffer->surface, &native_src_rect, tig_video_state.surface, &native_dst_rect, SDL_SCALEMODE_NEAREST);
        }

        return TIG_OK;
    }

    native_src_rect.x = src_rect->x;
    native_src_rect.y = src_rect->y;
    native_src_rect.w = src_rect->width;
    native_src_rect.h = src_rect->height;

    native_dst_rect.x = clamped_dst_rect.x;
    native_dst_rect.y = clamped_dst_rect.y;
    native_dst_rect.w = clamped_dst_rect.width;
    native_dst_rect.h = clamped_dst_rect.height;

    tig_video_dirty_add(&tig_video_ui_dirty, native_dst_rect.x, native_dst_rect.y, native_dst_rect.w, native_dst_rect.h); // REMASTER

    SDL_BlitSurface(src_video_buffer->surface,
        &native_src_rect,
        tig_video_state.surface,
        &native_dst_rect);

    return TIG_OK;
}

// 0x51F7C0
int tig_video_fill(const TigRect* rect, tig_color_t color)
{
    int rc;
    TigRect clamped_rect;
    SDL_Rect native_rect;

    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    rc = tig_rect_intersection(rect != NULL ? rect : &stru_610388,
        &stru_610388,
        &clamped_rect);
    if (rc != TIG_OK) {
        return rc;
    }

    native_rect.x = clamped_rect.x * tig_video_state.ui_hd_scale;
    native_rect.y = clamped_rect.y * tig_video_state.ui_hd_scale;
    native_rect.w = clamped_rect.width * tig_video_state.ui_hd_scale;
    native_rect.h = clamped_rect.height * tig_video_state.ui_hd_scale;

    tig_video_dirty_add(&tig_video_ui_dirty, native_rect.x, native_rect.y, native_rect.w, native_rect.h); // REMASTER

    if (!SDL_FillSurfaceRect(tig_video_state.surface, &native_rect, color)) {
        return TIG_ERR_GENERIC;
    }

    return TIG_OK;
}

// 0x51F8F0
int tig_video_flip(void)
{
    bool draw_world = tig_video_state.layered
        && tig_video_state.world_buffer != NULL
        && tig_video_state.world_visible
        && tig_video_state.world_suppressed == 0;
    float time_sec = (float)SDL_GetTicks() * 0.001f;

    // REMASTER: Smoothly damp isometric camera zoom toward target each frame.
    if (tig_video_state.world_zoom < 1.0f) {
        tig_video_state.world_zoom = 1.0f;
    }
    if (tig_video_state.world_zoom_target < 1.0f) {
        tig_video_state.world_zoom_target = 1.0f;
    }
    {
        Uint64 now_ns = SDL_GetTicksNS();
        float dt = tig_video_state.world_zoom_last_ns != 0
            ? (float)(now_ns - tig_video_state.world_zoom_last_ns) * 1e-9f
            : 0.016f;
        tig_video_state.world_zoom_last_ns = now_ns;
        if (dt > 0.1f) dt = 0.1f;
        if (SDL_fabsf(tig_video_state.world_zoom_target - tig_video_state.world_zoom) > 0.0005f) {
            float alpha = 1.0f - SDL_expf(-14.0f * dt);
            tig_video_state.world_zoom += (tig_video_state.world_zoom_target - tig_video_state.world_zoom) * alpha;
            if (SDL_fabsf(tig_video_state.world_zoom_target - tig_video_state.world_zoom) <= 0.0005f) {
                tig_video_state.world_zoom = tig_video_state.world_zoom_target;
            }
        }
    }

    // REMASTER: Upload only what changed since the last flip.
    tig_video_dirty_upload(&tig_video_ui_dirty, tig_video_state.texture, tig_video_state.surface);

    // REMASTER: Upload the world buffer (or flush the GPU 2x HD world / water mask queue)
    // and run offscreen normal/bloom passes before opening the backbuffer pass.
    if (draw_world) {
        static int frames_since_full;
        SDL_Texture* active_world_tex = tig_video_state.world_texture;

        if (tig_video_world_hd_active()) {
            tig_video_world_hd_flush();
            if (tig_video_state.world_hd
                && tig_video_state.world_hd_tex != NULL
                && tig_video_state.world_hd_has_drawn) {
                active_world_tex = tig_video_state.world_hd_tex;
            }
        }

        if (active_world_tex == tig_video_state.world_texture) {
            // REMASTER: Upload only what changed, and all of it now and then.
            if (++frames_since_full >= TIG_VIDEO_WORLD_FULL_INTERVAL) {
                tig_video_world_dirty.full = true;
            }
            if (tig_video_world_dirty.full) {
                frames_since_full = 0;
            }
            tig_video_dirty_upload(&tig_video_world_dirty,
                tig_video_state.world_texture,
                tig_video_state.world_buffer->surface);
        }

        if (tig_video_state.world_post_state != NULL) {
            if (tig_video_state.relief > 0.0f) {
                tig_video_world_normal_render();
            }
            if (tig_video_state.bloom > 0.0f) {
                tig_video_world_bloom_render(time_sec);
            }
        }
    }

    // REMASTER: Clear to black whatever draw color an earlier pass left set:
    // where neither layer covers the screen (around the 800x600 main menu)
    // the clear color shows.
    SDL_SetRenderDrawColor(tig_video_state.renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(tig_video_state.renderer);

    // REMASTER: Draw the world layer first, stretched to the whole screen
    // from its own resolution (with optional smooth camera zoom), then the interface layer on top.
    if (draw_world) {
        SDL_FRect dst;
        SDL_FRect src_zoom;
        const SDL_FRect* src_ptr = NULL;
        SDL_Texture* active_world_tex = (tig_video_state.world_hd
            && tig_video_state.world_hd_tex != NULL
            && tig_video_state.world_hd_has_drawn)
            ? tig_video_state.world_hd_tex
            : tig_video_state.world_texture;
        float tex_w = (float)((active_world_tex == tig_video_state.world_hd_tex)
            ? tig_video_state.world_hd_w
            : tig_video_state.world_width);
        float tex_h = (float)((active_world_tex == tig_video_state.world_hd_tex)
            ? tig_video_state.world_hd_h
            : tig_video_state.world_height);
        float zoom = tig_video_state.world_zoom;
        if (zoom > 1.0005f) {
            src_zoom.w = tex_w / zoom;
            src_zoom.h = tex_h / zoom;
            src_zoom.x = (tex_w - src_zoom.w) * 0.5f;
            src_zoom.y = (tex_h - src_zoom.h) * 0.5f;
            src_ptr = &src_zoom;
        }

        dst.x = 0.0f;
        dst.y = 0.0f;
        dst.w = (float)tig_video_state.ui_width;
        dst.h = (float)tig_video_state.ui_height;
        if (tig_video_state.world_post_state != NULL) {
            if (active_world_tex == tig_video_state.world_hd_tex) {
                SDL_SetTextureScaleMode(active_world_tex, SDL_SCALEMODE_LINEAR);
            }
            tig_video_world_post_update_uniforms(time_sec);
            SDL_SetGPURenderState(tig_video_state.renderer, tig_video_state.world_post_state);
        } else if (active_world_tex == tig_video_state.world_hd_tex) {
            SDL_SetTextureScaleMode(active_world_tex, SDL_SCALEMODE_LINEAR);
            SDL_SetGPURenderState(tig_video_state.renderer, NULL);
        } else if (tig_video_state.upscale_world_state != NULL) {
            SDL_SetGPURenderState(tig_video_state.renderer, tig_video_state.upscale_world_state);
        }
        SDL_RenderTexture(tig_video_state.renderer, active_world_tex, src_ptr, &dst);
    }

    // REMASTER: Each layer is stretched with its own "smooth" shader state.
    if (tig_video_state.upscale_ui_state != NULL) {
        SDL_SetGPURenderState(tig_video_state.renderer, tig_video_state.upscale_ui_state);
    }
    SDL_RenderTexture(tig_video_state.renderer, tig_video_state.texture, NULL, NULL);
    if (tig_video_state.upscale_ui_state != NULL) {
        SDL_SetGPURenderState(tig_video_state.renderer, NULL);
    }

    if (tig_fade_state.enabled) {
        SDL_BlendMode blend_mode;
        SDL_GetRenderDrawBlendMode(tig_video_state.renderer, &blend_mode);
        SDL_SetRenderDrawBlendMode(tig_video_state.renderer, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
        SDL_SetRenderDrawColor(tig_video_state.renderer,
            tig_fade_state.color.r,
            tig_fade_state.color.g,
            tig_fade_state.color.b,
            tig_fade_state.color.a);
        SDL_RenderFillRect(tig_video_state.renderer, NULL);
        SDL_SetRenderDrawBlendMode(tig_video_state.renderer, blend_mode);
    }

    if (tig_video_show_fps) {
        SDL_SetRenderDrawColor(tig_video_state.renderer, 255, 255, 255, SDL_ALPHA_OPAQUE);
        SDL_RenderDebugTextFormat(tig_video_state.renderer, 0, 0, "%d", tig_video_state.fps);
    }

    // REMASTER: Screenshot of the final picture (after the upscaling shader),
    // requested with `tig_video_capture_request`.
    if (tig_video_capture_path[0] != '\0') {
        SDL_Surface* surface = SDL_RenderReadPixels(tig_video_state.renderer, NULL);
        if (surface != NULL) {
            TigRect rect;

            rect.x = 0;
            rect.y = 0;
            rect.width = surface->w;
            rect.height = surface->h;
            tig_video_buffer_data_to_bmp(surface, &rect, tig_video_capture_path);
            SDL_DestroySurface(surface);
        } else {
            tig_debug_printf("TIG Video: screenshot failed: %s\n", SDL_GetError());
        }
        tig_video_capture_path[0] = '\0';
    }

    SDL_RenderPresent(tig_video_state.renderer);

    return TIG_OK;
}

// 0x51F9E0
int tig_video_screenshot_set_settings(TigVideoScreenshotSettings* settings)
{
    int rc;

    if (tig_video_screenshot_key != -1) {
        rc = tig_message_set_key_handler(NULL, tig_video_screenshot_key);
        if (rc != TIG_OK) {
            return rc;
        }
    }

    tig_video_screenshot_key = settings->key;
    dword_6103A4 = settings->field_4;

    if (tig_video_screenshot_key != -1) {
        rc = tig_message_set_key_handler(tig_video_screenshot_make_internal, tig_video_screenshot_key);
        if (rc != TIG_OK) {
            return rc;
        }
    }

    return TIG_OK;
}

// 0x51FA30
int tig_video_screenshot_make(void)
{
    return tig_video_screenshot_make_internal(tig_video_screenshot_key);
}

// 0x51FAA0
int tig_video_get_palette(unsigned int* colors)
{
    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    memset(colors, 0, sizeof(*colors) * 256);

    return TIG_OK;
}

// 0x51FB10
int tig_video_3d_check_initialized(void)
{
    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    if (!tig_video_3d_initialized) {
        return TIG_ERR_GENERIC;
    }

    return TIG_OK;
}

// 0x51FB30
int tig_video_3d_check_hardware(void)
{
    if (!tig_video_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    if (!tig_video_3d_is_hardware) {
        return TIG_ERR_GENERIC;
    }

    return TIG_OK;
}

// 0x51FB50
int tig_video_3d_begin_scene(void)
{
    if (tig_video_3d_initialized) {
        return TIG_ERR_GENERIC;
    }

    tig_video_3d_scene_started = true;
    return TIG_OK;
}

// 0x51FBA0
int tig_video_3d_end_scene(void)
{
    if (!tig_video_3d_scene_started) {
        return TIG_ERR_GENERIC;
    }

    if (tig_video_3d_initialized) {
        return TIG_ERR_GENERIC;
    }

    tig_video_3d_scene_started = false;
    return TIG_OK;
}

// 0x51FC90
int tig_video_check_gamma_control(void)
{
    return TIG_OK;
}

// NOTE: The original code implements fading using DirectDraw gamma ramp
// adjustments which is not available in SDL3. This implementation achieves
// fading effect by drawing alpha-blended rectangle covering entire window in
// `tig_video_flip`.
//
// This implementation prefers `steps` over `duration` - the decision is based
// on subjective perception of default fade steps (48 steps) vs. default fade
// duration (2 seconds) on a target 60 fps monitor. The steps approach takes
// about 800 ms which is perfectly fine.
//
// 0x51FCA0
int tig_video_fade(tig_color_t color, int steps, float duration, TigFadeFlags flags)
{
    int step;

    (void)duration;

    if ((flags & TIG_FADE_IN) == 0) {
        // Enable faded state.
        tig_fade_state.enabled = true;
        tig_fade_state.color.r = (Uint8)tig_color_get_red(color);
        tig_fade_state.color.g = (Uint8)tig_color_get_green(color);
        tig_fade_state.color.b = (Uint8)tig_color_get_blue(color);
    }

    if ((flags & TIG_FADE_IN) != 0) {
        // Fade in by gradually reducing alpha from 255 (fully opaque) to 0
        // (completely transparent).
        for (step = 0; step < steps; step++) {
            tig_fade_state.color.a = (Uint8)(255 - step * 255 / steps);
            tig_video_flip();
        }
    } else {
        // Fade out by gradually increasing alpha from 0 (completely
        // transparent) to 255 (fully opaque).
        for (step = 0; step < steps; step++) {
            tig_fade_state.color.a = (Uint8)(step * 255 / steps);
            tig_video_flip();
        }
    }

    if ((flags & TIG_FADE_IN) != 0) {
        // Disable faded state.
        tig_fade_state.enabled = false;
    }

    return TIG_OK;
}

// 0x51FFE0
int tig_video_set_gamma(float gamma)
{
    if (gamma == tig_video_gamma) {
        return TIG_OK;
    }

    if (gamma < 0.0 || gamma >= 2.0) {
        return TIG_ERR_INVALID_PARAM;
    }

    tig_video_gamma = gamma;
    tig_video_fade(0, 0, 0.0, 1);

    return TIG_OK;
}

// 0x5200F0
int tig_video_buffer_create(TigVideoBufferCreateInfo* vb_create_info, TigVideoBuffer** video_buffer_ptr)
{
    TigVideoBuffer* video_buffer;
    int texture_width;
    int texture_height;

    video_buffer = (TigVideoBuffer*)MALLOC(sizeof(*video_buffer));
    memset(video_buffer, 0, sizeof(*video_buffer));
    *video_buffer_ptr = video_buffer;

    texture_width = vb_create_info->width;
    texture_height = vb_create_info->height;

    video_buffer->surface = SDL_CreateSurface(texture_width, texture_height, SDL_PIXELFORMAT_XRGB8888);
    if (video_buffer->surface == NULL) {
        return TIG_ERR_OUT_OF_MEMORY;
    }

    video_buffer->flags |= TIG_VIDEO_BUFFER_SYSTEM_MEMORY;

    if ((vb_create_info->flags & TIG_VIDEO_BUFFER_CREATE_COLOR_KEY) != 0) {
        video_buffer->flags |= TIG_VIDEO_BUFFER_COLOR_KEY;
        tig_video_buffer_set_color_key(*video_buffer_ptr, vb_create_info->color_key);
    }

    video_buffer->frame.x = 0;
    video_buffer->frame.y = 0;
    video_buffer->frame.width = vb_create_info->width;
    video_buffer->frame.height = vb_create_info->height;
    video_buffer->texture_width = texture_width;
    video_buffer->texture_height = texture_height;
    video_buffer->background_color = vb_create_info->background_color;

    if ((video_buffer->flags & TIG_VIDEO_BUFFER_TEXTURE) == 0) {
        SDL_FillSurfaceRect(video_buffer->surface, NULL, vb_create_info->background_color);
    }

    video_buffer->lock_count = 0;

    return TIG_OK;
}

// 0x520390
int tig_video_buffer_destroy(TigVideoBuffer* video_buffer)
{
    if (video_buffer == NULL) {
        return TIG_ERR_GENERIC;
    }

    SDL_DestroySurface(video_buffer->surface);
    FREE(video_buffer);

    return TIG_OK;
}

// 0x5203E0
int tig_video_buffer_data(TigVideoBuffer* video_buffer, TigVideoBufferData* video_buffer_data)
{
    if (video_buffer == NULL) {
        return TIG_ERR_GENERIC;
    }

    video_buffer_data->flags = video_buffer->flags;
    video_buffer_data->width = video_buffer->frame.width;
    video_buffer_data->height = video_buffer->frame.height;

    if ((video_buffer->flags & TIG_VIDEO_BUFFER_LOCKED) != 0) {
        video_buffer_data->pitch = video_buffer->surface->pitch;
    } else {
        video_buffer_data->pitch = 0;
    }

    video_buffer_data->background_color = video_buffer->background_color;
    video_buffer_data->color_key = video_buffer->color_key;
    video_buffer_data->bpp = tig_video_bpp;

    if ((video_buffer->flags & TIG_VIDEO_BUFFER_LOCKED) != 0) {
        video_buffer_data->pixels = video_buffer->surface->pixels;
    } else {
        video_buffer_data->pixels = NULL;
    }

    return TIG_OK;
}

// 0x520450
int tig_video_buffer_set_color_key(TigVideoBuffer* video_buffer, int color_key)
{
    if ((video_buffer->flags & TIG_VIDEO_BUFFER_COLOR_KEY) == 0) {
        return TIG_ERR_GENERIC;
    }

    if (!SDL_SetSurfaceColorKey(video_buffer->surface, true, color_key)) {
        return TIG_ERR_GENERIC;
    }

    video_buffer->color_key = color_key;

    return TIG_OK;
}

// 0x5204B0
int tig_video_buffer_lock(TigVideoBuffer* video_buffer)
{
    if (video_buffer->lock_count == 0) {
        if (!SDL_LockSurface(video_buffer->surface)) {
            return TIG_ERR_DIRECTX;
        }

        video_buffer->flags |= TIG_VIDEO_BUFFER_LOCKED;
    }

    video_buffer->lock_count++;

    return TIG_OK;
}

// 0x520500
int tig_video_buffer_unlock(TigVideoBuffer* video_buffer)
{
    if (video_buffer->lock_count == 1) {
        SDL_UnlockSurface(video_buffer->surface);
        video_buffer->flags &= ~TIG_VIDEO_BUFFER_LOCKED;
    }

    video_buffer->lock_count--;

    return TIG_OK;
}

// 0x520540
int tig_video_buffer_outline(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t color)
{
    TigRect line;
    int rc;

    line.x = rect->x;
    line.y = rect->y;
    line.width = rect->width;
    line.height = 1;
    rc = tig_video_buffer_fill(video_buffer, &line, color);
    if (rc != TIG_OK) {
        return rc;
    }

    line.x = rect->x;
    line.y = rect->y;
    line.width = 1;
    line.height = rect->height;
    rc = tig_video_buffer_fill(video_buffer, &line, color);
    if (rc != TIG_OK) {
        return rc;
    }

    line.x = rect->x + rect->width - 1;
    line.y = rect->y;
    line.width = 1;
    line.height = rect->height;
    rc = tig_video_buffer_fill(video_buffer, &line, color);
    if (rc != TIG_OK) {
        return rc;
    }

    line.x = rect->x;
    line.y = rect->y + rect->height - 1;
    line.width = rect->width;
    line.height = 1;
    rc = tig_video_buffer_fill(video_buffer, &line, color);
    if (rc != TIG_OK) {
        return rc;
    }

    return TIG_OK;
}

// 0x520630
int tig_video_buffer_fill(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t color)
{
    SDL_Rect native_rect;

    if (rect != NULL) {
        native_rect.x = rect->x;
        native_rect.y = rect->y;
        native_rect.w = rect->width;
        native_rect.h = rect->height;
    }

    if (!SDL_FillSurfaceRect(video_buffer->surface, rect != NULL ? &native_rect : NULL, color)) {
        return TIG_ERR_GENERIC;
    }

    return TIG_OK;
}

// 0x520660
int tig_video_buffer_line(TigVideoBuffer* video_buffer, TigLine* line, TigRect* a3, tig_color_t color)
{
    int pattern = 0;
    bool reversed;
    TigDrawLineModeInfo mode_info;
    TigDrawLineStyleInfo style_info;
    int dx;
    int dy;
    int step_x;
    int step_y;
    int error;
    int error_y;
    int error_x;
    int x1;
    int y1;
    int x2;
    int y2;
    int x;
    int y;

    (void)a3;

    if (tig_video_buffer_lock(video_buffer) != TIG_OK) {
        return TIG_ERR_DIRECTX;
    }

    if (line->y2 <= line->y1) {
        if (line->y2 < line->y1) {
            reversed = true;
        } else {
            reversed = line->x1 >= line->x2;
        }
    } else {
        reversed = false;
    }

    tig_draw_get_line_mode(&mode_info);
    tig_draw_get_line_style(&style_info);

    dx = abs(line->x2 - line->x1);
    dy = abs(line->y2 - line->y1);

    if (reversed) {
        if (dx < dy) {
            error_y = 2 * dx;
            error = 2 * dx - dy;
            error_x = 2 * (dx - dy);
        } else {
            error_y = 2 * dy;
            error = 2 * dy - dx;
            error_x = 2 * (dy - dx);
        }

        x1 = line->x2;
        y1 = line->y2;
        x2 = line->x1;
        y2 = line->y1;

        if (line->x1 < line->x2) {
            step_x = -1;
        } else if (line->x1 > line->x2) {
            step_x = 1;
        } else {
            step_x = 0;
        }
    } else {
        if (dx < dy) {
            error_y = 2 * dx;
            error = 2 * dx - dy;
            error_x = 2 * (dx - dy);
        } else {
            error_y = 2 * dy;
            error = 2 * dy - dx;
            error_x = 2 * (dy - dx);
        }

        x1 = line->x1;
        y1 = line->y1;
        x2 = line->x2;
        y2 = line->y2;

        if (line->x1 < line->x2) {
            step_x = 1;
        } else if (line->x1 > line->x2) {
            step_x = -1;
        } else {
            step_x = 0;
        }
    }

    switch (tig_video_bpp) {
    case 32:
        if (1) {
            uint32_t* dst = (uint32_t*)video_buffer->surface->pixels + (video_buffer->surface->pitch / 4) * y1 + x1;
            *dst = color;

            if (dx < dy) {
                y = y1;
                while (y != y2) {
                    if (error > 0) {
                        error += error_x;
                        y++;
                        dst += video_buffer->surface->pitch / 4 + step_x;
                    } else {
                        error += error_y;
                        y++;
                        dst += video_buffer->surface->pitch / 4;
                    }

                    switch (style_info.style) {
                    case TIG_LINE_STYLE_SOLID:
                        *dst = color;
                        break;
                    case TIG_LINE_STYLE_DOTTED:
                        if ((pattern & 1) != 0) {
                            *dst = color;
                        }
                        ++pattern;
                        break;
                    case TIG_LINE_STYLE_DASHED:
                        if (pattern < 3) {
                            *dst = color;
                        }
                        ++pattern;
                        if (pattern > 5) {
                            pattern = 0;
                        }
                        break;
                    }
                }
            } else {
                if (line->y1 == line->y2) {
                    step_y = step_x;
                } else {
                    step_y = step_x + video_buffer->surface->pitch / 4;
                }

                x = x1;
                while (x != x2) {
                    x += step_x;
                    if (error > 0) {
                        error += error_x;
                        dst += step_y;
                    } else {
                        error += error_y;
                        dst += step_x;
                    }

                    switch (style_info.style) {
                    case TIG_LINE_STYLE_SOLID:
                        *dst = (uint32_t)color;
                        break;
                    case TIG_LINE_STYLE_DOTTED:
                        if ((pattern & 1) != 0) {
                            *dst = (uint32_t)color;
                        }
                        ++pattern;
                        break;
                    case TIG_LINE_STYLE_DASHED:
                        if (pattern < 3) {
                            *dst = (uint32_t)color;
                        }
                        ++pattern;
                        if (pattern > 5) {
                            pattern = 0;
                        }
                        break;
                    }
                }
            }
        }
        break;
    }

    if (tig_video_buffer_unlock(video_buffer) != TIG_OK) {
        return TIG_ERR_GENERIC;
    }

    return TIG_OK;
}

// 0x520FB0
int sub_520FB0(TigVideoBuffer* video_buffer, unsigned int flags)
{
    TigVideoBufferData data;

    if (flags == 0) {
        return TIG_OK;
    }

    if (!tig_video_3d_initialized) {
        return TIG_ERR_GENERIC;
    }

    if (tig_video_buffer_data(video_buffer, &data) != TIG_OK) {
        return TIG_ERR_GENERIC;
    }

    if ((data.flags & TIG_VIDEO_BUFFER_RENDER_TARGET) == 0) {
        return TIG_ERR_GENERIC;
    }

    return TIG_OK;
}

// 0x521000
int tig_video_buffer_blit(TigVideoBufferBlitInfo* blit_info)
{
    bool stretched;
    float width_ratio;
    float height_ratio;
    TigRect bounds;
    TigRect blit_src_rect;
    TigRect blit_dst_rect;
    TigRect tmp_rect;
    SDL_Rect native_src_rect;
    SDL_Rect native_dst_rect;
    int rc;

    if (blit_info->src_rect->width == blit_info->dst_rect->width
        && blit_info->src_rect->height == blit_info->dst_rect->height) {
        stretched = false;

        // NOTE: Original code does not initialize these values, but we have
        // to keep compiler happy.
        width_ratio = 1;
        height_ratio = 1;
    } else {
        stretched = true;
        width_ratio = (float)blit_info->src_rect->width / (float)blit_info->dst_rect->width;
        height_ratio = (float)blit_info->src_rect->height / (float)blit_info->dst_rect->height;
    }

    bounds.x = 0;
    bounds.y = 0;
    bounds.width = blit_info->src_video_buffer->frame.width;
    bounds.height = blit_info->src_video_buffer->frame.height;

    rc = tig_rect_intersection(blit_info->src_rect,
        &bounds,
        &blit_src_rect);
    if (rc != TIG_OK) {
        return TIG_OK;
    }

    tmp_rect = *blit_info->dst_rect;

    if (stretched) {
        tmp_rect.x += (int)((float)(blit_src_rect.x - blit_info->src_rect->x) / width_ratio);
        tmp_rect.y += (int)((float)(blit_src_rect.y - blit_info->src_rect->y) / height_ratio);
        tmp_rect.width -= (int)((float)(blit_info->src_rect->width - blit_src_rect.width) / width_ratio);
        tmp_rect.height -= (int)((float)(blit_info->src_rect->height - blit_src_rect.height) / height_ratio);
    } else {
        tmp_rect.x += blit_src_rect.x - blit_info->src_rect->x;
        tmp_rect.y += blit_src_rect.y - blit_info->src_rect->y;
        tmp_rect.width -= blit_info->src_rect->width - blit_src_rect.width;
        tmp_rect.height -= blit_info->src_rect->height - blit_src_rect.height;
    }

    bounds.x = 0;
    bounds.y = 0;
    bounds.width = blit_info->dst_video_buffer->frame.width;
    bounds.height = blit_info->dst_video_buffer->frame.height;

    rc = tig_rect_intersection(&tmp_rect,
        &bounds,
        &blit_dst_rect);
    if (rc != TIG_OK) {
        return TIG_OK;
    }

    if (stretched) {
        blit_src_rect.x += (int)((float)(blit_dst_rect.x - tmp_rect.x) / width_ratio);
        blit_src_rect.y += (int)((float)(blit_dst_rect.y - tmp_rect.y) / height_ratio);
        blit_src_rect.width -= (int)((float)(tmp_rect.width - blit_dst_rect.width) / width_ratio);
        blit_src_rect.height -= (int)((float)(tmp_rect.height - blit_dst_rect.height) / height_ratio);
    } else {
        blit_src_rect.x += blit_dst_rect.x - tmp_rect.x;
        blit_src_rect.y += blit_dst_rect.y - tmp_rect.y;
        blit_src_rect.width -= tmp_rect.width - blit_dst_rect.width;
        blit_src_rect.height -= tmp_rect.height - blit_dst_rect.height;
    }

    native_src_rect.x = blit_src_rect.x;
    native_src_rect.y = blit_src_rect.y;
    native_src_rect.w = blit_src_rect.width;
    native_src_rect.h = blit_src_rect.height;

    native_dst_rect.x = blit_dst_rect.x;
    native_dst_rect.y = blit_dst_rect.y;
    native_dst_rect.w = blit_dst_rect.width;
    native_dst_rect.h = blit_dst_rect.height;

    if ((blit_info->flags & TIG_VIDEO_BUFFER_BLIT_BLEND_COLOR_LERP) != 0) {
        // 0x5221A2
        // The algorithm is adopted from `TIG_ART_BLT_BLEND_COLOR_LERP` blitter.
        // It is used to blit townmap tiles with partially obscured edges. These
        // tiles are loaded from a bunch of .bmp files, so it bypass art system
        // entirely.
        int tl_r = tig_color_get_red(blit_info->lerp_colors[0]);
        int tl_g = tig_color_get_green(blit_info->lerp_colors[0]);
        int tl_b = tig_color_get_blue(blit_info->lerp_colors[0]);

        int tr_r = tig_color_get_red(blit_info->lerp_colors[1]);
        int tr_g = tig_color_get_green(blit_info->lerp_colors[1]);
        int tr_b = tig_color_get_blue(blit_info->lerp_colors[1]);

        int br_r = tig_color_get_red(blit_info->lerp_colors[2]);
        int br_g = tig_color_get_green(blit_info->lerp_colors[2]);
        int br_b = tig_color_get_blue(blit_info->lerp_colors[2]);

        int bl_r = tig_color_get_red(blit_info->lerp_colors[3]);
        int bl_g = tig_color_get_green(blit_info->lerp_colors[3]);
        int bl_b = tig_color_get_blue(blit_info->lerp_colors[3]);

        float vert_start_step_r = (float)(bl_r - tl_r) / blit_info->lerp_rect->height;
        float vert_start_r = vert_start_step_r * (blit_src_rect.y - blit_info->lerp_rect->y) + tl_r;
        float vert_end_step_r = (float)(br_r - tr_r) / blit_info->lerp_rect->height;
        float vert_end_r = vert_end_step_r * (blit_src_rect.y - blit_info->lerp_rect->y) + tr_r;

        float vert_start_step_g = (float)(bl_g - tl_g) / blit_info->lerp_rect->height;
        float vert_start_g = vert_start_step_g * (blit_src_rect.y - blit_info->lerp_rect->y) + tl_g;
        float vert_end_step_g = (float)(br_g - tr_g) / blit_info->lerp_rect->height;
        float vert_end_g = vert_end_step_g * (blit_src_rect.y - blit_info->lerp_rect->y) + tr_g;

        float vert_start_step_b = (float)(bl_b - tl_b) / blit_info->lerp_rect->height;
        float vert_start_b = vert_start_step_b * (blit_src_rect.y - blit_info->lerp_rect->y) + tl_b;
        float vert_end_step_b = (float)(br_b - tr_b) / blit_info->lerp_rect->height;
        float vert_end_b = vert_end_step_b * (blit_src_rect.y - blit_info->lerp_rect->y) + tr_b;

        int x;
        int y;

        uint32_t* src = (uint32_t*)((uint8_t*)blit_info->src_video_buffer->surface->pixels
            + blit_info->src_video_buffer->surface->pitch * blit_src_rect.y
            + 4 * blit_src_rect.x);
        uint32_t* dst = (uint32_t*)((uint8_t*)blit_info->dst_video_buffer->surface->pixels
            + blit_info->dst_video_buffer->surface->pitch * blit_dst_rect.y
            + 4 * blit_dst_rect.x);

        for (y = 0; y < blit_dst_rect.height; ++y) {
            float hor_step_r = (vert_end_r - vert_start_r) / blit_info->lerp_rect->width;
            float hor_step_g = (vert_end_g - vert_start_g) / blit_info->lerp_rect->width;
            float hor_step_b = (vert_end_b - vert_start_b) / blit_info->lerp_rect->width;

            float r = vert_start_r + hor_step_r * (blit_src_rect.x - blit_info->lerp_rect->x);
            float g = vert_start_g + hor_step_g * (blit_src_rect.x - blit_info->lerp_rect->x);
            float b = vert_start_b + hor_step_b * (blit_src_rect.x - blit_info->lerp_rect->x);

            for (x = 0; x < blit_dst_rect.width; ++x) {
                if ((blit_info->src_video_buffer->flags & TIG_VIDEO_BUFFER_COLOR_KEY) == 0
                    || *src != blit_info->src_video_buffer->color_key) {
                    *dst = tig_color_mul(*src, tig_color_make((uint8_t)r, (uint8_t)g, (uint8_t)b));
                }

                r += hor_step_r;
                g += hor_step_g;
                b += hor_step_b;

                src++;
                dst++;
            }

            vert_start_r += vert_start_step_r;
            vert_end_r += vert_end_step_r;

            vert_start_g += vert_start_step_g;
            vert_end_g += vert_end_step_g;

            vert_start_b += vert_start_step_b;
            vert_end_b += vert_end_step_b;

            src = (uint32_t*)((uint8_t*)src + blit_info->src_video_buffer->surface->pitch - 4 * blit_src_rect.width);
            dst = (uint32_t*)((uint8_t*)dst + blit_info->dst_video_buffer->surface->pitch - 4 * blit_dst_rect.width);
        }

        return TIG_OK;
    }

    if (stretched) {
        SDL_ScaleMode scale_mode = (blit_info->flags & TIG_VIDEO_BUFFER_BLIT_SCALE_LINEAR)
            ? SDL_SCALEMODE_LINEAR
            : SDL_SCALEMODE_NEAREST;

        if (!SDL_BlitSurfaceScaled(blit_info->src_video_buffer->surface, &native_src_rect, blit_info->dst_video_buffer->surface, &native_dst_rect, scale_mode)) {
            return TIG_ERR_GENERIC;
        }
    } else {
        if (!SDL_BlitSurface(blit_info->src_video_buffer->surface, &native_src_rect, blit_info->dst_video_buffer->surface, &native_dst_rect)) {
            return TIG_ERR_GENERIC;
        }
    }

    return TIG_OK;
}

// 0x522F30
int tig_video_buffer_get_pixel_color(TigVideoBuffer* video_buffer, int x, int y, unsigned int* color)
{
    int index;
    int rc;

    if (x < video_buffer->frame.x
        || y < video_buffer->frame.y
        || x >= video_buffer->frame.x + video_buffer->frame.width
        || y >= video_buffer->frame.y + video_buffer->frame.height) {
        return TIG_ERR_INVALID_PARAM;
    }

    rc = tig_video_buffer_lock(video_buffer);
    if (rc != TIG_OK) {
        return rc;
    }

    switch (tig_video_bpp) {
    case 32:
        index = y * video_buffer->surface->pitch + 4 * x;
        *color = *(uint32_t*)((uint8_t*)video_buffer->surface->pixels + index);
        break;
    }

    tig_video_buffer_unlock(video_buffer);

    return TIG_OK;
}

// 0x523120
int tig_video_buffer_tint(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t tint_color, TigVideoBufferTintMode mode)
{
    int rc;
    TigRect frame;
    int x;
    int y;

    if (mode >= TIG_VIDEO_BUFFER_TINT_MODE_COUNT) {
        return TIG_ERR_INVALID_PARAM;
    }

    if (tint_color == tig_color_make(0, 0, 0)
        && mode != TIG_VIDEO_BUFFER_TINT_MODE_GRAYSCALE) {
        return TIG_OK;
    }

    rc = tig_rect_intersection(rect, &(video_buffer->frame), &frame);
    if (rc != TIG_OK) {
        return rc;
    }

    rc = tig_video_buffer_lock(video_buffer);
    if (rc != TIG_OK) {
        return rc;
    }

    for (y = 0; y < frame.height; ++y) {
        switch (tig_video_bpp) {
        case 32:
            if (1) {
                uint32_t* dst = (uint32_t*)video_buffer->surface->pixels + (video_buffer->surface->pitch / 4) * (y + frame.y) + frame.x;
                uint32_t src_color;

                switch (mode) {
                case TIG_VIDEO_BUFFER_TINT_MODE_ADD:
                    for (x = 0; x < frame.width; ++x) {
                        src_color = *dst;
                        *dst++ = tig_color_add(tint_color, src_color);
                    }
                    break;
                case TIG_VIDEO_BUFFER_TINT_MODE_SUB:
                    for (x = 0; x < frame.width; ++x) {
                        src_color = *dst;
                        *dst++ = tig_color_sub(tint_color, src_color);
                    }
                    break;
                case TIG_VIDEO_BUFFER_TINT_MODE_MUL:
                    for (x = 0; x < frame.width; ++x) {
                        src_color = *dst;
                        *dst++ = tig_color_mul(tint_color, src_color);
                    }
                    break;
                case TIG_VIDEO_BUFFER_TINT_MODE_GRAYSCALE:
                    for (x = 0; x < frame.width; ++x) {
                        src_color = *dst;
                        *dst++ = tig_color_rgb_to_grayscale(src_color);
                    }
                    break;
                default:
                    // Should be unreachable.
                    abort();
                }
            }
            break;
        }
    }

    tig_video_buffer_unlock(video_buffer);
    return TIG_OK;
}

// 0x523930
int tig_video_buffer_save_to_bmp(TigVideoBufferSaveToBmpInfo* save_info)
{
    int rc;
    TigRect rect;

    if (save_info->rect != NULL) {
        rect = *save_info->rect;
    } else {
        rect.x = 0;
        rect.y = 0;
        rect.width = save_info->video_buffer->surface->w;
        rect.height = save_info->video_buffer->surface->h;
    }

    rc = tig_video_buffer_data_to_bmp(save_info->video_buffer->surface,
        &rect,
        save_info->path);

    return rc;
}

// 0x5239D0
int tig_video_buffer_load_from_bmp(const char* filename, TigVideoBuffer** video_buffer_ptr, unsigned int flags)
{
    SDL_IOStream* io;
    SDL_Surface* surface;
    SDL_Rect blit_rect;
    TigVideoBufferCreateInfo vb_create_info;
    int rc;

    io = tig_file_io_open(filename, "rb");
    if (io == NULL) {
        return TIG_ERR_IO;
    }

    surface = SDL_LoadBMP_IO(io, true);
    if (surface == NULL) {
        return TIG_ERR_IO;
    }

    if ((flags & 0x1) != 0) {
        vb_create_info.flags = TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY;
        vb_create_info.width = surface->w;
        vb_create_info.height = surface->h;
        vb_create_info.color_key = 0;
        vb_create_info.background_color = 0;

        rc = tig_video_buffer_create(&vb_create_info, video_buffer_ptr);
        if (rc != TIG_OK) {
            SDL_DestroySurface(surface);

            return rc;
        }
    }

    if ((*video_buffer_ptr)->surface->w < surface->w || (*video_buffer_ptr)->surface->h < surface->h) {
        if ((flags & 0x1) != 0) {
            tig_video_buffer_destroy(*video_buffer_ptr);
        }

        SDL_DestroySurface(surface);

        return TIG_ERR_INVALID_PARAM;
    }

    blit_rect.x = 0;
    blit_rect.y = 0;
    blit_rect.w = surface->w;
    blit_rect.h = surface->h;

    if (!SDL_BlitSurface(surface, &blit_rect, (*video_buffer_ptr)->surface, &blit_rect)) {
        if ((flags & 0x1) != 0) {
            tig_video_buffer_destroy(*video_buffer_ptr);
        }

        SDL_DestroySurface(surface);

        return TIG_ERR_GENERIC;
    }

    SDL_DestroySurface(surface);

    return TIG_OK;
}

// 0x524080
bool tig_video_window_create(TigInitInfo* init_info)
{
    const char* name = (init_info->flags & TIG_INITIALIZE_SET_WINDOW_NAME) != 0
        ? init_info->window_name
        : "TIG";

    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if ((init_info->flags & TIG_INITIALIZE_WINDOWED) == 0) {
        flags |= SDL_WINDOW_FULLSCREEN;
    }

    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());

    // REMASTER: With layered rendering the window keeps the size of the world
    // view (as before); the interface space is smaller, i.e. magnified more.
    bool layered = init_info->world_width > 0 && init_info->world_height > 0;

    // REMASTER: HD interface layer (see `TigInitInfo::ui_hd`).
    tig_video_state.ui_hd_scale = layered && init_info->ui_hd ? 2 : 1;

    int base_width = layered ? init_info->world_width : init_info->width;
    int base_height = layered ? init_info->world_height : init_info->height;

    int window_width = (int)(base_width * scale);
    int window_height = (int)(base_height * scale);

#if SDL_PLATFORM_ANDROID || SDL_PLATFORM_IOS
    SDL_Rect display_bounds;
    SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &display_bounds);

    // Calculate the view size in logical pixels. Android reports display bounds
    // in physical pixels and provides the appropriate scale, while in iOS
    // display bounds are already in logical pixels with a scale of 1.0.
    init_info->width = (int)((float)display_bounds.w / scale + 0.5f);
    init_info->height = (int)((float)display_bounds.h / scale + 0.5f);

    const int min_height = 600;
    if (init_info->height < min_height) {
        // The logical resolution is too small to accommodate the base graphic.
        // This likely means we're on a mobile phone, where the height is
        // usually between 350 and 450 logical pixels.
        float width_scale = (float)min_height / (float)init_info->height;
        init_info->width = (int)((float)init_info->width * width_scale + 0.5f);
        init_info->height = min_height;
    }

    window_width = display_bounds.w;
    window_height = display_bounds.h;
    flags |= SDL_WINDOW_FULLSCREEN;
#endif

// We're using streaming texture which is extremely slow in Metal.
#if SDL_PLATFORM_MACOS
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl,metal");
#elif SDL_PLATFORM_IOS
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2,metal");
#endif

    // REMASTER: The "smooth" filter needs the GPU renderer (custom shaders),
    // on Direct3D 12 because the shader is shipped as DXIL. Fall back to the
    // default renderer (and the "sharp" filter) when it is not available.
    SDL_Window* window = SDL_CreateWindow(name, window_width, window_height, flags);
    SDL_Renderer* renderer = NULL;
    if (window == NULL) {
        return false;
    }

    tig_video_state.upscale_filter = 0;
#if SDL_PLATFORM_WINDOWS
    if (layered && init_info->upscale_filter == 1) {
        SDL_SetHint(SDL_HINT_GPU_DRIVER, "direct3d12");
        renderer = SDL_CreateRenderer(window, SDL_GPU_RENDERER);
        if (renderer != NULL) {
            tig_video_state.upscale_filter = 1;
        } else {
            tig_debug_printf("TIG Video: GPU renderer unavailable (%s), using sharp filter\n", SDL_GetError());
        }
    }
#endif

    if (renderer == NULL) {
        renderer = SDL_CreateRenderer(window, NULL);
        if (renderer == NULL) {
            SDL_DestroyWindow(window);
            return false;
        }
    }

    SDL_PropertiesID renderer_props = SDL_GetRendererProperties(renderer);
    const char* driver_name = SDL_GetStringProperty(renderer_props, SDL_PROP_RENDERER_NAME_STRING, "");
    tig_debug_printf("TIG Video: Using '%s' driver\n", driver_name);

    if ((init_info->flags & TIG_INITIALIZE_POSITIONED) != 0) {
        SDL_SetWindowPosition(window, init_info->x, init_info->y);
    }

    if (!SDL_SetRenderVSync(renderer, 1)) {
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        return false;
    }

    // REMASTER: Derive the interface space from the real output size, so the
    // interface is magnified exactly `ui_scale` times on screen. It keeps the
    // world's aspect ratio (both layers are letterboxed the same way) and never
    // drops below the 800x600 the interface art needs.
    if (layered && init_info->ui_scale != 0.0f) {
        int output_width;
        int output_height;
        int ui_width;
        int ui_height;

        if (!SDL_GetRenderOutputSize(renderer, &output_width, &output_height)
            || output_height <= 0) {
            output_width = window_width;
            output_height = window_height;
        }

        // The letterboxed picture height when the output is wider/narrower
        // than the world's aspect ratio.
        if ((int64_t)output_width * init_info->world_height < (int64_t)output_height * init_info->world_width) {
            output_height = (int)((int64_t)output_width * init_info->world_height / init_info->world_width);
        }

        if (init_info->ui_scale > 0.0f) {
            ui_height = (int)((float)output_height / init_info->ui_scale + 0.5f);
        } else {
            ui_height = 600;
        }

        if (ui_height < 600) {
            ui_height = 600;
        }

        ui_width = (int)(((int64_t)ui_height * init_info->world_width + init_info->world_height / 2) / init_info->world_height);
        if (ui_width < 800) {
            ui_width = 800;
            ui_height = (int)((800 * (int64_t)init_info->world_height + init_info->world_width / 2) / init_info->world_width);
        }

        tig_debug_printf("TIG Video: output %dx%d, world %dx%d, interface %dx%d\n",
            output_width,
            output_height,
            init_info->world_width,
            init_info->world_height,
            ui_width,
            ui_height);

        init_info->width = ui_width;
        init_info->height = ui_height;
    }

    if (!SDL_SetRenderLogicalPresentation(renderer, init_info->width, init_info->height, SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        return false;
    }

    // REMASTER: In layered mode the interface layer needs alpha so the world
    // shows through wherever no interface window is drawn.
    SDL_Texture* texture = SDL_CreateTexture(renderer,
        layered ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_XRGB8888,
        SDL_TEXTUREACCESS_STREAMING,
        init_info->width * tig_video_state.ui_hd_scale,
        init_info->height * tig_video_state.ui_hd_scale);
    if (texture == NULL) {
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        return false;
    }

    // REMASTER: The game image is usually stretched by a non-integer factor
    // (e.g. 1280x720 on a 1920x1080 screen is 1.5x). The default linear filter
    // blurs the small bitmap fonts; pixel-art scaling keeps pixels sharp while
    // smoothing only their edges, so text stays crisp at any factor.
    if (!SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_PIXELART)) {
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    }

    if (layered) {
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);

        SDL_Texture* world_texture = SDL_CreateTexture(renderer,
            SDL_PIXELFORMAT_XRGB8888,
            SDL_TEXTUREACCESS_STREAMING,
            init_info->world_width,
            init_info->world_height);
        if (world_texture == NULL) {
            SDL_DestroyTexture(texture);
            SDL_DestroyRenderer(renderer);
            SDL_DestroyWindow(window);
            return false;
        }

        if (!SDL_SetTextureScaleMode(world_texture, SDL_SCALEMODE_PIXELART)) {
            SDL_SetTextureScaleMode(world_texture, SDL_SCALEMODE_LINEAR);
        }

        tig_video_state.layered = true;
        tig_video_state.ui_width = init_info->width;
        tig_video_state.ui_height = init_info->height;
        tig_video_state.world_width = init_info->world_width;
        tig_video_state.world_height = init_info->world_height;
        tig_video_state.world_texture = world_texture;
        tig_video_state.world_buffer = NULL;
        tig_video_state.world_visible = false;
        tig_video_state.world_suppressed = 0;

        // REMASTER: Set up the "smooth" upscaling shader for both layers.
        if (tig_video_state.upscale_filter == 1) {
            if (tig_video_upscale_init(renderer, texture, world_texture, init_info)) {
                tig_debug_printf("TIG Video: smooth upscaling filter enabled\n");
            } else {
                tig_debug_printf("TIG Video: smooth upscaling filter unavailable (%s), using sharp filter\n", SDL_GetError());
                tig_video_state.upscale_filter = 0;
            }
        }
    }

    SDL_PropertiesID texture_props = SDL_GetTextureProperties(texture);
    SDL_PixelFormat format = (SDL_PixelFormat)SDL_GetNumberProperty(texture_props, SDL_PROP_TEXTURE_FORMAT_NUMBER, 0);

    SDL_Surface* surface = SDL_CreateSurface(init_info->width * tig_video_state.ui_hd_scale,
        init_info->height * tig_video_state.ui_hd_scale,
        format);
    if (surface == NULL) {
        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        return false;
    }

    tig_video_state.window = window;
    tig_video_state.renderer = renderer;
    tig_video_state.texture = texture;
    tig_video_state.surface = surface;

    // REMASTER: New textures, upload everything on the next flip.
    tig_video_ui_dirty.full = true;
    tig_video_world_dirty.full = true;

    stru_610388.x = 0;
    stru_610388.y = 0;
    stru_610388.width = init_info->width;
    stru_610388.height = init_info->height;

    return true;
}

// 0x5242F0
void tig_video_window_destroy(void)
{
    if (tig_video_state.surface != NULL) {
        SDL_DestroySurface(tig_video_state.surface);
        tig_video_state.surface = NULL;
    }

    if (tig_video_state.texture != NULL) {
        SDL_DestroyTexture(tig_video_state.texture);
        tig_video_state.texture = NULL;
    }

    tig_video_upscale_exit();
    tig_video_state.upscale_filter = 0;

    if (tig_video_state.world_texture != NULL) {
        SDL_DestroyTexture(tig_video_state.world_texture);
        tig_video_state.world_texture = NULL;
    }
    tig_video_state.layered = false;
    tig_video_state.world_buffer = NULL;

    if (tig_video_state.renderer != NULL) {
        SDL_DestroyRenderer(tig_video_state.renderer);
        tig_video_state.renderer = NULL;
    }

    if (tig_video_state.window != NULL) {
        SDL_DestroyWindow(tig_video_state.window);
        tig_video_state.window = NULL;
    }
}

// REMASTER: "Smooth" upscaling & world post-processing ------------------------

typedef struct TigVideoUpscaleUniforms {
    float source_size[4];
    float params[4];
} TigVideoUpscaleUniforms;

typedef struct TigVideoBloomExtractUniforms {
    float texel_size[4];
    float ambient[4];
    float light_pos[TIG_VIDEO_MAX_WORLD_LIGHTS][4];
    float light_col[TIG_VIDEO_MAX_WORLD_LIGHTS][4];
} TigVideoBloomExtractUniforms;

typedef struct TigVideoBloomBlurUniforms {
    float direction[4];
} TigVideoBloomBlurUniforms;

typedef struct TigVideoWorldNormalUniforms {
    float source_size[4];
} TigVideoWorldNormalUniforms;

typedef struct TigVideoWorldPostUniforms {
    float source_size[4];
    float params[4];
    float params2[4];
    float params3[4];
    float ambient[4];
    float light_pos[TIG_VIDEO_MAX_WORLD_LIGHTS][4];
    float light_col[TIG_VIDEO_MAX_WORLD_LIGHTS][4];
} TigVideoWorldPostUniforms;

static SDL_Texture* tig_video_bloom_target_create(SDL_Renderer* renderer, int w, int h)
{
    SDL_Texture* tex = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_RGBA64_FLOAT,
        SDL_TEXTUREACCESS_TARGET,
        w,
        h);
    if (tex == NULL) {
        tex = SDL_CreateTexture(renderer,
            SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_TARGET,
            w,
            h);
    }
    if (tex != NULL) {
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    }
    return tex;
}

static SDL_GPURenderState* tig_video_upscale_state_create(SDL_Renderer* renderer, int width, int height, bool opaque, float sharpen)
{
    SDL_GPURenderStateCreateInfo info;
    SDL_GPURenderState* state;
    TigVideoUpscaleUniforms uniforms;

    SDL_zero(info);
    info.fragment_shader = tig_video_state.upscale_shader;

    state = SDL_CreateGPURenderState(renderer, &info);
    if (state == NULL) {
        return NULL;
    }

    SDL_zero(uniforms);
    uniforms.source_size[0] = (float)width;
    uniforms.source_size[1] = (float)height;
    uniforms.params[0] = opaque ? 1.0f : 0.0f;
    uniforms.params[1] = sharpen;

    if (!SDL_SetGPURenderStateFragmentUniforms(state, 0, &uniforms, sizeof(uniforms))) {
        SDL_DestroyGPURenderState(state);
        return NULL;
    }

    return state;
}

static void tig_video_world_post_init(SDL_Renderer* renderer, SDL_GPUDevice* device, TigInitInfo* init_info)
{
#if SDL_PLATFORM_WINDOWS
    SDL_GPUShaderCreateInfo sinfo;
    SDL_GPUSamplerCreateInfo sci;
    SDL_GPURenderStateCreateInfo rinfo;
    SDL_GPUTexture* q2_gpu;
    SDL_GPUTexture* e2_gpu;
    SDL_GPUTexture* norm_gpu;
    SDL_GPUTexture* water_gpu;
    SDL_GPUTextureSamplerBinding bindings[4];

    tig_video_state.sharpen = init_info->sharpen;
    tig_video_state.bloom = init_info->bloom;
    tig_video_state.atmosphere = init_info->atmosphere;
    tig_video_state.vignette = init_info->vignette;
    tig_video_state.relief = init_info->relief;
    tig_video_state.water_fx = init_info->water_fx;
    tig_video_state.fog_fx = init_info->fog_fx;
    tig_video_state.world_zoom = 1.0f;
    tig_video_state.world_zoom_target = 1.0f;
    tig_video_state.outdoor_color[0] = 1.0f;
    tig_video_state.outdoor_color[1] = 1.0f;
    tig_video_state.outdoor_color[2] = 1.0f;

    // Always allocate the GPU post pipeline when smooth filter is active so players
    // can toggle any visual effect live from Options -> Video without restarting.
    tig_video_state.bloom_hw = SDL_max(16, init_info->world_width / 2);
    tig_video_state.bloom_hh = SDL_max(16, init_info->world_height / 2);
    tig_video_state.bloom_qw = SDL_max(16, init_info->world_width / 4);
    tig_video_state.bloom_qh = SDL_max(16, init_info->world_height / 4);
    tig_video_state.bloom_ew = SDL_max(16, init_info->world_width / 8);
    tig_video_state.bloom_eh = SDL_max(16, init_info->world_height / 8);

    tig_video_state.bloom_half = tig_video_bloom_target_create(renderer, tig_video_state.bloom_hw, tig_video_state.bloom_hh);
    tig_video_state.bloom_q1 = tig_video_bloom_target_create(renderer, tig_video_state.bloom_qw, tig_video_state.bloom_qh);
    tig_video_state.bloom_q2 = tig_video_bloom_target_create(renderer, tig_video_state.bloom_qw, tig_video_state.bloom_qh);
    tig_video_state.bloom_e1 = tig_video_bloom_target_create(renderer, tig_video_state.bloom_ew, tig_video_state.bloom_eh);
    tig_video_state.bloom_e2 = tig_video_bloom_target_create(renderer, tig_video_state.bloom_ew, tig_video_state.bloom_eh);
    // REMASTER: Normal target at 2x world resolution supports live WorldHD toggling.
    int norm_w = init_info->world_width * 2;
    int norm_h = init_info->world_height * 2;
    tig_video_state.world_normal_tex = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET,
        norm_w,
        norm_h);
    if (tig_video_state.world_normal_tex != NULL) {
        SDL_SetTextureScaleMode(tig_video_state.world_normal_tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(tig_video_state.world_normal_tex, SDL_BLENDMODE_NONE);
    }

    // REMASTER: Exact 1x world-space GPU alpha mask for animated water tiles.
    tig_video_state.water_mask_tex = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET,
        init_info->world_width,
        init_info->world_height);
    tig_video_state.water_mask_scratch = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET,
        init_info->world_width,
        init_info->world_height);
    if (tig_video_state.water_mask_tex != NULL) {
        SDL_SetTextureScaleMode(tig_video_state.water_mask_tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(tig_video_state.water_mask_tex, SDL_BLENDMODE_NONE);
    }
    if (tig_video_state.water_mask_scratch != NULL) {
        SDL_SetTextureScaleMode(tig_video_state.water_mask_scratch, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(tig_video_state.water_mask_scratch, SDL_BLENDMODE_NONE);
    }

    if (tig_video_state.bloom_half == NULL
        || tig_video_state.bloom_q1 == NULL
        || tig_video_state.bloom_q2 == NULL
        || tig_video_state.bloom_e1 == NULL
        || tig_video_state.bloom_e2 == NULL
        || tig_video_state.world_normal_tex == NULL
        || tig_video_state.water_mask_tex == NULL
        || tig_video_state.water_mask_scratch == NULL) {
        tig_debug_printf("TIG Video: post-processing targets unavailable (%s)\n", SDL_GetError());
        return;
    }

    // Clear outputs once so they are valid even when individual effects are disabled.
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_q2);
    SDL_RenderClear(renderer);
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_e2);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, 128, 128, 255, 0);
    SDL_SetRenderTarget(renderer, tig_video_state.world_normal_tex);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_SetRenderTarget(renderer, tig_video_state.water_mask_tex);
    SDL_RenderClear(renderer);
    SDL_SetRenderTarget(renderer, NULL);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);

    SDL_zero(sci);
    sci.min_filter = SDL_GPU_FILTER_LINEAR;
    sci.mag_filter = SDL_GPU_FILTER_LINEAR;
    sci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sci.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    tig_video_state.linear_clamp_sampler = SDL_CreateGPUSampler(device, &sci);
    if (tig_video_state.linear_clamp_sampler == NULL) {
        tig_debug_printf("TIG Video: bloom sampler unavailable (%s)\n", SDL_GetError());
        return;
    }

    SDL_zero(sinfo);
    sinfo.code = bloom_extract_frag_dxil;
    sinfo.code_size = bloom_extract_frag_dxil_len;
    sinfo.entrypoint = "main";
    sinfo.format = SDL_GPU_SHADERFORMAT_DXIL;
    sinfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    sinfo.num_samplers = 1;
    sinfo.num_uniform_buffers = 1;
    tig_video_state.bloom_extract_shader = SDL_CreateGPUShader(device, &sinfo);

    sinfo.code = bloom_blur_frag_dxil;
    sinfo.code_size = bloom_blur_frag_dxil_len;
    sinfo.num_samplers = 1;
    sinfo.num_uniform_buffers = 1;
    tig_video_state.bloom_blur_shader = SDL_CreateGPUShader(device, &sinfo);

    sinfo.code = world_normal_frag_dxil;
    sinfo.code_size = world_normal_frag_dxil_len;
    sinfo.num_samplers = 1;
    sinfo.num_uniform_buffers = 1;
    tig_video_state.world_normal_shader = SDL_CreateGPUShader(device, &sinfo);

    sinfo.code = world_post_frag_dxil;
    sinfo.code_size = world_post_frag_dxil_len;
    sinfo.num_samplers = 5;
    sinfo.num_uniform_buffers = 1;
    tig_video_state.world_post_shader = SDL_CreateGPUShader(device, &sinfo);

    if (tig_video_state.bloom_extract_shader == NULL
        || tig_video_state.bloom_blur_shader == NULL
        || tig_video_state.world_normal_shader == NULL
        || tig_video_state.world_post_shader == NULL) {
        tig_debug_printf("TIG Video: world post shaders unavailable (%s)\n", SDL_GetError());
        return;
    }

    SDL_zero(rinfo);
    rinfo.fragment_shader = tig_video_state.bloom_extract_shader;
    tig_video_state.bloom_extract_state = SDL_CreateGPURenderState(renderer, &rinfo);

    SDL_zero(rinfo);
    rinfo.fragment_shader = tig_video_state.bloom_blur_shader;
    tig_video_state.bloom_blur_state = SDL_CreateGPURenderState(renderer, &rinfo);

    SDL_zero(rinfo);
    rinfo.fragment_shader = tig_video_state.world_normal_shader;
    tig_video_state.world_normal_state = SDL_CreateGPURenderState(renderer, &rinfo);

    q2_gpu = (SDL_GPUTexture*)SDL_GetPointerProperty(
        SDL_GetTextureProperties(tig_video_state.bloom_q2),
        SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,
        NULL);
    e2_gpu = (SDL_GPUTexture*)SDL_GetPointerProperty(
        SDL_GetTextureProperties(tig_video_state.bloom_e2),
        SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,
        NULL);
    norm_gpu = (SDL_GPUTexture*)SDL_GetPointerProperty(
        SDL_GetTextureProperties(tig_video_state.world_normal_tex),
        SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,
        NULL);
    water_gpu = (SDL_GPUTexture*)SDL_GetPointerProperty(
        SDL_GetTextureProperties(tig_video_state.water_mask_tex),
        SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,
        NULL);
    if (q2_gpu == NULL || e2_gpu == NULL || norm_gpu == NULL || water_gpu == NULL) {
        tig_debug_printf("TIG Video: post GPU texture handles unavailable\n");
        return;
    }

    SDL_zero(bindings);
    bindings[0].texture = q2_gpu;
    bindings[0].sampler = tig_video_state.linear_clamp_sampler;
    bindings[1].texture = e2_gpu;
    bindings[1].sampler = tig_video_state.linear_clamp_sampler;
    bindings[2].texture = norm_gpu;
    bindings[2].sampler = tig_video_state.linear_clamp_sampler;
    bindings[3].texture = water_gpu;
    bindings[3].sampler = tig_video_state.linear_clamp_sampler;

    SDL_zero(rinfo);
    rinfo.fragment_shader = tig_video_state.world_post_shader;
    rinfo.num_sampler_bindings = 4;
    rinfo.sampler_bindings = bindings;
    tig_video_state.world_post_state = SDL_CreateGPURenderState(renderer, &rinfo);

    if (tig_video_state.bloom_extract_state == NULL
        || tig_video_state.bloom_blur_state == NULL
        || tig_video_state.world_normal_state == NULL
        || tig_video_state.world_post_state == NULL) {
        tig_debug_printf("TIG Video: world post states unavailable (%s)\n", SDL_GetError());
        if (tig_video_state.world_post_state != NULL) {
            SDL_DestroyGPURenderState(tig_video_state.world_post_state);
            tig_video_state.world_post_state = NULL;
        }
        return;
    }

    tig_debug_printf("TIG Video: world post-processing enabled (bloom=%.2f, atmosphere=%.2f, vignette=%.2f, relief=%.2f)\n",
        tig_video_state.bloom,
        tig_video_state.atmosphere,
        tig_video_state.vignette,
        tig_video_state.relief);
#else
    (void)renderer;
    (void)device;
    (void)init_info;
#endif
}

static void tig_video_world_bloom_render(float time_sec)
{
    SDL_Renderer* renderer = tig_video_state.renderer;
    SDL_Texture* src_tex = (tig_video_state.world_hd
        && tig_video_state.world_hd_tex != NULL
        && tig_video_state.world_hd_has_drawn)
        ? tig_video_state.world_hd_tex
        : tig_video_state.world_texture;
    int src_w = (src_tex == tig_video_state.world_hd_tex) ? tig_video_state.world_hd_w : tig_video_state.world_width;
    int src_h = (src_tex == tig_video_state.world_hd_tex) ? tig_video_state.world_hd_h : tig_video_state.world_height;
    TigVideoBloomExtractUniforms ext;
    TigVideoBloomBlurUniforms blur;
    int i;
    int count = SDL_min(tig_video_state.world_light_count, TIG_VIDEO_MAX_WORLD_LIGHTS);

    SDL_zero(ext);
    ext.texel_size[0] = 1.0f / (float)src_w;
    ext.texel_size[1] = 1.0f / (float)src_h;
    ext.texel_size[2] = (float)count;
    ext.texel_size[3] = time_sec;
    ext.ambient[0] = tig_video_state.outdoor_color[0];
    ext.ambient[1] = tig_video_state.outdoor_color[1];
    ext.ambient[2] = tig_video_state.outdoor_color[2];
    ext.ambient[3] = tig_video_state.bloom;

    for (i = 0; i < count; i++) {
        ext.light_pos[i][0] = tig_video_state.world_lights[i].x;
        ext.light_pos[i][1] = tig_video_state.world_lights[i].y;
        ext.light_pos[i][2] = tig_video_state.world_lights[i].rx;
        ext.light_pos[i][3] = tig_video_state.world_lights[i].ry;
        ext.light_col[i][0] = tig_video_state.world_lights[i].r;
        ext.light_col[i][1] = tig_video_state.world_lights[i].g;
        ext.light_col[i][2] = tig_video_state.world_lights[i].b;
        ext.light_col[i][3] = tig_video_state.world_lights[i].flicker;
    }

    // Pass 1: Extract bright/emissive regions + light-aware glow to half-res target.
    SDL_SetTextureScaleMode(src_tex, SDL_SCALEMODE_LINEAR);
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_extract_state, 0, &ext, sizeof(ext));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_half);
    SDL_SetGPURenderState(renderer, tig_video_state.bloom_extract_state);
    SDL_RenderTexture(renderer, src_tex, NULL, NULL);
    if (src_tex == tig_video_state.world_texture) {
        SDL_SetTextureScaleMode(src_tex, SDL_SCALEMODE_NEAREST);
    }

    // Pass 2 & 3: Tight quarter-res separable Gaussian blur (bloom_half -> q1 -> q2).
    SDL_SetGPURenderState(renderer, tig_video_state.bloom_blur_state);

    SDL_zero(blur);
    blur.direction[0] = 1.0f / (float)tig_video_state.bloom_hw;
    blur.direction[1] = 0.0f;
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_blur_state, 0, &blur, sizeof(blur));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_q1);
    SDL_RenderTexture(renderer, tig_video_state.bloom_half, NULL, NULL);

    blur.direction[0] = 0.0f;
    blur.direction[1] = 1.0f / (float)tig_video_state.bloom_qh;
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_blur_state, 0, &blur, sizeof(blur));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_q2);
    SDL_RenderTexture(renderer, tig_video_state.bloom_q1, NULL, NULL);

    // Pass 4 & 5: Wide eighth-res separable Gaussian blur (q2 -> e1 -> e2).
    blur.direction[0] = 1.0f / (float)tig_video_state.bloom_qw;
    blur.direction[1] = 0.0f;
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_blur_state, 0, &blur, sizeof(blur));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_e1);
    SDL_RenderTexture(renderer, tig_video_state.bloom_q2, NULL, NULL);

    blur.direction[0] = 0.0f;
    blur.direction[1] = 1.0f / (float)tig_video_state.bloom_eh;
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_blur_state, 0, &blur, sizeof(blur));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_e2);
    SDL_RenderTexture(renderer, tig_video_state.bloom_e1, NULL, NULL);

    // Pass 6 & 7: Second wide spread pass at eighth-res for a smooth, banding-free halo.
    blur.direction[0] = 1.4f / (float)tig_video_state.bloom_ew;
    blur.direction[1] = 0.0f;
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_blur_state, 0, &blur, sizeof(blur));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_e1);
    SDL_RenderTexture(renderer, tig_video_state.bloom_e2, NULL, NULL);

    blur.direction[0] = 0.0f;
    blur.direction[1] = 1.4f / (float)tig_video_state.bloom_eh;
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.bloom_blur_state, 0, &blur, sizeof(blur));
    SDL_SetRenderTarget(renderer, tig_video_state.bloom_e2);
    SDL_RenderTexture(renderer, tig_video_state.bloom_e1, NULL, NULL);

    SDL_SetGPURenderState(renderer, NULL);
    SDL_SetRenderTarget(renderer, NULL);
}

static void tig_video_world_normal_render(void)
{
    SDL_Renderer* renderer = tig_video_state.renderer;
    SDL_Texture* src_tex = (tig_video_state.world_hd
        && tig_video_state.world_hd_tex != NULL
        && tig_video_state.world_hd_has_drawn)
        ? tig_video_state.world_hd_tex
        : tig_video_state.world_texture;
    int src_w = (src_tex == tig_video_state.world_hd_tex) ? tig_video_state.world_hd_w : tig_video_state.world_width;
    int src_h = (src_tex == tig_video_state.world_hd_tex) ? tig_video_state.world_hd_h : tig_video_state.world_height;
    TigVideoWorldNormalUniforms u;

    SDL_zero(u);
    u.source_size[0] = (float)src_w;
    u.source_size[1] = (float)src_h;
    u.source_size[2] = 1.0f / (float)src_w;
    u.source_size[3] = 1.0f / (float)src_h;

    SDL_SetTextureScaleMode(src_tex, SDL_SCALEMODE_NEAREST);
    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.world_normal_state, 0, &u, sizeof(u));
    SDL_SetRenderTarget(renderer, tig_video_state.world_normal_tex);
    SDL_SetGPURenderState(renderer, tig_video_state.world_normal_state);
    SDL_RenderTexture(renderer, src_tex, NULL, NULL);
    SDL_SetGPURenderState(renderer, NULL);
    SDL_SetRenderTarget(renderer, NULL);
}

static void tig_video_world_post_update_uniforms(float time_sec)
{
    TigVideoWorldPostUniforms u;
    int i;
    int count = SDL_min(tig_video_state.world_light_count, TIG_VIDEO_MAX_WORLD_LIGHTS);
    bool use_hd = tig_video_state.world_hd
        && tig_video_state.world_hd_tex != NULL
        && tig_video_state.world_hd_has_drawn;
    int src_w = use_hd ? tig_video_state.world_hd_w : tig_video_state.world_width;
    int src_h = use_hd ? tig_video_state.world_hd_h : tig_video_state.world_height;

    SDL_zero(u);
    u.source_size[0] = (float)src_w;
    u.source_size[1] = (float)src_h;
    u.source_size[2] = 1.0f / (float)src_w;
    u.source_size[3] = 1.0f / (float)src_h;
    u.params[0] = tig_video_state.sharpen;
    u.params[1] = tig_video_state.bloom;
    u.params[2] = tig_video_state.atmosphere;
    u.params[3] = tig_video_state.vignette;
    u.params2[0] = tig_video_state.relief;
    u.params2[1] = (float)count;
    u.params2[2] = (float)tig_video_state.world_width / (float)SDL_max(1, tig_video_state.world_height);
    u.params2[3] = time_sec;
    u.params3[0] = tig_video_state.water_fx;
    u.params3[1] = tig_video_state.fog_fx;
    u.params3[2] = tig_video_state.world_zoom >= 1.0f ? tig_video_state.world_zoom : 1.0f;
    u.params3[3] = 0.0f;
    u.ambient[0] = tig_video_state.outdoor_color[0];
    u.ambient[1] = tig_video_state.outdoor_color[1];
    u.ambient[2] = tig_video_state.outdoor_color[2];
    u.ambient[3] = 0.0f;

    for (i = 0; i < count; i++) {
        u.light_pos[i][0] = tig_video_state.world_lights[i].x;
        u.light_pos[i][1] = tig_video_state.world_lights[i].y;
        u.light_pos[i][2] = tig_video_state.world_lights[i].rx;
        u.light_pos[i][3] = tig_video_state.world_lights[i].ry;
        u.light_col[i][0] = tig_video_state.world_lights[i].r;
        u.light_col[i][1] = tig_video_state.world_lights[i].g;
        u.light_col[i][2] = tig_video_state.world_lights[i].b;
        u.light_col[i][3] = tig_video_state.world_lights[i].flicker;
    }

    SDL_SetGPURenderStateFragmentUniforms(tig_video_state.world_post_state, 0, &u, sizeof(u));
}

// Creates the shader and one render state per layer (each knows its texture
// size). The shader does its own filtering from exact texels, so both
// textures use nearest sampling; the interface layer is premultiplied
// (transparent pixels are transparent black).
bool tig_video_upscale_init(SDL_Renderer* renderer, SDL_Texture* ui_texture, SDL_Texture* world_texture, TigInitInfo* init_info)
{
#if SDL_PLATFORM_WINDOWS
    SDL_GPUDevice* device;
    SDL_GPUShaderCreateInfo info;

    device = SDL_GetGPURendererDevice(renderer);
    if (device == NULL) {
        return false;
    }

    if ((SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) == 0) {
        SDL_SetError("DXIL shaders not supported");
        return false;
    }

    SDL_zero(info);
    info.code = upscale_frag_dxil;
    info.code_size = upscale_frag_dxil_len;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXIL;
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = 1;
    info.num_uniform_buffers = 1;

    tig_video_state.upscale_shader = SDL_CreateGPUShader(device, &info);
    if (tig_video_state.upscale_shader == NULL) {
        return false;
    }

    // Only the world is sharpened: the interface has its own HD path and
    // transparent edges.
    tig_video_state.upscale_world_state = tig_video_upscale_state_create(renderer, init_info->world_width, init_info->world_height, true, init_info->sharpen);
    tig_video_state.upscale_ui_state = tig_video_upscale_state_create(renderer,
        init_info->width * tig_video_state.ui_hd_scale,
        init_info->height * tig_video_state.ui_hd_scale,
        false,
        0.0f);
    if (tig_video_state.upscale_world_state == NULL || tig_video_state.upscale_ui_state == NULL) {
        tig_video_upscale_exit();
        return false;
    }

    SDL_SetTextureScaleMode(world_texture, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureScaleMode(ui_texture, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(ui_texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);

    // REMASTER: Optional GPU 2x HD world renderer (must init before world_post
    // so world_normal_tex can size itself to 2x world resolution).
    tig_video_world_hd_init(renderer, init_info);

    // REMASTER: Optional multi-pass world bloom + steampunk post-processing.
    tig_video_world_post_init(renderer, device, init_info);

    return true;
#else
    (void)renderer;
    (void)ui_texture;
    (void)world_texture;
    (void)init_info;
    SDL_SetError("not supported on this platform");
    return false;
#endif
}

void tig_video_upscale_exit(void)
{
    SDL_GPUDevice* device = tig_video_state.renderer != NULL
        ? SDL_GetGPURendererDevice(tig_video_state.renderer)
        : NULL;

    tig_video_world_hd_exit();

    if (tig_video_state.world_post_state != NULL) {
        SDL_DestroyGPURenderState(tig_video_state.world_post_state);
        tig_video_state.world_post_state = NULL;
    }
    if (tig_video_state.world_normal_state != NULL) {
        SDL_DestroyGPURenderState(tig_video_state.world_normal_state);
        tig_video_state.world_normal_state = NULL;
    }
    if (tig_video_state.bloom_blur_state != NULL) {
        SDL_DestroyGPURenderState(tig_video_state.bloom_blur_state);
        tig_video_state.bloom_blur_state = NULL;
    }
    if (tig_video_state.bloom_extract_state != NULL) {
        SDL_DestroyGPURenderState(tig_video_state.bloom_extract_state);
        tig_video_state.bloom_extract_state = NULL;
    }

    if (tig_video_state.water_mask_scratch != NULL) {
        SDL_DestroyTexture(tig_video_state.water_mask_scratch);
        tig_video_state.water_mask_scratch = NULL;
    }
    if (tig_video_state.water_mask_tex != NULL) {
        SDL_DestroyTexture(tig_video_state.water_mask_tex);
        tig_video_state.water_mask_tex = NULL;
    }
    if (tig_video_state.world_normal_tex != NULL) {
        SDL_DestroyTexture(tig_video_state.world_normal_tex);
        tig_video_state.world_normal_tex = NULL;
    }
    if (tig_video_state.bloom_e2 != NULL) {
        SDL_DestroyTexture(tig_video_state.bloom_e2);
        tig_video_state.bloom_e2 = NULL;
    }
    if (tig_video_state.bloom_e1 != NULL) {
        SDL_DestroyTexture(tig_video_state.bloom_e1);
        tig_video_state.bloom_e1 = NULL;
    }
    if (tig_video_state.bloom_q2 != NULL) {
        SDL_DestroyTexture(tig_video_state.bloom_q2);
        tig_video_state.bloom_q2 = NULL;
    }
    if (tig_video_state.bloom_q1 != NULL) {
        SDL_DestroyTexture(tig_video_state.bloom_q1);
        tig_video_state.bloom_q1 = NULL;
    }
    if (tig_video_state.bloom_half != NULL) {
        SDL_DestroyTexture(tig_video_state.bloom_half);
        tig_video_state.bloom_half = NULL;
    }

    if (device != NULL) {
        if (tig_video_state.linear_clamp_sampler != NULL) {
            SDL_ReleaseGPUSampler(device, tig_video_state.linear_clamp_sampler);
            tig_video_state.linear_clamp_sampler = NULL;
        }
        if (tig_video_state.world_post_shader != NULL) {
            SDL_ReleaseGPUShader(device, tig_video_state.world_post_shader);
            tig_video_state.world_post_shader = NULL;
        }
        if (tig_video_state.world_normal_shader != NULL) {
            SDL_ReleaseGPUShader(device, tig_video_state.world_normal_shader);
            tig_video_state.world_normal_shader = NULL;
        }
        if (tig_video_state.bloom_blur_shader != NULL) {
            SDL_ReleaseGPUShader(device, tig_video_state.bloom_blur_shader);
            tig_video_state.bloom_blur_shader = NULL;
        }
        if (tig_video_state.bloom_extract_shader != NULL) {
            SDL_ReleaseGPUShader(device, tig_video_state.bloom_extract_shader);
            tig_video_state.bloom_extract_shader = NULL;
        }
    }

    if (tig_video_state.upscale_world_state != NULL) {
        SDL_DestroyGPURenderState(tig_video_state.upscale_world_state);
        tig_video_state.upscale_world_state = NULL;
    }

    if (tig_video_state.upscale_ui_state != NULL) {
        SDL_DestroyGPURenderState(tig_video_state.upscale_ui_state);
        tig_video_state.upscale_ui_state = NULL;
    }

    if (tig_video_state.upscale_shader != NULL) {
        if (device != NULL) {
            SDL_ReleaseGPUShader(device, tig_video_state.upscale_shader);
        }
        tig_video_state.upscale_shader = NULL;
    }
}

// REMASTER: HD interface layer ------------------------------------------------

int tig_video_ui_hd_scale_get(void)
{
    return tig_video_state.ui_hd_scale > 0 ? tig_video_state.ui_hd_scale : 1;
}

// Copies `src_rect` of `src` into `dst_rect` of `dst`, stretching with
// nearest-neighbour sampling. Unlike a normal blit it copies every pixel,
// including color-keyed ones, so `dst` becomes an exact enlarged copy.
int tig_video_buffer_copy_scaled(TigVideoBuffer* src, const TigRect* src_rect, TigVideoBuffer* dst, const TigRect* dst_rect)
{
    SDL_Rect native_src_rect;
    SDL_Rect native_dst_rect;
    SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;
    bool had_color_key;
    Uint32 color_key = 0;
    bool ok;

    native_src_rect.x = src_rect->x;
    native_src_rect.y = src_rect->y;
    native_src_rect.w = src_rect->width;
    native_src_rect.h = src_rect->height;

    native_dst_rect.x = dst_rect->x;
    native_dst_rect.y = dst_rect->y;
    native_dst_rect.w = dst_rect->width;
    native_dst_rect.h = dst_rect->height;

    had_color_key = SDL_SurfaceHasColorKey(src->surface);
    if (had_color_key) {
        SDL_GetSurfaceColorKey(src->surface, &color_key);
        SDL_SetSurfaceColorKey(src->surface, false, 0);
    }
    SDL_GetSurfaceBlendMode(src->surface, &blend_mode);
    SDL_SetSurfaceBlendMode(src->surface, SDL_BLENDMODE_NONE);

    ok = SDL_BlitSurfaceScaled(src->surface, &native_src_rect, dst->surface, &native_dst_rect, SDL_SCALEMODE_NEAREST);

    SDL_SetSurfaceBlendMode(src->surface, blend_mode);
    if (had_color_key) {
        SDL_SetSurfaceColorKey(src->surface, true, color_key);
    }

    return ok ? TIG_OK : TIG_ERR_GENERIC;
}

// Blends `src_rect` of an SDL surface (an HD art frame with alpha) into
// `dst_rect` of a video buffer.
int tig_video_buffer_blit_surface(TigVideoBuffer* dst, SDL_Surface* src, const TigRect* src_rect, const TigRect* dst_rect)
{
    SDL_Rect native_src_rect;
    SDL_Rect native_dst_rect;

    native_src_rect.x = src_rect->x;
    native_src_rect.y = src_rect->y;
    native_src_rect.w = src_rect->width;
    native_src_rect.h = src_rect->height;

    native_dst_rect.x = dst_rect->x;
    native_dst_rect.y = dst_rect->y;
    native_dst_rect.w = dst_rect->width;
    native_dst_rect.h = dst_rect->height;

    if (native_src_rect.w == native_dst_rect.w && native_src_rect.h == native_dst_rect.h) {
        return SDL_BlitSurface(src, &native_src_rect, dst->surface, &native_dst_rect) ? TIG_OK : TIG_ERR_GENERIC;
    }
    return SDL_BlitSurfaceScaled(src, &native_src_rect, dst->surface, &native_dst_rect, SDL_SCALEMODE_LINEAR) ? TIG_OK : TIG_ERR_GENERIC;
}

// REMASTER: Blends `color` into `dst` at (`x`, `y`) through an 8-bit coverage
// mask of `width` x `height` (HD text glyphs). Clipped to the buffer.
int tig_video_buffer_blend_mask(TigVideoBuffer* dst, int x, int y, const uint8_t* mask, int width, int height, tig_color_t color)
{
    SDL_Surface* surface = dst->surface;
    int x0 = SDL_max(x, 0);
    int y0 = SDL_max(y, 0);
    int x1 = SDL_min(x + width, surface->w);
    int y1 = SDL_min(y + height, surface->h);
    int row;
    int col;

    if (x0 >= x1 || y0 >= y1) {
        return TIG_OK;
    }

    if (!SDL_LockSurface(surface)) {
        return TIG_ERR_GENERIC;
    }

    for (row = y0; row < y1; row++) {
        uint32_t* pixels = (uint32_t*)((uint8_t*)surface->pixels + row * surface->pitch);
        const uint8_t* src = mask + (row - y) * width - x;

        for (col = x0; col < x1; col++) {
            int alpha = src[col];
            if (alpha == 255) {
                pixels[col] = color;
            } else if (alpha != 0) {
                pixels[col] = tig_color_blend_alpha(color, pixels[col], alpha);
            }
        }
    }

    SDL_UnlockSurface(surface);

    return TIG_OK;
}

// REMASTER: World layer control (layered rendering only).

bool tig_video_is_layered(void)
{
    return tig_video_state.layered;
}

void tig_video_world_size(int* width_ptr, int* height_ptr)
{
    *width_ptr = tig_video_state.world_width;
    *height_ptr = tig_video_state.world_height;
}

// Sets the video buffer shown on the world layer (the world window's buffer).
void tig_video_world_buffer_set(TigVideoBuffer* video_buffer)
{
    tig_video_state.world_buffer = video_buffer;
    tig_video_world_dirty.full = true; // REMASTER: new buffer, upload all of it
}

TigVideoBuffer* tig_video_world_buffer_get(void)
{
    return tig_video_state.world_buffer;
}

void tig_video_world_visible_set(bool visible)
{
    tig_video_state.world_visible = visible;
    tig_video_world_dirty.full = true; // REMASTER: changes were not uploaded while hidden
}

// Hides the world layer while something takes over the whole screen
// (e.g. movies). Calls nest.
void tig_video_world_suppress(bool suppress)
{
    if (suppress) {
        tig_video_state.world_suppressed++;
    } else if (tig_video_state.world_suppressed > 0) {
        tig_video_state.world_suppressed--;
        tig_video_world_dirty.full = true; // REMASTER: changes were not uploaded while hidden
    }
}

// REMASTER: Updates the active point lights and outdoor ambient color used by
// the GPU world post-processing pipeline.
void tig_video_world_lights_set(const TigVideoWorldLight* lights, int count, float outdoor_r, float outdoor_g, float outdoor_b)
{
    if (lights == NULL || count <= 0) {
        tig_video_state.world_light_count = 0;
    } else {
        if (count > TIG_VIDEO_MAX_WORLD_LIGHTS) {
            count = TIG_VIDEO_MAX_WORLD_LIGHTS;
        }
        SDL_memcpy(tig_video_state.world_lights, lights, (size_t)count * sizeof(TigVideoWorldLight));
        tig_video_state.world_light_count = count;
    }

    tig_video_state.outdoor_color[0] = SDL_clamp(outdoor_r, 0.0f, 1.0f);
    tig_video_state.outdoor_color[1] = SDL_clamp(outdoor_g, 0.0f, 1.0f);
    tig_video_state.outdoor_color[2] = SDL_clamp(outdoor_b, 0.0f, 1.0f);
}

// REMASTER: GPU 2x HD world renderer (WorldHD) --------------------------------

#define TIG_WORLD_HD_CACHE_SLOTS 8192
#define TIG_WORLD_HD_CACHE_MASK  (TIG_WORLD_HD_CACHE_SLOTS - 1)
#define TIG_WORLD_HD_VRAM_BUDGET (512u * 1024u * 1024u)

typedef struct TigWorldHdTexEntry {
    bool used;
    uint64_t key;
    SDL_Texture* tex;
    int orig_w;
    int orig_h;
    bool is_hd;
    uint32_t last_frame;
    size_t vram_bytes;
} TigWorldHdTexEntry;

typedef enum TigWorldHdCmdType {
    TIG_WORLD_HD_CMD_FILL,
    TIG_WORLD_HD_CMD_SCROLL,
    TIG_WORLD_HD_CMD_ART,
    TIG_WORLD_HD_CMD_VBUF,
} TigWorldHdCmdType;

typedef struct TigWorldHdCmd {
    TigWorldHdCmdType type;
    union {
        struct {
            TigRect rect;
            uint8_t r, g, b;
        } fill;
        struct {
            int dx;
            int dy;
        } scroll;
        struct {
            SDL_Texture* tex; // resolved at enqueue time (valid until next cache eviction)
            tig_art_id_t art_id;
            uint64_t cache_key;
            int orig_w;
            int orig_h;
            TigRect src_rect;
            TigRect dst_rect;
            unsigned int flags;
            SDL_FColor c[4]; // TL, TR, BR, BL
            SDL_BlendMode blend;
        } art;
        struct {
            SDL_Surface* surf; // owned ARGB8888 snapshot (freed after flush)
            TigRect dst_rect;
            uint8_t alpha;
        } vbuf;
    } u;
} TigWorldHdCmd;

static TigWorldHdTexEntry tig_world_hd_cache[TIG_WORLD_HD_CACHE_SLOTS];
static size_t tig_world_hd_cache_vram;
static int tig_world_hd_cache_count;
static uint32_t tig_world_hd_frame_counter;
static TigWorldHdCmd* tig_world_hd_cmds;
static int tig_world_hd_cmd_count;
static int tig_world_hd_cmd_cap;

static bool tig_world_hd_category_enabled(tig_art_id_t art_id)
{
    unsigned int mask = tig_video_state.world_hd_mask;
    switch (tig_art_type(art_id)) {
    case TIG_ART_TYPE_TILE:
        return (mask & TIG_WORLD_HD_TILES) != 0;
    case TIG_ART_TYPE_WALL:
    case TIG_ART_TYPE_PORTAL:
    case TIG_ART_TYPE_FACADE:
    case TIG_ART_TYPE_ROOF:
        return (mask & TIG_WORLD_HD_WALLS) != 0;
    case TIG_ART_TYPE_SCENERY:
    case TIG_ART_TYPE_CONTAINER:
    case TIG_ART_TYPE_ITEM:
        return (mask & TIG_WORLD_HD_SCENERY) != 0;
    case TIG_ART_TYPE_CRITTER:
    case TIG_ART_TYPE_MONSTER:
    case TIG_ART_TYPE_UNIQUE_NPC:
        return (mask & TIG_WORLD_HD_CRITTERS) != 0;
    default:
        return false;
    }
}

static uint32_t tig_world_hd_hash_palette(const TigPalette* pal)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 1; i < 256; i += 7) {
        h ^= (uint32_t)pal->colors[i];
        h *= 16777619u;
    }
    return h | 1u;
}

static void tig_world_hd_cache_clear(void)
{
    int i;
    for (i = 0; i < TIG_WORLD_HD_CACHE_SLOTS; i++) {
        if (tig_world_hd_cache[i].tex != NULL) {
            SDL_DestroyTexture(tig_world_hd_cache[i].tex);
        }
        tig_world_hd_cache[i].tex = NULL;
        tig_world_hd_cache[i].used = false;
        tig_world_hd_cache[i].key = 0;
        tig_world_hd_cache[i].vram_bytes = 0;
    }
    tig_world_hd_cache_vram = 0;
    tig_world_hd_cache_count = 0;
}

static void tig_world_hd_cmds_clear(void)
{
    int i;
    for (i = 0; i < tig_world_hd_cmd_count; i++) {
        if (tig_world_hd_cmds[i].type == TIG_WORLD_HD_CMD_VBUF && tig_world_hd_cmds[i].u.vbuf.surf != NULL) {
            SDL_DestroySurface(tig_world_hd_cmds[i].u.vbuf.surf);
            tig_world_hd_cmds[i].u.vbuf.surf = NULL;
        }
    }
    tig_world_hd_cmd_count = 0;
}

static TigWorldHdCmd* tig_world_hd_cmd_push(void)
{
    if (tig_world_hd_cmd_count >= tig_world_hd_cmd_cap) {
        int new_cap = tig_world_hd_cmd_cap > 0 ? tig_world_hd_cmd_cap * 2 : 512;
        TigWorldHdCmd* next = (TigWorldHdCmd*)SDL_realloc(tig_world_hd_cmds, (size_t)new_cap * sizeof(TigWorldHdCmd));
        if (next == NULL) {
            return NULL;
        }
        tig_world_hd_cmds = next;
        tig_world_hd_cmd_cap = new_cap;
    }
    return &tig_world_hd_cmds[tig_world_hd_cmd_count++];
}

static SDL_Surface* tig_world_hd_try_load_file(tig_art_id_t art_id)
{
    char art_path[TIG_MAX_PATH];
    char hd_path[TIG_MAX_PATH];
    char* dot;
    int rotation;
    int frame;
    int palette;
    int type;
    SDL_Surface* surf = NULL;

    if (tig_art_path_get(art_id, art_path, sizeof(art_path)) != TIG_OK) {
        return NULL;
    }

    dot = strrchr(art_path, '.');
    if (dot != NULL) {
        *dot = '\0';
    }

    type = tig_art_type(art_id);
    rotation = tig_art_id_rotation_get(art_id);
    if ((type == TIG_ART_TYPE_WALL || type == TIG_ART_TYPE_PORTAL) && (rotation & 1) != 0) {
        rotation--;
    }
    frame = tig_art_id_frame_get(art_id);
    palette = tig_art_id_palette_get(art_id);

    // Multi-palette sprites (palette > 0) only use HD if an explicit _p<pal> file exists.
    if (palette > 0) {
        if (rotation > 0) {
            SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_p%d_r%d_f%d.png", art_path, palette, rotation, frame);
        } else {
            SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_p%d_f%d.png", art_path, palette, frame);
        }
        return SDL_LoadPNG(hd_path);
    }

    if (rotation > 0) {
        SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_r%d_f%d.png", art_path, rotation, frame);
        surf = SDL_LoadPNG(hd_path);
        if (surf != NULL) {
            return surf;
        }
    }

    SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_f%d.png", art_path, frame);
    surf = SDL_LoadPNG(hd_path);
    if (surf != NULL) {
        return surf;
    }

    if (rotation > 0) {
        SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_r%d_f%d.bmp", art_path, rotation, frame);
        surf = SDL_LoadBMP(hd_path);
        if (surf != NULL) {
            return surf;
        }
    }

    SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_f%d.bmp", art_path, frame);
    return SDL_LoadBMP(hd_path);
}

static TigWorldHdTexEntry* tig_world_hd_get_tex(tig_art_id_t art_id, TigPalette* override_palette, bool alpha_src)
{
    uint32_t pal_hash = override_palette != NULL ? tig_world_hd_hash_palette(override_palette) : 0u;
    uint32_t mode_bits = (pal_hash << 1) | (alpha_src ? 1u : 0u);
    uint64_t key = ((uint64_t)art_id << 32) | (uint64_t)mode_bits;
    uint32_t slot = (uint32_t)((key ^ (key >> 33)) * 0xFF51AFD7ED558CCDULL) & TIG_WORLD_HD_CACHE_MASK;
    int probe;
    TigWorldHdTexEntry* entry = NULL;
    SDL_Surface* surf = NULL;
    SDL_Texture* tex = NULL;
    TigArtFrameData fdata;
    int orig_w = 0;
    int orig_h = 0;
    bool is_hd = false;

    for (probe = 0; probe < 32; probe++) {
        TigWorldHdTexEntry* e = &tig_world_hd_cache[(slot + probe) & TIG_WORLD_HD_CACHE_MASK];
        if (!e->used) {
            entry = e;
            break;
        }
        if (e->key == key) {
            e->last_frame = tig_world_hd_frame_counter;
            return e;
        }
    }

    if (entry == NULL || tig_world_hd_cache_count > 6000 || tig_world_hd_cache_vram > TIG_WORLD_HD_VRAM_BUDGET) {
        // Flush pending GPU commands first if we must clear the texture cache.
        if (tig_world_hd_cmd_count > 0) {
            tig_video_world_hd_flush();
        }
        tig_world_hd_cache_clear();
        entry = &tig_world_hd_cache[slot];
    }

    if (tig_art_frame_data(art_id, &fdata) == TIG_OK) {
        orig_w = fdata.width;
        orig_h = fdata.height;
    }

    if (override_palette == NULL && tig_world_hd_category_enabled(art_id)) {
        SDL_Surface* loaded = tig_world_hd_try_load_file(art_id);
        if (loaded != NULL) {
            surf = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888);
            SDL_DestroySurface(loaded);
            if (surf != NULL) {
                is_hd = true;
            }
        }
    }

    if (surf == NULL) {
        surf = tig_art_decode_rgba(art_id, override_palette, true, &orig_w, &orig_h);
    }

    if (surf == NULL || orig_w <= 0 || orig_h <= 0) {
        if (surf != NULL) {
            SDL_DestroySurface(surf);
        }
        return NULL;
    }

    // For TIG_ART_BLT_BLEND_ALPHA_SRC (cobwebs, smoke, translucent decals),
    // the red channel of each opaque pixel is the per-pixel alpha mask and
    // RGB comes purely from the vertex tint color (`blit_info->color`).
    if (alpha_src && SDL_LockSurface(surf)) {
        int y, x;
        for (y = 0; y < surf->h; y++) {
            uint32_t* row = (uint32_t*)((uint8_t*)surf->pixels + y * surf->pitch);
            for (x = 0; x < surf->w; x++) {
                uint32_t px = row[x];
                uint32_t a = (px >> 24) & 0xFFu;
                if (a == 0u) {
                    row[x] = 0x00000000u;
                } else {
                    uint32_t r = (px >> 16) & 0xFFu;
                    uint32_t out_a = (r * a) / 255u;
                    row[x] = (out_a << 24) | 0x00FFFFFFu;
                }
            }
        }
        SDL_UnlockSurface(surf);
    }

    tex = SDL_CreateTextureFromSurface(tig_video_state.renderer, surf);
    if (tex != NULL) {
        SDL_SetTextureScaleMode(tex, is_hd ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    }

    size_t vbytes = (size_t)surf->w * (size_t)surf->h * 4u;
    SDL_DestroySurface(surf);

    if (tex == NULL) {
        return NULL;
    }

    entry->used = true;
    entry->key = key;
    entry->tex = tex;
    entry->orig_w = orig_w;
    entry->orig_h = orig_h;
    entry->is_hd = is_hd;
    entry->last_frame = tig_world_hd_frame_counter;
    entry->vram_bytes = vbytes;
    tig_world_hd_cache_vram += vbytes;
    tig_world_hd_cache_count++;
    return entry;
}

static TigVideoWaterChecker tig_world_water_checker;

static void tig_video_world_hd_init(SDL_Renderer* renderer, TigInitInfo* init_info)
{
    tig_video_state.world_hd = false;
    tig_video_state.world_hd_mask = init_info->world_hd_mask;
    tig_video_state.world_hd_has_drawn = false;

    if (init_info->world_width <= 0 || init_info->world_height <= 0) {
        return;
    }

    int hw = init_info->world_width * 2;
    int hh = init_info->world_height * 2;

    tig_video_state.world_hd_tex = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET,
        hw,
        hh);
    tig_video_state.world_hd_scratch = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET,
        hw,
        hh);

    if (tig_video_state.world_hd_tex == NULL || tig_video_state.world_hd_scratch == NULL) {
        tig_debug_printf("TIG Video: WorldHD targets unavailable (%s)\n", SDL_GetError());
        tig_video_world_hd_exit();
        return;
    }

    SDL_SetTextureScaleMode(tig_video_state.world_hd_tex, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(tig_video_state.world_hd_tex, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(tig_video_state.world_hd_scratch, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(tig_video_state.world_hd_scratch, SDL_BLENDMODE_NONE);

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_SetRenderTarget(renderer, tig_video_state.world_hd_tex);
    SDL_RenderClear(renderer);
    SDL_SetRenderTarget(renderer, NULL);

    tig_video_state.world_hd_w = hw;
    tig_video_state.world_hd_h = hh;
    tig_video_state.world_hd = init_info->world_hd;
    tig_debug_printf("TIG Video: WorldHD %s (%dx%d, mask=0x%X)\n",
        tig_video_state.world_hd ? "enabled" : "standby", hw, hh, tig_video_state.world_hd_mask);
}

static void tig_video_world_hd_exit(void)
{
    tig_world_hd_cmds_clear();
    if (tig_world_hd_cmds != NULL) {
        SDL_free(tig_world_hd_cmds);
        tig_world_hd_cmds = NULL;
        tig_world_hd_cmd_cap = 0;
    }
    tig_world_hd_cache_clear();

    if (tig_video_state.world_hd_scratch != NULL) {
        SDL_DestroyTexture(tig_video_state.world_hd_scratch);
        tig_video_state.world_hd_scratch = NULL;
    }
    if (tig_video_state.world_hd_tex != NULL) {
        SDL_DestroyTexture(tig_video_state.world_hd_tex);
        tig_video_state.world_hd_tex = NULL;
    }
    tig_video_state.world_hd = false;
    tig_video_state.world_hd_has_drawn = false;
}

bool tig_video_world_hd_active(void)
{
    return (tig_video_state.world_hd && tig_video_state.world_hd_tex != NULL)
        || (tig_video_state.water_fx > 0.0f && tig_video_state.water_mask_tex != NULL);
}

void tig_video_world_water_checker_set(TigVideoWaterChecker checker)
{
    tig_world_water_checker = checker;
}

void tig_video_post_settings_set(float sharpen, float bloom, float atmosphere, float vignette, float relief, float water_fx, float fog_fx)
{
    tig_video_state.sharpen = SDL_clamp(sharpen, 0.0f, 1.0f);
    tig_video_state.bloom = SDL_clamp(bloom, 0.0f, 1.0f);
    tig_video_state.atmosphere = SDL_clamp(atmosphere, 0.0f, 1.0f);
    tig_video_state.vignette = SDL_clamp(vignette, 0.0f, 1.0f);
    tig_video_state.relief = SDL_clamp(relief, 0.0f, 1.0f);
    tig_video_state.water_fx = SDL_clamp(water_fx, 0.0f, 1.0f);
    tig_video_state.fog_fx = SDL_clamp(fog_fx, 0.0f, 1.0f);

    if (tig_video_state.upscale_world_state != NULL && tig_video_state.world_width > 0) {
        TigVideoUpscaleUniforms u;
        SDL_zero(u);
        u.source_size[0] = (float)tig_video_state.world_width;
        u.source_size[1] = (float)tig_video_state.world_height;
        u.params[0] = 1.0f;
        u.params[1] = tig_video_state.sharpen;
        SDL_SetGPURenderStateFragmentUniforms(tig_video_state.upscale_world_state, 0, &u, sizeof(u));
    }
}

void tig_video_world_hd_set(bool enabled, unsigned int category_mask)
{
    bool was_enabled = tig_video_state.world_hd;
    unsigned int prev_mask = tig_video_state.world_hd_mask;
    bool next_enabled = enabled && (tig_video_state.world_hd_tex != NULL);

    tig_video_state.world_hd = next_enabled;
    tig_video_state.world_hd_mask = category_mask;

    if (prev_mask != category_mask || was_enabled != next_enabled) {
        tig_world_hd_cmds_clear();
        tig_world_hd_cache_clear();
        tig_video_state.world_hd_has_drawn = false;
        tig_video_world_dirty.full = true;
    }
}

void tig_video_world_zoom_set_target(float zoom)
{
    tig_video_state.world_zoom_target = SDL_clamp(zoom, 1.0f, 2.0f);
}

void tig_video_world_zoom_step(int wheel_dy)
{
    float target = tig_video_state.world_zoom_target >= 1.0f ? tig_video_state.world_zoom_target : 1.0f;
    if (wheel_dy > 0) {
        target *= 1.12f;
    } else if (wheel_dy < 0) {
        target /= 1.12f;
    }
    if (target < 1.03f) {
        target = 1.0f;
    }
    tig_video_state.world_zoom_target = SDL_clamp(target, 1.0f, 2.0f);
}

void tig_video_world_zoom_reset(void)
{
    tig_video_state.world_zoom_target = 1.0f;
}

float tig_video_world_zoom_get(void)
{
    return tig_video_state.world_zoom >= 1.0f ? tig_video_state.world_zoom : 1.0f;
}

float tig_video_world_zoom_get_target(void)
{
    return tig_video_state.world_zoom_target >= 1.0f ? tig_video_state.world_zoom_target : 1.0f;
}

void tig_video_world_hd_fill(const TigRect* rect, tig_color_t color)
{
    TigWorldHdCmd* cmd;
    if (!tig_video_world_hd_active()) {
        return;
    }
    cmd = tig_world_hd_cmd_push();
    if (cmd == NULL) {
        return;
    }
    cmd->type = TIG_WORLD_HD_CMD_FILL;
    if (rect != NULL) {
        cmd->u.fill.rect = *rect;
    } else {
        cmd->u.fill.rect.x = 0;
        cmd->u.fill.rect.y = 0;
        cmd->u.fill.rect.width = tig_video_state.world_width;
        cmd->u.fill.rect.height = tig_video_state.world_height;
    }
    cmd->u.fill.r = (uint8_t)tig_color_get_red(color);
    cmd->u.fill.g = (uint8_t)tig_color_get_green(color);
    cmd->u.fill.b = (uint8_t)tig_color_get_blue(color);
}

void tig_video_world_hd_scroll(int dx, int dy)
{
    TigWorldHdCmd* cmd;
    if (!tig_video_world_hd_active() || (dx == 0 && dy == 0)) {
        return;
    }
    cmd = tig_world_hd_cmd_push();
    if (cmd == NULL) {
        return;
    }
    cmd->type = TIG_WORLD_HD_CMD_SCROLL;
    cmd->u.scroll.dx = dx;
    cmd->u.scroll.dy = dy;
}

static SDL_FColor tig_color_to_fcolor(tig_color_t c, float a)
{
    SDL_FColor fc;
    fc.r = (float)tig_color_get_red(c) / 255.0f;
    fc.g = (float)tig_color_get_green(c) / 255.0f;
    fc.b = (float)tig_color_get_blue(c) / 255.0f;
    fc.a = a;
    return fc;
}

static SDL_FColor tig_fcolor_bilerp(SDL_FColor c00, SDL_FColor c10, SDL_FColor c11, SDL_FColor c01, float tx, float ty)
{
    SDL_FColor top;
    SDL_FColor bot;
    SDL_FColor out;
    top.r = c00.r + (c10.r - c00.r) * tx;
    top.g = c00.g + (c10.g - c00.g) * tx;
    top.b = c00.b + (c10.b - c00.b) * tx;
    bot.r = c01.r + (c11.r - c01.r) * tx;
    bot.g = c01.g + (c11.g - c01.g) * tx;
    bot.b = c01.b + (c11.b - c01.b) * tx;
    out.r = top.r + (bot.r - top.r) * ty;
    out.g = top.g + (bot.g - top.g) * ty;
    out.b = top.b + (bot.b - top.b) * ty;
    out.a = 1.0f;
    return out;
}

void tig_video_world_hd_art_blit(const TigArtBlitInfo* blit_info)
{
    TigWorldHdTexEntry* entry;
    TigWorldHdCmd* cmd;
    TigPalette* override_pal;
    TigRect src;
    TigRect dst;
    unsigned int flags;
    float a[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    SDL_FColor c[4];
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
    int i;

    if (!tig_video_world_hd_active() || blit_info == NULL || blit_info->src_rect == NULL || blit_info->dst_rect == NULL) {
        return;
    }

    if (blit_info->src_rect->width <= 0 || blit_info->src_rect->height <= 0
        || blit_info->dst_rect->width <= 0 || blit_info->dst_rect->height <= 0) {
        return;
    }

    flags = blit_info->flags;
    override_pal = (flags & TIG_ART_BLT_PALETTE_OVERRIDE) != 0 ? blit_info->palette : NULL;

    entry = tig_world_hd_get_tex(blit_info->art_id, override_pal, (flags & TIG_ART_BLT_BLEND_ALPHA_SRC) != 0);
    if (entry == NULL || entry->tex == NULL) {
        return;
    }

    src = *blit_info->src_rect;
    dst = *blit_info->dst_rect;

    // Clip src_rect to [0, 0, orig_w, orig_h] and adjust dst_rect proportionally
    // so GPU UVs never sample outside the sprite bounds.
    if (src.x < 0 || src.y < 0 || src.x + src.width > entry->orig_w || src.y + src.height > entry->orig_h) {
        int sx0 = SDL_max(src.x, 0);
        int sy0 = SDL_max(src.y, 0);
        int sx1 = SDL_min(src.x + src.width, entry->orig_w);
        int sy1 = SDL_min(src.y + src.height, entry->orig_h);
        if (sx1 <= sx0 || sy1 <= sy0) {
            return;
        }
        float rx = (float)dst.width / (float)src.width;
        float ry = (float)dst.height / (float)src.height;
        dst.x += (int)((float)(sx0 - src.x) * rx);
        dst.y += (int)((float)(sy0 - src.y) * ry);
        dst.width = (int)((float)(sx1 - sx0) * rx + 0.5f);
        dst.height = (int)((float)(sy1 - sy0) * ry + 0.5f);
        src.x = sx0;
        src.y = sy0;
        src.width = sx1 - sx0;
        src.height = sy1 - sy0;
        if (dst.width <= 0 || dst.height <= 0) {
            return;
        }
    }

    // Resolve blend mode and per-corner alpha.
    if ((flags & TIG_ART_BLT_BLEND_ADD) != 0) {
        blend = SDL_BLENDMODE_ADD;
    } else if ((flags & TIG_ART_BLT_BLEND_SUB) != 0) {
        static SDL_BlendMode sub_blend = SDL_BLENDMODE_INVALID;
        if (sub_blend == SDL_BLENDMODE_INVALID) {
            sub_blend = SDL_ComposeCustomBlendMode(
                SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_REV_SUBTRACT,
                SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
        }
        blend = (sub_blend != SDL_BLENDMODE_INVALID) ? sub_blend : SDL_BLENDMODE_BLEND;
    } else if ((flags & TIG_ART_BLT_BLEND_MUL) != 0) {
        blend = SDL_BLENDMODE_MUL;
    }

    if ((flags & (TIG_ART_BLT_BLEND_ALPHA_STIPPLE_S | TIG_ART_BLT_BLEND_ALPHA_STIPPLE_D)) != 0) {
        // Replace 2001 50% checkerboard cutaway dither with clean smooth alpha.
        a[0] = a[1] = a[2] = a[3] = 0.45f;
    } else if ((flags & TIG_ART_BLT_BLEND_ALPHA_AVG) != 0) {
        a[0] = a[1] = a[2] = a[3] = 0.50f;
    } else if ((flags & TIG_ART_BLT_BLEND_ALPHA_CONST) != 0) {
        float av = (float)blit_info->alpha[0] / 255.0f;
        a[0] = a[1] = a[2] = a[3] = av;
    } else if ((flags & TIG_ART_BLT_BLEND_ALPHA_LERP_X) != 0) {
        float al = (float)blit_info->alpha[0] / 255.0f;
        float ar = (float)blit_info->alpha[1] / 255.0f;
        a[0] = a[3] = al;
        a[1] = a[2] = ar;
    } else if ((flags & TIG_ART_BLT_BLEND_ALPHA_LERP_Y) != 0) {
        float at = (float)blit_info->alpha[0] / 255.0f;
        float ab = (float)blit_info->alpha[3] / 255.0f;
        a[0] = a[1] = at;
        a[2] = a[3] = ab;
    } else if ((flags & TIG_ART_BLT_BLEND_ALPHA_LERP_BOTH) != 0) {
        a[0] = (float)blit_info->alpha[0] / 255.0f;
        a[1] = (float)blit_info->alpha[1] / 255.0f;
        a[2] = (float)blit_info->alpha[2] / 255.0f;
        a[3] = (float)blit_info->alpha[3] / 255.0f;
    }

    // Resolve per-corner RGB lighting color.
    if ((flags & TIG_ART_BLT_BLEND_COLOR_LERP) != 0 && blit_info->field_14 != NULL) {
        SDL_FColor lc0 = tig_color_to_fcolor(blit_info->field_14[0], 1.0f);
        SDL_FColor lc1 = tig_color_to_fcolor(blit_info->field_14[1], 1.0f);
        SDL_FColor lc2 = tig_color_to_fcolor(blit_info->field_14[2], 1.0f);
        SDL_FColor lc3 = tig_color_to_fcolor(blit_info->field_14[3], 1.0f);
        if (blit_info->field_18 != NULL && blit_info->field_18->width > 0 && blit_info->field_18->height > 0) {
            const TigRect* lr = blit_info->field_18;
            float tx0 = SDL_clamp((float)(src.x - lr->x) / (float)lr->width, 0.0f, 1.0f);
            float ty0 = SDL_clamp((float)(src.y - lr->y) / (float)lr->height, 0.0f, 1.0f);
            float tx1 = SDL_clamp((float)(src.x + src.width - lr->x) / (float)lr->width, 0.0f, 1.0f);
            float ty1 = SDL_clamp((float)(src.y + src.height - lr->y) / (float)lr->height, 0.0f, 1.0f);
            c[0] = tig_fcolor_bilerp(lc0, lc1, lc2, lc3, tx0, ty0);
            c[1] = tig_fcolor_bilerp(lc0, lc1, lc2, lc3, tx1, ty0);
            c[2] = tig_fcolor_bilerp(lc0, lc1, lc2, lc3, tx1, ty1);
            c[3] = tig_fcolor_bilerp(lc0, lc1, lc2, lc3, tx0, ty1);
        } else {
            c[0] = lc0;
            c[1] = lc1;
            c[2] = lc2;
            c[3] = lc3;
        }
    } else if ((flags & TIG_ART_BLT_BLEND_COLOR_CONST) != 0) {
        SDL_FColor cc = tig_color_to_fcolor(blit_info->color, 1.0f);
        c[0] = c[1] = c[2] = c[3] = cc;
    } else if ((flags & TIG_ART_BLT_BLEND_COLOR_ARRAY) != 0 && blit_info->field_14 != NULL) {
        int x0 = SDL_clamp(src.x, 0, entry->orig_w - 1);
        int x1 = SDL_clamp(src.x + src.width - 1, 0, entry->orig_w - 1);
        SDL_FColor cl = tig_color_to_fcolor(blit_info->field_14[x0], 1.0f);
        SDL_FColor cr = tig_color_to_fcolor(blit_info->field_14[x1], 1.0f);
        c[0] = c[3] = cl;
        c[1] = c[2] = cr;
    } else if ((flags & (TIG_ART_BLT_PALETTE_ORIGINAL | TIG_ART_BLT_PALETTE_OVERRIDE)) != 0) {
        SDL_FColor w = { 1.0f, 1.0f, 1.0f, 1.0f };
        c[0] = c[1] = c[2] = c[3] = w;
    } else {
        SDL_FColor amb = tig_color_to_fcolor(tig_art_ambient_tint_get(blit_info->art_id), 1.0f);
        c[0] = c[1] = c[2] = c[3] = amb;
    }

    for (i = 0; i < 4; i++) {
        c[i].a = a[i];
    }

    cmd = tig_world_hd_cmd_push();
    if (cmd == NULL) {
        return;
    }
    cmd->type = TIG_WORLD_HD_CMD_ART;
    cmd->u.art.tex = entry->tex;
    cmd->u.art.art_id = blit_info->art_id;
    cmd->u.art.cache_key = entry->key;
    cmd->u.art.orig_w = entry->orig_w;
    cmd->u.art.orig_h = entry->orig_h;
    cmd->u.art.src_rect = src;
    cmd->u.art.dst_rect = dst;
    cmd->u.art.flags = flags;
    SDL_memcpy(cmd->u.art.c, c, sizeof(c));
    cmd->u.art.blend = blend;
}

void tig_video_world_hd_vbuf_blit(TigVideoBuffer* src_vbuf, const TigRect* src_rect, const TigRect* dst_rect, uint8_t alpha)
{
    TigWorldHdCmd* cmd;
    SDL_Surface* snap;
    SDL_Surface* src_surf;
    int sx, sy, sw, sh;
    bool has_ck;
    uint32_t ck = 0;
    int x, y;

    if (!tig_video_world_hd_active() || src_vbuf == NULL || src_vbuf->surface == NULL || dst_rect == NULL) {
        return;
    }

    src_surf = src_vbuf->surface;
    sx = src_rect != NULL ? src_rect->x : 0;
    sy = src_rect != NULL ? src_rect->y : 0;
    sw = src_rect != NULL ? src_rect->width : src_surf->w;
    sh = src_rect != NULL ? src_rect->height : src_surf->h;
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > src_surf->w) sw = src_surf->w - sx;
    if (sy + sh > src_surf->h) sh = src_surf->h - sy;
    if (sw <= 0 || sh <= 0) {
        return;
    }

    snap = SDL_CreateSurface(sw, sh, SDL_PIXELFORMAT_ARGB8888);
    if (snap == NULL) {
        return;
    }

    has_ck = (src_vbuf->flags & TIG_VIDEO_BUFFER_COLOR_KEY) != 0;
    ck = src_vbuf->color_key & 0x00FFFFFFu;

    if (SDL_LockSurface(src_surf)) {
        if (SDL_LockSurface(snap)) {
            for (y = 0; y < sh; y++) {
                const uint32_t* sp = (const uint32_t*)((const uint8_t*)src_surf->pixels + (sy + y) * src_surf->pitch) + sx;
                uint32_t* dp = (uint32_t*)((uint8_t*)snap->pixels + y * snap->pitch);
                for (x = 0; x < sw; x++) {
                    uint32_t px = sp[x] & 0x00FFFFFFu;
                    if (has_ck && px == ck) {
                        dp[x] = 0x00000000u;
                    } else {
                        dp[x] = 0xFF000000u | px;
                    }
                }
            }
            SDL_UnlockSurface(snap);
        }
        SDL_UnlockSurface(src_surf);
    }

    cmd = tig_world_hd_cmd_push();
    if (cmd == NULL) {
        SDL_DestroySurface(snap);
        return;
    }
    cmd->type = TIG_WORLD_HD_CMD_VBUF;
    cmd->u.vbuf.surf = snap;
    cmd->u.vbuf.dst_rect = *dst_rect;
    cmd->u.vbuf.alpha = alpha;
}

static void tig_video_world_hd_flush(void)
{
    SDL_Renderer* renderer = tig_video_state.renderer;
    int i;
    static const int indices[6] = { 0, 1, 2, 0, 2, 3 };

    bool do_hd = tig_video_state.world_hd && tig_video_state.world_hd_tex != NULL;
    bool do_water = tig_video_state.water_fx > 0.0f && tig_video_state.water_mask_tex != NULL;

    tig_world_hd_frame_counter++;
    if (tig_world_hd_cmd_count == 0) {
        return;
    }

    SDL_SetGPURenderState(renderer, NULL);

    if (do_hd) {
    SDL_SetRenderTarget(renderer, tig_video_state.world_hd_tex);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

    for (i = 0; i < tig_world_hd_cmd_count; i++) {
        TigWorldHdCmd* cmd = &tig_world_hd_cmds[i];
        switch (cmd->type) {
        case TIG_WORLD_HD_CMD_FILL: {
            SDL_FRect r;
            r.x = (float)(cmd->u.fill.rect.x * 2);
            r.y = (float)(cmd->u.fill.rect.y * 2);
            r.w = (float)(cmd->u.fill.rect.width * 2);
            r.h = (float)(cmd->u.fill.rect.height * 2);
            SDL_SetRenderDrawColor(renderer, cmd->u.fill.r, cmd->u.fill.g, cmd->u.fill.b, 255);
            SDL_RenderFillRect(renderer, &r);
            break;
        }
        case TIG_WORLD_HD_CMD_SCROLL: {
            int dx2 = cmd->u.scroll.dx * 2;
            int dy2 = cmd->u.scroll.dy * 2;
            SDL_FRect src_r = { 0.0f, 0.0f, (float)tig_video_state.world_hd_w, (float)tig_video_state.world_hd_h };
            SDL_FRect dst_r = { 0.0f, 0.0f, (float)tig_video_state.world_hd_w, (float)tig_video_state.world_hd_h };

            if (dx2 < 0) {
                src_r.x -= (float)dx2;
                src_r.w += (float)dx2;
                dst_r.w += (float)dx2;
            } else {
                dst_r.x += (float)dx2;
                dst_r.w -= (float)dx2;
                src_r.w -= (float)dx2;
            }
            if (dy2 < 0) {
                src_r.y -= (float)dy2;
                src_r.h += (float)dy2;
                dst_r.h += (float)dy2;
            } else {
                dst_r.y += (float)dy2;
                dst_r.h -= (float)dy2;
                src_r.h -= (float)dy2;
            }

            if (src_r.w > 0.0f && src_r.h > 0.0f) {
                SDL_SetRenderTarget(renderer, tig_video_state.world_hd_scratch);
                SDL_RenderTexture(renderer, tig_video_state.world_hd_tex, &src_r, &src_r);
                SDL_SetRenderTarget(renderer, tig_video_state.world_hd_tex);
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                SDL_RenderClear(renderer);
                SDL_RenderTexture(renderer, tig_video_state.world_hd_scratch, &src_r, &dst_r);
            } else {
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                SDL_RenderClear(renderer);
            }
            break;
        }
        case TIG_WORLD_HD_CMD_ART: {
            SDL_Vertex verts[4];
            float inv_w = 1.0f / (float)cmd->u.art.orig_w;
            float inv_h = 1.0f / (float)cmd->u.art.orig_h;
            float u0 = (float)cmd->u.art.src_rect.x * inv_w;
            float u1 = (float)(cmd->u.art.src_rect.x + cmd->u.art.src_rect.width) * inv_w;
            float v0 = (float)cmd->u.art.src_rect.y * inv_h;
            float v1 = (float)(cmd->u.art.src_rect.y + cmd->u.art.src_rect.height) * inv_h;
            unsigned int flip = cmd->u.art.flags & (TIG_ART_BLT_FLIP_X | TIG_ART_BLT_FLIP_Y);
            if ((tig_art_id_flags_get(cmd->u.art.art_id) & 1) != 0) {
                flip ^= TIG_ART_BLT_FLIP_X;
            }
            if ((flip & TIG_ART_BLT_FLIP_X) != 0) {
                u0 = 1.0f - u0;
                u1 = 1.0f - u1;
            }
            if ((flip & TIG_ART_BLT_FLIP_Y) != 0) {
                v0 = 1.0f - v0;
                v1 = 1.0f - v1;
            }

            float x0 = (float)(cmd->u.art.dst_rect.x * 2);
            float y0 = (float)(cmd->u.art.dst_rect.y * 2);
            float x1 = (float)((cmd->u.art.dst_rect.x + cmd->u.art.dst_rect.width) * 2);
            float y1 = (float)((cmd->u.art.dst_rect.y + cmd->u.art.dst_rect.height) * 2);

            verts[0].position.x = x0; verts[0].position.y = y0;
            verts[0].tex_coord.x = u0; verts[0].tex_coord.y = v0;
            verts[0].color = cmd->u.art.c[0];

            verts[1].position.x = x1; verts[1].position.y = y0;
            verts[1].tex_coord.x = u1; verts[1].tex_coord.y = v0;
            verts[1].color = cmd->u.art.c[1];

            verts[2].position.x = x1; verts[2].position.y = y1;
            verts[2].tex_coord.x = u1; verts[2].tex_coord.y = v1;
            verts[2].color = cmd->u.art.c[2];

            verts[3].position.x = x0; verts[3].position.y = y1;
            verts[3].tex_coord.x = u0; verts[3].tex_coord.y = v1;
            verts[3].color = cmd->u.art.c[3];

            SDL_SetTextureBlendMode(cmd->u.art.tex, cmd->u.art.blend);
            SDL_RenderGeometry(renderer, cmd->u.art.tex, verts, 4, indices, 6);
            break;
        }
        case TIG_WORLD_HD_CMD_VBUF: {
            if (cmd->u.vbuf.surf != NULL) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, cmd->u.vbuf.surf);
                if (t != NULL) {
                    SDL_FRect dst_r;
                    dst_r.x = (float)(cmd->u.vbuf.dst_rect.x * 2);
                    dst_r.y = (float)(cmd->u.vbuf.dst_rect.y * 2);
                    dst_r.w = (float)(cmd->u.vbuf.dst_rect.width * 2);
                    dst_r.h = (float)(cmd->u.vbuf.dst_rect.height * 2);
                    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
                    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureAlphaMod(t, cmd->u.vbuf.alpha);
                    SDL_RenderTexture(renderer, t, NULL, &dst_r);
                    SDL_DestroyTexture(t);
                }
            }
            break;
        }
        }
    }
    tig_video_state.world_hd_has_drawn = true;
    } // end do_hd

    // REMASTER: GPU alpha-channel water mask pass (1x world size).
    // Water tiles write alpha = 1.0; opaque non-water sprites (bridges, piers, walls,
    // wading characters) erase alpha -> 0.0 for pixel-accurate silhouettes.
    if (do_water) {
        static SDL_BlendMode water_add_blend = SDL_BLENDMODE_INVALID;
        static SDL_BlendMode water_erase_blend = SDL_BLENDMODE_INVALID;
        if (water_add_blend == SDL_BLENDMODE_INVALID) {
            water_add_blend = SDL_ComposeCustomBlendMode(
                SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD,
                SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
            water_erase_blend = SDL_ComposeCustomBlendMode(
                SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD,
                SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        }

        SDL_SetRenderTarget(renderer, tig_video_state.water_mask_tex);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

        for (i = 0; i < tig_world_hd_cmd_count; i++) {
            TigWorldHdCmd* cmd = &tig_world_hd_cmds[i];
            switch (cmd->type) {
            case TIG_WORLD_HD_CMD_FILL: {
                SDL_FRect r;
                r.x = (float)cmd->u.fill.rect.x;
                r.y = (float)cmd->u.fill.rect.y;
                r.w = (float)cmd->u.fill.rect.width;
                r.h = (float)cmd->u.fill.rect.height;
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
                SDL_RenderFillRect(renderer, &r);
                break;
            }
            case TIG_WORLD_HD_CMD_SCROLL: {
                int dx = cmd->u.scroll.dx;
                int dy = cmd->u.scroll.dy;
                SDL_FRect src_r = { 0.0f, 0.0f, (float)tig_video_state.world_width, (float)tig_video_state.world_height };
                SDL_FRect dst_r = { 0.0f, 0.0f, (float)tig_video_state.world_width, (float)tig_video_state.world_height };
                if (dx < 0) { src_r.x -= (float)dx; src_r.w += (float)dx; dst_r.w += (float)dx; }
                else { dst_r.x += (float)dx; dst_r.w -= (float)dx; src_r.w -= (float)dx; }
                if (dy < 0) { src_r.y -= (float)dy; src_r.h += (float)dy; dst_r.h += (float)dy; }
                else { dst_r.y += (float)dy; dst_r.h -= (float)dy; src_r.h -= (float)dy; }
                if (src_r.w > 0.0f && src_r.h > 0.0f) {
                    SDL_SetRenderTarget(renderer, tig_video_state.water_mask_scratch);
                    SDL_RenderTexture(renderer, tig_video_state.water_mask_tex, &src_r, &src_r);
                    SDL_SetRenderTarget(renderer, tig_video_state.water_mask_tex);
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
                    SDL_RenderClear(renderer);
                    SDL_RenderTexture(renderer, tig_video_state.water_mask_scratch, &src_r, &dst_r);
                } else {
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
                    SDL_RenderClear(renderer);
                }
                break;
            }
            case TIG_WORLD_HD_CMD_ART: {
                bool is_water = (tig_world_water_checker != NULL && tig_world_water_checker(cmd->u.art.art_id));
                bool is_occluder = (!is_water && cmd->u.art.blend == SDL_BLENDMODE_BLEND && cmd->u.art.c[0].a > 0.6f);
                if (!is_water && !is_occluder) {
                    break;
                }
                SDL_Vertex verts[4];
                float inv_w = 1.0f / (float)cmd->u.art.orig_w;
                float inv_h = 1.0f / (float)cmd->u.art.orig_h;
                float u0 = (float)cmd->u.art.src_rect.x * inv_w;
                float u1 = (float)(cmd->u.art.src_rect.x + cmd->u.art.src_rect.width) * inv_w;
                float v0 = (float)cmd->u.art.src_rect.y * inv_h;
                float v1 = (float)(cmd->u.art.src_rect.y + cmd->u.art.src_rect.height) * inv_h;
                unsigned int flip = cmd->u.art.flags & (TIG_ART_BLT_FLIP_X | TIG_ART_BLT_FLIP_Y);
                if ((tig_art_id_flags_get(cmd->u.art.art_id) & 1) != 0) {
                    flip ^= TIG_ART_BLT_FLIP_X;
                }
                if ((flip & TIG_ART_BLT_FLIP_X) != 0) { u0 = 1.0f - u0; u1 = 1.0f - u1; }
                if ((flip & TIG_ART_BLT_FLIP_Y) != 0) { v0 = 1.0f - v0; v1 = 1.0f - v1; }

                float x0 = (float)cmd->u.art.dst_rect.x;
                float y0 = (float)cmd->u.art.dst_rect.y;
                float x1 = (float)(cmd->u.art.dst_rect.x + cmd->u.art.dst_rect.width);
                float y1 = (float)(cmd->u.art.dst_rect.y + cmd->u.art.dst_rect.height);
                SDL_FColor wc = { 1.0f, 1.0f, 1.0f, 1.0f };

                verts[0].position.x = x0; verts[0].position.y = y0; verts[0].tex_coord.x = u0; verts[0].tex_coord.y = v0; verts[0].color = wc;
                verts[1].position.x = x1; verts[1].position.y = y0; verts[1].tex_coord.x = u1; verts[1].tex_coord.y = v0; verts[1].color = wc;
                verts[2].position.x = x1; verts[2].position.y = y1; verts[2].tex_coord.x = u1; verts[2].tex_coord.y = v1; verts[2].color = wc;
                verts[3].position.x = x0; verts[3].position.y = y1; verts[3].tex_coord.x = u0; verts[3].tex_coord.y = v1; verts[3].color = wc;

                SDL_SetTextureBlendMode(cmd->u.art.tex, is_water ? water_add_blend : water_erase_blend);
                SDL_RenderGeometry(renderer, cmd->u.art.tex, verts, 4, indices, 6);
                break;
            }
            default:
                break;
            }
        }
    }

    SDL_SetRenderTarget(renderer, NULL);
    tig_world_hd_cmds_clear();
}

// 0x524830
bool sub_524830(void)
{
    int bpp;
    Uint32 r;
    Uint32 g;
    Uint32 b;
    Uint32 a;

    // REMASTER: Colors are always built for XRGB8888, the format of every
    // video buffer. The screen surface itself is ARGB8888 in layered mode, but
    // game colors (and color keys) must not carry alpha bits.
    if (!SDL_GetMasksForPixelFormat(SDL_PIXELFORMAT_XRGB8888, &bpp, &r, &g, &b, &a)) {
        return false;
    }

    if (tig_color_set_rgba_settings(r, g, b, a) != TIG_OK) {
        return false;
    }

    return true;
}

// 0x525250
int tig_video_screenshot_make_internal(int key)
{
    int rc;
    int index;
    char path[TIG_MAX_PATH];
    TigRect rect;

    if (tig_video_screenshot_key != key) {
        return TIG_ERR_GENERIC;
    }

    for (index = 0; index < INT_MAX; index++) {
        SDL_snprintf(path, sizeof(path), "screen%04d.bmp", index);
        if (!tig_file_exists(path, NULL)) {
            break;
        }
    }

    if (index == INT_MAX) {
        return TIG_ERR_IO;
    }

    // REMASTER: With the smooth filter or WorldHD, capture the final GPU picture
    // on the next frame so PrintScreen shows exactly what is on screen.
    if (tig_video_state.upscale_filter == 1 || tig_video_state.world_hd) {
        tig_video_capture_request(path);
        return TIG_OK;
    }

    // REMASTER: In layered mode the screen surface only holds the interface;
    // compose the world and the interface the same way the screen shows them.
    if (tig_video_state.layered
        && tig_video_state.world_buffer != NULL
        && tig_video_state.world_visible
        && tig_video_state.world_suppressed == 0) {
        SDL_Surface* composite = SDL_CreateSurface(tig_video_state.world_width,
            tig_video_state.world_height,
            SDL_PIXELFORMAT_XRGB8888);
        if (composite == NULL) {
            return TIG_ERR_GENERIC;
        }

        SDL_BlendMode old_blend_mode = SDL_BLENDMODE_NONE;

        SDL_BlitSurface(tig_video_state.world_buffer->surface, NULL, composite, NULL);
        SDL_GetSurfaceBlendMode(tig_video_state.surface, &old_blend_mode);
        SDL_SetSurfaceBlendMode(tig_video_state.surface, SDL_BLENDMODE_BLEND);
        SDL_BlitSurfaceScaled(tig_video_state.surface, NULL, composite, NULL, SDL_SCALEMODE_LINEAR);
        SDL_SetSurfaceBlendMode(tig_video_state.surface, old_blend_mode);

        rect.x = 0;
        rect.y = 0;
        rect.width = composite->w;
        rect.height = composite->h;

        rc = tig_video_buffer_data_to_bmp(composite, &rect, path);
        SDL_DestroySurface(composite);

        return rc;
    }

    rect.x = 0;
    rect.y = 0;
    rect.width = tig_video_state.surface->w;
    rect.height = tig_video_state.surface->h;

    rc = tig_video_buffer_data_to_bmp(tig_video_state.surface, &rect, path);

    return rc;
}

// 0x525ED0
int tig_video_buffer_data_to_bmp(SDL_Surface* surface, TigRect* rect, const char* file_name)
{
    SDL_Surface* intermediate_surface;
    SDL_IOStream* io;
    int rc;

    io = tig_file_io_open(file_name, "wb");
    if (io == NULL) {
        return TIG_ERR_IO;
    }

    if (rect->x == 0
        && rect->y == 0
        && rect->width == surface->w
        && rect->height == surface->h) {
        intermediate_surface = surface;
    } else {
        SDL_Rect blit_rect;

        intermediate_surface = SDL_CreateSurface(rect->width, rect->height, surface->format);
        if (intermediate_surface == NULL) {
            SDL_CloseIO(io);
            return TIG_ERR_GENERIC;
        }

        blit_rect.x = rect->x;
        blit_rect.y = rect->y;
        blit_rect.w = rect->width;
        blit_rect.h = rect->height;

        if (!SDL_BlitSurface(surface, &blit_rect, intermediate_surface, &blit_rect)) {
            SDL_DestroySurface(intermediate_surface);
            SDL_CloseIO(io);
            return TIG_ERR_GENERIC;
        }
    }

    rc = TIG_OK;
    if (!SDL_SaveBMP_IO(intermediate_surface, io, true)) {
        rc = TIG_ERR_IO;
    }

    if (intermediate_surface != surface) {
        SDL_DestroySurface(intermediate_surface);
    }

    return rc;
}
