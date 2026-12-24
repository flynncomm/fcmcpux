#ifndef FCMCPUX_RAYLIB_H
#define FCMCPUX_RAYLIB_H

#include "fcmcpux.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A fixed-size grid backed by a raylib render texture. All calls belong on
 * the graphics thread, between InitWindow and CloseWindow. */
typedef struct FcmSurface FcmSurface;
/* Each backing dimension is also subject to the driver's allocation limit. */
enum { FCM_SURFACE_MAX = 16384 };

/* Paint the entire span inside pixels. The IDs are contiguous along one
 * row. Keep the render target, blend mode and scissor state unchanged. */
typedef void (*FcmPaintSpan)(void *user, FcmRect pixels, const uint32_t *ids, int count);

/* The painter supplies an opaque background for every cell. */
FcmSurface *fcm_surface_create(int columns, int rows, int cell_width, int cell_height);
/* A layer clears changed spans to transparent before painting. Supply
 * straight-alpha colors as usual; the cache stores premultiplied pixels.
 * Drawing can share a batch with preceding premultiplied draws. */
FcmSurface *fcm_surface_create_layer(int columns, int rows, int cell_width, int cell_height);
void fcm_surface_destroy(FcmSurface *surface);

/* Supply exactly columns * rows visual IDs in row-major order. Call outside
 * BeginDrawing and BeginTextureMode. A repaint disables scissoring, sets
 * raylib's separate blend factors and finishes with default alpha blending.
 * Unchanged and invalid updates leave graphics state alone.
 * Returns cells painted or -1 on error.
 * Invalidate after a palette, font or other change not encoded in the IDs. */
int fcm_surface_update(FcmSurface *surface, const uint32_t *ids, size_t count,
                       FcmPaintSpan paint, void *user);
void fcm_surface_invalidate(FcmSurface *surface);

/* Draw at native size during BeginDrawing, after a successful update.
 * Both draw calls respect the destination clip and finish in alpha mode. */
void fcm_surface_draw(const FcmSurface *surface, int x, int y);
/* Map a high-DPI backing texture into logical window coordinates. */
void fcm_surface_draw_into(const FcmSurface *surface, FcmRect destination);

#ifdef __cplusplus
}
#endif

#endif
