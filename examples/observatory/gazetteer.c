/* Offline place queries. Only Observatory links the tables; see PLACES.md. */
#include "gazetteer.h"
#include <limits.h>
#include <math.h>
#include <string.h>
#include "gazetteer.inc"

#define RAD 0.017453292519943295
#define EARTH_KM 6371.0
#define COUNT(a) ((int)(sizeof (a)/sizeof *(a)))

static Site location(int lat, int lon)
{
    return (Site){lat/100000., lon/100000., true};
}

Site place_site(const Place *place)
{
    return location(place->lat,place->lon);
}

Site place_zip(const char *digits)
{
    if (strlen(digits)!=5) return (Site){0};
    int code=0;
    for (int i=0; i<5; ++i) {
        if (digits[i]<'0' || digits[i]>'9') return (Site){0};
        code=code*10+digits[i]-'0';
    }
    int lo=0, hi=COUNT(postal);
    while (lo<hi) {
        int i=(lo+hi)/2;
        if (postal[i].code==code) return location(postal[i].lat,postal[i].lon);
        if (postal[i].code<code) lo=i+1;
        else hi=i;
    }
    return (Site){0};
}

static double span(int range)
{
    return range ? sin(range/EARTH_KM) : 1;
}

Site place_pick(Site center, int range, double x, double y)
{
    if (!(x*x+y*y<=1)) return (Site){0};
    return place_pan(center,range,x,y);
}

Site place_pan(Site center, int range, double x, double y)
{
    if (x==0 && y==0) return center;
    double k=span(range), sn=sin(center.lat*RAD), cs=cos(center.lat*RAD);
    double east=x*k, up=-y*k, z=sqrt(fmax(0,1-east*east-up*up));
    double forward=z*cs-up*sn;
    return (Site){atan2(up*cs+z*sn,hypot(east,forward))/RAD,
                  remainder(center.lon+atan2(east,forward)/RAD,360),true};
}

typedef struct { double sn, cs, lon, scale; } Projection;

static Projection projection(Site center, int range)
{
    return (Projection){sin(center.lat*RAD),cos(center.lat*RAD),center.lon,1/span(range)};
}

static double project(Projection p, int lat, int lon, double *x, double *y)
{
    double a=(lon/100000.-p.lon)*RAD, b=lat*(RAD/100000.);
    double north=sin(b), forward=cos(b)*cos(a);
    *x=p.scale*cos(b)*sin(a);
    *y=p.scale*(forward*p.sn-north*p.cs);
    return forward*p.cs+north*p.sn;
}

static void insert(Nearby rows[PLACE_ROWS], Nearby hit)
{
    int i=PLACE_ROWS;
    while (i && (!rows[i-1].place || hit.km<rows[i-1].km)) {
        if (i<PLACE_ROWS) rows[i]=rows[i-1];
        --i;
    }
    if (i<PLACE_ROWS) rows[i]=hit;
}

int place_near(Site center, int range, int filter, Nearby rows[PLACE_ROWS],
               void (*visit)(void *, const Nearby *), void *context)
{
    static const struct { const Place *data; int count, kind; } groups[] = {
        {cities,COUNT(cities),TOWNS}, {towns,COUNT(towns),TOWNS},
        {airports,COUNT(airports),AIRPORTS}, {heliports,COUNT(heliports),HELIPADS},
        {rail,COUNT(rail),TRAINS}, {bus,COUNT(bus),BUSES}
    };
    Projection p=projection(center,range);
    Nearby best[PLACE_KINDS][PLACE_ROWS]={0};
    double latitude=range/(EARTH_KM*RAD);
    double south=(center.lat-latitude)*100000, north=(center.lat+latitude)*100000;
    for (int g=0; g<(range ? COUNT(groups) : 1); ++g) {
        int kind=groups[g].kind;
        if (range && filter && filter!=kind) continue;
        const Place *data=groups[g].data;
        /* Each group is ordered south to north. Only a narrow strip can
         * intersect the local disc, even at a pole or across the date line. */
        int start=0, end=groups[g].count;
        while (range && start<end) {
            int mid=(start+end)/2;
            if (data[mid].lat<south) start=mid+1;
            else end=mid;
        }
        for (int i=start; i<groups[g].count && (!range || data[i].lat<=north); ++i) {
            const Place *q=data+i;
            double x,y,z=project(p,q->lat,q->lon,&x,&y);
            if (range && (z<=0 || x*x+y*y>1)) continue;
            double km=EARTH_KM*atan2(hypot(x,y)/p.scale,z);
            Nearby hit={q,kind,km,(float)x,(float)y};
            if (visit && z>0) visit(context,&hit);
            if (range && km<.001) continue; /* Already at this landmark. */
            insert(best[kind],hit);
        }
    }
    memset(rows,0,PLACE_ROWS*sizeof *rows);
    int count=0;
    for (int k=1; k<PLACE_KINDS; ++k) {
        if (!best[k][0].place) continue;
        insert(rows,best[k][0]);
        ++count;
    }
    Nearby extra[PLACE_ROWS]={0};
    for (int k=1; k<PLACE_KINDS; ++k)
        for (int i=1; i<PLACE_ROWS && best[k][i].place; ++i) insert(extra,best[k][i]);
    for (int i=0; count<PLACE_ROWS && extra[i].place; ++i) {
        insert(rows,extra[i]);
        ++count;
    }
    return count;
}

typedef struct { FcmCanvas *canvas; int x, y, radius; } Lights;

static void light(void *context, const Nearby *row)
{
    Lights *map=context;
    int x=map->x+(int)roundf(map->radius*row->x);
    int y=map->y+(int)roundf(map->radius*row->y);
    fcm_dot(map->canvas,x,y,0xffdf9c,.57f);
}

int place_cities(FcmCanvas *c, Site center, int x, int y, int radius, Nearby rows[PLACE_ROWS])
{
    Lights map={c,x,y,radius};
    return place_near(center,0,ALL_PLACES,rows,light,&map);
}

/* Clip each coastline/lakeshore segment to the same projected unit disc. */
void place_shores(FcmCanvas *c, Site center, int range, int x, int y, int radius, uint32_t ink)
{
    Projection p=projection(center,range);
    double latitude=range/(EARTH_KM*RAD);
    double south=(center.lat-latitude)*100000, north=(center.lat+latitude)*100000;
    for (int i=1; i<COUNT(shores); ++i) {
        int a=shores[i-1].lat, b=shores[i].lat;
        if (a==INT_MAX || b==INT_MAX || (a<south && b<south) || (a>north && b>north)) continue;
        double u,v,s,t;
        if (project(p,a,shores[i-1].lon,&u,&v)<=0 || project(p,b,shores[i].lon,&s,&t)<=0) continue;
        double dx=s-u, dy=t-v, length=dx*dx+dy*dy, cross=u*dy-v*dx;
        if (length==0 || cross*cross>=length) continue;
        double mid=-(u*dx+v*dy)/length, half=sqrt(length-cross*cross)/length;
        double start=fmax(0,mid-half), end=fmin(1,mid+half);
        if (start>=end) continue;
        fcm_line(c,x+radius*(float)(u+start*dx),y+radius*(float)(v+start*dy),
                 x+radius*(float)(u+end*dx),y+radius*(float)(v+end*dy),1.6f,ink,.58f);
    }
}
