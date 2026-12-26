#include "dashboard.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/attr.h>
#endif
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

/* A read-only directory view. Navigation never changes the working directory
 * of the process or sends text to the shell. */
typedef struct { char *name; bool folder; GridLot lot; } Entry;
typedef struct Scan Scan;
enum { REMEMBER_PAGES=16 };
typedef struct {
    dev_t device;
    ino_t inode;
    int first;
    char *name[GRID_TOWERS];
} Page;
typedef struct { Page pages[REMEMBER_PAGES]; int next; } Map;
typedef struct { uint32_t device; uint64_t inode; } DirectoryId;
struct Directory {
    char path[PATH_MAX], shell[PATH_MAX];
    DirectoryId shell_id;
    struct stat stamp;
    Entry *entries;
    int count, folders, top, page;
    Map *map;
    double path_since;
    bool error, watch_error, dotfiles, list, tree, over_tower, stale;
    int tracking;
    bool known, sampled;
    Scan *pending, *watch, *cwd;
    double next_check;
    int hover;
    double since;
};

struct Scan {
    Directory result;
    atomic_bool ready;
    atomic_int owners;
    int pid;
    enum { LISTING, OBSERVE, SHELL_PATH } task;
};

static void release_entries(Entry *entries, int count)
{
    for (int i = 0; i < count; ++i) free(entries[i].name);
    free(entries);
}

static int order(const void *left, const void *right)
{
    const Entry *a = left, *b = right;
    return a->folder != b->folder ? b->folder - a->folder : strcmp(a->name, b->name);
}

static bool cancelled(const atomic_int *owners)
{
    return owners && atomic_load(owners)==1;
}

static bool dot(const char *s)
{
    return !strcmp(s,".") || !strcmp(s,"..");
}

/* On APFS this is a metadata query. Do not descend into private subtrees
 * just to draw the city. Missing counts get a distinct amber facade. */
static void entry_count(int fd, Entry *item)
{
    item->lot.partial=true;
#ifdef __APPLE__
    struct attrlist attrs={.bitmapcount=ATTR_BIT_MAP_COUNT,
        .commonattr=ATTR_CMN_RETURNED_ATTRS,.dirattr=ATTR_DIR_ENTRYCOUNT};
    struct { uint32_t length; attribute_set_t present; uint32_t count; } out={0};
    if (!getattrlistat(fd,item->name,&attrs,&out,sizeof(out),FSOPT_NOFOLLOW) &&
        out.length==sizeof(out) && (out.present.dirattr & ATTR_DIR_ENTRYCOUNT)) {
        item->lot.value=out.count;
        item->lot.partial=false;
    }
#else
    (void)fd;
#endif
}

/* Tree bytes is an explicit request for this directory only. Count logical
 * regular-file lengths per name. Never open files, symlinks or devices.
 * Keep the stack and open-directory count bounded even for hostile depth. */
static void tree_bytes(GridLot *lot, int parent, const char *name, dev_t device,
                       int depth, const atomic_int *owners)
{
    if (cancelled(owners)) return;
    if (depth>48) { lot->partial=true; return; }
    int fd=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) { lot->partial=true; return; }
    struct stat root;
    DIR *dir=NULL;
    if (!fstat(fd,&root) && root.st_dev==device) dir=fdopendir(fd);
    if (!dir) { close(fd); lot->partial=true; return; }
    while (!cancelled(owners)) {
        errno=0;
        struct dirent *e=readdir(dir);
        if (!e) {
            if (errno) lot->partial=true;
            break;
        }
        if (dot(e->d_name)) continue;
        struct stat st;
        if (fstatat(fd,e->d_name,&st,AT_SYMLINK_NOFOLLOW) || st.st_dev!=device) {
            lot->partial=true;
        } else if (S_ISDIR(st.st_mode)) {
            tree_bytes(lot,fd,e->d_name,device,depth+1,owners);
        } else if (S_ISREG(st.st_mode)) {
            if (st.st_size<0 || (uint64_t)st.st_size>UINT64_MAX-lot->value) lot->partial=true;
            else lot->value+=(uint64_t)st.st_size;
        }
    }
    closedir(dir);
}

static int root_fd(const char *path)
{
    int mode=O_RDONLY|O_CLOEXEC|O_DIRECTORY;
#ifdef O_NOFOLLOW_ANY
    mode|=O_NOFOLLOW_ANY;
#else
    mode|=O_NOFOLLOW;
#endif
    return open(path,mode);
}

static bool matches_id(DirectoryId id, const struct stat *st)
{
    return id.device==(uint32_t)st->st_dev && id.inode==st->st_ino;
}

static void change(Directory *d, const char *path, const atomic_int *owners)
{
    d->error = true;
    if (!*path || strlen(path) >= sizeof(d->path)) return;
    if (cancelled(owners)) return;
    int fd=root_fd(path);
    if (fd<0) return;
    struct stat stamp;
    /* The shell observer and the scan run independently. A rename between
     * them must not turn a different directory into a FOLLOW BASH result. */
    if (fstat(fd,&stamp) || (d->known && !strcmp(path,d->shell) && !matches_id(d->shell_id,&stamp))) {
        close(fd);
        return;
    }
    DIR *dir=fdopendir(fd);
    if (!dir) { close(fd); return; }
    Entry *items = NULL;
    int n = 0, capacity = 0, folders=0;
    for (;;) {
        if (cancelled(owners)) goto failed;
        errno = 0;
        struct dirent *e = readdir(dir);
        if (!e) {
            if (errno) goto failed;
            break;
        }
        if (e->d_name[0] == '.' && (!d->dotfiles || dot(e->d_name))) continue;
        if (n == capacity) {
            if (capacity > INT_MAX/2) goto failed;
            capacity = capacity ? capacity * 2 : 32;
            if ((size_t)capacity > SIZE_MAX / sizeof(*items)) goto failed;
            Entry *p = realloc(items, (size_t)capacity * sizeof(*p));
            if (!p) goto failed;
            items = p;
        }
        items[n]=(Entry){.folder=e->d_type==DT_DIR};
        if (e->d_type == DT_UNKNOWN) {
            struct stat st;
            if (fstatat(dirfd(dir), e->d_name, &st, AT_SYMLINK_NOFOLLOW)) goto failed;
            items[n].folder = S_ISDIR(st.st_mode);
        }
        items[n].name = malloc(strlen(e->d_name) + 1);
        if (!items[n].name) goto failed;
        Entry *item=&items[n++];
        strcpy(item->name,e->d_name);
        if (item->folder) {
            ++folders;
            uint32_t hash=2166136261u;
            for (const unsigned char *p=(const unsigned char *)item->name;*p;++p)
                hash=(hash ^ *p)*16777619u;
            item->lot.seed=hash;
            item->lot.bytes=d->tree;
            if (d->tree) tree_bytes(&item->lot,fd,item->name,stamp.st_dev,1,owners);
            else entry_count(fd,item);
        }
    }
    if (cancelled(owners)) goto failed;
    closedir(dir);
    if (n) qsort(items, n, sizeof(*items), order);
    release_entries(d->entries, d->count);
    d->entries = items;
    d->count = n;
    d->stamp=stamp;
    d->folders=folders;
    d->top = 0;
    d->error = false;
    if (d->path != path) strcpy(d->path, path);
    return;
failed:
    closedir(dir);
    release_entries(items, n);
}

/* The observer only reads the client's own shell and the displayed folder.
 * Never interpret terminal escape sequences or a prompt as a path. */
static void shell_path(Scan *s)
{
#ifdef __APPLE__
    Directory *r=&s->result;
    struct proc_vnodepathinfo info={0};
    if (s->pid<=0 || proc_pidinfo(s->pid,PROC_PIDVNODEPATHINFO,0,&info,sizeof(info))!=sizeof(info)) return;
    const char *path=info.pvi_cdir.vip_path;
    size_t n=strnlen(path,sizeof(info.pvi_cdir.vip_path));
    if (*path!='/' || n==sizeof(info.pvi_cdir.vip_path) || n>=sizeof(r->shell)) return;
    /* vip_path can contain only the tail of a long path. Even an absolute
     * looking suffix must identify the same vnode reported by the kernel. */
    const struct vinfo_stat *vnode=&info.pvi_cdir.vip_vi.vi_stat;
    DirectoryId id={vnode->vst_dev,vnode->vst_ino};
    int fd=root_fd(path);
    if (fd<0) return;
    struct stat st;
    if (!fstat(fd,&st) && matches_id(id,&st)) {
        memcpy(r->shell,path,n+1);
        r->shell_id=id;
    }
    close(fd);
#else
    (void)s;
#endif
}

static void observe(Scan *s)
{
    Directory *r=&s->result;
    int fd=root_fd(r->path);
    if (fd<0) { r->error=true; return; }
    r->error=fstat(fd,&r->stamp)!=0;
    for (int i=0;i<r->count && !cancelled(&s->owners);++i) entry_count(fd,&r->entries[i]);
    close(fd);
}

/* Workers own their request and private result. They never reference the
 * window, a live Directory or the PTY. Closing the window drops our share
 * immediately, even if the worker is waiting on a remote filesystem. */
static void drop_scan(Scan *s)
{
    if (s && atomic_fetch_sub(&s->owners, 1) == 1) {
        release_entries(s->result.entries, s->result.count);
        free(s);
    }
}

/* One console per process. A blocked walk cannot consume the observer or
 * shell-path thread. Each queue holds at most one waiting request. Never
 * hold a queue mutex during I/O, sorting, or destruction. The workers live
 * for the process lifetime, including across directory_close/open cycles. */
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t wake;
    Scan *waiting;
    int started, busy, limit;
} Queue;

#define QUEUE(n) { .lock=PTHREAD_MUTEX_INITIALIZER, .wake=PTHREAD_COND_INITIALIZER, .limit=(n) }
static Queue queues[]={QUEUE(2),QUEUE(1),QUEUE(1)};
#undef QUEUE

static void *worker(void *data)
{
    Queue *q=data;
    pthread_mutex_lock(&q->lock);
    for (;;) {
        while (!q->waiting) pthread_cond_wait(&q->wake,&q->lock);
        Scan *s=q->waiting;
        q->waiting=NULL;
        ++q->busy;
        pthread_mutex_unlock(&q->lock);
        if (!cancelled(&s->owners)) {
            if (s->task==SHELL_PATH) shell_path(s);
            else if (s->task==OBSERVE) observe(s);
            else change(&s->result,s->result.path,&s->owners);
        }
        atomic_store(&s->ready,true);
        drop_scan(s);
        pthread_mutex_lock(&q->lock);
        --q->busy;
    }
}

/* Remove queued work immediately. In-flight work checks ownership between
 * syscalls; its private result can never be adopted after cancellation. */
static void cancel(Scan **ref)
{
    Scan *s=*ref;
    if (!s) return;
    *ref=NULL;
    Queue *q=&queues[s->task];
    pthread_mutex_lock(&q->lock);
    bool queued=q->waiting==s;
    if (queued) q->waiting=NULL;
    pthread_mutex_unlock(&q->lock);
    if (queued) drop_scan(s);
    drop_scan(s);
}

static Scan *start_scan(Scan *s)
{
    atomic_init(&s->ready, false);
    atomic_init(&s->owners, 2);
    Queue *q=&queues[s->task];
    pthread_mutex_lock(&q->lock);
    if (q->started<q->limit) {
        pthread_t thread;
        if (!pthread_create(&thread,NULL,worker,q)) {
            ++q->started;
            pthread_detach(thread);
        }
    }
    bool accepted=q->started && !q->waiting;
    if (accepted) {
        q->waiting=s;
        pthread_cond_signal(&q->wake);
    }
    pthread_mutex_unlock(&q->lock);
    if (accepted) return s;
    release_entries(s->result.entries,s->result.count);
    free(s);
    return NULL;
}

static void request_mode(Directory *d, const char *path, bool dotfiles, bool tree)
{
    d->error=true;
    if (!*path || strlen(path)>=sizeof(d->path)) { cancel(&d->pending); return; }
    Scan *s=calloc(1,sizeof(*s));
    if (!s) { cancel(&d->pending); return; }
    strcpy(s->result.path,path);
    if (d->known && !strcmp(path,d->shell)) {
        strcpy(s->result.shell,d->shell);
        s->result.shell_id=d->shell_id;
        s->result.known=true;
    }
    s->result.dotfiles=dotfiles;
    s->result.tree=tree;
    cancel(&d->pending);
    d->pending=start_scan(s);
    d->error=!d->pending;
}

static void request(Directory *d, const char *path, bool dotfiles)
{
    request_mode(d,path,dotfiles,false);
}

static void collect(Directory *d)
{
    Scan *s = d->pending;
    if (!s || !atomic_load(&s->ready)) return;
    d->pending = NULL;
    d->error = s->result.error;
    if (!d->error) {
        release_entries(d->entries, d->count);
        if (!strcmp(d->path,s->result.path)) {
            s->result.top=d->top;
            s->result.page=d->page;
        }
        s->result.map=d->map;
        s->result.path_since=d->path_since;
        strcpy(s->result.shell,d->shell);
        s->result.shell_id=d->shell_id;
        /* A pending observer can hold older counts even when the path and
         * names match. Only a fresh observation may update this listing. */
        cancel(&d->watch);
        s->result.cwd=d->cwd;
        s->result.known=d->known;
        s->result.sampled=d->sampled;
        s->result.tracking=d->tracking;
        s->result.next_check=d->next_check;
        s->result.list = d->list;
        *d = s->result;
        s->result.entries = NULL;
        s->result.count = 0;
    }
    drop_scan(s);
}

static int first_tower(const Directory *d)
{
    int last=d->folders ? (d->folders-1)/GRID_TOWERS : 0;
    return (d->page<last ? d->page : last)*GRID_TOWERS;
}

static void clear_page(Page *p)
{
    for (int i=0;i<GRID_TOWERS;++i) free(p->name[i]);
    *p=(Page){0};
}

static void forget(Map *map)
{
    if (!map) return;
    for (int i=0;i<REMEMBER_PAGES;++i) clear_page(&map->pages[i]);
    free(map);
}

/* Store raw names only in memory; no path database or directory writes.
 * Keep surviving addresses before allocating any new ones. The sorted file
 * index is independent of the physical column used for drawing and picking. */
static void locate(Directory *d, int first)
{
    int n=d->folders-first;
    if (!n || d->entries[first].lot.address) return;
    if (n>GRID_TOWERS) n=GRID_TOWERS;
    if (!d->map) d->map=calloc(1,sizeof(Map));
    if (!d->map) return;
    Page *p=NULL;
    for (int k=0;k<REMEMBER_PAGES;++k) {
        Page *page=&d->map->pages[k];
        if (page->device==d->stamp.st_dev && page->inode==d->stamp.st_ino &&
            page->first==first) { p=page; break; }
    }
    if (!p) {
        p=&d->map->pages[d->map->next];
        d->map->next=(d->map->next+1)%REMEMBER_PAGES;
        clear_page(p);
        p->device=d->stamp.st_dev;
        p->inode=d->stamp.st_ino;
        p->first=first;
    }
    bool used[GRID_TOWERS]={0};
    Entry *items=d->entries+first;
    for (int i=0;i<n;++i)
        for (int j=0;j<GRID_TOWERS;++j)
            if (p->name[j] && !strcmp(items[i].name,p->name[j])) {
                items[i].lot.address=(uint8_t)(j+1);
                used[j]=true;
                break;
            }
    for (int j=0;j<GRID_TOWERS;++j)
        if (!used[j]) { free(p->name[j]); p->name[j]=NULL; }
    for (int i=0;i<n;++i) {
        if (items[i].lot.address) continue;
        int slot=grid_address(i,n);
        while (used[slot]) slot=(slot+1)%GRID_TOWERS;
        p->name[slot]=strdup(items[i].name);
        if (!p->name[slot]) {
            /* Use the grid's default layout for this frame. A partial page
             * would skip the retry and disagree with the visible lot labels. */
            for (int k=0;k<n;++k) items[k].lot.address=0;
            return;
        }
        used[slot]=true;
        items[i].lot.address=(uint8_t)(slot+1);
    }
}

static void observed(Directory *d, const Directory *r)
{
    if (d->pending || strcmp(r->path,d->path)) return;
    /* A successful observation clears only a watcher failure. It says
     * nothing about a previous attempt to open a different directory. */
    d->watch_error=r->error;
    if (r->error) return;
    if (r->stamp.st_dev!=d->stamp.st_dev || r->stamp.st_ino!=d->stamp.st_ino ||
#ifdef __APPLE__
        r->stamp.st_mtimespec.tv_sec!=d->stamp.st_mtimespec.tv_sec ||
        r->stamp.st_mtimespec.tv_nsec!=d->stamp.st_mtimespec.tv_nsec
#else
        r->stamp.st_mtime!=d->stamp.st_mtime
#endif
        ) {
        /* Recursive scans always require an explicit request. */
        if (d->tree) d->stale=true;
        else request(d,d->path,d->dotfiles);
    } else if (!d->tree && r->top+r->count<=d->folders) {
        for (int i=0;i<r->count;++i) {
            Entry *e=&d->entries[r->top+i];
            if (strcmp(r->entries[i].name,e->name)) break;
            e->lot.value=r->entries[i].lot.value;
            e->lot.partial=r->entries[i].lot.partial;
        }
    }
}

static void watch(Directory *d, int pid, double now)
{
    /* A detached filesystem or hanging network mount must not hold up
     * discovery of a new shell directory. Never infer it from a prompt. */
    if (pid!=d->tracking) {
        cancel(&d->cwd);
        d->tracking=pid;
        d->known=false;
        if (pid>0) d->next_check=now;
    }
    if (d->cwd && atomic_load(&d->cwd->ready)) {
        const char *path=d->cwd->result.shell;
        DirectoryId id=d->cwd->result.shell_id;
        /* Keep the last identity across a temporarily unavailable sample.
         * The first sample of an unchanged launch path must not cancel a
         * manual browse that is already in progress. */
        bool changed=strcmp(path,d->shell) || (d->sampled &&
                     (id.device!=d->shell_id.device || id.inode!=d->shell_id.inode));
        d->known=*path!=0;
        if (d->known) {
            d->sampled=true;
            d->shell_id=id;
        }
        if (d->known && changed) {
            strcpy(d->shell,path);
            d->path_since=now;
            request(d,path,d->dotfiles);
        }
        cancel(&d->cwd);
    }
    Scan *s=d->watch;
    if (s && atomic_load(&s->ready)) {
        observed(d,&s->result);
        drop_scan(s);
        d->watch=NULL;
    }
    if (now<d->next_check) return;
    d->next_check=now+.5;
    if (pid>0 && !d->cwd) {
        Scan *cwd=calloc(1,sizeof(*cwd));
        if (cwd) {
            cwd->task=SHELL_PATH;
            cwd->pid=pid;
            d->cwd=start_scan(cwd);
        }
        if (!d->cwd) d->known=false;
    }
    if (d->watch || d->pending) return;
    s=calloc(1,sizeof(*s));
    if (!s) return;
    s->task=OBSERVE;
    Directory *r=&s->result;
    strcpy(r->path,d->path);
    r->top=first_tower(d);
    if (!d->tree && d->folders && !d->pending) {
        r->entries=calloc(GRID_TOWERS,sizeof(Entry));
        if (r->entries) {
            while (r->count<GRID_TOWERS && r->top+r->count<d->folders) {
                char *name=strdup(d->entries[r->top+r->count].name);
                if (!name) break;
                r->entries[r->count++].name=name;
            }
        }
    }
    d->watch=start_scan(s);
}

void directory_toggle(Directory *d, bool dotfiles)
{
    if (!d) return;
    if (dotfiles) {
        request(d,d->path,!d->dotfiles);
    } else {
        d->list = !d->list;
        d->top = d->page = 0;
    }
}

Directory *directory_open(void)
{
    Directory *d = calloc(1, sizeof(*d));
    if (d) {
        if (getcwd(d->path, sizeof(d->path))) {
            strcpy(d->shell,d->path);
            request(d,d->path,false);
        }
        else d->error = true;
    }
    return d;
}

void directory_close(Directory *d)
{
    if (!d) return;
    cancel(&d->pending);
    cancel(&d->watch);
    cancel(&d->cwd);
    forget(d->map);
    release_entries(d->entries, d->count);
    free(d);
}

const char *directory_path(const Directory *d) { return d->path; }
bool directory_follows(const Directory *d)
{
    return d && d->tracking && d->known && !strcmp(d->path,d->shell) &&
           matches_id(d->shell_id,&d->stamp);
}

static int path_strip(const Directory *d)
{
    return d->tracking && !directory_follows(d) ? 28 : 0;
}

/* The parent is item zero, so the last row index is count / cols. */
int scroll_top(int top, int count, int cols, int rows, float wheel)
{
    int row = top / cols, last = count / cols - rows + 1;
    if (row > last) row = last;
    if (wheel > 0) --row;
    if (wheel < 0 && row < last) ++row;
    return row > 0 ? row * cols : 0;
}

static void icon(int x, int y, bool parent, bool folder, bool hover)
{
    Color edge = hover ? ink : cyan;
    if (parent) {
        DrawRing((Vector2){x,y}, 14, 15, 0, 360, 52, hover ? ink : wire);
        grid_arrow(x, y, 0, -1, 7, edge);
    } else if (folder) {
        DrawRectangle(x-16,y-11,13,5,edge);
        DrawRectangle(x-16,y-8,32,20,edge);
        DrawRectangleGradientV(x-15,y-7,30,18,(Color){14,72,89,255},(Color){9,32,48,255});
        DrawRectangle(x-12,y-4,24,1,edge);
        DrawRectangle(x+6,y+7,6,1,edge);
    } else {
        DrawRectangleLines(x-10,y-13,21,26,muted);
        DrawRectangle(x+4,y-13,7,7,muted);
        DrawTriangle((Vector2){x+4,y-13},(Vector2){x+11,y-6},(Vector2){x+11,y-13},ground);
        for (int j = 0; j < 3; ++j) DrawRectangle(x-6,y-2+4*j,12-5*(j==2),1,muted);
    }
}

typedef struct { int cols, rows, width, height; } FileLayout;

static FileLayout file_layout(const Directory *d, FcmRect r)
{
    int cols = d->list ? 1 : r.width / 85;
    int available=r.height-68-path_strip(d);
    int rows = available / (d->list ? 26 : 68);
    if (!cols || rows < 1) return (FileLayout){0};
    if (rows > d->count / cols + 1) rows = d->count / cols + 1;
    /* Balance the last two rows when the whole directory fits. */
    if (rows > 1 && d->count < cols * rows) cols = d->count / rows + 1;
    int w = (r.width - 16) / cols, h = available / rows;
    if (h > 105) h = 105;
    return (FileLayout){cols,rows,w,h};
}

/* Index zero is Up. Paths are assembled exclusively from scanner names. */
static void browse(Directory *d, int index)
{
    char path[PATH_MAX];
    if (!index) {
        strcpy(path,d->path);
        char *slash=strrchr(path,'/');
        if (slash) {
            if (slash==path) ++slash;
            *slash=0;
        }
    } else {
        if (index<1 || index>d->folders) return;
        int n=snprintf(path,sizeof(path),"%s%s%s",d->path,
                       !strcmp(d->path,"/") ? "" : "/",d->entries[index-1].name);
        if (n<0 || n>=(int)sizeof(path)) { d->error=true; return; }
    }
    request(d,path,d->dotfiles);
}

static const char *folder_name(const Directory *d)
{
    const char *base=strrchr(d->path,'/');
    return base && base[1] ? base+1 : "/";
}

static void update(Directory *d, Grid *g, FcmRect panel, FcmRect text,
                   int cols, int shell_pid, bool interactive,
                   const FcmTermView *view, FcmSpan selected)
{
    collect(d);
    double now=GetTime();
    watch(d,shell_pid,now);
    Vector2 point=interactive ? GetMousePosition() : (Vector2){-1,-1};
    FileLayout f=file_layout(d,panel);
    int item=-1;
    if (f.cols) {
        float wheel=CheckCollisionPointRec(point,(Rectangle){panel.x,panel.y,panel.width,panel.height})
                    ? GetMouseWheelMove() : 0;
        int old=d->top;
        d->top=scroll_top(d->top,d->count,f.cols,f.rows,wheel);
        if (old!=d->top) d->page=d->top ? (d->top-1)/GRID_TOWERS : 0;
        int x=(int)point.x-panel.x-8, y=(int)point.y-panel.y-39-path_strip(d);
        if (x>=0 && y>=0 && x<f.cols*f.width && y<f.rows*f.height) {
            int i=d->top+y/f.height*f.cols+x/f.width;
            if (i<=d->count) item=i;
        }
    }
    if (item>0 && item<=d->folders) d->page=(item-1)/GRID_TOWERS;
    int first=first_tower(d);
    locate(d,first);
    GridLot lots[GRID_TOWERS];
    for (int i=0;i<GRID_TOWERS && first+i<d->folders;++i) lots[i]=d->entries[first+i].lot;
    grid_city(g,lots,first,d->folders);
    int tower=grid_exposed(view,selected,text,point) ? grid_pick(g,text,cols,point) : -1;
    d->over_tower=tower>=0;
    int focus=tower>=0 ? tower+1 : item;
    if (focus!=d->hover) { d->hover=focus; d->since=now; }
    if (focus>0 && focus<=d->folders) grid_focus(g,focus-1,d->entries[focus-1].name,d->tree);
    else grid_focus(g,-1,folder_name(d),d->tree);
    if (interactive && f.cols) {
        if (item>=0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) browse(d,item);
        if (tower>=0 && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) browse(d,tower+1);
    }
}

void directory_update(Directory *d, Grid *g, FcmRect panel, FcmRect text,
                      int cols, int shell_pid, bool interactive)
{
    update(d,g,panel,text,cols,shell_pid,interactive,NULL,(FcmSpan){0});
}

void directory_terminal(Directory *d, Grid *g, FcmRect panel, FcmRect area,
                        const FcmTermView *view, FcmSpan selected, int pid, bool active)
{
    update(d,g,panel,area,view->columns,pid,active,view,selected);
}

static bool control(Type *t, Vector2 point, int x, int y, int w, const char *text, bool active)
{
    bool hover=CheckCollisionPointRec(point,(Rectangle){x,y+5,w,24});
    Color c=active ? cyan : hover ? ink : muted;
    if (hover || active) {
        DrawRectangle(x,y+6,w,22,ground);
        DrawRectangle(x+4,y+27,w-8,1,c);
    }
    label(t,text,x+(w-label_width(t,text,13))/2,y+10,13,c);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void files(Type *t, FcmRect r, Directory *d, bool interactive)
{
    grid_heading(t,r,"FILESYSTEM","");
    int left=r.x+r.width-202;
    bool failed=d->error || d->watch_error;
    if (d->pending || failed || d->stale)
        label(t,d->pending ? "SCANNING" : failed ? "CANNOT OPEN" : "STALE",r.x+140,r.y+10,13,amber);
    else if (d->tracking && left>r.x+174)
        file_detail(t,d->path,r.x+140,r.y+10,left-r.x-146,GetTime()-d->path_since,muted);
    else shaped_label(t,folder_name(d),r.x+140,r.y+10,left-r.x-146,14,muted,false);
    Vector2 point=interactive ? GetMousePosition() : (Vector2){-1,-1};
    if (control(t,point,left,r.y,52,"ITEMS",!d->tree)) request(d,d->path,d->dotfiles);
    if (control(t,point,left+55,r.y,74,"TREE BYTES",d->tree))
        request_mode(d,d->path,d->dotfiles,true);
    if (control(t,point,left+132,r.y,59,d->pending?"STOP":"REFRESH",false)) {
        if (d->pending) cancel(&d->pending);
        else request_mode(d,d->path,d->dotfiles,d->tree);
    }
    int strip=path_strip(d);
    if (strip) {
        int y=r.y+36;
        DrawRectangle(r.x+6,y,r.width-12,25,(Color){37,25,14,255});
        DrawRectangle(r.x+7,y,2,25,amber);
        label(t,"BROWSING",r.x+16,y+6,14,amber);
        if (d->known) {
            label(t,"BASH",r.x+94,y+6,14,ink);
            file_detail(t,d->shell,r.x+134,y+6,r.width-249,GetTime()-d->path_since,ink);
            if (control(t,point,r.x+r.width-105,y-4,94,"FOLLOW BASH",false))
                request(d,d->shell,d->dotfiles);
        } else label(t,"BASH PATH UNAVAILABLE",r.x+94,y+6,14,ink);
    }
    FileLayout f=file_layout(d,r);
    int cols=f.cols, rows=f.rows, w=f.width, h=f.height;
    if (!cols) return;
    for (int i = 0; i < cols * rows; ++i) {
        int index = i + d->top;
        if (index < 0 || index > d->count) break;
        int x = r.x + 8 + i % cols * w, y = r.y + 39 + strip + i / cols * h;
        const Entry *e = index ? &d->entries[index - 1] : NULL;
        bool folder = !e || e->folder;
        bool hover = d->hover==index;
        bool mapped=e && e->folder && e->lot.address &&
                    index>first_tower(d) && index<=first_tower(d)+GRID_TOWERS;
        int cx = x + w / 2, cy = y + h / 2 - 9;
        if (hover) grid_key((FcmRect){x+2,y+2,w-4,h-4},false,true,cyan);
        const char *text = e ? e->name : "Up";
        if (d->list) {
            label(t, folder ? ">" : "-", x + 8, y + h/2 - 7, 15, cyan);
            if (mapped) grid_right(t,TextFormat("LOT %02d",e->lot.address),x+w-10,y+h/2-6,13,hover?amber:muted);
            shaped_label(t, text, x + 26, y + h/2 - 7, w-(mapped?90:34), 15, folder ? ink : muted, false);
        } else {
            icon(cx, cy, !e, folder, hover);
            if (mapped) grid_right(t,TextFormat("%02d",e->lot.address),x+w-8,y+6,12,hover?amber:muted);
            shaped_label(t, text, cx, cy + 18, w - 6, 15, folder ? ink : muted, true);
        }
    }
    int bottom = r.y + r.height - 22;
    if (d->entries && d->hover>0 && d->hover<=d->count) {
        Entry *e=&d->entries[d->hover-1];
        int width=r.width-24;
        if (e->folder) {
            GridLot lot=e->lot;
            const char *value=grid_measurement(lot,d->tree);
            grid_right(t,value,r.x+r.width-12,bottom,14,lot.partial ? amber : cyan);
            width-=(int)ceilf(label_width(t,value,14))+12;
            if (d->over_tower) {
                const char *hint="RIGHT-CLICK TO BROWSE";
                int length=(int)ceilf(label_width(t,hint,13));
                if (width>length+116) {
                    grid_right(t,hint,r.x+12+width,bottom,13,muted);
                    width-=length+16;
                }
            }
        }
        file_detail(t,e->name,r.x+12,bottom,width,GetTime()-d->since,ink);
        return;
    }
    label(t, TextFormat("%d ITEMS", d->count), r.x + 12, bottom, 13, muted);
    grid_right(t, d->tree?"SNAPSHOT":directory_follows(d)?"BASH CWD":"READ ONLY",
               r.x + r.width - 12, bottom, 13, muted);
    int total = d->count / cols + 1, width = r.width - 170;
    DrawRectangle(r.x + 80, bottom + 5, width, 2, wire);
    DrawRectangle(r.x + 80 + (int)((int64_t)width * (d->top / cols) / total), bottom + 5,
                  width * rows / total, 2, cyan);
}

FcmRect key_area(FcmRect panel)
{
    return (FcmRect){panel.x + 7, panel.y + 40, panel.width - 14, panel.height - 47};
}

typedef struct { const char *label; int key, units; } Key;

int keyboard(Type *t, FcmRect r, Keyboard *kb, Vector2 click)
{
    static const char *plain[] = {"`1234567890-=", "qwertyuiop[]\\", "asdfghjkl;'", "zxcvbnm,./"};
    static const char *shift[] = {"~!@#$%^&*()_+", "QWERTYUIOP{}|", "ASDFGHJKL:\"", "ZXCVBNM<>?"};
    static const Key left[] = {{"ESC", GLFW_KEY_ESCAPE, 2}, {"TAB", GLFW_KEY_TAB, 3},
                              {"CAPS", GLFW_KEY_CAPS_LOCK, 4}, {"SHIFT", GLFW_KEY_LEFT_SHIFT, 5}};
    static const Key last[] = {{"CTRL", GLFW_KEY_LEFT_CONTROL, 4}, {"ALT", GLFW_KEY_LEFT_ALT, 3},
        {"SPACE", ' ', 13}, {"LEFT", GLFW_KEY_LEFT, 3}, {"DOWN", GLFW_KEY_DOWN, 3},
        {"UP", GLFW_KEY_UP, 3}, {"RIGHT", GLFW_KEY_RIGHT, 3}};
    int result = 0;
    for (int row = 0; row < 5; ++row) {
        Key keys[16];
        int count = 0;
        if (row == 4) {
            count = sizeof(last)/sizeof(*last);
            memcpy(keys, last, sizeof(last));
        } else {
            keys[count++] = left[row];
            for (int j = 0; plain[row][j]; ++j) {
                char ch = plain[row][j];
                bool upper = kb->shift ^ (kb->caps && ch >= 'a' && ch <= 'z');
                keys[count++] = (Key){NULL, upper ? shift[row][j] : ch, 2};
            }
            if (!row) keys[count++] = (Key){"BACK", GLFW_KEY_BACKSPACE, 4};
            if (row == 2) keys[count++] = (Key){"ENTER", GLFW_KEY_ENTER, 6};
            if (row == 1) keys[count++] = (Key){"DEL", GLFW_KEY_DELETE, 3};
            if (row == 3) keys[count++] = (Key){"SHIFT", GLFW_KEY_LEFT_SHIFT, 7};
        }
        /* Batch the glass by row. Use the same snapped edges for picking,
         * the face, both legends and the arrow symbols. */
        int edge[17] = {r.x}, unit = 0;
        int y = r.y + row * r.height / 5, h = r.y + (row+1) * r.height / 5 - y;
        for (int j = 0; j < count; ++j) {
            Key k = keys[j];
            unit += k.units;
            edge[j+1] = r.x + unit * r.width / 32;
            int x = edge[j], w = edge[j+1] - x;
            Rectangle face = {x+2,y+2,w-4,h-4};
            if (CheckCollisionPointRec(click, face)) result = k.key;
            bool active = (k.key == GLFW_KEY_LEFT_SHIFT && kb->shift) ||
                          (k.key == GLFW_KEY_LEFT_CONTROL && kb->ctrl) ||
                          (k.key == GLFW_KEY_LEFT_ALT && kb->alt) ||
                          (k.key == GLFW_KEY_CAPS_LOCK && kb->caps);
            bool hover = !kb->private && CheckCollisionPointRec(GetMousePosition(), face);
            grid_key((FcmRect){x+2,y+2,w-4,h-4}, !kb->private && active, hover,
                     k.key == GLFW_KEY_ENTER ? amber : cyan);
        }
        for (int j = 0; j < count; ++j) {
            Key k = keys[j];
            int x = edge[j], w = edge[j+1] - x;
            if (k.key >= GLFW_KEY_RIGHT && k.key <= GLFW_KEY_UP) {
                grid_arrow(x+w/2,y+h/2,(k.key==GLFW_KEY_RIGHT)-(k.key==GLFW_KEY_LEFT),
                           (k.key==GLFW_KEY_DOWN)-(k.key==GLFW_KEY_UP),7,cyan);
                continue;
            }
            char ch[] = {(char)k.key, 0};
            if (ch[0] >= 'a' && ch[0] <= 'z') ch[0] -= 'a' - 'A';
            const char *text = k.label ? k.label : ch;
            Color accent = k.key == GLFW_KEY_ENTER ? amber : cyan;
            int size = k.label ? (w < 36 ? 12 : 14) : h < 44 ? 18 : 21;
            if (!k.label && (ch[0] < 'A' || ch[0] > 'Z')) {
                char other[] = {kb->shift ? plain[row][j-1] : shift[row][j-1],0};
                grid_right(t,other,x+w-6,y+4,12,muted);
            }
            label(t, text, x + (w - label_width(t, text, size)) / 2,
                  y + (h - size) / 2, size, k.label ? accent : ink);
            if (k.key == GLFW_KEY_ENTER) DrawRectangle(x+8,y+h-5,w-16,1,amber);
        }
    }
    return result;
}
