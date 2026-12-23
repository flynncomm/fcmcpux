#include "fcmcpux_raylib.h"
#include <raylib.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>

struct FcmSurface {
    RenderTexture2D target;
    int columns, rows, cell_width, cell_height;
    bool valid;
    uint32_t previous[];
};

FcmSurface *fcm_surface_create(int columns, int rows, int cell_width, int cell_height)
{
    /* Bound the products before computing either byte sizes or pixel sizes. */
    if (columns < 1 || rows < 1 || cell_width < 1 || cell_height < 1 ||
        columns > 16384 / cell_width || rows > 16384 / cell_height ||
        !IsWindowReady()) return NULL;
    size_t cells = (size_t)columns * rows;
    FcmSurface *s = malloc(sizeof(*s) + cells * sizeof(*s->previous));
    if (!s) return NULL;
    s->target = LoadRenderTexture(columns * cell_width, rows * cell_height);
    if (!IsRenderTextureValid(s->target) || !rlFramebufferComplete(s->target.id)) {
        fcm_surface_destroy(s);
        return NULL;
    }
    s->columns = columns;
    s->rows = rows;
    s->cell_width = cell_width;
    s->cell_height = cell_height;
    s->valid = false;
    return s;
}

void fcm_surface_destroy(FcmSurface *s)
{
    if (!s) return;
    UnloadRenderTexture(s->target);
    free(s);
}

void fcm_surface_invalidate(FcmSurface *s)
{
    if (s) s->valid = false;
}

int fcm_surface_update(FcmSurface *s, const uint32_t *ids, size_t count,
                       FcmPaintSpan paint, void *user)
{
    if (!s || !ids || !paint || count != (size_t)s->columns * s->rows) return -1;
    int painted = 0;
    for (int row = 0; row < s->rows; ++row) {
        int base = row * s->columns;
        FcmSpan span = s->valid
            ? fcm_changed_span(s->previous + base, ids + base, s->columns)
            : (FcmSpan){0, s->columns};
        int length = (int)(span.end - span.first);
        if (!length) continue;
        /* Skip the framebuffer switch entirely on unchanged frames. */
        if (!painted) BeginTextureMode(s->target);
        int start = base + (int)span.first;
        FcmRect pixels = {(int)span.first * s->cell_width, row * s->cell_height,
                          length * s->cell_width, s->cell_height};
        paint(user, pixels, ids + start, length);
        memcpy(s->previous + start, ids + start, length * sizeof(*ids));
        painted += length;
    }
    if (painted) EndTextureMode();
    s->valid = true;
    return painted;
}

void fcm_surface_draw(const FcmSurface *s, int x, int y)
{
    if (!s || !s->valid) return;
    Texture2D t = s->target.texture;
    DrawTextureRec(t, (Rectangle){0, 0, t.width, -t.height}, (Vector2){x, y}, WHITE);
}
