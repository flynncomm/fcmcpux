#include "panel.h"
#include <math.h>
#include <string.h>

static FcmDisplay back_buffer(Panel *p, unsigned mode)
{
    return (FcmDisplay){
        .frame = {p->pixels[1 - p->front], WIDTH * HEIGHT, WIDTH, WIDTH, HEIGHT, false},
        .inputs = mode
    };
}

/* A small, interactive signal plot. Draw hairlines and labels with FCMCPUx,
 * then use the local RGB565 surface directly for the two continuous traces. */
static bool plot(FcmDisplay *panel, FcmTouch t)
{
    const uint16_t mint = 0x67b9, amber = 0xfd88, dim = 0x967a;
    FcmDraw d = fcm_display_local(panel);
    if (!fcm_draw_fill(d, 0, 0, WIDTH, HEIGHT, 0x08c4) ||
        !fcm_draw_fill(d, 36, 47, 23, 5, mint) ||
        !fcm_draw_text(d, 72, 42, 2, mint, "SINE") ||
        !fcm_draw_fill(d, 155, 47, 23, 5, amber) ||
        !fcm_draw_text(d, 191, 42, 2, amber, "TRIANGLE") ||
        !fcm_draw_text(d, 658, 42, 2, dim, "800 x 480")) return false;
    for (unsigned i = 0; i <= 26; ++i)
        if (!fcm_draw_fill(d, (uint16_t)(36 + i * 28), 76, 1, 329, i % 2 ? 0x1105 : 0x1967)) return false;
    for (unsigned j = 0; j <= 16; ++j)
        if (!fcm_draw_fill(d, 36, (uint16_t)(80 + j * 20), 729, 1, j % 2 ? 0x1105 : 0x1967)) return false;
    for (uint16_t x = 36; x <= 764; x += 8)
        if (!fcm_draw_fill(d, x, 238, 1, 5, 0x4b0e)) return false;
    for (uint16_t y = 80; y <= 400; y += 8)
        if (!fcm_draw_fill(d, 398, y, 5, 1, 0x4b0e)) return false;

    float cycles = 1.25f + 2.5f * t.x / (float)WIDTH;
    float amplitude = 40 + 104.0f * (HEIGHT - t.y) / (float)HEIGHT;
    uint16_t *pixels = panel->frame.pixels;
    for (int x = 36; x <= 764; ++x) {
        float u = (float)(x - 36) * cycles / 728;
        float wave = sinf(6.2831853f * u);
        float triangle = 4 * fabsf(u - floorf(u + .5f)) - 1;
        int a = 240 - (int)(wave * amplitude), b = 240 - (int)(triangle * 112);
        for (int dy = -5; dy <= 5; ++dy) {
            int radius = dy < 0 ? -dy : dy;
            pixels[(b + dy) * WIDTH + x] = radius <= 1 ? amber : radius == 2 ? 0xa410 : 0x39c6;
            pixels[(a + dy) * WIDTH + x] = radius <= 1 ? mint : radius == 2 ? 0x2532 : 0x11e8;
        }
    }
    return fcm_draw_text(d, 36, 436, 2, dim, "X / FREQUENCY") &&
           fcm_draw_text(d, 610, 436, 2, dim, "Y / AMPLITUDE") &&
           (!t.pressed || target(d, t)) && fcm_draw_present(d);
}

bool panel_demo(Panel *p, unsigned mode, FcmTouch t)
{
    if (mode > 3 || t.x >= WIDTH || t.y >= HEIGHT) return false;
    FcmDisplay panel = back_buffer(p, mode);
    if (mode & FCM_DISPLAY_CAPTURE) {
        color_bars(p->video);
        if (!fcm_display_capture(&panel, p->video, VIDEO_BYTES, VIDEO_W, VIDEO_H, VIDEO_W))
            return false;
    }
    if (mode & FCM_DISPLAY_REMOTE) {
        if (!commands((FcmDraw){fcm_display_receive, &panel}, mode & FCM_DISPLAY_CAPTURE, t))
            return false;
    } else if (mode == FCM_DISPLAY_LOCAL) {
        if (!plot(&panel, t)) return false;
    } else if (!fcm_draw_present(fcm_display_local(&panel))) return false;
    p->front = 1 - p->front;
    return true;
}

bool panel_receive(Panel *p, const uint8_t *data, size_t bytes)
{
    if (!data || bytes < HEADER_BYTES || record_bytes(data) != bytes) return false;
    FcmDisplay panel = back_buffer(p, data[3]);
    size_t offset = HEADER_BYTES;
    if (panel.inputs & FCM_DISPLAY_CAPTURE) {
        if (!fcm_display_capture(&panel, data + offset, VIDEO_BYTES, VIDEO_W, VIDEO_H, VIDEO_W))
            return false;
        offset += VIDEO_BYTES;
    } else {
        memcpy(panel.frame.pixels, p->pixels[p->front], sizeof p->pixels[0]);
    }
    /* Never expose half a batch, even after a valid draw and a bad CRC. */
    for (; offset < bytes; offset += FCM_DISPLAY_PACKET) {
        bool present = data[offset + 3] == 5;
        if (present != (offset + FCM_DISPLAY_PACKET == bytes) ||
            !fcm_display_receive(data + offset, FCM_DISPLAY_PACKET, &panel)) return false;
    }
    if (!(panel.inputs & FCM_DISPLAY_REMOTE) && !fcm_draw_present(fcm_display_local(&panel)))
        return false;
    p->front = 1 - p->front;
    return true;
}
