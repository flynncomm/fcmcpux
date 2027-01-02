#ifndef FCM_STUDIO_SCENE_H
#define FCM_STUDIO_SCENE_H

#include "fcmcpux_app.h"

/* Shared standalone host. The view owns presentation and maps contacts to
 * this exact raster. Only the app's versioned value state survives a restart. */
typedef struct {
    FcmStage stage;
    FcmFrame frame;
    void *state;
    uint64_t last_ns, next_ns;
} Scene;

typedef struct { int width, height; } SceneSize;
SceneSize scene_size(int width, int height, bool adaptive);
Scene *scene_create(void);
void scene_destroy(Scene *scene);
bool scene_resize(Scene *scene, int width, int height);
void scene_suspend(Scene *scene);
/* Use one monotonic timebase. Input edges can request an early draw. */
uint64_t scene_wait_ns(const Scene *scene, uint64_t now);
uint64_t scene_period_ns(unsigned fps);
bool scene_draw(Scene *scene, uint64_t now, unsigned fps, FcmStageTouch touch);
size_t scene_snapshot_size(void);
void scene_save(const Scene *scene, void *bytes);
bool scene_restore(Scene *scene, const void *bytes, size_t size);

#endif
