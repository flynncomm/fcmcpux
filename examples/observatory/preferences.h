#ifndef OBSERVATORY_PREFERENCES_H
#define OBSERVATORY_PREFERENCES_H

#include "app.h"

/* Android release preferences. Never write the stage, a Weather update,
 * a partially typed address or a native struct to disk. Append a new schema
 * for incompatible changes. Doubles preserve applied observer coordinates. */
enum {
    PREF_SCHEMA, THEME, PAGE, HAS_SITE, LATITUDE, LONGITUDE,
    SATELLITE, ORBIT_VIEW, MASK, REFERENCE, LAYER, HISTORY_WINDOW,
    TRACE_MODE, TRACE_WINDOW, FLAT, REPLAY_SPEED,
    OBJECT, RA, DEC, PANNED, ZOOM, FILTER, PLANES, COMPARE, CATALOG,
    PREF_V1_COUNT, OBJECT_ID=PREF_V1_COUNT, ID_BYTES=23, PREF_COUNT=OBJECT_ID+ID_BYTES
};
/* v1: OBJECT is the released catalog row. v2: length followed by ASCII
 * ID bytes in OBJECT_ID..PREF_COUNT. Keep the original numeric fields. */
bool observatory_save(const FcmStage *s, const void *state, double values[PREF_COUNT]);
bool observatory_restore(FcmStage *s, void *state, const double values[PREF_COUNT]);

#endif
