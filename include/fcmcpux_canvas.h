#ifndef FCMCPUX_CANVAS_H
#define FCMCPUX_CANVAS_H

#include "fcmcpux_display.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Optional software graphics layer. No allocation or platform dependencies.
 * Link the C math library. Coordinates are logical pixels, colors 0xRRGGBB.
 * A canvas borrows a writable RGB565 frame. Initialize with fcm_canvas(). */
typedef struct {
    FcmFrame frame;
    int left, top, right, bottom;
    uint32_t calls;
#ifdef FCM_CANVAS_LOGICAL_HEIGHT
    int shift; /* Physical horizontal adjustment for an asymmetric safe area. */
#endif
} FcmCanvas;

/* Optional centered logical viewport. Map edges, not widths, so adjacent
 * spans share a boundary at fractional scales. Raw raster writers use the
 * same transform as the canvas. The normal SDK has a 1:1 grid. */
#ifdef FCM_CANVAS_LOGICAL_HEIGHT
static inline float fcm_pixel_scale(const FcmCanvas *c)
{
    return (float)c->frame.height / FCM_CANVAS_LOGICAL_HEIGHT;
}
static inline int64_t fcm_pixel_edge(const FcmCanvas *c, int64_t n)
{
    int64_t num = n * c->frame.height;
    int64_t half = FCM_CANVAS_LOGICAL_HEIGHT / 2;
    return (num + (num < 0 ? -half : half)) / FCM_CANVAS_LOGICAL_HEIGHT;
}
static inline int fcm_pixel_origin(const FcmCanvas *c)
{
    return (int)((c->frame.width - fcm_pixel_edge(c, FCM_CANVAS_LOGICAL_WIDTH)) / 2) + c->shift;
}
#endif

typedef struct { float value, velocity; } FcmSpring;
typedef struct {
    const char *name;
    uint32_t background, panel, text, muted, accent, secondary, highlight;
} FcmTheme;
enum { FCM_TRON, FCM_PHOSPHOR, FCM_APOLLO, FCM_OBSIDIAN, FCM_BLUEPRINT, FCM_THEME_COUNT };
const FcmTheme *fcm_theme(unsigned index);
bool fcm_canvas(FcmCanvas *c, FcmFrame frame);
/* Replace the clip with a rectangle in logical coordinates. */
void fcm_clip(FcmCanvas *c, int x, int y, int width, int height);
/* Restore the full physical frame, including centered or shifted margins. */
void fcm_reset_clip(FcmCanvas *c);
uint16_t fcm_rgb565(uint32_t rgb);
uint32_t fcm_mix(uint32_t a, uint32_t b, float fraction);
void fcm_dot(FcmCanvas *c, int x, int y, uint32_t rgb, float opacity);
void fcm_box(FcmCanvas *c, int x, int y, int width, int height, int radius,
             uint32_t top, uint32_t bottom, float opacity);
void fcm_line(FcmCanvas *c, float x, float y, float end_x, float end_y,
              float width, uint32_t rgb, float opacity);
/* A width of at least twice the radius gives a solid disc. */
void fcm_circle(FcmCanvas *c, float x, float y, float radius, float width,
                uint32_t rgb, float opacity);
/* Angles in radians, clockwise from +X. */
void fcm_arc(FcmCanvas *c, float x, float y, float radius, float start, float sweep,
             float width, uint32_t rgb, float opacity);
/* Single-line, monospaced instrument lettering. Lowercase folds to uppercase.
 * Missing glyphs use '?'. Height excludes the stroke's round caps. */
float fcm_text_width(const char *text, float height, float tracking);
void fcm_label(FcmCanvas *c, float x, float y, float height, float stroke,
               float tracking, uint32_t rgb, const char *text);
/* Critically damped; response is angular frequency in radians/second. */
float fcm_spring(FcmSpring *s, float target, float response, float seconds);

#ifdef __cplusplus
}
#endif
#endif
