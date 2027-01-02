package com.flynncomm.fcmcpux.studio;

import android.app.Activity;
import android.graphics.PixelFormat;
import android.os.Bundle;
import android.util.AtomicFile;
import android.util.Log;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;

/** Standalone application. All callbacks, including rendering, run on the UI thread. */
public final class SceneActivity extends Activity implements SurfaceHolder.Callback, Choreographer.FrameCallback {
    static { System.loadLibrary("fcmcpux"); }
    private static native int size(int width, int height);
    private static native boolean persists();
    private static native long create(byte[] state);
    private static native void destroy(long handle);
    private static native void cancel(long handle);
    private static native byte[] snapshot(long handle);
    private static native int draw(long handle, Surface surface, int width, int height,
                                   long nanos, int touch, boolean edge);

    private final Contacts contacts = new Contacts();
    private AtomicFile saved;
    private FrameLayout root;
    private SurfaceView panel;
    private int width, height, finger = -1;
    private long handle;
    private boolean ready, running;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        byte[] previous = null;
        if (persists()) {
            saved = new AtomicFile(new File(getNoBackupFilesDir(), "scene.bin"));
            try { previous = saved.readFully(); }
            catch (FileNotFoundException firstLaunch) { /* Start with zeroed state. */ }
            catch (IOException e) { Log.w("FCMCPUx", "Cannot read saved scene", e); }
        }
        handle = create(previous);
        if (handle == 0) { finish(); return; }
        root = new FrameLayout(this);
        root.setBackgroundColor(0xff030b18);
        panel = new SurfaceView(this);
        root.addView(panel);
        root.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> layoutPanel());
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            if (android.os.Build.VERSION.SDK_INT >= 35) {
                android.graphics.Insets safe = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                view.setPadding(safe.left, safe.top, safe.right, safe.bottom);
                layoutPanel();
            }
            return insets;
        });
        panel.getHolder().setFormat(PixelFormat.RGB_565);
        panel.getHolder().addCallback(this);
        panel.setOnTouchListener(this::touch);
        setContentView(root);
    }

    private void layoutPanel() {
        int w = root.getWidth() - root.getPaddingLeft() - root.getPaddingRight();
        int h = root.getHeight() - root.getPaddingTop() - root.getPaddingBottom();
        if (w <= 0 || h <= 0) return;
        int raster = size(w, h);
        int rw = raster >>> 16, rh = raster & 65535;
        float scale = Math.min(w/(float)rw, h/(float)rh);
        int vw = Math.max(1, Math.round(rw*scale)), vh = Math.max(1, Math.round(rh*scale));
        if (rw == width && rh == height && panel.getLayoutParams().width == vw &&
                panel.getLayoutParams().height == vh) return;
        reset();
        width = rw;
        height = rh;
        panel.setLayoutParams(new FrameLayout.LayoutParams(vw, vh, Gravity.CENTER));
        panel.getHolder().setFixedSize(rw, rh);
        ready = panel.getHolder().getSurfaceFrame().width() == rw &&
                panel.getHolder().getSurfaceFrame().height() == rh;
        schedule(0);
    }

    private void reset() {
        finger = -1;
        contacts.clear();
        cancel(handle);
    }

    private void cancelGesture() {
        finger = -1;
        // A cancellation belongs to this contact. Earlier completed taps
        // may still be queued for the next frame.
        contacts.cancel();
        schedule(0);
    }

    private void schedule(long delay) {
        Choreographer clock = Choreographer.getInstance();
        clock.removeFrameCallback(this);
        if (running && ready && handle != 0) clock.postFrameCallbackDelayed(this, delay);
    }

    @Override protected void onResume() {
        super.onResume();
        running = true;
        schedule(0);
    }

    @Override protected void onPause() {
        running = false;
        schedule(0);
        reset();
        if (saved != null && handle != 0) {
            byte[] bytes = snapshot(handle);
            FileOutputStream stream = null;
            try {
                stream = saved.startWrite();
                stream.write(bytes);
                saved.finishWrite(stream);
            } catch (IOException e) {
                saved.failWrite(stream);
                Log.w("FCMCPUx", "Cannot save scene", e);
            }
        }
        super.onPause();
    }

    @Override protected void onDestroy() {
        destroy(handle);
        handle = 0;
        super.onDestroy();
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {}
    @Override public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
        reset();
        ready = w == width && h == height;
        schedule(0);
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        ready = false;
        reset();
        schedule(0);
    }
    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (!focus) reset();
    }

    @Override public void doFrame(long now) {
        if (!running || !ready || handle == 0) return;
        boolean edge = contacts.pending();
        int wait = draw(handle, panel.getHolder().getSurface(), width, height, now, contacts.sample(), edge);
        if (wait < 0) { Log.e("FCMCPUx", "Invalid scene or region overflow"); finish(); return; }
        // Allow a refresh interval for the next callback. Touch wakes an idle scene.
        schedule(finger < 0 && !contacts.pending() ? Math.max(0, wait - 17) : 0);
    }

    private boolean touch(View view, MotionEvent event) {
        if (!running || !ready) return true;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_CANCEL) { cancelGesture(); return true; }
        if (action == MotionEvent.ACTION_DOWN) {
            if (finger >= 0) cancelGesture();
            finger = event.getPointerId(0);
        }
        if (finger < 0) return true;
        int i = event.findPointerIndex(finger);
        if (i < 0) return true;
        int x = Math.max(0, Math.min(width-1, (int)(event.getX(i)*width/view.getWidth())));
        int y = Math.max(0, Math.min(height-1, (int)(event.getY(i)*height/view.getHeight())));
        if (action == MotionEvent.ACTION_UP ||
                (action == MotionEvent.ACTION_POINTER_UP && event.getActionIndex() == i)) {
            if (android.os.Build.VERSION.SDK_INT >= 33 && (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0) {
                cancelGesture();
                return true;
            }
            finger = -1;
        }
        contacts.set(x, y, finger >= 0);
        if (action == MotionEvent.ACTION_DOWN) schedule(0);
        return true;
    }
}
