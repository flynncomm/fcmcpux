/* Real scanner and shell observer. Inject stalled directory operations
 * without touching a remote volume. No window, shell or PTY. */
#include "require_assert.h"
#include <dirent.h>
#include <stdatomic.h>
#include <sys/attr.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <errno.h>
#include <libproc.h>

static atomic_int stalls, waiting, unblocked, paused_meta, meta_ready;
static atomic_int fail_alloc, fail_start;
static int mismatch, fail_copy;

static int cwd_info(int pid, int flavor, uint64_t arg, void *data, int size)
{
    int n=proc_pidinfo(pid,flavor,arg,data,size);
    assert(flavor==PROC_PIDVNODEPATHINFO && n==sizeof(struct proc_vnodepathinfo));
    struct vnode_info_path *cwd=&((struct proc_vnodepathinfo *)data)->pvi_cdir;
    if (mismatch==1) ++cwd->vip_vi.vi_stat.vst_dev;
    if (mismatch==2) ++cwd->vip_vi.vi_stat.vst_ino;
    if (mismatch==3) memset(cwd->vip_path,'/',sizeof(cwd->vip_path));
    return n;
}

static void *allocate(size_t n, size_t size)
{
    if (atomic_exchange(&fail_alloc,0)) return NULL;
    return calloc(n,size);
}
static char *copy_name(const char *name)
{
    if (fail_copy && !--fail_copy) return NULL;
    return strdup(name);
}
static int create(pthread_t *thread, const pthread_attr_t *attr,
                  void *(*entry)(void *), void *arg)
{
    if (atomic_exchange(&fail_start,0)) return EAGAIN;
    return pthread_create(thread,attr,entry,arg);
}

static void await(atomic_int *state, int n)
{
    for (int i=0; i<5000 && atomic_load(state)<n; ++i) usleep(1000);
    assert(atomic_load(state)>=n);
}

static struct dirent *slow_read(DIR *dir)
{
    int n=atomic_load(&stalls);
    while (n>0) {
        if (atomic_compare_exchange_weak(&stalls,&n,n-1)) {
            atomic_fetch_add(&waiting,1);
            await(&unblocked,1);
            break;
        }
    }
    return readdir(dir);
}

static int slow_meta(int fd, const char *name, struct attrlist *attr, void *out,
                     size_t size, unsigned long flags)
{
    if (atomic_load(&paused_meta)) {
        atomic_store(&meta_ready,1);
        await(&unblocked,1);
    }
    return getattrlistat(fd,name,attr,out,size,flags);
}
#define readdir slow_read
#define getattrlistat slow_meta
#define calloc allocate
#define strdup copy_name
#define pthread_create create
#define proc_pidinfo cwd_info
#include "examples/dashboard.c"
#undef proc_pidinfo
#undef pthread_create
#undef calloc
#undef strdup
#undef readdir
#undef getattrlistat

static void finish(Directory *d, const char *expect)
{
    for (int i=0; d->pending && i<5000; ++i) { collect(d); usleep(100); }
    assert(!d->pending && !d->error && !strcmp(d->path,expect));
}
static void idle(void)
{
    for (int j=0;j<3;++j) {
        Queue *q=&queues[j];
        for (int i=0;;++i) {
            pthread_mutex_lock(&q->lock);
            bool done=!q->waiting && !q->busy;
            pthread_mutex_unlock(&q->lock);
            if (done) break;
            assert(i<5000);
            usleep(100);
        }
    }
}

static void address_retry(void)
{
    Entry entries[]={{.name="one"}, {.name="two"}, {.name="three"}};
    Directory d={.folders=3,.entries=entries};
    fail_copy=2;
    locate(&d,0);
    for (int i=0;i<3;++i) assert(!entries[i].lot.address);
    locate(&d,0);
    for (int i=0;i<3;++i) {
        int slot=entries[i].lot.address-1;
        assert(slot==grid_address(i,3));
        assert(!strcmp(d.map->pages[0].name[slot],entries[i].name));
    }
    forget(d.map);
    puts("PASS: failed name copy retries without publishing partial lot addresses");
}

static void observe_once(Directory *d, double now)
{
    watch(d,0,now);
    idle();
    assert(d->watch);
    watch(d,0,now+.1);
    assert(!d->watch && !d->pending);
}

static void recovery(void)
{
    char root[]="watch-test.XXXXXX", folder[64], moved[64];
    assert(mkdtemp(root));
    snprintf(folder,sizeof folder,"%s/listing",root);
    snprintf(moved,sizeof moved,"%s/away",root);
    assert(!mkdir(folder,0700));
    Directory *d=calloc(1,sizeof *d);
    assert(d);
    request(d,folder,false);
    finish(d,folder);
    assert(!rename(folder,moved));
    observe_once(d,1);
    assert(d->watch_error && !d->error);
    assert(!rename(moved,folder));
    observe_once(d,2);
    assert(!d->watch_error && !d->error);

    request(d,moved,false); /* Failed navigation must survive a good observation. */
    idle();
    collect(d);
    observe_once(d,3);
    assert(d->error && !d->watch_error && !strcmp(d->path,folder));
    request_mode(d,folder,false,true);
    finish(d,folder);
    assert(!rename(folder,moved));
    observe_once(d,4);
    assert(d->watch_error);
    assert(!mkdir(folder,0700)); /* New inode: leave the recursive snapshot stale. */
    observe_once(d,5);
    assert(!d->watch_error && !d->error && d->stale && d->tree);
    directory_close(d);
    assert(!rmdir(folder) && !rmdir(moved) && !rmdir(root));
    puts("PASS: watcher recovery preserves navigation errors and stale tree snapshots");
}

int main(void)
{
    char cwd[PATH_MAX];
    assert(getcwd(cwd,sizeof cwd));
    atomic_store(&fail_start,1);
    Directory *d=directory_open();
    assert(d && d->error && !d->pending);
    request(d,cwd,false);
    assert(d);
    finish(d,cwd);
    atomic_store(&fail_alloc,1);
    request(d,"assets",false);
    assert(d->error && !d->pending && !strcmp(d->path,cwd) && d->folders);
    request(d,cwd,false);
    finish(d,cwd);
    puts("PASS: thread creation and allocation failures preserve the listing; retry succeeds");
    for (mismatch=3;mismatch>=0;--mismatch) {
        Scan probe={.pid=getpid()};
        shell_path(&probe);
        if (mismatch) assert(!probe.result.shell[0]);
        else {
            assert(!strcmp(probe.result.shell,cwd) && matches_id(probe.result.shell_id,&d->stamp));
            d->tracking=getpid();
            d->known=true;
            d->shell_id=probe.result.shell_id;
            assert(directory_follows(d));
            ++d->shell_id.inode;
            assert(!directory_follows(d));
            Entry *old=d->entries;
            request(d,cwd,false);
            for (int i=0;d->pending && i<5000;++i) { collect(d); usleep(100); }
            assert(!d->pending && d->error && d->entries==old);
            d->known=false;
            d->tracking=0;
        }
    }
    mismatch=0;
    d->sampled=true;
    assert(!d->known);
    watch(d,getpid(),0);
    idle();
    watch(d,getpid(),.1);
    assert(d->pending && d->known && !strcmp(d->pending->result.path,cwd));
    finish(d,cwd);
    assert(directory_follows(d));
    puts("PASS: cwd device, inode, path length and identity recheck before listing");
    /* Keep both scanning threads and the metadata thread blocked. Shell
     * path observation and the UI must still make progress independently. */
    atomic_store(&paused_meta,1);
    watch(d,0,1);
    await(&meta_ready,1);
    atomic_store(&stalls,2);
    request_mode(d,"assets",true,true);
    await(&waiting,1);
    request(d,"src",false);
    await(&waiting,2);
    for (int i=0;i<10000;++i) {
        request_mode(d,(i&1)?"examples":"assets",false,i%3==0);
        assert(d->pending && !d->error && !strcmp(d->path,cwd));
    }
    strcpy(d->shell,"/previous");
    watch(d,getpid(),2);
    assert(d->cwd);
    for (int i=0;d->cwd && i<5000;++i) {
        watch(d,getpid(),2.1);
        usleep(100);
    }
    assert(!d->cwd && d->known && !strcmp(d->shell,cwd));
    assert(d->pending && !strcmp(d->pending->result.path,cwd));
    atomic_store(&fail_alloc,1);
    request(d,"assets",false);
    assert(!d->pending && d->error && !strcmp(d->path,cwd));
    request(d,cwd,false);
    assert(d->pending);
    for (int k=0;k<3;++k) {
        Queue *q=&queues[k];
        pthread_mutex_lock(&q->lock);
        assert(q->started==(k==LISTING?2:1));
        if (k==LISTING) assert(q->busy==2 && q->waiting==d->pending);
        else if (k==OBSERVE) assert(q->busy==1);
        pthread_mutex_unlock(&q->lock);
    }
    directory_close(d);
    assert(!atomic_load(&unblocked));
    atomic_store(&unblocked,1);
    atomic_store(&paused_meta,0);
    idle();
    puts("PASS: 10000 replacements, 2 blocked scans, 1 blocked observer, independent cwd, close before release");
    d=directory_open();
    assert(d);
    finish(d,cwd);
    atomic_store(&waiting,0);
    atomic_store(&unblocked,0);
    atomic_store(&stalls,1);
    request_mode(d,"assets",false,true);
    await(&waiting,1);
    request(d,"examples",false);
    finish(d,"examples");
    atomic_store(&unblocked,1);
    idle();
    for (int i=0;i<120;++i) {
        watch(d,getpid(),d->next_check);
        request_mode(d,"assets",i&1,true);
        request(d,(i&1)?"src":"tools",false);
        finish(d,(i&1)?"src":"tools");
        watch(d,getpid(),d->next_check-.1);
        assert(!d->tree && !d->pending && !d->watch);
    }
    directory_close(d);
    idle();
    puts("PASS: replacement behind blocked read, 120 overlapping changes, four reusable workers idle");
    address_retry();
    recovery();
}
