/* Drive the original console helpers with a different visible test script.
 * No keyboard callbacks registered. Only our isolated Bash and its own
 * synchronous foreground cat or sleep use the single terminal device. */
#include "smoke.h"
#include "window.h"
#include <rlgl.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <termios.h>
#include <stdarg.h>

/* Fail just the parent's post-fork setup in a separate visible launch.
 * All other test sessions take the normal fcntl path. */
static bool fail_setup;
static int setup(int fd, int cmd, ...)
{
    if (cmd == F_GETFL) return fcntl(fd,cmd);
    if (fail_setup && cmd == F_SETFD) { errno=EIO; return -1; }
    va_list args;
    va_start(args,cmd);
    int flags=va_arg(args,int);
    va_end(args);
    return fcntl(fd,cmd,flags);
}
#define fcntl setup
#include "examples/session.c"
#undef fcntl

enum Phase { OPEN, READY, ENTER_DIR, LEAVE_DIR, FILLED, SMALL, BACK, EARLY, COPY_JOB, COPY_DONE, PASTED, INTERRUPT, STATUS, CLOSING, CLOSED };
static char private_text[32];
static int copies;
static void copy(const char *text)
{
    snprintf(private_text,sizeof(private_text),"%s",text);
    ++copies;
}
static const char *clipboard(void) { return private_text; }
static pid_t foreground(const Session *s, const char *expected)
{
    pid_t children[8]={0},jobs[8]={0};
    if (proc_listchildpids(getpid(),children,sizeof(children))<0 ||
        children[0]!=s->pid || children[1] ||
        proc_listchildpids(s->pid,jobs,sizeof(jobs))<0 ||
        jobs[0]<=0 || jobs[1]) return 0;
    struct proc_bsdinfo job={0}, shell={0};
    char name[128];
    struct stat st;
    if(proc_pidinfo(jobs[0],PROC_PIDTBSDINFO,0,&job,sizeof(job))!=sizeof(job) ||
       proc_pidinfo(s->pid,PROC_PIDTBSDINFO,0,&shell,sizeof(shell))!=sizeof(shell) ||
       ioctl(s->master,TIOCPTYGNAME,name) || stat(name,&st)) return 0;
    if (strcmp(job.pbi_comm,expected) || job.pbi_ppid!=(unsigned)s->pid ||
        job.e_tdev!=(uint32_t)st.st_rdev || job.e_tdev!=shell.e_tdev ||
        !(job.pbi_flags & PROC_FLAG_CTTY) || !(shell.pbi_flags & PROC_FLAG_CTTY) ||
        job.e_tpgid!=job.pbi_pgid || job.pbi_pgid!=(uint32_t)jobs[0] ||
        job.e_tpgid!=shell.e_tpgid) return 0;
    return jobs[0];
}
static void show(const FcmTermView *v)
{
    printf("screen grid=%dx%d alternate=%d history=%d offset=%d\n",
           v->columns,v->rows,v->alternate,v->history,v->offset);
    for (int y=0;y<v->rows;y++) {
        char out[128]={0};
        for (int x=0;x<v->columns && x<127;x++) {
            unsigned ch=v->cells[y*v->columns+x].chars[0];
            out[x]=ch>0 && ch<128 ? (char)ch : ' ';
        }
        for(int i=126;i>=0 && (out[i]==0 || out[i]==' ');--i) out[i]=0;
        printf("  %02d |%s|\n",y,out);
    }
}
static int gone(pid_t p)
{
    return p>0 && kill(p,0)==-1 && errno==ESRCH;
}
#define REQUIRE(cond) do { if(!(cond)) {fprintf(stderr,"Harness failure phase=%d line=%d: %s\n",phase,__LINE__,#cond); goto cleanup;} } while(0)
int main(int argc, char **argv)
{
    if(argc>2) return 2;
    fail_setup=argc==2 && !strcmp(argv[1],"--fail-setup");
    bool stubborn=argc==2 && !strcmp(argv[1],"--ignore-hup");
    setvbuf(stdout,NULL,_IONBF,0);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE|FLAG_WINDOW_HIGHDPI|FLAG_WINDOW_ALWAYS_RUN);
    InitWindow(1360,850,"FCMCPUx / visible test / isolated shell");
    SetWindowMinSize(1000,660);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    enum Phase phase=OPEN;
    Console c={.session.master=-1,.smoke=true,.action=console_action,.copy=copy,.clipboard=clipboard};
    Session *s=&c.session;
    pid_t pid=0,first=0,last=0;
    int master=-1;
    GLFWwindow *window=glfwGetCurrentContext();
    FcmUi *ui=fcm_create();
    Type *type=type_create();
    Grid *display=grid_create(type);
    FcmSurface *surface=NULL;
    Directory *dir=directory_open();
    char launch[PATH_MAX], child[PATH_MAX];
    double start=GetTime();
    int frames=0,checked=0,alt=0,mainrows=0;
    bool finished=false;
    int sentinel=open("/dev/null",O_RDONLY);
    struct sigaction before,after;
    REQUIRE(sentinel>=3 && !fcntl(sentinel,F_GETFD) && !sigaction(SIGCHLD,NULL,&before));
    REQUIRE(ui && type && display && dir && window && IsWindowReady());
    REQUIRE(getcwd(launch,sizeof launch) && realpath("assets",child));
    while(!WindowShouldClose() && GetTime()-start < 12) {
        bool focus=shell_ready(window);
        c.focused=focus;
        if(pid) REQUIRE(focus && pid==s->pid && s->master==master && !s->reaped);
        const FcmLayout *l=fcm_layout(ui,GetScreenWidth(),GetScreenHeight());
        REQUIRE(l);
        FcmRect grid=l->panels[FCM_TERMINAL];
        REQUIRE(resize(&c,&surface,grid));
        if(pid) {
            REQUIRE(session_pump(s,c.term)==0);
            struct winsize ws;
            REQUIRE(!ioctl(master,TIOCGWINSZ,&ws) && ws.ws_col==c.cols && ws.ws_row==c.rows);
            if (phase>READY && phase<=EARLY) {
                REQUIRE(check_owner(s));
                ++checked;
            }
        }
        const FcmTermView *v=fcm_terminal_view(c.term,true);
        REQUIRE(v);
        Painter p={type,v};
        int cells=fcm_surface_update(surface,v->ids,c.cols*c.rows,paint_cells,&p);
        REQUIRE(cells>=0);
        FcmRect dest=grid_area(grid,c.cols,c.rows);
        directory_terminal(dir,display,l->panels[FCM_FILES],dest,v,(FcmSpan){0},s->pid,false);
        grid_update(display,(GridInfo){.cols=c.cols,.rows=c.rows,.painted=cells,.pid=s->pid,
                    .received=s->received,.sent=s->sent,.smoke=true,.history=v->history,
                    .offset=v->offset,.alternate=v->alternate});
        BeginDrawing();
        ClearBackground((Color){5,8,13,255});
        grid_panels(display,l,false);
        files(type,l->panels[FCM_FILES],dir,false);
        grid_present(display,surface,dest,selection(&c,v,dest,false));
        grid_heading(type,l->panels[FCM_KEYBOARD],"KEYBOARD","EN-US");
        keyboard(type,key_area(l->panels[FCM_KEYBOARD]),&c.keyboard,(Vector2){-1,-1});
        if (phase==EARLY && argc==2 && !stubborn) {
            rlDrawRenderBatchActive();
            Image image=LoadImageFromScreen();
            int sx=image.width/GetScreenWidth(),sy=image.height/GetScreenHeight();
            Image crop=ImageFromImage(image,(Rectangle){dest.x*sx,dest.y*sy,dest.width*sx,dest.height*sy});
            REQUIRE(ExportImage(crop,argv[1]));
            UnloadImage(crop);
            UnloadImage(image);
        }
        EndDrawing();
        ++frames;
        if (!shell_ready(window)) {
            REQUIRE(!pid);
            continue;
        }
        switch(phase) {
        case OPEN:
            REQUIRE(c.cols==99 && c.rows==20 && check_owner(s));
            puts("Before setup: exposed=1, no child");
            if (fail_setup) {
                REQUIRE(!session_start(s,c.cols,c.rows,true) && errno==EIO);
                REQUIRE(s->pid>0 && s->reaped && s->master==-1 && gone(s->pid));
                REQUIRE(!fcntl(sentinel,F_GETFD) && !sigaction(SIGCHLD,NULL,&after) &&
                        before.sa_handler==after.sa_handler && before.sa_flags==after.sa_flags);
                REQUIRE(check_owner(&(Session){.master=-1}));
                puts("PASS: post-fork setup failure closed the PTY and reaped the sole child");
                finished=true;
                goto cleanup;
            }
            REQUIRE(session_start(s,c.cols,c.rows,true));
            REQUIRE(!fcntl(sentinel,F_GETFD) && !sigaction(SIGCHLD,NULL,&after) &&
                    before.sa_handler==after.sa_handler && before.sa_flags==after.sa_flags);
            pid=s->pid;
            master=s->master;
            REQUIRE(!session_start(s,c.cols,c.rows,true));
            printf("visible=1 focused=1 original pid=%d master=%d grid=%dx%d\n",pid,master,c.cols,c.rows);
            phase=READY;
            break;
        case READY:
            if(!contains(v,"fc>")) break;
            REQUIRE(check_owner(s));
            ++checked;
            if (stubborn) {
                send_line(&c,"(trap '' HUP; printf '\\nCLOSE_TEST\\n'; exec /bin/sleep 8)");
                phase=CLOSING;
                break;
            }
            send_line(&c,"cd -- ./assets");
            phase=ENTER_DIR;
            break;
        case ENTER_DIR:
            if(strcmp(directory_path(dir),child)) break;
            REQUIRE(directory_follows(dir) && !s->pending && check_owner(s));
            send_line(&c,"cd -- ..");
            phase=LEAVE_DIR;
            break;
        case LEAVE_DIR:
            if(strcmp(directory_path(dir),launch)) break;
            REQUIRE(directory_follows(dir) && !s->pending && check_owner(s));
            puts("PASS: file panel and GRID followed Bash cd into assets and back on the same PTY");
            send_line(&c,
                "printf '\\033[2J\\033[H\\033[3J'; "
                "for ((i=0;i<20;i++)); do printf '\\033[%d;1HMAIN:%02d' \"$((i+1))\" \"$i\"; done; "
                "printf '\\033[?1049h\\033[2J\\033[H'; "
                "for ((i=0;i<20;i++)); do printf '\\033[%d;1HALT:%02d' \"$((i+1))\" \"$i\"; done; "
                "read -r token; printf '\\033[?1049l\\033[1;20HRESTORED\\033[2;20H'; read -r token");
            phase=FILLED;
            break;
        case FILLED:
            if(!v->alternate || !matches(v,19,"ALT:19")) break;
            show(v);
            REQUIRE(!v->history && matches(v,0,"ALT:00"));
            SetWindowSize(1080,720);
            phase=SMALL;
            break;
        case SMALL:
            if(c.cols!=78 || c.rows!=16) break;
            REQUIRE(v->alternate);
            printf("real resize pid=%d master=%d\n",s->pid,s->master);
            show(v);
            special(&c,GLFW_KEY_ENTER,0);
            phase=BACK;
            break;
        case BACK:
            if(v->alternate || v->cells[19].chars[0]!='R') break;
            show(v);
            fcm_terminal_scroll(c.term,1500);
            phase=EARLY;
            break;
        case EARLY:
            show(v);
            for (int i=0;i<v->rows;++i) {
                alt+=matches(v,i,"ALT:");
                mainrows+=matches(v,i,"MAIN:");
            }
            printf("oldest view: alternate rows=%d main rows=%d\n",alt,mainrows);
            REQUIRE(!alt && mainrows==16);
            for(int y=0;y<16;++y) REQUIRE(matches(v,y,TextFormat("MAIN:%02d",y)));
            special(&c,GLFW_KEY_ENTER,0);
            phase=COPY_JOB;
            break;
        case COPY_JOB:
            if (!contains(v,"fc>")) break;
            send_line(&c,"printf '\\033[2J\\033[HCOPY_TEST\\n'; /bin/cat");
            phase=COPY_DONE;
            break;
        case COPY_DONE:
            if (!first) {
                if (!contains(v,"COPY_TEST") || !(first=foreground(s,"cat"))) break;
                struct termios attrs;
                REQUIRE(!tcgetattr(master,&attrs));
                REQUIRE(!s->pending);
                // Synthetic on_key call only. No handler accepts real input.
                glfwSetWindowUserPointer(window,&c);
                c.smoke=false;
                on_key(window,GLFW_KEY_C,0,GLFW_PRESS,GLFW_MOD_CONTROL|GLFW_MOD_SHIFT);
                on_key(window,GLFW_KEY_C,0,GLFW_REPEAT,GLFW_MOD_CONTROL|GLFW_MOD_SHIFT);
                on_key(window,GLFW_KEY_C,0,GLFW_REPEAT,GLFW_MOD_CONTROL);
                on_char(window,'C');
                on_key(window,GLFW_KEY_C,0,GLFW_RELEASE,GLFW_MOD_CONTROL|GLFW_MOD_SHIFT);
                on_screen(&c,GLFW_KEY_LEFT_CONTROL);
                on_screen(&c,GLFW_KEY_LEFT_SHIFT);
                on_screen(&c,'C');
                REQUIRE(!s->pending && !copies && c.notice && !strcmp(c.notice,"NO SELECTION"));
                c.selected=true; c.anchor=0; c.end=8;
                on_key(window,GLFW_KEY_C,0,GLFW_PRESS,GLFW_MOD_CONTROL|GLFW_MOD_SHIFT);
                on_key(window,GLFW_KEY_C,0,GLFW_RELEASE,0);
                on_screen(&c,GLFW_KEY_LEFT_CONTROL);
                on_screen(&c,GLFW_KEY_LEFT_SHIFT);
                on_screen(&c,'C');
                REQUIRE(copies==2 && !strcmp(private_text,"COPY_TEST"));
                c.smoke=true;
                glfwSetWindowUserPointer(window,NULL);
                printf("Ctrl+Shift+C foreground cat pid=%d ISIG=%d VINTR=%02x PTY pending=%zu first byte=%02x\n",
                       first,!!(attrs.c_lflag&ISIG),attrs.c_cc[VINTR],s->pending,(unsigned char)s->queue[0]);
                REQUIRE(!s->pending && c.notice && !strcmp(c.notice,"COPIED"));
                break;
            }
            REQUIRE(foreground(s,"cat")==first && !s->pending);
            puts("PASS: Copy left foreground process running with and without selection");
            REQUIRE(!session_room(s,sizeof(s->queue)+1) && s->overflow && !s->pending);
            s->overflow=false;
            on_screen(&c,GLFW_KEY_LEFT_CONTROL);
            on_screen(&c,GLFW_KEY_LEFT_SHIFT);
            on_screen(&c,'V');
            REQUIRE(s->pending==9 && !memcmp(s->queue,"COPY_TEST",9));
            phase=PASTED;
            break;
        case PASTED:
            REQUIRE(foreground(s,"cat")==first);
            if(!matches(v,1,"COPY_TEST")) break;
            REQUIRE(!s->pending);
            puts("PASS: rejected excess input, pasted private fixture, same job; testing intentional Ctrl+C");
            glfwSetWindowUserPointer(window,&c);
            c.smoke=false;
            on_key(window,GLFW_KEY_C,0,GLFW_PRESS,GLFW_MOD_CONTROL);
            c.smoke=true;
            glfwSetWindowUserPointer(window,NULL);
            REQUIRE(s->pending==1 && s->queue[0]==3);
            phase=INTERRUPT;
            break;
        case INTERRUPT:
            if(!contains(v,"fc>") || !check_owner(s) || !gone(first)) break;
            send_line(&c,"printf '\\nAFTER:%d:%s:%sx%s\\n' \"$?\" \"$$\" \"$COLUMNS\" \"$LINES\"");
            phase=STATUS;
            break;
        case STATUS:
            if(!contains(v,"AFTER:")) break;
            show(v);
            REQUIRE(contains(v,TextFormat("AFTER:130:%d:%dx%d",s->pid,c.cols,c.rows)));
            printf("plain Ctrl+C: foreground gone=%d status130=%d shell pid=%d\n",
                    gone(first),contains(v,TextFormat("AFTER:130:%d:%dx%d",s->pid,c.cols,c.rows)),s->pid);
            send_line(&c,"printf '\\nCLOSE_TEST\\n'; /bin/cat");
            phase=CLOSING;
            break;
        case CLOSING:
            if(!contains(v,"CLOSE_TEST") || !(last=foreground(s,stubborn?"sleep":"cat"))) break;
            printf("window close with foreground %s pid=%d and Bash pid=%d sharing one device\n",
                   stubborn?"sleep ignoring SIGHUP":"cat",last,pid);
            glfwSetWindowShouldClose(window,GLFW_TRUE);
            PollInputEvents();
            REQUIRE(WindowShouldClose());
            phase=CLOSED;
            finished=true;
            break;
        case CLOSED: break;
        }
    }
cleanup:
    if(sentinel>=0) close(sentinel);
    {
        double then=GetTime();
        bool closed=session_close(s);
        double elapsed=GetTime()-then;
        bool empty=check_owner(&(Session){.master=-1});
        int jobGone=fail_setup ? !last : gone(last),shellGone=gone(s->pid);
        printf("phase=%d frames=%d ownership checks=%d close_ms=%.3f reaped=%d fd=%d "
               "zero children=%d shell gone=%d foreground gone=%d\n",phase,frames,checked,elapsed*1000,
               s->reaped,s->master,empty,shellGone,jobGone);
        finished=finished && closed && s->reaped && s->master==-1 && empty && shellGone && jobGone;
        if (finished && stubborn) puts("PASS: close terminated the foreground job ignoring HUP and reaped Bash");
    }
    fcm_terminal_destroy(c.term);
    fcm_surface_destroy(surface);
    directory_close(dir);
    grid_destroy(display);
    type_destroy(type);
    fcm_destroy(ui);
    CloseWindow();
    return finished?0:1;
}
