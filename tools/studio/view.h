#ifndef FCM_STUDIO_VIEW_H
#define FCM_STUDIO_VIEW_H

#include "fcmcpux_app.h"

/* Studio v1 uses one logical grid for rendering, touch and tile updates. */
enum { VIEW_W = 1200, VIEW_H = 540, VIEW_PIXELS = VIEW_W * VIEW_H };
#ifdef FCM_CANVAS_2X
enum { RASTER_SCALE = 2 };
#else
enum { RASTER_SCALE = 1 };
#endif
enum { RASTER_W = VIEW_W * RASTER_SCALE, RASTER_H = VIEW_H * RASTER_SCALE,
       RASTER_PIXELS = RASTER_W * RASTER_H };

static inline FcmFrame view_frame(uint16_t pixels[static RASTER_PIXELS])
{
    return (FcmFrame){pixels, RASTER_PIXELS, RASTER_W, RASTER_W, RASTER_H, false};
}

#endif
