/* Cache white glyph masks separately from colors and cursor state. */
#include "type.h"
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

#ifdef __APPLE__
#include "composition.h"
#include <CoreText/CoreText.h>

enum { TILE_W = CELL_W * 2, TILE_H = CELL_H, SIDE = 64, SLOTS = SIDE * 42,
       UI = 128, BUCKETS = 4096, LABEL_CACHE = 96 };
typedef struct { uint32_t chars[FCM_CELL_CHARS]; int width, style; } Glyph;
typedef struct {
    char *text;
    Texture2D texture;
    int limit;
    float advance;
} Caption;
typedef struct {
    CFStringRef text;
    CFRange selected;
    Texture2D texture;
    int limit, left, right;
} Composition;

struct Type {
    CTFontRef mono, symbols, ui, text;
    CGContextRef context;
    Texture2D atlas, labels;
    float advances[UI];
    Glyph keys[SLOTS];
    uint16_t head[BUCKETS], next[SLOTS], bucket[SLOTS];
    int victim;
    unsigned caption;
    uint64_t uploads, batch, drawn[SLOTS];
    Caption captions[LABEL_CACHE];
    Composition mark;
    unsigned char mask[TILE_H * TILE_W];
    /* FIFO misses normally occupy adjacent tiles. Upload at most one
     * horizontal strip before the draw calls which reference it. */
    int first, pending;
    unsigned char strip[SIDE][TILE_H * TILE_W];
    unsigned char pixels[SIDE * TILE_H * TILE_W * 2];
};

static CTFontRef load_font(const char *name, int size)
{
    int length = 0;
    const char *path = TextFormat("%sfonts/%s", GetApplicationDirectory(), name);
    unsigned char *bytes = LoadFileData(path, &length);
    if (!bytes) return NULL;
    CFDataRef data = CFDataCreate(NULL, bytes, length);
    UnloadFileData(bytes);
    if (!data) return NULL;
    CTFontDescriptorRef desc = CTFontManagerCreateFontDescriptorFromData(data);
    CFRelease(data);
    if (!desc) return NULL;
    CTFontRef font = CTFontCreateWithFontDescriptor(desc, size, NULL);
    CFRelease(desc);
    return font;
}

static Rectangle tile(int i)
{
    return (Rectangle){(i % SIDE) * TILE_W, (i / SIDE) * TILE_H, TILE_W, TILE_H};
}

static void upload(Type *t)
{
    if (!t->pending) return;
    unsigned char *out = t->pixels;
    for (int y = 0; y < TILE_H; ++y) {
        for (int j = 0; j < t->pending; ++j) {
            const unsigned char *row = t->strip[j] + y * TILE_W;
            for (int x = 0; x < TILE_W; ++x) {
                *out++ = 255;
                *out++ = row[x];
            }
        }
    }
    Rectangle area = tile(t->first);
    area.width *= t->pending;
    UpdateTextureRec(t->first < UI ? t->labels : t->atlas, area, t->pixels);
    if (t->first >= UI) ++t->uploads;
    t->pending = 0;
}

static void stage_mask(Type *t, int slot)
{
    if (t->pending && (slot != t->first + t->pending || !(slot % SIDE))) upload(t);
    if (!t->pending) t->first = slot;
    memcpy(t->strip[t->pending++], t->mask, sizeof(t->mask));
}

static Texture2D masks(int rows)
{
    int w = TILE_W * SIDE, h = TILE_H * rows;
    int format = PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA;
    return (Texture2D){rlLoadTexture(NULL, w, h, format, 1), w, h, 1, format};
}

Type *type_create(void)
{
    Type *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->mono = load_font("ShareTechMono-Regular.ttf", 15 * SCALE);
    t->symbols = load_font("fira_mono.woff2", 15 * SCALE);
    t->ui = load_font("ShareTech-Regular.ttf", 32);
    t->text = load_font("Share-Regular.ttf", 32);
    t->context = CGBitmapContextCreate(t->mask, TILE_W, TILE_H, 8, TILE_W, NULL,
                                       kCGImageAlphaOnly);
    t->atlas = masks(SLOTS / SIDE);
    t->labels = masks(UI / SIDE);
    t->victim = UI;
    t->batch = 1;
    if (!t->mono || !t->symbols || !t->ui || !t->text || !t->context || !IsTextureValid(t->atlas) ||
        !IsTextureValid(t->labels)) {
        TraceLog(LOG_ERROR, "Type: %s", !t->mono ? "cannot load fonts/ShareTechMono-Regular.ttf" :
                 !t->symbols ? "cannot load fonts/fira_mono.woff2" :
                 !t->ui ? "cannot load fonts/ShareTech-Regular.ttf" :
                 !t->text ? "cannot load fonts/Share-Regular.ttf" :
                 !t->context ? "cannot create Core Text raster context" :
                 "cannot allocate glyph textures");
        type_destroy(t);
        return NULL;
    }
    /* Labels scale with the panel, terminal glyphs stay on device pixels. */
    SetTextureFilter(t->labels, TEXTURE_FILTER_BILINEAR);
    CGContextSetShouldSmoothFonts(t->context, false);
    CGContextSetGrayFillColor(t->context, 1, 1);
    for (UniChar c = 32; c < 127; ++c) {
        CGGlyph glyph;
        CGSize advance;
        CTFontGetGlyphsForCharacters(t->ui, &c, &glyph, 1);
        CTFontGetAdvancesForGlyphs(t->ui, kCTFontOrientationHorizontal, &glyph, &advance, 1);
        t->advances[c] = advance.width;
        memset(t->mask, 0, sizeof(t->mask));
        /* Allow for the negative side bearing of Share Tech's punctuation. */
        CTFontDrawGlyphs(t->ui, &glyph, &(CGPoint){2, 10}, 1, t->context);
        stage_mask(t, c);
    }
    upload(t);
    return t;
}

void type_destroy(Type *t)
{
    if (!t) return;
    composition_set(t, NULL, (CFRange){0}, 0);
    if (t->mono) CFRelease(t->mono);
    if (t->symbols) CFRelease(t->symbols);
    if (t->ui) CFRelease(t->ui);
    if (t->text) CFRelease(t->text);
    if (t->context) CGContextRelease(t->context);
    if (IsTextureValid(t->atlas)) UnloadTexture(t->atlas);
    if (IsTextureValid(t->labels)) UnloadTexture(t->labels);
    for (int i = 0; i < LABEL_CACHE; ++i) {
        free(t->captions[i].text);
        if (t->captions[i].texture.id) UnloadTexture(t->captions[i].texture);
    }
    free(t);
}

/* Compose only the renderer's copy. Otherwise a decomposed Latin accent can
 * send an entire cluster to a different face. Keep the original bytes for
 * the terminal, clipboard, directory operations and cache keys. */
static CFStringRef compose_for_display(CFStringRef owned)
{
    CFMutableStringRef text = CFStringCreateMutableCopy(NULL, 0, owned);
    if (!text) return owned;
    CFRelease(owned);
    CFStringNormalize(text, kCFStringNormalizationFormC);
    return text;
}

static CTLineRef shape(CTFontRef font, CFStringRef str)
{
    if (!str) return NULL;
    const void *keys[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName};
    const void *values[] = {font, kCFBooleanTrue};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, values, 2,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!attrs) return NULL;
    CFAttributedStringRef input = CFAttributedStringCreate(NULL, str, attrs);
    CFRelease(attrs);
    if (!input) return NULL;
    CTLineRef line = CTLineCreateWithAttributedString(input);
    CFRelease(input);
    return line;
}

/* Render one shaped line into a bounded alpha mask. Keep a two-pixel
 * bearing at each end. A long composition can pan to its selected range. */
static Texture2D line_texture(CTLineRef line, int width, int offset, double stretch)
{
    size_t n = (size_t)width * TILE_H;
    unsigned char *data = calloc(n, 2);
    CGContextRef ctx = data ? CGBitmapContextCreate(data, width, TILE_H, 8, width, NULL,
                                                    kCGImageAlphaOnly) : NULL;
    if (!ctx) { free(data); return (Texture2D){0}; }
    CGContextSetShouldSmoothFonts(ctx, false);
    CGContextSetGrayFillColor(ctx, 1, 1);
    CGContextSetTextMatrix(ctx, CGAffineTransformMakeScale(stretch, 1));
    CGContextSetTextPosition(ctx, 2-offset, 10);
    CTLineDraw(line, ctx);
    CGContextRelease(ctx);
    for (size_t i = n; i-- > 0;) {
        data[2*i + 1] = data[i];
        data[2*i] = 255;
    }
    Image image = {data, width, TILE_H, 1, PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA};
    Texture2D texture = LoadTextureFromImage(image);
    free(data);
    return texture;
}

/* Only the current uncommitted string may occupy this texture. In particular,
 * don't put it in the longer-lived filename or terminal caches. */
void composition_set(Type *t, CFStringRef text, CFRange selected, int limit)
{
    Composition *m = &t->mark;
    if (!m->text && !text) return;
    if (m->text && text && m->limit == limit && m->selected.location == selected.location &&
        m->selected.length == selected.length && CFEqual(m->text, text)) return;
    if (m->text) CFRelease(m->text);
    if (m->texture.id) UnloadTexture(m->texture);
    *m = (Composition){0};
    if (!text || limit < CELL_W || limit > FCM_SURFACE_MAX) return;
    CFIndex length = CFStringGetLength(text);
    if (!length || selected.location < 0 || selected.location > length ||
        selected.length < 0 || selected.length > length - selected.location) return;
    CTLineRef line = shape(t->mono, text);
    if (!line) return;
    double advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    double a = CTLineGetOffsetForStringIndex(line, selected.location, NULL);
    double b = CTLineGetOffsetForStringIndex(line, selected.location + selected.length, NULL);
    int width = (int)fmin(limit, fmax(CELL_W, ceil(advance) + 4));
    int offset = (int)fmin(INT_MAX, fmax(0, ceil(fmax(a,b)) + 4 - width));
    Texture2D texture = line_texture(line, width, offset, 1);
    CFRelease(line);
    if (!texture.id) return;
    int left = (int)fmin(width-2, fmax(0, 2 + fmin(a,b) - offset));
    int right = (int)fmin(width, fmax(left+2, 2 + fmax(a,b) - offset));
    *m = (Composition){CFRetain(text), selected, texture, limit, left, right};
}

void composition_draw(Type *t, const FcmTermView *v, FcmRect area)
{
    Composition *m = &t->mark;
    if (!m->texture.id) return;
    int width = m->texture.width;
    int x = v->cursor_col < 0 ? 0 : v->cursor_col * CELL_W;
    int y = v->cursor_row < 0 ? v->rows-1 : v->cursor_row;
    if (x + width > m->limit) x = m->limit - width;
    x += area.x * SCALE;
    y = area.y * SCALE + y * CELL_H;
    rlPushMatrix();
    rlScalef(1.f/SCALE, 1.f/SCALE, 1);
    if (GetRenderWidth() == GetScreenWidth()) rlTranslatef(-.5f,0,0);
    DrawRectangle(x, y, width, CELL_H, ground);
    DrawRectangle(x, y+CELL_H-2, width, 2, cyan);
    DrawTexture(m->texture, x, y, ink);
    int height = m->selected.length ? 4 : CELL_H;
    DrawRectangle(x+m->left, y+CELL_H-height, m->right-m->left, height, amber);
    rlPopMatrix();
}

/* Show control and directional formatting characters explicitly in file
 * captions. Keep the original bytes for navigation, sorting and cache keys. */
static CFStringRef caption_text(const char *text)
{
    CFStringRef raw = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
    if (!raw) {
        /* A filesystem can return a name that is not UTF-8. */
        CFMutableStringRef bytes = CFStringCreateMutable(NULL, 0);
        if (!bytes) return NULL;
        for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
            if (*p < 32 || *p >= 127 || *p == '\\')
                CFStringAppendFormat(bytes, NULL, CFSTR("\\x%02X"), (unsigned)*p);
            else CFStringAppendCharacters(bytes, &(UniChar){*p}, 1);
        }
        return bytes;
    }
    CFMutableStringRef display = CFStringCreateMutableCopy(NULL, 0, raw);
    CFRelease(raw);
    if (!display) return NULL;
    for (CFIndex i = CFStringGetLength(display); i-- > 0;) {
        UniChar c = CFStringGetCharacterAtIndex(display, i);
        if (c == '\\') CFStringInsert(display, i, CFSTR("\\"));
        else if (c < 32 || (c >= 0x7f && c <= 0x9f) || c == 0x61c || c == 0x200b ||
                 c == 0x200e || c == 0x200f || (c >= 0x2028 && c <= 0x202e) ||
                 (c >= 0x2066 && c <= 0x2069) || c == 0xfeff) {
            CFStringRef escaped = CFStringCreateWithFormat(NULL, NULL, CFSTR("\\u%04X"), (unsigned)c);
            if (!escaped) { CFRelease(display); return NULL; }
            CFStringReplace(display, CFRangeMake(i, 1), escaped);
            CFRelease(escaped);
        }
    }
    CFStringNormalize(display, kCFStringNormalizationFormC);
    return display;
}

/* Keep UI strings out of the fixed-pitch terminal atlas. Core Text chooses
 * fallback faces and truncates the shaped line on glyph cluster boundaries. */
static Caption *caption_for(Type *t, const char *text, int limit)
{
    if (limit < 1 || !*text) return NULL;
    bool full = limit == FCM_SURFACE_MAX;
    if (full) limit -= 4;
    else if (limit > 4096) limit = 4096;
    for (int i = 0; i < LABEL_CACHE; ++i) {
        Caption *entry = &t->captions[i];
        if (entry->text && entry->limit == limit && !strcmp(entry->text, text)) return entry;
    }
    CFStringRef str = caption_text(text);
    if (!str) return NULL;
    CTLineRef line = shape(t->text, str);
    CFRelease(str);
    if (!line) return NULL;
    if (!full && CTLineGetTypographicBounds(line, NULL, NULL, NULL) > limit) {
        CTLineRef dots = shape(t->text, CFSTR("…"));
        CTLineRef clipped = dots ? CTLineCreateTruncatedLine(line, limit, kCTLineTruncationEnd, dots) : NULL;
        if (dots) CFRelease(dots);
        CFRelease(line);
        if (!clipped) return NULL;
        line = clipped;
    }
    /* Fit very long paths into one bounded texture while retaining the
     * suffix for the scrolling detail view. */
    double natural = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    float advance = (float)fmin(natural, limit);
    int width = (int)ceilf(advance) + 4;
    Texture2D texture = line_texture(line, width, 0, natural > limit ? limit / natural : 1);
    CFRelease(line);
    if (!texture.id) return NULL;
    char *name = malloc(strlen(text) + 1);
    if (!name) { UnloadTexture(texture); return NULL; }
    strcpy(name, text);
    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    Caption *entry = &t->captions[t->caption++ % LABEL_CACHE];
    if (entry->texture.id) {
        rlDrawRenderBatchActive();
        UnloadTexture(entry->texture);
        free(entry->text);
    }
    *entry = (Caption){name, texture, limit, advance};
    return entry;
}

void shaped_label(Type *t, const char *text, float x, float y, float width,
                  float size, Color color, bool centered)
{
    float scale = size / 32;
    if (!(width > 0 && scale > 0)) return;
    Caption *entry = caption_for(t, text, (int)fminf(4096, width / scale));
    if (!entry) return;
    if (centered) x -= entry->advance * scale / 2;
    DrawTextureEx(entry->texture, (Vector2){x - 2*scale, y - 6*scale}, 0, scale, color);
}

/* Keep every cluster in the hover detail. Pan one shaped line under a clip
 * rectangle, with a pause on each end. Short names never move. */
void file_detail(Type *t, const char *text, int x, int y, int width, double elapsed, Color tint)
{
    if (width < 1) return;
    Caption *entry = caption_for(t, text, FCM_SURFACE_MAX);
    if (!entry) { shaped_label(t, "NAME UNAVAILABLE", x, y, width, 14, tint, false); return; }
    const float scale = 14.f / 32;
    double distance = entry->texture.width * (double)scale - width;
    float offset = 0;
    if (distance > 0) {
        double phase = fmod(elapsed, 2 + distance / 80);
        offset = (float)fmin(distance, fmax(0, (phase - 1) * 80));
    }
    BeginScissorMode(x, y-3, width, 22);
    DrawTextureEx(entry->texture, (Vector2){x-offset, y-6*scale}, 0, scale, tint);
    EndScissorMode();
}

static bool nonascii(const char *s)
{
    while (*s) if ((unsigned char)*s++ >= 128) return true;
    return false;
}

static unsigned ascii(unsigned char c)
{
    return c >= 32 && c < 127 ? c : '?';
}

float label_width(Type *t, const char *s, float size)
{
    if (nonascii(s)) {
        Caption *entry = caption_for(t, s, 4096);
        return entry ? entry->advance * size / 32 : 0;
    }
    float w = 0;
    while (*s) w += t->advances[ascii(*s++)];
    return w * size / 32;
}

void label(Type *t, const char *s, float x, float y, float size, Color color)
{
    if (nonascii(s)) {
        shaped_label(t, s, x, y, 4096, size, color, false);
        return;
    }
    float scale = size / 32;
    while (*s) {
        unsigned c = ascii(*s++);
        Rectangle dest = {x - 2*scale, y - scale * 6, TILE_W * scale, TILE_H * scale};
        if (c != ' ') DrawTexturePro(t->labels, tile(c), dest, (Vector2){0}, 0, color);
        x += t->advances[c] * scale;
    }
}

/* A bundled font loaded from bytes is absent from the system cascade.
 * Keep the previous terminal face available for symbols (including PUA).
 * Choose by the base character so a combining sequence stays together. */
static CTFontRef terminal_face(Type *t, const UniChar *base)
{
    if (*base < 128) return t->mono;
    CGGlyph glyphs[2];
    int count = CFStringIsSurrogateHighCharacter(*base) ? 2 : 1;
    if (!CTFontGetGlyphsForCharacters(t->mono, base, glyphs, count) &&
        CTFontGetGlyphsForCharacters(t->symbols, base, glyphs, count))
        return t->symbols;
    return t->mono;
}

static bool raster(Type *t, const Glyph *key, int slot)
{
    /* Core Text handles fallback and combining marks together. It receives
     * only this glyph, so adjacent cells can never change its advance. */
    UniChar utf16[FCM_CELL_CHARS * 2];
    int n = 0;
    for (int j = 0; j < FCM_CELL_CHARS && key->chars[j]; ++j) {
        uint32_t c = key->chars[j];
        if (c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) c = 0xfffd;
        if (c >= 0x10000) {
            c -= 0x10000;
            utf16[n++] = (UniChar)(0xd800 + (c >> 10));
            c = 0xdc00 + (c & 1023);
        }
        utf16[n++] = (UniChar)c;
    }
    if (!n) return false;
    CFStringRef str = CFStringCreateWithCharacters(NULL, utf16, n);
    if (!str) return false;
    if (key->chars[1]) {
        str = compose_for_display(str);
        /* The composed base may require a different fallback font. */
        CFStringGetCharacters(str, CFRangeMake(0, CFStringGetLength(str) > 1 ? 2 : 1), utf16);
    }
    CTLineRef line = shape(terminal_face(t, utf16), str);
    CFRelease(str);
    if (!line) return false;
    memset(t->mask, 0, sizeof(t->mask));
    CGContextSaveGState(t->context);
    double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    double x = (CELL_W * key->width - width) * 0.5;
    CGContextSetTextMatrix(t->context, CGAffineTransformMake(1, 0,
                           key->style & FCM_ITALIC ? 0.15 : 0, 1, 0, 0));
    CGContextSetTextPosition(t->context, x, 10);
    CTLineDraw(line, t->context);
    if (key->style & FCM_BOLD) {
        CGContextSetTextPosition(t->context, x + 1, 10);
        CTLineDraw(line, t->context);
    }
    CGContextRestoreGState(t->context);
    CFRelease(line);
    stage_mask(t, slot);
    return true;
}

uint64_t type_uploads(const Type *t) { return t->uploads; }

static Rectangle glyph(Type *t, const FcmCell *cell)
{
    Glyph key = {.width = cell->width == 1 ? 1 : 2,
                 .style = cell->style & (FCM_ITALIC | FCM_BOLD)};
    memcpy(key.chars, cell->chars, sizeof(key.chars));
    unsigned h = key.style + key.width * 4;
    for (int i = 0; i < FCM_CELL_CHARS && key.chars[i]; ++i) h = h * 16777619u ^ key.chars[i];
    /* A hash selects a chain, never a tile. FIFO placement uses every
     * available tile before eviction. Slot zero terminates each chain. */
    unsigned bucket = h % BUCKETS;
    int slot = t->head[bucket];
    while (slot && memcmp(&t->keys[slot], &key, sizeof(key))) slot = t->next[slot];
    if (!slot) {
        slot = t->victim;
        if (t->drawn[slot] == t->batch) {
            rlDrawRenderBatchActive();
            ++t->batch;
        }
        if (!raster(t, &key, slot)) return (Rectangle){0};
        if (++t->victim == SLOTS) t->victim = UI;
        if (t->keys[slot].width) {
            uint16_t *link = &t->head[t->bucket[slot]];
            while (*link != slot) link = &t->next[*link];
            *link = t->next[slot];
        }
        t->next[slot] = t->head[bucket];
        t->head[bucket] = (uint16_t)slot;
        t->bucket[slot] = (uint16_t)bucket;
        t->keys[slot] = key;
    }
    t->drawn[slot] = t->batch;
    Rectangle src = tile(slot);
    if (!cell->width) src.x += CELL_W;
    src.width = CELL_W;
    return src;
}

static Color color(uint32_t rgb)
{
    return (Color){(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255};
}

static Color foreground_color(const FcmCell *c)
{
    if (c->cursor == FCM_CURSOR_BLOCK) return color(0x05080d);
    Color fg = color(c->fg);
    if (c->style & FCM_DIM) fg.a = 128;
    return fg;
}

static uint32_t background_color(const FcmCell *c)
{
    if (c->cursor == FCM_CURSOR_BLOCK) return 0xaacfd1;
    return c->style & FCM_DEFAULT_BG ? UINT32_MAX : c->bg;
}

void paint_cells(void *user, FcmRect r, const uint32_t *ids, int count)
{
    Painter *p = user;
    const FcmCell *cells = p->view->cells + (ids - p->view->ids);
    /* The layer already cleared this span. Only explicit backgrounds and
     * block cursors need a fill. Decorations stay cell-local. */
    int end = 0;
    for (int i = 0; i < count; ++i) {
        const FcmCell *c = &cells[i];
        int x = r.x + i * CELL_W;
        if (i == end) {
            uint32_t bg = background_color(c);
            while (++end < count && background_color(&cells[end]) == bg) {}
            if (bg != UINT32_MAX) DrawRectangle(x, r.y, (end - i) * CELL_W, CELL_H, color(bg));
        }
        if (!c->underline && !(c->style & FCM_STRIKE)) continue;
        Color fg = foreground_color(c);
        if (c->underline == 3) {
            for (int j = 0; j < CELL_W; ++j) {
                int wave = (x + j) % 8;
                DrawRectangle(x + j, r.y + 35 + (wave < 4 ? wave : 7-wave), 1, 2, fg);
            }
        } else if (c->underline) DrawRectangle(x, r.y + 35, CELL_W, 2, fg);
        if (c->underline == 2) DrawRectangle(x, r.y + 39, CELL_W, 2, fg);
        if (c->style & FCM_STRIKE) DrawRectangle(x, r.y + 22, CELL_W, 2, fg);
    }
    Type *t = p->type;
    for (int base = 0; base < count;) {
        Rectangle sources[SIDE];
        int n = 0;
        /* A lookup can flush and reuse a previously drawn slot. Only allow
         * that on the first lookup, with no draws still being prepared. */
        do {
            const FcmCell *c = &cells[base+n];
            sources[n] = c->chars[0] && c->chars[0] != ' ' ? glyph(t, c) : (Rectangle){0};
            ++n;
        } while (base+n < count && n < SIDE && t->drawn[t->victim] != t->batch);
        upload(t);
        for (int i = 0; i < n; ++i) {
            const FcmCell *c = &cells[base+i];
            int x = r.x + (base+i) * CELL_W;
            if (c->chars[0] && c->chars[0] != ' ') {
                if (sources[i].width > 0)
                    DrawTextureRec(t->atlas, sources[i], (Vector2){x, r.y}, foreground_color(c));
                else DrawRectangleLines(x+2, r.y+7, CELL_W-4, CELL_H-14, foreground_color(c));
            }
            if (c->cursor == FCM_CURSOR_LINE) DrawRectangle(x, r.y + CELL_H - 3, CELL_W, 3, color(0xaacfd1));
            if (c->cursor == FCM_CURSOR_BAR) DrawRectangle(x, r.y, 3, CELL_H, color(0xaacfd1));
        }
        base += n;
    }
}

#else
/* Preserve the standalone ASCII preview on hosts without Core Text. */
struct Type { Font font; };
uint64_t type_uploads(const Type *t) { (void)t; return 0; }

void file_detail(Type *t, const char *text, int x, int y, int width, double elapsed, Color tint)
{
    (void)elapsed;
    shaped_label(t, text, x, y, width, 14, tint, false);
}

void shaped_label(Type *t, const char *text, float x, float y, float width,
                  float size, Color color, bool centered)
{
    float w = label_width(t, text, size);
    if (w > width) { size *= width / w; w = width; }
    label(t, text, centered ? x - w/2 : x, y, size, color);
}

Type *type_create(void)
{
    Type *t = malloc(sizeof(*t));
    if (t) t->font = GetFontDefault();
    return t;
}

void type_destroy(Type *t)
{
    free(t);
}

float label_width(Type *t, const char *s, float size)
{
    return MeasureTextEx(t->font, s, size * .78f, 1).x;
}

void label(Type *t, const char *s, float x, float y, float size, Color color)
{
    DrawTextEx(t->font, s, (Vector2){x,y+size*.11f}, size*.78f, 1, color);
}

void paint_cells(void *user, FcmRect r, const uint32_t *ids, int count)
{
    Painter *p = user;
    const FcmCell *cells = p->view->cells + (ids - p->view->ids);
    const Color background = {5,8,13,255}, text = {170,207,209,255};
    Font font = p->type->font;
    for (int i = 0; i < count; ++i) {
        int x = r.x + i * CELL_W, ch = cells[i].chars[0];
        if (cells[i].cursor) DrawRectangle(x,r.y,CELL_W,CELL_H,text);
        if (ch <= ' ') continue;
        Rectangle src = font.recs[GetGlyphIndex(font,ch)];
        DrawTexturePro(font.texture,src,(Rectangle){x+1,r.y+6,CELL_W-2,CELL_H-12},
                       (Vector2){0},0,cells[i].cursor ? background : text);
    }
}
#endif
