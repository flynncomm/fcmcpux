#import <Cocoa/Cocoa.h>
#include "scene.h"
#include <time.h>

@interface SceneView : NSView
- (void)resume;
- (void)suspend;
@end

@implementation SceneView {
    Scene *_scene;
    NSBitmapImageRep *_image;
    NSRect _panel;
    FcmStageTouch _touch;
    NSTimer *_timer;
    NSURL *_save;
    BOOL _running;
}

- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _scene = scene_create();
    if (!_scene) return nil;
    if (FCM_PERSIST) {
        NSFileManager *fm = NSFileManager.defaultManager;
        NSURL *support = [fm URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
        NSURL *folder = [support URLByAppendingPathComponent:NSBundle.mainBundle.bundleIdentifier];
        NSError *error = nil;
        if ([fm createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:&error]) {
            _save = [folder URLByAppendingPathComponent:@"scene.bin"];
            NSData *saved = [NSData dataWithContentsOfURL:_save];
            if (saved) scene_restore(_scene, saved.bytes, saved.length);
        } else NSLog(@"Cannot create scene directory: %@", error);
    }
    return self;
}

- (void)dealloc { scene_destroy(_scene); }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }

- (void)suspend {
    if (!_running) return;
    _running = NO;
    [_timer invalidate];
    _timer = nil;
    _touch = (FcmStageTouch){0};
    scene_suspend(_scene);
    if (_save) {
        NSMutableData *data = [NSMutableData dataWithLength:scene_snapshot_size()];
        scene_save(_scene, data.mutableBytes);
        NSError *error = nil;
        if (![data writeToURL:_save options:NSDataWritingAtomic error:&error])
            NSLog(@"Cannot save scene: %@", error);
    }
}

- (void)resume {
    if (_running || !_scene) return;
    _running = YES;
    [self render];
}

- (void)setFrameSize:(NSSize)size {
    [super setFrameSize:size];
    if (!_scene) return;
    scene_suspend(_scene);
    _touch = (FcmStageTouch){0};
    [self render];
}

- (void)render {
    if (!_running) return;
    [_timer invalidate];
    NSSize size = self.bounds.size;
    SceneSize raster = scene_size((int)size.width, (int)size.height, FCM_ADAPTIVE);
    CGFloat scale = MIN(size.width/raster.width, size.height/raster.height);
    CGFloat w = raster.width * scale, h = raster.height * scale;
    _panel = NSMakeRect((size.width-w)/2, (size.height-h)/2, w, h);
    uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (!scene_resize(_scene, raster.width, raster.height) ||
        !scene_draw(_scene, now, FCM_FPS, _touch)) {
        NSLog(@"Cannot draw scene: check framebuffer and region limits");
        [NSApp terminate:nil];
        return;
    }
    if (!_scene->stage.reused) {
        if (_image.pixelsWide != raster.width || _image.pixelsHigh != raster.height)
            _image = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:raster.width
                pixelsHigh:raster.height bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:4*raster.width bitsPerPixel:32];
        uint8_t *p = _image.bitmapData;
        if (!p) { [NSApp terminate:nil]; return; }
        for (size_t i=0; i<_scene->frame.capacity; ++i) {
            unsigned pixel = _scene->frame.pixels[i];
            *p++ = (pixel>>11)*255/31;
            *p++ = ((pixel>>5)&63)*255/63;
            *p++ = (pixel&31)*255/31;
            *p++ = 255;
        }
        self.needsDisplay = YES;
    }
    double delay = scene_wait_ns(_scene, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) * 1e-9;
    _timer = [NSTimer timerWithTimeInterval:delay target:self selector:@selector(tick:) userInfo:nil repeats:NO];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}

- (void)tick:(NSTimer *)timer { (void)timer; [self render]; }

- (void)drawRect:(NSRect)rect {
    [NSColor.blackColor setFill];
    NSRectFill(rect);
    if (_image) CGContextDrawImage(NSGraphicsContext.currentContext.CGContext, _panel, _image.CGImage);
}

- (void)contact:(NSEvent *)event down:(BOOL)down {
    if (!_running) return;
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    if (NSIsEmptyRect(_panel) || (!_touch.pressed && !NSPointInRect(p, _panel))) return;
    int w = _scene->frame.width, h = _scene->frame.height;
    int x = (int)((p.x - NSMinX(_panel)) * w / _panel.size.width);
    int y = (int)((NSMaxY(_panel) - p.y) * h / _panel.size.height);
    _touch = (FcmStageTouch){MAX(0, MIN(w-1, x)), MAX(0, MIN(h-1, y)), down};
    [self render];
}
- (void)mouseDown:(NSEvent *)event { [self contact:event down:YES]; }
- (void)mouseDragged:(NSEvent *)event { if (_touch.pressed) [self contact:event down:YES]; }
- (void)mouseUp:(NSEvent *)event { if (_touch.pressed) [self contact:event down:NO]; }
@end

@interface SceneApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation SceneApp {
    NSWindow *_window;
    SceneView *_view;
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    NSString *name = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleDisplayName"];
    NSMenu *menu = [NSMenu new], *appMenu = [NSMenu new];
    [menu addItemWithTitle:@"" action:nil keyEquivalent:@""].submenu = appMenu;
    [appMenu addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:) keyEquivalent:@"q"];
    NSApp.mainMenu = menu;
    NSRect rect = NSMakeRect(0, 0, 960, 432);
    _window = [[NSWindow alloc] initWithContentRect:rect styleMask:NSWindowStyleMaskTitled |
        NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    _window.releasedWhenClosed = NO;
    _window.delegate = self;
    _window.title = name;
    _window.contentMinSize = NSMakeSize(320, 180);
    _view = [[SceneView alloc] initWithFrame:rect];
    if (!_view) { [NSApp terminate:nil]; return; }
    _window.contentView = _view;
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    if (@available(macOS 14.0, *)) [NSApp activate];
}
- (void)windowDidBecomeKey:(NSNotification *)note { (void)note; [_view resume]; }
- (void)windowDidResignKey:(NSNotification *)note { (void)note; [_view suspend]; }
- (void)applicationWillTerminate:(NSNotification *)note { (void)note; [_view suspend]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { (void)app; return YES; }
@end

int main(int argc, const char *argv[])
{
    if (argc == 2 && !strcmp(argv[1], "--check")) {
        Scene *s = scene_create();
        SceneSize portrait = scene_size(600, 1000, FCM_ADAPTIVE);
        bool ok = s && scene_resize(s, 1200, 540) && scene_draw(s, 0, FCM_FPS, (FcmStageTouch){0}) &&
                  scene_draw(s, scene_period_ns(FCM_FPS), FCM_FPS, (FcmStageTouch){0}) &&
                  scene_resize(s, portrait.width, portrait.height) &&
                  scene_draw(s, 2*scene_period_ns(FCM_FPS), FCM_FPS, (FcmStageTouch){0});
        scene_destroy(s);
        if (ok) puts("PASS: native scene and viewport");
        return ok ? 0 : 1;
    }
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) SceneApp *delegate = [SceneApp new];
        app.delegate = delegate;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        app.delegate = nil;
    }
    return 0;
}
