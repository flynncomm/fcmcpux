#ifndef OBSERVATORY_OBSERVER_H
#define OBSERVATORY_OBSERVER_H

#include "sky.h"

typedef struct {
    char number[2][13];
    int field;
    bool open, replace, pending;
    int ticket;
} SiteEditor;

void site_open(SiteEditor *editor, Site site);
/* True only on an explicit Apply or Clear site. */
bool site_editor(FcmStage *s, SiteEditor *editor, Site *site, Site aim, struct Weather *adapter,
                 Site *preview);

#endif
