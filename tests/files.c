/* Drive the production directory scanner, including two deterministic
 * filesystem return conditions. Pixel checks use actual Core Text labels. */
#include <dirent.h>
#include <errno.h>
#include "require_assert.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include <raylib.h>
#include <rlgl.h>
static int unknown,fail,visible_count;
static atomic_int gate;
static void await(int stage)
{
    for (int i=0; atomic_load(&gate)!=stage && i<2000; ++i) usleep(1000);
    assert(atomic_load(&gate)==stage);
}
static struct dirent *entry_read(DIR *dir)
{
    static struct dirent copy;
    if (atomic_load(&gate)) {
        assert(atomic_load(&gate)==1); /* No second read after cancellation. */
        atomic_store(&gate, 2);
        await(3);
    }
    if(fail && visible_count==2) {errno=EIO;return NULL;}
    struct dirent *e=readdir(dir);
    if(!e) return NULL;
    if(e->d_name[0]!='.') ++visible_count;
    if(!unknown) return e;
    memset(&copy,0,sizeof(copy));
    strcpy(copy.d_name,e->d_name);
    copy.d_type=DT_UNKNOWN;
    return &copy;
}
static Vector2 pointer={-1,-1};
static int button=-1;
#define GetMousePosition() pointer
#define IsMouseButtonPressed(b) (button==(b))
#define readdir entry_read
#include "examples/dashboard.c"
#undef readdir
#undef IsMouseButtonPressed
#undef GetMousePosition
static void cancel_scan(const char *path)
{
    Directory *d=calloc(1,sizeof(*d));
    assert(d);
    fail=visible_count=0;
    atomic_store(&gate,1);
    request(d,path,false);
    assert(d->pending);
    await(2);
    /* The worker cannot finish until after the UI lets go. */
    directory_close(d);
    atomic_store(&gate,3);
    for (int i=0; i<2000; ++i) {
        Queue *q=&queues[LISTING];
        pthread_mutex_lock(&q->lock);
        bool idle=!q->waiting && !q->busy;
        pthread_mutex_unlock(&q->lock);
        if (idle) break;
        assert(i<1999);
        usleep(1000);
    }
    atomic_store(&gate,0);
    puts("PASS: closed during blocked read; worker cancelled and idle");
}
static void scan(Directory *d,const char *path,const char *what)
{
    visible_count=0;
    uint64_t start=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    change(d,path,NULL);
    uint64_t end=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    int folders=0;
    for(int i=0;i<d->count;i++) folders+=d->entries[i].folder;
    printf("case=%s names=%d folders=%d error=%d elapsed_ns=%llu\n",what,d->count,folders,d->error,
           (unsigned long long)(end-start));
}

static void finish_scan(Directory *d)
{
    assert(d->pending);
    for (int i=0;d->pending && i<2000;++i) { usleep(1000); collect(d); }
    assert(!d->pending && !d->error);
}

static void observe_once(Directory *d, int pid)
{
    assert(!d->watch);
    watch(d,pid,d->next_check);
    assert(d->watch);
    for (int i=0;(d->watch || d->cwd) && i<2000;++i) {
        usleep(1000);
        watch(d,pid,d->next_check-.25);
    }
    assert(!d->watch && !d->cwd);
}

static void data_file(int parent, const char *name, off_t length)
{
    int fd=openat(parent,name,O_CREAT|O_EXCL|O_WRONLY,0600);
    assert(fd>=0 && !ftruncate(fd,length) && !close(fd));
}

/* Keep the measured fixture alongside the name and label tests. Only the
 * deliberately cyclic symlinks are removed after checking both modes. */
static void city(const char *path)
{
    char root[PATH_MAX];
    assert(snprintf(root,sizeof root,"%s-city-XXXXXX",path)<(int)sizeof root && mkdtemp(root));
    int fd=root_fd(root);
    assert(fd>=0 && !mkdirat(fd,".hidden",0700) && !mkdirat(fd,"A",0700));
    assert(!mkdirat(fd,"A/child",0700) && !mkdirat(fd,"B",0700));
    assert(!symlinkat("..",fd,"A/loop") && !symlinkat("A",fd,"alias"));
    data_file(fd,"A/child/deep",753);
    data_file(fd,"A/file",421);
    data_file(fd,"A/.hidden",9);
    data_file(fd,"loose",987654);
    Directory d={0};
    scan(&d,root,"metadata");
    assert(d.folders==2 && d.count==4 && !strcmp(d.entries[0].name,"A"));
    assert(!d.entries[0].lot.partial && d.entries[0].lot.value==4);
    assert(!d.entries[1].lot.partial && !d.entries[1].lot.value);
    locate(&d,0);
    uint8_t address=d.entries[0].lot.address;
    uint8_t second=d.entries[1].lot.address;
    float roof=grid_height(d.entries[0].lot);
    assert(address && second && second!=address);
    unsigned seed=d.entries[0].lot.seed;
    request_mode(&d,root,false,true);
    finish_scan(&d);
    assert(d.tree && d.folders==2 && d.entries[0].lot.value==1183 && !d.entries[0].lot.partial);
    assert(d.entries[0].lot.seed==seed && !d.entries[1].lot.value && !d.entries[1].lot.partial);
    locate(&d,0);
    assert(d.entries[0].lot.address==address && d.entries[0].lot.bytes);
    assert(!mkdirat(fd,".changed",0700));
    observe_once(&d,0);
    assert(d.stale && d.tree && !d.pending);
    assert(!unlinkat(fd,".changed",AT_REMOVEDIR));
    GridLot limit={0};
    tree_bytes(&limit,fd,"A",d.stamp.st_dev,48,NULL);
    assert(limit.partial && limit.value==430);
    GridLot large={.value=UINT64_MAX};
    tree_bytes(&large,fd,"A",d.stamp.st_dev,1,NULL);
    assert(large.partial && large.value==UINT64_MAX);
    GridLot alias={0};
    tree_bytes(&alias,fd,"alias",d.stamp.st_dev,1,NULL);
    assert(alias.partial && !alias.value);
    assert(!unlinkat(fd,"alias",0) && !unlinkat(fd,"A/loop",0));
    browse(&d,1);
    finish_scan(&d);
    assert(!d.tree && d.folders==1 && !strcmp(d.entries[0].name,"child"));
    browse(&d,0);
    finish_scan(&d);
    assert(!strcmp(directory_path(&d),root) && d.folders==2 && d.entries[0].lot.value==3);
    locate(&d,0);
    assert(d.entries[0].lot.address==address && d.entries[1].lot.address==second);
    data_file(fd,"B/new",1);
    observe_once(&d,0);
    assert(!d.pending && d.entries[1].lot.value==1);
    /* Hold a completed observation until a newer same-path listing arrives. */
    watch(&d,0,d.next_check);
    assert(d.watch);
    for (int i=0;!atomic_load(&d.watch->ready) && i<2000;++i) usleep(1000);
    assert(atomic_load(&d.watch->ready) && d.watch->result.entries[1].lot.value==1);
    data_file(fd,"B/second",2);
    request(&d,root,false);
    finish_scan(&d);
    assert(d.entries[1].lot.value==2);
    watch(&d,0,d.next_check-.25);
    assert(!d.watch && !d.pending && d.entries[1].lot.value==2);
    puts("PASS: an older observer cannot roll back refreshed measurements");
    assert(!mkdirat(fd,"C",0700));
    observe_once(&d,0);
    finish_scan(&d);
    assert(d.folders==3);
    directory_toggle(&d,true);
    finish_scan(&d);
    assert(d.folders==4 && !strcmp(d.entries[0].name,".hidden"));
    locate(&d,0);
    assert(d.entries[1].lot.address==address && d.entries[2].lot.address==second);
    assert(d.entries[0].lot.address!=address && d.entries[0].lot.address!=second);
    assert(grid_height((GridLot){.value=4})==roof && grid_height(d.entries[1].lot)<roof);
    for (int i=0;i<80;++i) {
        char name[16];
        snprintf(name,sizeof name,"folder-%02d",i);
        assert(!mkdirat(fd,name,0700));
    }
    observe_once(&d,0);
    finish_scan(&d);
    assert(d.folders==84);
    for (d.top=0;d.top<=d.folders;++d.top) {
        d.page=d.top ? (d.top-1)/GRID_TOWERS : 0;
        int at=first_tower(&d);
        assert(at>=0 && at<d.folders && at%GRID_TOWERS==0);
        locate(&d,at);
        uint32_t seen=0;
        for (int k=at;k<at+GRID_TOWERS && k<d.folders;++k) {
            int col=d.entries[k].lot.address;
            assert(col>0 && col<=GRID_TOWERS && !(seen&(1u<<(col-1))));
            seen|=1u<<(col-1);
        }
        if (d.top) assert(at<=d.top-1 && d.top-1<at+GRID_TOWERS);
    }
    assert(d.entries[1].lot.address==address && d.entries[2].lot.address==second);
    d.page=0;
    locate(&d,0);
    float first_roof=grid_height(d.entries[1].lot);
    assert(!mkdirat(fd,".before",0700));
    observe_once(&d,0);
    finish_scan(&d);
    assert(d.folders==85 && !strcmp(d.entries[2].name,"A"));
    locate(&d,0);
    assert(d.entries[2].lot.address==address && d.entries[3].lot.address==second);
    assert(grid_height(d.entries[2].lot)==first_roof);
    puts("PASS: addresses through mode change, Up, earlier insertions and 3 pages; tree stale without rescan");
    assert(!close(fd));
    release_entries(d.entries,d.count);
    forget(d.map);
    puts("PASS: actual folders, no symlinks, metadata 4, recursive 1183 B, partial 430 B, "
         "overflow, browse, counts, live additions, hidden folders and 84-folder range");
}

static void interact(Type *t, const char *path)
{
    Grid *g=grid_create(t);
    Directory d={.next_check=GetTime()+60};
    assert(g);
    char cwd[PATH_MAX], after[PATH_MAX];
    assert(getcwd(cwd,sizeof cwd));
    strcpy(d.shell,cwd);
    change(&d,path,NULL);
    assert(d.folders==4);
    FcmRect files_panel={0,0,540,200}, area={0,0,540,200};
    /* The app places these in separate panels. Move the file hit area
     * below the skyline while exercising the same production picking code. */
    FcmRect below={0,200,540,200};
    FileLayout f=file_layout(&d,below);
    int cols=63;
    pointer=(Vector2){8+f.width*1.5f,below.y+45};
    directory_update(&d,g,below,area,cols,0,true);
    assert(d.hover==1 && !d.over_tower && !d.pending);
    int seen=0;
    for (int x=0;x<area.width;++x) {
        for (int y=0;y<area.height;++y) {
            pointer=(Vector2){x,y};
            int tower=grid_pick(g,area,cols,pointer);
            if (tower<0) continue;
            assert(tower<4 && (tower==seen || tower==seen-1));
            if (tower==seen) ++seen;
            if (tower==2) break;
        }
        if (seen==3) break;
    }
    assert(seen==3);
    /* The first picked point is on a real tower. Mask its cell one way at
     * a time; even a right-click must not reach through the foreground. */
    FcmCell cells[63*10]={0};
    FcmTermView view={.columns=cols,.rows=10,.cells=cells};
    int at=(int)pointer.y*SCALE/CELL_H*cols+(int)pointer.x*SCALE/CELL_W;
    button=MOUSE_BUTTON_RIGHT;
    for (int mode=0;mode<4;++mode) {
        cells[at].style=mode ? FCM_DEFAULT_BG : 0;
        cells[at].cursor=mode==1?FCM_CURSOR_BLOCK:FCM_CURSOR_OFF;
        FcmSpan selected=mode==2 ? (FcmSpan){at,at+1} : (FcmSpan){0};
        view.alternate=mode==3;
        directory_terminal(&d,g,below,area,&view,selected,0,true);
        assert(!d.pending && !d.over_tower && d.hover<0);
    }
    view.alternate=false;
    assert(grid_exposed(&view,(FcmSpan){0},area,pointer));
    puts("PASS: no click-through on opaque cells, cursor, selection or alternate screen");
    button=MOUSE_BUTTON_LEFT;
    directory_terminal(&d,g,below,area,&view,(FcmSpan){0},0,true);
    assert(d.hover==3 && d.over_tower && !d.pending); /* Left drag belongs to terminal selection. */
    grid_toggle_horizon(g);
    button=MOUSE_BUTTON_RIGHT;
    directory_update(&d,g,below,area,cols,0,true);
    assert(d.hover==-1 && !d.over_tower && !d.pending);
    grid_toggle_horizon(g);
    directory_update(&d,g,below,area,cols,0,true);
    finish_scan(&d);
    assert(!d.folders && !d.count && strcmp(path,d.path));
    char manual[PATH_MAX];
    strcpy(manual,d.path);
    observe_once(&d,getpid());
    assert(!d.pending && !strcmp(manual,d.path) && !strcmp(d.shell,cwd) &&
           !directory_follows(&d) && path_strip(&d)>0);
    puts("PASS: observing an unchanged process cwd preserves the manual directory");
    button=MOUSE_BUTTON_LEFT;
    pointer=(Vector2){20,below.y+50};
    directory_update(&d,g,below,area,cols,0,true);
    finish_scan(&d);
    assert(d.folders==4 && !strcmp(d.path,path));
    for (int step=0;step<3;++step) {
        int position[]={70,150,20};
        pointer=(Vector2){files_panel.width-202+position[step],15};
        BeginDrawing();
        ClearBackground(ground);
        files(t,files_panel,&d,true);
        EndDrawing();
        finish_scan(&d);
        assert(d.tree==(step<2));
    }
    assert(getcwd(after,sizeof after) && !strcmp(after,cwd));
    request_mode(&d,d.path,false,true);
    pointer=(Vector2){files_panel.width-35,15};
    BeginDrawing();
    files(t,files_panel,&d,true);
    EndDrawing();
    assert(!d.pending && !d.tree);
    observe_once(&d,getpid());
    assert(!directory_follows(&d));
    pointer=(Vector2){files_panel.width-54,48};
    BeginDrawing();
    files(t,files_panel,&d,true);
    EndDrawing();
    finish_scan(&d);
    assert(directory_follows(&d) && path_strip(&d)==0 && !strcmp(d.path,cwd));
    puts("PASS: STOP cancels scan, FOLLOW BASH restores cwd without changing process cwd");
    release_entries(d.entries,d.count);
    forget(d.map);
    grid_destroy(g);
    puts("PASS: linked hover, left drag, GRID off, right-click browse, Up, tree, refresh and items; cwd preserved");
}
static void compare_labels(Type *t, const char *a, const char *b, bool equivalent)
{
    BeginDrawing();
    ClearBackground(ground);
    shaped_label(t,a,20,20,150,15,ink,false);
    shaped_label(t,b,20,60,150,15,ink,false);
    rlDrawRenderBatchActive();
    Image frame=LoadImageFromScreen();
    assert(IsImageValid(frame) && frame.width==2*GetScreenWidth() &&
           frame.format==PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    int different=0,lit=0;
    Color *p=frame.data;
    for(int y=0;y<80;y++) for(int x=0;x<360;x++) {
        int i=(y+20)*frame.width+x;
        lit+=p[i].g>100;
        different+=memcmp(&p[i],&p[i+80*frame.width],sizeof(Color))!=0;
    }
    /* Fixtures include control characters and deliberately invalid UTF-8. */
    printf("label_bytes=%zu,%zu pixels=28800 ink=%d differing=%d\n",
           strlen(a),strlen(b),lit,different);
    assert(lit && (different==0)==equivalent);
    UnloadImage(frame);
    EndDrawing();
}

/* The two 255-byte names are identical everywhere but their last glyph.
 * The cell captions must truncate, the hover detail must reach the end. */
static void long_names(Type *t)
{
    char a[256],b[256];
    memset(a,'M',254);
    a[254]='A'; a[255]=0;
    strcpy(b,a); b[254]='B';
    BeginDrawing();
    ClearBackground(ground);
    shaped_label(t,a,16,20,200,14,ink,false);
    shaped_label(t,b,16,60,200,14,ink,false);
    /* Inspect the hover cycle at half-second intervals until the suffix. */
    rlDrawRenderBatchActive();
    Image image=LoadImageFromScreen();
    assert(IsImageValid(image) && image.width==1120);
    for(int y=20;y<100;++y)
        assert(!memcmp((Color *)image.data+y*image.width,(Color *)image.data+(y+80)*image.width,
                       500*sizeof(Color)));
    UnloadImage(image);
    EndDrawing();
    int found=0;
    for (int step=0; step<=160 && !found; step+=2) {
        BeginDrawing();
        ClearBackground(ground);
        file_detail(t,a,16,20,200,step*.25,ink);
        file_detail(t,b,16,60,200,step*.25,ink);
        rlDrawRenderBatchActive();
        image=LoadImageFromScreen();
        assert(IsImageValid(image));
        for(int y=20;y<100;++y)
            if(memcmp((Color *)image.data+y*image.width,(Color *)image.data+(y+80)*image.width,
                      500*sizeof(Color))) ++found;
        UnloadImage(image);
        EndDrawing();
        if(!step) assert(!found);
    }
    assert(found);
    puts("PASS: full 255-byte filename suffix visible in hover detail");
}
int main(int argc,char **argv)
{
    assert(argc==2);
    printf("entry_size=%zu\n",sizeof(Entry));
    Directory d={0};
    scan(&d,argv[1],"normal");
    assert(d.count==4);
    for(int i=0;i<d.count;++i) printf("name=%s folder=%d\n",d.entries[i].name,d.entries[i].folder);
    unknown=1;
    scan(&d,argv[1],"injected-unknown");
    assert(!d.error && d.count==4);
    for(int i=0;i<d.count;++i) assert(d.entries[i].folder);
    unknown=0; fail=1;
    scan(&d,argv[1],"injected-EIO");
    assert(d.error && d.count==4);
    fail=0;
    scan(&d,argv[1],"restored");
    assert(!d.error && d.count==4);
    directory_toggle(&d,true);
    assert(d.pending && d.count==4 && !d.dotfiles);
    for (int i=0;d.pending && i<2000;++i) { usleep(1000); collect(&d); }
    assert(!d.error && d.count==5);
    assert(!d.pending && d.dotfiles);
    directory_toggle(&d,false);
    assert(d.list);
    visible_count=0; fail=1;
    directory_toggle(&d,true);
    for (int i=0;d.pending && i<2000;++i) { usleep(1000); collect(&d); }
    assert(!d.pending && d.error && d.dotfiles && d.count==5);
    release_entries(d.entries,d.count);
    cancel_scan(argv[1]);
    city(argv[1]);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIGHDPI);
    InitWindow(560,220,"FCMCPUx / file labels / no shell");
    Type *t=type_create(); assert(t);
    compare_labels(t,"AAA","BBB",false);
    compare_labels(t,"東","西",false);
    compare_labels(t,"東京","大阪",false);
    compare_labels(t,"é","??",false);
    compare_labels(t,"Caf\u00e9","Cafe\u0301",true);
    compare_labels(t,"A\nB","A\\u000AB",false);
    compare_labels(t,"A\u202eB","AB",false);
    compare_labels(t,"A\xff","A\xfe",false);
    long_names(t);
    interact(t,argv[1]);
    type_destroy(t);
    CloseWindow();
    return 0;
}
