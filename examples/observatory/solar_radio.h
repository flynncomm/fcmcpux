#ifndef OBSERVATORY_SOLAR_RADIO_H
#define OBSERVATORY_SOLAR_RADIO_H

#include "app.h"
#include "weather.h"

typedef struct {
    bool archive, flat, paused, moving, has_peak;
    unsigned compare;
    float speed, target;
    FcmSpring gain;
    uint64_t start_ms;
    int channel;
    double cursor; /* fractional index into the 3 s bins */
} SolarRadio;

void radio_view(FcmStage *s, SolarRadio *v, Weather *w, const FcmTheme *t);
void radio_footer(FcmCanvas *c, const SolarRadio *v, const FcmTheme *t);
bool radio_compare(FcmStage *s, const SolarRadio *v, const Weather *w);
bool radio_reuse_contact(FcmStage *s);

#endif
