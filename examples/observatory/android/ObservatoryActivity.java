package com.flynncomm.fcmcpux.observatory;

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
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.ArrayDeque;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;

/** Local native rendering plus a one-frame-at-a-time, loopback-only Studio link. */
public final class ObservatoryActivity extends Activity implements
        SurfaceHolder.Callback, Choreographer.FrameCallback {
    static { System.loadLibrary("fcmcpux"); }
    private static native long create();
    private static native void destroy(long handle);
    private static native int draw(long handle, Surface surface, float seconds, int touch, int utc, int failed);
    private static native boolean update(long handle, int utc, byte[] packet);
    private static native boolean receive(long handle, Surface surface, byte[] data, int size, boolean first);

    private static final int W = 1200, H = 540;
    private SurfaceView panel;
    private long handle, last, activeUntil;
    private boolean running, ready, connect;
    private Link link;
    private int touch, finger = -1;
    private final ArrayDeque<Integer> edges = new ArrayDeque<>();
    private final WeatherFeeds weather = new WeatherFeeds();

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
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(0xff030b18);
        panel = new SurfaceView(this);
        root.addView(panel);
        root.addOnLayoutChangeListener((view,l,t,r,b,ol,ot,or,ob) -> {
            if (r-l == or-ol && b-t == ob-ot) return;
            float scale = Math.min((r-l)/(float)W, (b-t)/(float)H);
            panel.setLayoutParams(new FrameLayout.LayoutParams(Math.round(W*scale),
                    Math.round(H*scale), Gravity.CENTER));
        });
        panel.getHolder().setFormat(PixelFormat.RGB_565);
        panel.getHolder().setFixedSize(W, H);
        panel.getHolder().addCallback(this);
        panel.setOnTouchListener(this::onTouch);
        setContentView(root);
        connect = state == null && getIntent().getBooleanExtra("studio", false);
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        connect = intent.getBooleanExtra("studio", false);
        if (connect) { stopLink(); schedule(); }
    }

    @SuppressWarnings("deprecation")
    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
                View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }

    private void schedule() {
        Choreographer clock = Choreographer.getInstance();
        clock.removeFrameCallback(this);
        if (!ready || !running || link != null) return;
        if (connect) {
            connect = false;
            link = new Link();
            link.start();
        } else clock.postFrameCallback(this);
    }

    private void stopLink() {
        if (link != null) link.cancel();
        link = null;
        last = touch = 0;
        finger = -1;
        edges.clear();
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
        weather.close();
        destroy(handle);
        handle = 0;
        super.onDestroy();
    }
    @Override public void surfaceCreated(SurfaceHolder h) {}
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int height) {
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
        // Weather is static between gestures and updates. Keep input responsive
        // without repainting an idle map at the display refresh rate.
        if (last==0 || finger>=0 || !edges.isEmpty()) activeUntil = now+750000000L;
        boolean idle = now>activeUntil && weather.ready.isEmpty();
        if (last == 0 || now-last >= (idle ? 500000000L : 15000000L)) {
            float dt = last == 0 ? 0 : (now-last)*1e-9f;
            last = now;
            int utc = (int)(System.currentTimeMillis()/60000L);
            int request = draw(handle, panel.getHolder().getSurface(), dt, sample(), utc, weather.failed);
            if (request != 0) {
                weather.request(request);
                WeatherFeeds.Result result;
                while ((result = weather.ready.poll()) != null) {
                    weather.complete(result.kind, update(handle, utc, result.packet));
                }
            } else activeUntil = now+750000000L;
        }
        schedule();
    }

    // Retain short taps even when down and up arrive between two USB frames.
    private int sample() { return edges.isEmpty() ? touch : edges.removeFirst(); }
    private boolean onTouch(View view, MotionEvent e) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_CANCEL) {
            finger = -1;
            touch &= 0x7fffffff;
            edges.clear();
            return true;
        }
        if (action == MotionEvent.ACTION_DOWN) finger = e.getPointerId(0);
        int i = e.findPointerIndex(finger);
        if (i < 0) return true;
        int x = Math.max(0, Math.min(W-1, (int)(e.getX(i)*W/view.getWidth())));
        int y = Math.max(0, Math.min(H-1, (int)(e.getY(i)*H/view.getHeight())));
        if (action == MotionEvent.ACTION_DOWN && x >= 950 && x < 1160 && y >= 473) {
            connect = link == null;
            stopLink();
            schedule();
            return true;
        }
        if (action == MotionEvent.ACTION_UP ||
                (action == MotionEvent.ACTION_POINTER_UP && i == e.getActionIndex())) finger = -1;
        int next = (finger < 0 ? 0 : 0x80000000) | (x<<16) | y;
        if ((next ^ touch) < 0) {
            if (edges.size() >= 16) edges.clear();
            edges.add(next);
        }
        touch = next;
        return true;
    }

    private final class Link extends Thread {
        private final Socket socket = new Socket();
        private final byte[] data = new byte[W*H*2 + 203];
        private boolean first = true;
        void cancel() {
            interrupt();
            try { socket.close(); } catch (IOException ignored) {}
        }
        @Override public void run() {
            try {
                socket.connect(new InetSocketAddress("127.0.0.1", 47683), 2200);
                socket.setSoTimeout(4000);
                socket.setTcpNoDelay(true);
                DataInputStream in = new DataInputStream(socket.getInputStream());
                DataOutputStream out = new DataOutputStream(socket.getOutputStream());
                while (!isInterrupted()) {
                    if (in.readInt() != 0x46435331) break; // FCS1
                    int size = in.readInt();
                    if (size < 203 || size > data.length) break;
                    in.readFully(data, 0, size);
                    FutureTask<Integer> show = new FutureTask<>(() -> {
                        if (link != this || !running || !ready ||
                                !receive(handle, panel.getHolder().getSurface(), data, size, first)) return null;
                        first = false;
                        return sample();
                    });
                    runOnUiThread(show);
                    Integer ack = show.get();
                    if (ack == null) break;
                    out.writeInt(ack);
                }
            } catch (IOException | InterruptedException | ExecutionException ended) {
                // Closing the socket interrupts either blocking I/O operation.
            } finally {
                try { socket.close(); } catch (IOException ignored) {}
                runOnUiThread(() -> {
                    if (link != this) return;
                    stopLink();
                    schedule();
                    Toast.makeText(ObservatoryActivity.this,
                            first ? "Start fcm dev with this device on USB" : "Back to native rendering",
                            Toast.LENGTH_SHORT).show();
                });
            }
        }
    }
}
