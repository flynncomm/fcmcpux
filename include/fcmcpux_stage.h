#ifndef FCMCPUX_STAGE_H
#define FCMCPUX_STAGE_H

#include "fcmcpux_canvas.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Optional immediate-mode input and inspection. Zero-initialize one stage per
 * view. All pointers are borrowed. Labels and IDs must survive the frame. */
enum { FCM_STAGE_REGIONS = 48, FCM_STAGE_ID_MAX = 255, FCM_HIT = 1, FCM_PRESS = 2, FCM_RELEASE = 4 };
typedef struct {
    const char *id, *file;
    int line, x, y, w, h;
    uint32_t calls;
    uint64_t ns;
} FcmRegion;

/* A centered chart can extend left of its logical origin. Display packets
 * still carry unsigned physical coordinates in both configurations. */
#ifdef FCM_CANVAS_LOGICAL_HEIGHT
typedef struct { int16_t x; uint16_t y; bool pressed; } FcmStageTouch;
#else
typedef FcmTouch FcmStageTouch;
#endif

typedef struct {
    FcmStageTouch touch;
    float seconds; /* Supply elapsed time. fcm_begin caps this UI step at 0.1 s. */
    bool remote, studio;
    float cpu, ram; /* Host samples in [0,1], negative when unavailable. */
} FcmInput;

typedef struct {
    FcmCanvas canvas;
    FcmInput input;
    FcmStageTouch previous;
    unsigned theme;
    float speed, scale;
    bool paused, inspecting;
    uint64_t (*clock_ns)(void); /* Optional monotonic clock, no OS dependency. */
    FcmRegion regions[FCM_STAGE_REGIONS];
    int count, selected;
    bool overflow;
    uint64_t started;
    uint32_t first_call;
    bool capture, selected_id;
    float elapsed; /* Full finite frame interval for simulation clocks. */
    int previous_count;
    bool retained, reused;
    /* Capture and Inspect are mutually exclusive. Never keep a borrowed
     * name alive across frames just to identify the owner. */
    char active_id[FCM_STAGE_ID_MAX + 1];
} FcmStage;

/* The stage is caller-allocated. Give every function that takes one a
 * distinct link name so the linker rejects objects using the old layout. */
#define fcm_begin         fcm_begin_v3
#define fcm_advance       fcm_advance_v3
#define fcm_cancel        fcm_cancel_v3
#define fcm_reuse         fcm_reuse_v3
#define fcm_reuse_contact fcm_reuse_contact_v3
#define fcm_region_at     fcm_region_at_v3
#define fcm_profile_at    fcm_profile_at_v3
#define fcm_end           fcm_end_v3
#define fcm_button_at     fcm_button_at_v3
#define fcm_toggle_at     fcm_toggle_at_v3
#define fcm_slider_at     fcm_slider_at_v3

bool fcm_begin(FcmStage *s, FcmFrame frame, FcmInput input);
/* Advance a caller-owned simulation clock by elapsed * speed unless paused.
 * A positive period wraps the clock; use zero for continuous time. */
double fcm_advance(const FcmStage *s, double seconds, double period);
/* Forget a lost contact between frames without generating FCM_RELEASE. */
void fcm_cancel(FcmStage *s);
/* To opt in, the adapter sets retained before fcm_begin when the same pixels
 * and region strings are still valid. If the scene is unchanged, call this
 * before drawing. On success return immediately and still call fcm_end.
 * reused then lets the adapter omit comparison, copying and presentation. */
bool fcm_reuse(FcmStage *s);
/* Opt in to reuse during a stationary touch captured by this region. Both
 * the current and previous samples must be down at the same coordinates.
 * The app must still advance any time-dependent gesture state on reuse. */
bool fcm_reuse_contact(FcmStage *s, const char *id);
/* Each region measures the calls up to the next region or fcm_end. Use
 * stable unique names of at most FCM_STAGE_ID_MAX bytes excluding the NUL.
 * Longer region IDs or button labels set overflow and receive no events.
 * FCM_HIT stays set on a drag beyond the original box.
 * The first matching region wins, including in Inspect mode. Inspect selects
 * that region without dispatching its gesture to the app. */
int fcm_region_at(FcmStage *s, const char *id, int x, int y, int w, int h,
                  const char *file, int line);
#define fcm_region(s,id,x,y,w,h) fcm_region_at(s,id,x,y,w,h,__FILE__,__LINE__)
/* Start a measurement without a hit rectangle or an Inspect overlay. */
void fcm_profile_at(FcmStage *s, const char *id, const char *file, int line);
#define fcm_profile(s,id) fcm_profile_at(s,id,__FILE__,__LINE__)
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

/* Caller-owned values. Return true when input changes the value. The toggle
 * displays its label. The slider maps the horizontal extent to [0,1], keeps
 * capture outside the rectangle and uses id for inspection. */
bool fcm_toggle_at(FcmStage *s, const char *label, int x, int y, int w, int h,
                   bool *value, const char *file, int line);
bool fcm_slider_at(FcmStage *s, const char *id, int x, int y, int w, int h,
                   float *value, const char *file, int line);
#define fcm_toggle(s,label,x,y,w,h,v) fcm_toggle_at(s,label,x,y,w,h,v,__FILE__,__LINE__)
#define fcm_slider(s,id,x,y,w,h,v) fcm_slider_at(s,id,x,y,w,h,v,__FILE__,__LINE__)

#ifdef __cplusplus
}
#endif
#endif
