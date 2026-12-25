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
} FcmCanvas;

typedef struct { float value, velocity; } FcmSpring;
typedef struct {
    const char *name;
    uint32_t background, panel, text, muted, accent, secondary, highlight;
} FcmTheme;
enum { FCM_TRON, FCM_PHOSPHOR, FCM_APOLLO, FCM_OBSIDIAN, FCM_BLUEPRINT, FCM_THEME_COUNT };
const FcmTheme *fcm_theme(unsigned index);
bool fcm_canvas(FcmCanvas *c, FcmFrame frame);
/* Replaces the clip. Use (0, 0, width, height) to restore the full frame. */
void fcm_clip(FcmCanvas *c, int x, int y, int width, int height);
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
