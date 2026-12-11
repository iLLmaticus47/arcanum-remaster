#include "game/tc.h"

#include "game/remaster_config.h"

/**
 * The number of lines in the text conversation.
 */
#define TEXT_CONVERSATION_LINES 5

/**
 * Horizontal space before and after the option text (in pixels).
 */
#define TEXT_CONVERSATION_HOR_PADDING 6

/**
 * Vertical space between between lines (in pixels).
 */
#define TEXT_CONVERSATION_VERT_SPACING 3

static void tc_render_internal(TigRectListNode* node);
static void tc_compute_content_rect(TigRect* rect_out);
static void tc_update_layout(bool invalidate_old);

// REMASTER: Dialogue text scale (remaster.ini `TextScale`). The options are
// laid out as before in `tc_scratch_video_buffer`, with every glyph also drawn
// `tc_scale` times larger (sharply, see `tig_font_hd_begin`) into
// `tc_text_video_buffer`, which is what appears on screen. `tc_content_rect`
// and `tc_backdrop_video_buffer` are in that larger size.
static float tc_scale = 1.0f;
static TigVideoBuffer* tc_text_video_buffer;
static TigRect tc_text_rect;
static int tc_natural_width;
static bool tc_compact;
static bool tc_use_ui_layer;
static tig_window_handle_t tc_ui_window = TIG_WINDOW_HANDLE_INVALID;
static tig_color_t tc_key_color;

static void tc_ui_sync_buffer(void);

static int tc_scaled(int value)
{
    return (int)SDL_floorf((float)value * tc_scale + 0.5f);
}

/**
 * Used to track index of the currently highlighted option.
 *
 * 0x5B7218
 */
static int tc_highlighted_idx = -1;

/**
 * The content area of the text conversation (in window coordinate system).
 *
 * 0x5FF4F8
 */
static TigRect tc_content_rect;

/**
 * The bounds of intermediate video buffers (in it's own coordinate system).
 *
 * 0x5FF508
 */
static TigRect tc_intermediate_video_buffer_rect;

/**
 * Video buffer used as a scratch space for rendering text options.
 *
 * This video buffer is transparent (color keyed).
 *
 * 0x5FF518
 */
static TigVideoBuffer* tc_scratch_video_buffer;

/**
 * Parent window bounds.
 *
 * 0x5FF520
 */
static TigRect tc_iso_window_rect;

/**
 * Font handle for rendering highlighted text option.
 *
 * 0x5FF530
 */
static tig_font_handle_t tc_yellow_font;

/**
 * Function pointer to invalidate a rectangle in the parent window.
 *
 * 0x5FF534
 */
static IsoInvalidateRectFunc* tc_iso_window_invalidate_rect;

/**
 * Font handle for rendering normal text option (i.e. not highlighted).
 *
 * 0x5FF538
 */
static tig_font_handle_t tc_white_font;

/**
 * Temporary video buffer used for rendering a portion of game window, covered
 * by text conversation.
 *
 * 0x5FF53C
 */
static TigVideoBuffer* tc_backdrop_video_buffer;

/**
 * Height of the line in the text conversation.
 *
 * 0x5FF540
 */
static int tc_line_height;

/**
 * Flag indicating some internal state which is never set. Its exact meaning is
 * unclear.
 *
 * 0x5FF544
 */
static bool dword_5FF544;

/**
 * Flag indicating whether the text conversation is in editor mode.
 *
 * 0x5FF548
 */
static bool tc_editor;

/**
 * Font handle for rendering text conversation line in red.
 *
 * The exact purpose is unclear. The flag which controls the use of this font
 * (`dword_5FF544`) is never set.
 *
 * 0x5FF54C
 */
static tig_font_handle_t tc_red_font;

/**
 * Handle to the parent window.
 *
 * 0x5FF550
 */
static tig_window_handle_t tc_iso_window_handle;

/**
 * Array of strings representing text conversation options.
 *
 * 0x5FF554
 */
static const char* tc_options[TEXT_CONVERSATION_LINES];

/**
 * Flag indicating whether the text conversation is currently active and
 * visible.
 *
 * 0x5FF568
 */
static bool tc_active;

/**
 * Called when the game is initialized.
 *
 * 0x4C9280
 */
bool tc_init(GameInitInfo* init_info)
{
    TigWindowData window_data;
    TigVideoBufferCreateInfo vb_create_info;
    tig_art_id_t art_id;
    TigFont font;

    tc_editor = init_info->editor;

    // Make sure we're not in the editor.
    if (tc_editor) {
        return true;
    }

    // Retrieve window data to set up content rectangle.
    if (tig_window_data(init_info->iso_window_handle, &window_data) != TIG_OK) {
        return false;
    }

    tc_iso_window_handle = init_info->iso_window_handle;
    tc_iso_window_invalidate_rect = init_info->invalidate_rect_func;

    tc_iso_window_rect = window_data.rect;

    // REMASTER: In layered mode (UiScale active), draw dialogue options on a
    // dedicated interface-layer overlay window so text stays 100% razor-sharp
    // and properly positioned above the bottom bar regardless of world camera
    // zoom in/out.
    {
        int ui_w = 0;
        int ui_h = 0;

        tig_window_screen_size(&ui_w, &ui_h);
        tc_use_ui_layer = ui_w > 0 && ui_h > 0
            && (ui_w != window_data.rect.width || ui_h != window_data.rect.height
                || tig_video_world_zoom_min_get() < 0.999f);

        if (tc_use_ui_layer) {
            // The interface layer is already magnified by `UiScale` (default
            // 1.5), so 1.0x native bitmap font stays razor-sharp with zero
            // resampling blur; scale only if TextScale exceeds 1.5.
            tc_scale = SDL_clamp(remaster_config_get()->text_scale / 1.5f, 1.0f, 2.0f);
            tc_key_color = tig_color_make(0, 0, 255);
            tc_intermediate_video_buffer_rect.x = 0;
            tc_intermediate_video_buffer_rect.y = 0;
            tc_intermediate_video_buffer_rect.width = SDL_clamp((int)((float)(ui_w - 16) / tc_scale), 400, ui_w);
            tc_intermediate_video_buffer_rect.height = 100;
        } else {
            tc_scale = SDL_clamp(remaster_config_get()->text_scale, 1.0f, 3.0f);
            tc_key_color = tig_color_make(0, 0, 0);
            tc_intermediate_video_buffer_rect.x = 0;
            tc_intermediate_video_buffer_rect.y = 0;
            tc_intermediate_video_buffer_rect.width = (int)((float)window_data.rect.width / tc_scale);
            tc_intermediate_video_buffer_rect.height = 100;
        }
    }

    tc_text_rect.x = 0;
    tc_text_rect.y = 0;
    tc_text_rect.width = tc_scaled(tc_intermediate_video_buffer_rect.width);
    tc_text_rect.height = tc_scaled(tc_intermediate_video_buffer_rect.height);

    // Create the scratch video buffer for rendering text (color keyed for
    // transparency).
    vb_create_info.flags = TIG_VIDEO_BUFFER_CREATE_COLOR_KEY | TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY;
    vb_create_info.width = tc_intermediate_video_buffer_rect.width;
    vb_create_info.height = tc_intermediate_video_buffer_rect.height;
    vb_create_info.color_key = tc_key_color;
    vb_create_info.background_color = vb_create_info.color_key;
    if (tig_video_buffer_create(&vb_create_info, &tc_scratch_video_buffer) != TIG_OK) {
        return false;
    }

    // REMASTER: The enlarged text shown on screen (the layout buffer itself
    // when not enlarged).
    if (tc_scale > 1.0f) {
        vb_create_info.width = tc_text_rect.width;
        vb_create_info.height = tc_text_rect.height;
        if (tig_video_buffer_create(&vb_create_info, &tc_text_video_buffer) != TIG_OK) {
            tig_video_buffer_destroy(tc_scratch_video_buffer);
            return false;
        }
    } else {
        tc_text_video_buffer = tc_scratch_video_buffer;
    }

    // Create the backdrop video buffer for rendering the tinted background.
    vb_create_info.flags = TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY;
    vb_create_info.width = tc_text_rect.width;
    vb_create_info.height = tc_text_rect.height;
    vb_create_info.background_color = 0;
    if (tig_video_buffer_create(&vb_create_info, &tc_backdrop_video_buffer) != TIG_OK) {
        if (tc_text_video_buffer != tc_scratch_video_buffer) {
            tig_video_buffer_destroy(tc_text_video_buffer);
        }
        tig_video_buffer_destroy(tc_scratch_video_buffer);
        return false;
    }

    if (tc_use_ui_layer) {
        TigWindowData ui_wd;

        SDL_zero(ui_wd);
        ui_wd.flags = TIG_WINDOW_TRANSPARENT | TIG_WINDOW_TRANSLUCENT_BG | TIG_WINDOW_HIDDEN;
        ui_wd.rect.x = 0;
        ui_wd.rect.y = 0;
        ui_wd.rect.width = tc_text_rect.width;
        ui_wd.rect.height = tc_text_rect.height;
        ui_wd.background_color = tc_key_color;
        ui_wd.color_key = tc_key_color;
        if (tig_window_create(&ui_wd, &tc_ui_window) == TIG_OK) {
            tig_window_move_above_world(tc_ui_window);
        } else {
            tc_ui_window = TIG_WINDOW_HANDLE_INVALID;
            tc_use_ui_layer = false;
        }
    }

    // Set up font creation parameters.
    tig_art_interface_id_create(229, 0, 0, 0, &art_id);
    font.flags = TIG_FONT_SHADOW;
    font.art_id = art_id;

    // Create white font for normal text.
    font.color = tig_color_make(255, 255, 255);
    tig_font_create(&font, &tc_white_font);

    // Create yellow font for highlighted text.
    font.color = tig_color_make(255, 255, 0);
    tig_font_create(&font, &tc_yellow_font);

    // Create red font, the purpose is unclear. This font is only used instead
    // of the yellow font, but appropriate variable `dword_5FF544` is never set.
    font.color = tig_color_make(255, 0, 0);
    tig_font_create(&font, &tc_red_font);

    // Calculate the line height based on the available vertical space.
    tc_line_height = (tc_intermediate_video_buffer_rect.height - ((TEXT_CONVERSATION_LINES + 1) * TEXT_CONVERSATION_VERT_SPACING)) / TEXT_CONVERSATION_LINES;

    return true;
}

/**
 * Called when the game shuts down.
 *
 * 0x4C9540
 */
void tc_exit(void)
{
    // Make sure we're not in the editor.
    if (tc_editor) {
        return;
    }

    // Destroy fonts.
    tig_font_destroy(tc_red_font);
    tig_font_destroy(tc_yellow_font);
    tig_font_destroy(tc_white_font);

    // Destroy intermediate buffers.
    if (tc_text_video_buffer != NULL && tc_text_video_buffer != tc_scratch_video_buffer) {
        tig_video_buffer_destroy(tc_text_video_buffer);
    }
    tc_text_video_buffer = NULL;
    tig_video_buffer_destroy(tc_backdrop_video_buffer);
    tig_video_buffer_destroy(tc_scratch_video_buffer);

    if (tc_ui_window != TIG_WINDOW_HANDLE_INVALID) {
        tig_window_destroy(tc_ui_window);
        tc_ui_window = TIG_WINDOW_HANDLE_INVALID;
    }
    tc_use_ui_layer = false;

    tc_iso_window_handle = TIG_WINDOW_HANDLE_INVALID;
    tc_iso_window_invalidate_rect = NULL;
}

/**
 * Called when the window size has changed.
 *
 * 0x4C95A0
 */
void tc_resize(GameResizeInfo* resize_info)
{
    bool was_active;

    // Preserve the active state to restore it after resizing.
    was_active = tc_active;
    if (was_active) {
        tc_hide();
    }

    // Update window properties.
    tc_iso_window_handle = resize_info->window_handle;
    tc_iso_window_rect = resize_info->window_rect;

    // Restore the active state if it was active before resizing.
    if (was_active) {
        tc_show();
    }
}

/**
 * Called to draw contents to the game window.
 *
 * 0x4C95F0
 */
void tc_draw(GameDrawInfo* draw_info)
{
    // Make sure we're not in the editor.
    if (tc_editor) {
        return;
    }

    // Make sure text conversation is currently active.
    if (!tc_active || tc_use_ui_layer) {
        return;
    }

    tc_render_internal(*draw_info->rects);
}

/**
 * Called when game isometric window is scrolled (either with mouse or
 * keyboard).
 *
 * 0x4C9620
 */
void tc_scroll(int dx, int dy)
{
    TigRect rect;

    // Make sure we're not in the editor.
    if (tc_editor || tc_use_ui_layer) {
        return;
    }

    // Make sure text conversation is currently active.
    if (!tc_active) {
        return;
    }

    rect = tc_content_rect;

    // Expand affected rect based on horizontal scroll.
    if (dx < 0) {
        rect.x += dx;
        rect.width -= dx;
    } else if (dx > 0) {
        rect.width += dx;
    }

    // Expand affected rect based on vertical scroll.
    if (dy < 0) {
        rect.y += dy;
        rect.height -= dy;
    } else if (dy > 0) {
        rect.height += dy;
    }

    // Invalidate the affected rect (which now includes portions affected by
    // scrolling) to trigger a redraw.
    tc_iso_window_invalidate_rect(&rect);
}

/**
 * Shows the text conversation.
 *
 * This function does nothing if conversation is already visible.
 *
 * 0x4C96C0
 */
void tc_show(void)
{
    // Make sure we're not in the editor.
    if (tc_editor) {
        return;
    }

    // Make sure text conversation is not currently active.
    if (tc_active) {
        return;
    }

    // Mark as visible and trigger a redraw.
    tc_active = true;
    tc_update_layout(false); // REMASTER: place inside interface / zoomed view
    if (tc_use_ui_layer && tc_ui_window != TIG_WINDOW_HANDLE_INVALID) {
        tc_ui_sync_buffer();
        tig_window_move_above_world(tc_ui_window);
        tig_window_show(tc_ui_window);
    } else {
        tc_iso_window_invalidate_rect(&tc_content_rect);
    }
}

/**
 * Hides the text conversation.
 *
 * This function does nothing if conversation is not currently visible.
 *
 * 0x4C96F0
 */
void tc_hide(void)
{
    // Make sure we're not in the editor.
    if (tc_editor) {
        return;
    }

    // Make sure text conversation is currently active.
    if (!tc_active) {
        return;
    }

    tc_active = false;
    if (tc_use_ui_layer && tc_ui_window != TIG_WINDOW_HANDLE_INVALID) {
        tig_window_hide(tc_ui_window);
    } else {
        tc_iso_window_invalidate_rect(&tc_content_rect);
    }
}

/**
 * Clears the text conversation area.
 *
 * 0x4C9720
 */
void tc_clear(bool compact)
{
    int idx;

    // Make sure we're not in the editor.
    if (tc_editor) {
        return;
    }

    // Clear scratch (text) video buffer with the color key (transparent).
    tig_video_buffer_fill(tc_scratch_video_buffer,
        &tc_intermediate_video_buffer_rect,
        tc_key_color);
    if (tc_text_video_buffer != tc_scratch_video_buffer) {
        tig_video_buffer_fill(tc_text_video_buffer, &tc_text_rect, tc_key_color);
    }

    // Reset all option strings.
    for (idx = 0; idx < TEXT_CONVERSATION_LINES; idx++) {
        tc_options[idx] = NULL;
    }

    // Invalidate current content rect (if any).
    if (!tc_use_ui_layer) {
        tc_iso_window_invalidate_rect(&tc_content_rect);
    }

    // Reset highlight state and some internal flag (which is unused).
    tc_highlighted_idx = -1;
    dword_5FF544 = false;

    // Set default content size and position it right above the bottom bar.
    tc_compact = compact;
    tc_natural_width = tc_scaled(400);
    if (tc_natural_width > tc_text_rect.width) {
        tc_natural_width = tc_text_rect.width;
    }
    tc_update_layout(false);
    if (tc_use_ui_layer) {
        tc_ui_sync_buffer();
    }
}

static void tc_ui_sync_buffer(void)
{
    TigRect r;

    if (!tc_use_ui_layer || tc_ui_window == TIG_WINDOW_HANDLE_INVALID || tc_text_video_buffer == NULL) {
        return;
    }

    r.x = 0;
    r.y = 0;
    r.width = tc_content_rect.width;
    r.height = tc_content_rect.height;
    tig_window_fill(tc_ui_window, &r, tc_key_color);
    tig_window_copy_from_vbuffer(tc_ui_window, &r, tc_text_video_buffer, &r);
    if (tc_active) {
        tig_window_invalidate_rect(&tc_content_rect);
    }
}

// REMASTER: Computes `tc_content_rect` (in interface coordinates when
// `tc_use_ui_layer` is active, or in world coordinates when layered mode is off).
static void tc_compute_content_rect(TigRect* rect_out)
{
    int ui_w = 0;
    int ui_h = 0;
    int nat_w = tc_natural_width > 0 ? tc_natural_width : tc_scaled(400);
    int nat_h = tc_text_rect.height > 0 ? tc_text_rect.height : 100;

    if (tc_use_ui_layer) {
        int bot_bar = tc_compact ? 37 : 159;
        int w;
        int h;
        int x;
        int y;

        tig_window_screen_size(&ui_w, &ui_h);
        w = SDL_clamp(nat_w, 1, SDL_min(tc_text_rect.width, ui_w > 16 ? ui_w - 16 : tc_text_rect.width));
        h = SDL_clamp(nat_h, 1, tc_text_rect.height);
        x = (ui_w - w) / 2;
        y = ui_h - bot_bar - h;
        if (y < 45) {
            y = 45;
        }
        rect_out->x = x;
        rect_out->y = y;
        rect_out->width = w;
        rect_out->height = h;
        return;
    }

    rect_out->width = SDL_clamp(nat_w, 1, tc_text_rect.width);
    rect_out->height = SDL_clamp(nat_h, 1, tc_text_rect.height);
    rect_out->x = (tc_iso_window_rect.width - rect_out->width) / 2;
    rect_out->y = tc_iso_window_rect.height - rect_out->height - (tc_compact ? 37 : 159);
}

static void tc_update_layout(bool invalidate_old)
{
    TigRect next_rect;

    tc_compute_content_rect(&next_rect);
    if (next_rect.x == tc_content_rect.x
        && next_rect.y == tc_content_rect.y
        && next_rect.width == tc_content_rect.width
        && next_rect.height == tc_content_rect.height) {
        return;
    }

    if (tc_use_ui_layer && tc_ui_window != TIG_WINDOW_HANDLE_INVALID) {
        tc_content_rect = next_rect;
        tig_window_set_rect(tc_ui_window, next_rect.x, next_rect.y, next_rect.width, next_rect.height);
        return;
    }

    if (invalidate_old && tc_active && tc_content_rect.width > 0 && tc_content_rect.height > 0) {
        tc_iso_window_invalidate_rect(&tc_content_rect);
    }

    tc_content_rect = next_rect;

    if (invalidate_old && tc_active) {
        tc_iso_window_invalidate_rect(&tc_content_rect);
    }
}

void tc_sync_zoom(void)
{
    if (tc_editor || !tc_active || tc_use_ui_layer) {
        return;
    }

    tc_update_layout(true);
}

bool tc_get_active_rect(TigRect* rect_out)
{
    if (tc_editor || !tc_active || rect_out == NULL) {
        return false;
    }

    *rect_out = tc_content_rect;
    return true;
}

/**
 * Sets a text conversation option at the specified index.
 *
 * 0x4C9810
 */
void tc_set_option(int index, const char* str)
{
    TigRect rect;
    TigRect dirty_rect;
    TigMouseState mouse_state;
    bool highlighted;

    // Make sure we're not in the editor.
    if (tc_editor) {
        return;
    }

    // Store the option string. Note that we don't create a copy here.
    tc_options[index] = str;

    rect.x = TEXT_CONVERSATION_HOR_PADDING;
    rect.y = index * (tc_line_height + TEXT_CONVERSATION_VERT_SPACING) + TEXT_CONVERSATION_VERT_SPACING;
    rect.width = tc_intermediate_video_buffer_rect.width - TEXT_CONVERSATION_HOR_PADDING * 2;
    rect.height = tc_line_height;

    // Clear scratch (text) video buffer with the color key.
    tig_video_buffer_fill(tc_scratch_video_buffer,
        &rect,
        tc_key_color);
    if (tc_text_video_buffer != tc_scratch_video_buffer) {
        TigRect text_rect;

        text_rect.x = tc_scaled(rect.x);
        text_rect.y = tc_scaled(rect.y);
        text_rect.width = tc_scaled(rect.x + rect.width) - text_rect.x;
        text_rect.height = tc_scaled(rect.y + rect.height) - text_rect.y;
        tig_video_buffer_fill(tc_text_video_buffer, &text_rect, tc_key_color);
    }

    highlighted = false;

    // Check if the mouse is over the option's rect and pick an appropriate font.
    if (tig_mouse_get_state(&mouse_state) == TIG_OK && tc_content_rect.height > 0) {
        int mx = mouse_state.x;
        int my = mouse_state.y;
        int ox = tc_use_ui_layer ? 0 : tc_iso_window_rect.x;
        int oy = tc_use_ui_layer ? 0 : tc_iso_window_rect.y;

        if (!tc_use_ui_layer) {
            tig_window_screen_to_world(&mx, &my);
        }

        if (mx - ox >= tc_content_rect.x
            && my - oy >= tc_content_rect.y
            && mx - ox < tc_content_rect.x + tc_content_rect.width
            && my - oy < tc_content_rect.y + tc_content_rect.height) {
            int rel_y = my - oy - tc_content_rect.y;
            int hover_idx = SDL_clamp((rel_y * TEXT_CONVERSATION_LINES) / tc_content_rect.height, 0, TEXT_CONVERSATION_LINES - 1);
            if (hover_idx == index) {
                highlighted = true;

                if (dword_5FF544) {
                    // NOTE: Since `dword_5FF544` is never set, this code path is dead.
                    tig_font_push(tc_red_font);
                } else {
                    // Use yellow to highlight option.
                    tig_font_push(tc_yellow_font);
                }
            } else {
                tig_font_push(tc_white_font);
            }
        } else {
            tig_font_push(tc_white_font);
        }
    } else {
        // Use white font for non-highlighted options.
        tig_font_push(tc_white_font);
    }

    // Render the option text to the scratch (text) video buffer.
    // REMASTER: ...and enlarged into the buffer shown on screen.
    if (tc_text_video_buffer != tc_scratch_video_buffer) {
        tig_font_hd_begin(tc_scratch_video_buffer, tc_text_video_buffer, tc_scale);
    }
    tig_font_write(tc_scratch_video_buffer, str, &rect, &dirty_rect);
    if (tc_text_video_buffer != tc_scratch_video_buffer) {
        tig_font_hd_end();
    }
    tig_font_pop();

    // Update content rect's width and reposition it if the text in this option
    // is wider than the current width.
    if (tc_natural_width < tc_scaled(dirty_rect.width + TEXT_CONVERSATION_HOR_PADDING * 2)) {
        tc_natural_width = SDL_min(tc_scaled(dirty_rect.width + TEXT_CONVERSATION_HOR_PADDING * 2), tc_text_rect.width);
        tc_update_layout(true);
    }

    if (tc_use_ui_layer) {
        tc_ui_sync_buffer();
    } else if (tc_active) {
        tc_iso_window_invalidate_rect(&tc_content_rect);
    }

    if (highlighted && tc_highlighted_idx != index) {
        // Refresh the previously highlighted option to remove its highlight.
        if (tc_highlighted_idx != -1) {
            if (tc_options[tc_highlighted_idx] != NULL) {
                tc_set_option(tc_highlighted_idx, tc_options[tc_highlighted_idx]);
            }
        }
        tc_highlighted_idx = index;
    }
}

/**
 * Returns the index of text conversation option being pressed.
 *
 * 0x4C9A10
 */
int tc_handle_message(TigMessage* msg)
{
    int index;
    int mouse_x;
    int mouse_y;

    // Make sure we're not in the editor.
    if (tc_editor) {
        return -1;
    }

    // Make sure text conversation is currently active.
    if (!tc_active) {
        return -1;
    }

    // Only process mouse messages.
    if (msg->type != TIG_MESSAGE_MOUSE) {
        return -1;
    }

    // REMASTER: On the interface layer, mouse coordinates are already in exact
    // interface space; only convert to world space when layered mode is off.
    mouse_x = msg->data.mouse.x;
    mouse_y = msg->data.mouse.y;
    if (!tc_use_ui_layer) {
        tig_window_screen_to_world(&mouse_x, &mouse_y);
    }

    {
        int ox = tc_use_ui_layer ? 0 : tc_iso_window_rect.x;
        int oy = tc_use_ui_layer ? 0 : tc_iso_window_rect.y;

        // Check if the mouse is within the content rectangle.
        if (mouse_x < ox + tc_content_rect.x
            || mouse_y < oy + tc_content_rect.y
            || mouse_x >= ox + tc_content_rect.x + tc_content_rect.width
            || mouse_y >= oy + tc_content_rect.y + tc_content_rect.height) {
            // Mouse cursor is outside of the text conversation area, clear the
            // highlighted option.
            if (tc_highlighted_idx != -1) {
                tc_set_option(tc_highlighted_idx, tc_options[tc_highlighted_idx]);
                tc_highlighted_idx = -1;
            }
            return -1;
        }

        switch (msg->data.mouse.event) {
        case TIG_MESSAGE_MOUSE_LEFT_BUTTON_DOWN:
            if (msg->data.mouse.repeat) {
                return -1;
            }

            index = tc_content_rect.height > 0
                ? ((mouse_y - (oy + tc_content_rect.y)) * TEXT_CONVERSATION_LINES) / tc_content_rect.height
                : 0;
            index = SDL_clamp(index, 0, TEXT_CONVERSATION_LINES - 1);
            if (tc_options[index] != NULL) {
                return index;
            }
            return -1;
        case TIG_MESSAGE_MOUSE_MOVE:
            index = tc_content_rect.height > 0
                ? ((mouse_y - (oy + tc_content_rect.y)) * TEXT_CONVERSATION_LINES) / tc_content_rect.height
                : 0;
            index = SDL_clamp(index, 0, TEXT_CONVERSATION_LINES - 1);

            // Clear the previous highlight if mouse moved to a different option.
            if (tc_highlighted_idx != index && tc_highlighted_idx != -1) {
                tc_set_option(tc_highlighted_idx, tc_options[tc_highlighted_idx]);
            }

            // Highlight the new option if it exists.
            if (tc_options[index] != NULL) {
                tc_set_option(index, tc_options[index]);
                tc_highlighted_idx = index;
            } else {
                tc_highlighted_idx = -1;
            }
            return -1;
        default:
            return -1;
        }
    }
}

/**
 * Measures the width required to render a string and return overflow in pixels.
 *
 * This function is used to validate that a particular dialog option will fit
 * into text conversation area (remember there is no wrapping).
 *
 * Return `0` if the is no overflow.
 *
 * 0x4C9B90
 */
int tc_check_size(const char* str)
{
    TigFont font;
    int width;

    font.width = 0;
    font.str = str;

    tig_font_push(tc_white_font);
    tig_font_measure(&font);
    tig_font_pop();

    width = font.width - tc_intermediate_video_buffer_rect.width + TEXT_CONVERSATION_HOR_PADDING * 2;
    if (width < 0) {
        width = 0;
    }

    return width;
}

/**
 * Renders the text conversation.
 *
 * `node` is a head of list of dirty rects.
 *
 * 0x4C9BE0
 */
void tc_render_internal(TigRectListNode* node)
{
    TigRect src_rect;
    TigRect dst_rect;
    TigWindowBlitInfo win_to_vb_blt;
    TigWindowBlitInfo vb_to_win_blt;
    TigRectListNode* tmp_head;
    TigRectListNode* tmp_node;

    // Set up blit operation to copy from window to backdrop buffer.
    win_to_vb_blt.type = TIG_WINDOW_BLT_WINDOW_TO_VIDEO_BUFFER;
    win_to_vb_blt.vb_blit_flags = 0;
    win_to_vb_blt.src_window_handle = tc_iso_window_handle;
    win_to_vb_blt.src_rect = &src_rect;
    win_to_vb_blt.dst_video_buffer = tc_backdrop_video_buffer;
    win_to_vb_blt.dst_rect = &dst_rect;

    // Set up blit operation to copy from backdrop buffer to window.
    vb_to_win_blt.type = TIG_WINDOW_BLIT_VIDEO_BUFFER_TO_WINDOW;
    vb_to_win_blt.vb_blit_flags = 0;
    vb_to_win_blt.src_video_buffer = tc_backdrop_video_buffer;
    vb_to_win_blt.src_rect = &dst_rect;
    vb_to_win_blt.dst_window_handle = tc_iso_window_handle;
    vb_to_win_blt.dst_rect = &src_rect;

    tmp_head = NULL;

    while (node != NULL) {
        if (tig_rect_intersection(&tc_content_rect, &(node->rect), &src_rect) == TIG_OK) {
            // Calculate the destination rect relative to the content rect.
            dst_rect.x = src_rect.x - tc_content_rect.x;
            dst_rect.y = src_rect.y - tc_content_rect.y;
            dst_rect.width = src_rect.width;
            dst_rect.height = src_rect.height;

            // Copy the window content to the backdrop buffer, tint it, and copy
            // it back.
            tig_window_blit(&win_to_vb_blt);
            tig_video_buffer_tint(tc_backdrop_video_buffer,
                &dst_rect,
                tig_color_make(18, 18, 18),
                TIG_VIDEO_BUFFER_TINT_MODE_SUB);
            tig_window_blit(&vb_to_win_blt);

            // Store the affected rect in a new list for optimized text
            // rendering.
            tmp_node = tig_rect_node_create();
            tmp_node->rect = dst_rect;
            tmp_node->next = tmp_head;
            tmp_head = tmp_node;
        }
        node = node->next;
    }

    // Switch to render from scratch (text) buffer to window.
    vb_to_win_blt.src_video_buffer = tc_text_video_buffer; // REMASTER: enlarged text

    {
        bool scaled_down = tc_content_rect.width > 0 && tc_content_rect.height > 0
            && (tc_content_rect.width < tc_natural_width || tc_content_rect.height < tc_text_rect.height);
        TigVideoBuffer* win_vb = NULL;
        TigVideoBufferData src_data;
        TigVideoBufferData dst_data;
        uint32_t key_color = tig_color_make(0, 0, 0);

        if (scaled_down && tig_window_vbid_get(tc_iso_window_handle, &win_vb) == TIG_OK && win_vb != NULL) {
            tig_video_buffer_lock(tc_text_video_buffer);
            tig_video_buffer_lock(win_vb);
            tig_video_buffer_data(tc_text_video_buffer, &src_data);
            tig_video_buffer_data(win_vb, &dst_data);

            while (tmp_head != NULL) {
                TigRect r = tmp_head->rect;
                int dy;
                int dx;
                int nat_w = tc_natural_width > 0 ? tc_natural_width : tc_text_rect.width;
                int nat_h = tc_text_rect.height;

                if (src_data.pixels != NULL && dst_data.pixels != NULL) {
                    for (dy = r.y; dy < r.y + r.height; dy++) {
                        int wy = dy + tc_content_rect.y;
                        int sy0;
                        int sy1;
                        uint32_t* drow;

                        if (wy < 0 || wy >= dst_data.height) {
                            continue;
                        }
                        sy0 = (dy * nat_h) / tc_content_rect.height;
                        sy1 = ((dy + 1) * nat_h + tc_content_rect.height - 1) / tc_content_rect.height;
                        if (sy1 <= sy0) {
                            sy1 = sy0 + 1;
                        }
                        if (sy1 > src_data.height) {
                            sy1 = src_data.height;
                        }
                        drow = (uint32_t*)((uint8_t*)dst_data.pixels + wy * dst_data.pitch);

                        for (dx = r.x; dx < r.x + r.width; dx++) {
                            int wx = dx + tc_content_rect.x;
                            int sx0;
                            int sx1;
                            int sy;
                            int sx;
                            unsigned int sr = 0;
                            unsigned int sg = 0;
                            unsigned int sb = 0;
                            unsigned int hits = 0;
                            unsigned int total = 0;

                            if (wx < 0 || wx >= dst_data.width) {
                                continue;
                            }
                            sx0 = (dx * nat_w) / tc_content_rect.width;
                            sx1 = ((dx + 1) * nat_w + tc_content_rect.width - 1) / tc_content_rect.width;
                            if (sx1 <= sx0) {
                                sx1 = sx0 + 1;
                            }
                            if (sx1 > src_data.width) {
                                sx1 = src_data.width;
                            }

                            for (sy = sy0; sy < sy1; sy++) {
                                const uint32_t* srow = (const uint32_t*)((const uint8_t*)src_data.pixels + sy * src_data.pitch);
                                for (sx = sx0; sx < sx1; sx++) {
                                    uint32_t px = srow[sx];
                                    total++;
                                    if (px != key_color) {
                                        sr += tig_color_get_red(px);
                                        sg += tig_color_get_green(px);
                                        sb += tig_color_get_blue(px);
                                        hits++;
                                    }
                                }
                            }

                            if (hits > 0) {
                                uint32_t bg = drow[wx];
                                unsigned int br = tig_color_get_red(bg);
                                unsigned int bg_g = tig_color_get_green(bg);
                                unsigned int bb = tig_color_get_blue(bg);
                                unsigned int fr = sr / hits;
                                unsigned int fg = sg / hits;
                                unsigned int fb = sb / hits;
                                unsigned int or_c = (fr * hits + br * (total - hits)) / total;
                                unsigned int og_c = (fg * hits + bg_g * (total - hits)) / total;
                                unsigned int ob_c = (fb * hits + bb * (total - hits)) / total;
                                drow[wx] = tig_color_make((int)or_c, (int)og_c, (int)ob_c);
                            }
                        }
                    }
                }

                tmp_node = tmp_head->next;
                tig_rect_node_destroy(tmp_head);
                tmp_head = tmp_node;
            }

            tig_video_buffer_unlock(win_vb);
            tig_video_buffer_unlock(tc_text_video_buffer);
        } else {
            while (tmp_head != NULL) {
                vb_to_win_blt.src_rect = &(tmp_head->rect);

                // Adjust the source rect to window coordinates.
                src_rect = tmp_head->rect;
                src_rect.x += tc_content_rect.x;
                src_rect.y += tc_content_rect.y;
                tig_window_blit(&vb_to_win_blt);

                // Free this node.
                tmp_node = tmp_head->next;
                tig_rect_node_destroy(tmp_head);
                tmp_head = tmp_node;
            }
        }
    }
}
