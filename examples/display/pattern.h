#ifndef FCM_DISPLAY_PATTERN_H
#define FCM_DISPLAY_PATTERN_H

#include "fcmcpux_display.h"

enum { WIDTH = 800, HEIGHT = 480, VIDEO_W = 400, VIDEO_H = 240 };

/* The first SPI exchange updates the touch snapshot used in this scene. */
static inline bool remote_scene(FcmDraw pen, const FcmTouch *touch)
{
    const uint16_t ink = 0x977c, paper = 0x08c4, gold = 0xfda7;
    if (!fcm_draw_fill(pen, 0, 0, WIDTH, HEIGHT, paper) ||
        !fcm_draw_fill(pen, 40, 40, 720, 4, ink) ||
        !fcm_draw_text(pen, 40, 76, 5, ink, "FCMCPUx / SPI") ||
        !fcm_draw_text(pen, 40, 148, 3, 0xffff, "M7 commands   >   P4 graphics") ||
        !fcm_draw_fill(pen, 40, 218, 720, 202, 0x1167) ||
        !fcm_draw_text(pen, 66, 244, 3, ink, "TOUCH RETURN") ||
        !fcm_draw_text(pen, 66, 328, 5, gold, touch->pressed ? "PRESSED" : "Touch the panel"))
        return false;
    if (touch->pressed && touch->x < WIDTH && touch->y < HEIGHT) {
        uint16_t x = touch->x > WIDTH - 10 ? WIDTH - 10 : touch->x;
        uint16_t y = touch->y > HEIGHT - 10 ? HEIGHT - 10 : touch->y;
        if (!fcm_draw_fill(pen, x, y, 10, 10, gold)) return false;
    }
    return fcm_draw_present(pen);
}

/* Byte-exact reference for checking data-line order, alignment and scaling. */
static inline void color_bars(uint8_t *frame)
{
    static const uint8_t bars[] = {0xff, 0xfc, 0x1f, 0x1c, 0xe3, 0xe0, 0x03, 0};
    for (unsigned y = 0; y < VIDEO_H; ++y)
        for (unsigned x = 0; x < VIDEO_W; ++x)
            frame[y * VIDEO_W + x] = y < 200 ? bars[x / 50] : (uint8_t)(x * 256 / VIDEO_W);
}

static inline bool capture_label(FcmDraw pen)
{
    return fcm_draw_fill(pen, 40, 42, 434, 70, 0x08c4) &&
           fcm_draw_text(pen, 60, 62, 4, 0xffff, "RGB332 / 400x240");
}

#endif
