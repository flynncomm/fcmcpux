#ifndef FCMCPUX_APP_H
#define FCMCPUX_APP_H

#include "fcmcpux_stage.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared by Studio and the native application hosts. Persistent state starts
 * zeroed and must be self-contained. Increment schema when changing its
 * meaning. A host adapter may pass its own services object for the duration
 * of a frame. Hosts without an adapter pass NULL. */
enum { APP_ABI = 3, FCM_APP_STATE_LIMIT = 262144 };
typedef struct FcmServices FcmServices;
typedef struct {
    unsigned abi, schema;
    size_t stage_size, state_size;
    const char *name;
    void (*frame)(FcmStage *, void *, FcmServices *);
} FcmApplication;
extern const FcmApplication fcm_app;

/* Expose a named integer to Studio scenarios and recordings. Use stable,
 * unique names and non-sensitive values; standalone hosts discard samples. */
#ifdef FCM_STUDIO_OBSERVE
void fcm_observe(const char *name, int64_t value);
#else
static inline void fcm_observe(const char *name, int64_t value)
{
    (void)name;
    (void)value;
}
#endif

static inline bool fcm_application_valid(const FcmApplication *app)
{
    return app && app->abi == APP_ABI && app->stage_size == sizeof(FcmStage) &&
           app->name && app->name[0] && app->frame &&
           app->state_size && app->state_size <= FCM_APP_STATE_LIMIT;
}

#define FCM_APPLICATION(title, schema, type, draw) \
    static void render_frame(FcmStage *s, void *state, FcmServices *services) { \
        (void)services; draw(s, (type *)state); \
    } \
    const FcmApplication fcm_app = {APP_ABI, schema, sizeof(FcmStage), sizeof(type), title, render_frame}

#ifdef __cplusplus
}
#endif
#endif
