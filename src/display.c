#include "fcmcpux_display.h"

/* One CS assertion per packet. Never send a C struct or assume alignment. */
enum { FILL = 1, PIXELS, TEXT, TERMINAL, PRESENT, TOUCH };
enum { BODY = 14, CHECK = BODY + FCM_DISPLAY_PAYLOAD };
_Static_assert(CHECK + 2 == FCM_DISPLAY_PACKET, "packet layout");

static void put(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static uint16_t get(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

/* CRC-16/IBM-3740, including the zero padding. */
static uint16_t checksum(const uint8_t *p)
{
    uint32_t crc = 0xffff;
    for (unsigned i = 0; i < CHECK; ++i) {
        crc ^= (uint32_t)p[i] << 8;
        for (unsigned j = 0; j < 8; ++j)
            crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021u : 0u);
    }
    return (uint16_t)crc;
}

static bool valid(const uint8_t *p, size_t bytes)
{
    return p && bytes == FCM_DISPLAY_PACKET && p[0] == 'F' && p[1] == 'C' &&
           p[2] == 1 && get(p + CHECK) == checksum(p);
}

static bool zero_tail(const uint8_t *p, size_t start)
{
    for (size_t i = start; i < CHECK; ++i)
        if (p[i]) return false;
    return true;
}

static void header(uint8_t *p, uint8_t op, uint16_t x, uint16_t y,
                   uint16_t w, uint16_t h, uint16_t color)
{
    p[0] = 'F';
    p[1] = 'C';
    p[2] = 1;
    p[3] = op;
    put(p + 4, x);
    put(p + 6, y);
    put(p + 8, w);
    put(p + 10, h);
    put(p + 12, color);
    for (unsigned i = BODY; i < CHECK; ++i) p[i] = 0;
}

static bool submit(FcmDraw draw, uint8_t *p)
{
    put(p + CHECK, checksum(p));
    return draw.send && draw.send(p, FCM_DISPLAY_PACKET, draw.user);
}

bool fcm_draw_fill(FcmDraw draw, uint16_t x, uint16_t y, uint16_t width,
                   uint16_t height, uint16_t rgb565)
{
    uint8_t p[FCM_DISPLAY_PACKET];
    header(p, FILL, x, y, width, height, rgb565);
    return width && height && submit(draw, p);
}

bool fcm_draw_pixels(FcmDraw draw, uint16_t x, uint16_t y,
                     const uint16_t *pixels, size_t count)
{
    if (!pixels || !count || count > FCM_DISPLAY_PAYLOAD / 2) return false;
    uint8_t p[FCM_DISPLAY_PACKET];
    header(p, PIXELS, x, y, (uint16_t)count, 1, 0);
    for (size_t i = 0; i < count; ++i) put(p + BODY + i * 2, pixels[i]);
    return submit(draw, p);
}

static bool printable(uint8_t ch)
{
    return ch >= ' ' && ch <= '~';
}

bool fcm_draw_text(FcmDraw draw, uint16_t x, uint16_t y, uint16_t scale,
                   uint16_t rgb565, const char *text)
{
    if (!text || !scale || !*text) return false;
    uint8_t p[FCM_DISPLAY_PACKET];
    header(p, TEXT, x, y, 0, scale, rgb565);
    uint16_t n = 0;
    while (text[n]) {
        if (n == FCM_DISPLAY_PAYLOAD || !printable((uint8_t)text[n])) return false;
        p[BODY + n] = (uint8_t)text[n];
        ++n;
    }
    put(p + 8, n);
    return submit(draw, p);
}

bool fcm_draw_terminal(FcmDraw draw, const uint8_t *bytes, size_t count)
{
    if (!bytes || !count || count > FCM_DISPLAY_PAYLOAD) return false;
    uint8_t p[FCM_DISPLAY_PACKET];
    header(p, TERMINAL, 0, 0, (uint16_t)count, 0, 0);
    for (size_t i = 0; i < count; ++i) p[BODY + i] = bytes[i];
    return submit(draw, p);
}

bool fcm_draw_present(FcmDraw draw)
{
    uint8_t p[FCM_DISPLAY_PACKET];
    header(p, PRESENT, 0, 0, 0, 0, 0);
    return submit(draw, p);
}

bool fcm_touch_encode(uint8_t *p, size_t bytes, FcmTouch touch)
{
    if (!p || bytes != FCM_DISPLAY_PACKET) return false;
    header(p, TOUCH, touch.x, touch.y, touch.pressed, 0, 0);
    put(p + CHECK, checksum(p));
    return true;
}

bool fcm_touch_decode(const uint8_t *p, size_t bytes, FcmTouch *touch)
{
    if (!touch || !valid(p, bytes) || p[3] != TOUCH || get(p + 8) > 1 ||
        !zero_tail(p, 10)) return false;
    *touch = (FcmTouch){get(p + 4), get(p + 6), get(p + 8) != 0};
    return true;
}

/* Check the last active row without overflowing size_t, including on MCUs. */
static bool fits(size_t width, size_t height, size_t stride, size_t capacity)
{
    return width && height && stride >= width && capacity >= width &&
           height - 1 <= (capacity - width) / stride;
}

static bool writable(const FcmFrame *f)
{
    return f->pixels && f->capacity <= SIZE_MAX / sizeof(*f->pixels) &&
           fits(f->clockwise ? f->height : f->width, f->clockwise ? f->width : f->height,
                f->stride, f->capacity);
}

static void pixel(const FcmFrame *f, size_t x, size_t y, uint16_t color)
{
    size_t index = f->clockwise ? x * f->stride + (f->height - 1 - y) : y * f->stride + x;
    f->pixels[index] = color;
}

static void fill(const FcmFrame *f, size_t x, size_t y, size_t w, size_t h, uint16_t color)
{
    size_t first = f->clockwise ? x * f->stride + (f->height - y - h) : y * f->stride + x;
    size_t rows = f->clockwise ? w : h, columns = f->clockwise ? h : w;
    for (size_t j = 0; j < rows; ++j) {
        uint16_t *row = f->pixels + first + j * f->stride;
        for (size_t i = 0; i < columns; ++i) row[i] = color;
    }
}

/* FCMCPUx 5x7 glyphs, seven rows per character, high bit of each five-bit
 * row at the left. The last column and row of each cell are spacing. */
static const uint8_t glyph[95][7] = {
    {0}, {4,4,4,4,4,0,4}, {10,10,10}, {10,31,10,10,10,31,10},
    {4,15,20,14,5,30,4}, {25,26,2,4,8,11,19}, {12,18,20,8,21,18,13}, {4,4,8},
    {2,4,8,8,8,4,2}, {8,4,2,2,2,4,8}, {0,21,14,31,14,21}, {0,4,4,31,4,4},
    {0,0,0,0,0,4,8}, {0,0,0,31}, {0,0,0,0,0,0,4}, {1,2,2,4,8,8,16},
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30}, {6,8,16,30,17,17,14}, {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14}, {14,17,17,15,1,2,12}, {0,0,4,0,0,4}, {0,0,4,0,0,4,8},
    {1,2,4,8,4,2,1}, {0,0,31,0,31}, {16,8,4,2,4,8,16}, {14,17,1,2,4,0,4},
    {14,17,23,21,23,16,14}, {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {15,16,16,16,16,16,15},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16}, {15,16,16,23,17,17,15},
    {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14}, {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17},
    {16,16,16,16,16,16,31}, {17,27,21,21,17,17,17}, {17,25,25,21,19,19,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17}, {15,16,16,14,1,1,30},
    {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14}, {17,17,17,17,10,10,4}, {17,17,17,21,21,27,17},
    {17,17,10,4,10,17,17}, {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31}, {14,8,8,8,8,8,14},
    {16,8,8,4,2,2,1}, {14,2,2,2,2,2,14}, {4,10,17}, {0,0,0,0,0,0,31},
    {8,4}, {0,0,14,1,15,17,15}, {16,16,30,17,17,17,30}, {0,0,15,16,16,16,15},
    {1,1,15,17,17,17,15}, {0,0,14,17,31,16,14}, {3,4,14,4,4,4,4}, {0,0,15,17,15,1,14},
    {16,16,30,17,17,17,17}, {4,0,12,4,4,4,14}, {2,0,6,2,2,18,12}, {16,16,18,20,24,20,18},
    {12,4,4,4,4,4,14}, {0,0,26,21,21,21,21}, {0,0,30,17,17,17,17}, {0,0,14,17,17,17,14},
    {0,0,30,17,30,16,16}, {0,0,15,17,15,1,1}, {0,0,22,25,16,16,16}, {0,0,15,16,14,1,30},
    {8,8,30,8,8,9,6}, {0,0,17,17,17,17,15}, {0,0,17,17,17,10,4}, {0,0,17,17,21,21,10},
    {0,0,17,10,4,10,17}, {0,0,17,17,15,1,14}, {0,0,31,2,4,8,31}, {3,4,4,8,4,4,3},
    {4,4,4,4,4,4,4}, {24,4,4,2,4,4,24}, {0,0,8,21,2}
};

static bool execute(const uint8_t *p, size_t bytes, void *user)
{
    FcmDisplay *d = user;
    if (!d || !valid(p, bytes) || !writable(&d->frame)) return false;
    const FcmFrame *f = &d->frame;
    uint16_t x = get(p + 4), y = get(p + 6), w = get(p + 8), h = get(p + 10);
    uint16_t color = get(p + 12);
    const uint8_t *body = p + BODY;
    switch (p[3]) {
    case FILL:
    case PIXELS:
        if (!w || !h || (uint32_t)x + w > f->width || (uint32_t)y + h > f->height)
            return false;
        if (p[3] == FILL) {
            if (!zero_tail(p, BODY)) return false;
            fill(f, x, y, w, h, color);
        } else {
            if (h != 1 || w > FCM_DISPLAY_PAYLOAD / 2 || color ||
                !zero_tail(p, BODY + 2u * w)) return false;
            for (size_t i = 0; i < w; ++i) pixel(f, x + i, y, get(body + i * 2));
        }
        return true;
    case TEXT:
        if (!w || w > FCM_DISPLAY_PAYLOAD || !h || !zero_tail(p, BODY + w) ||
            x + 6u * (uint32_t)w * h > f->width || y + 8u * (uint32_t)h > f->height)
            return false;
        for (size_t i = 0; i < w; ++i)
            if (!printable(body[i])) return false;
        for (size_t i = 0; i < w; ++i)
            for (size_t j = 0; j < 7; ++j)
                for (size_t k = 0; k < 5; ++k)
                    if (glyph[body[i] - ' '][j] & (16u >> k))
                        fill(f, x + (6 * i + k) * h, y + j * h, h, h, color);
        return true;
    case TERMINAL:
        return !x && !y && !h && !color && w && w <= FCM_DISPLAY_PAYLOAD &&
               zero_tail(p, BODY + w) && d->terminal && d->terminal(body, w, d->user);
    case PRESENT:
        return zero_tail(p, 4) && (!d->present || d->present(f, d->user));
    default:
        return false;
    }
}

FcmDraw fcm_display_local(FcmDisplay *display)
{
    return (FcmDraw){execute, display};
}

bool fcm_display_receive(const uint8_t *packet, size_t bytes, void *display)
{
    FcmDisplay *d = display;
    return d && (d->inputs & FCM_DISPLAY_REMOTE) && execute(packet, bytes, d);
}

static uint16_t expand(uint8_t c)
{
    unsigned r = c >> 5, g = (c >> 2) & 7u, b = c & 3u;
    return (uint16_t)((r << 13) | ((r >> 1) << 11) | (g << 8) | (g << 5) |
                      (b << 3) | (b << 1) | (b >> 1));
}

bool fcm_display_capture(FcmDisplay *d, const uint8_t *source, size_t bytes,
                         uint16_t width, uint16_t height, size_t stride)
{
    if (!d || !(d->inputs & FCM_DISPLAY_CAPTURE) || !writable(&d->frame) ||
        !source || !fits(width, height, stride, bytes)) return false;
    const FcmFrame *f = &d->frame;
    size_t scale = f->width / width;
    if (!scale || scale * width != f->width || (uint32_t)scale * height != f->height) return false;
    for (size_t y = 0; y < height; ++y)
        for (size_t x = 0; x < width; ++x)
            fill(f, x * scale, y * scale, scale, scale, expand(source[y * stride + x]));
    return true;
}
