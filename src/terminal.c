#include "fcmcpux_terminal.h"
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <vterm.h>

enum { HISTORY = 1500, FG = 0xaacfd1, BG = 0x05080d };
#ifdef FCMCPVTERM_VERSION_MAJOR
_Static_assert(VTERM_MAX_CHARS_PER_CELL <= FCM_CELL_CHARS &&
               VTERM_MAX_COMBINED_CHARS == FCM_CELL_CHARS &&
               VTERM_MAX_CLUSTER_CHARS >= FCM_CELL_CHARS, "check cluster capacity");
#ifdef FCM_VTERM_COMPAT
_Static_assert(VTERM_MAX_CHARS_PER_CELL == FCM_CELL_CHARS, "fixed rows require inline glyphs");
enum { MODERN_PROFILE = 0 };
#else
enum { MODERN_PROFILE = 1 };
#endif
#else
_Static_assert(VTERM_MAX_CHARS_PER_CELL == FCM_CELL_CHARS, "check cell capacity");
#endif
_Static_assert(sizeof(FcmCell) == 4 * FCM_CELL_CHARS + 12, "compare only initialized fields");

typedef struct {
    VTermScreenCell *cells;
    int columns;
    bool continuation;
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
    bool continuation[FCM_MAX_ROWS];
    Line lines[HISTORY];
#ifdef FCMCPVTERM_VERSION_MAJOR
    int anchor; /* One-based position in saved text during a width change. */
#endif
    int next, first_row, end_row;
    bool visible, blink, failed, reversed;
    uint8_t shape;
    int cursor;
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
    case VTERM_PROP_REVERSE:
        t->reversed = value->boolean;
        /* Engine damage covers live rows only. History may be visible too. */
        dirty(t, 0, t->view.rows);
        break;
    case VTERM_PROP_ALTSCREEN:
        t->view.alternate = value->boolean;
        t->view.offset = 0;
        dirty(t, 0, t->view.rows);
        break;
#ifdef FCMCPVTERM_VERSION_MAJOR
    case VTERM_PROP_SYNCOUTPUT:
        /* Views expose each write immediately; there is no retained frame. */
        return 0;
#endif
    default: break;
    }
    return 1;
}

/* The engine exchanges displayed attributes. Store the pen's inverse bit
 * independently of DECSCNM so a later mode change applies to saved rows.
 * The same XOR converts in both directions. */
static void copy_cells(VTermScreenCell *dst, const VTermScreenCell *src, int n, bool reversed)
{
    memcpy(dst, src, (size_t)n * sizeof(*src));
    if (reversed)
        for (int x = 0; x < n; ++x) dst[x].attrs.reverse ^= 1;
}

#ifdef FCMCPVTERM_VERSION_MAJOR
/* As on the live screen, DECDWL rows occupy a row of their own even
 * when their continuation flag joins the text for copying. */
static bool can_join(const Line *line, const Line *next)
{
    return next && next->continuation && !line->cells[0].attrs.dwl && !next->cells[0].attrs.dwl;
}

/* A soft wrap can leave one empty cell before a wide glyph. */
static int text_width(const Line *line, const Line *next)
{
    int n = line->columns;
    if (can_join(line, next))
        return n - (!line->cells[n - 1].chars[0] && next->cells[0].width == 2);
    while (n && !line->cells[n - 1].chars[0]) --n;
    return n;
}

/* Count each hard break so even consecutive blank rows have anchors. */
static int span(const Line *line, const Line *next)
{
    return text_width(line, next) + !can_join(line, next);
}
#endif

static int save_line(FcmTerminal *t, int columns, const VTermScreenCell *cells,
                     bool continuation, bool reverse)
{
    if (t->failed) return 0;
    Line *line = &t->lines[t->next];
#ifdef FCMCPVTERM_VERSION_MAJOR
    if (t->anchor && t->view.history == HISTORY) {
        t->anchor -= span(line, &t->lines[(t->next + 1) % HISTORY]);
        if (t->anchor < 1) t->anchor = 1;
    }
#endif
    if (line->columns != columns) {
        void *p = realloc(line->cells, (size_t)columns * sizeof(*cells));
        if (!p) { t->failed = true; return 0; }
        line->cells = p;
        line->columns = columns;
    }
    copy_cells(line->cells, cells, columns, reverse);
    line->continuation = continuation;
    t->next = (t->next + 1) % HISTORY;
    if (t->view.history < HISTORY) ++t->view.history;
    if (t->view.offset) {
        if (t->view.offset < HISTORY) ++t->view.offset;
        dirty(t, 0, t->view.rows);
    }
    return 1;
}

static int push(int columns, const VTermScreenCell *cells, bool continuation, void *user)
{
    FcmTerminal *t = user;
    return save_line(t, columns, cells, continuation, t->reversed);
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

static int pop(int capacity, VTermScreenCell *cells, bool *continuation, void *user)
{
    FcmTerminal *t = user;
    if (!t->view.history) return 0;
    int index = (t->next + HISTORY - 1) % HISTORY;
    Line *line = &t->lines[index];
#ifdef FCMCPVTERM_VERSION_MAJOR
    /* sb_popline4 promises room for the original row, including columns
     * beyond the new right margin. Never consume a partial row. */
    if (capacity < line->columns) return 0;
    int n = line->columns;
#else
    int n = capacity < line->columns ? capacity : line->columns;
#endif
    t->next = index;
    copy_cells(cells, line->cells, n, t->reversed);
    *continuation = line->continuation;
    --t->view.history;
    if (t->view.offset) --t->view.offset;
    return n;
}

#ifdef FCMCPVTERM_VERSION_MAJOR
static Line *saved_row(FcmTerminal *t, int row)
{
    return &t->lines[(t->next + HISTORY - t->view.history + row) % HISTORY];
}

static void remember_top(FcmTerminal *t)
{
    if (!t->view.offset) return;
    t->anchor = 1;
    for (int i = 0; i < t->view.history - t->view.offset; ++i)
        t->anchor += span(saved_row(t, i), saved_row(t, i + 1));
}

/* The engine joins lines crossing the live boundary, but never asks for
 * older lines that fit entirely in history. Pack those in display order,
 * keeping cluster handles and the stored (DECSCNM-independent) colors. */
static void reflow_history(FcmTerminal *t)
{
    int columns = t->view.columns;
    int count = t->view.history;
    /* Keep unwrapped rows at their original widths for sb_popline4.
     * A resize of a history of short lines needs no new storage. */
    int i;
    for (i = 0; i < count; ++i) {
        Line *line = saved_row(t, i);
        if (line->columns != columns && !line->cells[0].attrs.dwl &&
            (line->continuation || (i + 1 < count && saved_row(t, i + 1)->continuation) ||
             text_width(line, NULL) > columns))
            break;
    }
    if (i == count) return;

    int first = (t->next + HISTORY - count) % HISTORY;
    VTermScreenCell *row = allocate((size_t)columns * sizeof(*row), t);
    VTermScreenCell space = blank();
    Line old[HISTORY];
    memcpy(old, t->lines, sizeof(old));
    memset(t->lines, 0, sizeof(t->lines));
    t->next = t->view.history = t->view.offset = 0;

    int used = 0;
    bool continuation = false;
    for (i = 0; i < count && !t->failed; ++i) {
        Line *line = &old[(first + i) % HISTORY];
        Line *next = i + 1 < count ? &old[(first + i + 1) % HISTORY] : NULL;
        bool wraps = can_join(line, next);
        int n = text_width(line, next);
        if (!used) continuation = line->continuation;
        if (!used && !wraps && (n <= columns || line->cells[0].attrs.dwl)) {
            save_line(t, line->columns, line->cells, line->continuation, false);
            free(line->cells);
            line->cells = NULL;
            continue;
        }
        for (int x = 0; x < n; ++x) {
            if (used == columns || (used == columns - 1 && line->cells[x].width == 2)) {
                if (used < columns) row[used] = space;
                if (!save_line(t, columns, row, continuation, false)) break;
                continuation = true;
                used = 0;
            }
            row[used++] = line->cells[x];
        }
        if (!wraps) {
            /* Preserve the final row's blank colors without wrapping them. */
            for (int x = n; x < line->columns && used < columns; ++x)
                row[used++] = line->cells[x];
            while (used < columns) row[used++] = space;
            save_line(t, columns, row, continuation, false);
            used = 0;
        }
        free(line->cells);
        line->cells = NULL;
    }
    for (i = 0; i < HISTORY; ++i) free(old[i].cells);
    deallocate(row, t);
}

static void restore_top(FcmTerminal *t)
{
    /* A temporary pop can reduce offset to zero even when the same text
     * is pushed back. Find its new row after all the callbacks finish. */
    t->view.offset = 0;
    if (!t->anchor) return;
    VTermScreenCell first = {0};
    Line live = {.cells = &first, .continuation = vterm_state_get_lineinfo(t->state, 0)->continuation};
    if (live.continuation) vterm_screen_get_cell(t->screen, (VTermPos){0, 0}, &first);
    for (int i = 0; i < t->view.history; ++i) {
        Line *next = i + 1 < t->view.history ? saved_row(t, i + 1) : &live;
        int n = span(saved_row(t, i), next);
        if (t->anchor <= n) {
            t->view.offset = t->view.history - i;
            break;
        }
        t->anchor -= n;
    }
    t->anchor = 0;
}
#else
/* The patched libvterm interface passes continuation in column zero and
 * requires exactly the requested width. fcmcpvterm handles the width itself. */
static int push_fixed(int columns, const VTermScreenCell *cells, void *user)
{
    return push(columns, cells, cells[0].attrs.continuation, user);
}

static int pop_fixed(int columns, VTermScreenCell *cells, void *user)
{
    FcmTerminal *t = user;
    bool continuation;
    int n = pop(columns, cells, &continuation, t);
    if (!n) return 0;
    VTermScreenCellAttrs attrs = cells[0].attrs;
    /* pop() already limited the physical width to the shorter row. */
    if (attrs.dwl) n /= 2;
    const int restored = n;
    if (cells[n - 1].width == 2) --n;
    for (int x = n; x < columns; ++x) {
        cells[x] = blank();
        cells[x].attrs.reverse = t->reversed;
        cells[x].attrs.resize_padding = x >= restored;
    }
    cells[0].attrs.continuation = continuation;
    cells[0].attrs.wrapped_early = attrs.wrapped_early;
    cells[0].attrs.dwl = attrs.dwl;
    cells[0].attrs.dhl = attrs.dhl;
    return 1;
}
#endif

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
    .damage = damage, .settermprop = property, .sb_clear = clear,
#ifdef FCMCPVTERM_VERSION_MAJOR
    .sb_pushline4 = push, .sb_popline4 = pop
#else
    .sb_pushline = push_fixed, .sb_popline = pop_fixed
#endif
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
#ifdef FCMCPVTERM_VERSION_MAJOR
    bool reflow = MODERN_PROFILE && t->vt && columns != t->view.columns;
    if (reflow) remember_top(t);
#endif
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
#ifdef FCMCPVTERM_VERSION_MAJOR
        if (reflow && !t->failed) {
            if (t->view.history) reflow_history(t);
            restore_top(t);
        }
#endif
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
#ifdef FCMCPVTERM_VERSION_MAJOR
    vterm_screen_callbacks_has_pushline4(t->screen);
    vterm_screen_callbacks_has_popline4(t->screen);
    vterm_state_enable_grapheme_clusters(t->state, MODERN_PROFILE);
    vterm_screen_enable_reflow(t->screen, MODERN_PROFILE);
#endif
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

bool fcm_terminal_feed(FcmTerminal *t, const char *bytes, size_t count)
{
    if (fcm_terminal_failed(t) || !bytes) return false;
    if (setjmp(t->allocation_error)) return false;
    /* The engine owns the streaming decoder, including incomplete text.
     * OSC and DCS payloads must reach the parser byte for byte. */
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
    /* Erasing the end of a line may clear the next row's wrap flag without
     * causing any damage to its pixels. Keep metadata independent of IDs. */
    v->continuation = t->continuation;
    for (int y = 0; y < v->rows; ++y) {
        int row = y - v->offset;
        t->continuation[y] = row < 0
            ? t->lines[(t->next + HISTORY + row) % HISTORY].continuation
            : vterm_state_get_lineinfo(t->state, row)->continuation;
    }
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
                int room = line->cells[0].attrs.dwl ? v->columns / 2 : v->columns;
                src = x < line->columns && x < room ? line->cells[x] : blank();
                if (x + 1 == room && src.width == 2) src = blank();
                src.attrs.reverse ^= t->reversed;
            }
            else if (!vterm_screen_get_cell(t->screen, (VTermPos){row, x}, &src)) return NULL;
            FcmCell cell;
            if (src.chars[0] == UINT32_MAX && x && t->cells[i - 1].width == 2) {
                cell = t->cells[i - 1];
                cell.width = 0;
            } else {
                if (src.chars[0] == UINT32_MAX) {
                    src = blank();
                    src.attrs.reverse = t->reversed;
                }
                cell = resolve(src);
#ifdef FCMCPVTERM_VERSION_MAJOR
                if (src.cluster && !src.attrs.conceal) {
                    size_t n = vterm_screen_get_cluster(t->screen, &src, cell.chars, FCM_CELL_CHARS);
                    if (n > FCM_CELL_CHARS) cell.chars[FCM_CELL_CHARS - 1] = 0xfffd;
                }
#endif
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
