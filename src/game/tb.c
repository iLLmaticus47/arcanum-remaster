#include "game/tb.h"

#include "game/gamelib.h"
#include "game/object.h"
#include "game/remaster_config.h"
#include "game/tc.h" // REMASTER: avoid overlapping active dialogue options

/**
 * The maximum number of text bubbles that can be active simultaneously.
 */
#define MAX_TEXT_BUBBLES 8

/**
 * The maximum width of the text bubble rectangle.
 */
#define TEXT_BUBBLE_WIDTH 200

/**
 * The maximum height of the text bubble rectangle.
 */
#define TEXT_BUBBLE_HEIGHT 200

typedef unsigned int TextBubbleFlags;

/**
 * Flag indicating that a text bubble is currently active.
 */
#define TEXT_BUBBLE_IN_USE 0x0001u

/**
 * Flag indicating that a text bubble is permanent and does not expire
 * automatically.
 */
#define TEXT_BUBBLE_PERMANENT 0x0002u

/**
 * Describes possible positions for text bubbles relative to a game object.
 */
typedef enum TbPosition {
    TB_POS_INVALID = -1,
    TB_POS_TOP,
    TB_POS_TOP_RIGHT,
    TB_POS_RIGHT,
    TB_POS_BOTTOM_RIGHT,
    TB_POS_BOTTOM,
    TB_POS_BOTTOM_LEFT,
    TB_POS_LEFT,
    TB_POS_TOP_LEFT,
    TB_POS_COUNT,
} TbPosition;

/**
 * Represents a text bubble associated with a game object.
 */
typedef struct TextBubble {
    /* 0000 */ TextBubbleFlags flags;
    /* 0008 */ int64_t obj;
    /* 0010 */ tig_timestamp_t timestamp;
    /* 0014 */ int duration; // Duration (in milliseconds) the bubble remains visible.
    /* 0018 */ TigVideoBuffer* video_buffer;
    /* 001C */ TigRect rect;
    /* 002C */ TbPosition pos;
    TigRect last_rect; // REMASTER: last invalidated/drawn world rect (tracks zoom changes)
} TextBubble;

static void tb_remove_internal(TextBubble* tb);
static void tb_get_rect(TextBubble* tb, TigRect* rect);
static void tb_calc_rect(TextBubble* tb, int64_t loc, int offset_x, int offset_y, TigRect* rect);
static void tb_visible_safe_rect(TigRect* safe_out);
static void tb_text_duration_changed(void);
static TextBubble* find_text_bubble(int64_t obj);
static TextBubble* find_free_text_bubble(int64_t obj);
static void adjust_text_bubble_rect(TigRect* rect, TbPosition pos);

/**
 * Color values (RGB) for text bubble types.
 *
 * 0x5B8EA0
 */
static uint8_t tb_colors[TB_TYPE_COUNT][3] = {
    /* TB_TYPE_WHITE */ { 255, 255, 255 },
    /*   TB_TYPE_RED */ { 255, 0, 0 },
    /* TB_TYPE_GREEN */ { 0, 255, 0 },
    /*  TB_TYPE_BLUE */ { 0, 0, 255 },
};

/**
 * The maximum text bubble bounds (in it's own coordinate system).
 *
 * 0x5B8EB0
 */
static TigRect tb_content_rect = { 0, 0, TEXT_BUBBLE_WIDTH, TEXT_BUBBLE_HEIGHT };

// REMASTER: Speech text scale (remaster.ini `TextScale`, shared with dialogue
// options). Text is laid out as before in each bubble's buffer and drawn
// `tb_scale` times larger (sharply) into `tb_big_buffers`, which is shown.
static float tb_scale = 1.0f;
static TigVideoBuffer* tb_big_buffers[MAX_TEXT_BUBBLES];
static bool tb_use_ui_layer;
static tig_window_handle_t tb_ui_windows[MAX_TEXT_BUBBLES];

static void tb_ui_update_window(int idx, bool upload_pixels);

static int tb_scaled(int value)
{
    return (int)SDL_floorf((float)value * tb_scale + 0.5f);
}

// The buffer shown on screen for bubble `tb`.
static TigVideoBuffer* tb_shown_buffer(TextBubble* tb);

/**
 * Table defining preferred text bubble positions for nine screen cells. Each
 * row corresponds to a cell, with columns listing position preferences in
 * order.
 *
 * 0x5B8EC0
 */
static TbPosition tb_placement_tbl[9][TB_POS_COUNT] = {
    { TB_POS_TOP, TB_POS_TOP_LEFT, TB_POS_LEFT, TB_POS_BOTTOM_LEFT, TB_POS_BOTTOM, TB_POS_TOP_RIGHT, TB_POS_RIGHT, TB_POS_BOTTOM_RIGHT },
    { TB_POS_TOP, TB_POS_TOP_RIGHT, TB_POS_TOP_LEFT, TB_POS_RIGHT, TB_POS_LEFT, TB_POS_BOTTOM_RIGHT, TB_POS_BOTTOM_LEFT, TB_POS_BOTTOM },
    { TB_POS_TOP, TB_POS_TOP_RIGHT, TB_POS_RIGHT, TB_POS_BOTTOM_RIGHT, TB_POS_BOTTOM, TB_POS_TOP_LEFT, TB_POS_LEFT, TB_POS_BOTTOM_LEFT },
    { TB_POS_TOP_LEFT, TB_POS_LEFT, TB_POS_BOTTOM_LEFT, TB_POS_TOP, TB_POS_BOTTOM, TB_POS_TOP_RIGHT, TB_POS_BOTTOM_RIGHT, TB_POS_RIGHT },
    { TB_POS_TOP, TB_POS_TOP_RIGHT, TB_POS_RIGHT, TB_POS_BOTTOM_RIGHT, TB_POS_BOTTOM, TB_POS_BOTTOM_LEFT, TB_POS_LEFT, TB_POS_TOP_LEFT },
    { TB_POS_TOP_RIGHT, TB_POS_RIGHT, TB_POS_BOTTOM_RIGHT, TB_POS_TOP, TB_POS_BOTTOM, TB_POS_TOP_LEFT, TB_POS_BOTTOM_LEFT, TB_POS_LEFT },
    { TB_POS_TOP_LEFT, TB_POS_LEFT, TB_POS_BOTTOM_LEFT, TB_POS_BOTTOM, TB_POS_BOTTOM_RIGHT, TB_POS_RIGHT, TB_POS_TOP_RIGHT, TB_POS_TOP },
    { TB_POS_BOTTOM, TB_POS_BOTTOM_RIGHT, TB_POS_BOTTOM_LEFT, TB_POS_RIGHT, TB_POS_LEFT, TB_POS_TOP_RIGHT, TB_POS_TOP_LEFT, TB_POS_TOP },
    { TB_POS_TOP_RIGHT, TB_POS_RIGHT, TB_POS_BOTTOM_RIGHT, TB_POS_BOTTOM, TB_POS_BOTTOM_LEFT, TB_POS_LEFT, TB_POS_TOP_LEFT, TB_POS_TOP },
};

/**
 * Parent window bounds.
 *
 * 0x602920
 */
static TigRect tb_iso_content_rect;

/**
 * Text bubbles.
 *
 * 0x602930
 */
static TextBubble tb_text_bubbles[MAX_TEXT_BUBBLES];

/**
 * Function pointer to invalidate a rectangle in the parent window.
 *
 * 0x602AB0
 */
static IsoInvalidateRectFunc* tb_iso_window_invalidate_rect;

/**
 * Flag indicating whether text bubbles rendering is enabled.
 *
 * 0x602AB4
 */
static bool tb_enabled;

/**
 * The default duration (in milliseconds) that text bubbles remain visible.
 *
 * 0x602AB8
 */
static int tb_text_duration;

/**
 * Handle to the parent window.
 *
 * 0x602ABC
 */
static tig_window_handle_t tb_iso_window_handle;

/**
 * 0x602AC0
 */
static int dword_602AC0;

/**
 * Background color for text bubbles.
 *
 * 0x602AC4
 */
static tig_color_t tb_background_color;

/**
 * Editor view options.
 *
 * 0x602AC8
 */
static ViewOptions tb_view_options;

/**
 * Fonts for text bubble types.
 *
 * 0x602AD0
 */
static tig_font_handle_t tb_fonts[TB_TYPE_COUNT];

/**
 * Called when the game is initialized.
 *
 * 0x4D5B80
 */
bool tb_init(GameInitInfo* init_info)
{
    TigWindowData window_data;
    TigVideoBufferCreateInfo vb_create_info;
    int idx;
    TigFont font;

    // Retrieve window data to set up content rectangle.
    if (tig_window_data(init_info->iso_window_handle, &window_data) != TIG_OK) {
        return false;
    }

    tb_iso_window_handle = init_info->iso_window_handle;
    tb_iso_window_invalidate_rect = init_info->invalidate_rect_func;

    tb_iso_content_rect.x = 0;
    tb_iso_content_rect.y = 0;
    tb_iso_content_rect.width = window_data.rect.width;
    tb_iso_content_rect.height = window_data.rect.height;

    tb_view_options.type = VIEW_TYPE_ISOMETRIC;

    tb_enabled = true;
    tb_background_color = tig_color_make(0, 0, 255);

    // Set up video buffer creation parameters.
    vb_create_info.flags = TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY | TIG_VIDEO_BUFFER_CREATE_COLOR_KEY;
    vb_create_info.width = TEXT_BUBBLE_WIDTH;
    vb_create_info.height = TEXT_BUBBLE_HEIGHT;
    vb_create_info.background_color = tb_background_color;
    vb_create_info.color_key = tb_background_color;

    dword_602AC0 = tig_color_make(0, 0, 0);

    // Create video buffers for each text bubble.
    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if (tig_video_buffer_create(&vb_create_info, &(tb_text_bubbles[idx].video_buffer)) != TIG_OK) {
            // Clean up previously allocated buffers.
            while (--idx >= 0) {
                tig_video_buffer_destroy(tb_text_bubbles[idx].video_buffer);
            }

            // Something went wrong.
            return false;
        }
    }

    // REMASTER: In layered mode, draw speech bubbles on crisp interface-layer
    // click-through overlay windows so speech text never blurs when zooming the
    // world camera in or out, and always stays clamped inside the visible view.
    {
        int ui_w = 0;
        int ui_h = 0;

        tig_window_screen_size(&ui_w, &ui_h);
        tb_use_ui_layer = ui_w > 0 && ui_h > 0
            && (ui_w != window_data.rect.width || ui_h != window_data.rect.height
                || tig_video_world_zoom_min_get() < 0.999f);

        if (tb_use_ui_layer) {
            tb_scale = SDL_clamp(remaster_config_get()->text_scale / 1.5f, 1.0f, 2.0f);
        } else {
            tb_scale = SDL_clamp(remaster_config_get()->text_scale, 1.0f, 3.0f);
        }
    }

    if (tb_scale > 1.0f) {
        TigVideoBufferCreateInfo big_create_info = vb_create_info;

        big_create_info.width = tb_scaled(TEXT_BUBBLE_WIDTH);
        big_create_info.height = tb_scaled(TEXT_BUBBLE_HEIGHT);
        for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
            if (tig_video_buffer_create(&big_create_info, &(tb_big_buffers[idx])) != TIG_OK) {
                tb_big_buffers[idx] = NULL;
            }
        }
    }

    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        tb_ui_windows[idx] = TIG_WINDOW_HANDLE_INVALID;
    }

    if (tb_use_ui_layer) {
        TigWindowData ui_wd;

        SDL_zero(ui_wd);
        ui_wd.flags = TIG_WINDOW_TRANSPARENT | TIG_WINDOW_CLICK_THROUGH | TIG_WINDOW_HIDDEN;
        ui_wd.rect.x = 0;
        ui_wd.rect.y = 0;
        ui_wd.rect.width = tb_scaled(TEXT_BUBBLE_WIDTH);
        ui_wd.rect.height = tb_scaled(TEXT_BUBBLE_HEIGHT);
        ui_wd.background_color = tb_background_color;
        ui_wd.color_key = tb_background_color;
        for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
            if (tig_window_create(&ui_wd, &(tb_ui_windows[idx])) == TIG_OK) {
                tig_window_move_above_world(tb_ui_windows[idx]);
            } else {
                tb_ui_windows[idx] = TIG_WINDOW_HANDLE_INVALID;
            }
        }
    }

    // Set up font creation parameters.
    font.flags = TIG_FONT_NO_ALPHA_BLEND | TIG_FONT_CENTERED | TIG_FONT_SHADOW;
    tig_art_interface_id_create(229, 0, 0, 0, &(font.art_id));

    // Create fonts for each text bubble type with appropriate colors.
    for (idx = 0; idx < TB_TYPE_COUNT; idx++) {
        font.color = tig_color_make(tb_colors[idx][0], tb_colors[idx][1], tb_colors[idx][2]);
        tig_font_create(&font, &(tb_fonts[idx]));
    }

    // Register `text duration` setting and initialize it.
    settings_register(&settings, TEXT_DURATION_KEY, "6", tb_text_duration_changed);
    tb_text_duration_changed();

    return true;
}

/**
 * Called when the game is being reset.
 *
 * 0x4D5DB0
 */
void tb_reset(void)
{
    tb_clear();
}

/**
 * Called when the game shuts down.
 *
 * 0x4D5DC0
 */
void tb_exit(void)
{
    int idx;

    // Clear all active text bubbles.
    tb_clear();

    // Destroy fonts for each text bubble type.
    for (idx = 0; idx < TB_TYPE_COUNT; idx++) {
        tig_font_destroy(tb_fonts[idx]);
    }

    // Destroy video buffers and overlay windows for each text bubble.
    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if (tb_ui_windows[idx] != TIG_WINDOW_HANDLE_INVALID) {
            tig_window_destroy(tb_ui_windows[idx]);
            tb_ui_windows[idx] = TIG_WINDOW_HANDLE_INVALID;
        }
        tig_video_buffer_destroy(tb_text_bubbles[idx].video_buffer);
        if (tb_big_buffers[idx] != NULL) {
            tig_video_buffer_destroy(tb_big_buffers[idx]);
            tb_big_buffers[idx] = NULL;
        }
    }
    tb_use_ui_layer = false;

    tb_iso_window_handle = TIG_WINDOW_HANDLE_INVALID;
    tb_iso_window_invalidate_rect = NULL;
}

/**
 * Called when the window size has changed.
 *
 * 0x4D5E20
 */
void tb_resize(GameResizeInfo* resize_info)
{
    tb_iso_content_rect = resize_info->content_rect;
    tb_iso_window_handle = resize_info->window_handle;
}

/**
 * Called when view settings have changed.
 *
 * 0x4D5E60
 */
void tb_update_view(ViewOptions* view_options)
{
    tb_view_options = *view_options;
}

/**
 * Called when the map is closed.
 *
 * 0x4D5E80
 */
void tb_map_close(void)
{
    tb_clear();
}

/**
 * Toggles the visibility of text bubbles.
 *
 * 0x4D5E90
 */
void tb_toggle(void)
{
    int idx;
    tb_enabled = !tb_enabled;
    if (tb_use_ui_layer) {
        for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
            if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0) {
                tb_ui_update_window(idx, false);
            }
        }
    }
}

static void tb_ui_update_window(int idx, bool upload_pixels)
{
    TextBubble* tb;
    tig_window_handle_t win;
    TigRect rect;

    if (!tb_use_ui_layer || idx < 0 || idx >= MAX_TEXT_BUBBLES) {
        return;
    }

    tb = &(tb_text_bubbles[idx]);
    win = tb_ui_windows[idx];
    if (win == TIG_WINDOW_HANDLE_INVALID) {
        return;
    }

    if (!tb_enabled
        || tb_view_options.type != VIEW_TYPE_ISOMETRIC
        || (tb->flags & TEXT_BUBBLE_IN_USE) == 0) {
        if (!tig_window_is_hidden(win)) {
            tig_window_hide(win);
        }
        return;
    }

    if (upload_pixels && tb->rect.width > 0 && tb->rect.height > 0) {
        TigRect dst_r = { 0, 0, tb->rect.width, tb->rect.height };
        tig_window_fill(win, NULL, tb_background_color);
        tig_window_copy_from_vbuffer(win, &dst_r, tb_shown_buffer(tb), &(tb->rect));
    }

    tb_get_rect(tb, &rect);
    if (rect.width <= 0 || rect.height <= 0) {
        if (!tig_window_is_hidden(win)) {
            tig_window_hide(win);
        }
        return;
    }

    tig_window_set_rect(win, rect.x, rect.y, rect.width, rect.height);
    if (upload_pixels) {
        tig_window_move_above_world(win);
    }
    if (tig_window_is_hidden(win)) {
        tig_window_show(win);
    } else if (upload_pixels) {
        tig_window_invalidate_rect(&rect);
    }
    tb->last_rect = rect;
}

void tb_sync_zoom(void)
{
    int idx;

    if (!tb_use_ui_layer) {
        return;
    }

    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0) {
            tb_ui_update_window(idx, false);
        }
    }
}

/**
 * Called every frame.
 *
 * 0x4D5EB0
 */
void tb_ping(tig_timestamp_t timestamp)
{
    int idx;
    TigRect rect;

    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        // Check if the bubble has expired.
        if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0) {
            if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_PERMANENT) == 0
                && tig_timer_between(tb_text_bubbles[idx].timestamp, timestamp) > tb_text_bubbles[idx].duration) {
                if (!tb_use_ui_layer) {
                    tb_get_rect(&(tb_text_bubbles[idx]), &rect);
                    if (tb_text_bubbles[idx].last_rect.width > 0 && tb_text_bubbles[idx].last_rect.height > 0) {
                        tig_rect_union(&rect, &(tb_text_bubbles[idx].last_rect), &rect);
                    }
                    tb_iso_window_invalidate_rect(&rect);
                }

                // Destroy the bubble.
                tb_remove_internal(&(tb_text_bubbles[idx]));
            } else if (tb_use_ui_layer) {
                tb_ui_update_window(idx, false);
            } else {
                tb_get_rect(&(tb_text_bubbles[idx]), &rect);
                if (tb_text_bubbles[idx].last_rect.width > 0
                    && (rect.x != tb_text_bubbles[idx].last_rect.x
                        || rect.y != tb_text_bubbles[idx].last_rect.y
                        || rect.width != tb_text_bubbles[idx].last_rect.width
                        || rect.height != tb_text_bubbles[idx].last_rect.height)) {
                    TigRect combined;
                    tig_rect_union(&(tb_text_bubbles[idx].last_rect), &rect, &combined);
                    tb_text_bubbles[idx].last_rect = rect;
                    tb_iso_window_invalidate_rect(&combined);
                }
            }
        }
    }
}

/**
 * Renders all active text bubbles to the window.
 *
 * 0x4D5F10
 */
void tb_draw(GameDrawInfo* draw_info)
{
    int idx;
    TigRect tb_rect;
    TigRectListNode* node;
    TigRect dst_rect;
    TigRect src_rect;

    // Ensure text bubble rendering is enabled.
    if (!tb_enabled || tb_use_ui_layer) {
        return;
    }

    // Ensure we're in isometric view. The text bubble module is not supposed
    // to work in the editor.
    if (tb_view_options.type != VIEW_TYPE_ISOMETRIC) {
        return;
    }

    // Iterate through active text bubbles.
    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0) {
            // Get the bubble's screen rect.
            tb_get_rect(&(tb_text_bubbles[idx]), &tb_rect);
            tb_text_bubbles[idx].last_rect = tb_rect; // REMASTER

            // Iterate through dirty rects to check if text bubble needs to be
            // rendered at all.
            node = *draw_info->rects;
            while (node != NULL) {
                if (tig_rect_intersection(&tb_rect, &(node->rect), &dst_rect) == TIG_OK) {
                    // Calculate source rect.
                    src_rect.x = dst_rect.x + tb_text_bubbles[idx].rect.x - tb_rect.x;
                    src_rect.y = dst_rect.y + tb_text_bubbles[idx].rect.y - tb_rect.y;
                    src_rect.width = dst_rect.width;
                    src_rect.height = dst_rect.height;

                    // Copy the affected portion of text bubble's video buffer
                    // onto the window.
                    tig_window_copy_from_vbuffer(tb_iso_window_handle,
                        &dst_rect,
                        tb_shown_buffer(&(tb_text_bubbles[idx])), // REMASTER
                        &src_rect);
                }
                node = node->next;
            }
        }
    }
}

TigVideoBuffer* tb_shown_buffer(TextBubble* tb)
{
    int idx = (int)(tb - tb_text_bubbles);

    if (tb_scale > 1.0f && idx >= 0 && idx < MAX_TEXT_BUBBLES && tb_big_buffers[idx] != NULL) {
        return tb_big_buffers[idx];
    }

    return tb->video_buffer;
}

/**
 * Adds a new text bubble for a game object.
 *
 * 0x4D5FE0
 */
void tb_add(int64_t obj, int type, const char* str)
{
    TextBubble* tb;
    TigRect dirty_rect;

    // Find or allocate a text bubble for the object.
    tb = find_free_text_bubble(obj);
    if (tb == NULL) {
        return;
    }

    // Reset video buffer with the background color.
    tig_video_buffer_fill(tb->video_buffer, &tb_content_rect, tb_background_color);

    // Render text to the video buffer.
    // REMASTER: ...and enlarged into the buffer shown on screen.
    if (tb_shown_buffer(tb) != tb->video_buffer) {
        TigRect big_rect;

        big_rect.x = 0;
        big_rect.y = 0;
        big_rect.width = tb_scaled(TEXT_BUBBLE_WIDTH);
        big_rect.height = tb_scaled(TEXT_BUBBLE_HEIGHT);
        tig_video_buffer_fill(tb_shown_buffer(tb), &big_rect, tb_background_color);
        tig_font_hd_begin(tb->video_buffer, tb_shown_buffer(tb), tb_scale);
    }

    tig_font_push(tb_fonts[type]);
    tig_font_write(tb->video_buffer, str, &tb_content_rect, &dirty_rect);
    tig_font_pop();

    if (tb_shown_buffer(tb) != tb->video_buffer) {
        tig_font_hd_end();

        // The shown text occupies the enlarged area.
        dirty_rect.width = tb_scaled(dirty_rect.x + dirty_rect.width) - tb_scaled(dirty_rect.x);
        dirty_rect.height = tb_scaled(dirty_rect.y + dirty_rect.height) - tb_scaled(dirty_rect.y);
        dirty_rect.x = tb_scaled(dirty_rect.x);
        dirty_rect.y = tb_scaled(dirty_rect.y);
    }

    // Set up the text bubble properties.
    tb->timestamp = gamelib_ping_time;
    tb->duration = tb_text_duration;
    tb->flags = TEXT_BUBBLE_IN_USE;
    tb->obj = obj;
    tb->rect = dirty_rect;
    tb->pos = TB_POS_INVALID;

    // Mark the object as having a text bubble.
    object_flags_set(obj, OF_TEXT);

    // Invalidate the screen rect as dirty or present the UI overlay window.
    if (tb_use_ui_layer) {
        tb_ui_update_window((int)(tb - tb_text_bubbles), true);
    } else {
        tb_get_rect(tb, &dirty_rect);
        tb->last_rect = dirty_rect; // REMASTER
        tb_iso_window_invalidate_rect(&dirty_rect);
    }
}

/**
 * Sets the expiration time for a text bubble.
 *
 * Does nothing if the object have no associated text bubble.
 *
 * 0x4D6160
 */
void tb_expire_in(int64_t obj, int seconds)
{
    TextBubble* tb;

    // Find the text bubble for the object.
    tb = find_text_bubble(obj);
    if (tb == NULL) {
        return;
    }

    if (seconds == TB_EXPIRE_NEVER) {
        // Special case - mark text bubble as permanent.
        tb->flags |= TEXT_BUBBLE_PERMANENT;
    } else {
        // Update duration.
        tb->flags &= ~TEXT_BUBBLE_PERMANENT;
        tb->timestamp = gamelib_ping_time;
        tb->duration = (seconds >= 0) ? 1000 * seconds : tb_text_duration;
    }
}

/**
 * Called when the game object's position is about to change.
 *
 * 0x4D6210
 */
void tb_notify_moved(int64_t obj, int64_t loc, int offset_x, int offset_y)
{
    TextBubble* tb;
    TigRect rect;
    TigRect new_rect;

    // Find the text bubble for the object.
    tb = find_text_bubble(obj);
    if (tb == NULL) {
        return;
    }

    if (tb_use_ui_layer) {
        tb_ui_update_window((int)(tb - tb_text_bubbles), false);
        return;
    }

    // Retrieve current screen rect (based on the current object's position).
    tb_get_rect(tb, &rect);

    // Calculate the new screen rect.
    tb_calc_rect(tb, loc, offset_x, offset_y, &new_rect);

    // Invalidate the combined area.
    if (tb->last_rect.width > 0 && tb->last_rect.height > 0) {
        tig_rect_union(&rect, &(tb->last_rect), &rect);
    }
    tig_rect_union(&rect, &new_rect, &rect);
    tb->last_rect = new_rect; // REMASTER
    tb_iso_window_invalidate_rect(&rect);
}

/**
 * Removes a text bubble associated with a game object.
 *
 * 0x4D62B0
 */
void tb_remove(int64_t obj)
{
    TextBubble* tb;
    unsigned int flags;

    // Find and remove the text bubble if it exists.
    tb = find_text_bubble(obj);
    if (tb != NULL) {
        tb_remove_internal(tb);
    } else {
        // Clear the text flag on the object to maintain consistency.
        flags = obj_field_int32_get(obj, OBJ_F_FLAGS);
        flags &= ~OF_TEXT;
        obj_field_int32_set(obj, OBJ_F_FLAGS, flags);
    }
}

/**
 * Clears all active text bubbles.
 *
 * 0x4D6320
 */
void tb_clear(void)
{
    int idx;

    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0) {
            tb_remove_internal(&(tb_text_bubbles[idx]));
        }
    }
}

/**
 * Internal function to remove a text bubble and clean up its resources.
 *
 * 0x4D6350
 */
void tb_remove_internal(TextBubble* tb)
{
    TigRect rect;
    unsigned int flags;

    // Hide overlay window or invalidate the bubble's world screen area.
    if (tb_use_ui_layer) {
        int idx = (int)(tb - tb_text_bubbles);
        if (idx >= 0 && idx < MAX_TEXT_BUBBLES && tb_ui_windows[idx] != TIG_WINDOW_HANDLE_INVALID) {
            tig_window_hide(tb_ui_windows[idx]);
        }
    } else {
        tb_get_rect(tb, &rect);
        if (tb->last_rect.width > 0 && tb->last_rect.height > 0) {
            tig_rect_union(&rect, &(tb->last_rect), &rect);
        }
        tb_iso_window_invalidate_rect(&rect);
    }

    // Clear the text flag on the associated object.
    flags = obj_field_int32_get(tb->obj, OBJ_F_FLAGS);
    flags &= ~OF_TEXT;
    obj_field_int32_set(tb->obj, OBJ_F_FLAGS, flags);

    // Reset the text bubble's properties.
    tb->flags = 0;
    tb->obj = OBJ_HANDLE_NULL;
    SDL_zero(tb->last_rect); // REMASTER
}

/**
 * Retrieves the screen rectangle for a text bubble.
 *
 * 0x4D63B0
 */
void tb_get_rect(TextBubble* tb, TigRect* rect)
{
    int64_t loc;
    int offset_x;
    int offset_y;

    // Retrieve the object's position and offsets.
    loc = obj_field_int64_get(tb->obj, OBJ_F_LOCATION);
    offset_x = obj_field_int32_get(tb->obj, OBJ_F_OFFSET_X);
    offset_y = obj_field_int32_get(tb->obj, OBJ_F_OFFSET_Y);

    // Calculate the screen rectangle.
    tb_calc_rect(tb, loc, offset_x, offset_y, rect);
}

// REMASTER: Computes the safe area (in interface coordinates when
// `tb_use_ui_layer` is active, below the top bar and above the bottom bar /
// active dialogue options).
static void tb_visible_safe_rect(TigRect* safe_out)
{
    int ui_w = 0;
    int ui_h = 0;
    TigRect tc_rect;

    if (tb_use_ui_layer) {
        int left;
        int top;
        int right;
        int bottom;

        tig_window_screen_size(&ui_w, &ui_h);
        left = 8;
        top = 45;
        right = ui_w > 16 ? ui_w - 8 : ui_w;
        bottom = ui_h > 170 ? ui_h - 165 : ui_h - 8;

        if (tc_get_active_rect(&tc_rect) && tc_rect.y - 6 < bottom && tc_rect.y - 6 > top + 30) {
            bottom = tc_rect.y - 6;
        }
        if (right <= left) {
            left = 0;
            right = ui_w;
        }
        if (bottom <= top) {
            top = 0;
            bottom = ui_h;
        }

        safe_out->x = left;
        safe_out->y = top;
        safe_out->width = right - left;
        safe_out->height = bottom - top;
        return;
    }

    *safe_out = tb_iso_content_rect;
}

/**
 * Computes the text bubble's screen rectangle based on object location and
 * offsets.
 *
 * 0x4D6410
 */
void tb_calc_rect(TextBubble* tb, int64_t loc, int offset_x, int offset_y, TigRect* rect)
{
    int64_t x;
    int64_t y;
    int cell;
    int attempt;
    TigRect safe;
    int cx;
    int cy;

    // Retrieve world screen coordinates of the location.
    location_xy(loc, &x, &y);

    // Center it and offset by the given values.
    x += offset_x + 40;
    y += offset_y + 20;

    // Check for coordinate overflow and return an empty rectangle if invalid.
    if (x < INT_MIN
        || x > INT_MAX
        || y < INT_MIN
        || y > INT_MAX) {
        rect->x = 0;
        rect->y = 0;
        rect->width = 0;
        rect->height = 0;
        return;
    }

    // REMASTER: Project from world pixels to crisp interface coordinates.
    if (tb_use_ui_layer) {
        int sx = (int)x;
        int sy = (int)y;
        tig_window_world_to_screen(&sx, &sy);
        x = sx;
        y = sy;
    }

    // Set the rectangle's size based on the bubble's content.
    rect->width = tb->rect.width;
    rect->height = tb->rect.height;

    tb_visible_safe_rect(&safe);

    // Hide non-permanent ambient barks from speakers far off-screen.
    if (tb_use_ui_layer
        && (tb->flags & TEXT_BUBBLE_PERMANENT) == 0
        && (x < safe.x - 100 || x > safe.x + safe.width + 100
            || y < safe.y - 100 || y > safe.y + safe.height + 100)) {
        rect->x = 0;
        rect->y = 0;
        rect->width = 0;
        rect->height = 0;
        return;
    }

    // Re-pick placement if unset or if camera zoom pushed the previous slot
    // outside the visible safe viewport.
    if (tb->pos != TB_POS_INVALID) {
        rect->x = (int)x;
        rect->y = (int)y;
        adjust_text_bubble_rect(rect, tb->pos);
        if (rect->x < safe.x
            || rect->y < safe.y
            || rect->x + rect->width > safe.x + safe.width
            || rect->y + rect->height > safe.y + safe.height) {
            tb->pos = TB_POS_INVALID;
        }
    }

    // Determine the bubble's position if not already set.
    if (tb->pos == TB_POS_INVALID) {
        tb->pos = TB_POS_TOP;

        // Calculate the screen cell relative to the visible viewport center.
        cx = safe.x + safe.width / 2;
        cy = safe.y + safe.height / 2;
        cell = 0;
        if (x >= cx - 20) {
            if (x >= cx + 20) {
                cell += 2;
            } else {
                cell += 1;
            }
        }

        if (y >= cy - 50) {
            if (y >= cy + 50) {
                cell += 6;
            } else {
                cell += 3;
            }
        }

        // Try different positions until one fits within the safe viewport.
        for (attempt = 0; attempt < TB_POS_COUNT; attempt++) {
            rect->x = (int)x;
            rect->y = (int)y;

            // Adjust the rectangle based on the current position attempt.
            adjust_text_bubble_rect(rect, tb_placement_tbl[cell][attempt]);

            // Check if the adjusted rectangle fits within the visible area.
            if (rect->x >= safe.x
                && rect->y >= safe.y
                && rect->x + rect->width <= safe.x + safe.width
                && rect->y + rect->height <= safe.y + safe.height) {
                tb->pos = tb_placement_tbl[cell][attempt];
                break;
            }
        }
    }

    // Set the base position and apply the final adjustment.
    rect->x = (int)x;
    rect->y = (int)y;

    adjust_text_bubble_rect(rect, tb->pos);

    // REMASTER: Always clamp permanent dialogue speech and on-screen speakers
    // inside the visible safe viewport so text never disappears off screen.
    if ((tb->flags & TEXT_BUBBLE_PERMANENT) != 0
        || (x >= safe.x - 100 && x <= safe.x + safe.width + 100
            && y >= safe.y - 100 && y <= safe.y + safe.height + 100)) {
        if (rect->width <= safe.width) {
            rect->x = SDL_clamp(rect->x, safe.x, safe.x + safe.width - rect->width);
        } else {
            rect->x = safe.x + (safe.width - rect->width) / 2;
        }
        if (rect->height <= safe.height) {
            rect->y = SDL_clamp(rect->y, safe.y, safe.y + safe.height - rect->height);
        } else {
            rect->y = safe.y;
        }
    }
}

/**
 * Called when `text duration` setting is changed.
 *
 * 0x4D67F0
 */
void tb_text_duration_changed(void)
{
    int index;

    // Calculate the new duration based on the setting (scaled to milliseconds).
    tb_text_duration = settings_get_value(&settings, TEXT_DURATION_KEY) * 1000;

    // Update the duration of all non-permanent active bubbles.
    for (index = 0; index < MAX_TEXT_BUBBLES; index++) {
        if ((tb_text_bubbles[index].flags & TEXT_BUBBLE_IN_USE) != 0
            && (tb_text_bubbles[index].flags & TEXT_BUBBLE_PERMANENT) == 0) {
            // FIX: There is an error in the original code which additionally
            // multiplies this value by 1000 (effectively scaling it to
            // microseconds).
            tb_text_bubbles[index].duration = tb_text_duration;
        }
    }
}

/**
 * Finds an existing text bubble associated with a given object.
 *
 * Returns `NULL` if object does not have an active text bubble.
 */
TextBubble* find_text_bubble(int64_t obj)
{
    int idx;

    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0
            && tb_text_bubbles[idx].obj == obj) {
            return &(tb_text_bubbles[idx]);
        }
    }

    return NULL;
}

/**
 * Finds a free text bubble slot or reuses an existing one for a given object.
 *
 * If no free slot exists, replaces the oldest non-permanent bubble or an
 * existing bubble for the same object.
 *
 * Returns `NULL` if no slot is available.
 */
TextBubble* find_free_text_bubble(int64_t obj)
{
    int idx;
    int idx_to_remove = -1;
    int idx_to_use = -1;

    for (idx = 0; idx < MAX_TEXT_BUBBLES; idx++) {
        if ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_IN_USE) != 0) {
            // If the object already has a bubble, reuse it. This prevents one
            // object to have several text bubbles.
            if (tb_text_bubbles[idx].obj != OBJ_HANDLE_NULL
                && tb_text_bubbles[idx].obj == obj) {
                idx_to_remove = idx;
                idx_to_use = -1;
                break;
            }

            // Track the oldest non-permanent bubble as a fallback for
            // replacement.
            if (idx_to_remove == -1
                || ((tb_text_bubbles[idx].flags & TEXT_BUBBLE_PERMANENT) == 0
                    && tb_text_bubbles[idx].timestamp < tb_text_bubbles[idx_to_remove].timestamp)) {
                idx_to_remove = idx;
            }
        } else {
            // Mark an unused slot for use. This is still a candidate because
            // we have to check all slots in case the specified object already
            // have an active bubble.
            idx_to_use = idx;
        }
    }

    // If no free slot was found, replace an existing bubble.
    if (idx_to_use == -1) {
        if (idx_to_remove == -1) {
            return NULL;
        }

        // Remove the selected bubble to free its slot.
        tb_remove_internal(&(tb_text_bubbles[idx_to_remove]));
        idx_to_use = idx_to_remove;
    }

    return &(tb_text_bubbles[idx_to_use]);
}

/**
 * Adjusts a text bubble's rect based on its position relative to the object.
 */
void adjust_text_bubble_rect(TigRect* rect, TbPosition pos)
{
    int top_off = tb_use_ui_layer ? 65 : 100;
    int side_off = tb_use_ui_layer ? 45 : 80;
    int diag_x = tb_use_ui_layer ? 25 : 40;
    int diag_y = tb_use_ui_layer ? 38 : 55;

    switch (pos) {
    case TB_POS_TOP:
        rect->x -= rect->width / 2;
        rect->y -= rect->height + top_off;
        break;
    case TB_POS_TOP_RIGHT:
        rect->x += diag_x;
        rect->y -= rect->height / 2 + diag_y;
        break;
    case TB_POS_RIGHT:
        rect->x += side_off;
        rect->y -= rect->height / 2;
        break;
    case TB_POS_BOTTOM_RIGHT:
        rect->x += diag_x;
        rect->y += rect->height / 2 + 16;
        break;
    case TB_POS_BOTTOM:
        rect->x -= rect->width / 2;
        rect->y += 10;
        break;
    case TB_POS_BOTTOM_LEFT:
        rect->x -= rect->width + diag_x;
        rect->y += rect->height / 2 + 16;
        break;
    case TB_POS_LEFT:
        rect->x -= rect->width + side_off;
        rect->y -= rect->height / 2;
        break;
    case TB_POS_TOP_LEFT:
        rect->x -= rect->width + diag_x;
        rect->y -= rect->height / 2 + diag_y;
        break;
    default:
        break;
    }
}
