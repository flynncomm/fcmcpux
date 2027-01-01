/* Public API only: run against the desktop archive and portable sources. */
#include "fcmcpux_stage.h"
#include "require_assert.h"
#include <stdio.h>
#include <string.h>

static uint16_t pixels[1200 * 480];

static void dispatch(const char *left, const char *right)
{
    FcmStage s = {0};
    FcmFrame f = {pixels, 800 * 480, 800, 800, 480, false};
    FcmInput input = {.touch = {15, 15, true}};
    char temporary[FCM_STAGE_ID_MAX + 1];
    strcpy(temporary, left);
    assert(fcm_begin(&s, f, input));
    assert(fcm_button(&s, temporary, 10, 10, 40, 40));
    assert(!fcm_button(&s, right, 90, 10, 40, 40));
    fcm_end(&s);

    s.retained = true;
    assert(fcm_begin(&s, f, input));
    assert(!fcm_reuse_contact(&s, right));
    assert(fcm_reuse_contact(&s, left));
    fcm_end(&s);
    s.retained = false;
    strcpy(temporary, right);
    input.touch.x = 95;
    assert(fcm_begin(&s, f, input));
    assert(!fcm_region(&s, right, 90, 10, 40, 40));
    assert(fcm_region(&s, left, 10, 10, 40, 40) == FCM_HIT);
    fcm_end(&s);
    input.touch.pressed = false;
    assert(fcm_begin(&s, f, input));
    assert(!fcm_region(&s, right, 90, 10, 40, 40));
    assert(fcm_region(&s, left, 10, 10, 40, 40) == FCM_RELEASE);
    fcm_end(&s);

    s.inspecting = true;
    input.touch = (FcmStageTouch){15, 15, true};
    assert(fcm_begin(&s, f, input));
    strcpy(temporary, left);
    assert(!fcm_region(&s, temporary, 10, 10, 40, 40));
    assert(!fcm_region(&s, right, 90, 10, 40, 40));
    fcm_end(&s);
    assert(s.selected == 1);
    strcpy(temporary, right);
    assert(fcm_begin(&s, f, input));
    assert(!fcm_region(&s, right, 90, 10, 40, 40));
    assert(!fcm_region(&s, left, 10, 10, 40, 40));
    fcm_end(&s);
    assert(s.selected == 2);
}

static void name_limits(void)
{
    FcmStage s = {0};
    FcmFrame f = {pixels, 800 * 480, 800, 800, 480, false};
    char id[FCM_STAGE_ID_MAX + 2];
    memset(id, 'a', sizeof id);
    id[sizeof id - 1] = 0;
    assert(fcm_begin(&s, f, (FcmInput){.touch = {15, 15, true}}));
    assert(!fcm_region(&s, id, 10, 10, 40, 40) && s.overflow && !s.capture);
    assert(fcm_region(&s, id + 1, 10, 10, 40, 40) == (FCM_PRESS | FCM_HIT));
    fcm_end(&s);
    id[FCM_STAGE_ID_MAX] = 'b';
    assert(fcm_begin(&s, f, (FcmInput){0}));
    assert(!fcm_region(&s, id + 1, 10, 10, 40, 40));
    fcm_end(&s);
}

#ifdef FCM_CANVAS_LOGICAL_HEIGHT
static void inspect(uint16_t width, uint16_t height, int16_t x, uint16_t y, int px, int py)
{
    memset(pixels, 0, sizeof pixels);
    FcmStage s = {.inspecting = true};
    FcmFrame f = {pixels, (size_t)width * height, width, width, height, false};
    assert(fcm_begin(&s, f, (FcmInput){.touch = {x, y, true}}));
    fcm_clip(&s.canvas, 0, 0, 1, 1);
    fcm_reset_clip(&s.canvas);
    fcm_box(&s.canvas, x, y, 24, 24, 0, 0xffffff, 0xffffff, 1);
    assert(pixels[py * width + px] == 0xffff);
    memset(pixels, 0, sizeof pixels);
    fcm_clip(&s.canvas, 0, 0, 1, 1);
    assert(!fcm_region(&s, "Selected", x, y, 24, 24));
    fcm_end(&s);
    assert(s.selected == 1 && pixels[py * width + px] != 0);
    assert(!s.canvas.left && !s.canvas.top && s.canvas.right == width && s.canvas.bottom == height);
}
#endif

int main(void)
{
    /* Distinct IDs that collided in the old 32-bit region table. */
    dispatch("costarring", "liquid");
    dispatch("liquid", "costarring");
    name_limits();
#ifdef FCM_CANVAS_LOGICAL_HEIGHT
    inspect(1200, 480, -100, 20, 112, 32);
    inspect(400, 240, 600, 360, 306, 186);
#endif
    puts("PASS: stage capture, reuse, drag, release and Inspect");
    return 0;
}
