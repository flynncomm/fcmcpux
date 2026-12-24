/* Link the three headers from a host using the documented C contract.
 * No raylib or libvterm header in the host. No window, shell or PTY. */
#include "fcmcpux.h"
#include "fcmcpux_raylib.h"
#include "fcmcpux_terminal.h"
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
static void emit(const char *bytes,size_t count,void *user)
{
    if(count==1 && *bytes=='x') ++*(int*)user;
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
    assert(writes==1 && fcm_terminal_feed(t,"x",1));
    const FcmTermView *v=fcm_terminal_view(t,true);
    assert(v && v->cells[0].chars[0]=='x');
    fcm_terminal_destroy(t);
    fcm_destroy(ui);
    puts("PASS: external C consumer, model and layout only");
    return 0;
}
