/* In-process queue and backpressure controls. No shell, fork or PTY. */
#include <errno.h>
#include <poll.h>
#include "require_assert.h"
#include <stdbool.h>
#include <stdint.h>
#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static int interrupted;
static int polls, first_ready, second, peer, mode;
static uint64_t ns;
static bool closing;
static uint64_t exits;
static int denied, signals_sent, waits, slept;
static uint64_t now_ns(void)
{
    if (closing) return ns;
    ns += mode==3 ? 1000000 : 375000;
    return ns;
}
static pid_t fake_wait(pid_t pid, int *status, int flags)
{
    if (!closing) return waitpid(pid,status,flags);
    assert(pid==42 && flags==WNOHANG);
    if (denied==2) { ns+=1000000; ++waits; errno=EINTR; return -1; }
    if (!waits++) { errno=EINTR; return -1; }
    if (!exits) { errno=ECHILD; return -1; }
    if (ns<exits) return 0;
    *status=0;
    return pid;
}
static int fake_signal(pid_t pid,int sig)
{
    assert(closing && pid==42 && waits>=2);
    assert(sig==(signals_sent ? SIGKILL : SIGHUP));
    if (signals_sent) assert(ns==500000000);
    ++signals_sent;
    if (denied) { errno=EPERM; return -1; }
    return 0;
}
static int interrupted_sleep(const struct timespec *delay,struct timespec *unused)
{
    assert(closing && !unused && !delay->tv_sec && delay->tv_nsec>0 && delay->tv_nsec<=10000000);
    ++slept;
    ns+=delay->tv_nsec<3000000 ? (uint64_t)delay->tv_nsec : 3000000;
    errno=EINTR;
    return -1;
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
static int read_error;
static size_t supply, read_limit;
static ssize_t read_once(int fd,void *bytes,size_t n)
{
    if (read_error) { errno=read_error; read_error=0; return -1; }
    if (read_limit && n>read_limit) n=read_limit;
    if (!supply) return read(fd,bytes,n);
    if (n>supply) n=supply;
    memset(bytes,'x',n);
    supply-=n;
    return (ssize_t)n;
}
#define read read_once
#define write write_once
#define poll after_write
#define pselect second_wait
#define clock_gettime_nsec_np(clock) now_ns()
#define nanosleep interrupted_sleep
#define waitpid fake_wait
#define kill fake_signal
#include "examples/session.c"
#undef kill
#undef waitpid
#undef nanosleep
#undef clock_gettime_nsec_np
#undef pselect
#undef poll
#undef write
#undef read
#include <stdio.h>
#include <sys/socket.h>

static void shutdown_cases(void)
{
    closing=true;
    const uint64_t end[]={300000000,1000000000,12000000,UINT64_MAX,UINT64_MAX,0};
    for (int i=0;i<6;++i) {
        Session s={.master=-1,.pid=42};
        ns=0;
        waits=slept=signals_sent=0;
        exits=end[i];
        denied=i==2 || i==3;
        session_queue("queued",6,&s);
        bool ok=session_close(&s);
        assert(ok==(i<3) && s.reaped==ok && !s.pending && !s.queue[0]);
        if (!ok) assert(errno==(i==5 ? ECHILD : denied ? EPERM : ETIMEDOUT));
        assert(signals_sent==(i==5 ? 0 : i==0 || i==2 ? 1 : 2));
        assert(ns==(exits>1000000000 ? 1000000000 : exits));
        if (i==0) assert(slept>50);
        if (i==3 || i==4) {
            exits=ns;
            assert(session_close(&s) && s.reaped && signals_sent==2);
        }
        if (s.reaped) {
            int before=waits;
            assert(session_close(&s) && before==waits);
        }
    }
    Session interrupted_wait={.master=-1,.pid=42};
    ns=0;
    denied=2;
    waits=signals_sent=0;
    assert(!session_close(&interrupted_wait) && errno==ETIMEDOUT);
    assert(ns==10000000 && waits==10 && !signals_sent && !interrupted_wait.reaped);
    exits=ns;
    assert(session_close(&interrupted_wait)==false && errno==ETIMEDOUT);
    denied=0;
    assert(session_close(&interrupted_wait) && interrupted_wait.reaped && !signals_sent);
    closing=false;
    puts("PASS: interrupted shutdown, final-deadline exit, denied signals, retry and lost ownership");
}

/* A socket pair has no child. ECHILD at the final waitpid distinguishes
 * an exhausted input stream from a pump that hit its byte budget. */
static FcmTerminal *open_pair(Session *s, int pair[2])
{
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    for(int i=0;i<2;++i) assert(fcntl(pair[i],F_SETFL,O_NONBLOCK)==0);
    *s=(Session){.pid=2147483647,.master=pair[0]};
    FcmTerminal *t=fcm_terminal_create(80,24,session_queue,s);
    assert(t);
    return t;
}

static void close_pair(Session *s, FcmTerminal *t, int other)
{
    s->pid=0;
    assert(session_close(s) && s->master==-1);
    close(other);
    fcm_terminal_destroy(t);
}

/* A nonblocking writer may stop inside a character or escape sequence.
 * Only a complete report request should generate a reply. */
static void split_reply(void)
{
    int pair[2];
    Session s;
    FcmTerminal *t=open_pair(&s,pair);
    int prior=polls, prev=second;
    char reply[16];
    assert(write(pair[1],"a\xe7",2)==2);
    read_error=EINTR;
    assert(session_pump(&s,t)==-1 && errno==ECHILD && s.received==2);
    assert(write(pair[1],"\x95\x8c\033[6",5)==5);
    assert(session_pump(&s,t)==-1 && errno==ECHILD && s.received==7);
    assert(read(pair[1],reply,sizeof(reply))==-1 && errno==EAGAIN);
    assert(write(pair[1],"n",1)==1);
    assert(session_pump(&s,t)==-1 && errno==ECHILD && s.received==8);
    const FcmTermView *v=fcm_terminal_view(t,true);
    assert(v && v->cells[0].chars[0]=='a' && v->cells[1].chars[0]==0x754c);
    assert(read(pair[1],reply,sizeof(reply))==6 && !memcmp(reply,"\033[1;4R",6));
    assert(session_pump(&s,t)==-1 && errno==ECHILD && s.received==8);
    assert(read(pair[1],reply,sizeof(reply))==-1 && errno==EAGAIN);
    read_error=EBADF;
    assert(session_pump(&s,t)==-1 && errno==EBADF && s.received==8);
    /* A continuous writer cannot extend the 256 KiB per-frame limit. */
    supply=256*1024+1;
    assert(session_pump(&s,t)==0 && s.received==8+256*1024 && supply==1);
    assert(session_pump(&s,t)==-1 && errno==ECHILD && s.received==9+256*1024 && !supply);
    assert(polls==prior && second==prev);
    close_pair(&s,t,pair[1]);
    puts("PASS: split UTF-8, ordered reply, interrupted read, fatal error and 256 KiB cap");
}

/* Reproduce the four reads observed for a 3,374-byte batch. Check every
 * character, including the prefix that scrolled into history. */
static void split_batch(void)
{
    int pair[2];
    Session s;
    FcmTerminal *t=open_pair(&s,pair);
    char data[3374];
    for(size_t i=0;i<sizeof(data);i++) data[i]=(char)('A'+i%23);
    for(size_t i=0;i<sizeof(data);i+=1024) {
        size_t n=sizeof(data)-i<1024 ? sizeof(data)-i : 1024;
        assert(write(pair[1],data+i,n)==(ssize_t)n);
        assert(session_pump(&s,t)==-1 && errno==ECHILD && s.received==i+n);
    }
    assert(s.received==sizeof(data) && !s.pending);
    const FcmTermView *v=fcm_terminal_view(t,true);
    assert(v && v->history==19);
    size_t first=(size_t)v->history*80;
    for(size_t i=first;i<sizeof(data);i++) assert(v->cells[i-first].chars[0]==(uint32_t)data[i]);
    fcm_terminal_scroll(t,v->history);
    v=fcm_terminal_view(t,true);
    assert(v && v->offset==19);
    for(size_t i=0;i<first;i++) assert(v->cells[i].chars[0]==(uint32_t)data[i]);
    close_pair(&s,t,pair[1]);
    puts("PASS: 1024 + 1024 + 1024 + 302 bytes in order across four pumps");
}

static void check_row(const FcmTermView *v,int row,const char *text)
{
    assert(v && row>=0 && row<v->rows && strlen(text)<=(size_t)v->columns);
    for (int i=0;text[i];i++)
        assert(v->cells[row*v->columns+i].chars[0]==(unsigned char)text[i]);
}

/* Reproduce one complete group from the four-batch diagnostic. The peer
 * refills after the pump has run dry. Check the old reply through the last
 * batch and the new one on the first pump that actually receives it. */
static void reply_behind_output(void)
{
    int pair[2];
    Session s;
    FcmTerminal *t=open_pair(&s,pair);
    assert(fcm_terminal_resize(t,145,33));
    const char initial[]="Reply 028 verified\r\nBatch 0108\033[3;r\033[3;1H";
    assert(fcm_terminal_feed(t,initial,sizeof(initial)-1));
    char data[4*3374+32+1];
    size_t len=0;
    for (int batch=109;batch<=112;batch++) {
        for (int row=0;row<50;row++) {
            assert(snprintf(data+len,sizeof(data)-len,
                "\033[36mStreaming row %02d\033[0m | ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789\r\n",row)==67);
            len+=67;
        }
        assert(snprintf(data+len,sizeof(data)-len,"\0337\033[2;1H\033[2KBatch %04d\0338",batch)==24);
        len+=24;
        fcm_terminal_type(t,'f',0);
    }
    assert(snprintf(data+len,sizeof(data)-len,"\0337\033[1;1H\033[2KReply 029 verified\0338")==32);
    len+=32;
    const size_t refills[]={1024,1024,1024,302,1024,2350,3374,3374,32};
    char input[8];
    assert(flush(&s) && read(pair[1],input,sizeof(input))==4 && !memcmp(input,"ffff",4));
    assert(session_pump(&s,t)==-1 && errno==ECHILD && !s.received);
    fcm_terminal_type(t,'v',0);
    first_ready=1;
    read_limit=1024;
    size_t offset=0;
    for (size_t i=0;i<sizeof(refills)/sizeof(*refills);i++) {
        size_t n=refills[i];
        assert(n<=len-offset && write(pair[1],data+offset,n)==(ssize_t)n);
        struct pollfd fd={.fd=pair[0],.events=POLLIN};
        assert(poll(&fd,1,0)==1 && fd.revents==POLLIN);
        assert(session_pump(&s,t)==-1 && errno==ECHILD);
        if (!i) assert(read(pair[1],input,sizeof(input))==1 && input[0]=='v');
        offset+=n;
        assert(s.received==offset && s.sent==5 && !s.pending && !s.overflow);
        assert(poll(&fd,1,0)==0);
        const FcmTermView *v=fcm_terminal_view(t,true);
        check_row(v,0,offset<len ? "Reply 028 verified" : "Reply 029 verified");
        char label[24];
        snprintf(label,sizeof(label),"Batch %04zu",108+offset/3374);
        check_row(v,1,label);
        if (offset%3374==0 || offset==len) check_row(v,31,"Streaming row 49");
    }
    assert(offset==len);
    read_limit=0;
    close_pair(&s,t,pair[1]);
    puts("PASS: 13496 bytes of colored output before a 32-byte reply across nine refills");
}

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
    split_reply();
    split_batch();
    reply_behind_output();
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
    shutdown_cases();
    puts("PASS: EINTR, backpressure, rejection, ordered reply, recovery and child-only environment");
    return 0;
}
