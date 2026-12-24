/* In-process queue and backpressure controls. No shell, fork or PTY. */
#include <errno.h>
#include <poll.h>
#include <assert.h>
#include <stdint.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
static int interrupted;
static int polls, first_ready, second, peer, mode;
static uint64_t ns;
static uint64_t now_ns(void)
{
    ns += mode==3 ? 1000000 : 375000;
    return ns;
}
static int second_wait(int count, fd_set *reads, fd_set *writes, fd_set *errors,
                       const struct timespec *left, const sigset_t *mask)
{
    assert(count>0 && FD_ISSET(count-1,reads) && !writes && !errors && !mask);
    assert(!left->tv_sec && left->tv_nsec==625000);
    ++second;
    if (mode==1) {
        assert(write(peer,"z",1)==1);
        return 1;
    }
    if (mode==2) { errno=EINTR; return -1; }
    return 0;
}
static int after_write(struct pollfd *fd, nfds_t n, int timeout)
{
    if (n!=1 || fd->events!=POLLIN || timeout!=1) _exit(4);
    ++polls;
    if (first_ready) { fd->revents=POLLIN; return 1; }
    errno=EINTR;
    return -1;
}
static ssize_t write_once(int fd,const void *bytes,size_t n)
{
    if(interrupted) { interrupted=0; errno=EINTR; return -1; }
    return write(fd,bytes,n);
}
#define write write_once
#define poll after_write
#define pselect second_wait
#define clock_gettime_nsec_np(clock) now_ns()
#include "examples/session.c"
#undef clock_gettime_nsec_np
#undef pselect
#undef poll
#undef write
#include <stdio.h>
#include <sys/socket.h>

static void capacity(size_t count)
{
    Session s={.master=-1};
    FcmTerminal *t=fcm_terminal_create(99,20,session_queue,&s);
    assert(t);
    for (size_t i=0;i<count;++i) fcm_terminal_type(t,'a',0);
    printf("typed=%zu pending=%zu overflow=%d ",count,s.pending,s.overflow);
    assert(s.overflow==(count>sizeof(s.queue)));
    assert(s.pending==(count>sizeof(s.queue)?sizeof(s.queue):count));
    puts("");
    fcm_terminal_destroy(t);
}
int main(void)
{
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    int capacity_hint=4096;
    assert(!setsockopt(pair[0],SOL_SOCKET,SO_SNDBUF,&capacity_hint,sizeof(capacity_hint)));
    for(int i=0;i<2;i++) assert(fcntl(pair[i],F_SETFL,O_NONBLOCK)==0);
    Session s={.master=pair[0]};
    unsigned char data[65536],out[65536];
    for(size_t i=0;i<sizeof(data);++i) data[i]=i*7u;
    session_queue((const char *)data,sizeof(data),&s);
    session_queue("!",1,&s);
    assert(s.overflow && s.pending==65536 && !memcmp(s.queue,data,sizeof(data)));
    int attempts=0;
    size_t got=0;
    interrupted=1;
    assert(flush(&s) && !interrupted && !s.sent && s.pending==sizeof(data));
    assert(!memcmp(s.queue,data,sizeof(data)));
    assert(flush(&s));
    size_t first=s.pending;
    assert(flush(&s));
    printf("two nonblocking flushes: backlog=%zu then %zu\n",first,s.pending);
    while(got<sizeof(data) && ++attempts<128) {
        ssize_t n=read(pair[1],out+got,sizeof(out)-got);
        if(n>0) got+=n;
        assert(flush(&s));
    }
    assert(got==sizeof(data) && !memcmp(out,data,got) && !s.pending && s.sent==got);
    printf("partial writes: matched=%zu attempts=%d\n",got,attempts);
    s.overflow=false;
    FcmTerminal *term=fcm_terminal_create(80,24,session_queue,&s);
    assert(term);
    session_queue("next",4,&s);
    assert(fcm_terminal_feed(term,"\033[6n",4));
    fcm_terminal_type(term,'z',0);
    assert(flush(&s) && read(pair[1],out,sizeof(out))==11 && !memcmp(out,"next\033[1;1Rz",11));
    /* Use an invalid child ID so the final waitpid fails deterministically.
     * A readiness interrupt cannot discard input or re-enter the poll. */
    s.pid=2147483647;
    for(int i=0;i<=10;++i) {
        int prior=polls;
        interrupted=i==10;
        int count=interrupted ? 1 : i;
        session_queue("123456789",(size_t)count,&s);
        assert(session_pump(&s,term)==-1 && errno==ECHILD && !s.pending);
        assert(polls-prior==(i>=1 && i<=8));
        if(count) assert(read(pair[1],out,sizeof(out))==count && !memcmp(out,"123456789",(size_t)count));
    }
    puts("PASS: a single bounded readiness poll only after completed short writes; EINTR retains bytes");
    peer=pair[1];
    for (mode=0;mode<8;++mode) {
        int prior=polls,prev=second;
        first_ready=mode!=4;
        if (mode==5) session_queue("ab",2,&s);
        else {
            session_queue("a",1,&s);
            session_queue("b",1,&s);
        }
        assert(s.joined==(mode!=5));
        uint64_t received=s.received;
        if(mode==7)assert(write(peer,"\033[6n",4)==4);
        else if(mode!=6)assert(write(peer,"y",1)==1);
        assert(session_pump(&s,term)==-1 && errno==ECHILD && !s.pending && !s.joined);
        assert(polls==prior+1 && second-prev==(mode<=2));
        assert(s.received-received==(mode==7?4:mode==6?0:mode==1?2:1));
        assert(read(peer,out,sizeof(out))==(mode==7?8:2) && !memcmp(out,"ab",2));
    }
    assert(!next_chunk(FD_SETSIZE,ns+1000000));
    assert(!next_chunk(-1,ns+1000000) && second==3);
    puts("PASS: joined input shares a 1 ms deadline; one follow-up, timeout, EINTR, late, single, silent and reply paths");
    fcm_terminal_destroy(term);
    close(pair[0]);close(pair[1]);
    capacity(65535);capacity(65536);capacity(65537);
    char **env=shell_environment();
    assert(env && env!=environ);
    int term_count=0;
    for(int i=0;env[i];i++) {
        assert(strncmp(env[i],"MAKEFLAGS=",10));
        if(!strncmp(env[i],"TERM=",5)) {assert(!strcmp(env[i],"TERM=xterm-256color"));term_count++;}
    }
    assert(term_count==1);
    free(env);
    Session closed={.master=-1};
    assert(!session_resize(&closed,1,24) && errno==EINVAL);
    assert(!session_start(&closed,80,1,true) && errno==EINVAL);
    struct sigaction ignore={.sa_handler=SIG_IGN}, saved;
    assert(!sigaction(SIGCHLD,&ignore,&saved));
    assert(!session_start(&closed,80,24,true) && errno==ECHILD && !closed.pid && closed.master==-1);
    assert(!sigaction(SIGCHLD,&saved,NULL));
    puts("PASS: EINTR, backpressure, rejection, ordered reply, recovery and child-only environment");
    return 0;
}
