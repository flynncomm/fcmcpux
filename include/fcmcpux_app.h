#ifndef FCMCPUX_APP_H
#define FCMCPUX_APP_H

#include "fcmcpux_stage.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared by Studio and the native Android adapter. Persistent state starts
 * zeroed and must be self-contained. Increment schema when changing its
 * meaning. The optional weather adapter is opaque to ordinary applications. */
enum { APP_ABI = 3, FCM_APP_STATE_LIMIT = 262144 };
struct Weather;
typedef struct {
    unsigned abi, schema;
    size_t stage_size, state_size;
    const char *name;
    void (*frame)(FcmStage *, void *, struct Weather *);
} FcmApplication;
extern const FcmApplication fcm_app;

static inline bool fcm_application_valid(const FcmApplication *app)
{
    return app && app->abi == APP_ABI && app->stage_size == sizeof(FcmStage) &&
           app->name && app->name[0] && app->frame &&
           app->state_size && app->state_size <= FCM_APP_STATE_LIMIT;
}

#define FCM_APPLICATION(title, schema, type, draw) \
    static void render_frame(FcmStage *s, void *state, struct Weather *weather) { \
        (void)weather; draw(s, (type *)state); \
    } \
    const FcmApplication fcm_app = {APP_ABI, schema, sizeof(FcmStage), sizeof(type), title, render_frame}

#ifdef __cplusplus
}
#endif
#endif
