#ifndef TIG_TYPES_H_
#define TIG_TYPES_H_

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#define SDL_INCLUDE_STDBOOL_H
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TIG_MAX_PATH 260

typedef unsigned int tig_art_id_t;
typedef unsigned int tig_button_handle_t;
typedef unsigned int tig_color_t;
typedef intptr_t tig_font_handle_t;
typedef unsigned int tig_window_handle_t;

typedef struct TigRect TigRect;
typedef struct TigVideoBuffer TigVideoBuffer;
typedef struct TigPaletteModifyInfo TigPaletteModifyInfo;
typedef struct TigArtBlitInfo TigArtBlitInfo;
typedef struct TigMessage TigMessage;
typedef struct TigBmp TigBmp;
typedef struct TigPalette TigPalette;

typedef enum TigError {
    // No error.
    TIG_OK = 0,

    // Indicates that the subsystem has not been initialized.
    TIG_ERR_NOT_INITIALIZED = 1,

    // Indicates that the subsystem is already initialized.
    TIG_ERR_ALREADY_INITIALIZED = 2,

    // Indicates that the subsystem has run out of free handles or has used all
    // slots reserved for appropriate objects. This typically means that
    // resources are exhausted.
    TIG_ERR_OUT_OF_HANDLES = 3,

    // Indicates that two rects have no intersection.
    TIG_ERR_NO_INTERSECTION = 4,

    // Indicates that memory allocation has failed.
    TIG_ERR_OUT_OF_MEMORY = 5,

    // Indicates that the screen surface is already locked.
    //
    // This error occurs when an attempt is made to lock a screen surface that
    // is already locked for access.
    TIG_ERR_ALREADY_LOCKED = 6,

    // Indicates that an underlying DirectX operation has failed.
    TIG_ERR_DIRECTX = 7,

    // Indicates that the internal message queue is empty.
    //
    // This error occurs when an attempt is made to dequeue next `TigMessage`
    // from the queue.
    TIG_ERR_MESSAGE_QUEUE_EMPTY = 10,

    // Indicates that a blit to screen operation has failed.
    TIG_ERR_BLIT = 11,

    // Indicates that some function parameter is invalid (i.e. out of range,
    // bad value, etc.).
    TIG_ERR_INVALID_PARAM = 12,

    // Indicates an I/O operation error.
    TIG_ERR_IO = 13,

    // Indicates a network error.
    TIG_ERR_NET = 14,

    // Indicates a generic error.
    TIG_ERR_GENERIC = 16,
} TigError;

typedef unsigned int TigInitFlags;

// Display FPS counter in the top-left corner of the window.
//
// NOTE: The counter is rendered using GDI which severely affects
// performance.
#define TIG_INITIALIZE_FPS 0x0001u

// Use intermediary buffer when rendering windows with color key.
#define TIG_INITIALIZE_SCRATCH_BUFFER 0x0010u

// Use windowed mode (otherwise fullscreen).
#define TIG_INITIALIZE_WINDOWED 0x0020u

// Respect settings provided in `TigInitInfo::x` and `TigInitInfo::y`
// (otherwise the window is centered in the screen).
#define TIG_INITIALIZE_POSITIONED 0x0100u

// Completely disables sound system.
#define TIG_INITIALIZE_NO_SOUND 0x2000u

// Use `TigInitInfo::window_name` to set window name (otherwise it's set to
// the executable name).
#define TIG_INITIALIZE_SET_WINDOW_NAME 0x4000u

typedef int (*TigArtFilePathResolver)(tig_art_id_t art_id, char* path, size_t maxlen);
typedef tig_art_id_t (*TigArtIdResetFunc)(tig_art_id_t art_id);
typedef int (*TigSoundFilePathResolver)(int sound_id, char* path, size_t maxlen);

typedef struct TigInitInfo {
    TigInitFlags flags;
    int x;
    int y;
    int width;
    int height;
    int bpp;
    TigArtFilePathResolver art_file_path_resolver;
    TigArtIdResetFunc art_id_reset_func;
    TigSoundFilePathResolver sound_file_path_resolver;
    const char* mss_redist_path;
    unsigned int texture_width;
    unsigned int texture_height;
    const char* window_name;

    // REMASTER: Layered rendering. When non-zero, `width` x `height` is the
    // interface (UI) space that all windows, buttons and the mouse use, while
    // windows flagged `TIG_WINDOW_WORLD` (the game world) are drawn at
    // `world_width` x `world_height`. Both layers are stretched to the screen
    // separately, so the interface can be magnified more than the world.
    int world_width;
    int world_height;

    // REMASTER: When positive (and `world_width` is set), the interface space
    // is computed from the actual output size so the interface appears
    // magnified exactly `ui_scale` times on screen; `width`/`height` are
    // overwritten with the result. Negative: the interface space is 600 high
    // (the 800x600 layout fills the screen height).
    float ui_scale;

    // REMASTER: How the layers are stretched to the screen (layered rendering
    // only): 0 = "sharp" (pixel-art scaling), 1 = "smooth" (Lanczos shader on
    // the GPU renderer; falls back to sharp when unavailable).
    int upscale_filter;

    // REMASTER: Draw interface windows into buffers twice their size (layered
    // rendering only), so high-resolution interface art can be shown. Off:
    // the interface is drawn at its own size as before.
    bool ui_hd;

    // REMASTER: Strength of the contrast-adaptive sharpening of the world layer
    // with the smooth filter (0 = off, 1 = strongest).
    float sharpen;

    // REMASTER: World post-processing settings (smooth GPU renderer only,
    // 0 = off .. 1 = strongest).
    float bloom;
    float atmosphere;
    float vignette;
    float relief;
    float water_fx;
    float fog_fx;

    // REMASTER: GPU 2x HD world rendering (smooth GPU renderer only).
    // `world_hd_mask` selects which art categories load 2x HD textures from `hd\`.
    bool world_hd;
    unsigned int world_hd_mask;
} TigInitInfo;

// REMASTER: Bitmask flags for `TigInitInfo::world_hd_mask`.
#define TIG_WORLD_HD_TILES    0x01u
#define TIG_WORLD_HD_WALLS    0x02u
#define TIG_WORLD_HD_SCENERY  0x04u
#define TIG_WORLD_HD_CRITTERS 0x08u
#define TIG_WORLD_HD_ALL      (TIG_WORLD_HD_TILES | TIG_WORLD_HD_WALLS | TIG_WORLD_HD_SCENERY | TIG_WORLD_HD_CRITTERS)

#ifdef __cplusplus
}
#endif

#endif /* TIG_TYPES_H_ */
