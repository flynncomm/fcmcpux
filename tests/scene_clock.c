/* Exercise native scheduling without spending the simulated time drawing. */
#include "scene.h"
#include "require_assert.h"
#include <stdio.h>

static void tick(FcmStage *stage, unsigned *frames)
{
    (void)stage;
    ++*frames;
}
FCM_APPLICATION("Clock", 1, unsigned, tick);

int main(void)
{
    Scene *s = scene_create();
    assert(s && scene_resize(s, 540, 540));
    for (unsigned hz = 60; hz <= 120; hz += 30) {
        for (unsigned fps = 1; fps <= 120; ++fps) {
            scene_suspend(s);
            unsigned *frames = s->state;
            *frames = 0;
            uint64_t last = 0;
            for (unsigned i = 0; i < 10*hz; ++i) {
                uint64_t now = (uint64_t)i*1000000000 / hz;
                if (scene_wait_ns(s, now) > 500000) continue;
                assert(scene_draw(s, now, fps, (FcmStageTouch){0}));
                assert(s->stage.elapsed == (float)((double)(now-last) / 1000000000.0));
                last = now;
            }
            assert(*frames == 10*(fps < hz ? fps : hz));
        }
    }
    scene_destroy(s);
    puts("PASS: 360 schedules starting at zero, elapsed intervals and refresh limits");
    return 0;
}
