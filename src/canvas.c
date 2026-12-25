#include "fcmcpux_canvas.h"
#include <math.h>

const FcmTheme *fcm_theme(unsigned index)
{
    static const FcmTheme themes[FCM_THEME_COUNT] = {
        {"Tron",      0x030b18,0x0c243a,0xe9f8ff,0x8faac3,0x4af5ef,0x368bff,0xffb559},
        {"Phosphor",  0x03120e,0x143428,0xe0ffdc,0x88b69a,0x77ff99,0x13ae94,0xe9ff63},
        {"Apollo",    0x130d0a,0x34231c,0xfff2db,0xcaab93,0xffbc58,0xfc633f,0x9ceadf},
        {"Obsidian",  0x0b0918,0x251f3e,0xfaf5ff,0xada7ce,0xc5acff,0x7764fe,0xff819f},
        {"Blueprint", 0x042450,0x103c73,0xf8fcff,0xabcaf0,0xf2f8ff,0x41b2ff,0xffdf77}
    };
    return &themes[index < FCM_THEME_COUNT ? index : 0];
}

bool fcm_canvas(FcmCanvas *c, FcmFrame f)
{
    size_t cols = f.clockwise ? f.height : f.width, rows = f.clockwise ? f.width : f.height;
    if (!c || !f.pixels || !cols || !rows || f.stride < cols || f.capacity < cols ||
        f.capacity > SIZE_MAX / sizeof(uint16_t) || rows - 1 > (f.capacity - cols) / f.stride)
        return false;
    *c = (FcmCanvas){.frame = f, .right = f.width, .bottom = f.height};
    return true;
}

static int clamp(int64_t v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : (int)v;
}

void fcm_clip(FcmCanvas *c, int x, int y, int w, int h)
{
    c->left = clamp(x, 0, c->frame.width);
    c->top = clamp(y, 0, c->frame.height);
    c->right = clamp((int64_t)x + w, c->left, c->frame.width);
    c->bottom = clamp((int64_t)y + h, c->top, c->frame.height);
}

uint16_t fcm_rgb565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xf800u) | ((rgb >> 5) & 0x7e0u) | ((rgb >> 3) & 31u));
}

static unsigned alpha(float a)
{
    return !(a > 0) ? 0 : a >= 1 ? 256 : (unsigned)(a * 256 + .5f);
}

uint32_t fcm_mix(uint32_t a, uint32_t b, float fraction)
{
    unsigned n = alpha(fraction), m = 256 - n;
    uint32_t rb = (a & 0xff00ff) * m + (b & 0xff00ff) * n + 0x800080;
    uint32_t g = (a & 0xff00) * m + (b & 0xff00) * n + 0x8000;
    return ((rb >> 8) & 0xff00ff) | ((g >> 8) & 0xff00);
}

/* Blend directly in separated 5:6:5 lanes. Both coordinates are clipped. */
static inline void plot(FcmCanvas *c, int x, int y, uint16_t ink, unsigned a)
{
    if (!a) return;
    FcmFrame *f = &c->frame;
    uint16_t *p = f->pixels + (f->clockwise ? (size_t)x * f->stride + (f->height - 1 - y)
                                             : (size_t)y * f->stride + x);
    if (a == 256) {
        *p = ink;
    } else {
        unsigned m = 256 - a;
        unsigned r = (*p & 0xf800u) * m + (ink & 0xf800u) * a + 0x40000u;
        unsigned b = (*p & 31u) * m + (ink & 31u) * a + 128u;
        unsigned g = (*p & 0x7e0u) * m + (ink & 0x7e0u) * a + 0x1000u;
        *p = (uint16_t)(((r >> 8) & 0xf800) | ((g >> 8) & 0x7e0) | (b >> 8));
    }
}

void fcm_dot(FcmCanvas *c, int x, int y, uint32_t ink, float opacity)
{
    ++c->calls;
    if (x >= c->left && x < c->right && y >= c->top && y < c->bottom)
        plot(c, x, y, fcm_rgb565(ink), alpha(opacity));
}

/* Ordered dithering keeps long, low-contrast gradients from visibly banding
 * in 5:6:5. Compute only four swatches per logical scanline. */
static uint16_t shade(uint32_t rgb, int x, int y)
{
    static const uint8_t bayer[] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    unsigned threshold = 8u + 16u*bayer[4*(y&3)+(x&3)];
    unsigned r = (((rgb>>16)&255)*31 + threshold)/255;
    unsigned g = (((rgb>>8)&255)*63 + threshold)/255;
    unsigned b = ((rgb&255)*31 + threshold)/255;
    return (uint16_t)((r<<11) | (g<<5) | b);
}

void fcm_box(FcmCanvas *c, int x, int y, int w, int h, int r,
             uint32_t top, uint32_t bottom, float opacity)
{
    if (w < 1 || h < 1 || !(opacity > 0)) return;
    ++c->calls;
    int x0 = clamp(x, c->left, c->right), x1 = clamp((int64_t)x + w, x0, c->right);
    int y0 = clamp(y, c->top, c->bottom), y1 = clamp((int64_t)y + h, y0, c->bottom);
    r = clamp(r, 0, (w < h ? w : h) / 2);
    unsigned a = alpha(opacity);
    for (int j = y0; j < y1; ++j) {
        int v = j - y;
        uint32_t rgb = top == bottom || h == 1 ? top : fcm_mix(top, bottom, (float)v / (float)(h - 1));
        uint16_t ink = fcm_rgb565(rgb);
        int l = x0, u = x1;
        int dy = v < r ? r - v : v >= h - r ? v - (h - r) + 1 : 0;
        if (dy) {
            float fy = (float)dy - .5f;
            float inset = (float)r - sqrtf(fmaxf(0, (float)r * (float)r - fy * fy));
            int n = clamp((int64_t)inset, 0, r);
            int64_t left = (int64_t)x + n, right = (int64_t)x + w - n - 1;
            unsigned edge = alpha(opacity * (1 - (inset - (float)n)));
            if (left >= x0 && left < x1) plot(c, (int)left, j, ink, edge);
            if (right >= x0 && right < x1 && right > left) plot(c, (int)right, j, ink, edge);
            l = clamp(left + 1, x0, x1);
            u = clamp(right, l, x1);
        }
        if (top != bottom && v > 0 && v < h-1) {
            uint16_t shades[4];
            for (int i=0; i<4; ++i) shades[i] = shade(rgb,i,j);
            for (int i=l; i<u; ++i) plot(c,i,j,shades[i&3],a);
        } else if (a == 256 && !c->frame.clockwise) {
            uint16_t *row = c->frame.pixels + (size_t)j * c->frame.stride;
            for (int i = l; i < u; ++i) row[i] = ink;
        } else {
            for (int i = l; i < u; ++i) plot(c, i, j, ink, a);
        }
    }
}

static bool coord(float v) { return fabsf(v) <= 1048576; }

/* Scan the shorter cross-section of a round-capped line, even on a diagonal. */
void fcm_line(FcmCanvas *c, float x, float y, float x1, float y1,
              float width, uint32_t rgb, float opacity)
{
    if (!(width > 0 && opacity > 0) || !coord(width) || !coord(x) || !coord(y) ||
        !coord(x1) || !coord(y1)) return;
    ++c->calls;
    bool flip = fabsf(y1 - y) > fabsf(x1 - x);
    float u = flip ? y : x, v = flip ? x : y;
    float du = (flip ? y1 : x1) - u, dv = (flip ? x1 : y1) - v;
    float slope = du != 0 ? dv / du : 0, radius = .5f * (width + 1);
    float length2 = du * du + dv * dv;
    float inv = length2 > 1e-16f ? 1 / length2 : 0;
    int lo = flip ? c->top : c->left, hi = flip ? c->bottom : c->right;
    int start = clamp((int)(u + fminf(du, 0) - radius), lo, hi);
    int end = clamp((int)(u + fmaxf(du, 0) + radius) + 1, start, hi);
    lo = flip ? c->left : c->top;
    hi = flip ? c->right : c->bottom;
    uint16_t ink = fcm_rgb565(rgb);
    float pad = radius * sqrtf(1 + slope * slope);
    for (int i = start; i < end; ++i) {
        float a = (float)i - u, mid = v + a * slope;
        int first = clamp((int)(mid - pad), lo, hi);
        int last = clamp((int)(mid + pad) + 1, first, hi);
        for (int j = first; j < last; ++j) {
            float b = (float)j - v, t = fminf(1, fmaxf(0, (a * du + b * dv) * inv));
            float dx = a - t * du, dy = b - t * dv;
            float cover = radius - sqrtf(dx * dx + dy * dy);
            if (cover > 0) plot(c, flip ? j : i, flip ? i : j, ink, alpha(fminf(1, cover) * opacity));
        }
    }
}

void fcm_circle(FcmCanvas *c, float x, float y, float r, float w, uint32_t rgb, float opacity)
{
    if (!(r > 0 && w > 0 && opacity > 0) || !coord(x) || !coord(y) || !coord(r)) return;
    ++c->calls;
    uint16_t ink = fcm_rgb565(rgb);
    bool solid = w >= 2 * r;
    float outer = r + .5f + (solid ? 0 : w * .5f), inner = solid ? -1 : r - .5f - w * .5f;
    int y0 = clamp((int)(y - outer), c->top, c->bottom);
    int y1 = clamp((int)(y + outer) + 1, y0, c->bottom);
    for (int j = y0; j < y1; ++j) {
        float dy = (float)j - y, d = dy * dy;
        float a = sqrtf(fmaxf(0, outer * outer - d));
        float b = inner > 0 ? sqrtf(fmaxf(0, inner * inner - d)) : 0;
        int first = clamp((int)(x - a), c->left, c->right);
        int last = clamp((int)(x + a) + 1, first, c->right);
        for (int i = first; i < last; ++i) {
            if (b > 2 && i > (int)(x - b) && i < (int)(x + b)) i = (int)(x + b);
            if (i >= last) break;
            float dx = (float)i - x, dist = sqrtf(dx * dx + d);
            plot(c, i, j, ink, alpha(opacity * fminf(1, fminf(outer - dist, dist - inner))));
        }
    }
}

void fcm_arc(FcmCanvas *c, float x, float y, float r, float start, float sweep,
             float width, uint32_t rgb, float opacity)
{
    if (!coord(r) || !coord(start) || !coord(sweep) || sweep == 0 || r <= 0) return;
    int n = (int)fminf(2048, fabsf(sweep) * sqrtf(r) * 1.5f) + 1;
    float px = x + r * cosf(start), py = y + r * sinf(start);
    for (int i = 1; i <= n; ++i) {
        float a = start + sweep * (float)i / (float)n;
        float u = x + r * cosf(a), v = y + r * sinf(a);
        fcm_line(c, px, py, u, v, width, rgb, opacity);
        px = u;
        py = v;
    }
}

float fcm_spring(FcmSpring *s, float target, float response, float seconds)
{
    if (!(seconds > 0 && response > 0 && isfinite(target))) return s->value;
    float k = response * seconds;
    if (k > 25) {
        *s = (FcmSpring){target, 0};
    } else {
        float distance = s->value - target, decay = expf(-k);
        float impulse = s->velocity + response * distance;
        s->value = target + (distance + impulse * seconds) * decay;
        s->velocity = (s->velocity - impulse * k) * decay;
    }
    return s->value;
}

/* Original single-stroke alphabet, on a 7 by 11 grid. Each pair is X,Y;
 * ':' is row 10. Spaces lift the pen. */
static const char *const strokes[96] = {
    ['!'-32]="3036 393:", ['%'-32]="600: 0010110100 59696:5:59",
    ['+'-32]="053565 3238", ['-'-32]="0565", ['.'-32]="393:", ['/'-32]="600:",
    ['0'-32]="01105061695:1:0901", ['1'-32]="02303: 1:5:",
    ['2'-32]="02011050616455090:6:", ['3'-32]="005061645515 5566695:1:09",
    ['4'-32]="505: 50070767", ['5'-32]="6000045465695:1:09",
    ['6'-32]="60501001091:5:69665505", ['7'-32]="00602:",
    ['8'-32]="10105061645515040110 1506091:5:696655", ['9'-32]="1:5:6961501001041565",
    [':'-32]="3233 3738", ['<'-32]="510559", ['='-32]="0464 0666", ['>'-32]="116519",
    ['?'-32]="0110506163543536 393:", ['A'-32]="0:011050616: 0666",
    ['B'-32]="0:005061645505 5566695:0:", ['C'-32]="61501001091:5:69",
    ['D'-32]="0:004062684:0:", ['E'-32]="60000:6: 0555", ['F'-32]="0:0060 0555",
    ['G'-32]="61501001091:5:696535", ['H'-32]="000: 606: 0565", ['I'-32]="1050 303: 1:5:",
    ['J'-32]="60695:1:0908", ['K'-32]="000: 600606 246:", ['L'-32]="000:6:",
    ['M'-32]="0:0036606:", ['N'-32]="0:006:60", ['O'-32]="01105061695:1:0901",
    ['P'-32]="0:005061645505", ['Q'-32]="01105061695:1:0901 376:",
    ['R'-32]="0:005061645505 256:", ['S'-32]="6150100104155566695:1:09",
    ['T'-32]="0060 303:", ['U'-32]="00091:5:6960", ['V'-32]="003:60",
    ['W'-32]="000:346:60", ['X'-32]="006: 600:", ['Y'-32]="003560 353:",
    ['Z'-32]="00600:6:", ['['-32]="50202:5:", [']'-32]="10404:1:", ['_'-32]="0:6:"
};

float fcm_text_width(const char *text, float h, float tracking)
{
    float width = 0;
    if (text) for (; *text; ++text) width += h * .8f + tracking;
    return width != 0 ? width - h * .2f - tracking : 0;
}

void fcm_label(FcmCanvas *c, float x, float y, float h, float stroke,
               float tracking, uint32_t ink, const char *text)
{
    if (!text || !(h > 0)) return;
    for (; *text; ++text, x += h * .8f + tracking) {
        unsigned ch = (unsigned char)*text;
        if (ch == ' ') continue;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        const char *p = ch >= 32 && ch < 128 ? strokes[ch - 32] : NULL;
        if (!p) p = strokes['?' - 32];
        bool pen = false;
        float px = 0, py = 0;
        while (*p) {
            if (*p == ' ') { ++p; pen = false; continue; }
            float u = x + h * (float)(*p++ - '0') * .1f;
            float v = y + h * (float)(*p++ - '0') * .1f;
            if (pen) fcm_line(c, px, py, u, v, stroke, ink, 1);
            px = u;
            py = v;
            pen = true;
        }
    }
}
