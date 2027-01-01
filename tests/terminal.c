#include "fcmcpux_terminal.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
/* No flag always tests the shipping profile, even on the development binary. */
static bool fcmcpvterm;
#define CHECK_KIND(expr, kind) do { ++checks; if (!(expr)) { \
    fprintf(stderr, "%s:%d: " kind "%s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)
#define CHECK(expr) CHECK_KIND(expr, "")
/* Only these specific assertions may account for a recorded difference.
 * A different failure in the same group must fail compare-engines. */
#define PROFILE_CHECK(expr) CHECK_KIND(expr, "profile: ")

typedef struct { char bytes[512]; size_t used; } Sink;

static void write_bytes(const char *bytes, size_t n, void *user)
{
    Sink *out = user;
    CHECK(out && n <= sizeof(out->bytes) - out->used);
    memcpy(out->bytes + out->used, bytes, n);
    out->used += n;
}

static const FcmTermView *feed(FcmTerminal *t, const char *s)
{
    CHECK(fcm_terminal_feed(t, s, strlen(s)));
    const FcmTermView *v = fcm_terminal_view(t, true);
    CHECK(v);
    return v;
}

static void expect(Sink *s, const char *bytes)
{
    CHECK(s->used == strlen(bytes));
    CHECK(!memcmp(s->bytes, bytes, s->used));
    s->used = 0;
}

static void model(void)
{
    Sink out = {0};
    CHECK(!fcm_terminal_create(-1, 2, write_bytes, &out));
    CHECK(!fcm_terminal_create(145, 33, NULL, NULL));
    CHECK(!fcm_terminal_view(NULL, false));
    FcmTerminal *t = fcm_terminal_create(145, 33, write_bytes, &out);
    CHECK(t && !fcm_terminal_resize(t, INT_MAX, 1));
    const FcmTermView *v = feed(t, "");
    CHECK(v->columns == 145 && v->rows == 33 && v->cells[0].cursor == FCM_CURSOR_BLOCK);
    CHECK(v->cells[0].fg == 0xaacfd1 && v->cells[0].bg == 0x05080d);
    uint32_t ids[145 * 33];
    memcpy(ids, v->ids, sizeof(ids));
    v = feed(t, "A");
    CHECK(v->cells[0].chars[0] == 'A' && v->cells[1].cursor == FCM_CURSOR_BLOCK);
    for (int i = 0; i < 145 * 33; ++i) CHECK((v->ids[i] != ids[i]) == (i < 2));
    memcpy(ids, v->ids, sizeof(ids));
    v = feed(t, "\rA");
    CHECK(!memcmp(ids, v->ids, sizeof(ids)));
    CHECK(!fcm_terminal_view(t, false)->cells[1].cursor);
    CHECK(v->cursor_row == 0 && v->cursor_col == 1);
    v = feed(t, "\033[6 q\033[2;5H");
    CHECK(v->cells[145 + 4].cursor == FCM_CURSOR_BAR);
    CHECK(v->cursor_row == 1 && v->cursor_col == 4);
    CHECK(fcm_terminal_view(t, false)->cells[145 + 4].cursor == FCM_CURSOR_BAR);
    v = feed(t, "\033[6n\033[?25l");
    expect(&out, "\033[2;5R");
    CHECK(!v->cells[145 + 4].cursor);
    CHECK(v->cursor_row == -1 && v->cursor_col == -1);
    v = feed(t, "\033[H\033[1;3;4;9;31;48;2;8;9;10mX\033[0;38;5;67mY"
                "\033[0;38;5;232mZ\033[38;2;12;45;201m:\033[0;7m!\033[0;8mX");
    CHECK(v->cells[0].fg == 0x798485 && v->cells[0].bg == 0x08090a);
    CHECK(v->cells[0].style == (FCM_BOLD | FCM_ITALIC | FCM_STRIKE));
    CHECK(v->cells[0].underline == 1);
    CHECK(v->cells[1].fg == 0x5f87af && v->cells[2].fg == 0x080808);
    CHECK(v->cells[3].fg == 0x0c2dc9);
    CHECK(v->cells[4].bg == 0xaacfd1 && v->cells[4].fg == 0x05080d);
    CHECK(v->cells[5].chars[0] == 0);
    v = feed(t, "\033[0m\033[?1049h\033[Halt");
    CHECK(v->alternate && v->cells[0].chars[0] == 'a');
    v = feed(t, "\033[?1049l");
    CHECK(!v->alternate && v->cells[0].chars[0] == 'X');
    v = feed(t, "\033[H\033[0;2;5;4:3;32;41mD\033[22;25;21mB\033[0m");
    CHECK(v->cells[0].style == (FCM_DIM | FCM_BLINK) && v->cells[0].underline == 3);
    CHECK(v->cells[0].fg == 0x838f8f && v->cells[0].bg == 0x5e696a);
    CHECK(!v->cells[1].style && v->cells[1].underline == 2);
    v = feed(t, "\033[2J\033[H");
    for (int i = 0; i < 145 * 33; ++i) CHECK(!v->cells[i].chars[0]);
    fcm_terminal_key(t, FCM_UP, 0);
    feed(t, "\033[?1h");
    fcm_terminal_key(t, FCM_UP, 0);
    fcm_terminal_key(t, FCM_F12, 0);
    fcm_terminal_key(t, FCM_TAB, FCM_SHIFT);
    fcm_terminal_key(t, FCM_BACKSPACE, 0);
    fcm_terminal_type(t, 'c', FCM_CTRL);
    fcm_terminal_type(t, 'i', FCM_CTRL);
    fcm_terminal_type(t, 'x', FCM_ALT);
    fcm_terminal_type(t, 0x4e2d, 0);
    fcm_terminal_type(t, 0xd800, 0);
    fcm_terminal_key(t, FCM_ENTER, 0);
    expect(&out, "\033[A\033OA\033[24~\033[Z\177\003\t\033x\xe4\xb8\xad\r");
    feed(t, "\033[?1004h");
    fcm_terminal_focus(t, true);
    fcm_terminal_focus(t, false);
    expect(&out, "\033[I\033[O");
    fcm_terminal_destroy(t);
}

static void inverse_colors(void)
{
    /* xterm.js WebGL resolves inverse video before applying bright ANSI
     * colors to the displayed foreground. Backgrounds retain their index. */
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(8, 2, write_bytes, &out);
    CHECK(t);
    const FcmCell *p = feed(t, "\033[1;7;31;42mI\033[27mB\033[7;49mD\033[39;41mR"
                               "\033[38;2;12;45;201;48;5;4mT\033[22mN")->cells;
    CHECK(p[0].fg == 0xb1bcbd && p[0].bg == 0x5e696a);
    CHECK(p[1].fg == 0x798485 && p[1].bg == 0x838f8f);
    CHECK(p[2].fg == 0x05080d && p[2].bg == 0x5e696a);
    CHECK(p[3].fg == 0x798485 && p[3].bg == 0xaacfd1);
    CHECK(p[4].fg == 0x9da8a8 && p[4].bg == 0x0c2dc9);
    CHECK(p[5].fg == 0x747f80 && p[5].bg == 0x0c2dc9);
    fcm_terminal_destroy(t);
}

static void check_video(const FcmTermView *v, int reversed)
{
    const FcmCell *p = v->cells;
    CHECK(p[0].chars[0] == 'A' && p[1].chars[0] == 'B');
    CHECK(p[0].fg == (reversed ? 0x05080d : 0xaacfd1));
    CHECK(p[0].bg == (reversed ? 0xaacfd1 : 0x05080d));
    CHECK(p[1].fg == p[0].bg && p[1].bg == p[0].fg);
    CHECK(!!(p[0].style & FCM_DEFAULT_BG) == !reversed);
    CHECK(!!(p[1].style & FCM_DEFAULT_BG) == reversed);
    /* Bold promotes the displayed foreground, including on a saved row. */
    CHECK(p[2].fg == (reversed ? 0xb1bcbd : 0x798485));
    CHECK(p[2].bg == (reversed ? 0x5e696a : 0x838f8f));
}

static void history_video(void)
{
    const char *mode[] = {"\033[?5l", "\033[?5h"};
    Sink out = {0};
    for (int before = 0; before <= 1; ++before) for (int after = 0; after <= 1; ++after) {
        FcmTerminal *t = fcm_terminal_create(6, 2, write_bytes, &out);
        CHECK(t);
        feed(t, mode[before]);
        feed(t, "A\033[7mB\033[0;1;31;42mC\033[0m\r\nD\r\nE");
        fcm_terminal_scroll(t, 1);
        const FcmTermView *v = feed(t, "");
        CHECK(v->offset == 1);
        check_video(v, before);
        uint32_t id = v->ids[0];
        v = feed(t, mode[after]);
        CHECK((v->ids[0] != id) == (before != after));
        check_video(v, after);
        CHECK(v->cells[6].fg == v->cells[0].fg);
        fcm_terminal_scroll(t, -1);
        feed(t, "");
        fcm_terminal_scroll(t, 1);
        check_video(feed(t, ""), after);
        CHECK(fcm_terminal_resize(t, 6, 3));
        v = feed(t, "");
        CHECK(!v->history && !v->offset);
        check_video(v, after);
        check_video(feed(t, mode[!after]), !after);
        fcm_terminal_destroy(t);
    }

    /* A shorter saved row needs new blanks in both the view and the
     * engine's resize buffer. They follow DECSCNM just like live cells. */
    FcmTerminal *t = fcm_terminal_create(6, 2, write_bytes, &out);
    CHECK(t);
    feed(t, "A\r\nB\r\nC\033[?5h");
    CHECK(fcm_terminal_resize(t, 8, 2));
    fcm_terminal_scroll(t, 1);
    const FcmTermView *v = feed(t, "");
    CHECK(v->offset == 1 && v->cells[7].bg == 0xaacfd1);
    CHECK(!(v->cells[7].style & FCM_DEFAULT_BG));
    CHECK(fcm_terminal_resize(t, 8, 3));
    v = feed(t, "");
    CHECK(!v->history && v->cells[7].bg == 0xaacfd1);
    CHECK(feed(t, mode[0])->cells[7].style & FCM_DEFAULT_BG);
    fcm_terminal_destroy(t);
}

static void backgrounds(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(12, 3, write_bytes, &out);
    CHECK(t);
    const FcmTermView *v = feed(t, "\033[?25lX");
    for (int i = 0; i < 36; ++i) CHECK(v->cells[i].style & FCM_DEFAULT_BG);
    uint32_t id = v->ids[0];
    /* Same glyph and RGB: only the source of the background changes. */
    v = feed(t, "\r\033[48;2;5;8;13mX");
    CHECK(v->cells[0].bg == 0x05080d && !(v->cells[0].style & FCM_DEFAULT_BG));
    CHECK(v->ids[0] != id);
    id = v->ids[0];
    v = feed(t, "\r\033[49mX\033[7mY\033[0;40mZ\033[0;8m?\033[0;31m中\033[48;5;0m中\033[0m");
    CHECK(v->ids[0] != id && v->cells[0].bg == 0x05080d);
    CHECK(!v->cells[3].chars[0] && v->cells[4].width == 2 && !v->cells[5].width);
    const bool defaults[] = {true,false,false,true,true,true,false,false,true,true,true,true};
    for (int i = 0; i < 12; ++i) CHECK(!!(v->cells[i].style & FCM_DEFAULT_BG) == defaults[i]);
    v = feed(t, "\033[?1049h\033[H\033[42m\033[2J\033[49mA");
    CHECK(v->alternate && (v->cells[0].style & FCM_DEFAULT_BG));
    CHECK(!(v->cells[35].style & FCM_DEFAULT_BG));
    v = feed(t, "\033[?1049l\033[3;1H\r\n");
    CHECK(v->history == 1 && fcm_terminal_resize(t, 16, 3));
    fcm_terminal_scroll(t, 1);
    v = feed(t, "");
    CHECK(v->offset == 1 && v->cells[0].chars[0] == 'X');
    for (int i = 0; i < 16; ++i) CHECK(!!(v->cells[i].style & FCM_DEFAULT_BG) == (i >= 12 || defaults[i]));
    fcm_terminal_scroll(t, -1);
    CHECK(fcm_terminal_resize(t, 16, 4));
    v = feed(t, "");
    CHECK(!v->history && v->cells[0].chars[0] == 'X');
    for (int i = 0; i < 16; ++i) CHECK(!!(v->cells[i].style & FCM_DEFAULT_BG) == (i >= 12 || defaults[i]));
    fcm_terminal_destroy(t);
    /* Trailing blanks belong to the row even when they contribute no text
     * to reflow. Compare the explicit/default bit as well as both colors. */
    const char *blanks[] = {
        "x\033[44m\033[K\033[0m", "x\033[44m", "x\033[44m\033[2X\033[0m",
        "x\033[7m", "x\033[?5h\033[44m\033[K\033[0m", "x\033[48;2;5;8;13m\033[K\033[0m",
        "\033[44m\033[2K\033[0m", "\033#6x\033[44m\033[K\033[0m"
    };
    for (size_t i = 0; i < sizeof blanks / sizeof *blanks; ++i)
        for (int alt = 0; alt < 2; ++alt) {
            t = fcm_terminal_create(8, 3, write_bytes, &out);
            CHECK(t);
            if (alt) feed(t, "\033[?1049h");
            feed(t, "\033[?25l");
            FcmCell row[8];
            memcpy(row, feed(t, blanks[i])->cells, sizeof row);
            const int sizes[][2] = {{8,4}, {8,2}, {12,3}, {8,3}};
            for (size_t j = 0; j < sizeof sizes / sizeof *sizes; ++j) {
                CHECK(fcm_terminal_resize(t, sizes[j][0], sizes[j][1]));
                v = feed(t, "");
                int visible = blanks[i][0] == '\033' && blanks[i][1] == '#' ? 4 : 8;
                CHECK(!memcmp(row, v->cells, (size_t)visible * sizeof *row));
            }
            fcm_terminal_destroy(t);
        }
    /* Restore a row saved at a different width, either during the width
     * change or later. Only the columns beyond the saved row are new. */
    for (int width = 3; width <= 9; ++width) for (int later = 0; later <= 1; ++later) {
        t = fcm_terminal_create(6, 2, write_bytes, &out);
        CHECK(t && feed(t, "X\033[44m\033[K\033[0m\r\nD\r\nE")->history == 1);
        if (later) CHECK(fcm_terminal_resize(t, width, 2));
        CHECK(fcm_terminal_resize(t, width, 3));
        v = feed(t, "");
        CHECK(!v->history && v->cells[0].chars[0] == 'X');
        for (int x = 1; x < width; ++x)
            CHECK(v->cells[x].bg == (x < 6 ? 0x747f80 : 0x05080d));
        fcm_terminal_destroy(t);
    }
    puts("PASS: default and explicit backgrounds, inverse, conceal, wide cells, alternate and history padding");
}

static void chunks(void)
{
    const char bytes[] = "e\xcc\x81\xe4\xb8\xad" "\033[38;2;12;87;36mA\033[0m"
                         "\r\n\033(0lqk\033(B\033[5;19HZ";
    FcmCell ref[20 * 5];
    for (size_t cut = 0; cut < sizeof(bytes); ++cut) {
        Sink out = {0};
        FcmTerminal *t = fcm_terminal_create(20, 5, write_bytes, &out);
        CHECK(t && fcm_terminal_feed(t, bytes, cut));
        CHECK(fcm_terminal_view(t, true));
        const FcmTermView *v = feed(t, bytes + cut);
        if (!cut) memcpy(ref, v->cells, sizeof(ref));
        for (int k = 0; k < 100; ++k) {
            const FcmCell *c = v->cells + k;
            if (memcmp(c, ref + k, sizeof(*c))) {
                fprintf(stderr, "cut=%zu cell=%d want=%x+%x/%x/%x/%d have=%x+%x/%x/%x/%d\n",
                        cut, k, ref[k].chars[0], ref[k].chars[1], ref[k].fg, ref[k].bg,
                        ref[k].cursor, c->chars[0], c->chars[1], c->fg, c->bg, c->cursor);
                break;
            }
        }
        CHECK(!memcmp(v->cells, ref, sizeof(ref)));
        CHECK(v->cells[0].chars[0] == 'e' && v->cells[0].chars[1] == 0x301);
        CHECK(v->cells[1].chars[0] == 0x4e2d && v->cells[1].width == 2);
        CHECK(v->cells[2].chars[0] == 0x4e2d && !v->cells[2].width);
        CHECK(v->cells[3].fg == 0x0c5724 && v->cells[20].chars[0] == 0x250c);
        CHECK(v->cells[98].chars[0] == 'Z');
        fcm_terminal_destroy(t);
    }
    printf("PASS: %zu split points across UTF-8 and VT sequences\n", sizeof(bytes));
}

static void margins(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(6, 2, write_bytes, &out);
    CHECK(t);
    /* Disabling DECAWM cancels a pending wrap, even with no cursor move. */
    feed(t, "header\r\n123456");
    const FcmTermView *v = feed(t, "\033[?7lY");
    CHECK(!v->history && !v->continuation[1] && v->cursor_col == 5);
    CHECK(v->cells[0].chars[0] == 'h' && v->cells[11].chars[0] == 'Y');
    /* A wide glyph that cannot fit leaves the last cell alone. It must
     * not become a target for REP or a combining mark. */
    v = feed(t, "\033c" "header\r\n\033[?7l12345中");
    CHECK(!v->history && !v->continuation[1] && v->cursor_row == 1 && v->cursor_col == 5);
    CHECK(!v->cells[11].chars[0] && v->cells[0].chars[0] == 'h');
    v = feed(t, "\033[2b");
    CHECK(!v->history && !v->cells[11].chars[0]);
    v = feed(t, "Z");
    CHECK(!v->history && v->cells[11].chars[0] == 'Z');
    /* Grapheme mode clears the remaining cell when the cluster cannot
     * fit, so the result is the same if a later scalar made it wide. */
    feed(t, "中");
    v = feed(t, "\u0301");
    PROFILE_CHECK(!v->history && v->cells[11].chars[0] == (fcmcpvterm ? 0 : 'Z'));
    CHECK(!v->cells[11].chars[1]);
    /* A split accent must never resurrect an erased or scrolled glyph. */
    feed(t, "e");
    CHECK(!feed(t, "\033[K\u0301")->cells[11].chars[0]);
    feed(t, "e");
    CHECK(!feed(t, "\033[S\u0301")->cells[11].chars[0]);
    fcm_terminal_destroy(t);

    const char *text[] = {"12345e\u0301", "1234中\u0301"};
    for (int wide = 0; wide <= 1; ++wide) for (int view = 0; view <= 1; ++view) {
        for (size_t cut = 0; cut <= strlen(text[wide]); ++cut) {
            t = fcm_terminal_create(6, 2, write_bytes, &out);
            CHECK(t);
            feed(t, "\033[?7l");
            CHECK(fcm_terminal_feed(t, text[wide], cut));
            if (view) CHECK(fcm_terminal_view(t, true));
            v = feed(t, text[wide] + cut);
            CHECK(!v->history && !v->cursor_row && v->cursor_col == 5 - wide);
            CHECK(v->cells[5].chars[0] == (wide ? 0x4e2d : 'e') && v->cells[5].chars[1] == 0x301);
            CHECK(v->cells[5 - wide].width == 1 + wide && v->cells[5].width == 1 - wide);
            fcm_terminal_destroy(t);
        }
    }
}

static void erase_wrap(void)
{
    Sink out = {0};
    const char *clear[] = {"\033c", "\033[2J\033[H", "\033[H\033[J", "\033[H\033[2K"};
    for (size_t i = 0; i < sizeof(clear)/sizeof(*clear); ++i) {
        FcmTerminal *t = fcm_terminal_create(6, 2, write_bytes, &out);
        CHECK(t);
        const FcmTermView *v = feed(t, "abcdefghi\r\nold");
        CHECK(v->history == 1 && v->continuation[0]);
        CHECK(feed(t, "\033[1;4H\033[K")->continuation[0]);
        feed(t, clear[i]);
        feed(t, "NEW");
        fcm_terminal_scroll(t, 1);
        v = feed(t, "");
        CHECK(v->offset == 1 && !v->continuation[1]);
        CHECK(v->cells[0].chars[0] == 'a' && v->cells[6].chars[0] == 'N');
        fcm_terminal_destroy(t);
    }
    /* The effective erase reaches the edge even when its argument only
     * covers the lead. Check ECH, EL and ED on a protected glyph too. */
    const char *cut[] = {"\033[3G\033[X", "\033[4G\033[X", "\033[3G\033[2X",
                         "\033[3G\033[1K", "\033[3G\033[1J"};
    for (size_t i = 0; i < sizeof cut / sizeof *cut; ++i) {
        FcmTerminal *t = fcm_terminal_create(4, 2, write_bytes, &out);
        CHECK(t && feed(t, "\033[1\"qAB中C\033[H")->continuation[1]);
        const FcmTermView *v = feed(t, cut[i]);
        CHECK(!v->continuation[1] && v->cells[4].chars[0] == 'C');
        CHECK(!v->cells[2].chars[0] && !v->cells[3].chars[0]);
        fcm_terminal_destroy(t);
    }
}

static void selective_erase(void)
{
    Sink out = {0};
    const char *erase[] = {"\033[?2K", "\033[?2J", "\033[?1K", "\033[?1J"};
    for (size_t i = 0; i < sizeof(erase)/sizeof(*erase); ++i) {
        for (int clusters = 0; clusters <= (int)fcmcpvterm; ++clusters) {
            FcmTerminal *t = fcm_terminal_create(6, 3, write_bytes, &out);
            CHECK(t);
            if (fcmcpvterm && !clusters) feed(t, "\033[?2027l");
            /* The erased neighbor and the combining target share a row. */
            feed(t, "x\033[1\"qe");
            const FcmTermView *v = feed(t, erase[i]);
            CHECK(!v->cells[0].chars[0] && v->cells[1].chars[0] == 'e');
            v = feed(t, "\u0301");
            CHECK(v->cells[1].chars[0] == 'e' && v->cells[1].chars[1] == 0x301);
            /* DECSCA sets protection for future glyphs. Extending a kept
             * glyph must preserve its original protection on the next erase. */
            feed(t, "a\033[2\"q");
            feed(t, erase[i]);
            v = feed(t, "\u0301b");
            CHECK(v->cells[2].chars[0] == 'a' && v->cells[2].chars[1] == 0x301);
            v = feed(t, erase[i]);
            CHECK(v->cells[2].chars[1] == 0x301 && !v->cells[3].chars[0]);
            feed(t, "\r\033[2\"qe");
            feed(t, erase[i]);
            CHECK(!feed(t, "\u0301")->cells[0].chars[0]);
            fcm_terminal_destroy(t);
        }
    }
    FcmTerminal *t = fcm_terminal_create(6, 3, write_bytes, &out);
    CHECK(t);
    /* DECSED clears one margin and preserves another in the same call. */
    const FcmTermView *v = feed(t, "abcd\033[1\"q中\033[2\"q123456Z");
    CHECK(v->continuation[1] && v->continuation[2]);
    v = feed(t, "\033[?2J");
    CHECK(v->continuation[1] && !v->continuation[2]);
    CHECK(v->cells[4].width == 2 && !v->cells[5].width && !v->cells[6].chars[0]);
    CHECK(!feed(t, "\033[2J")->continuation[1]);
    fcm_terminal_destroy(t);

    for (int protect = 0; protect <= 1; ++protect) {
        /* An erase ending on the lead or starting on the tail affects
         * the entire wide glyph, including the wrap at its right edge. */
        const char *cut[] = {"\033[1;5H\033[?1K", "\033[1;6H\033[?K",
                             "\033[1;5H\033[?1J", "\033[1;6H\033[?J"};
        for (size_t i = 0; i < sizeof(cut)/sizeof(*cut); ++i) {
            t = fcm_terminal_create(6, 2, write_bytes, &out);
            CHECK(t);
            if (protect) feed(t, "\033[1\"q");
            CHECK(feed(t, "abcd中Z")->continuation[1]);
            v = feed(t, cut[i]);
            CHECK(v->continuation[1] == protect);
            CHECK(v->cells[4].width == 1 + protect && v->cells[5].width == 1 - protect);
            CHECK(v->cells[4].chars[0] == (protect ? 0x4e2d : 0));
            fcm_terminal_destroy(t);
        }

        t = fcm_terminal_create(6, 2, write_bytes, &out);
        CHECK(t);
        if (protect) feed(t, "\033[1\"q");
        v = feed(t, "ABCDEFGHIJKL\r\n\033[H");
        CHECK(v->history == 1 && v->continuation[0]);
        uint32_t ids[12];
        memcpy(ids, v->ids, sizeof(ids));
        v = feed(t, "\033[?2K");
        CHECK(v->continuation[0] == protect);
        CHECK((!memcmp(ids, v->ids, sizeof(ids))) == protect);
        fcm_terminal_destroy(t);
    }

    /* Scrollback must round-trip DECSCA, including both halves of the
     * wide glyph at the wrap. Only the unprotected 'a' should disappear. */
    t = fcm_terminal_create(6, 2, write_bytes, &out);
    CHECK(t);
    CHECK(feed(t, "a\033[1\"qb\u0301cd中\033[2\"qef\r\nZ")->history == 1);
    if (fcmcpvterm) CHECK(fcm_terminal_resize(t, 4, 2));
    CHECK(fcm_terminal_resize(t, 6, 3));
    v = feed(t, "\033[H\033[?2K");
    CHECK(!v->history && !v->cells[0].chars[0]);
    CHECK(v->cells[1].chars[0] == 'b' && v->cells[1].chars[1] == 0x301);
    CHECK(v->cells[4].chars[0] == 0x4e2d && v->cells[4].width == 2 && !v->cells[5].width);
    CHECK(v->continuation[1] && v->cells[6].chars[0] == 'e');
    fcm_terminal_destroy(t);
}

static void protected_wraps(void)
{
    Sink out = {0};
    const char *erase[] = {"\033[?2J", "\033[?1J", "\033[H\033[?2K"};
    const int widths[] = {3, 4, 6, 80};
    const int heights[] = {2, 3, 24};
    for (size_t w = 0; w < sizeof(widths)/sizeof(*widths); ++w) {
        int cols = widths[w];
        char s[128];
        for (size_t h = 0; h < sizeof(heights)/sizeof(*heights); ++h) {
            for (int gap = 0; gap <= 1; ++gap) {
                snprintf(s, sizeof(s), "\033[1\"q%0*d中\u0301B", cols - 2 + gap, 1);
                for (size_t i = 0; i < sizeof(erase)/sizeof(*erase); ++i) {
                    FcmTerminal *t = fcm_terminal_create(cols, heights[h], write_bytes, &out);
                    CHECK(t && feed(t, s)->continuation[1]);
                    const FcmTermView *v = feed(t, erase[i]);
                    CHECK(v->continuation[1]);
                    const FcmCell *p = &v->cells[gap ? cols : cols - 2];
                    CHECK(p[0].width == 2 && !p[1].width && p[1].chars[1] == 0x301);
                    CHECK(p[2].chars[0] == 'B');
                    fcm_terminal_destroy(t);
                }
            }
            /* The abandoned half of a protected glyph must lose both
             * protection and style, whether the lead or tail was replaced. */
            for (int tail = 0; tail <= 1; ++tail) {
                FcmTerminal *t = fcm_terminal_create(cols, heights[h], write_bytes, &out);
                snprintf(s, sizeof(s), "\033[1\"q%0*d\033[1;44m中\033[0mC\033[2\"q\033[1;%dHX",
                         cols - 2, 1, cols - 1 + tail);
                CHECK(t);
                const FcmTermView *v = feed(t, s);
                const FcmCell *blank = &v->cells[cols - 1 - tail];
                CHECK(!blank->chars[0] && blank->width == 1 && blank->bg == 0x05080d);
                CHECK(blank->style == FCM_DEFAULT_BG && v->continuation[1]);
                v = feed(t, "\033[?2K");
                CHECK(!v->continuation[1] && v->cells[cols].chars[0] == 'C');
                fcm_terminal_destroy(t);
            }
        }
    }
    FcmTerminal *t = fcm_terminal_create(3, 2, write_bytes, &out);
    CHECK(t);
    const FcmTermView *v = feed(t, "\033[1\"qAB中\u0301\033[?2J\u0308");
    CHECK(v->continuation[1] && v->cells[3].chars[2] == 0x308);
    /* Send both rows through history and selectively erase them again. */
    CHECK(feed(t, "\r\nY\r\nZ")->history == 2);
    CHECK(fcm_terminal_resize(t, 3, 4));
    v = feed(t, "\033[H\033[?2J");
    CHECK(v->continuation[1] && v->cells[3].chars[2] == 0x308);
    fcm_terminal_destroy(t);
    /* Widening before a selective erase creates additional padding. Test
     * both an exact fill and an early wrap with live and restored rows. */
    for (int gap = 0; gap <= 1; ++gap) for (int saved = 0; saved <= 1; ++saved) {
        t = fcm_terminal_create(4, 2, write_bytes, &out);
        CHECK(t && feed(t, gap ? "\033[1\"qABC中" : "\033[1\"qAB中C")->continuation[1]);
        if (saved) CHECK(feed(t, "\r\nD\r\nE")->history == 2);
        CHECK(fcm_terminal_resize(t, 8, 4));
        v = feed(t, "\033[H\033[?2J\033[?2J");
        PROFILE_CHECK(v->continuation[1] == !fcmcpvterm);
        CHECK(v->cells[fcmcpvterm ? (gap ? 3 : 4) : 8].chars[0] == (gap ? 0x4e2d : 'C'));
        fcm_terminal_destroy(t);
    }
}

static void sync_output(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(6, 2, write_bytes, &out);
    CHECK(t);
    feed(t, "OLD\r\nOLD\033[?2026$p");
    expect(&out, "\033[?2026;0$y");
    const FcmTermView *v = feed(t, "\033[?2026h\033[HNEW\033[?2026$p");
    expect(&out, "\033[?2026;0$y");
    CHECK(v->cells[0].chars[0] == 'N' && v->cells[6].chars[0] == 'O');
    v = feed(t, "\r\nNEW\033[?2026l\033[?2026$p");
    expect(&out, "\033[?2026;0$y");
    CHECK(v->cells[6].chars[0] == 'N');
    fcm_terminal_destroy(t);
}

static void charsets(void)
{
    /* Exercise G0, G1 and a single shift alongside UTF-8, including a
     * combining character after a mapped glyph and a wide character. */
    const char bytes[] = "\033(0éq\u0301中x\033(Bq\033)A\016é#\017#\033*0\033Nqq";
    const uint32_t want[] = {0xe9,0x2500,0x4e2d,0x4e2d,0x2502,'q',0xe9,0xa3,'#',0x2500,'q'};
    Sink out = {0};
    for (size_t cut = 0; cut <= sizeof(bytes); ++cut) {
        FcmTerminal *t = fcm_terminal_create(24, 3, write_bytes, &out);
        CHECK(t);
        if (cut == sizeof(bytes)) {
            for (size_t i = 0; i < sizeof(bytes)-1; ++i) {
                CHECK(fcm_terminal_feed(t, bytes+i, 1));
                CHECK(fcm_terminal_view(t, true));
            }
        } else {
            CHECK(fcm_terminal_feed(t, bytes, cut));
            CHECK(fcm_terminal_feed(t, bytes+cut, sizeof(bytes)-1-cut));
        }
        const FcmTermView *v = fcm_terminal_view(t, true);
        CHECK(v && v->cursor_col == 11 && v->cursor_row == 0);
        for (int i = 0; i < 11; ++i) CHECK(v->cells[i].chars[0] == want[i]);
        CHECK(v->cells[1].chars[1] == 0x301 && v->cells[2].width == 2 && !v->cells[3].width);
        fcm_terminal_destroy(t);
    }

    FcmTerminal *t = fcm_terminal_create(64, 20, write_bytes, &out);
    CHECK(t);
    /* A replacement can fill the final output slot of the decoder batch.
     * The terminating ASCII byte belongs to the next batch. */
    char run[1025];
    memset(run, 'a', sizeof(run)-2);
    run[1023] = (char)0xe2;
    run[1024] = 'X';
    CHECK(fcm_terminal_feed(t, run, sizeof(run)));
    const FcmTermView *v = fcm_terminal_view(t,true);
    CHECK(v && v->cells[1023].chars[0] == 0xfffd && v->cells[1024].chars[0] == 'X');
    v = feed(t, "\033cA\xe2");
    CHECK(v->cursor_col == 1);
    v = feed(t, "\033[31m\x82\xacZ");
    CHECK(v->cells[1].chars[0] == 0xfffd && v->cells[2].chars[0] == 0xfffd);
    /* fcmcpvterm also emits a replacement for the interrupted lead byte,
     * in the color in effect before SGR. */
    if (fcmcpvterm) CHECK(v->cells[1].fg == 0xaacfd1 && v->cells[3].chars[0] == 0xfffd);
    int z = fcmcpvterm ? 4 : 3;
    PROFILE_CHECK(v->cells[z].chars[0] == 'Z' && v->cells[z].fg == 0x5e696a);
    v = feed(t, "\xe2\033c\x82\xacQ");
    CHECK(v->cells[0].chars[0] == 0xfffd && v->cells[1].chars[0] == 0xfffd);
    CHECK(v->cells[2].chars[0] == 'Q' && v->cells[2].fg == 0xaacfd1);
    /* Raw legacy decoder values outside Unicode never reach the view. */
    v = feed(t, "\033cA\xf7\xbf\xbf\xbf\xf8\x88\x80\x80\x80\xfd\xbf\xbf\xbf\xbf\xbf\033[2bZ");
    CHECK(v->cells[0].chars[0] == 'A' && v->cells[6].chars[0] == 'Z');
    for (int i = 1; i <= 5; ++i) CHECK(v->cells[i].chars[0] == 0xfffd);
    fcm_terminal_destroy(t);
    puts("PASS: streaming UTF-8, designated charsets, decoder capacity and interrupted characters");
}

static void reset_screens(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(10, 3, write_bytes, &out);
    CHECK(t);
    const FcmTermView *v = feed(t, "old\r\nmain\r\nB\r\nC\033[?1049h\033[Halt\033[!p\033[?1047$p");
    CHECK(v->alternate && v->history == 1 && v->cells[0].chars[0] == 'a');
    expect(&out, "\033[?1047;1$y");
    CHECK(fcm_terminal_resize(t, 12, 3));
    v = feed(t, "\033[?5h\033(0\033c\033[?1047$p\033[?5$pq");
    expect(&out, "\033[?1047;2$y\033[?5;2$y");
    CHECK(!v->alternate && !v->offset && v->history == 1);
    CHECK(v->cursor_row == 0 && v->cursor_col == 1 && v->cells[0].chars[0] == 'q');
    for (int i = 1; i < 36; ++i) CHECK(!v->cells[i].chars[0]);
    v = feed(t, "\r\n2\r\n3\r\n4");
    CHECK(v->history == 2);
    fcm_terminal_scroll(t, 2);
    v = feed(t, "");
    CHECK(v->offset == 2 && v->cells[0].chars[0] == 'o' && v->cells[12].chars[0] == 'q');
    v = feed(t, "\033[?1047h\033[Halt\033[?1047l");
    CHECK(!v->alternate && !v->offset && v->cells[0].chars[0] == '2');
    v = feed(t, "\033[2;3H\033[31m\033[?25l\0337\033c\0338X");
    CHECK(v->cursor_row == 0 && v->cursor_col == 1 && v->cells[0].chars[0] == 'X');
    CHECK(v->cells[0].fg == 0xaacfd1 && v->cells[1].cursor == FCM_CURSOR_BLOCK);
    fcm_terminal_destroy(t);
    puts("PASS: soft reset keeps the active screen; hard reset restores primary and scrollback");
}

static int number(const FcmTermView *v, int row)
{
    int n = 0;
    for (int i = 0; i < 5; ++i) n = n * 10 + (int)v->cells[row * v->columns + i].chars[0] - '0';
    return n;
}

static void history(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(20, 5, write_bytes, &out);
    for (int i = 0; i < 12000; ++i) {
        char line[64];
        int n = snprintf(line, sizeof(line), "\033[3%dm%05d\033[0m\r\n", i % 8, i);
        CHECK(fcm_terminal_feed(t, line, n));
    }
    const FcmTermView *v = feed(t, "");
    CHECK(v->history == 1500 && number(v, 0) == 11996 && number(v, 3) == 11999);
    fcm_terminal_scroll(t, INT_MAX);
    v = feed(t, "");
    CHECK(v->offset == 1500 && number(v, 0) == 10496);
    fcm_terminal_scroll(t, -5);
    v = feed(t, "12000\r\n");
    CHECK(v->offset == 1496 && number(v, 0) == 10501);
    fcm_terminal_scroll(t, INT_MIN);
    v = feed(t, "\033[?1049h1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n");
    fcm_terminal_scroll(t, 2);
    v = feed(t, "");
    CHECK(v->alternate && !v->offset);
    v = feed(t, "\033[?1049l");
    CHECK(v->history == 1500 && number(v, 3) == 12000);
    CHECK(fcm_terminal_resize(t, 25, 8));
    v = feed(t, "");
    CHECK(v->history == 1497 && number(v, 0) == 11994 && number(v, 6) == 12000);
    CHECK(fcm_terminal_resize(t, 10, 4));
    v = feed(t, "");
    CHECK(v->history == 1500 && number(v, 2) == 12000);
    fcm_terminal_scroll(t, 10);
    fcm_terminal_type(t, 'z', 0);
    CHECK(!fcm_terminal_view(t, true)->offset);
    v = feed(t, "\033[3J");
    CHECK(!v->history);
    fcm_terminal_destroy(t);
    puts("PASS: 12000 colored lines, 1500-line ring, anchored scrolling, resize and clear");
}

/* Fill every row with independently identifiable wide, styled text. Leave
 * an older line in history so a dropped push cannot masquerade as a fix. */
static void buffers(void)
{
    Sink out = {0};
    int cases = 0;
    for (int alt = 0; alt <= 1; ++alt) {
        for (int h = 4; h <= 33; ++h) for (int small = 2; small < h; ++small) {
            FcmTerminal *t = fcm_terminal_create(10, h, write_bytes, &out);
            CHECK(t);
            feed(t, "previous");
            for (int i = 0; i < h; ++i) {
                char text[40];
                snprintf(text, sizeof(text), "\r\n\033[1;31mM%02d中\033[0m", i);
                feed(t, text);
            }
            if (alt) {
                feed(t, "\033[?1049h\033[Halt");
                for (int i = 1; i < h; ++i) feed(t, "\r\nalt");
            }
            CHECK(fcm_terminal_resize(t, 8, small));
            const FcmTermView *v = feed(t, alt ? "\033[?1049l" : "");
            CHECK(!v->alternate && v->history == 1 + h - small);
            fcm_terminal_scroll(t, INT_MAX);
            CHECK(feed(t, "")->cells[0].chars[0] == 'p');
            fcm_terminal_scroll(t, INT_MIN);
            CHECK(fcm_terminal_resize(t, 10, h));
            v = feed(t, "");
            CHECK(v->history == 1);
            for (int i = 0; i < h; ++i) {
                const FcmCell *p = v->cells + i * 10;
                CHECK(p[0].chars[0] == 'M' && p[1].chars[0] == (unsigned)('0' + i/10) &&
                      p[2].chars[0] == (unsigned)('0' + i%10));
                CHECK(p[3].width == 2 && !p[4].width && p[4].chars[0] == 0x4e2d);
                CHECK(p[3].style & FCM_BOLD);
            }
            fcm_terminal_destroy(t);
            ++cases;
        }
    }
    printf("PASS: %d primary/alternate resize and grow-back cases\n", cases);
}

static void wide_erase(void)
{
    Sink out = {0};
    const int widths[] = {4, 6, 8, 12, 20, 40, 80, 145};
    const char *glyphs[] = {"中", "語", "京", "界"};
    const char *styles[] = {"4", "7", "9", "0", "1;4;7;44"};
    int cases = 0;
    for (size_t w = 0; w < sizeof widths / sizeof *widths; ++w)
        for (size_t g = 0; g < sizeof glyphs / sizeof *glyphs; ++g)
            for (size_t s = 0; s < sizeof styles / sizeof *styles; ++s)
                for (int col = 2; col <= 3; ++col) {
                    FcmTerminal *t = fcm_terminal_create(widths[w], 2, write_bytes, &out);
                    char seq[64];
                    snprintf(seq, sizeof seq, "A%sB\033[%dG\033[%sm", glyphs[g], col, styles[s]);
                    CHECK(t && feed(t, seq)->cells[1].width == 2);
                    const FcmCell *p = feed(t, "\033[X")->cells;
                    CHECK(p[0].chars[0] == 'A' && p[3].chars[0] == 'B');
                    for (int k = 1; k <= 2; ++k) {
                        CHECK(!p[k].chars[0] && p[k].width == 1 && !p[k].underline);
                        CHECK(p[k].style == (s == 4 ? 0 : FCM_DEFAULT_BG));
                        CHECK(p[k].fg == 0xaacfd1 && p[k].bg == (s == 4 ? 0x747f80 : 0x05080d));
                    }
                    fcm_terminal_destroy(t);
                    ++cases;
                }
    printf("PASS: %d partial erases with expected colors, decoration and neighbors\n", cases);
}

static void double_width(void)
{
    Sink out = {0};
    /* A new rendition, vertical control or saved cursor can land on a
     * shorter row without passing through the ordinary CSI movement path. */
    const char *moves[] = {"", "\033[2;99H\033M", "\033[2;99H\033[A",
                           "\033[2;99H\033[?6h\033[1;99H", "\0338"};
    for (int w = 6; w <= 83; ++w)
        for (int mode = 3; mode <= 6; ++mode) if (mode != 5)
            for (size_t i = 0; i < sizeof moves / sizeof *moves; ++i) {
                FcmTerminal *t = fcm_terminal_create(w, 3, write_bytes, &out);
                char seq[96];
                snprintf(seq, sizeof seq, "\033[1;99H\0337\033#%d%s\033[6n", mode, moves[i]);
                CHECK(t);
                const FcmTermView *v = feed(t, seq);
                CHECK(v->cursor_row == 0 && v->cursor_col == w / 2 - 1);
                snprintf(seq, sizeof seq, "\033[1;%dR", w / 2);
                expect(&out, seq);
                v = feed(t, "Z!");
                CHECK(v->cells[w / 2 - 1].chars[0] == 'Z' && v->cells[w].chars[0] == '!');
                fcm_terminal_destroy(t);
            }
    for (int w = 6; w <= 83; ++w) {
        char seq[64];
        snprintf(seq, sizeof seq, "\033#6%0*d", w / 2 - 1, 1);
        FcmTerminal *t = fcm_terminal_create(w, 3, write_bytes, &out);
        CHECK(t && feed(t, seq)->cursor_col == w / 2 - 1);
        CHECK(fcm_terminal_resize(t, w, 4));
        const FcmTermView *v = feed(t, "xy");
        CHECK(v->cells[w / 2 - 1].chars[0] == 'x' && v->cells[w].chars[0] == 'y');
        CHECK(v->continuation[1] && v->cursor_row == 1 && v->cursor_col == 1);
        fcm_terminal_destroy(t);
    }
    for (int saved = 0; saved <= 1; ++saved) {
        FcmTerminal *t = fcm_terminal_create(8, 2, write_bytes, &out);
        CHECK(t && feed(t, "\033#6AB\033[44m中\033[0m")->cells[2].width == 2);
        if (saved) CHECK(feed(t, "\r\nC\r\nD")->history == 1);
        feed(t, "\033[31;44m");
        CHECK(fcm_terminal_resize(t, 6, 3));
        const FcmTermView *v = feed(t, "");
        CHECK(!v->history && v->cells[1].chars[0] == 'B');
        CHECK(!v->cells[2].chars[0] && v->cells[2].style == FCM_DEFAULT_BG);
        CHECK(!v->cells[3].chars[0] && v->cells[3].width == 1);
        for (int x = 2; x < 6; ++x)
            CHECK(v->cells[x].style == FCM_DEFAULT_BG && v->cells[x].bg == 0x05080d);
        v = feed(t, "\033[1;3Hxy");
        CHECK(v->cells[2].chars[0] == 'x' && v->cells[6].chars[0] == 'y' && v->continuation[1]);
        fcm_terminal_destroy(t);
    }
}

static void wide_edits(void)
{
    Sink out = {0};
    const int widths[] = {6, 8, 20, 80, 145};
    const char *glyphs[] = {"中", "界", "東", "語"};
    int cases = 0;
    for (size_t w = 0; w < sizeof widths / sizeof *widths; ++w) {
        int cols = widths[w], starts[] = {1, 2, cols - 3};
        for (size_t g = 0; g < sizeof glyphs / sizeof *glyphs; ++g) {
            for (size_t j = 0; j < sizeof starts / sizeof *starts; ++j) {
                int col = starts[j];
                char text[64];
                int edit = snprintf(text, sizeof text, "\033[%dGa%sb", col, glyphs[g]);
                int len = edit + snprintf(text + edit, sizeof text - edit, "\033[%dG\033[Pc", col + 1);
                for (int mode = 0; mode < 3; ++mode) {
                    FcmTerminal *t = fcm_terminal_create(cols, 3, write_bytes, &out);
                    CHECK(t);
                    if (mode == 0) feed(t, text);
                    if (mode == 1) {
                        for (int i = 0; i < len; ++i) {
                            CHECK(fcm_terminal_feed(t, text + i, 1));
                            CHECK(fcm_terminal_view(t, true));
                        }
                    }
                    if (mode == 2) {
                        CHECK(fcm_terminal_feed(t, text, edit));
                        CHECK(fcm_terminal_feed(t, text + edit, len - edit - 1));
                        const FcmCell *p = fcm_terminal_view(t, true)->cells + col - 1;
                        CHECK(p[0].chars[0] == 'a' && !p[1].chars[0] && p[2].chars[0] == 'b');
                        feed(t, "c");
                    }
                    const FcmCell *p = fcm_terminal_view(t, true)->cells + col - 1;
                    CHECK(p[0].chars[0] == 'a' && p[1].chars[0] == 'c' && p[2].chars[0] == 'b');
                    CHECK(p[0].width == 1 && p[1].width == 1 && p[2].width == 1);
                    fcm_terminal_destroy(t);
                    ++cases;
                }
            }
        }
    }
    FcmTerminal *t = fcm_terminal_create(8, 3, write_bytes, &out);
    CHECK(t);
    /* The tail of 京 must never combine with the discarded lead of 東. */
    const char *cuts[] = {"\033[P\033[P", "\033[2P", "\033[2X"};
    for (size_t i = 0; i < sizeof cuts / sizeof *cuts; ++i) {
        feed(t, "\r東京\033[2G");
        const FcmCell *p = feed(t, cuts[i])->cells;
        for (int k = 0; k < 4; ++k) CHECK(!p[k].chars[0] && p[k].width == 1);
    }
    const FcmCell *p = feed(t, "\ra中b\033[3G\033[44m\033[@")->cells;
    CHECK(p[0].chars[0] == 'a' && !p[1].chars[0] && p[1].bg == 0x747f80);
    CHECK(!p[2].chars[0] && !p[3].chars[0] && p[4].chars[0] == 'b');
    fcm_terminal_destroy(t);
    printf("PASS: %d wide edits, adjacent glyph deletion, erase and insertion\n", cases);
}

static void boundaries(void)
{
    Sink out = {0};
    const char *text[] = {"1234567éZ", "123456中́Z", "a👋🏽Z", "a👩‍💻Z",
                          "a\u0301\u0302\u0303\u0304\u0305\u0306\u0307Z",
                          "a\u0301\u0302\u0303\u0304\u0305\u0306\u0307\u0308\u0309Z"};
    for (size_t j = 0; j < sizeof(text)/sizeof(*text); ++j) {
        FcmCell expected[24];
        for (size_t i = 0; i <= strlen(text[j]); ++i) {
            FcmTerminal *t = fcm_terminal_create(8, 3, write_bytes, &out);
            CHECK(t && fcm_terminal_feed(t, text[j], i));
            CHECK(fcm_terminal_view(t, true));
            const FcmCell *p = feed(t, text[j] + i)->cells;
            if (!i) memcpy(expected, p, sizeof(expected));
            CHECK(!memcmp(p, expected, sizeof(expected)));
            if (j < 2) CHECK(p[7].chars[1] == 0x301 && p[8].chars[0] == 'Z');
            if (j == 2 || j == 3) {
                PROFILE_CHECK(p[1].width == (fcmcpvterm ? 2 : 1) && p[2].width == (fcmcpvterm ? 0 : 1));
                CHECK(p[3].chars[0] == 'Z');
                if (fcmcpvterm) {
                    CHECK(p[1].chars[1] == (j == 2 ? 0x1f3fd : 0x200d));
                    CHECK(p[1].chars[2] == (j == 2 ? 0 : 0x1f4bb));
                    CHECK(!memcmp(p[1].chars, p[2].chars, sizeof(p[1].chars)));
                }
            }
            if (j == 4) CHECK(p[0].chars[7] == 0x307);
            if (j == 5) CHECK(p[0].chars[7] == 0xfffd && p[1].chars[0] == 'Z');
            fcm_terminal_destroy(t);
        }
    }
    FcmTerminal *t = fcm_terminal_create(10, 3, write_bytes, &out);
    const FcmCell *p = feed(t, "中X\ra")->cells;
    CHECK(p[0].width == 1 && !p[1].chars[0] && p[2].chars[0] == 'X');
    p = feed(t, "\r中X\033[2Gb")->cells;
    CHECK(!p[0].chars[0] && p[1].chars[0] == 'b');
    feed(t, "\rABCDEFGHIJ\r\n000\r\n111\r\n222");
    CHECK(fcm_terminal_resize(t, 5, 3) && fcm_terminal_resize(t, 10, 4));
    p = feed(t, "")->cells;
    for (int i = 0; i < 10; ++i) CHECK(p[i].chars[0] == (unsigned)('A' + i));
    fcm_terminal_destroy(t);
    for (int width = 3; width < 10; width += 2) {
        t = fcm_terminal_create(10, 3, write_bytes, &out);
        feed(t, "ab中文中文\r\n000\r\n111\r\n222");
        CHECK(fcm_terminal_resize(t, width, 3));
        fcm_terminal_scroll(t, INT_MAX);
        CHECK(feed(t, "")->cells[width - 1].width != 2);
        fcm_terminal_destroy(t);
    }
    /* An application can change cluster mode only on the modern profile. */
    t = fcm_terminal_create(10, 3, write_bytes, &out);
    CHECK(t);
    feed(t, "\033[?2027$p");
    expect(&out, fcmcpvterm ? "\033[?2027;1$y" : "\033[?2027;0$y");
    feed(t, "\033[?2027l\033[?2027$p");
    expect(&out, fcmcpvterm ? "\033[?2027;2$y" : "\033[?2027;0$y");
    p = feed(t, "\033[?2027h\033[?2027$p👩‍💻")->cells;
    expect(&out, fcmcpvterm ? "\033[?2027;1$y" : "\033[?2027;0$y");
    CHECK(p[0].width == (fcmcpvterm ? 2 : 1));
    fcm_terminal_destroy(t);
}

static void combined_scalars(void)
{
    Sink out = {0};
    const char *marks = "\u0301\u0302\u0303\u0304\u0305\u0306\u0307\u0308\u0309";
    for (int n = 6; n <= 10; ++n) {
        char text[64];
        /* Each of these UTF-8 marks is two bytes. Split within them too. */
        snprintf(text, sizeof(text), "\033[?2027la%.*s", 2 * (n - 1), marks);
        for (size_t cut = 0; cut <= strlen(text); ++cut) {
            FcmTerminal *t = fcm_terminal_create(8, 2, write_bytes, &out);
            CHECK(t && fcm_terminal_feed(t, text, cut) && fcm_terminal_view(t, true));
            const FcmCell *p = feed(t, text + cut)->cells;
            CHECK(p->chars[0] == 'a');
            for (int i = 1; i < FCM_CELL_CHARS; ++i) {
                unsigned expected = i < n ? 0x300u + i : 0;
                if (i == FCM_CELL_CHARS - 1 && n > FCM_CELL_CHARS) expected = 0xfffd;
                CHECK(p->chars[i] == expected);
            }
            uint32_t expected[FCM_CELL_CHARS];
            memcpy(expected, p->chars, sizeof(expected));
            p = feed(t, "\033[2b")->cells;
            CHECK(!memcmp(p[2].chars, expected, sizeof(expected)));
            feed(t, "\033[?2027h\r\nB\r\nC");
            fcm_terminal_scroll(t, 1);
            p = feed(t, "")->cells;
            CHECK(!memcmp(p[0].chars, expected, sizeof(expected)));
            CHECK(fcm_terminal_resize(t, 8, 3));
            p = feed(t, "")->cells;
            CHECK(!memcmp(p[2].chars, expected, sizeof(expected)));
            fcm_terminal_destroy(t);
        }
    }
}

static void saved_cursor(void)
{
    Sink out = {0};
    for (int large = 0; large <= 1; ++large) {
        int w = large ? 80 : 5, h = large ? 24 : 3;
        char s[160];
        FcmTerminal *t = fcm_terminal_create(w, h, write_bytes, &out);
        CHECK(t);
        snprintf(s, sizeof(s), "%0*d\033[?1049h\033[H\033[?1049l!\033[6n", w, 1);
        const FcmTermView *v = feed(t, s);
        PROFILE_CHECK(v->cursor_row == (fcmcpvterm ? 1 : 0));
        CHECK(!v->alternate && v->cells[fcmcpvterm ? w : w - 1].chars[0] == '!');
        snprintf(s, sizeof(s), "\033[1;%dR", w);
        expect(&out, fcmcpvterm ? "\033[2;2R" : s);
        snprintf(s, sizeof(s), "\033ctop\033[%dH\033[?1049h", h);
        CHECK(feed(t, s)->alternate && fcm_terminal_resize(t, w, h - 1));
        v = feed(t, "\033[?1049l");
        CHECK(!v->alternate && v->cursor_row == h - 2);
        CHECK(v->history == (int)fcmcpvterm && v->cells[0].chars[0] == (fcmcpvterm ? 0 : 't'));
        fcm_terminal_destroy(t);
    }
    FcmTerminal *t = fcm_terminal_create(8, 2, write_bytes, &out);
    CHECK(t);
    const FcmCell *p = feed(t, "e\033[!p\u0301\033[2b")->cells;
    CHECK(p[0].chars[1] == (fcmcpvterm ? 0 : 0x301));
    CHECK(p[2].chars[0] == (fcmcpvterm ? 0 : 'e') && p[2].chars[1] == p[0].chars[1]);
    p = feed(t, "\033c\0337\033[1\"q\0338X\033[?2K")->cells;
    CHECK(p[0].chars[0] == (fcmcpvterm ? 0 : 'X'));
    p = feed(t, "\033c\0337\033(0\0338q")->cells;
    CHECK(p[0].chars[0] == (fcmcpvterm ? 'q' : 0x2500));
    fcm_terminal_destroy(t);

    t = fcm_terminal_create(4, 2, write_bytes, &out);
    CHECK(t && feed(t, "\033[1\"qAB\033[44m中\033[0mC\r\nD")->history == 1);
    CHECK(fcm_terminal_resize(t, 3, 3));
    p = feed(t, "")->cells;
    CHECK(!p[2].chars[0] && p[2].bg == 0x05080d && p[2].style == FCM_DEFAULT_BG);
    const FcmTermView *v = feed(t, "\033[H\033[?2K");
    CHECK(v->continuation[1] == fcmcpvterm && v->cells[3].chars[0] == (fcmcpvterm ? 0x4e2d : 'C'));
    fcm_terminal_destroy(t);
    /* A cropped history row can look exactly like an early wrap. */
    if (!fcmcpvterm) {
        t = fcm_terminal_create(4, 2, write_bytes, &out);
        CHECK(t && feed(t, "\033[1\"qAB\033[44m中\033[0mC")->continuation[1]);
        CHECK(fcm_terminal_resize(t, 3, 3));
        p = feed(t, "")->cells;
        CHECK(!p[2].chars[0] && p[2].bg == 0x05080d && p[2].style == FCM_DEFAULT_BG);
        v = feed(t, "\033[H\033[?2K");
        CHECK(!v->continuation[1] && v->cells[3].chars[0] == 'C');
        fcm_terminal_destroy(t);

        t = fcm_terminal_create(4, 2, write_bytes, &out);
        CHECK(t && feed(t, "\033[1\"q中中中中\r\nY\r\nZ")->history == 2);
        CHECK(fcm_terminal_resize(t, 3, 5));
        v = feed(t, "\033[H\033[?2K");
        CHECK(!v->continuation[1] && !v->cells[2].chars[0] && v->cells[3].width == 2);
        fcm_terminal_destroy(t);

        /* A restored fixed row is padded with default blanks, even if
         * the active pen changed after that row entered history. */
        t = fcm_terminal_create(8, 2, write_bytes, &out);
        CHECK(t && feed(t, "old\r\n\033[33;44m\r\n")->history == 1);
        CHECK(fcm_terminal_resize(t, 11, 6));
        v = feed(t, "");
        CHECK(!v->history && v->cells[0].chars[0] == 'o');
        for (int col = 8; col < 11; ++col)
            CHECK(!v->cells[col].chars[0] && v->cells[col].bg == 0x05080d &&
                  v->cells[col].style == FCM_DEFAULT_BG);
        fcm_terminal_destroy(t);

        /* Inserting a blank discards 京 on the last row. That empty row
         * can be dropped on shrink without pushing A into history. */
        t = fcm_terminal_create(2, 4, write_bytes, &out);
        CHECK(t && feed(t, "A B東京\033[@\033[?1049h")->alternate);
        CHECK(fcm_terminal_resize(t, 13, 3));
        v = feed(t, "\033[?1049l");
        CHECK(!v->alternate && !v->history && v->cells[0].chars[0] == 'A');
        CHECK(v->cells[13].chars[0] == 'B' && v->cells[26].chars[0] == 0x6771);
        fcm_terminal_destroy(t);
    }
}

static void mode_reports(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(5, 3, write_bytes, &out);
    CHECK(t);
    feed(t, "\033[?1049$p\033[4$p\033[20$p");
    PROFILE_CHECK(out.used == strlen(fcmcpvterm ? "\033[?1049;2$y\033[4;2$y\033[20;2$y" : "\033[?1049;0$y"));
    expect(&out, fcmcpvterm ? "\033[?1049;2$y\033[4;2$y\033[20;2$y" : "\033[?1049;0$y");
    feed(t, "\033[?1;1049h\033[?1$p\033[?1049$p\033[?1049l");
    expect(&out, fcmcpvterm ? "\033[?1;1$y\033[?1049;1$y" : "\033[?1;1$y\033[?1049;0$y");
    const FcmCell *p = feed(t, "\033[38:2::11:22:33;48:2::44:55:66mX")->cells;
    CHECK(p->fg == (fcmcpvterm ? 0x0b1621 : 0xff0b16));
    CHECK(p->bg == (fcmcpvterm ? 0x2c3742 : 0xff2c37));
    feed(t, "\033c\033[?69h\033[2;4s\033[1;2H\rX\033[6n");
    expect(&out, fcmcpvterm ? "\033[1;3R" : "\033[1;2R");
    const FcmTermView *v = feed(t, "\033cone\033[2;1Htwo\033[1;2r\033[3;1HABCDEF");
    CHECK(v->continuation[2] == !fcmcpvterm && v->cells[10].chars[0] == 'F');
    fcm_terminal_destroy(t);
}

static void cluster_history(void)
{
    /* The development engine stores only six scalars inline. Exercise the
     * rest of the public cell through history, restoration and conceal. */
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(8, 2, write_bytes, &out);
    CHECK(t);
    const char *s = "a\u0301\u0302\u0303\u0304\u0305\u0306\u0307";
    feed(t, s);
    feed(t, s);
    feed(t, "\u0308\033[8m");
    feed(t, s);
    feed(t, "\033[0m\r\nB\r\nC");
    fcm_terminal_scroll(t, 1);
    for (int restored = 0; restored < 2; ++restored) {
        if (restored) CHECK(fcm_terminal_resize(t, 8, 3));
        const FcmTermView *v = feed(t, "");
        CHECK(v->offset == 1 - restored && v->history == 1 - restored);
        const FcmCell *p = v->cells;
        CHECK(p[0].chars[0] == 'a' && p[0].chars[7] == 0x307);
        CHECK(p[1].chars[6] == 0x306 && p[1].chars[7] == 0xfffd);
        for (int i = 0; i < FCM_CELL_CHARS; ++i) CHECK(!p[2].chars[i]);
    }
    fcm_terminal_destroy(t);
}

static void reflow_history(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(8, 3, write_bytes, &out);
    CHECK(t);
    feed(t, "first\r\n\r\n12345678\033[7m9ABC\033[0m\r\nlast\r\na\r\nb\r\nc");
    fcm_terminal_scroll(t, 2);
    const FcmTermView *v = feed(t, "");
    CHECK(v->history == 5 && v->offset == 2 && v->cells[0].chars[0] == '9');
    /* The anchor is partway through a logical line, following a blank.
     * Reflow must move it to the row containing the old top-left glyph. */
    CHECK(fcm_terminal_resize(t, 4, 3));
    v = feed(t, "\033[?5h");
    CHECK(v->history == 7 && v->offset == 2 && v->continuation[0]);
    CHECK(v->cells[0].chars[0] == '9' && v->cells[0].bg == 0x05080d);
    CHECK(v->cursor_row == -1 && v->cursor_col == -1);
    CHECK(fcm_terminal_resize(t, 6, 3));
    v = feed(t, "");
    CHECK(v->history == 5 && v->offset == 2 && v->cells[0].chars[0] == '7');
    CHECK(v->cells[2].chars[0] == '9' && v->cells[2].bg == 0x05080d);
    CHECK(v->cells[0].bg == 0xaacfd1);
    CHECK(fcm_terminal_resize(t, 12, 3));
    v = feed(t, "\033[?5l");
    CHECK(v->history == 4 && v->offset == 2 && !v->continuation[0]);
    CHECK(v->cells[0].chars[0] == '1' && v->cells[8].chars[0] == '9');
    CHECK(v->cells[8].bg == 0xaacfd1 && v->cells[12].chars[0] == 'l');
    fcm_terminal_destroy(t);

    /* The old top may land exactly at the first live cell. There is no
     * hard break to count between the history prefix and that cell. */
    t = fcm_terminal_create(8, 2, write_bytes, &out);
    CHECK(t);
    feed(t, "12345678abcdefghI\r\nZ");
    fcm_terminal_scroll(t, 1);
    CHECK(feed(t, "")->cells[0].chars[0] == 'a');
    CHECK(fcm_terminal_resize(t, 4, 4));
    v = feed(t, "");
    CHECK(v->history == 2 && !v->offset && v->cells[0].chars[0] == 'a');
    fcm_terminal_destroy(t);

    /* Repacking saved rows can use a width the engine never pushed.
     * It must still make room for that width on a subsequent pop. */
    t = fcm_terminal_create(4, 2, write_bytes, &out);
    CHECK(t && feed(t, "12345678\r\nb\r\nc")->history == 2);
    CHECK(fcm_terminal_resize(t, 12, 2));
    CHECK(feed(t, "")->history == 1);
    CHECK(fcm_terminal_resize(t, 8, 2));
    CHECK(fcm_terminal_resize(t, 8, 3));
    v = feed(t, "");
    CHECK(!v->history && v->cells[0].chars[0] == '1' && v->cells[7].chars[0] == '8');
    CHECK(v->cells[8].chars[0] == 'b' && v->cells[16].chars[0] == 'c');
    fcm_terminal_destroy(t);

    /* Join two saved rows in history or directly on the screen. The empty
     * cells follow E without making the logical line take another row. */
    for (int later = 0; later <= 1; ++later) {
        t = fcm_terminal_create(4, 2, write_bytes, &out);
        CHECK(t && feed(t, "ABCDE\033[44m\033[K\033[0m\r\nF\r\nG")->history == 2);
        if (later) {
            CHECK(fcm_terminal_resize(t, 7, 2));
            fcm_terminal_scroll(t, 1);
            v = feed(t, "");
            CHECK(v->history == 1 && v->cells[4].chars[0] == 'E' && v->cells[6].bg == 0x747f80);
        }
        CHECK(fcm_terminal_resize(t, 7, 3));
        v = feed(t, "");
        CHECK(!v->history && v->cells[4].chars[0] == 'E' && v->cells[7].chars[0] == 'F');
        CHECK(v->cells[5].bg == 0x747f80 && v->cells[6].bg == 0x747f80);
        fcm_terminal_destroy(t);
    }

    /* The ring wraps on input and again when the saved lines expand. */
    t = fcm_terminal_create(10, 2, write_bytes, &out);
    CHECK(t);
    for (int i = 0; i < 1602; ++i) {
        char line[16];
        int n = snprintf(line, sizeof(line), "%05dABCDE\r\n", i);
        CHECK(fcm_terminal_feed(t, line, n));
    }
    fcm_terminal_scroll(t, 100);
    CHECK(number(feed(t, ""), 0) == 1501);
    CHECK(fcm_terminal_resize(t, 5, 2));
    v = feed(t, "");
    CHECK(v->history == 1500 && number(v, 0) == 1501 && v->continuation[1]);
    CHECK(v->cells[5].chars[0] == 'A' && v->cells[9].chars[0] == 'E');
    fcm_terminal_scroll(t, INT_MAX);
    CHECK(fcm_terminal_resize(t, 5, 3));
    v = feed(t, "");
    CHECK(v->offset == v->history && v->cursor_row == -1);
    CHECK(!feed(t, "\033[3J")->history);
    fcm_terminal_destroy(t);
}

static void repeat_glyphs(void)
{
    /* Reference: xterm.js 6, REP before any text, after a narrow/wide
     * character and across a width change. */
    const char *glyphs[] = {"", "x", "中"};
    Sink out = {0};
    for (int width = 0; width <= 2; ++width) for (int grow = 0; grow < 2; ++grow) {
        FcmTerminal *t = fcm_terminal_create(10, 4, write_bytes, &out);
        CHECK(t);
        feed(t, glyphs[width]);
        if (grow) CHECK(fcm_terminal_resize(t, 12, 4));
        const FcmCell *p = feed(t, "\033[2bZ")->cells;
        for (int i = 0; i < 3 * width; ++i) {
            CHECK(p[i].chars[0] == (width == 1 ? 'x' : 0x4e2d));
            CHECK(p[i].width == (i % width ? 0 : width));
        }
        CHECK(p[3 * width].chars[0] == 'Z' && p[3 * width + 1].cursor);
        fcm_terminal_destroy(t);
    }
    FcmTerminal *t = fcm_terminal_create(4, 4, write_bytes, &out);
    CHECK(t);
    const FcmCell *p = feed(t, "中\033[2b́Z")->cells;
    CHECK(p[2].width == 2);
    if (fcmcpvterm) CHECK(p[4].chars[0] == 'Z' && !p[5].chars[0]);
    else PROFILE_CHECK(p[4].chars[1] == 0x301 && p[6].chars[0] == 'Z');
    feed(t, "\033[H12中");
    CHECK(fcm_terminal_resize(t, 6, 4));
    p = feed(t, "Y")->cells;
    CHECK(p[2].width == 2 && !p[3].width && p[4].chars[0] == 'Y');
    /* Row-limited REP did not put the third wide glyph on row two. Set
     * up the same insertion and margin test on both engines. */
    if (fcmcpvterm) feed(t, "\033[2;1H中́Z");
    feed(t, "\033[3;4r\033[?6h");
    CHECK(fcm_terminal_resize(t, 6, 2));
    const FcmTermView *v = feed(t, "\033[H");
    CHECK(v->history == 1 && v->cells[0].cursor && v->cells[0].width == 2);
    p = feed(t, "\033[4h中")->cells;
    CHECK(p[0].width == 2 && !p[1].width && p[2].width == 2 && !p[3].width);
    CHECK(p[2].chars[1] == 0x301 && p[4].chars[0] == 'Z');
    fcm_terminal_scroll(t, 1);
    CHECK(feed(t, "")->cells[0].chars[0] == '1');
    fcm_terminal_destroy(t);
}

static void pending_resize(void)
{
    Sink out = {0};
    const int dims[][2] = {{4,3}, {80,24}, {145,33}};
    for (size_t size = 0; size < sizeof dims / sizeof *dims; ++size)
        for (int wide = 0; wide < 2; ++wide)
            for (int history = 0; history < 2; ++history)
                for (int delta = -1; delta <= 1; ++delta) {
                    int cols = dims[size][0], rows = dims[size][1];
                    FcmTerminal *t = fcm_terminal_create(cols, rows, write_bytes, &out);
                    CHECK(t);
                    for (int j = 0; j < rows - 1 + history; ++j) feed(t, "a\r\n");
                    char line[160];
                    snprintf(line, sizeof line, "%0*d%s", cols - 1 - wide, 1, wide ? "中" : "B");
                    const FcmTermView *v = feed(t, line);
                    CHECK(v->history == history && v->cursor_col == cols - 1 - wide);
                    CHECK(fcm_terminal_resize(t, cols, rows + delta));
                    v = feed(t, "Z");
                    int start = (v->rows - 1) * cols;
                    CHECK(v->cells[start - 1 - wide].chars[0] == (wide ? 0x4e2du : 'B'));
                    CHECK(v->cells[start - 1 - wide].width == 1 + wide);
                    CHECK(v->cells[start].chars[0] == 'Z' && v->continuation[v->rows - 1]);
                    CHECK(v->cursor_row == v->rows - 1 && v->cursor_col == 1);
                    fcm_terminal_destroy(t);
                }
}

static void wrapped(void)
{
    pending_resize();
    Sink out={0};
    FcmTerminal *t=fcm_terminal_create(8,4,write_bytes,&out);
    CHECK(t);
    /* Deliberate autowrap, dim wide glyph at the margin and a saved line. */
    const FcmTermView *v=feed(t,"old\r\n123456\033[2;3;4:3;5;32;41m中́\033[0m"
                              "second\r\nthird\r\nfour");
    CHECK(v->history==1);
    CHECK(!v->continuation[0] && v->continuation[1] &&
          !v->continuation[2] && !v->continuation[3]);
    FcmCell saved[32];
    memcpy(saved,v->cells,sizeof(saved));
    CHECK(saved[6].width==2 && !saved[7].width && saved[6].chars[1]==0x301);
    CHECK(saved[6].style==(FCM_DIM|FCM_BLINK|FCM_ITALIC) && saved[6].underline==3);
    CHECK(saved[6].fg==0x838f8f && saved[6].bg==0x5e696a && saved[8].chars[0]=='s');
    for(int i=0;i<4;++i) {
        feed(t,"\033[?1049h\033[Hother");
        CHECK(fcm_terminal_resize(t,10,2));
        if(i%2) CHECK(fcm_terminal_resize(t,8,4));
        feed(t,"\033[?1049l");
        if(!(i%2)) CHECK(fcm_terminal_resize(t,8,4));
        v=feed(t,"");
        CHECK(v->history==1 && !v->alternate && !memcmp(saved,v->cells,sizeof(saved)));
        CHECK(!v->continuation[0] && v->continuation[1] && !v->continuation[2]);
    }
    /* Erasing a margin changes the next row's wrap flag without touching
     * its pixels. fcmcpvterm retains an existing wrap on explicit LF. */
    uint32_t id = v->ids[8];
    v=feed(t,"\033[1;7H\033[K");
    CHECK(!v->continuation[1] && id==v->ids[8]);
    CHECK(feed(t,"\033[1;7Habc")->continuation[1]);
    PROFILE_CHECK(feed(t,"\033[H\r\n")->continuation[1] == fcmcpvterm);
    feed(t,"\033[2m\033P$qm\033\\");
    expect(&out,"\033P1$r2m\033\\");
    fcm_terminal_destroy(t);

    /* The logical line starts in history. Widen while bringing it back. */
    t = fcm_terminal_create(6, 2, write_bytes, &out);
    CHECK(t && feed(t, "abcdefghi\r\nold")->history == 1);
    CHECK(fcm_terminal_resize(t, 10, 3));
    v = feed(t, "");
    CHECK(!v->history && v->continuation[1] == !fcmcpvterm);
    CHECK(v->cells[0].chars[0] == 'a' && v->cells[5].chars[0] == 'f');
    CHECK(v->cells[fcmcpvterm ? 6 : 10].chars[0] == 'g');
    CHECK(v->cells[fcmcpvterm ? 10 : 20].chars[0] == 'o');
    fcm_terminal_destroy(t);
}

static void feed_n(FcmTerminal *t, const void *bytes, size_t n)
{
    CHECK(fcm_terminal_feed(t, bytes, n));
    CHECK(!fcm_terminal_failed(t));
    CHECK(fcm_terminal_view(t, true));
}

static void check_decrqss_alive(FcmTerminal *t, Sink *out)
{
    /* CAN aborts any still-open string. Both engines must still answer
     * a fresh SGR query with the default pen. */
    out->used = 0;
    feed(t, "\030\033P$qm\033\\");
    expect(out, "\033P1$rm\033\\");
}

static void parser_security(void)
{
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(80, 24, write_bytes, &out);
    CHECK(t);
    /* Put bold after a sequence of resets. The shipping parser treats its
     * 16th slot as missing; fcmcpvterm takes all 32 numeric parameters. */
    const int positions[] = {15, 16, 32, 33};
    for (size_t i = 0; i < sizeof(positions)/sizeof(*positions); ++i) {
        char sgr[80] = "\033[";
        for (int j = 1; j < positions[i]; ++j) strcat(sgr, "0;");
        strcat(sgr, "1m\033P$qm\033\\");
        feed(t, sgr);
        const char *expected=positions[i] <= (fcmcpvterm ? 32 : 15) ? "\033P1$r1m\033\\" : "\033P1$rm\033\\";
        PROFILE_CHECK(out.used == strlen(expected));
        CHECK(!memcmp(out.bytes,expected,out.used));
        out.used=0;
    }

    /* CVE-class CSI array overflow: 16+ separators used to overwrite
     * parser.callbacks, outfunc/outdata and adjacent heap blocks. */
    char *exact = malloc(19);
    CHECK(exact);
    memcpy(exact, "\033[", 2);
    memset(exact + 2, ';', 16);
    exact[18] = 'm';
    feed_n(t, exact, 19);
    free(exact);

    char poc[512];
    memcpy(poc, "\033[", 2);
    memset(poc + 2, ';', 16);
    strcpy(poc + 18, "0;0;0;280267669824;12345z");
    out.used = 0;
    feed(t, poc);
    fcm_terminal_type(t, 'x', 0);
    CHECK(out.used == 1 && out.bytes[0] == 'x');

    /* Colon flags and numbers beyond 16 parameters, plus Vim's 49-argument case. */
    feed(t, "\033[1:2:3:4:5:6:7:8:9:10:11:12:13:14:15:16:17:18:19:20:21m");
    char many[1024];
    size_t n = 0;
    memcpy(many, "\033[", 2);
    n = 2;
    for (int i = 0; i < 60; ++i) {
        const char *part = i & 1 ? "99999999999999999999;" : "4:3;";
        size_t plen = strlen(part);
        CHECK(n + plen + 2 < sizeof(many));
        memcpy(many + n, part, plen);
        n += plen;
    }
    many[n++] = 'm';
    feed_n(t, many, n);
    /* Check the effect of truncation here, then exercise the remaining
     * parser cases with identical pen state. */
    out.used = 0;
    feed(t, "\033P$qm\033\\");
    expect(&out, fcmcpvterm ? "\033P1$r1;4:3m\033\\" : "\033P1$rm\033\\");
    const FcmTermView *v = feed(t, "\033[0m\033[H\033[2JOK");
    CHECK(v->cells[0].chars[0] == 'O' && v->cells[1].chars[0] == 'K');

    /* Numeric saturation never overflows long/int and never wraps OSC commands. */
    feed(t, "\033[99999999999999999999m\033[2147483647C\033]99999999999999999999;0\007"
            "\033]2147483648;title\007\033]9999999999999999999999999999999;title\033\\");
    feed(t, "\033[H\033[2147483646C\033[2147483646C");
    v = fcm_terminal_view(t, true);
    CHECK(v->cursor_row == 0 && v->cursor_col == 79);
    feed(t, "\033[H\033[10C\033[2147483646X");
    v = fcm_terminal_view(t, true);
    CHECK(v->cursor_row == 0 && v->cursor_col == 10);
    feed(t, "\033[2147483646B");
    CHECK(fcm_terminal_view(t, true)->cursor_row == 23);
    feed(t, "\033[2147483646A");
    CHECK(fcm_terminal_view(t, true)->cursor_row == 0);
    feed(t, "\033[2147483646D\033[2147483646F\033[2147483646d");
    v = fcm_terminal_view(t, true);
    CHECK(v->cursor_row >= 0 && v->cursor_row < 24 && v->cursor_col >= 0 && v->cursor_col < 80);

    /* Origin-mode CUP/VPA/HVP with huge arguments cannot wrap int addition. */
    feed(t, "\033[?6h\033[10;20r\033[2147483646;2147483646H");
    v = fcm_terminal_view(t, true);
    CHECK(v->cursor_row == 19 && v->cursor_col == 79);
    feed(t, "\033[2147483646d");
    CHECK(fcm_terminal_view(t, true)->cursor_row == 19);
    feed(t, "\033[?6l\033[r\033[99999999999999999999;99999999999999999999r\033[H");
    CHECK(fcm_terminal_view(t, true)->cursor_row == 0);

    /* DECRQSS negative char shift: high bytes fall back to 0$r cleanly. */
    unsigned char high[7] = {0x1b, 'P', '$', 'q', 0x80, 0x80, 0x07};
    exact = malloc(sizeof(high));
    CHECK(exact);
    memcpy(exact, high, sizeof(high));
    out.used = 0;
    feed_n(t, exact, sizeof(high));
    free(exact);
    CHECK(out.used == sizeof("\033P0$r\033\\") - 1 &&
          !memcmp(out.bytes, "\033P0$r\033\\", sizeof("\033P0$r\033\\") - 1));

    /* CVE-2026-155334: ESC followed by C0/NUL/DEL at exact end of OSC/DCS
     * fragments must not underflow string_len, within or across chunks. */
    const char *prefixes[] = {"\033P$q", "\033]0;A"};
    const unsigned char controls[] = {0x0d, 0x00, 0x7f, 0x01};
    for (size_t p = 0; p < sizeof(prefixes) / sizeof(*prefixes); ++p) {
        size_t plen = strlen(prefixes[p]);
        for (size_t c = 0; c < sizeof(controls) / sizeof(*controls); ++c) {
            exact = malloc(plen + 2);
            CHECK(exact);
            memcpy(exact, prefixes[p], plen);
            exact[plen] = 0x1b;
            exact[plen + 1] = (char)controls[c];
            feed_n(t, exact, plen + 2);
            free(exact);
            check_decrqss_alive(t, &out);

            /* Cross-chunk variant: trailing ESC ends chunk 1; C0 is a 1-byte chunk 2. */
            exact = malloc(plen + 1);
            CHECK(exact);
            memcpy(exact, prefixes[p], plen);
            exact[plen] = 0x1b;
            feed_n(t, exact, plen + 1);
            free(exact);
            char *one = malloc(1);
            CHECK(one);
            *one = (char)controls[c];
            feed_n(t, one, 1);
            free(one);
            check_decrqss_alive(t, &out);
        }
    }

    /* Incomplete SGR 38/48 and 16-parameter tails never read stale args. */
    feed(t, "\033[H\033[2J\033[0m\033[38;5;123m\033[0m\033[38mC");
    v = fcm_terminal_view(t, true);
    CHECK(v->cells[0].chars[0] == 'C' && v->cells[0].fg == 0xaacfd1);
    feed(t, "\r\033[0m\033[42mB\033[48mD");
    v = fcm_terminal_view(t, true);
    CHECK(v->cells[0].chars[0] == 'B' && v->cells[1].chars[0] == 'D');
    CHECK(v->cells[1].bg == v->cells[0].bg && v->cells[0].bg != 0x05080d);
    uint32_t green_bg = v->cells[0].bg, default_fg = v->cells[0].fg;
    feed(t, "\033[38;5mE\033[48;2;10;20mF");
    v = fcm_terminal_view(t, true);
    CHECK(v->cells[2].chars[0] == 'E' && v->cells[3].chars[0] == 'F');
    CHECK(v->cells[3].bg == green_bg && v->cells[2].fg == default_fg);
    feed(t, "\033[1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;38mG"
            "\033[1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;48mH");
    v = fcm_terminal_view(t, true);
    int seen = 0;
    for (int i = 0; i < 80 * 24; ++i)
        if (v->cells[i].chars[0] == 'G' || v->cells[i].chars[0] == 'H') ++seen;
    /* SGR 8 conceals both letters unless a missing 16th parameter resets the pen. */
    CHECK(seen == (fcmcpvterm ? 0 : 2));
    CHECK(v->cursor_col == 6);
    if (fcmcpvterm) CHECK(!v->cells[4].chars[0] && !v->cells[5].chars[0]);

    fcm_terminal_destroy(t);
    puts("PASS: CSI/OSC bounds, saturating cursor math, DECRQSS and string underflow PoCs, SGR bounds");
}

static void repeat_budget(void)
{
    /* xterm-style wrapping versus fcmcpvterm's single-row REP. */
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(40, 10, write_bytes, &out);
    CHECK(t);
    const FcmCell *p = feed(t, "A\033[100bZ")->cells;
    int count = fcmcpvterm ? 40 : 101;
    for (int k = 0; k < count; ++k) PROFILE_CHECK(p[k].chars[0] == 'A');
    CHECK(p[count].chars[0] == 'Z');
    CHECK(fcm_terminal_view(t, true)->cursor_row == count / 40 &&
          fcm_terminal_view(t, true)->cursor_col == count % 40 + 1);
    CHECK(fcm_terminal_view(t, true)->history == 0);
    fcm_terminal_destroy(t);

    /* At 300x100 one bottom scroll costs more work than the entire burst
     * capacity, so no amount of REP-only or zero-byte calls can scroll here. */
    t = fcm_terminal_create(300, 100, write_bytes, &out);
    CHECK(t);
    const char rep[] = "\033[99999999b";
    const size_t rep_len = strlen(rep), bytes = (256 * 1024 / rep_len) * rep_len;
    char *flood = malloc(bytes);
    CHECK(flood);
    for (size_t off = 0; off < bytes; off += rep_len) memcpy(flood + off, rep, rep_len);
    feed(t, "M\033[100;2H");
    int history0 = fcm_terminal_view(t, true)->history;
    for (int round = 0; round < 4; ++round) {
        feed_n(t, flood, bytes);
        const FcmTermView *v = fcm_terminal_view(t, true);
        CHECK(v->history == history0 && v->cursor_row == 99);
        /* Zero-byte calls must never mint work credit. */
        for (int z = 0; z < 64; ++z) CHECK(fcm_terminal_feed(t, "", 0));
        CHECK(fcm_terminal_view(t, true)->history == history0);
    }
    /* Tiny 64-byte chunks cannot bypass the credit budget either. */
    for (size_t off = 0; off < bytes; off += 64) {
        size_t n = bytes - off < 64 ? bytes - off : 64;
        feed_n(t, flood + off, n);
    }
    CHECK(fcm_terminal_view(t, true)->history == history0);
    p = feed(t, "\033[H\033[2JOK")->cells;
    CHECK(p[0].chars[0] == 'O' && p[1].chars[0] == 'K');
    fcm_terminal_destroy(t);

    /* Smaller grids may scroll within budget, but a 256 KiB burst never
     * saturates the 1,500-line ring. */
    t = fcm_terminal_create(80, 24, write_bytes, &out);
    CHECK(t);
    feed(t, "\033[24;2HM");
    for (size_t off = 0; off < bytes; off += 64) {
        size_t n = bytes - off < 64 ? bytes - off : 64;
        feed_n(t, flood + off, n);
    }
    CHECK(fcm_terminal_view(t, true)->history < 500);
    free(flood);
    fcm_terminal_destroy(t);

    /* Insert-mode repeated glyphs are bounded too and leave model healthy. */
    t = fcm_terminal_create(145, 33, write_bytes, &out);
    CHECK(t);
    feed(t, "abc\033[4h\033[99999999b");
    p = feed(t, "\033[0m\033[HXY")->cells;
    CHECK(p[0].chars[0] == 'X' && p[1].chars[0] == 'Y');
    fcm_terminal_destroy(t);
    puts("PASS: REP bounds across large, chunked and insert-mode floods");
}

#define GROUP(fn) {#fn, fn}
static const struct { const char *name; void (*run)(void); } shared[] = {
    GROUP(margins), GROUP(erase_wrap), GROUP(selective_erase), GROUP(sync_output),
    GROUP(history_video), GROUP(cluster_history), GROUP(parser_security), GROUP(repeat_budget),
    GROUP(buffers), GROUP(wrapped), GROUP(repeat_glyphs), GROUP(boundaries), GROUP(model),
    GROUP(inverse_colors), GROUP(backgrounds), GROUP(chunks), GROUP(charsets),
    GROUP(reset_screens), GROUP(history), GROUP(protected_wraps), GROUP(combined_scalars),
    GROUP(saved_cursor), GROUP(mode_reports), GROUP(wide_edits), GROUP(wide_erase), GROUP(double_width)
};
#undef GROUP

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--list-groups")) {
        for (size_t i=0; i<sizeof shared/sizeof *shared; ++i) puts(shared[i].name);
        return 0;
    }
    fcmcpvterm = argc>1 && !strcmp(argv[1],"--fcmcpvterm");
    int arg=fcmcpvterm ? 2 : 1;
    if (argc!=arg && (argc!=arg+2 || strcmp(argv[arg],"--group"))) return 2;
    for (size_t i=0; i<sizeof shared/sizeof *shared; ++i) {
        if (argc==arg || !strcmp(argv[arg+1],shared[i].name)) shared[i].run();
    }
    if (!checks) return 2;
    if (argc==arg) {
        puts("PASS: selective erase preserves protected glyphs and wraps; DEC mode 2026 unavailable");
        puts("PASS: right margin, split accents, erased wraps and scrollback reverse video");
    }
    if (fcmcpvterm && argc==arg) {
        reflow_history();
        puts("PASS: development history reflow, scroll anchors, original widths and ring rollover");
    }
    printf("PASS: %d %sterminal checks, no PTY\n", checks, fcmcpvterm ? "fcmcpvterm " : "");
}
