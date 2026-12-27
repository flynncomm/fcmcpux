#ifndef FCM_DEV_APP_H
#define FCM_DEV_APP_H

#include "fcmcpux_app.h"

/* Layout, touches and the Studio v1 wire format always use this grid.
 * The standalone renderer can sample each logical unit at twice the density. */
enum { VIEW_W = 1200, VIEW_H = 540, VIEW_PIXELS = VIEW_W * VIEW_H };
#ifdef FCM_CANVAS_2X
enum { RASTER_SCALE = 2 };
#else
enum { RASTER_SCALE = 1 };
#endif
enum { RASTER_W = VIEW_W * RASTER_SCALE, RASTER_H = VIEW_H * RASTER_SCALE,
       RASTER_PIXELS = RASTER_W * RASTER_H };

#ifndef FCM_APP_WEATHER
#define FCM_APP_WEATHER 1
#endif
#ifndef FCM_APP_HOST_STATS
#define FCM_APP_HOST_STATS 1
#endif
#ifndef FCM_APP_USB_BUTTON
#define FCM_APP_USB_BUTTON 1
#endif

static inline FcmFrame view_frame(uint16_t pixels[static RASTER_PIXELS])
{
    return (FcmFrame){pixels, RASTER_PIXELS, RASTER_W, RASTER_W, RASTER_H, false};
}

#endif
