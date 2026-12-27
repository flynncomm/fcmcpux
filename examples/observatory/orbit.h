/* Observatory flight dynamics. Times are UTC Unix seconds throughout. */
#ifndef OBSERVATORY_ORBIT_H
#define OBSERVATORY_ORBIT_H

#include "elements.h"
#include "sky.h"
#include "SGP4.h"

typedef struct {
    const char *name, *designator, *mission;
    Elements seed;
} Spacecraft;
extern const Spacecraft spacecraft[SPACECRAFT];

typedef struct {
    Elements elements;
    ElsetRec initial;
} Orbit;
typedef struct { double lon, lat; } Ground;
typedef struct {
    Ground ground;
    double height, speed, az, el, range, rate, solar_el;
    bool ascending, sunlit;
    SkyVector ray;
} Position;
typedef struct {
    double rise, peak, set;
    Position high;
} Pass;
enum { PASS_COUNT=4 };
typedef struct {
    Pass passes[PASS_COUNT];
    int count;
    bool continuous;
} Schedule;

bool orbit_init(Orbit *model, Elements e);
bool orbit_teme(const Orbit *model, double utc, double r[3], double v[3]);
bool orbit_position(const Orbit *model, double utc, Site site, Position *point);
bool orbit_predict(const Orbit *model, double utc, Site site, double mask, Schedule *schedule);
double orbit_event(const Orbit *model, double utc, bool eclipse);

typedef struct { int path, row; Ground corners[4], center; } Scene;
Scene wrs_nearest(Ground target);
Scene wrs_scene(int path, int row);
double wrs_crossing(const Orbit *model, double utc, Ground center);
#endif
