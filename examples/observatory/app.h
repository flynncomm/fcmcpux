#ifndef FCM_DEV_APP_H
#define FCM_DEV_APP_H

#include "fcmcpux_app.h"

/* Layout, touches and the Studio v1 wire format share this grid. */
enum { VIEW_W = 1200, VIEW_H = 540, VIEW_PIXELS = VIEW_W * VIEW_H };
#ifdef FCM_CANVAS_2X
enum { RASTER_SCALE = 2 };
#else
enum { RASTER_SCALE = 1 };
#endif
enum { RASTER_W = VIEW_W * RASTER_SCALE, RASTER_H = VIEW_H * RASTER_SCALE,
       RASTER_PIXELS = RASTER_W * RASTER_H };

#ifdef FCM_CANVAS_LOGICAL_HEIGHT
_Static_assert(FCM_CANVAS_LOGICAL_HEIGHT==VIEW_H && FCM_CANVAS_LOGICAL_WIDTH==VIEW_W, "viewport");
enum { MAX_SCALE=3, MAX_HEIGHT=1440, BLEED=142 };
/* Reserve 25 logical units on each side before the camera offset. Extra width is
 * available to the sky and full-bleed backgrounds. See Viewport.java. */
static inline bool view_size(int w, int h)
{
    return h>=VIEW_H && h<=MAX_HEIGHT && w*540LL>=1170LL*h-270 && w*540LL<=1440LL*h+270;
}
static inline int raster_y(const FcmCanvas *c, int y) { return (int)fcm_pixel_edge(c,y); }
static inline int raster_x(const FcmCanvas *c, int x) { return fcm_pixel_origin(c)+raster_y(c,x); }
static inline float density(const FcmCanvas *c) { return fcm_pixel_scale(c); }
static inline int extra_width(const FcmCanvas *c)
{
    int a=fcm_pixel_origin(c), b=c->frame.width-raster_x(c,VIEW_W);
    int w=(a>b ? a : b)*VIEW_H, h=c->frame.height;
    return w<=0 ? 0 : (w+h-1)/h;
}
#else
enum { MAX_SCALE=RASTER_SCALE, BLEED=0 };
static inline int raster_y(const FcmCanvas *c, int y) { (void)c; return y*RASTER_SCALE; }
static inline int raster_x(const FcmCanvas *c, int x) { (void)c; return x*RASTER_SCALE; }
static inline float density(const FcmCanvas *c) { (void)c; return RASTER_SCALE; }
static inline int extra_width(const FcmCanvas *c) { (void)c; return 0; }
#endif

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
