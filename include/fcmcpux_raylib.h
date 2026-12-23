#ifndef FCMCPUX_RAYLIB_H
#define FCMCPUX_RAYLIB_H

#include "fcmcpux.h"

/* A fixed-size grid backed by a raylib render texture. All calls belong on
 * the graphics thread, between InitWindow and CloseWindow. */
typedef struct FcmSurface FcmSurface;

/* Paint the entire span, including its opaque background, inside pixels.
 * The IDs are contiguous along one row. Do not change render targets. */
typedef void (*FcmPaintSpan)(void *user, FcmRect pixels, const uint32_t *ids, int count);

FcmSurface *fcm_surface_create(int columns, int rows, int cell_width, int cell_height);
void fcm_surface_destroy(FcmSurface *surface);

/* Supply exactly columns * rows visual IDs in row-major order. Call outside
 * BeginDrawing and BeginTextureMode. Returns cells painted or -1 on error.
 * Invalidate after a palette, font or other change not encoded in the IDs. */
int fcm_surface_update(FcmSurface *surface, const uint32_t *ids, size_t count,
                       FcmPaintSpan paint, void *user);
void fcm_surface_invalidate(FcmSurface *surface);

/* Draw at native size during BeginDrawing, after a successful update. */
void fcm_surface_draw(const FcmSurface *surface, int x, int y);

#endif
