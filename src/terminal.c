#include "fcmcpux_terminal.h"
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <vterm.h>

enum { HISTORY = 1500, FG = 0xaacfd1, BG = 0x05080d };
_Static_assert(VTERM_MAX_CHARS_PER_CELL == FCM_CELL_CHARS, "check cell capacity");
_Static_assert(sizeof(FcmCell) == 4 * FCM_CELL_CHARS + 12, "compare only initialized fields");

typedef struct {
    VTermScreenCell *cells;
    int columns;
} Line;

/* libvterm 0.3.3 assumes its zeroing allocator cannot return NULL. Track
 * ownership independently so even a partially constructed or resized engine
 * can be discarded without walking its interrupted internal structures. */
typedef union Block Block;
union Block {
    struct { Block *prev, *next; } link;
    max_align_t align;
};

struct FcmTerminal {
    Block *blocks;
    jmp_buf allocation_error;
    FcmWrite write;
    void *user;
    VTerm *vt;
    VTermScreen *screen;
    VTermState *state;
    FcmCell *cells;
    uint32_t *ids;
    FcmTermView view;
    Line lines[HISTORY];
    int next, first_row, end_row;
    bool visible, blink, failed;
    uint8_t shape;
    int cursor;
    char pending[4];
    int have, need;
};

bool fcm_terminal_failed(const FcmTerminal *t)
{
    return !t || t->failed;
}

static void *allocate(size_t n, void *user)
{
    FcmTerminal *t = user;
    Block *b = n <= SIZE_MAX - sizeof(*b) ? calloc(1, sizeof(*b) + n) : NULL;
    if (!b) {
        t->failed = true;
        longjmp(t->allocation_error, 1);
    }
    if (t->blocks) t->blocks->link.prev = b;
    b->link.next = t->blocks;
    t->blocks = b;
    return b + 1;
}

static void deallocate(void *ptr, void *user)
{
    if (!ptr) return;
    FcmTerminal *t = user;
    Block *b = (Block *)ptr - 1;
    if (b->link.next) b->link.next->link.prev = b->link.prev;
    if (b->link.prev) b->link.prev->link.next = b->link.next;
    else t->blocks = b->link.next;
    free(b);
}

static void output(const char *bytes, size_t count, void *user)
{
    FcmTerminal *t = user;
    if (!t->failed) t->write(bytes, count, t->user);
}

static void dirty(FcmTerminal *t, int first, int end)
{
    if (t->first_row > first) t->first_row = first;
    if (t->end_row < end) t->end_row = end;
}

static int damage(VTermRect rect, void *user)
{
    FcmTerminal *t = user;
    dirty(t, rect.start_row + t->view.offset, rect.end_row + t->view.offset);
    return 1;
}

static int property(VTermProp prop, VTermValue *value, void *user)
{
    FcmTerminal *t = user;
    switch (prop) {
    case VTERM_PROP_CURSORVISIBLE: t->visible = value->boolean; break;
    case VTERM_PROP_CURSORBLINK: t->blink = value->boolean; break;
    case VTERM_PROP_CURSORSHAPE:
        t->shape = value->number == VTERM_PROP_CURSORSHAPE_BAR_LEFT ? FCM_CURSOR_BAR :
                   value->number == VTERM_PROP_CURSORSHAPE_UNDERLINE ? FCM_CURSOR_LINE :
                   FCM_CURSOR_BLOCK;
        break;
    case VTERM_PROP_ALTSCREEN:
        t->view.alternate = value->boolean;
        t->view.offset = 0;
        dirty(t, 0, t->view.rows);
        break;
    default: break;
    }
    return 1;
}

static int push(int columns, const VTermScreenCell *cells, void *user)
{
    FcmTerminal *t = user;
    if (t->failed) return 0;
    Line *line = &t->lines[t->next];
    if (line->columns != columns) {
        void *p = realloc(line->cells, (size_t)columns * sizeof(*cells));
        if (!p) { t->failed = true; return 0; }
        line->cells = p;
        line->columns = columns;
    }
    memcpy(line->cells, cells, columns * sizeof(*cells));
    t->next = (t->next + 1) % HISTORY;
    if (t->view.history < HISTORY) ++t->view.history;
    if (t->view.offset) {
        if (t->view.offset < HISTORY) ++t->view.offset;
        dirty(t, 0, t->view.rows);
    }
    return 1;
}

static VTermScreenCell blank(void)
{
    VTermScreenCell cell = {.width = 1};
    vterm_color_rgb(&cell.fg, 170, 207, 209);
    vterm_color_rgb(&cell.bg, 5, 8, 13);
    cell.fg.type |= VTERM_COLOR_DEFAULT_FG;
    cell.bg.type |= VTERM_COLOR_DEFAULT_BG;
    return cell;
}

static int pop(int columns, VTermScreenCell *cells, void *user)
{
    FcmTerminal *t = user;
    if (!t->view.history) return 0;
    t->next = (t->next + HISTORY - 1) % HISTORY;
    Line *line = &t->lines[t->next];
    int n = columns < line->columns ? columns : line->columns;
    memcpy(cells, line->cells, n * sizeof(*cells));
    if (cells[n - 1].width == 2) cells[n - 1] = blank();
    for (int x = n; x < columns; ++x) cells[x] = blank();
    --t->view.history;
    if (t->view.offset) --t->view.offset;
    return 1;
}

static int clear(void *user)
{
    FcmTerminal *t = user;
    for (int i = 0; i < HISTORY; ++i) {
        free(t->lines[i].cells);
        t->lines[i] = (Line){0};
    }
    t->next = t->view.offset = t->view.history = 0;
    dirty(t, 0, t->view.rows);
    return 1;
}

static const VTermScreenCallbacks callbacks = {
    .damage = damage, .settermprop = property,
    .sb_pushline = push, .sb_popline = pop, .sb_clear = clear
};

bool fcm_terminal_resize(FcmTerminal *t, int columns, int rows)
{
    if (fcm_terminal_failed(t) || columns < 2 || rows < 2 ||
        columns > FCM_MAX_COLS || rows > FCM_MAX_ROWS)
        return false;
    if (t->view.columns == columns && t->view.rows == rows) return true;
    size_t n = (size_t)columns * rows;
    FcmCell *cells = calloc(n, sizeof(*cells));
    uint32_t *ids = calloc(n, sizeof(*ids));
    if (!cells || !ids) {
        free(cells);
        free(ids);
        return false;
    }
    free(t->cells);
    free(t->ids);
    t->view.cells = t->cells = cells;
    t->view.ids = t->ids = ids;
    t->view.columns = columns;
    t->view.rows = rows;
    t->cursor = -1;
    if (t->vt) {
        if (setjmp(t->allocation_error)) return false;
        vterm_set_size(t->vt, rows, columns);
    }
    t->first_row = 0;
    t->end_row = rows;
    return !t->failed;
}

FcmTerminal *fcm_terminal_create(int columns, int rows, FcmWrite write, void *user)
{
    if (!write) return NULL;
    FcmTerminal *t = calloc(1, sizeof(*t));
    if (!fcm_terminal_resize(t, columns, rows)) {
        fcm_terminal_destroy(t);
        return NULL;
    }
    static VTermAllocatorFunctions allocator = {allocate, deallocate};
    if (setjmp(t->allocation_error)) {
        fcm_terminal_destroy(t);
        return NULL;
    }
    t->write = write;
    t->user = user;
    t->vt = vterm_new_with_allocator(rows, columns, &allocator, t);
    vterm_set_utf8(t->vt, 1);
    vterm_output_set_callback(t->vt, output, t);
    t->state = vterm_obtain_state(t->vt);
    t->screen = vterm_obtain_screen(t->vt);
    VTermScreenCell defaults = blank();
    vterm_state_set_default_colors(t->state, &defaults.fg, &defaults.bg);
    vterm_screen_set_callbacks(t->screen, &callbacks, t);
    vterm_screen_enable_altscreen(t->screen, 1);
    vterm_screen_set_damage_merge(t->screen, VTERM_DAMAGE_SCREEN);
    vterm_screen_reset(t->screen, 1);
    return t;
}

void fcm_terminal_destroy(FcmTerminal *t)
{
    if (!t) return;
    if (t->vt && !t->failed) vterm_free(t->vt);
    while (t->blocks) {
        Block *head = t->blocks;
        t->blocks = head->link.next;
        free(head);
    }
    for (int i = 0; i < HISTORY; ++i) free(t->lines[i].cells);
    free(t->cells);
    free(t->ids);
    free(t);
}

static int utf8_size(unsigned char c)
{
    if (c >= 0xc2 && c <= 0xdf) return 2;
    if (c >= 0xe0 && c <= 0xef) return 3;
    if (c >= 0xf0 && c <= 0xf4) return 4;
    return 1;
}

bool fcm_terminal_feed(FcmTerminal *t, const char *bytes, size_t count)
{
    if (fcm_terminal_failed(t) || !bytes) return false;
    if (setjmp(t->allocation_error)) return false;
    /* An ASCII-led run and a continuation-led run can select different
     * libvterm decoders. Never split a UTF-8 character between writes. */
    if (t->have) {
        while (count && t->have < t->need && (*bytes & 0xc0) == 0x80) {
            t->pending[t->have++] = *bytes++;
            --count;
        }
        if (t->have < t->need && !count) return true;
        const char *s = t->have == t->need ? t->pending : "\xef\xbf\xbd";
        size_t n = t->have == t->need ? t->have : 3;
        t->have = 0;
        if (vterm_input_write(t->vt, s, n) != n || t->failed) return false;
    }
    if (count && (unsigned char)bytes[count - 1] >= 128) {
        size_t start = count - 1;
        while (start && count - start < 4 && (bytes[start] & 0xc0) == 0x80) --start;
        int need = utf8_size(bytes[start]);
        if (count - start < (size_t)need) {
            t->have = (int)(count - start);
            t->need = need;
            memcpy(t->pending, bytes + start, t->have);
            count = start;
        }
    }
    return (!count || vterm_input_write(t->vt, bytes, count) == count) && !t->failed;
}

void fcm_terminal_scroll(FcmTerminal *t, int lines)
{
    if (fcm_terminal_failed(t) || t->view.alternate) return;
    int64_t pos = (int64_t)t->view.offset + lines;
    if (pos > t->view.history) pos = t->view.history;
    if (pos < 0) pos = 0;
    if (pos == t->view.offset) return;
    t->view.offset = (int)pos;
    dirty(t, 0, t->view.rows);
}

void fcm_terminal_focus(FcmTerminal *t, bool focused)
{
    if (fcm_terminal_failed(t)) return;
    if (focused) vterm_state_focus_in(t->state);
    else vterm_state_focus_out(t->state);
}

void fcm_terminal_type(FcmTerminal *t, uint32_t c, unsigned mods)
{
    if (fcm_terminal_failed(t) || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return;
    fcm_terminal_scroll(t, -HISTORY);
    /* Standard control bytes (including Ctrl-I, J, M and [) and UTF-8 Meta. */
    if (mods & FCM_ALT) vterm_keyboard_key(t->vt, VTERM_KEY_ESCAPE, 0);
    if (mods & FCM_CTRL) {
        if (c >= '2' && c <= '8') c = c == '2' ? 0 : c == '8' ? 127 : c - '3' + 27;
        else if (c == ' ' || (c >= '@' && c <= '_') || (c >= 'a' && c <= 'z')) c &= 31;
    }
    vterm_keyboard_unichar(t->vt, c, 0);
}

void fcm_terminal_key(FcmTerminal *t, FcmKey key, unsigned mods)
{
    static const VTermKey keys[] = {
        VTERM_KEY_ENTER, VTERM_KEY_TAB, VTERM_KEY_BACKSPACE, VTERM_KEY_ESCAPE,
        VTERM_KEY_UP, VTERM_KEY_DOWN, VTERM_KEY_LEFT, VTERM_KEY_RIGHT,
        VTERM_KEY_INS, VTERM_KEY_DEL, VTERM_KEY_HOME, VTERM_KEY_END,
        VTERM_KEY_PAGEUP, VTERM_KEY_PAGEDOWN
    };
    if (fcm_terminal_failed(t) || (unsigned)key > FCM_F12) return;
    fcm_terminal_scroll(t, -HISTORY);
    VTermKey code = key >= FCM_F1 ? VTERM_KEY_FUNCTION(key - FCM_F1 + 1) : keys[key];
    vterm_keyboard_key(t->vt, code, mods & VTERM_ALL_MODS_MASK);
}

bool fcm_terminal_paste(FcmTerminal *t, const char *bytes, size_t count)
{
    if (fcm_terminal_failed(t) || !bytes || !count) return false;
    fcm_terminal_scroll(t, -HISTORY);
    vterm_keyboard_start_paste(t->vt);
    output(bytes, count, t);
    vterm_keyboard_end_paste(t->vt);
    return true;
}

static uint32_t rgb(VTermColor c)
{
    if (VTERM_COLOR_IS_DEFAULT_FG(&c)) return FG;
    if (VTERM_COLOR_IS_DEFAULT_BG(&c)) return BG;
    if (VTERM_COLOR_IS_RGB(&c))
        return (uint32_t)c.rgb.red << 16 | (uint32_t)c.rgb.green << 8 | c.rgb.blue;
    /* Resolved eDEX-UI Tron colors, followed by the xterm 6x6x6 cube
     * and grayscale ramp. libvterm's built-in ramps have different steps. */
    static const uint32_t tron[] = {
        0x000000, 0x5e696a, 0x838f8f, 0x9ea9aa, 0x747f80, 0x768182, 0x7f8a8b, 0xc8d3d4,
        0x6f7a7b, 0x798485, 0xb1bcbd, 0xced9da, 0x9da8a8, 0x99a4a4, 0xadb8b8, 0xd9e5e5
    };
    static const uint32_t level[] = {0, 95, 135, 175, 215, 255};
    int i = c.indexed.idx;
    if (i < 16) return tron[i];
    if (i >= 232) return (8 + 10 * (i - 232)) * 0x010101u;
    i -= 16;
    return level[i / 36] << 16 | level[i / 6 % 6] << 8 | level[i % 6];
}

static FcmCell resolve(VTermScreenCell c)
{
    /* xterm.js promotes the visible foreground after inverse video. */
    if (c.attrs.reverse) {
        VTermColor tmp = c.fg;
        c.fg = c.bg;
        c.bg = tmp;
    }
    if (c.attrs.bold && VTERM_COLOR_IS_INDEXED(&c.fg) &&
        !VTERM_COLOR_IS_DEFAULT_FG(&c.fg) && !VTERM_COLOR_IS_DEFAULT_BG(&c.fg) &&
        c.fg.indexed.idx < 8)
        c.fg.indexed.idx += 8;
    FcmCell cell = {.fg = rgb(c.fg), .bg = rgb(c.bg), .width = c.width};
    if (!c.attrs.conceal) {
        for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && c.chars[i]; ++i)
            cell.chars[i] = c.chars[i];
        cell.style = (c.attrs.bold ? FCM_BOLD : 0) | (c.attrs.italic ? FCM_ITALIC : 0) |
                     (c.attrs.strike ? FCM_STRIKE : 0) | (c.attrs.dim ? FCM_DIM : 0) |
                     (c.attrs.blink ? FCM_BLINK : 0);
        cell.underline = c.attrs.underline;
    }
    if (VTERM_COLOR_IS_DEFAULT_BG(&c.bg)) cell.style |= FCM_DEFAULT_BG;
    return cell;
}

const FcmTermView *fcm_terminal_view(FcmTerminal *t, bool blink_on)
{
    if (!t || t->failed) return NULL;
    vterm_screen_flush_damage(t->screen);
    FcmTermView *v = &t->view;
    VTermPos pos;
    vterm_state_get_cursorpos(t->state, &pos);
    if (pos.row < 0 || pos.row >= v->rows || pos.col < 0 || pos.col >= v->columns)
        return NULL;
    v->cursor_row = t->visible && !v->offset ? pos.row : -1;
    v->cursor_col = v->cursor_row < 0 ? -1 : pos.col;
    int cursor = v->cursor_row >= 0 && (!t->blink || blink_on)
                 ? pos.row * v->columns + pos.col : -1;
    if (t->cursor != cursor || (cursor >= 0 && t->cells[cursor].cursor != t->shape)) {
        if (t->cursor >= 0) dirty(t, t->cursor / v->columns, t->cursor / v->columns + 1);
        if (cursor >= 0) dirty(t, pos.row, pos.row + 1);
        t->cursor = cursor;
    }
    for (int y = t->first_row; y < t->end_row && y < v->rows; ++y) {
        int row = y - v->offset;
        Line *line = row < 0 ? &t->lines[(t->next + HISTORY + row) % HISTORY] : NULL;
        for (int x = 0; x < v->columns; ++x) {
            int i = y * v->columns + x;
            VTermScreenCell src = {0};
            if (line) {
                src = x < line->columns ? line->cells[x] : blank();
                if (x + 1 == v->columns && src.width == 2) src = blank();
            }
            else if (!vterm_screen_get_cell(t->screen, (VTermPos){row, x}, &src)) return NULL;
            FcmCell cell;
            if (src.chars[0] == UINT32_MAX && x && t->cells[i - 1].width == 2) {
                cell = t->cells[i - 1];
                cell.width = 0;
            } else {
                if (src.chars[0] == UINT32_MAX) src = blank();
                cell = resolve(src);
            }
            cell.cursor = cursor == i ? t->shape : FCM_CURSOR_OFF;
            /* A revision is local to a grid position. No hash collisions
             * between Unicode sequences, attributes or 24-bit colors. */
            if (memcmp(&cell, &t->cells[i], sizeof(cell))) {
                t->cells[i] = cell;
                ++t->ids[i];
            }
        }
    }
    t->first_row = v->rows;
    t->end_row = 0;
    return v;
}
