#include "fcmcpux_stage.h"
#include <math.h>

void fcm_cancel(FcmStage *s)
{
    if (!s) return;
    s->capture = false;
    s->input.touch.pressed = false;
    s->retained = false;
}

bool fcm_begin(FcmStage *s, FcmFrame frame, FcmInput input)
{
    if (!s) return false;
    FcmFrame old = s->canvas.frame;
    if (!fcm_canvas(&s->canvas, frame)) return false;
    s->retained = s->retained && !s->overflow && old.pixels == frame.pixels &&
                  old.stride == frame.stride && old.width == frame.width &&
                  old.height == frame.height && old.clockwise == frame.clockwise;
    s->reused = false;
    s->previous_count = s->count;
    if (!(s->speed > 0 && isfinite(s->speed))) s->speed = 1;
    if (!(s->scale > 0 && isfinite(s->scale))) s->scale = 1;
    if (!(input.seconds >= 0 && isfinite(input.seconds))) input.seconds = 0;
    s->elapsed = input.seconds;
    if (input.seconds > .1f) input.seconds = .1f;
    s->previous = s->input.touch;
    s->input = input;
    if (!s->previous.pressed || s->inspecting) s->capture = false;
    s->count = 0;
    s->overflow = false;
    s->selected = 0;
    if (!s->inspecting || (input.touch.pressed && !s->previous.pressed)) s->selected_id = false;
    return true;
}

double fcm_advance(const FcmStage *s, double seconds, double period)
{
    if (s->paused) return seconds;
    seconds += (double)s->elapsed * (double)s->speed;
    return period > 0 && seconds >= period ? fmod(seconds, period) : seconds;
}

static bool reuse(FcmStage *s)
{
    if (!s->retained || s->inspecting || s->count || s->canvas.calls || s->reused) return false;
    s->reused = true;
    s->count = s->previous_count;
    for (int i = 0; i < s->count; ++i) {
        s->regions[i].calls = 0;
        s->regions[i].ns = 0;
    }
    return true;
}

bool fcm_reuse(FcmStage *s)
{
    return s && !s->previous.pressed && !s->input.touch.pressed && reuse(s);
}

static void finish(FcmStage *s)
{
    if (!s->count) return;
    FcmRegion *r = &s->regions[s->count - 1];
    r->calls = s->canvas.calls - s->first_call;
    if (s->clock_ns) r->ns = s->clock_ns() - s->started;
}

static bool matches(const FcmStage *s, const char *id)
{
    for (int i = 0; i <= FCM_STAGE_ID_MAX && id[i] == s->active_id[i]; ++i)
        if (!id[i]) return true;
    return false;
}

bool fcm_reuse_contact(FcmStage *s, const char *id)
{
    return s && id && s->previous.pressed && s->input.touch.pressed &&
           s->previous.x==s->input.touch.x && s->previous.y==s->input.touch.y &&
           s->capture && matches(s, id) && reuse(s);
}

static bool start(FcmStage *s, FcmRegion region)
{
    if (!region.id || !region.file || s->reused) return false;
    if (s->count == FCM_STAGE_REGIONS) { s->overflow = true; return false; }
    finish(s);
    s->regions[s->count++] = region;
    s->first_call = s->canvas.calls;
    if (s->clock_ns) s->started = s->clock_ns();
    return true;
}

void fcm_profile_at(FcmStage *s, const char *id, const char *file, int line)
{
    start(s,(FcmRegion){id,file,line,0,0,0,0,0,0});
}

int fcm_region_at(FcmStage *s, const char *id, int x, int y, int w, int h,
                  const char *file, int line)
{
    if (w <= 0 || h <= 0 || !id) return 0;
    int length = 0;
    while (id[length]) {
        if (length == FCM_STAGE_ID_MAX) { s->overflow = true; return 0; }
        ++length;
    }
    if (!start(s,(FcmRegion){id,file,line,x,y,w,h,0,0})) return 0;
    FcmStageTouch t = s->input.touch;
    if (!s->capture && !s->selected_id && t.pressed && !s->previous.pressed &&
        t.x >= x && t.y >= y && t.x < (int64_t)x + w && t.y < (int64_t)y + h) {
        for (int i = 0; i <= length; ++i) s->active_id[i] = id[i];
        s->selected_id = s->inspecting;
        s->capture = !s->inspecting;
    }
    if ((!s->capture && !s->selected_id) || !matches(s, id)) return 0;
    if (s->selected_id) { s->selected = s->count; return 0; }
    if (!t.pressed) { s->capture = false; return FCM_RELEASE; }
    return FCM_HIT | (s->previous.pressed ? 0 : FCM_PRESS);
}

void fcm_end(FcmStage *s)
{
    if (s->reused) return;
    finish(s);
    if (!s->selected) s->selected_id = false;
    if (!s->inspecting) return;
    FcmCanvas *c = &s->canvas;
    fcm_reset_clip(c);
    for (int i = 0; i < s->count; ++i) {
        const FcmRegion *r = &s->regions[i];
        if (!r->w) continue; /* Timing only. */
        bool chosen = s->selected == i + 1;
        uint32_t ink = chosen ? 0xffc250 : 0x44fde1;
        float x = (float)r->x, y = (float)r->y;
        float u = x + (float)r->w - 1, v = y + (float)r->h - 1, w = chosen ? 3 : 1;
        fcm_box(c, r->x, r->y, r->w, r->h, 0, ink, ink, chosen ? .16f : .04f);
        fcm_line(c, x,y,u,y,w,ink,.95f);
        fcm_line(c, u,y,u,v,w,ink,.95f);
        fcm_line(c, u,v,x,v,w,ink,.95f);
        fcm_line(c, x,v,x,y,w,ink,.95f);
    }
}

void fcm_gauge(FcmCanvas *c, float x, float y, float r, float value, const FcmTheme *t)
{
    const float start = 2.36f, span = 4.705f;
    value = fmaxf(0, fminf(1, value));
    fcm_arc(c,x,y,r,start,span,5,t->panel,1);
    fcm_arc(c,x,y,r,start,span * value,5,t->accent,1);
    for (int i = 0; i <= 40; ++i) {
        float a = start + span * (float)i / 40, dx = cosf(a), dy = sinf(a);
        float end = r + (i % 5 ? 10 : 15);
        fcm_line(c,x + dx*(r+6),y + dy*(r+6),x + dx*end,y + dy*end,1.2f,
                 t->muted,i % 5 ? .5f : 1);
    }
    float a = start + span * value;
    fcm_circle(c,x + cosf(a)*r,y + sinf(a)*r,5,10,t->highlight,1);
}

void fcm_scope(FcmCanvas *c, int x, int y, int w, int h, const float *samples,
               size_t count, uint32_t ink, float opacity)
{
    if (!samples || count < 2 || w < 2 || h < 2 || !(opacity > 0)) return;
    FcmCanvas plot = *c;
    fcm_clip(&plot, x, y, w, h);
    if (plot.left < c->left) plot.left = c->left;
    if (plot.top < c->top) plot.top = c->top;
    if (plot.right > c->right) plot.right = c->right;
    if (plot.bottom > c->bottom) plot.bottom = c->bottom;
    if (plot.left >= plot.right || plot.top >= plot.bottom) return;
    float step = (float)(w-1)/(float)(count-1), radius = (float)(h-1)*.5f;
    float u = (float)x, v = (float)y + radius*(1-samples[0]);
    for (size_t i=1; i<count; ++i) {
        float a = (float)x + (float)i*step, b = (float)y + radius*(1-samples[i]);
        if (opacity >= .5f) fcm_line(&plot,u,v,a,b,6,ink,.09f*opacity);
        fcm_line(&plot,u,v,a,b,1.65f,ink,opacity);
        u = a;
        v = b;
    }
    c->calls = plot.calls;
}

bool fcm_button_at(FcmStage *s, const char *label, int x, int y, int w, int h,
                   const char *file, int line)
{
    int ev = fcm_region_at(s,label,x,y,w,h,file,line);
    const FcmTheme *t = fcm_theme(s->theme);
    uint32_t ink = ev & FCM_HIT ? t->accent : t->panel;
    fcm_box(&s->canvas,x,y,w,h,8,ink,ink,1);
    fcm_label(&s->canvas,(float)x + ((float)w - fcm_text_width(label,12,1))*.5f,
              (float)y + ((float)h - 12)*.5f,12,1.7f,1,ev & FCM_HIT ? t->background : t->text,label);
    return (ev & FCM_PRESS) != 0;
}

bool fcm_toggle_at(FcmStage *s, const char *label, int x, int y, int w, int h,
                   bool *value, const char *file, int line)
{
    if (!value || !label || w <= 0 || h <= 0) return false;
    bool pressed = (fcm_region_at(s,label,x,y,w,h,file,line) & FCM_PRESS) != 0;
    if (pressed) *value = !*value;
    const FcmTheme *t = fcm_theme(s->theme);
    uint32_t fill = *value ? t->accent : t->panel;
    fcm_box(&s->canvas,x,y,w,h,8,fill,fill,1);
    fcm_label(&s->canvas,(float)x+12,(float)y+((float)h-12)*.5f,12,1.7f,1,
              *value ? t->background : t->text,label);
    fcm_circle(&s->canvas,(float)x+(float)w-16,(float)y+(float)h*.5f,5,*value ? 10 : 2,
               *value ? t->background : t->muted,1);
    return pressed;
}

bool fcm_slider_at(FcmStage *s, const char *id, int x, int y, int w, int h,
                   float *value, const char *file, int line)
{
    if (!value || !id || w < 2 || h <= 0) return false;
    int event = fcm_region_at(s,id,x,y,w,h,file,line);
    float length = (float)(w-1);
    bool changed = false;
    if (event & (FCM_HIT | FCM_RELEASE)) {
        float next = fminf(1, fmaxf(0, ((float)s->input.touch.x-(float)x)/length));
        changed = *value != next;
        *value = next;
    }
    const FcmTheme *t = fcm_theme(s->theme);
    float mid = (float)y+(float)h*.5f, knob = (float)x+length*fminf(1, fmaxf(0, *value));
    fcm_line(&s->canvas,(float)x,mid,(float)x+length,mid,4,t->muted,.6f);
    fcm_line(&s->canvas,(float)x,mid,knob,mid,4,t->accent,1);
    fcm_circle(&s->canvas,knob,mid,7,14,event & FCM_HIT ? t->highlight : t->accent,1);
    return changed;
}
