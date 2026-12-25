#ifndef FCMCPUX_DISPLAY_H
#define FCMCPUX_DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Freestanding C11. One writer at a time. The caller owns all storage.
 * A local canvas is always available. Enable either or both external inputs
 * per display. Changing the mask between calls does not erase the image. */
enum {
    FCM_DISPLAY_LOCAL = 0,
    FCM_DISPLAY_REMOTE = 1,
    FCM_DISPLAY_CAPTURE = 2,
    FCM_DISPLAY_PACKET = 64,
    FCM_DISPLAY_PAYLOAD = 48
};

/* Native RGB565 words. Width/height are logical; stride and capacity count
 * physical words. For a clockwise 800x480 canvas on a portrait panel use
 * width=800, height=480, stride=480, clockwise=true. */
typedef struct {
    uint16_t *pixels;
    size_t capacity, stride;
    uint16_t width, height;
    bool clockwise;
} FcmFrame;

/* All callbacks are synchronous. Consume or copy borrowed data before
 * returning; false reports failure. Do not re-enter the same display. */
typedef bool (*FcmTransmit)(const uint8_t *bytes, size_t count, void *user);
typedef struct {
    FcmFrame frame;
    unsigned inputs;
    bool (*present)(const FcmFrame *frame, void *user); /* optional */
    FcmTransmit terminal; /* optional sink for raw terminal bytes */
    void *user;
} FcmDisplay;

/* A remote sender needs just this pair, no framebuffer. Send one whole
 * FCM_DISPLAY_PACKET per transaction, in order. The receiver accepts one
 * packet per call. Local drawing uses the same command semantics. */
typedef struct { FcmTransmit send; void *user; } FcmDraw;
FcmDraw fcm_display_local(FcmDisplay *display);
bool fcm_display_receive(const uint8_t *packet, size_t bytes, void *display);
bool fcm_draw_fill(FcmDraw draw, uint16_t x, uint16_t y, uint16_t width,
                   uint16_t height, uint16_t rgb565);
/* One horizontal run, 1..24 RGB565 words. */
bool fcm_draw_pixels(FcmDraw draw, uint16_t x, uint16_t y,
                     const uint16_t *pixels, size_t count);
/* 1..48 printable ASCII characters, transparent 6x8 cells, integer scale. */
bool fcm_draw_text(FcmDraw draw, uint16_t x, uint16_t y, uint16_t scale,
                   uint16_t rgb565, const char *text);
bool fcm_draw_terminal(FcmDraw draw, const uint8_t *bytes, size_t count); /* 1..48 */
bool fcm_draw_present(FcmDraw draw);

/* Import a complete, stable RGB332 frame (RRRGGGBB, top row first).
 * Source stride and size are in bytes. Source and destination must not
 * overlap. The image must fit exactly at a uniform positive integer scale.
 * Draw optional overlays after capture, then present explicitly. */
bool fcm_display_capture(FcmDisplay *display, const uint8_t *source, size_t bytes,
                         uint16_t width, uint16_t height, size_t stride);

/* Latest single-contact state in logical coordinates, suitable for the
 * return side of a full-duplex packet. Release retains the last position. */
typedef struct { uint16_t x, y; bool pressed; } FcmTouch;
bool fcm_touch_encode(uint8_t *packet, size_t bytes, FcmTouch touch);
bool fcm_touch_decode(const uint8_t *packet, size_t bytes, FcmTouch *touch);

#ifdef __cplusplus
}
#endif

#endif
