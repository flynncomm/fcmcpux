package com.flynncomm.fcmcpux.studio;

import android.app.Activity;
import android.content.Intent;
import android.graphics.PixelFormat;
import android.os.Bundle;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.Toast;

/** Local native rendering plus a one-frame-at-a-time, loopback-only Studio link. */
public final class StudioActivity extends Activity implements
        SurfaceHolder.Callback, Choreographer.FrameCallback {
    static { System.loadLibrary("fcmcpux"); }
    private static native boolean usbButton();
    private static native long create();
    private static native void destroy(long handle);
    private static native void invalidate(long handle);
    private static native boolean draw(long handle, Surface surface, float seconds, int touch);
    private static native boolean receive(long handle, Surface surface, byte[] data, int size, boolean first);

    private static final int W = 1200, H = 540;
    private final Contacts contacts = new Contacts();
    private FrameLayout root;
    private SurfaceView panel;
    private long handle, last;
    private boolean running, ready, connect;
    private Link link;
    private int finger = -1;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        handle = create();
        if (handle == 0) { finish(); return; }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (android.os.Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams params = getWindow().getAttributes();
            params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(params);
        }
        root = new FrameLayout(this);
        root.setBackgroundColor(0xff030b18);
        panel = new SurfaceView(this);
        root.addView(panel);
        root.addOnLayoutChangeListener((view,l,t,r,b,ol,ot,or,ob) -> {
            if (r-l != or-ol || b-t != ob-ot) layoutPanel();
        });
        panel.getHolder().setFormat(PixelFormat.RGB_565);
        panel.getHolder().setFixedSize(W, H);
        panel.getHolder().addCallback(this);
        panel.setOnTouchListener(this::onTouch);
        setContentView(root);
        connect = state == null && getIntent().getBooleanExtra("studio", false);
    }

    private void layoutPanel() {
        int w = root.getWidth(), h = root.getHeight();
        if (w <= 0 || h <= 0 || handle == 0) return;
        float scale = Math.min(w/(float)W, h/(float)H);
        panel.setLayoutParams(new FrameLayout.LayoutParams(Math.round(W*scale), Math.round(H*scale), Gravity.CENTER));
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        connect = intent.getBooleanExtra("studio", false);
        if (connect || link != null) { stopLink(); schedule(); }
    }

    @SuppressWarnings("deprecation")
    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (!focus) cancelGesture();
        if (focus) getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
                View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }

    private void schedule() {
        schedule(0);
    }

    private void schedule(long delayMillis) {
        Choreographer clock = Choreographer.getInstance();
        clock.removeFrameCallback(this);
        if (!ready || !running || link != null) return;
        if (connect) {
            connect = false;
            link = new Link();
            link.start();
        } else clock.postFrameCallbackDelayed(this, delayMillis);
    }

    private void stopLink() {
        if (link != null) {
            link.cancel();
            link = null;
        }
        last = 0;
        finger = -1;
        contacts.clear();
        invalidate(handle);
    }

    @Override protected void onResume() {
        super.onResume();
        running = true;
        schedule();
    }
    @Override protected void onPause() {
        running = false;
        stopLink();
        schedule();
        super.onPause();
    }
    @Override protected void onDestroy() {
        destroy(handle);
        handle = 0;
        super.onDestroy();
    }
    @Override public void surfaceCreated(SurfaceHolder h) {}
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int height) {
        cancelGesture();
        invalidate(handle);
        last = 0;
        ready = w == W && height == H;
        schedule();
    }
    @Override public void surfaceDestroyed(SurfaceHolder h) {
        ready = false;
        stopLink();
        schedule();
    }

    @Override public void doFrame(long now) {
        if (!running || !ready || link != null) return;
        if (last != 0 && now-last < 15_000_000L) { schedule(); return; }
        float dt = last == 0 ? 0 : (now-last)*1e-9f;
        last = now;
        boolean reused = draw(handle, panel.getHolder().getSurface(), dt, contacts.sample());
        schedule(reused && finger < 0 && !contacts.pending() ? 500 : 0);
    }

    private void cancelGesture() {
        finger = -1;
        contacts.cancel();
    }

    private boolean onTouch(View view, MotionEvent e) {
        if (!ready) return true;
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_CANCEL) {
            cancelGesture();
            return true;
        }
        if (action == MotionEvent.ACTION_DOWN) {
            if (finger >= 0) cancelGesture();
            finger = e.getPointerId(0);
        }
        if (finger < 0) return true;
        int i = e.findPointerIndex(finger);
        if (i < 0) return true;
        int x = Math.max(0, Math.min(W-1, (int)(e.getX(i)*W/view.getWidth())));
        int y = Math.max(0, Math.min(H-1, (int)(e.getY(i)*H/view.getHeight())));
        if (usbButton() && action == MotionEvent.ACTION_DOWN && x >= 950 && x < 1160 && y >= 473) {
            connect = link == null;
            stopLink();
            schedule();
            return true;
        }
        if (action == MotionEvent.ACTION_UP ||
                (action == MotionEvent.ACTION_POINTER_UP && i == e.getActionIndex())) {
            if (android.os.Build.VERSION.SDK_INT >= 33 && (e.getFlags() & MotionEvent.FLAG_CANCELED) != 0) {
                cancelGesture();
                return true;
            }
            finger = -1;
        }
        contacts.set(x,y,finger >= 0);
        if (action == MotionEvent.ACTION_DOWN) schedule(); // Interrupt a delayed frame.
        return true;
    }

    private final class Link extends StudioLink {
        Link() { super(StudioActivity.this); }

        @Override protected Integer show(byte[] data, int size, boolean first) {
            if (link != this || !running || !ready ||
                    !receive(handle, panel.getHolder().getSurface(), data, size, first)) return null;
            return contacts.sample();
        }

        @Override protected void disconnected(boolean first) {
            if (link != this) return;
            stopLink();
            schedule();
            Toast.makeText(StudioActivity.this,
                    first ? "Start fcm dev with this device on USB" : "Back to native rendering",
                    Toast.LENGTH_SHORT).show();
        }
    }
}
