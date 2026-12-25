/* Offline simulation. Replace the loopback sender with an SPI transaction
 * and the snapshot callback with the panel driver on a board. */
#include "pattern.h"
#include "s3/scene.h"
#include <stdio.h>

static bool snapshot(const FcmFrame *frame, void *user)
{
    const char *name = user;
    FILE *file = fopen(name, "wb");
    if (!file) return false;
    fprintf(file, "P6\n%u %u\n255\n", (unsigned)frame->width, (unsigned)frame->height);
    for (size_t y = 0; y < frame->height; ++y) {
        for (size_t x = 0; x < frame->width; ++x) {
            unsigned c = frame->pixels[y * frame->stride + x];
            fputc((int)((c >> 11) * 255 / 31), file);
            fputc((int)(((c >> 5) & 63) * 255 / 63), file);
            fputc((int)((c & 31) * 255 / 31), file);
        }
    }
    int failed = ferror(file);
    if (fclose(file) || failed) return false;
    puts(name);
    return true;
}

int main(void)
{
    static uint16_t pixels[WIDTH * HEIGHT];
    static uint8_t video[VIDEO_W * VIDEO_H];
    FcmDisplay panel = {
        .frame = {pixels, WIDTH * HEIGHT, WIDTH, WIDTH, HEIGHT, false},
        .inputs = FCM_DISPLAY_REMOTE | FCM_DISPLAY_CAPTURE,
        .present = snapshot, .user = "remote.ppm"
    };
    FcmDraw controller = {fcm_display_receive, &panel};
    if (!remote_scene(controller, &(FcmTouch){0})) return 1;

    color_bars(video);
    panel.user = "capture.ppm";
    if (!fcm_display_capture(&panel, video, sizeof video, VIDEO_W, VIDEO_H, VIDEO_W) ||
        !fcm_draw_present(fcm_display_local(&panel))) return 1;

    panel.user = "overlay.ppm";
    if (!capture_label(controller) || !fcm_draw_present(controller)) return 1;

    /* Assemble the S3 strips in the existing host buffer for one preview. */
    for (unsigned top = 0; top < S3_HEIGHT; top += S3_ROWS) {
        FcmDisplay strip = {
            .frame = {pixels + top * S3_WIDTH, S3_WORDS, S3_WIDTH, S3_WIDTH, S3_ROWS, false}
        };
        if (!s3_band(&strip, top, (FcmTouch){0})) return 1;
    }
    FcmFrame portrait = {pixels, S3_WIDTH * S3_HEIGHT, S3_WIDTH, S3_WIDTH, S3_HEIGHT, false};
    return !snapshot(&portrait, "s3.ppm");
}
