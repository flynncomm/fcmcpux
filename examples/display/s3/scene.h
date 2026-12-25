#ifndef FCM_S3_SCENE_H
#define FCM_S3_SCENE_H

#include "fcmcpux_display.h"

/* A 368 x 448 frame would take 329,728 bytes. Reuse one strip of SRAM
 * after each synchronous present. The panel retains the other six. */
enum { S3_WIDTH = 368, S3_HEIGHT = 448, S3_ROWS = 64, S3_WORDS = S3_WIDTH * S3_ROWS };
#define S3_IDLE_CHECK 0x717ca870u /* Start at 0; multiply by 33 and add each RGB565 word. */

/* FT3168 and CST820 both expose count, X and Y starting at register 2.
 * Ignore the event and contact ID bits in the two high bytes. */
static inline bool s3_touch(const uint8_t report[5], FcmTouch *touch)
{
    if (!(report[0] & 15)) {
        touch->pressed = false;
        return true;
    }
    unsigned x = (unsigned)(report[1] & 15) * 256 + report[2];
    unsigned y = (unsigned)(report[3] & 15) * 256 + report[4];
    if (x >= S3_WIDTH || y >= S3_HEIGHT) return false;
    *touch = (FcmTouch){(uint16_t)x, (uint16_t)y, true};
    return true;
}

enum { S3_RADIUS = 6 };

static inline bool s3_marker(unsigned top, FcmTouch t)
{
    return t.pressed && (unsigned)t.y + S3_RADIUS >= top && t.y < top + S3_ROWS + S3_RADIUS;
}

static inline bool s3_dirty(unsigned top, FcmTouch old, FcmTouch next)
{
    if (old.pressed == next.pressed && (!next.pressed || (old.x == next.x && old.y == next.y)))
        return false;
    return top == S3_HEIGHT - S3_ROWS || s3_marker(top, old) || s3_marker(top, next);
}

static inline void s3_digits(char *s, unsigned value)
{
    s[0] = (char)('0' + value / 100);
    s[1] = (char)('0' + value / 10 % 10);
    s[2] = (char)('0' + value % 10);
}

static inline bool s3_band(FcmDisplay *panel, unsigned top, FcmTouch t)
{
    const uint16_t paper = 0x0863, mint = 0x67b9, grid = 0x2208;
    FcmDraw pen = fcm_display_local(panel);
    if (top >= S3_HEIGHT || top % S3_ROWS ||
        (t.pressed && (t.x >= S3_WIDTH || t.y >= S3_HEIGHT)) ||
        !fcm_draw_fill(pen, 0, 0, S3_WIDTH, S3_ROWS, paper)) return false;
    switch (top) {
    case 0:
        if (!fcm_draw_text(pen, 28, 24, 5, 0xffff, "FCMCPUx") ||
            !fcm_draw_fill(pen, 286, 24, 54, 35, mint) ||
            !fcm_draw_text(pen, 296, 31, 3, paper, "S3")) return false;
        break;
    case 64:
        if (!fcm_draw_text(pen, 28, 14, 2, mint, "368 x 448   /   RGB565") ||
            !fcm_draw_fill(pen, 28, 48, 312, 2, grid)) return false;
        break;
    case 128:
        if (!fcm_draw_fill(pen, 28, 0, 100, 48, 0xf800) ||
            !fcm_draw_fill(pen, 134, 0, 100, 48, 0x07e0) ||
            !fcm_draw_fill(pen, 240, 0, 100, 48, 0x001f) ||
            !fcm_draw_text(pen, 71, 14, 3, 0xffff, "R") ||
            !fcm_draw_text(pen, 177, 14, 3, paper, "G") ||
            !fcm_draw_text(pen, 283, 14, 3, 0xffff, "B")) return false;
        break;
    case S3_HEIGHT - S3_ROWS: {
        char value[] = "X:000    Y:000";
        s3_digits(value + 2, t.x);
        s3_digits(value + 11, t.y);
        if (!fcm_draw_text(pen, 59, 14, 3, mint, t.pressed ? value : "Touch anywhere"))
            return false;
        break;
    }
    default:
        for (uint16_t x = 39; x < 340; x += 32)
            for (uint16_t y = 15; y < S3_ROWS; y += 32)
                if (!fcm_draw_fill(pen, x, y, 3, 3, grid)) return false;
        if (top == 256 && (!fcm_draw_fill(pen, 168, 31, 33, 3, mint) ||
                           !fcm_draw_fill(pen, 183, 16, 3, 33, mint))) return false;
        break;
    }
    /* Clip the contact to both panel edges and strip boundaries. */
    if (s3_marker(top, t)) {
        unsigned x = t.x > S3_RADIUS ? (unsigned)t.x - S3_RADIUS : 0;
        unsigned y = t.y > top + S3_RADIUS ? t.y - top - S3_RADIUS : 0;
        unsigned right = t.x + S3_RADIUS + 1u, bottom = t.y + S3_RADIUS + 1u - top;
        if (right > S3_WIDTH) right = S3_WIDTH;
        if (bottom > S3_ROWS) bottom = S3_ROWS;
        if (!fcm_draw_fill(pen, (uint16_t)x, (uint16_t)y, (uint16_t)(right - x),
                           (uint16_t)(bottom - y), 0xfda7)) return false;
    }
    return fcm_draw_present(pen);
}

#endif
