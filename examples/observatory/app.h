#ifndef FCM_DEV_APP_H
#define FCM_DEV_APP_H

#include "fcmcpux_app.h"

/* The adapters share this fixed Studio v1 surface. Direct C builds and
 * projects predating fcm.json retain the original service defaults. */
enum { VIEW_W = 1200, VIEW_H = 540, VIEW_PIXELS = VIEW_W * VIEW_H };
#ifndef FCM_APP_WEATHER
#define FCM_APP_WEATHER 1
#endif
#ifndef FCM_APP_HOST_STATS
#define FCM_APP_HOST_STATS 1
#endif
#ifndef FCM_APP_USB_BUTTON
#define FCM_APP_USB_BUTTON 1
#endif

static inline FcmFrame view_frame(uint16_t *pixels)
{
    return (FcmFrame){pixels, VIEW_PIXELS, VIEW_W, VIEW_W, VIEW_H, false};
}

#endif
