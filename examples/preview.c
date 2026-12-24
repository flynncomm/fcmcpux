/* Native input and redraw preview. Text stays in this process. No PTY. */
#include "dashboard.h"
#include <rlgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CURSOR = 256 };
enum { PATTERN = 1000, SCROLL, CLEAR };

typedef struct {
    FcmSurface *surface;
    uint32_t *ids;
    int cols, rows, cursor;
} Pad;

static int resize_pad(Pad *p, FcmRect area)
{
    int cols, rows;
    grid_dimensions(area, &cols, &rows);
    if (cols == p->cols && rows == p->rows) return 1;
    FcmSurface *next = fcm_surface_create_layer(cols, rows, CELL_W, CELL_H);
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
    if (!p->ids || p->cols < 1 || p->rows < 1) return;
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
    /* Use the same glyph atlas as the console, without a VT engine. */
    FcmCell cells[64];
    FcmTermView view = {.cells = cells};
    Painter painter = {user, &view};
    while (length) {
        int n = length < 64 ? length : 64;
        for (int i = 0; i < n; ++i)
            cells[i] = (FcmCell){.chars = {ids[i] & 255}, .width = 1,
                .cursor = ids[i] & CURSOR ? FCM_CURSOR_BLOCK : FCM_CURSOR_OFF,
                .fg = 0xaacfd1, .bg = 0x05080d, .style = FCM_DEFAULT_BG};
        view.ids = ids;
        r.width = n * CELL_W;
        paint_cells(&painter, r, ids, n);
        r.x += r.width;
        ids += n;
        length -= n;
    }
}

/* Build the clickable keys once per frame. Painting and picking use the
 * same rectangles, including the gaps between neighboring keys. */
typedef struct { Rectangle rect; const char *label; int key; } Button;

static int controls(const FcmLayout *l, Button *buttons, size_t capacity)
{
    static const char *actions[] = {"Test pattern", "Scroll one row", "Clear buffer"};
    static const char *rows[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const char *special[] = {"BACKSPACE", "SPACE", "ENTER"};
    static const int codes[] = {'\b', ' ', '\n'};
    size_t required = sizeof(actions)/sizeof(*actions) + sizeof(special)/sizeof(*special);
    for (size_t i = 0; i < sizeof(rows)/sizeof(*rows); ++i) required += strlen(rows[i]);
    if (required > capacity) return 0;
    int n = 0;
    FcmRect r = l->panels[FCM_FILES];
    int h = (r.height - 52) / 3;
    for (int i = 0; i < 3; ++i) {
        Rectangle b = {r.x + 10, r.y + 43 + h * i, r.width - 20, h - 5};
        buttons[n++] = (Button){b, actions[i], PATTERN + i};
    }
    r = l->panels[FCM_KEYBOARD];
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
            fcm_panel_at(layout, (int)r.x, (int)r.y) != id ||
            fcm_panel_at(layout, (int)(r.x + r.width - 1), (int)(r.y + r.height - 1)) != id)
            return false;
    }
    return true;
}

static void draw_buttons(Type *t, const Button *buttons, int count, int hover)
{
    /* Submit all the glass before switching to the label textures. */
    for (int i = 0; i < count; ++i) {
        Rectangle r = buttons[i].rect;
        int key = buttons[i].key;
        FcmRect face = {(int)r.x,(int)r.y,(int)r.width,(int)r.height};
        Color accent = key == '\n' || key == CLEAR ? amber : cyan;
        if (key >= PATTERN) grid_action(face, key == hover, accent);
        else grid_key(face, false, key == hover, accent);
    }
    for (int i = 0; i < count; ++i) {
        Button b = buttons[i];
        int x = (int)b.rect.x, y = (int)b.rect.y, w = (int)b.rect.width, h = (int)b.rect.height;
        Color accent = b.key == '\n' || b.key == CLEAR ? amber : cyan;
        if (b.key >= PATTERN) {
            int cy = y + h/2, end = x + w - 36;
            label(t, TextFormat("F%d",b.key-PATTERN+1), x+23, cy-9, 18, accent);
            shaped_label(t, b.label, x+72, cy-10, w-160, 20, ink, false);
            if (b.key == PATTERN) {
                for (int k = 0; k < 15; ++k)
                    DrawRectangle(end-13+6*(k%5),cy-7+6*(k/5),3,3, k%2 ? wire : cyan);
            } else if (b.key == SCROLL) {
                grid_arrow(end,cy,0,-1,8,cyan);
            } else {
                DrawLineEx((Vector2){end-7,cy-7},(Vector2){end+7,cy+7},1.5f,amber);
                DrawLineEx((Vector2){end-7,cy+7},(Vector2){end+7,cy-7},1.5f,amber);
            }
        } else {
            char ch[] = {(char)b.key, 0};
            const char *text = b.label ? b.label : ch;
            int size = b.label ? 15 : 21;
            label(t, text, x+(w-label_width(t,text,size))/2, y+(h-size)/2,
                  size, b.label ? accent : ink);
        }
    }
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
    Type *type = type_create();
    Grid *display = grid_create(type);
    Directory *dir = directory_open();
    if (!ui) fputs("Input Lab: cannot initialize Clay layout\n", stderr);
    Pad pad = {0};
    int result = 1;
    int capture_frames = 0;
    for (int step = 0; ui && display && dir; ++step) {
        if (WindowShouldClose()) {
            if (!smoke) result = 0;
            break;
        }
        const FcmLayout *layout = fcm_layout(ui, GetScreenWidth(), GetScreenHeight());
        if (!layout) { fputs("Input Lab: invalid window dimensions\n", stderr); break; }
        FcmRect grid = layout->panels[FCM_TERMINAL];
        bool deferred = !resize_pad(&pad, grid);
        if (deferred && (!pad.surface || smoke)) {
            fputs("Input Lab: cannot allocate cell grid or surface\n", stderr);
            break;
        }
        if (step == 0) {
            const char *intro = "FLYNNCOMM  /  Master Control Program User Experience\n\n"
                                "Type here or click a key below. Text stays in this window.\n\n> ";
            while (*intro) input(&pad, *intro++);
        }
        Button buttons[42];
        int count = controls(layout, buttons, sizeof(buttons)/sizeof(*buttons));
        if (!count) { fputs("Input Lab control capacity exceeded\n", stderr); break; }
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
        int changed = fcm_surface_update(pad.surface, pad.ids, cells, paint, type);
        pad.ids[pad.cursor] &= ~CURSOR;
        if (changed < 0) { fputs("Input Lab: surface update failed\n", stderr); break; }
        FcmRect dest=grid_area(grid,pad.cols,pad.rows);
        directory_update(dir,display,(FcmRect){0},dest,pad.cols,0,!smoke);
        grid_update(display, (GridInfo){.cols = pad.cols, .rows = pad.rows,
                                       .lab = true, .painted = changed,
                                       .notice = deferred ? "RESIZE DEFERRED" : NULL,
                                       .warning = deferred});
        BeginDrawing();
        ClearBackground(ground);
        grid_panels(display, layout, !smoke);
        grid_heading(type, layout->panels[FCM_FILES], "REDRAW TESTS", "F1  /  F2  /  F3");
        grid_heading(type, layout->panels[FCM_KEYBOARD], "KEYBOARD", "ASCII");
        if (deferred) BeginScissorMode(grid.x+1, grid.y+35, grid.width-2, grid.height-59);
        grid_present(display, pad.surface, dest, (FcmSpan){0});
        if (deferred) EndScissorMode();
        draw_buttons(type, buttons, count, hover);
        /* When saving a sample, let the real meters collect their history. */
        bool capture = smoke && step == 1 && argc == 3;
        if (capture && ++capture_frames == 120) {
            rlDrawRenderBatchActive();
            Image image = LoadImageFromScreen();
            bool saved = IsImageValid(image) && ExportImage(image, argv[2]);
            UnloadImage(image);
            if (!saved) { EndDrawing(); break; }
        }
        EndDrawing();
        if (smoke) {
            if (capture && capture_frames < 120) {
                if (changed) break;
                --step;
                continue;
            }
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
    directory_close(dir);
    grid_destroy(display);
    type_destroy(type);
    fcm_destroy(ui);
    CloseWindow();
    return result;
}
