#include "scene.h"
#include "require_assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void draw(Scene *s, int x, int y, bool down)
{
    FcmStageTouch point = {(uint16_t)x, (uint16_t)y, down};
    assert(scene_draw(s, s->last_ns + 16666667, 60, point));
    for (int i = 0; i < s->stage.count; ++i) {
        FcmRegion *r = &s->stage.regions[i];
        assert(r->x >= 0 && r->y >= 0);
        assert(r->x+r->w <= s->frame.width && r->y+r->h <= s->frame.height);
    }
}

static void pacing(Scene *s)
{
    const unsigned refresh[] = {60, 90, 120};
    for (size_t i = 0; i < sizeof refresh / sizeof *refresh; ++i) {
        scene_suspend(s);
        unsigned draws = 0;
        for (unsigned tick = 0; tick < refresh[i]; ++tick) {
            uint64_t now = 1 + (uint64_t)tick*1000000000 / refresh[i];
            if (scene_wait_ns(s, now) > 500000) continue;
            assert(scene_draw(s, now, 60, (FcmStageTouch){0}));
            ++draws;
        }
        assert(draws == 60);
    }
    assert(scene_draw(s, 8000000000, 30, (FcmStageTouch){0}));
    assert(scene_wait_ns(s, 8000000000) == 33333333);
    assert(s->stage.elapsed > 7 && s->stage.input.seconds == .1f);
    scene_suspend(s);
    assert(scene_wait_ns(s, 9000000000) == 0);
    assert(scene_draw(s, 9000000000, 30, (FcmStageTouch){0}));
    assert(s->stage.elapsed == 0);
}

int main(void)
{
    SceneSize fit = scene_size(360, 720, false);
    assert(fit.width == 1200 && fit.height == 540);
    SceneSize tall = scene_size(360, 720, true);
    assert(tall.width == 540 && tall.height == 1080);
    assert(scene_size(1, INT32_MAX, true).height == 2160);
    Scene *s = scene_create();
    assert(s && scene_resize(s, fit.width, fit.height));
    pacing(s);
    assert(!scene_resize(s, 0, 123) && s->frame.width == 1200);
    draw(s, 180, 460, true);
    assert(s->stage.theme == 1 && s->stage.capture);
    assert(scene_resize(s, tall.width, tall.height));
    assert(!s->stage.capture && !s->stage.retained);
    draw(s, 370, 1010, true);
    assert(s->stage.paused);
    scene_suspend(s);
    assert(!s->stage.capture && !s->stage.input.touch.pressed);
    size_t n = scene_snapshot_size();
    unsigned char *buf = malloc(n);
    assert(buf);
    scene_save(s, buf);
    Scene *copy = scene_create();
    assert(copy && !scene_restore(copy, buf, n-1));
    buf[n-1] ^= 1;
    assert(!scene_restore(copy, buf, n) && copy->stage.theme == 0);
    buf[n-1] ^= 1;
    assert(scene_restore(copy, buf, n));
    assert(copy->stage.paused && copy->stage.theme == 1 && !copy->stage.capture);
    assert(!memcmp(s->state, copy->state, fcm_app.state_size));
    free(buf);
    scene_destroy(copy);
    const int sides[] = {540, 640, 719, 720, 899, 900, 960, 1200, 1500, 2160};
    for (size_t i = 0; i < sizeof sides / sizeof *sides; ++i) {
        assert(scene_resize(s, sides[i], 540));
        draw(s, 0, 0, false);
        assert(scene_resize(s, 540, sides[i]));
        draw(s, 0, 0, false);
    }
    scene_destroy(s);
    puts("PASS: fixed and adaptive layouts, frame pacing, cancellation and scene snapshots");
}
