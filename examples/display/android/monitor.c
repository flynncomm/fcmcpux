#include "monitor.h"

/* Keep the 80-column terminal sharp at native resolution. Use the portable
 * font for text and draw the box lines and 2 x 4 dot graphs procedurally. */
static void symbol(uint16_t *dst, uint32_t ch, uint16_t ink, const uint16_t *font)
{
    if (ch == ' ' || !ch) return;
    if (ch == 0xb9 || ch == 0xb2) ch = ch == 0xb9 ? '1' : '2';
    int lines = 0;
    switch (ch) {
    case 0x2500: lines = 3; break;
    case 0x2502: lines = 12; break;
    case 0x250c: case 0x256d: lines = 10; break;
    case 0x2510: case 0x256e: lines = 9; break;
    case 0x2514: case 0x2570: lines = 6; break;
    case 0x2518: case 0x256f: lines = 5; break;
    case 0x251c: lines = 14; break;
    case 0x2524: lines = 13; break;
    case 0x252c: lines = 11; break;
    case 0x2534: lines = 7; break;
    case 0x253c: lines = 15; break;
    }
    if (lines) {
        for (int x = lines & 1 ? 0 : 4; x < (lines & 2 ? 10 : 6); ++x)
            dst[9 * WIDTH + x] = dst[10 * WIDTH + x] = ink;
        for (int y = lines & 4 ? 0 : 9; y < (lines & 8 ? 20 : 11); ++y)
            dst[y * WIDTH + 4] = dst[y * WIDTH + 5] = ink;
    } else if (ch >= 0x2800 && ch <= 0x28ff) {
        static const int bits[] = {0, 3, 1, 4, 2, 5, 6, 7};
        for (int i = 0; i < 8; ++i)
            if (ch & (1u << bits[i]))
                for (int y = 0; y < 4; ++y)
                    for (int x = 0; x < 4; ++x)
                        dst[((i / 2) * 5 + y) * WIDTH + (i % 2) * 5 + x] = ink;
    } else if (ch == 0x25a0 || (ch >= 0x2581 && ch <= 0x2588)) {
        int top = ch == 0x25a0 ? 5 : 20 - (int)(ch - 0x2580) * 20 / 8;
        for (int y = top; y < (ch == 0x25a0 ? 15 : 20); ++y)
            for (int x = 0; x < 9; ++x) dst[y * WIDTH + x] = ink;
    } else {
        if (ch == 0x25b2) ch = '^';
        if (ch == 0x25bc) ch = 'v';
        if (ch < 32 || ch > 126) ch = '?';
        font += (ch - 32) * 6;
        for (int y = 0; y < 14; ++y)
            for (int x = 0; x < 9; ++x)
                if (font[(y / 2) * 570 + x / 2]) dst[(y + 3) * WIDTH + x] = ink;
    }
}

bool monitor_receive(Panel *p, const uint8_t *data, size_t bytes, bool hold)
{
    if (!data || bytes != MONITOR_BYTES || !monitor_header(data)) return false;
    if (hold) return true;
    _Static_assert(COLS * 10 == WIDTH && ROWS * 20 == HEIGHT, "fixed monitor dimensions");
    uint16_t font[570 * 8] = {0};
    FcmDisplay atlas = {.frame = {font, 570 * 8, 570, 570, 8, false}};
    for (uint16_t i = 0; i < 95; ++i) {
        char glyph[] = {(char)(32 + i), 0};
        if (!fcm_draw_text(fcm_display_local(&atlas), (uint16_t)(i * 6), 0, 1, 1, glyph)) return false;
    }
    const uint8_t *s = data + HEADER_BYTES;
    uint16_t *pixels = p->pixels[1 - p->front];
    for (int row = 0; row < ROWS; ++row) {
        for (int col = 0; col < COLS; ++col, s += 8) {
            uint16_t *dst = pixels + row * 20 * WIDTH + col * 10;
            uint32_t ch = s[0] | ((uint32_t)s[1] << 8) | ((uint32_t)s[2] << 16) | ((uint32_t)s[3] << 24);
            uint16_t ink = (uint16_t)(s[4] | s[5] << 8), paper = (uint16_t)(s[6] | s[7] << 8);
            for (int y = 0; y < 20; ++y)
                for (int x = 0; x < 10; ++x) dst[y * WIDTH + x] = paper;
            symbol(dst, ch, ink, font);
        }
    }
    p->front = 1 - p->front;
    return true;
}
