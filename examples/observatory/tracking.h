#ifndef OBSERVATORY_TRACKING_H
#define OBSERVATORY_TRACKING_H

#include "orbit.h"
#include "weather.h"

enum { TRACK, GLOBE, PASSES, DETAILS, VIEWS };
enum { SAMPLES=180 };
typedef struct {
    Orbit model;
    OrbitalObject launched; /* selected via Launch, satellite == SPACECRAFT */
    int satellite, view, mask, frequency;
    bool chooser, archive, valid, paused, sky;
    double at, anchor, period, track_time, pass_time, now, crossing;
    Position current;
    Site site;
    Schedule schedule;
    bool predicted;
    Ground track[2*SAMPLES+1];
    Ground markers[SPACECRAFT];
    bool marked[SPACECRAFT];
    Ground center, origin;
    Scene scene;
    int zoom, press_x, press_y;
    bool moved;
} Tracking;

/* Orbit and Scope share selection, reference frequency and time, but each
 * chart owns its cursor and pass preview. */
void tracking_picker(FcmStage *s, Tracking *v);
void tracking_object(Tracking *v, const OrbitalObject *object);
const char *tracking_name(const Tracking *v);
const char *tracking_source(const Tracking *v, const Weather *w);
void tracking_choices(FcmCanvas *c, const Tracking *v, const FcmTheme *t);
void tracking_prepare(Tracking *v, Weather *w, Site site, bool paused);
void tracking_cycle_mask(Tracking *v);
void tracking_cycle_frequency(Tracking *v);
bool tracking_reference_valid(const Tracking *v, int frequency);
double tracking_mhz(const Tracking *v);
const char *tracking_reference(const Tracking *v);
double tracking_doppler(const Tracking *v, double rate);
void tracking_input(FcmStage *s, Tracking *v, Weather *w, Site site);
void tracking_draw(FcmStage *s, Tracking *v, const FcmTheme *t, const Weather *w,
                   const unsigned char land[static 16384]);
void tracking_globe(FcmCanvas *c, const Tracking *v, const FcmTheme *t, Site center,
                    int x, int y, int radius);
void tracking_footer(FcmCanvas *c, const Tracking *v, const FcmTheme *t);
void tracking_header(FcmCanvas *c, const Tracking *v, const FcmTheme *t);
void tracking_sky(FcmStage *s, const Tracking *v, const FcmTheme *t);
#endif
