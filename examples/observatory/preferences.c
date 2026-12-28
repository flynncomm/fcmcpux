#include "preferences.h"
#ifdef OBSERVATORY_RELEASE
#include "state.h"
#include <math.h>
#include <string.h>

/* Never regenerate this table from a newer catalog. Both 1.0.x releases
 * saved a row number, even for a chart panned away from the selection. */
#include "sky_v1.inc"

bool observatory_save(const FcmStage *s, const void *state, double p[PREF_COUNT])
{
    const Observatory *o=state;
    const SkyView *v=&o->chart;
    if (!o->ready || (unsigned)v->selected>=(unsigned)sky_count) return false;
    const char *id=sky_id(&sky_objects[v->selected]);
    size_t length=strlen(id);
    if (!length || length>ID_BYTES) return false;
    const Tracking *a=&o->tracking;
    bool built_in=a->satellite<SPACECRAFT;
    double values[PREF_COUNT]={
        [PREF_SCHEMA]=2, [THEME]=s->theme, [PAGE]=o->page, [HAS_SITE]=o->site.active,
        [LATITUDE]=o->site.active ? o->site.lat : 0, [LONGITUDE]=o->site.active ? o->site.lon : 0,
        [SATELLITE]=built_in ? a->satellite : ISS, [ORBIT_VIEW]=a->view, [MASK]=a->mask,
        [REFERENCE]=built_in ? a->frequency : 0, [LAYER]=o->map.layer,
        [HISTORY_WINDOW]=o->detail.window, [TRACE_MODE]=o->scope.mode, [TRACE_WINDOW]=o->scope.window,
        [FLAT]=o->signal.flat, [REPLAY_SPEED]=(double)o->signal.speed,
        [OBJECT]=(double)length, [RA]=(double)v->ra, [DEC]=(double)v->dec, [PANNED]=v->panned,
        [ZOOM]=v->zoom, [FILTER]=v->filter, [COMPARE]=v->compare, [CATALOG]=v->catalog
    };
    for (size_t i=0; i<length; ++i) values[OBJECT_ID+i]=id[i];
    for (int i=0; i<SKY_PLANES; ++i) if (v->hidden[i]) values[PLANES]+=1<<i;
    memcpy(p,values,sizeof values);
    return true;
}

static bool selection(const double *p, int *index)
{
    char name[ID_BYTES+1]={0};
    const char *id=name;
    if (p[PREF_SCHEMA]==1) {
        if (p[OBJECT]>=LEGACY_SKY_COUNT) return false;
        id=(const char *)&legacy_sky_ids;
        for (int i=0; i<(int)p[OBJECT]; ++i) id+=strlen(id)+1;
    } else {
        if (p[OBJECT]<1 || p[OBJECT]>ID_BYTES) return false;
        for (int i=0; i<ID_BYTES; ++i) {
            double c=p[OBJECT_ID+i];
            if (i<p[OBJECT] ? (c<32 || c>126) : c!=0) return false;
            name[i]=(char)c;
        }
    }
    for (int i=0; i<sky_count; ++i) {
        if (!strcmp(id,sky_id(&sky_objects[i]))) {
            *index=i;
            break;
        }
    }
    /* A removed ID resets the selection alone. Preserve site and pointing. */
    return true;
}

bool observatory_restore(FcmStage *s, void *state, const double p[PREF_COUNT])
{
    Observatory *o=state;
    if (o->ready || (p[PREF_SCHEMA]!=1 && p[PREF_SCHEMA]!=2)) return false;
    /* Validate before converting to array indices or changing live state. */
    for (int i=0; i<PREF_COUNT; ++i) {
        if (!isfinite(p[i])) return false;
        if (i!=LATITUDE && i!=LONGITUDE && i!=RA && i!=DEC &&
            (p[i]<(i==PAGE ? -1 : 0) || p[i]>INT32_MAX || p[i]!=trunc(p[i]))) return false;
    }
    if (p[THEME]>=FCM_THEME_COUNT || p[PAGE]>NETWORK_PAGE || p[HAS_SITE]>1 ||
        fabs(p[LATITUDE])>90 || fabs(p[LONGITUDE])>180 || p[SATELLITE]>=SPACECRAFT ||
        p[ORBIT_VIEW]>=VIEWS || p[MASK]>20 || (int)p[MASK]%10 || p[LAYER]>SURFACE ||
        p[HISTORY_WINDOW]>2 || p[TRACE_MODE]>=SCOPE_MODES || p[TRACE_WINDOW]>2 ||
        p[FLAT]>1 || (p[REPLAY_SPEED]!=1 && p[REPLAY_SPEED]!=2 && p[REPLAY_SPEED]!=4) ||
        fabs(p[RA])>360 || fabs(p[DEC])>90 || p[PANNED]>1 ||
        p[ZOOM]>=SKY_ZOOMS || p[FILTER]>=SKY_FILTERS || p[PLANES]>=(1<<SKY_PLANES) ||
        p[COMPARE]>1 || p[CATALOG]>1) return false;
    Tracking selected={.satellite=(int)p[SATELLITE]};
    int object=0;
    if (!tracking_reference_valid(&selected,(int)p[REFERENCE]) || !selection(p,&object)) return false;
    observatory_init(o,1);
    s->theme=(unsigned)p[THEME];
    o->page=(int)p[PAGE];
    o->tab.value=tab_position(o->page);
    o->tracking.satellite=selected.satellite;
    o->tracking.view=(int)p[ORBIT_VIEW];
    o->tracking.mask=(int)p[MASK];
    o->tracking.frequency=(int)p[REFERENCE];
    o->map.layer=(int)p[LAYER];
    o->detail.window=(int)p[HISTORY_WINDOW];
    o->scope.mode=(int)p[TRACE_MODE];
    o->scope.window=(int)p[TRACE_WINDOW];
    o->signal.flat=p[FLAT]!=0;
    o->signal.speed=(float)p[REPLAY_SPEED];
    s->speed=o->page==1 ? o->signal.speed : 1;
    if (p[HAS_SITE]!=0) {
        o->site=o->earth=(Site){p[LATITUDE],p[LONGITUDE],true};
        aim_at(&o->map,o->site);
        o->manual=true;
    }
    SkyView *v=&o->chart;
    v->selected=object;
    v->ra=(float)p[RA];
    v->dec=(float)p[DEC];
    v->panned=p[PANNED]!=0;
    v->zoom=(int)p[ZOOM];
    v->filter=(int)p[FILTER];
    v->compare=p[COMPARE]!=0;
    v->catalog=p[CATALOG]!=0;
    for (int i=0; i<SKY_PLANES; ++i) v->hidden[i]=((int)p[PLANES]>>i)&1;
    return true;
}
#endif
