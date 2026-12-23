/* Render a cached grid and a full reference next to each other. Read only
 * this application's framebuffer, before the buffer swap. */
#include "fcmcpux_raylib.h"
#include <raylib.h>
#include <rlgl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

enum { COLS = 145, ROWS = 33, W = 4, H = 10, WIDTH = COLS * W, HEIGHT = ROWS * H };

static void paint(void *user, FcmRect area, const uint32_t *cells, int length)
{
    int *calls = user;
    ++*calls;
    for (int i = 0; i < length; ++i) {
        uint32_t id = cells[i];
        Color color = {(unsigned char)(id >> 16), (unsigned char)(id >> 8),
                       (unsigned char)id, 255};
        DrawRectangle(area.x + i * W, area.y, W, H, color);
    }
}

static int verify(const Image *frame, const uint32_t *ids)
{
    if (!IsImageValid(*frame) || frame->width % (WIDTH * 2) || frame->height % HEIGHT)
        return 0;
    int half = frame->width / 2, sx = half / COLS, sy = frame->height / ROWS;
    for (int y = 0; y < frame->height; ++y) {
        for (int x = 0; x < half; ++x) {
            Color a = GetImageColor(*frame, x, y);
            Color b = GetImageColor(*frame, half + x, y);
            uint32_t expected = ids[(y / sy) * COLS + x / sx];
            if (memcmp(&a, &b, sizeof(a)) ||
                ((uint32_t)a.r << 16 | (uint32_t)a.g << 8 | a.b) != expected) {
                fprintf(stderr, "Pixel mismatch at %d,%d\n", x, y);
                return 0;
            }
        }
    }
    return 1;
}

int main(void)
{
    SetConfigFlags(FLAG_WINDOW_HIGHDPI);
    InitWindow(WIDTH * 2, HEIGHT, "FCMCPUx / Partial and full redraw");
    if (!IsWindowReady()) return 1;
    int result = 1, calls = 0;
    size_t pixels = 0;
    uint32_t ids[ROWS * COLS];
    FcmSurface *surface = fcm_surface_create(COLS, ROWS, W, H);
    if (!surface || fcm_surface_create(INT_MAX, 1, 2, 1) ||
        fcm_surface_create(1, 0, 1, 1)) goto done;
    if (fcm_surface_update(surface, ids, 1, paint, &calls) != -1 || calls) goto done;
    for (int i = 0; i < ROWS * COLS; ++i) ids[i] = (i * 31337u) & 0xffffffu;
    const int expected[] = {ROWS * COLS, 0, 1, 143, 2, COLS, ROWS * COLS, ROWS * COLS};
    for (int step = 0; step < 8; ++step) {
        if (WindowShouldClose() || IsWindowHidden() || IsWindowMinimized()) goto done;
        switch (step) {
        case 2: ids[COLS * 16 + 72] ^= 0xffffff; break;
        case 3: ids[1] ^= 0xff; ids[COLS - 2] ^= 0xff00; break;
        case 4: ids[0] ^= 0xff; ids[ROWS * COLS - 1] ^= 0xff; break;
        case 5: ids[0] ^= 1; ids[COLS - 1] ^= 1; break;
        case 6: fcm_surface_invalidate(surface); break;
        case 7: memset(ids, 0, sizeof(ids)); break;
        }
        calls = 0;
        int drawn = fcm_surface_update(surface, ids, ROWS * COLS, paint, &calls);
        if (drawn != expected[step] || (drawn == 0 && calls != 0)) goto done;
        BeginDrawing();
        ClearBackground(MAGENTA);
        fcm_surface_draw(surface, 0, 0);
        for (int r = 0; r < ROWS; ++r)
            paint(&calls, (FcmRect){WIDTH, r * H, WIDTH, H}, ids + r * COLS, COLS);
        rlDrawRenderBatchActive();
        Image frame = LoadImageFromScreen();
        EndDrawing();
        int ok = verify(&frame, ids);
        pixels += (size_t)frame.width / 2 * frame.height;
        UnloadImage(frame);
        if (!ok) goto done;
    }
    printf("PASS: 8 frames, %zu pixel comparisons with full redraw and source cells\n", pixels);
    result = 0;
done:
    fcm_surface_destroy(surface);
    CloseWindow();
    return result;
}
