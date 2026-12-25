#ifndef FCM_ANDROID_SCENES_H
#define FCM_ANDROID_SCENES_H

#include "pattern.h"

/* One bounded TCP record per complete frame. The video bytes, if present,
 * precede the ordinary v1 command packets. The reply is one touch packet. */
enum {
    HEADER_BYTES = 8, VIDEO_BYTES = VIDEO_W * VIDEO_H, MAX_COMMANDS = 256,
    MAX_RECORD = HEADER_BYTES + VIDEO_BYTES + MAX_COMMANDS * FCM_DISPLAY_PACKET
};

static inline size_t record_bytes(const uint8_t *header)
{
    unsigned mode = header[3], count = header[4] + 256u * header[5];
    if (header[0] != 'F' || header[1] != 'D' || header[2] != 1 || !mode || mode > 3 ||
        header[6] || header[7] || count > MAX_COMMANDS ||
        ((mode & FCM_DISPLAY_REMOTE) != (count != 0))) return 0;
    return HEADER_BYTES + (mode & FCM_DISPLAY_CAPTURE ? VIDEO_BYTES : 0) +
           count * FCM_DISPLAY_PACKET;
}

static inline bool target(FcmDraw draw, FcmTouch t)
{
    uint16_t x = t.x < 18 ? 18 : t.x > WIDTH - 19 ? WIDTH - 19 : t.x;
    uint16_t y = t.y < 18 ? 18 : t.y > HEIGHT - 19 ? HEIGHT - 19 : t.y;
    uint16_t ink = t.pressed ? 0xfda7 : 0xffff;
    return fcm_draw_fill(draw, x - 18, y - 3, 37, 7, 0x0842) &&
           fcm_draw_fill(draw, x - 3, y - 18, 7, 37, 0x0842) &&
           fcm_draw_fill(draw, x - 16, y - 1, 33, 3, ink) &&
           fcm_draw_fill(draw, x - 1, y - 16, 3, 33, ink);
}

/* Use the same drawing commands for the in-app example and the host. */
static inline bool commands(FcmDraw draw, bool overlay, FcmTouch t)
{
    if (overlay) return capture_label(draw) && target(draw, t) && fcm_draw_present(draw);
    if (!fcm_draw_fill(draw, 0, 0, WIDTH, HEIGHT, 0x08c4) ||
        !fcm_draw_text(draw, 36, 40, 3, 0xffff, "REMOTE") ||
        !fcm_draw_text(draw, 582, 44, 2, 0x977c, "64 BYTE PACKETS")) return false;
    for (unsigned i = 0; i <= 6; ++i)
        if (!fcm_draw_fill(draw, 36, (uint16_t)(88 + i * 53), 728, 1, 0x2208)) return false;
    for (unsigned i = 0; i < 24; ++i) {
        uint16_t x = (uint16_t)(44 + i * 30);
        unsigned distance = x < t.x ? t.x - x : x - t.x;
        unsigned peak = distance < 210 ? (210 - distance) * (540 - t.y) / 540 : 0;
        uint16_t h = (uint16_t)(22 + (i * 43 % 73) + peak);
        if (!fcm_draw_fill(draw, x, 406 - h, 21, h, distance < 65 ? 0x67b9 : 0x2517) ||
            !fcm_draw_fill(draw, x, 395 - h, 21, 5, 0xfda7)) return false;
    }
    return fcm_draw_text(draw, 36, 436, 2, 0x977c, "01") &&
           fcm_draw_text(draw, 740, 436, 2, 0x977c, "24") &&
           (!t.pressed || target(draw, t)) && fcm_draw_present(draw);
}

#endif
