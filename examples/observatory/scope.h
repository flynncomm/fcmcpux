#ifndef OBSERVATORY_SCOPE_H
#define OBSERVATORY_SCOPE_H

#include "tracking.h"

enum { DOPPLER, SOLAR, SPACE_WEATHER, SCOPE_MODES };
enum { MAP_LAYER, KP_HISTORY, X_RAY_HISTORY, SCALE_GUIDE };
typedef struct {
    int view, category, window;
    double cursor;
} WeatherDetail;
#define SCOPE_TRACE "Scope cursor"

typedef struct {
    int mode, window;
    double cursor; /* UTC seconds, zero for automatic selection */
    bool ticking;
    /* A drag only propagates the cursor. The sampled pass is independent
     * of the reference frequency, and never replaces Orbit's schedule. */
    Elements elements;
    Site site;
    int mask, pass;
    Schedule schedule;
    double searched, begin, end, closest;
    double elevation[HISTORY+1], rate[HISTORY+1];
} Scope;

void scope_reading(const Weather *w, int mode, unsigned minute, double *a, double *b);
void scope_view(FcmStage *s, Scope *v, Tracking *orbit, Weather *w, Site site, const FcmTheme *t);
void scope_footer(FcmCanvas *c, const Scope *v, const FcmTheme *t);
void weather_detail(FcmStage *s, WeatherDetail *v, Weather *w, const FcmTheme *t);
void weather_tabs(FcmStage *s, WeatherDetail *v, const FcmTheme *t, bool draw);

#endif
