/* Link the public headers from a host using the documented C contract.
 * No raylib or libvterm header in the host. No window, shell or PTY. */
#include "fcmcpux.h"
#include "fcmcpux_display.h"
#include "fcmcpux_stage.h"
#include "fcmcpux_app.h"
#include "fcmcpux_raylib.h"
#include "fcmcpux_terminal.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "require_assert.h"

static void draw(FcmStage *stage, int *state)
{
    fcm_region(stage,"Pixel",0,0,1,1);
    fcm_dot(&stage->canvas,0,0,0x00ff00,1);
    ++*state;
}
FCM_APPLICATION("Consumer",1,int,draw);

static void emit(const char *bytes,size_t count,void *user)
{
    if(count==1 && *bytes=='x') ++*(int*)user;
}
static bool feed(const uint8_t *bytes,size_t count,void *user)
{
    return fcm_terminal_feed((FcmTerminal *)user,(const char *)bytes,count);
}
int main(void)
{
    int writes=0;
    FcmTerminal *t=fcm_terminal_create(99,20,emit,&writes);
    FcmUi *ui=fcm_create();
    assert(t && ui);
    const FcmLayout *l=fcm_layout(ui,1360,850);
    assert(l && !fcm_layout(ui,0,0) && l->width==1360 && l->height==850);
    assert(fcm_panel_at(l,l->panels[FCM_TERMINAL].x,l->panels[FCM_TERMINAL].y)==FCM_TERMINAL);
    assert(fcm_changed_span(NULL,NULL,0).end==0);
    fcm_terminal_type(t,'x',0);
    uint16_t rgb=0;
    FcmDisplay panel={{&rgb,1,1,1,1,false},FCM_DISPLAY_REMOTE|FCM_DISPLAY_CAPTURE,NULL,feed,t};
    FcmDraw remote={fcm_display_receive,&panel};
    const uint8_t sample=0xe0;
    assert(fcm_display_capture(&panel,&sample,1,1,1,1) && rgb==0xf800);
    FcmStage stage;
    memset(&stage,0,sizeof stage);
    FcmInput input={{0,0,false},0,false,false,-1,-1};
    assert(fcm_begin(&stage,panel.frame,input));
    assert(fcm_application_valid(&fcm_app));
    FcmApplication old=fcm_app;
    old.abi=2;
    assert(!fcm_application_valid(&old));
    old.abi=APP_ABI;
    --old.stage_size;
    assert(!fcm_application_valid(&old));
    int state=0;
    fcm_app.frame(&stage,&state,NULL);
    fcm_end(&stage);
    assert(state==1 && rgb==0x07e0 && stage.regions[0].calls==1);
    uint16_t pixels[20]={0};
    FcmFrame frame={pixels,20,5,4,4,false};
    FcmCanvas canvas;
    assert(fcm_canvas(&canvas,frame));
    fcm_dot(&canvas,1,1,0x00ff00,1);
    for(int i=0;i<20;++i) assert(pixels[i]==(i==6 ? 0x07e0 : 0));
    assert(writes==1 && fcm_draw_terminal(remote,(const uint8_t *)"x",1));
    const FcmTermView *v=fcm_terminal_view(t,true);
    assert(v && v->cells[0].chars[0]=='x');
    fcm_terminal_destroy(t);
    fcm_destroy(ui);
    puts("PASS: external consumer, display, model and layout without graphics");
    return 0;
}
