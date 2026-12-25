/* Inject failures into the wrapper and the engine's custom allocator. */
#include "require_assert.h"
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int fail_at, attempts, owned;
static void *zalloc(size_t n, size_t k)
{
    if (++attempts==fail_at) return NULL;
    void *p=calloc(n,k);
    if(p) owned++;
    return p;
}
static void *resize_block(void *p,size_t n)
{
    if (++attempts==fail_at) return NULL;
    int new_block=!p;
    void *result=realloc(p,n);
    if (result && new_block) owned++;
    return result;
}
static void release(void *p)
{
    if (p) --owned;
    free(p);
}
#define calloc zalloc
#define realloc resize_block
#define free release
#include "src/terminal.c"
#undef free
#undef realloc
#undef calloc
static size_t emitted;
static void sink(const char *p,size_t n,void *u){ (void)p;(void)u;emitted+=n; }
static void print_state(FcmTerminal *t, const char *stage)
{
    const FcmTermView *v=fcm_terminal_view(t,true);
    assert(v);
    int blocks=0,found=0;
    for(int i=0;i<HISTORY;++i) {
        Line l=t->lines[i];
        if(!l.cells) continue;
        ++blocks;
        if(l.cells[0].chars[0]=='Q' && l.cells[1].chars[0]=='7') ++found;
    }
    printf("stage=%s cols=%d history=%d offset=%d allocated_lines=%d synthetic_markers=%d\n",
           stage,v->columns,v->history,v->offset,blocks,found);
    if (!v->history) assert(!blocks && !found);
}
static void run(int w,int h)
{
    FcmTerminal *t=fcm_terminal_create(w,h,sink,NULL);
    assert(t);
    for(int i=0;i<12000;++i) assert(fcm_terminal_feed(t,"Q7\r\n",4));
    print_state(t,"full");
    assert(fcm_terminal_feed(t,"\033[3J",4));
    fcm_terminal_scroll(t,1500);
    print_state(t,"erase-saved");
    assert(fcm_terminal_resize(t,78,h));
    print_state(t,"narrow");
    for(int i=0;i<1500+h;++i) assert(fcm_terminal_feed(t,"XY\r\n",4));
    print_state(t,"reused");
    fcm_terminal_destroy(t);
    assert(!owned);
}
int main(void)
{
    printf("line_cell=%zu render_cell=%zu model=%zu\n",sizeof(VTermScreenCell),sizeof(FcmCell),sizeof(FcmTerminal));
    run(99,20);run(145,33);
    attempts=0;
    FcmTerminal *sample=fcm_terminal_create(99,20,sink,NULL);
    assert(sample);
    int creates=attempts;
    attempts=0;
    assert(fcm_terminal_resize(sample,145,33));
    int resizes=attempts;
    fcm_terminal_destroy(sample);
    for (int i=1;i<=creates;++i) {
        attempts=0; fail_at=i;
        assert(!fcm_terminal_create(99,20,sink,NULL) && !owned);
    }
    for (int i=1;i<=resizes;++i) {
        fail_at=0;
        FcmTerminal *t=fcm_terminal_create(99,20,sink,NULL);
        assert(t && fcm_terminal_feed(t,"T",1));
        attempts=0;fail_at=i;
        assert(!fcm_terminal_resize(t,145,33));
        const FcmTermView *v=fcm_terminal_view(t,true);
        if (i<=2) assert(v && v->columns==99 && v->cells[0].chars[0]=='T');
        else assert(!v && fcm_terminal_failed(t));
        fcm_terminal_destroy(t);
        assert(!owned);
    }
    printf("PASS: allocation failures create=%d resize=%d, first two resize failures recoverable\n",creates,resizes);
    for(int i=0;i<2;++i) {
        fail_at=0;
        FcmTerminal *t=fcm_terminal_create(10,4,sink,NULL);
        assert(t && fcm_terminal_feed(t,"A\r\nB\r\nC\r\nD",10));
        attempts=0; fail_at=i?5:1;
        bool ok=i ? fcm_terminal_resize(t,10,2) : fcm_terminal_feed(t,"\r\n",2);
        assert(!ok);
        fail_at=0;
        bool inspect=fcm_terminal_view(t,true)!=NULL;
        bool retry=fcm_terminal_resize(t,10,4);
        emitted=0; fcm_terminal_type(t,'x',0);
        fcm_terminal_key(t,FCM_ENTER,0);
        fcm_terminal_focus(t,true);
        assert(!emitted && !inspect && !retry && fcm_terminal_failed(t));
        printf("history allocation failure during=%s success=%d view=%d resize_retry=%d outgoing_after_error=%zu\n",
               i?"shrink":"feed",ok,inspect,retry,emitted);
        fcm_terminal_destroy(t);
        assert(!owned);
    }
    printf("wrapper blocks left=%d\n",owned);
}
