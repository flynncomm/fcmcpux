/* Native input and redraw preview. Text stays in this process. No PTY. */
#include "fcmcpux.h"
#include "fcmcpux_raylib.h"
#include <raylib.h>
#include <rlgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { HEADER = 54, CW = 12, CH = 20, CURSOR = 256, HISTORY = 120 };
enum { PATTERN = 1000, SCROLL, CLEAR };
static const Color bg = {5, 8, 13, 255}, panel = {9, 19, 25, 255};
static const Color line = {41, 69, 77, 255}, dim = {112, 157, 165, 255};
static const Color ink = {185, 225, 226, 255}, cyan = {91, 222, 223, 255};
static const Color amber = {255, 187, 99, 255};

typedef struct {
    FcmSurface *surface;
    uint32_t *ids;
    int cols, rows, cursor, last_paint;
} Pad;

static int resize_pad(Pad *p, FcmRect area)
{
    int cols = (area.width - 24) / CW, rows = (area.height - 50) / CH;
    if (cols == p->cols && rows == p->rows) return 1;
    FcmSurface *next = fcm_surface_create(cols, rows, CW, CH);
    if (!next) return 0;
    uint32_t *ids = calloc((size_t)cols * rows, sizeof(*ids));
    if (!ids) {
        fcm_surface_destroy(next);
        return 0;
    }
    if (p->surface) {
        int row = p->cursor / p->cols, col = p->cursor % p->cols;
        int top = row >= rows ? row - rows + 1 : 0;
        int copy = cols < p->cols ? cols : p->cols;
        for (int y = top; y <= row; ++y)
            memcpy(ids + (y - top) * cols, p->ids + y * p->cols, copy * sizeof(*ids));
        p->cursor = (row - top) * cols + (col < cols ? col : cols - 1);
        fcm_surface_destroy(p->surface);
        free(p->ids);
    }
    p->surface = next;
    p->ids = ids;
    p->cols = cols;
    p->rows = rows;
    return 1;
}

static void input(Pad *p, int key)
{
    int n = p->cols * p->rows;
    if (key == CLEAR || key == PATTERN) {
        memset(p->ids, 0, n * sizeof(*p->ids));
        p->cursor = 0;
        if (key == PATTERN) {
            while (p->cursor < n - p->cols) {
                int i = p->cursor++;
                p->ids[i] = '!' + (i + i / p->cols) % 94;
            }
        }
    } else if (key == '\b') {
        if (p->cursor) p->ids[--p->cursor] = 0;
    } else if (key == '\n') {
        p->cursor += p->cols - p->cursor % p->cols;
    } else if (key >= 32 && key <= 126) {
        p->ids[p->cursor++] = key;
    }
    if (key == SCROLL || p->cursor == n) {
        memmove(p->ids, p->ids + p->cols, (n - p->cols) * sizeof(*p->ids));
        memset(p->ids + n - p->cols, 0, p->cols * sizeof(*p->ids));
        p->cursor = p->cursor >= p->cols ? p->cursor - p->cols : 0;
    }
}

static void paint(void *user, FcmRect r, const uint32_t *ids, int length)
{
    (void)user;
    Font font = GetFontDefault();
    DrawRectangle(r.x, r.y, r.width, r.height, bg);
    for (int i = 0; i < length; ++i) {
        int x = r.x + i * CW;
        int ch = ids[i] & 255;
        if (ids[i] & CURSOR) DrawRectangle(x, r.y + 1, CW - 1, CH - 2, amber);
        if (ch <= ' ') continue;
        Rectangle src = font.recs[GetGlyphIndex(font, ch)];
        int w = (int)(src.width * 2);
        if (w > CW - 1) w = CW - 1;
        Rectangle dst = {x + (CW - w) / 2, r.y + 1, w, CH - 2};
        DrawTexturePro(font.texture, src, dst, (Vector2){0}, 0, ids[i] & CURSOR ? bg : ink);
    }
}

static FcmRect region(const FcmLayout *layout, FcmPanel id)
{
    FcmRect r = layout->panels[id];
    r.y += HEADER;
    return r;
}

static void frame(FcmRect r, const char *title)
{
    DrawRectangle(r.x, r.y, r.width, r.height, panel);
    DrawRectangleLines(r.x, r.y, r.width, r.height, line);
    DrawRectangle(r.x, r.y, 22, 2, cyan);
    DrawText(title, r.x + 12, r.y + 10, 14, ink);
    DrawRectangle(r.x + 1, r.y + 32, r.width - 2, 1, line);
}

static void heading(void)
{
    for (int i = 0; i < 3; ++i)
        DrawRectangle(16, 18 + i * 8, 26 - i * 6, 5, cyan);
    DrawText("FCMCPUx", 55, 14, 30, ink);
    DrawText("FLYNNCOMM   /   INPUT LAB", 240, 22, 16, dim);
    const char *status = "LOCAL ONLY    /    NO SHELL";
    DrawText(status, GetScreenWidth() - MeasureText(status, 14) - 18, 23, 14, amber);
    DrawRectangle(0, HEADER - 1, GetScreenWidth(), 1, line);
}

/* Build the clickable keys once per frame. Painting and picking use the
 * same rectangles, including the gaps between neighboring keys. */
typedef struct { Rectangle rect; const char *label; int key; } Button;

static int controls(const FcmLayout *l, Button *buttons)
{
    static const char *actions[] = {"F1    Test pattern", "F2    Scroll one row", "F3    Clear"};
    static const char *rows[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const char *special[] = {"Backspace", "Space", "Enter"};
    static const int codes[] = {'\b', ' ', '\n'};
    int n = 0;
    FcmRect r = region(l, FCM_FILES);
    int h = (r.height - 52) / 3;
    for (int i = 0; i < 3; ++i) {
        Rectangle b = {r.x + 10, r.y + 43 + h * i, r.width - 20, h - 5};
        buttons[n++] = (Button){b, actions[i], PATTERN + i};
    }
    r = region(l, FCM_KEYBOARD);
    h = (r.height - 48) / 5;
    int w = (r.width - 16) / 10;
    for (int y = 0; y < 4; ++y) {
        int count = (int)strlen(rows[y]), start = r.x + (r.width - count * w) / 2;
        for (int i = 0; i < count; ++i) {
            Rectangle b = {start + i * w + 2, r.y + 41 + y * h, w - 4, h - 4};
            buttons[n++] = (Button){b, NULL, rows[y][i]};
        }
    }
    int start = r.x + (r.width - 10 * w) / 2;
    for (int i = 0; i < 3; ++i) {
        int span = i == 1 ? 4 : 3;
        Rectangle b = {start + 2, r.y + 41 + 4 * h, span * w - 4, h - 4};
        buttons[n++] = (Button){b, special[i], codes[i]};
        start += span * w;
    }
    return n;
}

static int button_at(const Button *buttons, int count, Vector2 point)
{
    for (int i = 0; i < count; ++i)
        if (CheckCollisionPointRec(point, buttons[i].rect)) return buttons[i].key;
    return 0;
}

static bool check_controls(const FcmLayout *layout, const Button *buttons, int count)
{
    for (int i = 0; i < count; ++i) {
        Rectangle r = buttons[i].rect;
        Vector2 center = {r.x + r.width / 2, r.y + r.height / 2};
        FcmPanel id = buttons[i].key >= PATTERN ? FCM_FILES : FCM_KEYBOARD;
        if (button_at(buttons, count, center) != buttons[i].key ||
            fcm_panel_at(layout, r.x, r.y - HEADER) != id ||
            fcm_panel_at(layout, r.x + r.width - 1, r.y + r.height - 1 - HEADER) != id)
            return false;
    }
    return true;
}

static void draw_buttons(const Button *buttons, int count, int hover)
{
    for (int i = 0; i < count; ++i) {
        Button b = buttons[i];
        char ch[] = {(char)b.key, 0};
        const char *label = b.label ? b.label : ch;
        int size = b.label ? 15 : 18;
        bool over = b.key == hover;
        DrawRectangleRec(b.rect, over ? cyan : (Color){15, 34, 42, 255});
        DrawRectangleLinesEx(b.rect, 1, over ? cyan : line);
        DrawText(label, b.rect.x + (b.rect.width - MeasureText(label, size)) / 2,
                 b.rect.y + (b.rect.height - size) / 2, size, over ? bg : ink);
    }
}

static void instruments(const FcmLayout *l, const Pad *p)
{
    FcmRect r = region(l, FCM_SYSTEM);
    frame(r, "SYSTEM");
    time_t now = time(NULL);
    char clock[16];
    strftime(clock, sizeof(clock), "%H:%M:%S", localtime(&now));
    int x = r.x + 12, y = r.y + 52, big = r.width >= 190 ? 28 : 20;
    DrawText("LOCAL TIME", x, y, 12, dim);
    DrawText(clock, x, y + 23, big, cyan);
    DrawText("GRID", x, y + 88, 12, dim);
    DrawText(TextFormat("%d x %d", p->cols, p->rows), x, y + 111, big, ink);
    DrawText("LAST REPAINT", x, y + 176, 12, dim);
    DrawText(TextFormat("%d", p->last_paint), x, y + 199, big, ink);
    DrawText("cells", x, y + 235, 13, dim);

    static float values[HISTORY];
    static int next;
    float ms = GetFrameTime() * 1000;
    values[next] = ms;
    next = (next + 1) % HISTORY;
    r = region(l, FCM_NETWORK);
    frame(r, "FRAME TIME");
    x = r.x + 12;
    DrawText("LAST FRAME", x, y, 12, dim);
    DrawText(TextFormat("%.1f ms", ms), x, y + 23, big, cyan);
    int w = r.width - 24, top = y + 112, bottom = r.y + r.height - 36;
    DrawText("33.3 ms", x, top - 19, 12, dim);
    for (int i = 0; i <= 4; ++i)
        DrawRectangle(x, top + i * (bottom - top) / 4, w, 1, line);
    for (int i = 0; i < HISTORY; ++i) {
        float t = values[(next + i) % HISTORY];
        int h = (int)((t > 33.333f ? 1.0f : t * 0.03f) * (bottom - top));
        DrawRectangle(x + i * w / HISTORY, bottom - h, 1 + w / (HISTORY * 2), h,
                      t > 33.333f ? amber : cyan);
    }
    DrawText("120 FRAMES", x, bottom + 11, 12, dim);
}

int main(int argc, char **argv)
{
    bool smoke = argc > 1 && strcmp(argv[1], "--smoke") == 0;
    if (argc > 1 && (!smoke || argc > 3)) return 2;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);
    InitWindow(1280, 800, "FCMCPUx / Input Lab");
    if (!IsWindowReady()) return 1;
    SetWindowMinSize(920, 620);
    SetTargetFPS(60);
    FcmUi *ui = fcm_create();
    Pad pad = {0};
    int result = 1;
    for (int step = 0; ui; ++step) {
        if (WindowShouldClose()) {
            if (!smoke) result = 0;
            break;
        }
        const FcmLayout *layout = fcm_layout(ui, GetScreenWidth(), GetScreenHeight() - HEADER);
        if (!layout) break;
        FcmRect grid = region(layout, FCM_TERMINAL);
        if (!resize_pad(&pad, grid)) break;
        if (step == 0) {
            const char *intro = "FCMCPUx  /  ASCII INPUT\n\nType here or click a key below.\n\n";
            while (*intro) input(&pad, *intro++);
        }
        Button buttons[42];
        int count = controls(layout, buttons);
        Vector2 point = smoke ? (Vector2){0} : GetMousePosition();
        int hover = button_at(buttons, count, point);
        if (!smoke) {
            if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) input(&pad, hover);
            if (IsKeyPressed(KEY_F1)) input(&pad, PATTERN);
            if (IsKeyPressed(KEY_F2)) input(&pad, SCROLL);
            if (IsKeyPressed(KEY_F3)) input(&pad, CLEAR);
            for (int c; (c = GetCharPressed()) != 0;)
                if (c >= 32 && c <= 126) input(&pad, c);
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) input(&pad, '\n');
            if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE))
                input(&pad, '\b');
        } else if (IsWindowHidden() || IsWindowMinimized() ||
                   !check_controls(layout, buttons, count)) {
            break;
        } else if (step == 2) {
            input(&pad, 'A');
        } else if (step == 3) input(&pad, '\b');
        else if (step == 4) input(&pad, PATTERN);
        else if (step == 5) input(&pad, SCROLL);
        else if (step == 6) input(&pad, CLEAR);
        else if (step == 7) fcm_surface_invalidate(pad.surface);

        int cells = pad.cols * pad.rows;
        pad.ids[pad.cursor] |= CURSOR;
        int changed = fcm_surface_update(pad.surface, pad.ids, cells, paint, NULL);
        pad.ids[pad.cursor] &= ~CURSOR;
        if (changed < 0) break;
        if (changed) pad.last_paint = changed;
        BeginDrawing();
        ClearBackground(bg);
        heading();
        instruments(layout, &pad);
        frame(grid, "INPUT BUFFER");
        frame(region(layout, FCM_FILES), "REDRAW TESTS");
        frame(region(layout, FCM_KEYBOARD), "KEYBOARD");
        fcm_surface_draw(pad.surface, grid.x + 12, grid.y + 40);
        draw_buttons(buttons, count, hover);
        if (smoke && step == 1 && argc == 3) {
            rlDrawRenderBatchActive();
            Image image = LoadImageFromScreen();
            bool saved = IsImageValid(image) && ExportImage(image, argv[2]);
            UnloadImage(image);
            if (!saved) { EndDrawing(); break; }
        }
        EndDrawing();
        if (smoke) {
            printf("step=%d grid=%dx%d painted=%d\n", step, pad.cols, pad.rows, changed);
            if ((step == 0 || step == 7) && changed != cells) break;
            if (step == 1 && changed != 0) break;
            if ((step == 2 || step == 3) && changed != 2) break;
            if (step >= 4 && step <= 6 && !changed) break;
            if (step == 7) SetWindowSize(920, 620);
            if (step == 8) {
                if (GetScreenWidth() != 920 || GetScreenHeight() != 620 || changed != cells)
                    break;
                SetWindowSize(1200, 750);
            }
            if (step == 9) {
                if (GetScreenWidth() != 1200 || GetScreenHeight() != 750 || changed != cells)
                    break;
                puts("PASS: preview, button centers, redraw counts and two resizes");
                result = 0;
                break;
            }
        }
    }
    if (result) fprintf(stderr, "Preview could not complete the requested frame.\n");
    fcm_surface_destroy(pad.surface);
    free(pad.ids);
    fcm_destroy(ui);
    CloseWindow();
    return result;
}
