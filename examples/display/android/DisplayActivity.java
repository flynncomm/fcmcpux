package com.flynncomm.fcmcpux.display;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Bundle;
import android.text.method.DigitsKeyListener;
import android.view.Choreographer;
import android.view.DisplayCutout;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.net.InetAddress;
import java.util.Locale;

/** Landscape test panel. All renderer calls and window ownership stay on the UI thread. */
@SuppressWarnings("deprecation")
public final class DisplayActivity extends Activity implements SurfaceHolder.Callback, Choreographer.FrameCallback {
    static { System.loadLibrary("fcmcpux"); }
    private static native long createPanel();
    private static native void destroyPanel(long panel);
    private static native boolean demo(long panel, int mode, int x, int y, boolean pressed);
    static native int recordLength(byte[] data, boolean monitor);
    private static native boolean showcase();
    private static native long newWorld();
    private static native void endWorld(long world);
    private static native void advance(long panel, long world, double delta);
    private static native void interact(long world, int x, int y, boolean down, boolean flip);
    private static native boolean receive(long panel, byte[] data, int length, int x, int y, boolean pressed);
    private static native boolean present(long panel, Surface surface);

    private static final int WIDTH = 800, HEIGHT = 480;
    private static final String[] HINTS = {
        "Drag to tune the wave", "Drag to move the peak", "RGB332 color bars · 2× scale",
        "Drag to move the crosshair"
    };

    private long panel;
    private SurfaceView display;
    private TextView hint, position, source, connection;
    private Button[] modes, exhibits;
    private int mode, x = WIDTH / 2, y = HEIGHT / 2, pointer = -1;
    private boolean ready, live;
    private String transport;
    private DisplayLink link;
    private boolean gallery, resumed, pendingTap;
    private long world, lastTick;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        panel = createPanel();
        if (panel == 0) {
            Toast.makeText(this, "No memory for the display", Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        if (state != null) {
            mode = state.getInt("mode");
            x = state.getInt("x");
            y = state.getInt("y");
        }
        setContentView(R.layout.console);
        layoutConsole();
        hint = findViewById(R.id.hint);
        position = findViewById(R.id.position);
        source = findViewById(R.id.source);
        connection = findViewById(R.id.connection);
        modes = new Button[]{findViewById(R.id.local), findViewById(R.id.remote),
                             findViewById(R.id.capture), findViewById(R.id.overlay)};
        exhibits = new Button[]{findViewById(R.id.physics), findViewById(R.id.btop),
                                findViewById(R.id.freedoom), findViewById(R.id.tools)};
        gallery = showcase() && (state == null || state.getBoolean("gallery", true));
        exhibits[0].setOnClickListener(v -> select(mode));
        exhibits[1].setOnClickListener(v -> connect(null, DisplayLink.BTOP));
        exhibits[2].setOnClickListener(v -> connect(null, DisplayLink.FREEDOOM));
        exhibits[3].setOnClickListener(v -> switchPage(false));
        findViewById(R.id.back).setOnClickListener(v -> switchPage(true));
        findViewById(R.id.flip).setOnClickListener(v -> {
            if (world != 0) interact(world, 0, 0, false, true);
        });
        findViewById(R.id.reset).setOnClickListener(v -> resetWorld());
        for (int i = 0; i < modes.length; ++i) {
            int choice = i;
            modes[i].setOnClickListener(v -> select(choice));
        }
        findViewById(R.id.usb).setOnClickListener(v -> connect(null, DisplayLink.DISPLAY));
        findViewById(R.id.wifi).setOnClickListener(v -> askHost());
        findViewById(R.id.disconnect).setOnClickListener(v -> disconnect());
        display = findViewById(R.id.display);
        display.getHolder().setFixedSize(WIDTH, HEIGHT);
        display.getHolder().setFormat(PixelFormat.RGB_565);
        display.getHolder().addCallback(this);
        display.setOnTouchListener(this::touch);
        if (gallery) resetWorld();
        else select(mode);
    }

    private int dp(int n) {
        return Math.round(n * getResources().getDisplayMetrics().density);
    }

    private void layoutConsole() {
        View console = findViewById(R.id.console);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams params = getWindow().getAttributes();
            params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(params);
            console.setOnApplyWindowInsetsListener((view, insets) -> {
                DisplayCutout cutout = insets.getDisplayCutout();
                view.setBackgroundColor(cutout != null && cutout.getSafeInsetRight() > 0
                                        ? 0xff111d28 : 0xff0b1119);
                view.setPadding(cutout == null ? 0 : cutout.getSafeInsetLeft(), 0,
                                cutout == null ? 0 : cutout.getSafeInsetRight(), 0);
                return insets;
            });
        }
        // Android scales the fixed-size native surface. Preserve its aspect ratio
        // and use only the visible surface, excluding the margins, for input.
        View workspace = findViewById(R.id.workspace), monitor = findViewById(R.id.monitor);
        workspace.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int available = Math.max(1, r - l - dp(24));
            int height = Math.max(1, b - t - dp(60));
            int width = Math.min(available, height * WIDTH / HEIGHT);
            ViewGroup.LayoutParams size = monitor.getLayoutParams();
            size.width = width;
            size.height = width * HEIGHT / WIDTH + dp(36);
            monitor.setLayoutParams(size);
        });
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
    }

    private void controls(int selected) {
        boolean offline = link == null;
        for (int i = 0; i < modes.length; ++i) {
            modes[i].setVisibility(gallery ? View.GONE : View.VISIBLE);
            modes[i].setSelected(i == selected);
            modes[i].setEnabled(offline);
            exhibits[i].setVisibility(gallery ? View.VISIBLE : View.GONE);
            exhibits[i].setSelected(i == (offline ? 0 : link.kind));
            exhibits[i].setEnabled(offline);
        }
        boolean back = !gallery && showcase();
        findViewById(R.id.brand).setVisibility(back ? View.GONE : View.VISIBLE);
        findViewById(R.id.back).setVisibility(back ? View.VISIBLE : View.GONE);
        findViewById(R.id.back).setEnabled(offline);
        source.setText(offline ? "ON-DEVICE DEMO" : transport + (live ? "  /  LIVE" : "  /  CONNECTING"));
        source.setTextColor(live ? 0xff62e8c5 : 0xff99acbb);
        connection.setText(offline ? "CONNECT TO HOST" : "HOST CONNECTION");
        findViewById(R.id.actions).setVisibility(gallery && offline ? View.VISIBLE : View.GONE);
        findViewById(R.id.links).setVisibility(!gallery && offline ? View.VISIBLE : View.GONE);
        findViewById(R.id.disconnect).setVisibility(offline ? View.GONE : View.VISIBLE);
        hint.setText(offline ? HINTS[mode] : live ? "Touch to send input to the host" : "Waiting for a frame…");
        if (gallery) {
            if (offline) {
                source.setText("SHOWCASE");
                connection.setText("GRAVITY LAB");
                hint.setText("Tap to add · Drag to throw");
            } else if (live) {
                hint.setText(link.kind == DisplayLink.BTOP ? "Hold to freeze · Release to resume"
                                                           : "Drag to steer + fire · Tap side keys");
            }
        }
        display.setContentDescription(hint.getText());
    }

    private void switchPage(boolean show) {
        gallery = show;
        if (gallery && world == 0) resetWorld();
        else select(mode);
    }

    private void resetWorld() {
        if (world != 0) endWorld(world);
        world = newWorld();
        if (world == 0) {
            gallery = false;
            Toast.makeText(this, "Cannot start Box2D", Toast.LENGTH_LONG).show();
        }
        x = WIDTH / 2;
        y = HEIGHT / 2;
        select(mode);
    }

    private boolean playing() {
        return gallery && world != 0 && link == null;
    }

    private void schedule() {
        Choreographer clock = Choreographer.getInstance();
        clock.removeFrameCallback(this);
        lastTick = 0;
        if (resumed && ready && playing()) clock.postFrameCallback(this);
    }

    @Override public void doFrame(long time) {
        if (!resumed || !ready || !playing()) return;
        if (lastTick == 0 || time - lastTick >= 15000000L) {
            advance(panel, world, lastTick == 0 ? 0 : (time - lastTick) * 1e-9);
            lastTick = time;
            if (!postFrame()) {
                hint.setText("Cannot display the surface");
                return;
            }
        }
        Choreographer.getInstance().postFrameCallback(this);
    }

    private void select(int choice) {
        mode = choice;
        pointer = -1;
        pendingTap = false;
        if (world != 0) interact(world, 0, 0, false, false);
        controls(mode);
        if (playing()) advance(panel, world, 0);
        refresh();
        schedule();
    }

    private void refresh() {
        position.setText(String.format(Locale.ROOT, "X %03d   Y %03d", x, y));
        position.setTextColor(pointer == -1 ? 0xff62e8c5 : 0xffffbd54);
        if (playing()) {
            interact(world, x, y, pointer != -1, false);
        } else if (link != null && live && link.kind == DisplayLink.BTOP) {
            hint.setText(pointer == -1 ? "Hold to freeze · Release to resume" : "Frozen · Release to resume");
        } else if (link == null && (!demo(panel, mode, x, y, pointer != -1) || (ready && !postFrame())))
            hint.setText("Cannot draw the frame");
    }

    private boolean postFrame() {
        return ready && present(panel, display.getHolder().getSurface());
    }

    private boolean touch(View v, MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            pointer = event.getPointerId(0);
            pendingTap = link != null && live && link.kind == DisplayLink.FREEDOOM;
        }
        if (pointer == -1) return true;
        int index = event.findPointerIndex(pointer);
        if (action == MotionEvent.ACTION_CANCEL || index < 0) {
            pointer = -1;
            pendingTap = false;
        } else {
            x = Math.min(WIDTH - 1, Math.max(0, (int)(event.getX(index) * WIDTH / v.getWidth())));
            y = Math.min(HEIGHT - 1, Math.max(0, (int)(event.getY(index) * HEIGHT / v.getHeight())));
            if (action == MotionEvent.ACTION_UP ||
                (action == MotionEvent.ACTION_POINTER_UP && event.getActionIndex() == index)) pointer = -1;
        }
        refresh();
        return true;
    }

    private void askHost() {
        EditText ip = new EditText(this);
        ip.setHint("192.168.1.10");
        ip.setSingleLine();
        ip.setKeyListener(DigitsKeyListener.getInstance("0123456789."));
        ip.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        FrameLayout field = new FrameLayout(this);
        field.setPadding(dp(24), dp(8), dp(24), 0);
        field.addView(ip);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("Wi-Fi host")
            .setMessage("Enter the host’s private IPv4 address. Use a trusted network. Frames and touch data are unencrypted.")
            .setView(field).setNegativeButton("Cancel", null)
            .setPositiveButton("Connect", null).create();
        dialog.show();
        Button submit = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        submit.setOnClickListener(v -> {
            InetAddress host = DisplayLink.lanAddress(ip.getText().toString());
            if (host == null) {
                ip.setError("Enter a private IPv4 address");
                return;
            }
            dialog.dismiss();
            connect(host, DisplayLink.DISPLAY);
        });
        ip.setOnEditorActionListener((view, action, event) -> {
            if (action != EditorInfo.IME_ACTION_GO) return false;
            return submit.performClick();
        });
    }

    private void connect(InetAddress host, int kind) {
        if (!ready || link != null) return;
        pointer = -1;
        x = WIDTH / 2;
        y = HEIGHT / 2;
        transport = host == null ? "USB" : "WI-FI";
        link = new DisplayLink(this, host, kind);
        schedule();
        controls(-1);
        refresh();
        link.start();
    }

    boolean showFrame(DisplayLink sender, byte[] data, int length) {
        if (link != sender || !ready) return false;
        int incoming = data[3];
        // Preserve a quick key tap between game frames. The standard display
        // link still returns only the current state, as required by protocol 1.
        boolean down = pendingTap || (pointer != -1 && (live || sender.kind != DisplayLink.BTOP));
        if (!receive(panel, data, length, x, y, down) || !postFrame()) return false;
        pendingTap = false;
        if (!live || (!gallery && !modes[incoming].isSelected())) {
            live = true;
            controls(incoming);
        }
        return true;
    }

    void ended(DisplayLink sender, String message) {
        if (link != sender) return;
        boolean unavailable = gallery && !live;
        disconnect();
        if (unavailable) {
            boolean monitor = sender.kind == DisplayLink.BTOP;
            new AlertDialog.Builder(this).setTitle(monitor ? "btop++ over USB" : "Freedoom over USB")
                .setMessage(message + ".\n\n" + (monitor
                    ? "Start the btop++ host on your Mac to see live CPU and memory graphs."
                    : "Start the Freedoom host on your Mac with a local Freedoom IWAD.")
                    + "\n\nSee Android Showcase in the display guide, then tap the demo again.")
                .setPositiveButton("OK", null).show();
            return;
        }
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show();
    }

    private void disconnect() {
        if (link == null) return;
        link.cancel();
        link = null;
        live = false;
        select(mode);
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {}

    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        ready = true;
        if (!postFrame()) hint.setText("Cannot display the surface");
        schedule();
    }

    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        ready = false;
        disconnect();
        schedule();
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        schedule();
    }

    @Override protected void onPause() {
        resumed = false;
        schedule();
        disconnect();
        if (pointer != -1) select(mode);
        super.onPause();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putInt("mode", mode);
        state.putBoolean("gallery", gallery);
        state.putInt("x", x);
        state.putInt("y", y);
    }

    @Override protected void onDestroy() {
        disconnect();
        if (world != 0) endWorld(world);
        world = 0;
        destroyPanel(panel);
        panel = 0;
        super.onDestroy();
    }
}
