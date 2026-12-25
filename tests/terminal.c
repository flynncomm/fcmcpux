#include "fcmcpux_terminal.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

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
    CHECK(v->cells[3].chars[0] == 'Z' && v->cells[3].fg == 0x5e696a);
    v = feed(t, "\xe2\033c\x82\xacQ");
    CHECK(v->cells[0].chars[0] == 0xfffd && v->cells[1].chars[0] == 0xfffd);
    CHECK(v->cells[2].chars[0] == 'Q' && v->cells[2].fg == 0xaacfd1);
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
            if (j == 2 || j == 3) CHECK(p[1].width == 1 && p[2].width == 1 && p[3].chars[0] == 'Z');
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
    CHECK(p[2].width == 2 && p[4].chars[1] == 0x301 && p[6].chars[0] == 'Z');
    feed(t, "\033[H12中");
    CHECK(fcm_terminal_resize(t, 6, 4));
    p = feed(t, "Y")->cells;
    CHECK(p[2].width == 2 && !p[3].width && p[4].chars[0] == 'Y');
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

static void wrapped(void)
{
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
     * its pixels. Reprinting and then using an explicit LF must clear it too. */
    uint32_t id = v->ids[8];
    v=feed(t,"\033[1;7H\033[K");
    CHECK(!v->continuation[1] && id==v->ids[8]);
    CHECK(feed(t,"\033[1;7Habc")->continuation[1]);
    CHECK(!feed(t,"\033[H\r\n")->continuation[1]);
    feed(t,"\033[2m\033P$qm\033\\");
    expect(&out,"\033P1$r2m\033\\");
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
    /* CAN explicitly aborts any still-open string/escape continuation, then a
     * fresh DECRQSS SGR query must produce the exact default-pen reply. */
    out->used = 0;
    feed(t, "\030\033P$qm\033\\");
    CHECK(out->used == sizeof("\033P1$rm\033\\") - 1 &&
          !memcmp(out->bytes, "\033P1$rm\033\\", sizeof("\033P1$rm\033\\") - 1));
    out->used = 0;
}

static void parser_security(void)
{
    /* CVE-class CSI array overflow: 16+ separators used to overwrite
     * parser.callbacks, outfunc/outdata and adjacent heap blocks. */
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(80, 24, write_bytes, &out);
    CHECK(t);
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
    const FcmTermView *v = feed(t, "\033[H\033[2JOK");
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
    CHECK(seen == 2);

    fcm_terminal_destroy(t);
    puts("PASS: CSI/OSC bounds, saturating cursor math, DECRQSS and string underflow PoCs, SGR bounds");
}

static void repeat_budget(void)
{
    /* Normal large REP below the burst budget still follows xterm row-major
     * wrapping by glyph count without losing any repeats. */
    Sink out = {0};
    FcmTerminal *t = fcm_terminal_create(40, 10, write_bytes, &out);
    CHECK(t);
    const FcmCell *p = feed(t, "A\033[100bZ")->cells;
    for (int k = 0; k < 101; ++k) CHECK(p[k].chars[0] == 'A');
    CHECK(p[101].chars[0] == 'Z');
    CHECK(fcm_terminal_view(t, true)->cursor_row == 2 &&
          fcm_terminal_view(t, true)->cursor_col == 22);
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
    puts("PASS: xterm wrapping REP preserved and bounded across large, chunked and insert-mode floods");
}

int main(void)
{
    parser_security();
    repeat_budget();
    buffers();
    wrapped();
    repeat_glyphs();
    boundaries();
    model();
    inverse_colors();
    backgrounds();
    chunks();
    charsets();
    reset_screens();
    history();
    printf("PASS: %d terminal checks, no PTY\n", checks);
}
