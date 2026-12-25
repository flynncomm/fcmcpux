#ifndef FCM_DEV_APP_H
#define FCM_DEV_APP_H

#include "fcmcpux_stage.h"

/* One application boundary for the Android executable and Studio's reloadable
 * module. Keep persistent data in state, with no pointers into a module.
 * Increment schema when changing the meaning of fields without changing size. */
enum { VIEW_W = 1200, VIEW_H = 540, VIEW_PIXELS = VIEW_W * VIEW_H, APP_ABI = 2 };
struct Weather;
typedef struct {
    unsigned abi, schema;
    size_t stage_size, state_size;
    const char *name;
    void (*frame)(FcmStage *, void *, struct Weather *);
} FcmApplication;
extern const FcmApplication fcm_app;

#define FCM_APPLICATION(title, schema, type, draw) \
    static void render_frame(FcmStage *s, void *state, struct Weather *weather) { \
        (void)weather; draw(s, (type *)state); \
    } \
    const FcmApplication fcm_app = {APP_ABI, schema, sizeof(FcmStage), sizeof(type), title, render_frame}

static inline FcmFrame view_frame(uint16_t *pixels)
{
    return (FcmFrame){pixels, VIEW_PIXELS, VIEW_W, VIEW_W, VIEW_H, false};
}

#endif
