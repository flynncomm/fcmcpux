#ifndef OBSERVATORY_PREFERENCES_H
#define OBSERVATORY_PREFERENCES_H

#include "app.h"

/* Android release preferences v1. Never write the stage, a Weather update,
 * a partially typed address or a native struct to disk. Append a new schema
 * for incompatible changes. Doubles preserve applied observer coordinates. */
enum {
    PREF_SCHEMA, THEME, PAGE, HAS_SITE, LATITUDE, LONGITUDE,
    SATELLITE, ORBIT_VIEW, MASK, REFERENCE, LAYER, HISTORY_WINDOW,
    TRACE_MODE, TRACE_WINDOW, FLAT, REPLAY_SPEED,
    OBJECT, RA, DEC, PANNED, ZOOM, FILTER, PLANES, COMPARE, CATALOG,
    PREF_COUNT
};
bool observatory_save(const FcmStage *s, const void *state, double values[PREF_COUNT]);
bool observatory_restore(FcmStage *s, void *state, const double values[PREF_COUNT]);

#endif
