#include "fcmcpux_raylib.h"
#include <raylib.h>
#include <rlgl.h>
#include "target.h"
#include <stdlib.h>
#include <string.h>

struct FcmSurface {
    RenderTexture2D target;
    int columns, rows, cell_width, cell_height;
    bool valid, layer;
    uint32_t previous[];
};

FcmSurface *fcm_surface_create(int columns, int rows, int cell_width, int cell_height)
{
    /* Bound the products before computing either byte sizes or pixel sizes. */
    if (columns < 1 || rows < 1 || cell_width < 1 || cell_height < 1 ||
        columns > FCM_SURFACE_MAX / cell_width || rows > FCM_SURFACE_MAX / cell_height ||
        !IsWindowReady()) return NULL;
    RenderTexture2D target = fcm_target(columns * cell_width, rows * cell_height);
    if (!target.id) return NULL;
    size_t cells = (size_t)columns * rows;
    FcmSurface *s = malloc(sizeof(*s) + cells * sizeof(*s->previous));
    if (!s) {
        UnloadRenderTexture(target);
        return NULL;
    }
    s->layer = false;
    s->target = target;
    s->columns = columns;
    s->rows = rows;
    s->cell_width = cell_width;
    s->cell_height = cell_height;
    s->valid = false;
    return s;
}

FcmSurface *fcm_surface_create_layer(int columns, int rows, int cell_width, int cell_height)
{
    FcmSurface *s = fcm_surface_create(columns, rows, cell_width, cell_height);
    if (s) s->layer = true;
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
        if (!painted) {
            BeginTextureMode(s->target);
            /* A clip left over from the window must never limit a cache fill.
             * Source-over alpha also keeps an opaque base opaque under glyphs. */
            rlDisableScissorTest();
            rlEnableColorBlend();
            if (s->layer && !s->valid) ClearBackground(BLANK);
            rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA,
                                      RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD, RL_FUNC_ADD);
            BeginBlendMode(BLEND_CUSTOM_SEPARATE);
        }
        int start = base + (int)span.first;
        FcmRect pixels = {(int)span.first * s->cell_width, row * s->cell_height,
                          length * s->cell_width, s->cell_height};
        if (s->layer && s->valid) {
            /* One disjoint span per row. Immediate clears cannot intersect
             * draws queued for earlier rows. Scissor uses bottom-left pixels. */
            rlEnableScissorTest();
            rlScissor(pixels.x, s->target.texture.height - pixels.y - pixels.height,
                      pixels.width, pixels.height);
            ClearBackground(BLANK);
            rlDisableScissorTest();
        }
        paint(user, pixels, ids + start, length);
        memcpy(s->previous + start, ids + start, length * sizeof(*ids));
        painted += length;
    }
    if (painted) {
        EndBlendMode();
        EndTextureMode();
    }
    s->valid = true;
    return painted;
}

void fcm_surface_draw(const FcmSurface *s, int x, int y)
{
    if (!s || !s->valid) return;
    fcm_surface_draw_into(s, (FcmRect){x, y, s->target.texture.width, s->target.texture.height});
}

void fcm_surface_draw_into(const FcmSurface *s, FcmRect r)
{
    if (!s || !s->valid || r.width < 1 || r.height < 1) return;
    Texture2D t = s->target.texture;
    BeginBlendMode(s->layer ? BLEND_ALPHA_PREMULTIPLY : BLEND_ALPHA);
    rlEnableColorBlend();
    DrawTexturePro(t, (Rectangle){0, 0, t.width, -t.height},
                   (Rectangle){r.x, r.y, r.width, r.height}, (Vector2){0}, 0, WHITE);
    if (s->layer) EndBlendMode();
}
