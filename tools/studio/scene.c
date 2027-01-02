#include "scene.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

SceneSize scene_size(int width, int height, bool adaptive)
{
    if (!adaptive || width <= 0 || height <= 0) return (SceneSize){1200, 540};
    int small = width < height ? width : height;
    int large = width < height ? height : width;
    int64_t side = ((int64_t)large * 540 + small/2) / small;
    int span = side > 2160 ? 2160 : (int)side;
    return width < height ? (SceneSize){540, span} : (SceneSize){span, 540};
}

Scene *scene_create(void)
{
    if (!fcm_application_valid(&fcm_app)) return NULL;
    Scene *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->state = calloc(1, fcm_app.state_size);
    if (!s->state) { free(s); return NULL; }
    s->stage.speed = s->stage.scale = 1;
    return s;
}

void scene_destroy(Scene *s)
{
    if (!s) return;
    free(s->frame.pixels);
    free(s->state);
    free(s);
}

void scene_suspend(Scene *s)
{
    fcm_cancel(&s->stage);
    s->stage.previous = (FcmStageTouch){0};
    s->last_ns = s->next_ns = 0;
}

bool scene_resize(Scene *s, int width, int height)
{
    if (width <= 0 || height <= 0 || width > 2160 || height > 2160) return false;
    if (s->frame.width == width && s->frame.height == height) return true;
    size_t count = (size_t)width * height;
    uint16_t *p = calloc(count, sizeof *p);
    if (!p) return false;
    scene_suspend(s);
    s->stage.canvas = (FcmCanvas){0};
    free(s->frame.pixels);
    s->frame = (FcmFrame){p, count, (size_t)width, (uint16_t)width, (uint16_t)height, false};
    return true;
}

uint64_t scene_wait_ns(const Scene *s, uint64_t now)
{
    return s->next_ns > now ? s->next_ns - now : 0;
}

uint64_t scene_period_ns(unsigned fps)
{
    return fps && fps <= 120 ? (1000000000u + fps/2) / fps : 0;
}

bool scene_draw(Scene *s, uint64_t now, unsigned fps, FcmStageTouch touch)
{
    uint64_t period = scene_period_ns(fps);
    if (!period) return false;
    /* A clock can start at zero. Only a missing deadline denotes a fresh frame. */
    float seconds = s->next_ns && now > s->last_ns ? (float)((double)(now - s->last_ns)*1e-9) : 0;
    FcmInput input = {.seconds = seconds, .touch = touch, .cpu = -1, .ram = -1};
    if (!fcm_begin(&s->stage, s->frame, input)) return false;
    fcm_app.frame(&s->stage, s->state, NULL);
    fcm_end(&s->stage);
    s->stage.retained = !s->stage.inspecting && !s->stage.overflow;
    /* Advance the deadline independently of render time and display refresh.
     * Drop missed ticks; an early gesture or a long stall starts a new period. */
    if (s->stage.reused && !touch.pressed && period < 500000000) period = 500000000;
    if (!s->next_ns || scene_wait_ns(s, now) > 500000 || now >= s->next_ns + period)
        s->next_ns = now;
    s->last_ns = now;
    s->next_ns += period;
    return !s->stage.overflow;
}

/* Private, device-local format. Reject truncated, corrupt or incompatible
 * snapshots before touching live state. Never persist a stage or a pointer. */
typedef struct {
    uint32_t format, abi, schema, size, title, theme, paused;
    float speed, scale;
    uint32_t checksum;
} Snapshot;

static uint32_t fingerprint(uint32_t hash, const void *data, size_t n)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < n; ++i) hash = (hash ^ p[i]) * 16777619u;
    return hash;
}

static uint32_t title(void)
{
    return fingerprint(2166136261u, fcm_app.name, strlen(fcm_app.name));
}

static uint32_t checksum(const Snapshot *header, const void *state)
{
    uint32_t hash = fingerprint(2166136261u, header, offsetof(Snapshot, checksum));
    return fingerprint(hash, state, fcm_app.state_size);
}

size_t scene_snapshot_size(void) { return sizeof(Snapshot) + fcm_app.state_size; }

void scene_save(const Scene *s, void *bytes)
{
    Snapshot h = {1, APP_ABI, fcm_app.schema, (uint32_t)fcm_app.state_size, title(),
                  s->stage.theme, s->stage.paused, s->stage.speed, s->stage.scale, 0};
    h.checksum = checksum(&h, s->state);
    memcpy(bytes, &h, sizeof h);
    memcpy((char *)bytes + sizeof h, s->state, fcm_app.state_size);
}

bool scene_restore(Scene *s, const void *bytes, size_t size)
{
    if (!bytes || size != scene_snapshot_size()) return false;
    Snapshot h;
    memcpy(&h, bytes, sizeof h);
    const char *state = (const char *)bytes + sizeof h;
    if (h.format != 1 || h.abi != APP_ABI || h.schema != fcm_app.schema ||
        h.size != fcm_app.state_size || h.title != title() || h.paused > 1 ||
        !isfinite(h.speed) || !isfinite(h.scale) || h.speed <= 0 || h.scale <= 0 ||
        h.checksum != checksum(&h, state)) return false;
    scene_suspend(s);
    memcpy(s->state, state, h.size);
    s->stage.theme = h.theme;
    s->stage.paused = h.paused != 0;
    s->stage.speed = h.speed;
    s->stage.scale = h.scale;
    return true;
}
