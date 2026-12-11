#include "tig/window.h"

#include <ctype.h>

#include "tig/art.h"
#include "tig/bmp.h"
#include "tig/button.h"
#include "tig/color.h"
#include "tig/core.h"
#include "tig/debug.h"
#include "tig/font.h"
#include "tig/mouse.h"
#include "tig/rect.h"
#include "tig/video.h"

#define TIG_WINDOW_MAX 50
#define TIG_WINDOW_BUTTON_MAX 200

// The following constants define layout and visual style of modal dialog
// created by `tig_window_modal_dialog`.
//
// NOTE: For engine-like thing like TIG it's too much hardcoded stuff. Either
// it should not be part of the engine at all, or at least art ids should be
// externalized into `TigWindowModalDialogInfo`.

#define MODAL_DIALOG_WIDTH 325
#define MODAL_DIALOG_HEIGHT 136

#define MODAL_DIALOG_TEXT_X 30
#define MODAL_DIALOG_TEXT_Y 14
#define MODAL_DIALOG_TEXT_WIDTH 265
#define MODAL_DIALOG_TEXT_HEIGHT 65

#define MODAL_DIALOG_CENTER_BUTTON_X 149
#define MODAL_DIALOG_CENTER_BUTTON_Y 102

#define MODAL_DIALOG_OK_BUTTON_X 73
#define MODAL_DIALOG_OK_BUTTON_Y 102

#define MODAL_DIALOG_CANCEL_BUTTON_X 225
#define MODAL_DIALOG_CANCEL_BUTTON_Y 102

#define MODAL_DIALOG_FONT_ART_NUM 229
#define MODAL_DIALOG_BACKGROUND_ART_NUM 822
#define MODAL_DIALOG_OK_BUTTON_ART_NUM 823
#define MODAL_DIALOG_CANCEL_BUTTON_ART_NUM 824

typedef enum TigWindowUsage {
    TIG_WINDOW_USAGE_FREE = 1 << 0,
} TigWindowUsafe;

typedef struct TigWindow {
    /* 0000 */ unsigned int usage;
    /* 0004 */ unsigned int flags;
    /* 0008 */ TigRect frame;
    /* 0018 */ TigRect bounds;
    /* 0028 */ unsigned int background_color;
    /* 002C */ unsigned int color_key;
    /* 0030 */ TigVideoBuffer* video_buffer;
    /* 0034 */ TigVideoBuffer* secondary_video_buffer;
    /* 0038 */ int num_buttons;
    /* 003C */ tig_button_handle_t buttons[TIG_WINDOW_BUTTON_MAX];
    /* 035C */ TigWindowMessageFilterFunc message_filter;

    // REMASTER: HD interface buffer (see `TigInitInfo::ui_hd`). Everything
    // drawn into `video_buffer` is mirrored here at `tig_window_hd_scale`
    // times the size; the screen is composed from these. `hd_legacy` windows
    // were handed their raw buffer (`tig_window_vbid_get`), so their HD buffer
    // is rebuilt from `video_buffer` whenever they are composed.
    TigVideoBuffer* hd_buffer;
    bool hd_legacy;
} TigWindow;

static int tig_window_free_index(void);
static int tig_window_handle_to_index(tig_window_handle_t window_handle);
static tig_window_handle_t tig_window_index_to_handle(int window_index);
static void push_window_stack(tig_window_handle_t window_handle);
static bool pop_window_stack(tig_window_handle_t window_handle);
static bool tig_window_modal_dialog_message_filter(TigMessage* msg);
static void tig_window_modal_dialog_close(void);
static void tig_window_modal_dialog_refresh(TigRect* rect);
static bool tig_window_modal_dialog_create_buttons(int type, tig_window_handle_t window_handle);
static bool tig_window_modal_dialog_init(void);
static void tig_window_modal_dialog_exit(void);

// 0x5BED98
static tig_window_handle_t tig_window_modal_dialog_window_handle = TIG_WINDOW_HANDLE_INVALID;

// 0x5BEDA0
static TigRect tig_window_modal_dialog_bounds = { 0, 0, MODAL_DIALOG_WIDTH, MODAL_DIALOG_HEIGHT };

// 0x604758
static TigWindowModalDialogInfo tig_window_modal_dialog_info;

// 0x604778
static TigWindow windows[TIG_WINDOW_MAX];

// 0x60F038
static tig_button_handle_t tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_COUNT];

// 0x60F040
static TigWindowModalDialogChoice tig_message_modal_dialog_choice;

// 0x60F044
static tig_window_handle_t tig_window_stack[TIG_WINDOW_MAX];

// 0x60F10C
static int tig_window_ctx_flags;

// 0x60F110
static TigRect tig_window_screen_rect;

// 0x60F124
static bool tig_window_initialized;

// 0x60F128
static int tig_window_num_windows;

// 0x60F12C
static TigRectListNode* tig_window_dirty_rects;

// 0x60F130
static tig_font_handle_t tig_window_modal_dialog_font;

// REMASTER: World layer size (0 when layered rendering is off).
static int tig_window_world_width;
static int tig_window_world_height;

// REMASTER: Whether `win` lives on the separate world layer.
static bool tig_window_is_world(TigWindow* win)
{
    return (win->flags & TIG_WINDOW_WORLD) != 0 && tig_window_world_width > 0;
}

// REMASTER: The window on the world layer, or NULL.
static TigWindow* tig_window_world_win;

// REMASTER: HD interface buffers ---------------------------------------------

static int tig_window_hd_scale;

// Mirrors `rect` (window coordinates) of the window's buffer into its HD
// buffer, enlarged. This keeps the HD buffer exact for every drawing path; HD
// art is drawn on top of it afterwards where available.
static void tig_window_hd_sync(TigWindow* win, const TigRect* rect)
{
    TigRect src_rect;
    TigRect dst_rect;

    if (win->hd_buffer == NULL) {
        return;
    }

    if (rect == NULL) {
        src_rect = win->bounds;
    } else if (tig_rect_intersection(rect, &(win->bounds), &src_rect) != TIG_OK) {
        return;
    }

    dst_rect.x = src_rect.x * tig_window_hd_scale;
    dst_rect.y = src_rect.y * tig_window_hd_scale;
    dst_rect.width = src_rect.width * tig_window_hd_scale;
    dst_rect.height = src_rect.height * tig_window_hd_scale;

    tig_video_buffer_copy_scaled(win->video_buffer, &src_rect, win->hd_buffer, &dst_rect);
}

// HD art: `hd\<art path without extension>_f<frame>.bmp` (32-bit with alpha,
// exactly `tig_window_hd_scale` times the frame size), loaded on first use and
// cached by art id (missing files are cached too).
#define TIG_WINDOW_HD_ART_CACHE_SIZE 8192

typedef struct TigWindowHdArt {
    tig_art_id_t art_id;
    bool used;
    SDL_Surface* surface;
} TigWindowHdArt;

// The game is a 32-bit process: when the loaded frames exceed this budget the
// whole cache is dropped and frames are reloaded on demand (surfaces are only
// used while blitting, never kept elsewhere).
#define TIG_WINDOW_HD_ART_CACHE_BUDGET (192 * 1024 * 1024)

static TigWindowHdArt tig_window_hd_art_cache[TIG_WINDOW_HD_ART_CACHE_SIZE];
static size_t tig_window_hd_art_cache_bytes;
static int tig_window_hd_art_cache_count;

static void tig_window_hd_art_cache_clear(void)
{
    int index;

    for (index = 0; index < TIG_WINDOW_HD_ART_CACHE_SIZE; index++) {
        if (tig_window_hd_art_cache[index].surface != NULL) {
            SDL_DestroySurface(tig_window_hd_art_cache[index].surface);
        }
        tig_window_hd_art_cache[index].surface = NULL;
        tig_window_hd_art_cache[index].used = false;
    }

    tig_window_hd_art_cache_bytes = 0;
    tig_window_hd_art_cache_count = 0;
}

static SDL_Surface* tig_window_hd_art_load(tig_art_id_t art_id)
{
    char art_path[TIG_MAX_PATH];
    char hd_path[TIG_MAX_PATH];
    char* dot;
    SDL_Surface* loaded;
    SDL_Surface* converted;
    int rotation;

    if (tig_art_path_get(art_id, art_path, sizeof(art_path)) != TIG_OK) {
        return NULL;
    }

    dot = strrchr(art_path, '.');
    if (dot != NULL) {
        *dot = '\0';
    }

    rotation = tig_art_id_rotation_get(art_id);
    if (rotation > 0) {
        SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_r%d_f%d.bmp", art_path, rotation, tig_art_id_frame_get(art_id));
    } else {
        SDL_snprintf(hd_path, sizeof(hd_path), "hd\\%s_f%d.bmp", art_path, tig_art_id_frame_get(art_id));
    }

#ifndef _WIN32
    for (dot = hd_path; *dot != '\0'; dot++) {
        if (*dot == '\\') {
            *dot = '/';
        }
    }
#endif

    loaded = SDL_LoadBMP(hd_path);
    if (loaded == NULL) {
        return NULL;
    }

    converted = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(loaded);
    if (converted != NULL) {
        SDL_SetSurfaceBlendMode(converted, SDL_BLENDMODE_BLEND);

        // REMASTER: Dark interface theme, same recoloring as the palettes.
        if (tig_art_interface_dark_get()
            && tig_art_type(art_id) == TIG_ART_TYPE_INTERFACE
            && SDL_LockSurface(converted)) {
            int x;
            int y;

            for (y = 0; y < converted->h; y++) {
                Uint32* row = (Uint32*)((Uint8*)converted->pixels + y * converted->pitch);
                for (x = 0; x < converted->w; x++) {
                    Uint32 pixel = row[x];
                    int red = (int)((pixel >> 16) & 0xFF);
                    int green = (int)((pixel >> 8) & 0xFF);
                    int blue = (int)(pixel & 0xFF);

                    if ((pixel >> 24) == 0) {
                        continue;
                    }

                    tig_art_dark_rgb(&red, &green, &blue);
                    row[x] = (pixel & 0xFF000000u) | ((Uint32)red << 16) | ((Uint32)green << 8) | (Uint32)blue;
                }
            }
            SDL_UnlockSurface(converted);
        }
    }

    return converted;
}

static SDL_Surface* tig_window_hd_art_get(tig_art_id_t art_id)
{
    // REMASTER: Reload HD art after the interface theme changed.
    static bool cached_dark;
    if (cached_dark != tig_art_interface_dark_get()) {
        cached_dark = tig_art_interface_dark_get();
        tig_window_hd_art_cache_clear();
    }

    unsigned int index = (art_id * 2654435761u) % TIG_WINDOW_HD_ART_CACHE_SIZE;
    unsigned int probe;

    if (tig_window_hd_art_cache_bytes > TIG_WINDOW_HD_ART_CACHE_BUDGET
        || tig_window_hd_art_cache_count >= TIG_WINDOW_HD_ART_CACHE_SIZE / 2) {
        tig_window_hd_art_cache_clear();
    }

    for (probe = 0; probe < TIG_WINDOW_HD_ART_CACHE_SIZE; probe++) {
        TigWindowHdArt* entry = &(tig_window_hd_art_cache[(index + probe) % TIG_WINDOW_HD_ART_CACHE_SIZE]);

        if (!entry->used) {
            entry->used = true;
            entry->art_id = art_id;
            entry->surface = tig_window_hd_art_load(art_id);
            tig_window_hd_art_cache_count++;
            if (entry->surface != NULL) {
                tig_window_hd_art_cache_bytes += (size_t)entry->surface->pitch * entry->surface->h;
            }
            return entry->surface;
        }

        if (entry->art_id == art_id) {
            return entry->surface;
        }
    }

    return NULL;
}

// Draws the HD version of an art blit into the window's HD buffer, if the
// blit is a plain copy and an HD frame exists. Returns false when the caller
// should mirror the normal result instead.
static bool tig_window_hd_art_blit(TigWindow* win, TigArtBlitInfo* blit_info)
{
    SDL_Surface* surface;
    TigRect src_rect;
    TigRect dst_rect;
    int scale = tig_window_hd_scale;

    if (win->hd_buffer == NULL
        || blit_info->src_rect == NULL
        || blit_info->dst_rect == NULL
        || (blit_info->flags & ~TIG_ART_BLT_PALETTE_ORIGINAL) != 0
        || tig_art_id_palette_get(blit_info->art_id) != 0
        || blit_info->src_rect->width != blit_info->dst_rect->width
        || blit_info->src_rect->height != blit_info->dst_rect->height) {
        return false;
    }

    surface = tig_window_hd_art_get(blit_info->art_id);
    if (surface == NULL) {
        return false;
    }

    src_rect.x = blit_info->src_rect->x * scale;
    src_rect.y = blit_info->src_rect->y * scale;
    src_rect.width = blit_info->src_rect->width * scale;
    src_rect.height = blit_info->src_rect->height * scale;

    dst_rect.x = blit_info->dst_rect->x * scale;
    dst_rect.y = blit_info->dst_rect->y * scale;
    dst_rect.width = blit_info->dst_rect->width * scale;
    dst_rect.height = blit_info->dst_rect->height * scale;

    return tig_video_buffer_blit_surface(win->hd_buffer, surface, &src_rect, &dst_rect) == TIG_OK;
}

// Puts `src_rect` (window coordinates) of the window on the screen at
// `dst_rect` (interface space), from the HD buffer when there is one.
static void tig_window_hd_present(TigWindow* win, TigVideoBuffer* src_video_buffer, TigRect* src_rect, TigRect* dst_rect)
{
    TigRect hd_src_rect;

    if (win->hd_buffer == NULL || src_video_buffer != win->video_buffer) {
        tig_video_blit(src_video_buffer, src_rect, dst_rect);
        return;
    }

    if (win->hd_legacy) {
        tig_window_hd_sync(win, src_rect);
    }

    hd_src_rect.x = src_rect->x * tig_window_hd_scale;
    hd_src_rect.y = src_rect->y * tig_window_hd_scale;
    hd_src_rect.width = src_rect->width * tig_window_hd_scale;
    hd_src_rect.height = src_rect->height * tig_window_hd_scale;

    tig_video_blit(win->hd_buffer, &hd_src_rect, dst_rect);
}

static void tig_window_hd_create(TigWindow* win, TigVideoBufferCreateInfo* vb_create_info)
{
    TigVideoBufferCreateInfo hd_create_info;

    win->hd_buffer = NULL;
    win->hd_legacy = false;

    if (tig_window_hd_scale <= 1 || tig_window_is_world(win)) {
        return;
    }

    hd_create_info = *vb_create_info;
    hd_create_info.width *= tig_window_hd_scale;
    hd_create_info.height *= tig_window_hd_scale;

    if (tig_video_buffer_create(&hd_create_info, &(win->hd_buffer)) != TIG_OK) {
        win->hd_buffer = NULL;
        return;
    }

    tig_window_hd_sync(win, NULL);
}

void tig_window_screen_size(int* width_ptr, int* height_ptr)
{
    *width_ptr = tig_window_screen_rect.width;
    *height_ptr = tig_window_screen_rect.height;
}

void tig_window_screen_to_world(int* x_ptr, int* y_ptr)
{
    if (tig_window_world_width > 0) {
        // REMASTER: Exact inverse of the zoomed world view rect (supports both zoom-in and zoom-out).
        float sx;
        float sy;
        float sw;
        float sh;
        float nx = (float)*x_ptr / (float)tig_window_screen_rect.width;
        float ny = (float)*y_ptr / (float)tig_window_screen_rect.height;

        tig_video_world_view_rect_get(&sx, &sy, &sw, &sh);
        *x_ptr = (int)(sx + nx * sw);
        *y_ptr = (int)(sy + ny * sh);
    }
}

void tig_window_world_to_screen(int* x_ptr, int* y_ptr)
{
    if (tig_window_world_width > 0) {
        // REMASTER: Exact inverse of `tig_window_screen_to_world`.
        float sx;
        float sy;
        float sw;
        float sh;

        tig_video_world_view_rect_get(&sx, &sy, &sw, &sh);
        if (sw > 0.0f && sh > 0.0f) {
            *x_ptr = (int)SDL_floorf(((float)*x_ptr - sx) / sw * (float)tig_window_screen_rect.width + 0.5f);
            *y_ptr = (int)SDL_floorf(((float)*y_ptr - sy) / sh * (float)tig_window_screen_rect.height + 0.5f);
        }
    }
}

// 0x51CAD0
int tig_window_init(TigInitInfo* init_info)
{
    int index;

    tig_window_num_windows = 0;
    tig_window_dirty_rects = NULL;

    tig_window_screen_rect.x = 0;
    tig_window_screen_rect.y = 0;
    tig_window_screen_rect.width = init_info->width;
    tig_window_screen_rect.height = init_info->height;

    if (init_info->world_width > 0 && init_info->world_height > 0) {
        tig_window_world_width = init_info->world_width;
        tig_window_world_height = init_info->world_height;
    } else {
        tig_window_world_width = 0;
        tig_window_world_height = 0;
    }

    // REMASTER: The video module has decided the interface layer scale.
    tig_window_hd_scale = tig_video_ui_hd_scale_get();

    for (index = 0; index < TIG_WINDOW_MAX; index++) {
        windows[index].usage = TIG_WINDOW_USAGE_FREE;
    }

    tig_window_ctx_flags = init_info->flags;
    tig_window_initialized = true;

    return TIG_OK;
}

// 0x51CB30
void tig_window_exit(void)
{
    int window_index;
    tig_window_handle_t window_handle;
    TigRectListNode* curr;

    for (window_index = 0; window_index < TIG_WINDOW_MAX; window_index++) {
        if ((windows[window_index].usage & TIG_WINDOW_USAGE_FREE) == 0) {
            window_handle = tig_window_index_to_handle(window_index);
            tig_window_destroy(window_handle);
        }
    }

    while (tig_window_dirty_rects != NULL) {
        curr = tig_window_dirty_rects;
        tig_window_dirty_rects = curr->next;
        tig_rect_node_destroy(curr);
    }

    tig_window_initialized = false;
}

// 0x51CB90
int tig_window_create(TigWindowData* window_data, tig_window_handle_t* window_handle_ptr)
{
    int window_index;
    TigWindow* win;
    TigVideoBufferCreateInfo vb_create_info;
    int rc;

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    if (tig_window_num_windows >= TIG_WINDOW_MAX) {
        return TIG_ERR_OUT_OF_HANDLES;
    }

    window_index = tig_window_free_index();
    win = &(windows[window_index]);

    win->flags = window_data->flags;

    if ((window_data->flags & TIG_WINDOW_MODAL) != 0) {
        win->flags |= TIG_WINDOW_MESSAGE_FILTER;
    }

    win->message_filter = window_data->message_filter;
    win->frame = window_data->rect;
    win->bounds.x = 0;
    win->bounds.y = 0;
    win->bounds.width = window_data->rect.width;
    win->bounds.height = window_data->rect.height;
    win->background_color = window_data->background_color;
    win->color_key = window_data->color_key;
    win->num_buttons = 0;

    vb_create_info.flags = 0;

    if ((window_data->flags & TIG_WINDOW_TRANSPARENT) != 0) {
        vb_create_info.flags |= TIG_VIDEO_BUFFER_CREATE_COLOR_KEY;
    }

    if ((window_data->flags & TIG_WINDOW_VIDEO_MEMORY) != 0) {
        vb_create_info.flags |= TIG_VIDEO_BUFFER_CREATE_VIDEO_MEMORY;
    } else {
        vb_create_info.flags |= TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY;
    }

    if ((window_data->flags & TIG_WINDOW_RENDER_TARGET) != 0) {
        vb_create_info.flags |= TIG_VIDEO_BUFFER_CREATE_RENDER_TARGET;
    }

    vb_create_info.width = window_data->rect.width;
    vb_create_info.height = window_data->rect.height;
    vb_create_info.background_color = window_data->background_color;
    vb_create_info.color_key = window_data->color_key;

    rc = tig_video_buffer_create(&vb_create_info, &(win->video_buffer));
    if (rc != TIG_OK) {
        return rc;
    }

    // REMASTER: HD mirror of the buffer (interface windows only).
    tig_window_hd_create(win, &vb_create_info);

    if ((tig_window_ctx_flags & TIG_INITIALIZE_SCRATCH_BUFFER) != 0) {
        if ((window_data->flags & TIG_WINDOW_TRANSPARENT) != 0) {
            vb_create_info.flags &= ~TIG_VIDEO_BUFFER_CREATE_COLOR_KEY;

            rc = tig_video_buffer_create(&vb_create_info, &(win->secondary_video_buffer));
            if (rc != TIG_OK) {
                tig_video_buffer_destroy(win->video_buffer);
                return rc;
            }
        }
    }

    *window_handle_ptr = tig_window_index_to_handle(window_index);
    push_window_stack(*window_handle_ptr);

    // REMASTER: The world window's buffer is shown on the world layer.
    if (tig_window_is_world(win)) {
        tig_window_world_win = win;
        tig_video_world_buffer_set(win->video_buffer);
        tig_video_world_visible_set((win->flags & TIG_WINDOW_HIDDEN) == 0);
    }

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    win->usage = 0;

    return TIG_OK;
}

// 0x51CD30
int tig_window_destroy(tig_window_handle_t window_handle)
{
    int window_index;
    TigWindow* win;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_destroy: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    rc = tig_window_button_destroy(window_handle);
    if (rc != TIG_OK) {
        return rc;
    }

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    if (tig_window_is_world(win)) {
        if (tig_window_world_win == win) {
            tig_window_world_win = NULL;
        }
        tig_video_world_buffer_set(NULL);
        tig_video_world_visible_set(false);
    }

    tig_video_buffer_destroy(win->video_buffer);

    if (win->hd_buffer != NULL) {
        tig_video_buffer_destroy(win->hd_buffer);
        win->hd_buffer = NULL;
    }

    if ((tig_window_ctx_flags & TIG_INITIALIZE_SCRATCH_BUFFER) != 0
        && (win->flags & TIG_WINDOW_TRANSPARENT) != 0) {
        tig_video_buffer_destroy(win->secondary_video_buffer);
    }

    pop_window_stack(window_handle);

    win->usage = TIG_WINDOW_USAGE_FREE;

    return TIG_OK;
}

// 0x51CDE0
int tig_window_button_destroy(tig_window_handle_t window_handle)
{
    int window_index;
    TigWindow* win;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_button_destroy: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    while (win->num_buttons > 0) {
        rc = tig_button_destroy(win->buttons[0]);
        if (rc != TIG_OK) {
            return rc;
        }
    }

    return TIG_OK;
}

// 0x51CE50
int tig_window_message_filter_set(tig_window_handle_t window_handle, TigWindowMessageFilterFunc func)
{
    int window_index;
    TigWindow* win;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_message_filter_set: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    if (func == NULL) {
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if ((win->flags & TIG_WINDOW_MESSAGE_FILTER) == 0) {
        return TIG_ERR_INVALID_PARAM;
    }

    win->message_filter = func;

    return TIG_OK;
}

// 0x51CEB0
int tig_window_data(tig_window_handle_t window_handle, TigWindowData* window_data)
{
    int window_index;
    TigWindow* win;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_data: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    window_data->flags = win->flags;
    window_data->rect = win->frame;
    window_data->background_color = win->background_color;
    window_data->color_key = win->color_key;
    window_data->message_filter = win->message_filter;

    return TIG_OK;
}

// 0x51CF40
int tig_window_display(void)
{
    int rc;
    TigRectListNode* node;
    TigMouseState mouse_state;

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    if (tig_window_dirty_rects != NULL) {
        rc = tig_mouse_get_state(&mouse_state);
        if (rc != TIG_OK) {
            return rc;
        }

        node = tig_window_dirty_rects;
        while (node != NULL) {
            tig_window_dirty_rects = node->next;

            sub_51D050(&(node->rect), NULL, 0, 0, TIG_WINDOW_TOP);
            tig_rect_node_destroy(node);

            node = tig_window_dirty_rects;
        }

        if ((mouse_state.flags & TIG_MOUSE_STATE_HIDDEN) == 0) {
            tig_mouse_display();
        }
    }

    tig_video_display_fps();

    tig_video_flip();

    return TIG_OK;
}

// 0x51D050
void sub_51D050(TigRect* src_rect, TigVideoBuffer* dst_video_buffer, int dx, int dy, int top_window_index)
{
    TigVideoBufferBlitInfo vb_blit_info;
    TigRectListNode* head;
    TigRectListNode* node;
    TigRect dirty_rect;
    TigRect clips[4];
    TigRect blt_src_rect;
    TigRect blt_dst_rect;
    TigWindow* wins[20];
    TigRect rects[20];
    int rc;
    int v45;
    int v47;
    int num_clips;
    int index;
    int v38 = 0;

    rc = tig_rect_intersection(src_rect, &tig_window_screen_rect, &dirty_rect);
    if (rc != TIG_OK) {
        return;
    }

    if (dst_video_buffer != NULL) {
        v45 = src_rect->x - dx;
        v47 = src_rect->y - dy;
    } else {
        v45 = 0;
        v47 = 0;
    }

    head = tig_rect_node_create();
    if (head == NULL) {
        return;
    }

    head->rect = dirty_rect;
    head->next = NULL;

    if (top_window_index == TIG_WINDOW_TOP) {
        top_window_index = tig_window_num_windows - 1;
    }

    while (top_window_index >= 0 && head != NULL) {
        tig_window_handle_t window_handle = tig_window_stack[top_window_index];
        unsigned int window_index = tig_window_handle_to_index(window_handle);
        TigWindow* win = &(windows[window_index]);

        // REMASTER: World windows are drawn on their own layer, below the
        // screen surface; leave their area transparent here.
        if ((win->flags & TIG_WINDOW_HIDDEN) == 0 && !tig_window_is_world(win)) {
            TigRectListNode* curr = head;
            TigRectListNode* prev = NULL;

            while (curr != NULL) {
                rc = tig_rect_intersection(&(curr->rect), &(win->frame), &dirty_rect);
                if (rc == TIG_OK) {
                    // TODO: Not sure how to represent it one to one.
                    bool cont;
                    TigVideoBuffer* src_video_buffer = win->video_buffer;
                    if ((win->flags & TIG_WINDOW_TRANSPARENT) == 0) {
                        cont = true;
                    } else if ((tig_window_ctx_flags & TIG_INITIALIZE_SCRATCH_BUFFER) != 0) {
                        sub_51D050(&dirty_rect,
                            win->secondary_video_buffer,
                            dirty_rect.x - win->frame.x,
                            dirty_rect.y - win->frame.y,
                            window_index - 1);
                        src_video_buffer = win->secondary_video_buffer;
                        cont = true;
                    } else if (v38 < 20) {
                        wins[v38] = win;
                        rects[v38] = dirty_rect;
                        v38++;
                        cont = false;
                    } else {
                        cont = true;
                    }

                    if (cont) {
                        blt_src_rect.x = dirty_rect.x - win->frame.x;
                        blt_src_rect.y = dirty_rect.y - win->frame.y;
                        blt_src_rect.width = dirty_rect.width;
                        blt_src_rect.height = dirty_rect.height;

                        if ((win->flags & TIG_WINDOW_TRANSPARENT) != 0
                            && (tig_window_ctx_flags & TIG_INITIALIZE_SCRATCH_BUFFER) != 0) {
                            vb_blit_info.flags = 0;
                            vb_blit_info.src_video_buffer = win->video_buffer;
                            vb_blit_info.src_rect = &blt_src_rect;
                            vb_blit_info.dst_video_buffer = win->secondary_video_buffer;
                            vb_blit_info.dst_rect = &blt_src_rect;
                            tig_video_buffer_blit(&vb_blit_info);
                        }

                        blt_dst_rect.x = dirty_rect.x - v45;
                        blt_dst_rect.y = dirty_rect.y - v47;
                        blt_dst_rect.width = blt_src_rect.width;
                        blt_dst_rect.height = blt_src_rect.height;

                        if (dst_video_buffer != NULL) {
                            vb_blit_info.flags = 0;
                            vb_blit_info.src_video_buffer = src_video_buffer;
                            vb_blit_info.src_rect = &blt_src_rect;
                            vb_blit_info.dst_video_buffer = dst_video_buffer;
                            vb_blit_info.dst_rect = &blt_dst_rect;
                            tig_video_buffer_blit(&vb_blit_info);
                        } else {
                            tig_window_hd_present(win, src_video_buffer, &blt_src_rect, &blt_dst_rect);
                        }

                        num_clips = tig_rect_clip(&(curr->rect), &(win->frame), clips);
                        for (index = 0; index < num_clips; index++) {
                            node = tig_rect_node_create();
                            if (node == NULL) {
                                break;
                            }

                            node->rect = clips[index];
                            node->next = curr->next;
                            curr->next = node;
                        }

                        if (curr == head) {
                            head = curr->next;
                            tig_rect_node_destroy(curr);
                            curr = head;
                        } else {
                            prev->next = curr->next;
                            tig_rect_node_destroy(curr);
                            curr = prev->next;
                        }

                        continue;
                    }
                }
                prev = curr;
                curr = curr->next;
            }
        }

        top_window_index--;
    }

    while (head != NULL) {
        node = head;
        head = head->next;
        tig_video_fill(&(node->rect), 0);
        tig_rect_node_destroy(node);
    }

    --v38;
    while (v38 >= 0) {
        blt_src_rect.x = rects[v38].x - wins[v38]->frame.x;
        blt_src_rect.y = rects[v38].y - wins[v38]->frame.y;
        blt_src_rect.width = rects[v38].width;
        blt_src_rect.height = rects[v38].height;

        blt_dst_rect.x = rects[v38].x - v45;
        blt_dst_rect.y = rects[v38].y - v47;
        blt_dst_rect.width = rects[v38].width;
        blt_dst_rect.height = rects[v38].height;

        if (dst_video_buffer != NULL) {
            vb_blit_info.flags = 0;
            vb_blit_info.src_video_buffer = wins[v38]->video_buffer;
            vb_blit_info.dst_video_buffer = dst_video_buffer;
            vb_blit_info.src_rect = &blt_src_rect;
            vb_blit_info.dst_rect = &blt_dst_rect;
            tig_video_buffer_blit(&vb_blit_info);
        } else {
            // REMASTER: Optional subtle translucent dark plate behind
            // interface-layer dialogue overlays over the world layer.
            if ((wins[v38]->flags & TIG_WINDOW_TRANSLUCENT_BG) != 0
                && tig_window_world_width > 0) {
                tig_video_fill(&(rects[v38]), 0x88000000u);
            }
            tig_window_hd_present(wins[v38], wins[v38]->video_buffer, &blt_src_rect, &blt_dst_rect);
        }

        v38--;
    }
}

// 0x51D570
int tig_window_fill(tig_window_handle_t window_handle, TigRect* rect, tig_color_t color)
{
    int window_index;
    TigWindow* win;
    TigRect normalized;
    TigRect clamped_normalized_rect;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_fill: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if (rect != NULL) {
        normalized = *rect;
    } else {
        normalized.x = 0;
        normalized.y = 0;
        normalized.width = win->frame.width;
        normalized.height = win->frame.height;
    }

    if (tig_rect_intersection(&normalized, &(win->bounds), &clamped_normalized_rect) != TIG_OK) {
        return TIG_OK;
    }

    rc = tig_video_buffer_fill(win->video_buffer, &clamped_normalized_rect, color);
    if (rc != TIG_OK) {
        return rc;
    }

    tig_window_hd_sync(win, &clamped_normalized_rect);

    clamped_normalized_rect.x += win->frame.x;
    clamped_normalized_rect.y += win->frame.y;
    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&clamped_normalized_rect);
        tig_button_refresh_rect(window_handle, &clamped_normalized_rect);
    }

    return TIG_OK;
}

// 0x51D6B0
int tig_window_line(tig_window_handle_t window_handle, TigLine* line, tig_color_t color)
{
    int window_index;
    TigWindow* win;
    TigRect dirty_rect;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_line: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if (tig_line_intersection(&(win->bounds), line) != TIG_OK) {
        return TIG_OK;
    }

    if (tig_line_bounding_box(line, &dirty_rect) != TIG_OK) {
        return TIG_ERR_NO_INTERSECTION;
    }

    rc = tig_video_buffer_line(win->video_buffer, line, &dirty_rect, color);

    if (rc == TIG_OK) {
        tig_window_hd_sync(win, &dirty_rect);
    }

    dirty_rect.x += win->frame.x;
    dirty_rect.y += win->frame.y;

    if (rc == 0) {
        if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
            tig_window_invalidate_rect(&dirty_rect);
            tig_button_refresh_rect(window_handle, &dirty_rect);
        }
    }

    return rc;
}

// 0x51D7B0
int tig_window_box(tig_window_handle_t window_handle, TigRect* rect, tig_color_t color)
{
    int rc;
    TigRect side_rect;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_box: ERROR: Attempt to reference Empty WinID!\n");
        return 12;
    }

    side_rect.x = rect->x;
    side_rect.y = rect->y;
    side_rect.width = rect->width;
    side_rect.height = 1;
    rc = tig_window_fill(window_handle, &side_rect, color);
    if (rc != TIG_OK) {
        return rc;
    }

    side_rect.x = rect->x;
    side_rect.y = rect->y;
    side_rect.width = 1;
    side_rect.height = rect->height;
    rc = tig_window_fill(window_handle, &side_rect, color);
    if (rc != TIG_OK) {
        return rc;
    }

    side_rect.x = rect->x + rect->width - 1;
    side_rect.y = rect->y;
    side_rect.width = 1;
    side_rect.height = rect->height;
    rc = tig_window_fill(window_handle, &side_rect, color);
    if (rc != TIG_OK) {
        return rc;
    }

    side_rect.x = rect->x;
    side_rect.y = rect->y + rect->height - 1;
    side_rect.width = rect->width;
    side_rect.height = 1;
    rc = tig_window_fill(window_handle, &side_rect, color);
    if (rc != TIG_OK) {
        return rc;
    }

    return TIG_OK;
}

// 0x51D8D0
int tig_window_blit(TigWindowBlitInfo* win_blit_info)
{
    TigVideoBufferBlitInfo vb_blit_info;
    TigRect dirty_rect;
    unsigned int src_window_index;
    unsigned int dst_window_index;

    switch (win_blit_info->type) {
    case TIG_WINDOW_BLIT_WINDOW_TO_WINDOW:
        src_window_index = tig_window_handle_to_index(win_blit_info->src_window_handle);
        vb_blit_info.src_video_buffer = windows[src_window_index].video_buffer;

        dst_window_index = tig_window_handle_to_index(win_blit_info->dst_window_handle);
        vb_blit_info.dst_video_buffer = windows[dst_window_index].video_buffer;

        dirty_rect = *win_blit_info->dst_rect;
        dirty_rect.x += windows[dst_window_index].frame.x;
        dirty_rect.y += windows[dst_window_index].frame.y;

        if ((windows[dst_window_index].flags & TIG_WINDOW_HIDDEN) == 0) {
            tig_window_invalidate_rect(&dirty_rect);
        }
        break;
    case TIG_WINDOW_BLIT_VIDEO_BUFFER_TO_WINDOW:
        vb_blit_info.src_video_buffer = win_blit_info->src_video_buffer;

        dst_window_index = tig_window_handle_to_index(win_blit_info->dst_window_handle);
        vb_blit_info.dst_video_buffer = windows[dst_window_index].video_buffer;

        dirty_rect = *win_blit_info->dst_rect;
        dirty_rect.x += windows[dst_window_index].frame.x;
        dirty_rect.y += windows[dst_window_index].frame.y;

        if ((windows[dst_window_index].flags & TIG_WINDOW_HIDDEN) == 0) {
            tig_window_invalidate_rect(&dirty_rect);
        }
        break;
    case TIG_WINDOW_BLT_WINDOW_TO_VIDEO_BUFFER:
        src_window_index = tig_window_handle_to_index(win_blit_info->src_window_handle);
        vb_blit_info.src_video_buffer = windows[src_window_index].video_buffer;
        vb_blit_info.dst_video_buffer = win_blit_info->dst_video_buffer;
        break;
    default:
        return TIG_ERR_INVALID_PARAM;
    }

    vb_blit_info.flags = win_blit_info->vb_blit_flags;
    vb_blit_info.src_rect = win_blit_info->src_rect;
    vb_blit_info.alpha[0] = win_blit_info->alpha[0];
    vb_blit_info.alpha[1] = win_blit_info->alpha[1];
    vb_blit_info.alpha[2] = win_blit_info->alpha[2];
    vb_blit_info.alpha[3] = win_blit_info->alpha[3];

    // TODO: Looks odd, investigate.
    // vb_blit_info.field_10 = win_blit_info->field_18;
    // vb_blit_info.field_14 = win_blit_info->field_1C;
    // vb_blit_info.field_18 = win_blit_info->field_20;
    // vb_blit_info.field_1C = win_blit_info->field_24;

    vb_blit_info.dst_rect = win_blit_info->dst_rect;

    // REMASTER: Mirror window destinations into their HD buffer.
    {
        int rc = tig_video_buffer_blit(&vb_blit_info);

        if (rc == TIG_OK
            && (win_blit_info->type == TIG_WINDOW_BLIT_WINDOW_TO_WINDOW
                || win_blit_info->type == TIG_WINDOW_BLIT_VIDEO_BUFFER_TO_WINDOW)) {
            dst_window_index = tig_window_handle_to_index(win_blit_info->dst_window_handle);
            tig_window_hd_sync(&(windows[dst_window_index]), win_blit_info->dst_rect);
        }

        return rc;
    }
}

// 0x51DA80
int tig_window_blit_art(tig_window_handle_t window_handle, TigArtBlitInfo* blit_info)
{
    TigWindow* win;
    int window_index;
    int rc;
    TigRect rect;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_blit_art: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    blit_info->dst_video_buffer = win->video_buffer;

    rc = tig_art_blit(blit_info);
    if (rc != TIG_OK) {
        return rc;
    }

    // REMASTER: Draw the HD frame over the (still in sync) HD buffer, or
    // mirror the normal result when there is none.
    if (!tig_window_hd_art_blit(win, blit_info)) {
        tig_window_hd_sync(win, blit_info->dst_rect);
    }

    rect = *(blit_info->dst_rect);
    rect.x += win->frame.x;
    rect.y += win->frame.y;

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&rect);
        tig_button_refresh_rect(window_handle, &rect);
    }

    return rc;
}

// 0x51DB40
int tig_window_scroll(tig_window_handle_t window_handle, int dx, int dy)
{
    int window_index;
    TigWindow* window;
    TigRect src_rect;
    TigRect dst_rect;
    TigVideoBufferBlitInfo vb_blit_info;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_scroll: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    window = &(windows[window_index]);

    src_rect = window->bounds;
    dst_rect = window->bounds;

    if (dx < 0) {
        dst_rect.width += dx;
        src_rect.x -= dx;
        src_rect.width += dx;
    } else {
        dst_rect.x += dx;
        dst_rect.width -= dx;
        src_rect.width -= dx;
    }

    if (dy < 0) {
        dst_rect.height += dy;
        src_rect.y -= dy;
        src_rect.height += dy;
    } else {
        dst_rect.y += dy;
        dst_rect.height -= dy;
        src_rect.height -= dy;
    }

    vb_blit_info.flags = 0;
    vb_blit_info.src_video_buffer = window->video_buffer;
    vb_blit_info.src_rect = &src_rect;
    vb_blit_info.dst_video_buffer = window->video_buffer;
    vb_blit_info.dst_rect = &dst_rect;

    rc = tig_video_buffer_blit(&vb_blit_info);
    if (rc != TIG_OK) {
        return rc;
    }

    tig_window_hd_sync(window, NULL);

    if ((window->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(window->frame));
    }

    return TIG_OK;
}

// 0x51DC90
int tig_window_scroll_rect(tig_window_handle_t window_handle, TigRect* rect, int dx, int dy)
{
    int window_index;
    TigWindow* window;
    TigRect src_rect;
    TigRect dst_rect;
    TigVideoBufferBlitInfo vb_blit_info;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_scroll_rect: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    window = &(windows[window_index]);

    src_rect = *rect;
    dst_rect = *rect;

    if (dx < 0) {
        dst_rect.width += dx;
        src_rect.x -= dx;
        src_rect.width += dx;
    } else {
        dst_rect.x += dx;
        dst_rect.width -= dx;
        src_rect.width -= dx;
    }

    if (dy < 0) {
        dst_rect.height += dy;
        src_rect.y -= dy;
        src_rect.height += dy;
    } else {
        dst_rect.y += dy;
        dst_rect.height -= dy;
        src_rect.height -= dy;
    }

    vb_blit_info.flags = 0;
    vb_blit_info.src_video_buffer = window->video_buffer;
    vb_blit_info.src_rect = &src_rect;
    vb_blit_info.dst_video_buffer = window->video_buffer;
    vb_blit_info.dst_rect = &dst_rect;

    rc = tig_video_buffer_blit(&vb_blit_info);
    if (rc != TIG_OK) {
        return rc;
    }

    tig_window_hd_sync(window, rect);

    if ((window->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(window->frame));
    }

    return TIG_OK;
}

// 0x51DDC0
int tig_window_copy(tig_window_handle_t dst_window_handle, TigRect* dst_rect, tig_window_handle_t src_window_handle, TigRect* src_rect)
{
    int dst_window_index;
    int src_window_index;
    TigVideoBufferBlitInfo vb_blit_info;
    int rc;
    TigRect dirty_rect;

    if (dst_window_handle == TIG_WINDOW_HANDLE_INVALID || src_window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_copy: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    dst_window_index = tig_window_handle_to_index(dst_window_handle);
    src_window_index = tig_window_handle_to_index(src_window_handle);

    vb_blit_info.flags = 0;
    vb_blit_info.src_video_buffer = windows[src_window_index].video_buffer;
    vb_blit_info.src_rect = src_rect;
    vb_blit_info.dst_video_buffer = windows[dst_window_index].video_buffer;
    vb_blit_info.dst_rect = dst_rect;

    rc = tig_video_buffer_blit(&vb_blit_info);
    if (rc != TIG_OK) {
        return rc;
    }

    tig_window_hd_sync(&(windows[dst_window_index]), dst_rect);

    if ((windows[dst_window_index].flags & TIG_WINDOW_HIDDEN) == 0) {
        dirty_rect.x = dst_rect->x + windows[dst_window_index].frame.x;
        dirty_rect.y = dst_rect->y + windows[dst_window_index].frame.y;
        dirty_rect.width = dst_rect->width;
        dirty_rect.width = dst_rect->height;
        tig_window_invalidate_rect(&dirty_rect);
    }

    return TIG_OK;
}

// 0x51DEA0
int tig_window_copy_from_vbuffer(tig_window_handle_t dst_window_handle, TigRect* dst_rect, TigVideoBuffer* src_video_buffer, TigRect* src_rect)
{
    int dst_window_index;
    TigVideoBufferBlitInfo vb_blit_info;
    int rc;
    TigRect dirty_rect;

    if (dst_window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_copy_from_vbuffer: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    dst_window_index = tig_window_handle_to_index(dst_window_handle);

    vb_blit_info.flags = 0;
    vb_blit_info.src_video_buffer = src_video_buffer;
    vb_blit_info.src_rect = src_rect;
    vb_blit_info.dst_video_buffer = windows[dst_window_index].video_buffer;
    vb_blit_info.dst_rect = dst_rect;

    rc = tig_video_buffer_blit(&vb_blit_info);
    if (rc != TIG_OK) {
        return rc;
    }

    tig_window_hd_sync(&(windows[dst_window_index]), dst_rect);

    if ((windows[dst_window_index].flags & TIG_WINDOW_HIDDEN) == 0) {
        dirty_rect.x = dst_rect->x + windows[dst_window_index].frame.x;
        dirty_rect.y = dst_rect->y + windows[dst_window_index].frame.y;
        dirty_rect.width = dst_rect->width;
        dirty_rect.height = dst_rect->height;
        tig_window_invalidate_rect(&dirty_rect);
    }

    return TIG_OK;
}

// NOTE: The purpose of this alias is unclear. Not used.
//
// 0x51DF60
int sub_51DF60(tig_window_handle_t dst_window_handle, TigRect* dst_rect, TigVideoBuffer* src_video_buffer, TigRect* src_rect)
{
    return tig_window_copy_from_vbuffer(dst_window_handle, dst_rect, src_video_buffer, src_rect);
}

// 0x51DF80
int tig_window_copy_to_vbuffer(tig_window_handle_t src_window_handle, TigRect* src_rect, TigVideoBuffer* dst_video_buffer, TigRect* dst_rect)
{
    int src_window_index;
    TigVideoBufferBlitInfo vb_blit_info;

    if (src_window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_copy_to_vbuffer: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    src_window_index = tig_window_handle_to_index(src_window_handle);

    vb_blit_info.flags = 0;
    vb_blit_info.src_video_buffer = windows[src_window_index].video_buffer;
    vb_blit_info.src_rect = src_rect;
    vb_blit_info.dst_video_buffer = dst_video_buffer;
    vb_blit_info.dst_rect = dst_rect;

    return tig_video_buffer_blit(&vb_blit_info);
}

// 0x51E0A0
int tig_window_tint(tig_window_handle_t window_handle, TigRect* rect, int a3, int a4)
{
    int window_index;
    TigWindow* win;
    TigRect dirty_rect;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_tint: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if (tig_rect_intersection(rect, &(win->bounds), &dirty_rect) != TIG_OK) {
        // No intersection, nothing to refresh.
        return TIG_OK;
    }

    rc = tig_video_buffer_tint(win->video_buffer, &dirty_rect, a3, a4);

    if (rc == TIG_OK) {
        tig_window_hd_sync(win, &dirty_rect);
    }

    dirty_rect.x += win->frame.x;
    dirty_rect.y += win->frame.y;

    if (rc == TIG_OK) {
        if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
            tig_window_invalidate_rect(&dirty_rect);
            tig_button_refresh_rect(window_handle, &dirty_rect);
        }
    }

    return rc;
}

// 0x51E190
int tig_window_text_write(tig_window_handle_t window_handle, const char* str, TigRect* rect)
{
    int window_index;
    TigWindow* win;
    TigRect dirty_rect;
    int rc;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_text_write: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if (rect->x < win->bounds.x
        || rect->y < win->bounds.y
        || rect->x + rect->width > win->bounds.x + win->bounds.width
        || rect->y + rect->height > win->bounds.y + win->bounds.height) {
        return TIG_ERR_INVALID_PARAM;
    }

    // REMASTER: HD text is drawn straight into the HD buffer; other text is
    // mirrored by enlarging the written area.
    if (win->hd_buffer != NULL && !win->hd_legacy && tig_font_hd_supported()) {
        tig_font_hd_begin(win->video_buffer, win->hd_buffer, (float)tig_window_hd_scale);
        rc = tig_font_write(win->video_buffer, str, rect, &dirty_rect);
        tig_font_hd_end();
    } else {
        rc = tig_font_write(win->video_buffer, str, rect, &dirty_rect);

        if (rc == TIG_OK) {
            tig_window_hd_sync(win, &dirty_rect);
        }
    }

    dirty_rect.x += win->frame.x;
    dirty_rect.y += win->frame.y;

    if (rc == TIG_OK) {
        if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
            tig_window_invalidate_rect(&dirty_rect);
            tig_button_refresh_rect(window_handle, &dirty_rect);
        }
    }

    return rc;
}

// 0x51E2A0
int tig_window_free_index(void)
{
    int window_index;

    for (window_index = 0; window_index < TIG_WINDOW_MAX; window_index++) {
        if ((windows[window_index].usage & TIG_WINDOW_USAGE_FREE) != 0) {
            return window_index;
        }
    }

    return -1;
}

// 0x51E2C0
int tig_window_handle_to_index(tig_window_handle_t window_handle)
{
    return (int)window_handle;
}

// 0x51E2D0
tig_window_handle_t tig_window_index_to_handle(int window_index)
{
    return (tig_window_handle_t)window_index;
}

// 0x51E2E0
void push_window_stack(tig_window_handle_t window_handle)
{
    int window_index;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("push_window_stack: ERROR: Attempt to reference Empty WinID!\n");
        return;
    }

    window_index = tig_window_handle_to_index(window_handle);

    if ((windows[window_index].flags & (TIG_WINDOW_ALWAYS_ON_TOP | TIG_WINDOW_MODAL)) != 0) {
        tig_window_stack[tig_window_num_windows++] = window_handle;
    } else if ((windows[window_index].flags & (TIG_WINDOW_ALWAYS_ON_BOTTOM | TIG_WINDOW_MODAL)) != 0) {
        memmove(&(tig_window_stack[1]),
            &(tig_window_stack[0]),
            sizeof(tig_window_handle_t) * tig_window_num_windows);
        tig_window_stack[0] = window_handle;
        tig_window_num_windows++;
    } else {
        int prev_index;
        tig_window_handle_t prev_window_handle;
        int prev_window_index;

        for (prev_index = tig_window_num_windows - 1; prev_index >= 0; prev_index--) {
            prev_window_handle = tig_window_stack[prev_index];
            prev_window_index = tig_window_handle_to_index(prev_window_handle);

            if ((windows[prev_window_index].flags & (TIG_WINDOW_ALWAYS_ON_TOP | TIG_WINDOW_MODAL)) == 0) {
                break;
            }
        }

        // NOTE: Original code is slightly different, but does the same thing -
        // make a room a new window by moving windows in the stack.
        if (prev_index + 1 < tig_window_num_windows) {
            memmove(&(tig_window_stack[prev_index + 1]),
                &(tig_window_stack[prev_index]),
                sizeof(tig_window_handle_t) * (tig_window_num_windows - prev_index));
        }

        tig_window_stack[prev_index + 1] = window_handle;
        tig_window_num_windows++;
    }
}

// 0x51E3E0
bool pop_window_stack(tig_window_handle_t window_handle)
{
    int index;

    for (index = 0; index < tig_window_num_windows; index++) {
        if (tig_window_stack[index] == window_handle) {
            while (index + 1 < tig_window_num_windows) {
                tig_window_stack[index] = tig_window_stack[index + 1];
                index++;
            }

            tig_window_num_windows--;

            return true;
        }
    }

    return false;
}

// 0x51E430
void tig_window_invalidate_rect(TigRect* rect)
{
    TigRect dirty_rect;
    TigRectListNode* node;

    if (!tig_window_initialized) {
        return;
    }

    // REMASTER: Tell the world layer which part of its buffer changed (in
    // the world window's coordinates), so only that part is uploaded.
    if (tig_window_world_win != NULL) {
        if (rect != NULL) {
            TigRect world_rect;

            if (tig_rect_intersection(rect, &(tig_window_world_win->frame), &world_rect) == TIG_OK) {
                world_rect.x -= tig_window_world_win->frame.x;
                world_rect.y -= tig_window_world_win->frame.y;
                tig_video_world_invalidate(&world_rect);
            }
        } else {
            tig_video_world_invalidate(NULL);
        }
    }

    if (rect != NULL) {
        dirty_rect = *rect;
        if (tig_rect_intersection(&dirty_rect, &tig_window_screen_rect, &dirty_rect) != TIG_OK) {
            return;
        }
    } else {
        dirty_rect = tig_window_screen_rect;
    }

    if (tig_window_dirty_rects != NULL) {
        node = tig_rect_node_create();
        node->rect = dirty_rect;
        node->next = tig_window_dirty_rects;
        tig_window_dirty_rects = node;
    } else {
        tig_window_dirty_rects = tig_rect_node_create();
        if (tig_window_dirty_rects != NULL) {
            tig_window_dirty_rects->rect = dirty_rect;
            tig_window_dirty_rects->next = NULL;
        }
    }
}

// 0x51E530
int tig_window_button_add(tig_window_handle_t window_handle, tig_button_handle_t button_handle)
{
    int window_index;
    TigWindow* win;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_button_add: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if (win->num_buttons == TIG_WINDOW_BUTTON_MAX) {
        return TIG_ERR_OUT_OF_HANDLES;
    }

    win->buttons[win->num_buttons++] = button_handle;

    return TIG_OK;
}

// 0x51E5A0
int tig_window_button_remove(tig_window_handle_t window_handle, tig_button_handle_t button_handle)
{
    int window_index;
    TigWindow* win;
    int button_index;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_button_remove: ERROR: Attempt to reference Empty WinID!\n");
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    for (button_index = 0; button_index < win->num_buttons; button_index++) {
        if (win->buttons[button_index] == button_handle) {
            while (button_index + 1 < win->num_buttons) {
                win->buttons[button_index] = win->buttons[button_index + 1];
                button_index++;
            }

            win->num_buttons--;

            return TIG_OK;
        }
    }

    return TIG_ERR_INVALID_PARAM;
}

// 0x51E640
int tig_window_button_list(tig_window_handle_t window_handle, tig_button_handle_t** buttons_ptr)
{
    int window_index;
    TigWindow* win;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID) {
        tig_debug_printf("tig_window_button_list: ERROR: Attempt to reference Empty WinID!\n");
        *buttons_ptr = NULL;
        return 0;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    *buttons_ptr = win->buttons;

    return win->num_buttons;
}

// 0x51E690
int tig_window_get_at_position(int x, int y, tig_window_handle_t* window_handle_ptr)
{
    int index;
    tig_window_handle_t window_handle;
    int window_index;
    TigWindow* win;
    unsigned int color;

    for (index = tig_window_num_windows - 1; index >= 0; index--) {
        int wx = x;
        int wy = y;

        window_handle = tig_window_stack[index];
        window_index = tig_window_handle_to_index(window_handle);
        win = &(windows[window_index]);

        // REMASTER: World window frames are in world pixels.
        if (tig_window_is_world(win)) {
            tig_window_screen_to_world(&wx, &wy);
        }

        if ((win->flags & TIG_WINDOW_HIDDEN) == 0
            && (win->flags & TIG_WINDOW_CLICK_THROUGH) == 0
            && wx >= win->frame.x
            && wy >= win->frame.y
            && wx <= win->frame.x + win->frame.width
            && wy <= win->frame.y + win->frame.height) {
            if ((win->flags & TIG_WINDOW_TRANSPARENT) != 0) {
                if (tig_video_buffer_get_pixel_color(win->video_buffer, wx - win->frame.x, wy - win->frame.y, &color) == TIG_OK
                    && color == win->color_key) {
                    continue;
                }
            }

            *window_handle_ptr = window_handle;

            return TIG_OK;
        }
    }

    return TIG_ERR_INVALID_PARAM;
}

// 0x51E790
bool tig_window_filter_message(TigMessage* msg)
{
    int index;
    tig_window_handle_t window_handle;
    int window_index;
    TigWindow* win;
    unsigned int flags[TIG_WINDOW_MAX];
    TigWindowMessageFilterFunc filters[TIG_WINDOW_MAX];
    int cnt;

    cnt = 0;
    for (index = tig_window_num_windows - 1; index >= 0; index--) {
        window_handle = tig_window_stack[index];
        window_index = tig_window_handle_to_index(window_handle);
        win = &(windows[window_index]);
        if ((win->flags & TIG_WINDOW_HIDDEN) == 0
            && (win->flags & TIG_WINDOW_MESSAGE_FILTER) != 0) {
            flags[cnt] = win->flags;
            filters[cnt] = win->message_filter;
            cnt++;
        }
    }

    for (index = 0; index < cnt; index++) {
        if ((filters[index](msg) && msg->type != TIG_MESSAGE_PING)
            || ((flags[index] & TIG_WINDOW_MODAL) != 0 && msg->type != TIG_MESSAGE_PING)) {
            return true;
        }
    }

    return false;
}

// 0x51E850
int sub_51E850(tig_window_handle_t window_handle)
{
    int window_index;

    if (!pop_window_stack(window_handle)) {
        return TIG_ERR_GENERIC;
    }

    push_window_stack(window_handle);

    window_index = tig_window_handle_to_index(window_handle);
    if ((windows[window_index].flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(windows[window_index].frame));
    }

    return TIG_OK;
}

// 0x51E8A0
int tig_window_move_on_top(tig_window_handle_t window_handle)
{
    int window_index;
    TigWindow* win;

    if (!pop_window_stack(window_handle)) {
        return TIG_ERR_GENERIC;
    }

    push_window_stack(window_handle);

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    return TIG_OK;
}

// 0x51E8F0
int tig_window_show(tig_window_handle_t window_handle)
{
    int window_index;
    TigWindow* win;
    int index;

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);
    win->flags &= ~TIG_WINDOW_HIDDEN;
    tig_window_invalidate_rect(&(win->frame));

    if (tig_window_is_world(win)) {
        tig_video_world_visible_set(true);
    }

    for (index = 0; index < win->num_buttons; index++) {
        tig_button_show_force(win->buttons[index]);
    }

    return TIG_OK;
}

// 0x51E950
int tig_window_hide(tig_window_handle_t window_handle)
{
    int window_index;
    TigWindow* win;
    int index;

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);
    win->flags |= TIG_WINDOW_HIDDEN;
    tig_window_invalidate_rect(&(win->frame));

    if (tig_window_is_world(win)) {
        tig_video_world_visible_set(false);
    }

    for (index = 0; index < win->num_buttons; index++) {
        tig_button_hide_force(win->buttons[index]);
    }

    return TIG_OK;
}

// 0x51E9B0
bool tig_window_is_hidden(tig_window_handle_t window_handle)
{
    int window_index = tig_window_handle_to_index(window_handle);
    return (windows[window_index].flags & TIG_WINDOW_HIDDEN) != 0;
}

// 0x51EA10
int tig_window_vbid_get(tig_window_handle_t window_handle, TigVideoBuffer** video_buffer_ptr)
{
    int window_index;
    TigWindow* win;

    if (video_buffer_ptr == NULL) {
        return TIG_ERR_GENERIC;
    }

    if (!tig_window_initialized) {
        return TIG_ERR_NOT_INITIALIZED;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    *video_buffer_ptr = win->video_buffer;

    // REMASTER: The caller may draw into the raw buffer without telling us;
    // rebuild the HD buffer from it whenever the window is composed.
    win->hd_legacy = true;

    return TIG_OK;
}

// 0x51EA60
int tig_window_modal_dialog(TigWindowModalDialogInfo* modal_info, TigWindowModalDialogChoice* choice_ptr)
{
    TigMessage msg;
    TigWindowData window_data;

    if (modal_info == NULL) {
        return TIG_ERR_GENERIC;
    }

    if (!tig_window_modal_dialog_init()) {
        return TIG_ERR_GENERIC;
    }

    tig_window_modal_dialog_info = *modal_info;

    window_data.flags = TIG_WINDOW_MODAL | TIG_WINDOW_ALWAYS_ON_TOP;
    window_data.rect.width = MODAL_DIALOG_WIDTH;
    window_data.rect.height = MODAL_DIALOG_HEIGHT;
    window_data.message_filter = tig_window_modal_dialog_message_filter;
    window_data.background_color = tig_color_make(0, 0, 0);
    window_data.rect.x = modal_info->x;
    window_data.rect.y = modal_info->y;

    if (tig_window_create(&window_data, &tig_window_modal_dialog_window_handle) != TIG_OK) {
        return TIG_ERR_GENERIC;
    }

    tig_window_modal_dialog_create_buttons(modal_info->type, tig_window_modal_dialog_window_handle);
    tig_window_modal_dialog_refresh(NULL);

    while (tig_window_modal_dialog_window_handle != TIG_WINDOW_HANDLE_INVALID) {
        tig_ping();

        if (tig_window_modal_dialog_window_handle == TIG_WINDOW_HANDLE_INVALID) {
            break;
        }

        while (tig_message_dequeue(&msg) == TIG_OK) {
            if (msg.type == TIG_MESSAGE_REDRAW) {
                if (modal_info->redraw != NULL) {
                    modal_info->redraw();
                }

                tig_window_invalidate_rect(NULL);
            }
        }

        if (modal_info->process != NULL && modal_info->process(&tig_message_modal_dialog_choice)) {
            tig_window_modal_dialog_close();
        }

        tig_window_display();
    }

    if (choice_ptr != NULL) {
        *choice_ptr = tig_message_modal_dialog_choice;
    }

    tig_window_modal_dialog_exit();

    return TIG_OK;
}

// 0x51EBF0
bool tig_window_modal_dialog_message_filter(TigMessage* msg)
{
    switch (msg->type) {
    case TIG_MESSAGE_KEYBOARD:
        if (msg->data.keyboard.pressed) {
            switch (tig_window_modal_dialog_info.type) {
            case TIG_WINDOW_MODAL_DIALOG_TYPE_OK:
                tig_message_modal_dialog_choice = TIG_WINDOW_MODAL_DIALOG_CHOICE_OK;
                tig_window_modal_dialog_close();
                break;
            case TIG_WINDOW_MODAL_DIALOG_TYPE_CANCEL:
                tig_message_modal_dialog_choice = TIG_WINDOW_MODAL_DIALOG_CHOICE_CANCEL;
                tig_window_modal_dialog_close();
                break;
            case TIG_WINDOW_MODAL_DIALOG_TYPE_OK_CANCEL:
                if (msg->data.keyboard.scancode == SDL_SCANCODE_RETURN
                    || msg->data.keyboard.scancode == SDL_SCANCODE_KP_ENTER
                    || SDL_toupper(msg->data.keyboard.key) == SDL_toupper(tig_window_modal_dialog_info.keys[0])) {
                    tig_message_modal_dialog_choice = TIG_WINDOW_MODAL_DIALOG_CHOICE_OK;
                    tig_window_modal_dialog_close();
                } else if (msg->data.keyboard.scancode == SDL_SCANCODE_ESCAPE
                    || SDL_toupper(msg->data.keyboard.key) == SDL_toupper(tig_window_modal_dialog_info.keys[1])) {
                    tig_message_modal_dialog_choice = TIG_WINDOW_MODAL_DIALOG_CHOICE_CANCEL;
                    tig_window_modal_dialog_close();
                }
                break;
            }
        }
        break;
    case TIG_MESSAGE_BUTTON:
        if (msg->data.button.state == TIG_BUTTON_STATE_RELEASED) {
            if (msg->data.button.button_handle == tig_window_modal_dialog_button_handles[0]) {
                switch (tig_window_modal_dialog_info.type) {
                case TIG_WINDOW_MODAL_DIALOG_TYPE_OK:
                case TIG_WINDOW_MODAL_DIALOG_TYPE_OK_CANCEL:
                    tig_message_modal_dialog_choice = TIG_WINDOW_MODAL_DIALOG_CHOICE_OK;
                    tig_window_modal_dialog_close();
                    break;
                }
            } else if (msg->data.button.button_handle == tig_window_modal_dialog_button_handles[1]) {
                switch (tig_window_modal_dialog_info.type) {
                case TIG_WINDOW_MODAL_DIALOG_TYPE_CANCEL:
                case TIG_WINDOW_MODAL_DIALOG_TYPE_OK_CANCEL:
                    tig_message_modal_dialog_choice = TIG_WINDOW_MODAL_DIALOG_CHOICE_CANCEL;
                    tig_window_modal_dialog_close();
                    break;
                }
            }
        }
        break;
    default:
        break;
    }

    return true;
}

// 0x51ED10
void tig_window_modal_dialog_close(void)
{
    if (tig_window_modal_dialog_window_handle != TIG_WINDOW_HANDLE_INVALID) {
        if (tig_window_destroy(tig_window_modal_dialog_window_handle) == TIG_OK) {
            tig_window_modal_dialog_window_handle = TIG_WINDOW_HANDLE_INVALID;
        }
    }
}

// 0x51ED40
void tig_window_modal_dialog_refresh(TigRect* rect)
{
    TigRect text_rect;
    TigArtBlitInfo blit_info;

    text_rect.x = MODAL_DIALOG_TEXT_X;
    text_rect.y = MODAL_DIALOG_TEXT_Y;
    text_rect.width = MODAL_DIALOG_TEXT_WIDTH;
    text_rect.height = MODAL_DIALOG_TEXT_HEIGHT;

    if (rect == NULL) {
        rect = &tig_window_modal_dialog_bounds;
    }

    if (rect->x < tig_window_modal_dialog_bounds.x + tig_window_modal_dialog_bounds.width
        && rect->y < tig_window_modal_dialog_bounds.y + tig_window_modal_dialog_bounds.height
        && tig_window_modal_dialog_bounds.x < rect->x + rect->width
        && tig_window_modal_dialog_bounds.y < rect->y + rect->height) {

        blit_info.flags = 0;
        blit_info.src_rect = rect;
        blit_info.dst_rect = rect;
        tig_art_interface_id_create(MODAL_DIALOG_BACKGROUND_ART_NUM, 0, 0, 0, &(blit_info.art_id));
        if (tig_window_blit_art(tig_window_modal_dialog_window_handle, &blit_info) == TIG_OK) {
            if (tig_window_modal_dialog_info.text != NULL) {
                tig_font_push(tig_window_modal_dialog_font);
                tig_window_text_write(tig_window_modal_dialog_window_handle,
                    tig_window_modal_dialog_info.text,
                    &text_rect);
                tig_font_pop();
            }
        }
    }
}

// 0x51EE30
bool tig_window_modal_dialog_create_buttons(int type, tig_window_handle_t window_handle)
{
    TigButtonData ok_button_data;
    TigButtonData cancel_button_data;
    TigArtFrameData ok_art_frame_data;
    TigArtFrameData cancel_art_frame_data;

    ok_button_data.mouse_up_snd_id = -1;
    ok_button_data.mouse_down_snd_id = -1;
    ok_button_data.mouse_enter_snd_id = -1;
    ok_button_data.mouse_exit_snd_id = -1;
    ok_button_data.flags = TIG_BUTTON_MOMENTARY;
    ok_button_data.window_handle = window_handle;

    cancel_button_data.mouse_up_snd_id = -1;
    cancel_button_data.mouse_down_snd_id = -1;
    cancel_button_data.mouse_enter_snd_id = -1;
    cancel_button_data.mouse_exit_snd_id = -1;
    cancel_button_data.flags = TIG_BUTTON_MOMENTARY;
    cancel_button_data.window_handle = window_handle;

    switch (type) {
    case TIG_WINDOW_MODAL_DIALOG_TYPE_OK:
        tig_art_interface_id_create(MODAL_DIALOG_OK_BUTTON_ART_NUM, 0, 0, 0, &(ok_button_data.art_id));
        tig_art_frame_data(ok_button_data.art_id, &ok_art_frame_data);
        ok_button_data.x = MODAL_DIALOG_CENTER_BUTTON_X;
        ok_button_data.y = MODAL_DIALOG_CENTER_BUTTON_Y;
        ok_button_data.width = ok_art_frame_data.width;
        ok_button_data.height = ok_art_frame_data.height;
        tig_button_create(&ok_button_data,
            &(tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_OK]));
        break;
    case TIG_WINDOW_MODAL_DIALOG_TYPE_CANCEL:
        tig_art_interface_id_create(MODAL_DIALOG_CANCEL_BUTTON_ART_NUM, 0, 0, 0, &(cancel_button_data.art_id));
        tig_art_frame_data(cancel_button_data.art_id, &cancel_art_frame_data);
        cancel_button_data.x = MODAL_DIALOG_CENTER_BUTTON_X;
        cancel_button_data.y = MODAL_DIALOG_CENTER_BUTTON_Y;
        cancel_button_data.width = cancel_art_frame_data.width;
        cancel_button_data.height = cancel_art_frame_data.height;
        tig_button_create(&cancel_button_data,
            &(tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_CANCEL]));
        break;
    case TIG_WINDOW_MODAL_DIALOG_TYPE_OK_CANCEL:
        // NOTE: Other cases do not check errors.
        if (tig_art_interface_id_create(MODAL_DIALOG_OK_BUTTON_ART_NUM, 0, 0, 0, &(ok_button_data.art_id)) == TIG_OK
            && tig_art_frame_data(ok_button_data.art_id, &ok_art_frame_data) == TIG_OK
            && tig_art_interface_id_create(MODAL_DIALOG_CANCEL_BUTTON_ART_NUM, 0, 0, 0, &(cancel_button_data.art_id)) == TIG_OK
            && tig_art_frame_data(cancel_button_data.art_id, &cancel_art_frame_data) == TIG_OK) {
            ok_button_data.x = MODAL_DIALOG_OK_BUTTON_X;
            ok_button_data.y = MODAL_DIALOG_OK_BUTTON_Y;
            ok_button_data.width = ok_art_frame_data.width;
            ok_button_data.height = ok_art_frame_data.height;
            if (tig_button_create(&ok_button_data, &(tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_OK])) != TIG_OK) {
                return false;
            }

            cancel_button_data.x = MODAL_DIALOG_CANCEL_BUTTON_X;
            cancel_button_data.y = MODAL_DIALOG_CANCEL_BUTTON_Y;
            cancel_button_data.width = cancel_art_frame_data.width;
            cancel_button_data.height = cancel_art_frame_data.height;
            if (tig_button_create(&cancel_button_data, &(tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_CANCEL])) != TIG_OK) {
                return false;
            }
        }
        break;
    }

    return true;
}

// 0x51F050
bool tig_window_modal_dialog_init(void)
{
    TigFont font_data;

    font_data.flags = 0;
    tig_art_interface_id_create(MODAL_DIALOG_FONT_ART_NUM, 0, 0, 0, &(font_data.art_id));
    font_data.str = 0;
    font_data.color = tig_color_make(255, 255, 255);
    tig_font_create(&font_data, &tig_window_modal_dialog_font);

    tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_OK] = TIG_BUTTON_HANDLE_INVALID;
    tig_window_modal_dialog_button_handles[TIG_WINDOW_MODAL_DIALOG_CHOICE_CANCEL] = TIG_BUTTON_HANDLE_INVALID;

    return true;
}

// 0x51F0F0
void tig_window_modal_dialog_exit(void)
{
    int index;

    if (tig_window_modal_dialog_font != TIG_FONT_HANDLE_INVALID) {
        tig_font_destroy(tig_window_modal_dialog_font);
        tig_window_modal_dialog_font = TIG_FONT_HANDLE_INVALID;
    }

    for (index = 0; index < TIG_WINDOW_MODAL_DIALOG_CHOICE_COUNT; index++) {
        if (tig_window_modal_dialog_button_handles[index] != TIG_BUTTON_HANDLE_INVALID) {
            tig_button_destroy(tig_window_modal_dialog_button_handles[index]);
        }
    }
}

int tig_window_move(tig_window_handle_t window_handle, int x, int y)
{
    int window_index;
    TigWindow* win;

    int dx;
    int dy;
    int index;

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);

    // REMASTER: Redraw the old and new area when the window is visible (the
    // check was inverted, so a visible window left a stale copy behind), and
    // move the window's buttons with it. Button rects are in screen
    // coordinates; leaving them behind made them paint into the window at the
    // wrong offset, which showed up as duplicated buttons on the bottom bar
    // after the main menu had moved it.
    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    dx = x - win->frame.x;
    dy = y - win->frame.y;

    win->frame.x = x;
    win->frame.y = y;

    for (index = 0; index < win->num_buttons; index++) {
        tig_button_offset(win->buttons[index], dx, dy);
    }

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    return TIG_OK;
}

// REMASTER: Places `window_handle` immediately above bottom/world windows so
// crisp UI overlays (speech bubbles, dialogue options) stay below HUD bars,
// inventory, maps, and menus.
int tig_window_move_above_world(tig_window_handle_t window_handle)
{
    int insert_pos = 0;
    int window_index;
    TigWindow* win;

    if (!pop_window_stack(window_handle)) {
        return TIG_ERR_GENERIC;
    }

    while (insert_pos < tig_window_num_windows) {
        int idx = tig_window_handle_to_index(tig_window_stack[insert_pos]);
        if ((windows[idx].flags & TIG_WINDOW_ALWAYS_ON_BOTTOM) == 0) {
            break;
        }
        insert_pos++;
    }

    if (insert_pos < tig_window_num_windows) {
        memmove(&(tig_window_stack[insert_pos + 1]),
            &(tig_window_stack[insert_pos]),
            sizeof(tig_window_handle_t) * (tig_window_num_windows - insert_pos));
    }
    tig_window_stack[insert_pos] = window_handle;
    tig_window_num_windows++;

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);
    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    return TIG_OK;
}

// REMASTER: Moves and resizes a window's visible rect within its allocated
// video buffer bounds.
int tig_window_set_rect(tig_window_handle_t window_handle, int x, int y, int width, int height)
{
    int window_index;
    TigWindow* win;
    int max_w;
    int max_h;

    if (window_handle == TIG_WINDOW_HANDLE_INVALID || !tig_window_initialized) {
        return TIG_ERR_INVALID_PARAM;
    }

    window_index = tig_window_handle_to_index(window_handle);
    win = &(windows[window_index]);
    max_w = width;
    max_h = height;
    if (win->video_buffer != NULL) {
        TigVideoBufferData vb_data;
        if (tig_video_buffer_data(win->video_buffer, &vb_data) == TIG_OK) {
            max_w = vb_data.width;
            max_h = vb_data.height;
        }
    }
    width = SDL_clamp(width, 1, max_w);
    height = SDL_clamp(height, 1, max_h);

    if (win->frame.x == x && win->frame.y == y
        && win->frame.width == width && win->frame.height == height) {
        return TIG_OK;
    }

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    win->frame.x = x;
    win->frame.y = y;
    win->frame.width = width;
    win->frame.height = height;
    win->bounds.width = width;
    win->bounds.height = height;

    if ((win->flags & TIG_WINDOW_HIDDEN) == 0) {
        tig_window_invalidate_rect(&(win->frame));
    }

    return TIG_OK;
}
