#include "tig/font.h"

#include "tig/art.h"
#include "tig/color.h"
#include "tig/memory.h"
#include "tig/rect.h"
#include "tig/video.h"

#define FONT_STACK_SIZE 20

static int sub_535850(TigVideoBuffer* video_buffer, const char* str, int length, TigArtBlitInfo* blit_info, bool shadow);
static int sub_535C40(tig_art_id_t font_art_id, const char* str, int max_width, int* width_ptr);
static bool tig_font_glyph_data(tig_art_id_t font_art_id, int ch, int* width_ptr, int* height_ptr, int* dx_ptr, int* dy_ptr);

// 0x630CFC
static int tig_font_stack_index;

// 0x630D00
static TigFont* tig_font_stack[FONT_STACK_SIZE];

// 0x630D50
static tig_color_t tig_font_shadow_color;

// 0x630D54
static tig_font_handle_t tig_font_default_font;

// REMASTER: HD text. While a window with an HD buffer writes text, every
// glyph is also drawn into that buffer at `tig_font_hd_scale` times the size,
// from the same bitmap font: the glyph's coverage is captured once, enlarged
// with Catmull-Rom interpolation and re-sharpened, so letters keep their shape
// but get clean edges instead of enlarged pixels.
#define TIG_FONT_HD_CACHE_SIZE 4096
#define TIG_FONT_HD_SCRATCH_SIZE 128

typedef struct TigFontHdGlyph {
    tig_art_id_t art_id;
    bool used;
    bool valid;
    int width;
    int height;
    float scale;
    int hd_width;
    int hd_height;
    uint8_t* coverage; // main pass (alpha from the palette)
    uint8_t* silhouette; // shadow pass (every non-transparent pixel)
    uint8_t* solid; // coverage without half-transparent pixels
    uint8_t* solid_shadow; // silhouette without half-transparent pixels
} TigFontHdGlyph;

// REMASTER: Bold text (see `tig_font_bold_set`).
static bool tig_font_bold;

void tig_font_bold_set(bool bold)
{
    tig_font_bold = bold;
}

static TigVideoBuffer* tig_font_hd_src;
static TigVideoBuffer* tig_font_hd_dst;
static float tig_font_hd_scale;
static TigVideoBuffer* tig_font_hd_scratch;
static TigFontHdGlyph tig_font_hd_cache[TIG_FONT_HD_CACHE_SIZE];

static float tig_font_hd_cubic(float p0, float p1, float p2, float p3, float t)
{
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

// Enlarges a `width` x `height` coverage map (0..1) by `scale` into 8-bit
// alpha: Catmull-Rom resampling followed by a smoothstep that restores crisp,
// one-pixel anti-aliased edges.
static uint8_t* tig_font_hd_enlarge(const float* src, int width, int height, float scale)
{
    int dst_width = (int)SDL_ceilf((float)width * scale);
    int dst_height = (int)SDL_ceilf((float)height * scale);
    uint8_t* dst = (uint8_t*)MALLOC(dst_width * dst_height);
    int x;
    int y;

#define TIG_FONT_HD_AT(px, py) (((px) < 0 || (py) < 0 || (px) >= width || (py) >= height) ? 0.0f : src[(py) * width + (px)])

    for (y = 0; y < dst_height; y++) {
        float sy = ((float)y + 0.5f) / scale - 0.5f;
        int iy = (int)SDL_floorf(sy);
        float ty = sy - (float)iy;

        for (x = 0; x < dst_width; x++) {
            float sx = ((float)x + 0.5f) / scale - 0.5f;
            int ix = (int)SDL_floorf(sx);
            float tx = sx - (float)ix;
            float rows[4];
            float v;
            int k;

            for (k = 0; k < 4; k++) {
                int ry = iy - 1 + k;
                rows[k] = tig_font_hd_cubic(TIG_FONT_HD_AT(ix - 1, ry),
                    TIG_FONT_HD_AT(ix, ry),
                    TIG_FONT_HD_AT(ix + 1, ry),
                    TIG_FONT_HD_AT(ix + 2, ry),
                    tx);
            }

            v = tig_font_hd_cubic(rows[0], rows[1], rows[2], rows[3], ty);

            // Sharpen: map [0.3, 0.7] to [0, 1] with a smoothstep (centered,
            // so strokes keep their original weight).
            v = (v - 0.3f) / 0.4f;
            if (v <= 0.0f) {
                v = 0.0f;
            } else if (v >= 1.0f) {
                v = 1.0f;
            } else {
                v = v * v * (3.0f - 2.0f * v);
            }

            dst[y * dst_width + x] = (uint8_t)(v * 255.0f + 0.5f);
        }
    }

#undef TIG_FONT_HD_AT

    return dst;
}

// Renders a glyph into the scratch buffer with the given blit flags and reads
// it back as a coverage map.
static bool tig_font_hd_capture(tig_art_id_t glyph_art_id, int width, int height, unsigned int flags, tig_color_t background, bool silhouette, float* out)
{
    TigArtBlitInfo blit_info;
    TigRect rect;
    int x;
    int y;

    rect.x = 0;
    rect.y = 0;
    rect.width = width;
    rect.height = height;

    if (tig_video_buffer_fill(tig_font_hd_scratch, &rect, background) != TIG_OK) {
        return false;
    }

    blit_info.flags = flags;
    blit_info.art_id = glyph_art_id;
    blit_info.src_rect = &rect;
    blit_info.dst_rect = &rect;
    blit_info.dst_video_buffer = tig_font_hd_scratch;
    blit_info.color = tig_color_make(255, 255, 255);

    if (tig_art_blit(&blit_info) != TIG_OK) {
        return false;
    }

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            unsigned int color;

            if (tig_video_buffer_get_pixel_color(tig_font_hd_scratch, x, y, &color) != TIG_OK) {
                return false;
            }

            if (silhouette) {
                out[y * width + x] = color != background ? 1.0f : 0.0f;
            } else {
                out[y * width + x] = (float)tig_color_get_red(color) / 255.0f;
            }
        }
    }

    return true;
}

static TigFontHdGlyph* tig_font_hd_glyph_get(tig_art_id_t glyph_art_id, int width, int height)
{
    // Cached per glyph and scale (HD interface text and enlarged dialogue text
    // use different scales).
    unsigned int index = ((glyph_art_id ^ (unsigned int)(tig_font_hd_scale * 16.0f)) * 2654435761u) % TIG_FONT_HD_CACHE_SIZE;
    unsigned int probe;
    TigFontHdGlyph* glyph = NULL;
    float* map;

    for (probe = 0; probe < TIG_FONT_HD_CACHE_SIZE; probe++) {
        TigFontHdGlyph* entry = &(tig_font_hd_cache[(index + probe) % TIG_FONT_HD_CACHE_SIZE]);
        if (!entry->used) {
            glyph = entry;
            break;
        }
        if (entry->art_id == glyph_art_id && entry->scale == tig_font_hd_scale) {
            return entry->valid ? entry : NULL;
        }
    }

    if (glyph == NULL) {
        return NULL;
    }

    glyph->used = true;
    glyph->valid = false;
    glyph->art_id = glyph_art_id;
    glyph->width = width;
    glyph->height = height;
    glyph->scale = tig_font_hd_scale;
    glyph->hd_width = (int)SDL_ceilf((float)width * tig_font_hd_scale);
    glyph->hd_height = (int)SDL_ceilf((float)height * tig_font_hd_scale);

    if (width <= 0 || height <= 0
        || width > TIG_FONT_HD_SCRATCH_SIZE
        || height > TIG_FONT_HD_SCRATCH_SIZE) {
        return NULL;
    }

    if (tig_font_hd_scratch == NULL) {
        TigVideoBufferCreateInfo vb_create_info;

        vb_create_info.flags = TIG_VIDEO_BUFFER_CREATE_SYSTEM_MEMORY;
        vb_create_info.width = TIG_FONT_HD_SCRATCH_SIZE;
        vb_create_info.height = TIG_FONT_HD_SCRATCH_SIZE;
        vb_create_info.background_color = 0;
        vb_create_info.color_key = 0;
        if (tig_video_buffer_create(&vb_create_info, &tig_font_hd_scratch) != TIG_OK) {
            tig_font_hd_scratch = NULL;
            return NULL;
        }
    }

    map = (float*)MALLOC(sizeof(float) * width * height);

    if (tig_font_hd_capture(glyph_art_id, width, height, TIG_ART_BLT_BLEND_COLOR_CONST | TIG_ART_BLT_BLEND_ALPHA_SRC, tig_color_make(0, 0, 0), false, map)) {
        glyph->coverage = tig_font_hd_enlarge(map, width, height, tig_font_hd_scale);

        if (tig_font_hd_capture(glyph_art_id, width, height, TIG_ART_BLT_BLEND_COLOR_CONST, tig_color_make(255, 0, 255), true, map)) {
            glyph->silhouette = tig_font_hd_enlarge(map, width, height, tig_font_hd_scale);

            // Hard-edged version for fonts drawn without alpha blending (over
            // a color key, where half-transparent pixels would show a fringe).
            // The letter follows its coverage (the silhouette includes the
            // faint edge pixels, which would make it bold); the shadow
            // follows the silhouette.
            glyph->solid = (uint8_t*)MALLOC(glyph->hd_width * glyph->hd_height);
            glyph->solid_shadow = (uint8_t*)MALLOC(glyph->hd_width * glyph->hd_height);
            {
                int pixel;
                for (pixel = 0; pixel < glyph->hd_width * glyph->hd_height; pixel++) {
                    glyph->solid[pixel] = glyph->coverage[pixel] >= 128 ? 255 : 0;
                    glyph->solid_shadow[pixel] = glyph->silhouette[pixel] >= 128 ? 255 : 0;
                }
            }

            glyph->valid = true;
        } else {
            FREE(glyph->coverage);
            glyph->coverage = NULL;
        }
    }

    FREE(map);

    return glyph->valid ? glyph : NULL;
}

// Draws one glyph (already drawn at `x`, `y` into the normal buffer) into the
// HD buffer. Falls back to an enlarged copy of the normal buffer.
static void tig_font_hd_glyph_draw(tig_art_id_t glyph_art_id, int x, int y, int width, int height, tig_color_t color, bool shadow)
{
    TigFontHdGlyph* glyph = tig_font_hd_glyph_get(glyph_art_id, width, height);
    float scale = tig_font_hd_scale;
    bool solid = (tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_NO_ALPHA_BLEND) != 0;

    if (glyph != NULL) {
        const uint8_t* mask = solid ? (shadow ? glyph->solid_shadow : glyph->solid) : (shadow ? glyph->silhouette : glyph->coverage);
        int hd_x = (int)SDL_floorf((float)x * scale + 0.5f);
        int hd_y = (int)SDL_floorf((float)y * scale + 0.5f);

        tig_video_buffer_blend_mask(tig_font_hd_dst, hd_x, hd_y, mask, glyph->hd_width, glyph->hd_height, color);

        // Bold: once more, one HD pixel to the right.
        if (tig_font_bold && !shadow) {
            tig_video_buffer_blend_mask(tig_font_hd_dst, hd_x + 1, hd_y, mask, glyph->hd_width, glyph->hd_height, color);
        }
    } else {
        TigVideoBufferData data;
        TigRect src_rect;
        TigRect dst_rect;

        if (tig_video_buffer_data(tig_font_hd_src, &data) != TIG_OK) {
            return;
        }

        src_rect.x = SDL_max(x, 0);
        src_rect.y = SDL_max(y, 0);
        src_rect.width = SDL_min(x + width, data.width) - src_rect.x;
        src_rect.height = SDL_min(y + height, data.height) - src_rect.y;
        if (src_rect.width <= 0 || src_rect.height <= 0) {
            return;
        }

        dst_rect.x = (int)SDL_floorf((float)src_rect.x * scale + 0.5f);
        dst_rect.y = (int)SDL_floorf((float)src_rect.y * scale + 0.5f);
        dst_rect.width = (int)SDL_ceilf((float)src_rect.width * scale);
        dst_rect.height = (int)SDL_ceilf((float)src_rect.height * scale);
        tig_video_buffer_copy_scaled(tig_font_hd_src, &src_rect, tig_font_hd_dst, &dst_rect);
    }
}

static void tig_font_hd_fill(TigRect* rect, tig_color_t color)
{
    TigRect hd_rect;

    if (tig_font_hd_dst == NULL) {
        return;
    }

    hd_rect.x = (int)SDL_floorf((float)rect->x * tig_font_hd_scale + 0.5f);
    hd_rect.y = (int)SDL_floorf((float)rect->y * tig_font_hd_scale + 0.5f);
    hd_rect.width = (int)SDL_ceilf((float)rect->width * tig_font_hd_scale);
    hd_rect.height = (int)SDL_ceilf((float)rect->height * tig_font_hd_scale);
    tig_video_buffer_fill(tig_font_hd_dst, &hd_rect, color);
}

// Fills in the normal buffer and, while HD text is active, in the HD buffer.
static int tig_font_fill(TigVideoBuffer* video_buffer, TigRect* rect, tig_color_t color)
{
    tig_font_hd_fill(rect, color);
    return tig_video_buffer_fill(video_buffer, rect, color);
}

bool tig_font_hd_supported(void)
{
    TigFontFlags flags = tig_font_stack[tig_font_stack_index]->flags;

    return (flags & (TIG_FONT_SCALE | TIG_FONT_BLEND_ADD | TIG_FONT_NO_ALPHA_BLEND)) == 0;
}

void tig_font_hd_begin(TigVideoBuffer* src, TigVideoBuffer* dst, float scale)
{
    // Glyphs are cached per scale (see `tig_font_hd_glyph_get`).
    tig_font_hd_scale = scale;
    tig_font_hd_src = src;
    tig_font_hd_dst = dst;
}

void tig_font_hd_end(void)
{
    tig_font_hd_src = NULL;
    tig_font_hd_dst = NULL;
}

// 0x5351D0
int tig_font_init(TigInitInfo* init_info)
{
    TigFont font_data;

    (void)init_info;

    tig_font_stack_index = -1;
    tig_font_shadow_color = tig_color_make(10, 10, 10);

    font_data.flags = TIG_FONT_SHADOW;
    tig_art_misc_id_create(TIG_ART_SYSTEM_FONT, 0, &(font_data.art_id));
    font_data.scale = 1.5f;
    font_data.str = NULL;
    font_data.color = tig_color_make(255, 255, 255);
    font_data.underline_color = font_data.color;
    font_data.strike_through_color = font_data.color;
    tig_font_create(&font_data, &tig_font_default_font);
    tig_font_push(tig_font_default_font);

    return TIG_OK;
}

// 0x5352C0
void tig_font_exit(void)
{
    tig_font_pop();
    tig_font_destroy(tig_font_default_font);
}

// 0x5352E0
void tig_font_create(TigFont* font_data, tig_font_handle_t* font_handle_ptr)
{
    TigFont* copy;
    TigArtAnimData art_anim_data;

    copy = (TigFont*)MALLOC(sizeof(TigFont));
    memcpy(copy, font_data, sizeof(TigFont));

    if (tig_art_anim_data(font_data->art_id, &art_anim_data) != TIG_OK) {
        // Fatal error - missing font art.
        exit(EXIT_FAILURE);
    }

    *font_handle_ptr = (tig_font_handle_t)copy;
}

// 0x535330
void tig_font_destroy(tig_font_handle_t font_handle)
{
    FREE((TigFont*)font_handle);
}

// 0x535340
int tig_font_push(tig_font_handle_t font_handle)
{
    TigFont* font = (TigFont*)font_handle;

    tig_font_stack_index++;
    if (tig_font_stack_index < FONT_STACK_SIZE) {
        tig_font_stack[tig_font_stack_index] = font;
    } else {
        // Font #0 is the default and therefore should be skipped.
        tig_font_stack_index = 1;
        tig_font_stack[tig_font_stack_index] = font;
    }

    return tig_font_stack_index;
}

// 0x535380
void tig_font_pop(void)
{
    if (tig_font_stack_index > 0) {
        tig_font_stack_index--;
    }
}

// 0x535390
void tig_font_measure(TigFont* font)
{
    const char* str;
    int width;
    int height;
    int glyph_width;
    int glyph_height;
    int glyph_dx;
    int glyph_dy;
    int pos;
    int lines;
    int line_length;
    int line_width;

    str = font->str;
    width = font->width;
    height = font->height;
    memcpy(font, tig_font_stack[tig_font_stack_index], sizeof(TigFont));
    font->str = str;
    font->width = width;
    font->height = height;

    width = 0;
    height = 0;

    if (str != NULL) {
        glyph_height = 0;
        lines = 1;
        if (font->width != 0) {
            if (!tig_font_glyph_data(tig_font_stack[tig_font_stack_index]->art_id, str[0], &glyph_width, &glyph_height, &glyph_dx, &glyph_dy)) {
                font->height = 0;
                return;
            }

            pos = 0;
            for (;;) {
                line_length = sub_535C40(tig_font_stack[tig_font_stack_index]->art_id, &(str[pos]), font->width, &line_width);
                if (line_length == -1) {
                    font->height = 0;
                    return;
                }

                pos += line_length;
                if (str[pos] == '\0') {
                    break;
                }

                lines++;
                pos++;
            }
        } else {
            pos = 0;
            while (str[pos] != '\0') {
                if (!tig_font_glyph_data(tig_font_stack[tig_font_stack_index]->art_id, str[pos], &glyph_width, &glyph_height, &glyph_dx, &glyph_dy)) {
                    font->height = 0;
                    return;
                }

                if (str[pos + 1] != '\0') {
                    width += glyph_dx;
                } else {
                    width += glyph_width;
                }

                pos++;
            }
        }

        height = glyph_height * lines;

        if ((font->flags & TIG_FONT_SHADOW) != 0) {
            ++height;
            ++width;
        }

        if ((font->flags & TIG_FONT_SCALE) != 0) {
            width = (int)((float)width * font->scale);
            height = (int)((float)height * font->scale);
        }
    }

    if (font->width == 0 || str == NULL) {
        font->width = width;
    }

    font->height = height;
}

// 0x535570
int tig_font_write(TigVideoBuffer* video_buffer, const char* str, const TigRect* rect, TigRect* dirty_rect)
{
    TigArtBlitInfo blit_info;
    TigRect dst_rect;
    TigRect src_rect;
    int glyph_dx;
    int glyph_dy;
    int glyph_height;
    int glyph_width;
    int max_width;
    int max_y;
    int min_dx;
    int num_passes;
    int pass;
    bool shadow;
    int dst_rect_x;
    const char* remainder;

    // NOTE: Initialize to keep compiler happy.
    max_y = 0;

    if (str == NULL) {
        return TIG_OK;
    }

    if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_SHADOW) != 0) {
        num_passes = 2;
        shadow = true;
    } else {
        num_passes = 1;
        shadow = false;
    }

    blit_info.dst_rect = &dst_rect;
    blit_info.src_rect = &src_rect;
    blit_info.dst_video_buffer = video_buffer;

    src_rect.x = 0;
    src_rect.y = 0;

    min_dx = rect->width;
    max_width = 0;

    for (pass = 0; pass < num_passes; pass++) {
        blit_info.flags = 0;

        if (!shadow) {
            blit_info.flags |= TIG_ART_BLT_BLEND_COLOR_CONST;

            if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_BLEND_ADD) != 0) {
                blit_info.flags |= TIG_ART_BLT_BLEND_ADD;
            }

            if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_NO_ALPHA_BLEND) == 0) {
                blit_info.flags |= TIG_ART_BLT_BLEND_ALPHA_SRC;
            }

            blit_info.color = tig_font_stack[tig_font_stack_index]->color;
        }

        dst_rect.x = rect->x;
        dst_rect.y = rect->y;

        if (shadow) {
            blit_info.flags |= TIG_ART_BLT_BLEND_COLOR_CONST;
            ++dst_rect.x;
            ++dst_rect.y;
            blit_info.color = tig_font_shadow_color;
        }

        remainder = str;

        if (!tig_font_glyph_data(tig_font_stack[tig_font_stack_index]->art_id, ' ', &glyph_width, &glyph_height, &glyph_dx, &glyph_dy)) {
            return TIG_ERR_GENERIC;
        }

        max_y = rect->y;
        dst_rect_x = dst_rect.x;

        if (glyph_height <= rect->height) {
            int line_length;
            int line_width;
            int dx;
            int rc;

            while (1) {
                line_length = sub_535C40(tig_font_stack[tig_font_stack_index]->art_id, remainder, rect->width, &line_width);
                if (line_length == -1) {
                    break;
                }

                if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_CENTERED) != 0) {
                    dx = (rect->width - line_width) / 2;
                } else {
                    dx = 0;
                }

                if (dx < min_dx) {
                    min_dx = dx;
                }

                if (line_width > max_width) {
                    max_width = line_width;
                }

                dst_rect.x += dx;

                if (dx != 0 && !shadow) {
                    dst_rect.x = dst_rect_x + dx;
                }

                rc = sub_535850(video_buffer, remainder, line_length + 1, &blit_info, shadow);
                if (rc != TIG_OK) {
                    return rc;
                }

                dst_rect.y += glyph_height;
                dst_rect.x = dst_rect_x;

                max_y += glyph_height;

                if (remainder[line_length] == '\0') {
                    break;
                }

                remainder += line_length + 1;
                if (rect->y + rect->height - max_y < glyph_height) {
                    break;
                }
            }
        }

        shadow = false;
    }

    if (dirty_rect != NULL) {
        dirty_rect->x = rect->x + min_dx;
        dirty_rect->y = rect->y;
        dirty_rect->width = max_width;
        dirty_rect->height = max_y - rect->y + 1;

        if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_SHADOW) != 0) {
            ++dirty_rect->width;
            ++dirty_rect->height;
        }
    }

    return TIG_OK;
}

// 0x535850
int sub_535850(TigVideoBuffer* video_buffer, const char* str, int length, TigArtBlitInfo* blit_info, bool shadow)
{
    tig_art_id_t glyph_art_id;
    int blt_dst_rect_x;
    int blt_dst_rect_y;
    int glyph_dx;
    int glyph_dy;
    int glyph_height;
    int glyph_width;
    int pos;
    int rc;

    // NOTE: Initialize to make compiler happy.
    glyph_dy = 0;
    rc = TIG_OK;

    blt_dst_rect_x = blit_info->dst_rect->x;
    blt_dst_rect_y = blit_info->dst_rect->y;

    for (pos = 0; pos < length; pos++) {
        if (str[pos] == '\0') {
            break;
        }

        if (str[pos] != '\n') {
            glyph_art_id = tig_art_id_frame_set(tig_font_stack[tig_font_stack_index]->art_id,
                (unsigned char)str[pos] - 31);

            if (!tig_font_glyph_data(glyph_art_id, str[pos], &glyph_width, &glyph_height, &glyph_dx, &glyph_dy)) {
                return TIG_ERR_GENERIC;
            }

            if (str[pos] != '\t') {
                blit_info->art_id = glyph_art_id;
                blit_info->src_rect->width = glyph_width;
                blit_info->src_rect->height = glyph_height;
                blit_info->dst_rect->width = glyph_width;
                blit_info->dst_rect->height = glyph_height;

                if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_SCALE) != 0) {
                    blit_info->dst_rect->width = (int)((float)blit_info->dst_rect->width * tig_font_stack[tig_font_stack_index]->scale);
                    blit_info->dst_rect->height = (int)((float)blit_info->dst_rect->height * tig_font_stack[tig_font_stack_index]->scale);
                }

                {
                    int glyph_x = blit_info->dst_rect->x;
                    int glyph_y = blit_info->dst_rect->y;

                    rc = tig_art_blit(blit_info);
                    if (rc != TIG_OK) {
                        return rc;
                    }

                    // REMASTER: Bold without HD text: once more, one pixel to
                    // the right (with HD text the HD copy is thickened instead).
                    if (tig_font_bold && !shadow && tig_font_hd_dst == NULL) {
                        blit_info->dst_rect->x = glyph_x + 1;
                        tig_art_blit(blit_info);
                        blit_info->dst_rect->x = glyph_x;
                    }

                    // REMASTER: HD text (see `tig_font_hd_begin`).
                    if (tig_font_hd_dst != NULL) {
                        tig_font_hd_glyph_draw(glyph_art_id, glyph_x, glyph_y, glyph_width, glyph_height, blit_info->color, shadow);
                    }
                }
            }

            if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_SCALE) != 0) {
                blit_info->dst_rect->x += (int)((float)glyph_dx * tig_font_stack[tig_font_stack_index]->scale);
            } else {
                blit_info->dst_rect->x += glyph_dx;
            }
        }
    }

    if (*str != '\0'
        && (tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_UNDERLINE) != 0) {
        int y = blit_info->dst_rect->y;

        blit_info->dst_rect->width = blit_info->dst_rect->x - blt_dst_rect_x;
        blit_info->dst_rect->height = 1;
        blit_info->dst_rect->x = blt_dst_rect_x;
        blit_info->dst_rect->y = blt_dst_rect_y;

        if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_SCALE) != 0) {
            blit_info->dst_rect->y += (int)((float)glyph_dy * tig_font_stack[tig_font_stack_index]->scale);
        } else {
            blit_info->dst_rect->y += glyph_dy;
        }

        if (shadow) {
            ++blit_info->dst_rect->x;
            ++blit_info->dst_rect->y;
            --blit_info->dst_rect->width;
            tig_font_fill(video_buffer,
                blit_info->dst_rect,
                tig_color_make(10, 10, 10));
            --blit_info->dst_rect->x;
            --blit_info->dst_rect->y;
            ++blit_info->dst_rect->width;
        }

        rc = tig_font_fill(video_buffer,
            blit_info->dst_rect,
            tig_font_stack[tig_font_stack_index]->underline_color);

        blit_info->dst_rect->y = y;
    }

    if (*str != '\0'
        && (tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_STRIKE_THROUGH) != 0) {
        int y = blit_info->dst_rect->y;

        blit_info->dst_rect->width = blit_info->dst_rect->x - blt_dst_rect_x;
        blit_info->dst_rect->height = 1;
        blit_info->dst_rect->x = blt_dst_rect_x;
        blit_info->dst_rect->y = blt_dst_rect_y;

        if ((tig_font_stack[tig_font_stack_index]->flags & TIG_FONT_SCALE) != 0) {
            blit_info->dst_rect->y += (int)((float)glyph_dy * tig_font_stack[tig_font_stack_index]->scale / 2.0f);
        } else {
            blit_info->dst_rect->y += glyph_dy / 2;
        }

        if (shadow) {
            ++blit_info->dst_rect->x;
            ++blit_info->dst_rect->y;
            --blit_info->dst_rect->width;
            rc = tig_font_fill(video_buffer,
                blit_info->dst_rect,
                tig_color_make(10, 10, 10));
            --blit_info->dst_rect->x;
            --blit_info->dst_rect->y;
            ++blit_info->dst_rect->width;
        }

        tig_font_fill(video_buffer,
            blit_info->dst_rect,
            tig_font_stack[tig_font_stack_index]->strike_through_color);

        blit_info->dst_rect->y = y;
    }

    return rc;
}

// 0x535C40
int sub_535C40(tig_art_id_t font_art_id, const char* str, int max_width, int* width_ptr)
{
    int glyph_width;
    int glyph_height;
    int glyph_dx;
    int glyph_dy;
    int pos;
    int prev;
    int width;
    int total_width;

    total_width = 0;
    prev = -1;
    pos = 0;
    while (str[pos] != '\0') {
        if (str[pos] == '\n') {
            // Found NL, that's what we were looking for.
            prev = pos;
            *width_ptr = total_width;
            break;
        }

        if (!tig_font_glyph_data(font_art_id, (unsigned char)str[pos], &glyph_width, &glyph_height, &glyph_dx, &glyph_dy)) {
            return -1;
        }

        if (str[pos] == ' ') {
            // Found SPACE, save it as a candidate to be a line break.
            prev = pos;
            *width_ptr = total_width;
        }

        width = str[pos + 1] != '\0' ? glyph_dx : glyph_width;

        if (total_width + width > max_width) {
            break;
        }

        total_width += glyph_dx;

        if (str[pos] == '-') {
            // Found HYPHEN, save it a candidate to be a line break.
            prev = pos;
            *width_ptr = total_width;
        }

        pos++;
    }

    if (str[pos] != '\0') {
        if (prev != pos) {
            pos = prev;
        }
    } else {
        *width_ptr = total_width;
    }

    return pos;
}

// 0x535D10
bool tig_font_glyph_data(tig_art_id_t font_art_id, int ch, int* width_ptr, int* height_ptr, int* dx_ptr, int* dy_ptr)
{
    TigArtFrameData glyph_frame_data;
    tig_art_id_t glyph_art_id;

    glyph_art_id = tig_art_id_frame_set(font_art_id, (unsigned char)ch - 31);
    if (tig_art_frame_data(glyph_art_id, &glyph_frame_data) != TIG_OK) {
        return false;
    }

    *width_ptr = glyph_frame_data.width;
    *height_ptr = glyph_frame_data.height;
    *dx_ptr = glyph_frame_data.hot_x;
    *dy_ptr = glyph_frame_data.hot_y;

    if ((unsigned char)ch == '\t') {
        *dx_ptr += 20;
    }

    return true;
}
