#include "game.h"

enum { SIDE = (WIDTH - 2 * GAME_W) / 2, BUTTON_H = HEIGHT / 4 };

unsigned game_controls(FcmTouch t)
{
    if (!t.pressed || t.x >= WIDTH || t.y >= HEIGHT) return 0;
    if (t.x < SIDE) return 1u << (t.y / BUTTON_H);
    if (t.x >= WIDTH - SIDE) return 1u << (4 + t.y / BUTTON_H);
    /* A single finger can move, turn and fire at the same time. */
    unsigned turn = t.x < 300 ? LEFT : t.x >= 500 ? RIGHT : 0;
    unsigned move = t.y < 165 ? UP : t.y >= 315 ? DOWN : 0;
    return turn | move | FIRE;
}

bool game_frame(Batch *b, const uint32_t *rgb, unsigned buttons, bool test)
{
    if (!rgb) return false;
    uint8_t *video = b->bytes + HEADER_BYTES;
    /* Preserve 4:3 display aspect with 320 samples and 240 scanlines.
     * The physical panel expands both axes by two. */
    memset(video, 0, VIDEO_BYTES);
    for (int y = 0; y < VIDEO_H; ++y) {
        const uint32_t *src = rgb + y * GAME_H / VIDEO_H * GAME_W;
        uint8_t *row = video + y * VIDEO_W + SIDE / 2;
        for (int x = 0; x < GAME_W; ++x) {
            uint32_t c = src[x];
            row[x] = (uint8_t)(((c >> 16) & 0xe0) | ((c >> 11) & 0x1c) | ((c >> 6) & 3));
        }
    }
    b->used = HEADER_BYTES + VIDEO_BYTES;
    FcmDraw d = {append_command, b};
    if (test && (!fcm_draw_fill(d, 136, 186, 528, 108, 0x08c4) ||
                 !fcm_draw_text(d, 220, 208, 3, 0xffff, "USB / CONTROL TEST") ||
                 !fcm_draw_text(d, 190, 255, 2, 0x67b9, "DRAG TO STEER + FIRE / TAP THE KEYS"))) return false;
    static const char *const labels[] = {"UP", "LEFT", "RIGHT", "DOWN", "MENU", "OK", "USE", "FIRE"};
    for (int i = 0; i < GAME_KEYS; ++i) {
        uint16_t x = i < 4 ? 0 : WIDTH - SIDE, y = (uint16_t)(i % 4 * BUTTON_H);
        uint16_t accent = i == 7 ? 0xfda9 : 0x67b9;
        bool down = (buttons & (1u << i)) != 0;
        uint16_t text = (uint16_t)(x + SIDE / 2 - 6 * strlen(labels[i]));
        if (!fcm_draw_fill(d, x, y, SIDE, BUTTON_H, 0x08c4) ||
            !fcm_draw_fill(d, x + 4, y + 4, SIDE - 8, BUTTON_H - 8, down ? accent : 0x11a8) ||
            !fcm_draw_text(d, text, y + 52, 2, down ? 0x08c4 : accent, labels[i])) return false;
    }
    return fcm_draw_present(d) && finish_frame(b, FCM_DISPLAY_CAPTURE | FCM_DISPLAY_REMOTE);
}
