/* Sky coordinates, geometry and queries. No platform services or allocation. */
#include "sky.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RAD 0.017453292519943295f

const SkyObject sky_objects[] = {
#include "catalog.inc"
};
const int sky_count = sizeof sky_objects / sizeof *sky_objects;

SkyBasis sky_basis(float ra, float dec)
{
    float a=cosf(ra*RAD), b=sinf(ra*RAD), c=cosf(dec*RAD), d=sinf(dec*RAD);
    return (SkyBasis){{-b,a,0},{-a*d,-b*d,c},{a*c,b*c,d}};
}

SkyVector sky_pole(int plane)
{
    static const float poles[SKY_PLANES][2] = {
        {192.85948f,27.12825f}, {270,90-23.4392911f}, {286.13f,63.87f}
    };
    return sky_basis(poles[plane][0],poles[plane][1]).sight;
}

static SkyVector sum(SkyVector a, float m, SkyVector b, float n)
{
    return (SkyVector){m*a.x+n*b.x,m*a.y+n*b.y,m*a.z+n*b.z};
}

static float dot(SkyVector a, SkyVector b)
{
    return a.x*b.x+a.y*b.y+a.z*b.z;
}

SkyVector sky_disk(const SkyObject *o, bool flip)
{
    SkyBasis b=sky_basis(o->ra,o->dec);
    SkyVector minor=sum(b.east,cosf(o->pa*RAD),b.north,-sinf(o->pa*RAD));
    /* PA defines an unoriented line. Both tilts have the same sky projection. */
    return sum(b.sight,cosf(o->incl*RAD),minor,(flip?-1:1)*sinf(o->incl*RAD));
}

float sky_angle(SkyVector a, SkyVector b)
{
    float d=dot(a,b);
    return isfinite(d) ? acosf(fminf(1,fabsf(d)))/RAD : NAN;
}

bool sky_project(SkyBasis view, SkyVector ray, float scale, SkyPoint *p)
{
    float d=1+dot(ray,view.sight);
    if (d<.1f) return false; /* antipode, well outside even the widest chart */
    p->x=-scale*dot(ray,view.east)/d;
    p->y=-scale*dot(ray,view.north)/d;
    return true;
}

SkyPoint sky_axis(SkyBasis view, const SkyObject *o)
{
    /* Differential of the same projection. The local north direction
     * rotates substantially across the wide chart, especially near a pole. */
    SkyBasis b=sky_basis(o->ra,o->dec);
    SkyVector axis=sum(b.east,sinf(o->pa*RAD),b.north,cosf(o->pa*RAD));
    float d=1+dot(b.sight,view.sight);
    if (d<.1f) return (SkyPoint){NAN,NAN};
    SkyVector v=sum(axis,1,b.sight,-dot(axis,view.sight)/d);
    return (SkyPoint){-dot(v,view.east),-dot(v,view.north)};
}

bool sky_matches(const SkyObject *o, int filter)
{
    const char *k=o->kind;
    switch (filter) {
    case ALL_SKY: return true;
    case STARS: return (k[0]=='*' && k[1]!='A') || !strcmp(k,"Nova");
    case CLUSTERS: return !strcmp(k,"GCl") || !strcmp(k,"OCl") || !strcmp(k,"*Ass") ||
                          !strcmp(k,"Cl+N") || !strcmp(k,"Other");
    case NEBULAE: return !strcmp(k,"Cl+N") || !strcmp(k,"SNR") || !strcmp(k,"HII") ||
                         !strcmp(k,"Neb") || !strcmp(k,"PN") || !strcmp(k,"EmN") ||
                         !strcmp(k,"RfN") || !strcmp(k,"DrkN");
    case GALAXIES: return k[0]=='G' && k[1]!='C';
    case DISKS: return isfinite(o->incl) && isfinite(o->pa);
    default: return false;
    }
}

/* The touch keyboard uses letters and digits. Ignore punctuation and spaces
 * in names, and leading numeric padding in designations such as NGC 0224. */
static void key(char *out, const char *text)
{
    bool digits=false;
    for (; *text; ++text) {
        char c=*text;
        if (c>='a' && c<='z') c=(char)(c-'a'+'A');
        if (c>='0' && c<='9') {
            if (!digits && c=='0' && text[1]>='0' && text[1]<='9') continue;
            digits=true;
        } else if (c>='A' && c<='Z') digits=false;
        else continue; /* preserve runs of digits across punctuation */
        *out++=c;
    }
    *out=0;
}

int sky_find(const char *query, int offset, int results[SKY_RESULTS])
{
    char q[28], id[28], name[28], m[8];
    snprintf(name,sizeof name,"%s",query);
    key(q,name);
    if (!strcmp(q,"LMC")) strcpy(q,"LARGEMAGELLANICCLOUD");
    if (!strcmp(q,"SMC")) strcpy(q,"SMALLMAGELLANICCLOUD");
    if (!strncmp(q,"MESSIER",7) && q[7]>='0' && q[7]<='9')
        memmove(q+1,q+7,strlen(q+7)+1);
    int count=0, exact=-1, previous=-1;
    size_t nquery=strlen(q);
    if (offset<0) offset=0;
    for (int i=0; i<sky_count; ++i) {
        const SkyObject *o=&sky_objects[i];
        if (*q) {
            key(id,o->id);
            key(name,o->name);
            m[0]=0;
            if (o->messier) snprintf(m,sizeof m,"M%u",o->messier);
            if (strncmp(id,q,nquery) && strncmp(m,q,nquery) && !strstr(name,q)) continue;
            if (exact<0 && (!strcmp(id,q) || !strcmp(m,q) || !strcmp(name,q))) {
                exact=i;
                continue;
            }
        }
        if (count==offset-1) previous=i;
        if (count>=offset && count-offset<SKY_RESULTS) results[count-offset]=i;
        ++count;
    }
    if (exact>=0) {
        int n=count-offset<SKY_RESULTS ? count-offset : SKY_RESULTS-1;
        for (int j=n; j>0; --j) results[j]=results[j-1];
        results[0]=offset ? previous : exact;
        ++count;
    }
    return count;
}
