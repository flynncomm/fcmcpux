#ifndef FCMCPUX_H
#define FCMCPUX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FcmUi FcmUi;

typedef enum {
    FCM_NONE = -1,
    FCM_SYSTEM,
    FCM_TERMINAL,
    FCM_NETWORK,
    FCM_FILES,
    FCM_KEYBOARD,
    FCM_PANEL_COUNT
} FcmPanel;

typedef struct { int x, y, width, height; } FcmRect;
typedef struct {
    int width, height;
    FcmRect panels[FCM_PANEL_COUNT];
} FcmLayout;

/* Call on the UI thread. Clay is a separate archive member: a host supplying
 * the same pinned implementation links its object before libfcmcpux.a.
 * Do not force-load both implementations or mix Clay configurations.
 * The returned layout belongs to ui until its next resize or destruction.
 * Dimensions are logical pixels, from 320 x 200 through 32768 x 32768.
 * A NULL result leaves the last valid layout intact. */
FcmUi *fcm_create(void);
void fcm_destroy(FcmUi *ui);
const FcmLayout *fcm_layout(FcmUi *ui, int width, int height);
FcmPanel fcm_panel_at(const FcmLayout *layout, int x, int y);

/* Smallest half-open span [first, end) containing all changed cells.
 * Equal rows and empty rows return {0, 0}. Each ID must describe the full
 * visual state of one cell. Both arrays must hold count IDs when count > 0. */
typedef struct { size_t first, end; } FcmSpan;
FcmSpan fcm_changed_span(const uint32_t *previous, const uint32_t *current,
                         size_t count);

#ifdef __cplusplus
}
#endif

#endif
