/* Link once per fixed-row engine. Never include both private headers or
 * resolve two engines' vterm_* symbols in the same executable. */
#include "fcmcpux_terminal.h"
#include "vterm_internal.h"
#include "require_assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void reply(const char *bytes, size_t count, void *user)
{
    (void)user;
    for (size_t i = 0; i < count; ++i) printf("%02x", (unsigned char)bytes[i]);
}

/* One record per observation, including outgoing bytes since the last
 * observation. Compare every field, without relying on struct padding. */
static void snapshot(FcmTerminal *t)
{
    const FcmTermView *v = fcm_terminal_view(t, true);
    assert(v);
    printf(" %dx%d h%d+%d a%d @%d,%d", v->columns, v->rows, v->history, v->offset,
           v->alternate, v->cursor_row, v->cursor_col);
    for (int row = 0; row < v->rows; ++row) {
        printf(" %c", v->continuation[row] ? '+' : '|');
        for (int x = 0; x < v->columns; ++x) {
            int index = row * v->columns + x;
            const FcmCell *c = &v->cells[index];
            printf(" %u:%x/%x/%u/%u/%u/%u", v->ids[index], c->fg, c->bg, c->width,
                   c->style, c->underline, c->cursor);
            for (int k = 0; k < FCM_CELL_CHARS; ++k) printf(".%x", c->chars[k]);
        }
    }
    putchar('\n');
}

static void splits(void)
{
    const char *runs[] = {
        "12345Z\033[?7l中\u0301\033[2b\033[6n",
        "A\xe2\033[31m\x82\xacZ\033[6n",
        "A\xf0\x9f\xff\x80\x80Z",
        "\033(0q\u0301中\033(B\033[2b\u0302Z",
        "\033[?2027h\033[?2027$p👋🏽👩‍💻\033[?2026h\033[?2026$p",
        "\033[1\"q中\u0301\033[4b\033[2\"q\u0308\033[?2J",
        "X\u0301\u0302\u0303\u0304\u0305\u0306\u0307\u0308\033[8b\u0309",
        "\033[1;2;3;4;5;6;7;8;9;10;11;12;13;14;4:3;32mZ\033P$qm\033\\",
        "12345678\033[H\r\n\033[6n",
        "123456789abcdef\033[2;3r\033[S",
        "123456789abcdef\033[1;2r\033[T",
        "123456789abcdef\033[1;2r\033[S",
        "123456789abcdef\033[3S",
        "A\xf7\xbf\xbf\xbf\xf8\x88\x80\x80\x80\xfd\xbf\xbf\xbf\xbf\xbf\033[2bZ",
        "\033*0\033Nq\033N中a\033N👋q\033[6n",
        "\033(0q中q👋q\033(B\u0301Z",
        "\033[1\"qab中\u0301xy\033[2\"qZ\033[?2J\u0308\033[?2K",
        "\033[?1004h\033[?2004h\033[!p\033[?1004$p\033[?2004$p",
        "ABCDEF\033[?1049h\033[H\033[?1049l!\033[6n",
        "ABCDEF\0337\033[?1047h\033[Halt\033[?1047l\0338X",
        "e\033[!p\u0301\033[2b",
        "\0337\033(0\0338q\0337\033[1\"q\0338X\033[?2K",
        "\033[?1;1049h\033[?1049$p\033[4$p\033[?1049l\033[?1049$p\033[20$p",
        "\033[?69h\033[2;5s\033[1;2H\rX中中中X\033[6n",
        "one\033[2;1Htwo\033[1;2r\033[3;1HABCDEFG",
        "\033[38:2::11:22:33;48:2::44:55:66mX\033P$qm\033\\",
        "\033[38:5:257;48;5;999mX\033P$qm\033\\",
        "\033[1\"qABCD中C\033[2\"q\033[1;5HX\033[?2K",
        "\033[1\"qABCDE中\u0301\033[?2J\u0308",
        "\033[44m中\033[0m\033[2GX\033[?25l",
        "\033[?2027la\u0301\u0302\u0303\u0304\u0305\u0306\u0307\u0308\033[2b",
        "\033[2;3r\033[2;1H\033[3AX\033[6n\033[?6h\033[6n",
        "\033[1;2r\033[2;1H\033[3BX\033[6n",
        "abc\033[s\033[H\033[uq\033[6n",
        "aBC\r\033[4;20hz\nq\033[6n",
        "\033[3HABCDEF\nX\033[6n",
        "ABCDEF\033MX\033[6n",
    };
    for (size_t i = 0; i < sizeof(runs)/sizeof(*runs); ++i) {
        size_t n = strlen(runs[i]);
        for (size_t cut = 0; cut <= n; ++cut) {
            FcmTerminal *t = fcm_terminal_create(6, 3, reply, NULL);
            printf("split/%zu/%zu/prefix ", i, cut);
            assert(t && fcm_terminal_feed(t, runs[i], cut));
            snapshot(t);
            printf("split/%zu/%zu/final ", i, cut);
            assert(fcm_terminal_feed(t, runs[i] + cut, n - cut));
            snapshot(t);
            fcm_terminal_destroy(t);
        }
    }
}

static void repeats(void)
{
    const char *glyphs[] = {"x", "中", "e\u0301", "中\u0301"};
    const char *modes[] = {"", "\033[4h", "\033[?7l", "\033[4h\033[?7l"};
    for (int w = 2; w <= 11; ++w) {
        for (size_t g = 0; g < sizeof(glyphs)/sizeof(*glyphs); ++g) {
            for (size_t m = 0; m < sizeof(modes)/sizeof(*modes); ++m) {
                char run[100];
                int n = snprintf(run, sizeof(run), "%s%s\033[%db\u0308Z\033[6n",
                                 modes[m], glyphs[g], w * 4);
                FcmTerminal *t = fcm_terminal_create(w, 3, reply, NULL);
                printf("repeat/%d/%zu/%zu ", w, g, m);
                assert(n > 0 && (size_t)n < sizeof(run) && t && fcm_terminal_feed(t, run, n));
                snapshot(t);
                fcm_terminal_scroll(t, 1500);
                printf("history/%d/%zu/%zu ", w, g, m);
                snapshot(t);
                fcm_terminal_destroy(t);
            }
        }
    }
}

static void resizes(void)
{
    const char *texts[] = {
        "ab中\u0301cdefghijklm\r\nnext\r\nlast",
        "\033[1;31;44mab中\u0301cdefghijklm\033[0m\r\nnext\r\nlast",
        "ab中\u0301cdefghijklm\r\nnext\r\n\033[7;32;41mlast",
        "ab中\u0301cdefghijklm\r\nnext\r\nlast\033[?5h",
    };
    for (size_t i = 0; i < sizeof(texts)/sizeof(*texts); ++i) for (int from = 4; from <= 12; ++from) {
        for (int to = 2; to <= 14; ++to) {
            FcmTerminal *t = fcm_terminal_create(from, 3, reply, NULL);
            assert(t && fcm_terminal_feed(t, texts[i], strlen(texts[i])));
            fcm_terminal_scroll(t, 1500);
            printf("resize/%zu/%d/%d ", i, from, to);
            assert(fcm_terminal_resize(t, to, 3));
            snapshot(t);
            printf("restore/%zu/%d/%d ", i, from, to);
            assert(fcm_terminal_resize(t, from, 7));
            snapshot(t);
            fcm_terminal_destroy(t);
        }
    }
}

static void budget(void)
{
    const char *modes[] = {"A", "中", "\033[4hA", "\033[4h中", "\033[2;3r\033[3;1HA"};
    const char repeat[] = "\033[99999999b";
    for (size_t i = 0; i < sizeof(modes)/sizeof(*modes); ++i) {
        FcmTerminal *t = fcm_terminal_create(9, 3, reply, NULL);
        assert(t && fcm_terminal_feed(t, modes[i], strlen(modes[i])));
        for (int j = 0; j < 20; ++j) {
            printf("credit/%zu/%d ", i, j);
            assert(fcm_terminal_feed(t, repeat, sizeof(repeat) - 1));
            snapshot(t);
            assert(fcm_terminal_feed(t, "", 0));
        }
        fcm_terminal_destroy(t);
    }
}

static void alternate(void)
{
    const char main[] = "older\r\n123456中\u0301abcde\r\nlast";
    const char alt[] = "\033[?1049h\033[H\033[1;32mSCREEN\r\n中\u0301abcde";
    const char back[] = "\033[?1049l\033[6n";
    for (int cols = 2; cols <= 14; ++cols) {
        for (int rows = 2; rows <= 6; ++rows) {
            FcmTerminal *t = fcm_terminal_create(8, 4, reply, NULL);
            assert(t && fcm_terminal_feed(t, main, sizeof(main) - 1));
            printf("alternate/%d/%d ", cols, rows);
            assert(fcm_terminal_feed(t, alt, sizeof(alt) - 1));
            assert(fcm_terminal_resize(t, cols, rows));
            snapshot(t);
            printf("primary/%d/%d ", cols, rows);
            assert(fcm_terminal_feed(t, back, sizeof(back) - 1));
            snapshot(t);
            printf("grow/%d/%d ", cols, rows);
            assert(fcm_terminal_resize(t, 8, 6));
            snapshot(t);
            fcm_terminal_destroy(t);
        }
    }
}

static void input(void)
{
    const char *modes[] = {"", "\033[?1h\033[?1004h\033[?2004h", "\033[?1l\033[?1004l\033[?2004l"};
    const char paste[] = "one\r\n二";
    FcmTerminal *t = fcm_terminal_create(6, 3, reply, NULL);
    assert(t);
    for (size_t i = 0; i < sizeof(modes)/sizeof(*modes); ++i) {
        assert(fcm_terminal_feed(t, modes[i], strlen(modes[i])));
        for (unsigned mods = 0; mods <= (FCM_CTRL | FCM_SHIFT | FCM_ALT); ++mods) {
            printf("input/%zu/%u ", i, mods);
            for (int k = FCM_ENTER; k <= FCM_F12; ++k)
                fcm_terminal_key(t, (FcmKey)k, mods);
            fcm_terminal_type(t, 'a', mods);
            fcm_terminal_type(t, 0x4e2d, mods);
            fcm_terminal_focus(t, false);
            fcm_terminal_focus(t, true);
            assert(fcm_terminal_paste(t, paste, sizeof(paste) - 1));
            snapshot(t);
        }
    }
    fcm_terminal_destroy(t);
}

/* Observe every intermediate write too. In particular, a stale background
 * can disappear on the next erase and still change the final revision ID. */
static void redraw(void)
{
    static const struct {
        int cols, rows;
        const char *start;
        int width, height;
        const char *finish;
    } cases[] = {
        {5, 3, "top\033[3H\033[?1049h", 5, 2, "\033[?1049l!\033[6n"},
        {4, 3, "ab中\033[?1049h\033[Halternate", 2, 3, "\033[?1049lY"},
        {4, 3, "ab中\033[?1049h\033[Halternate", 8, 3, "\033[?1049l\033[6n"},
        {4, 2, "\033[31;44mab中\033[0m\r\nY\r\nZ", 3, 5, "\033[H\033[?2K"},
        {4, 2, "\033[1\"qAB中C\r\nD", 3, 3, "\033[H\033[?2K"},
        {4, 2, "\033[1\"q中中中中\r\nY\r\nZ", 3, 5, "\033[H\033[?2K"},
        {3, 2, "\033[1\"qAB中\u0301\033[?2J\u0308", 8, 2, ""},
        {6, 3, "1111中", 6, 3, "\r\033[31m[50%]\033[K\r\033[31m[100%]\033[K\r\ndone"},
        {6, 5, "\033[2;4r\033[?6h123456", 6, 2, "\nX\033[6n\033P$qr\033\\"},
        {2, 2, "中", 2, 2, "\rX\033[6n"},
        {4, 2, "\033[1\"qABC中\r\nD\r\nE", 8, 4, "\033[H\033[?2J\033[?2J"},
        {4, 2, "\033[1\"qAB中C", 8, 2, "\033[H\033[?2J\033[?2J"},
        {8, 3, "\033#6abc", 8, 4, "xy\033[6n"},
        {8, 2, "\033#6AB中\033[7;4m", 6, 3, "\033[1;3Hxy"},
        {8, 2, "\033#6AB中\r\nC\r\nD\033[31;44m", 6, 3, "\033[1;3Hxy"},
        {4, 2, "\033[1\"qAB\033[44m中\033[0mC", 3, 3, "\033[H\033[?2K"},
        {4, 2, "AB中C", 4, 2, "\033[1;3H\033[4m\033[X"},
        {4, 2, "A中B", 4, 2, "\033[3G\033[7m\033[X"},
        {8, 3, "\033#6abcx", 8, 4, "y\033[6n"},
        {6, 2, "AB中D", 6, 2, "\033#6xy"},
    };
    for (size_t i = 0; i < sizeof(cases)/sizeof(*cases); ++i) {
        FcmTerminal *t = fcm_terminal_create(cases[i].cols, cases[i].rows, reply, NULL);
        assert(t);
        for (int step = 0; step < 2; ++step) {
            if (step) assert(fcm_terminal_resize(t, cases[i].width, cases[i].height));
            const char *s = step ? cases[i].finish : cases[i].start;
            for (size_t j = 0; s[j]; ++j) {
                printf("redraw/%zu/%d/%zu ", i, step, j);
                assert(fcm_terminal_feed(t, s + j, 1));
                snapshot(t);
            }
            printf("redraw/%zu/%d/end ", i, step);
            snapshot(t);
        }
        fcm_terminal_destroy(t);
    }
}

/* Compare mixed edits after every operation. Keep the stream local to this
 * host: native integers and the padding-free public cell are much smaller
 * than printing 13 million cells as text. */
typedef struct { unsigned char bytes[64]; size_t used; } Replies;

static void collect(const char *bytes, size_t count, void *user)
{
    Replies *r = user;
    assert(count <= sizeof(r->bytes) - r->used);
    memcpy(r->bytes + r->used, bytes, count);
    r->used += count;
}

static void edits(int first, int count)
{
    static const char *const tokens[] = {
        "a","b","c","1234567","/","A B","e\u0301","東京","中","a中b","界"," ",
        "\r","\n","\r\n","\t","\b","\033[1G","\033[2G","\033[H","\033[2;3H","\033[1;2H",
        "\033[A","\033[B","\033[C","\033[D","\033[2K","\033[K","\033[1K","\033[J","\033[2J",
        "\033[@","\033[P","\033[X","\033[L","\033[M","\033[1S","\033[1T",
        "\033[4h","\033[4l","\033[?7l","\033[?7h","\033[?25h","\033[?25l","\033[?5h","\033[?5l",
        "\033[7m","\033[33;44m","\033[0m","\033[6n","\033[?1049h","\033[?1049l",
        "café","🍋","äöü","ño","23:00","(a) ","[OK]","αβγ","ab中","ab中cd","ABC",
        "\033[0m\r\n","\033[2G\033[P","\033[6G\033[@","\r\033[K","\033[1;1H東京","demo\r\n"
    };
    _Static_assert(sizeof(FcmCell) == 44 && sizeof(bool) == 1, "update the view comparison");
    _Static_assert(sizeof(tokens) / sizeof(*tokens) == 69, "update the edit corpus");
    uint32_t seed = 32703;
    for (int i = 0; i < first * 32; ++i) seed = 1664525u * seed + 1013904223u;
    for (int i = first; i < first + count; ++i) {
        Replies replies = {0};
        FcmTerminal *t = fcm_terminal_create(2 + i % 14, 2 + (i / 14) % 6, collect, &replies);
        assert(t && fcm_terminal_view(t, true));
        for (int step = 0; step < 32; ++step) {
            seed = 1664525u * seed + 1013904223u;
            unsigned k = seed >> 8;
            if (k % 100 < 95) {
                const char *text = tokens[k % (sizeof(tokens) / sizeof(*tokens))];
                assert(fcm_terminal_feed(t, text, strlen(text)));
            } else {
                int z = (int)(k % 15);
                if (z < 2) fcm_terminal_scroll(t, z ? -2 : 3);
                else assert(fcm_terminal_resize(t, 2 + z, 2 + z % 5));
            }
            const FcmTermView *v = fcm_terminal_view(t, true);
            assert(v);
            size_t n = (size_t)v->rows * v->columns;
            int32_t fields[] = {i, step, v->columns, v->rows, v->history, v->offset,
                                v->alternate, v->cursor_row, v->cursor_col, (int32_t)replies.used};
            fwrite(fields, sizeof fields, 1, stdout);
            fwrite(replies.bytes, 1, replies.used, stdout);
            fwrite(v->continuation, sizeof(bool), v->rows, stdout);
            fwrite(v->ids, sizeof(*v->ids), n, stdout);
            fwrite(v->cells, sizeof(*v->cells), n, stdout);
            replies.used = 0;
        }
        fcm_terminal_destroy(t);
    }
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "--edits")) {
        int first = atoi(argv[2]), count = atoi(argv[3]);
        if (first < 0 || first >= 10000 || count < 1 || count > 10000 - first) return 2;
        edits(first, count);
        return fflush(stdout) || ferror(stdout);
    }
    if (argc != 1) return 2;
    for (uint32_t cp = 0; cp <= 0x10ffff; ++cp)
        putchar((vterm_unicode_width(cp) + 1) | (vterm_unicode_is_combining(cp) << 2));
    splits();
    repeats();
    resizes();
    budget();
    alternate();
    input();
    redraw();
    return fflush(stdout) || ferror(stdout);
}
