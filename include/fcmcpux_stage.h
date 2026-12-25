#ifndef FCMCPUX_STAGE_H
#define FCMCPUX_STAGE_H

#include "fcmcpux_canvas.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Optional immediate-mode input and inspection. Zero-initialize one stage per
 * view. All pointers are borrowed. Labels and IDs must survive the frame. */
enum { FCM_STAGE_REGIONS = 48, FCM_HIT = 1, FCM_PRESS = 2, FCM_RELEASE = 4 };
typedef struct {
    const char *id, *file;
    int line, x, y, w, h;
    uint32_t calls;
    uint64_t ns;
} FcmRegion;

typedef struct {
    FcmTouch touch;
    float seconds;
    bool remote, studio;
    float cpu, ram; /* Host samples in [0,1], negative when unavailable. */
} FcmInput;

typedef struct {
    FcmCanvas canvas;
    FcmInput input;
    FcmTouch previous;
    unsigned theme;
    float speed, scale;
    bool paused, inspecting;
    uint64_t (*clock_ns)(void); /* Optional monotonic clock, no OS dependency. */
    FcmRegion regions[FCM_STAGE_REGIONS];
    int count, selected;
    bool overflow;
    uint64_t started;
    uint32_t first_call;
    uint32_t capture, selected_id;
} FcmStage;

bool fcm_begin(FcmStage *s, FcmFrame frame, FcmInput input);
/* Each region measures the calls up to the next region or fcm_end. Use
 * stable unique names. FCM_HIT stays set on a drag beyond the original box.
 * Inspect mode selects a region without dispatching its gesture to the app. */
int fcm_region_at(FcmStage *s, const char *id, int x, int y, int w, int h,
                  const char *file, int line);
#define fcm_region(s,id,x,y,w,h) fcm_region_at(s,id,x,y,w,h,__FILE__,__LINE__)
void fcm_end(FcmStage *s);

void fcm_gauge(FcmCanvas *c, float x, float y, float radius, float fraction,
               const FcmTheme *theme);
/* Uniformly spaced samples, -1 at the bottom and +1 at the top. Non-finite
 * samples break the trace. The canvas clip is restored on return. */
void fcm_scope(FcmCanvas *c, int x, int y, int w, int h, const float *samples,
               size_t count, uint32_t ink, float opacity);
bool fcm_button_at(FcmStage *s, const char *label, int x, int y, int w, int h,
                   const char *file, int line);
#define fcm_button(s,label,x,y,w,h) fcm_button_at(s,label,x,y,w,h,__FILE__,__LINE__)

#ifdef __cplusplus
}
#endif
#endif
