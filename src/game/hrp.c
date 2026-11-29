#include "game/hrp.h"

static int hrp_iso_window_width;
static int hrp_iso_window_height;

// REMASTER: Interface layout uses the interface (screen) space, which differs
// from the world window size when interface scaling is on. Without scaling the
// two are the same, so this matches the previous behaviour.
bool hrp_init(GameInitInfo* init_info)
{
    (void)init_info;

    tig_window_screen_size(&hrp_iso_window_width, &hrp_iso_window_height);

    return true;
}

void hrp_resize(GameResizeInfo* resize_info)
{
    (void)resize_info;

    tig_window_screen_size(&hrp_iso_window_width, &hrp_iso_window_height);
}

void hrp_apply(TigRect* rect, Gravity gravity)
{
    int dx;
    int dy;

    if ((gravity & GRAVITY_LEFT) != 0) {
        dx = 0;
    } else if ((gravity & GRAVITY_RIGHT) != 0) {
        dx = hrp_iso_window_width - 800;
    } else if ((gravity & GRAVITY_CENTER_HORIZONTAL) != 0) {
        dx = (hrp_iso_window_width - 800) / 2;
    }

    if ((gravity & GRAVITY_TOP) != 0) {
        dy = 0;
    } else if ((gravity & GRAVITY_BOTTOM) != 0) {
        dy = hrp_iso_window_height - 600;
    } else if ((gravity & GRAVITY_CENTER_VERTICAL) != 0) {
        dy = (hrp_iso_window_height - 600) / 2;
    }

    rect->x += dx;
    rect->y += dy;
}

void hrp_center(int* x, int* y)
{
    *x += (hrp_iso_window_width - 800) / 2;
    *y += (hrp_iso_window_height - 600) / 2;
}

int hrp_iso_window_width_get(void)
{
    return hrp_iso_window_width;
}

int hrp_iso_window_height_get(void)
{
    return hrp_iso_window_height;
}
