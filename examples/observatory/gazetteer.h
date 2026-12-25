#ifndef OBSERVATORY_GAZETTEER_H
#define OBSERVATORY_GAZETTEER_H

#include "sky.h"

enum { ALL_PLACES, TOWNS, AIRPORTS, HELIPADS, TRAINS, BUSES, PLACE_KINDS, PLACE_ROWS=5 };
typedef struct { int lat, lon; char name[32]; } Place; /* 1/100000 degree */
typedef struct {
    const Place *place;
    int kind;
    double km;
    float x, y; /* offsets in map radii, east right and north up */
} Nearby;

Site place_site(const Place *place);
Site place_zip(const char *digits);
/* Orthographic disc. Range is center to rim in km; zero shows a hemisphere.
 * A pick outside the disc returns an inactive site. */
Site place_pick(Site center, int range, double x, double y);
/* World: nearest major cities. Local: nearest of each type, then fill by
 * distance, or just the nearest in a filter. Visit all visible markers. */
int place_near(Site center, int range, int filter, Nearby rows[PLACE_ROWS],
               void (*visit)(void *, const Nearby *), void *context);
/* Draw visible city lights and collect the nearest cities in a single pass. */
int place_cities(FcmCanvas *c, Site center, int x, int y, int radius, Nearby rows[PLACE_ROWS]);
void place_shores(FcmCanvas *c, Site center, int range, int x, int y, int radius, uint32_t ink);

#endif
