package com.flynncomm.fcmcpux.observatory;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.Dialog;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.graphics.PixelFormat;
import android.net.Uri;
import android.os.Bundle;
import android.os.PowerManager;
import android.os.SystemClock;
import android.text.InputFilter;
import android.text.InputType;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.view.Choreographer;
import android.view.Display;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.ArrayAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.Toast;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import org.json.JSONException;

/** Local native rendering plus a one-frame-at-a-time, loopback-only Studio link. */
public final class ObservatoryActivity extends Activity implements
        SurfaceHolder.Callback, Choreographer.FrameCallback {
    static { System.loadLibrary("fcmcpux"); }
    private static native int options();
    private static native long create();
    private static native void destroy(long handle);
    private static native void invalidate(long handle);
    private static native boolean resize(long handle, int width, int height);
    private static native boolean restore(long handle, double[] values);
    private static native double[] snapshot(long handle);
    private static native long draw(long handle, Surface surface, float seconds, int touch,
                                    int utc, int second, int failed, int launchRetry, boolean launchLimited,
                                    boolean paced, boolean reduceMotion, int shift);
    private static native boolean update(long handle, int utc, byte[] packet);
    private static native void place(long handle, int ticket, double lat, double lon);
    private static native String[] videos(long handle);
    private static native boolean receive(long handle, Surface surface, byte[] data, int size, boolean first);

    private static final int W = 1200, H = 540, REUSED = 1 << 24, WEBCAST = 1 << 25;
    // Keep gestures and Studio packets in logical units even on a 2x surface.
    private static final int OPTIONS = options(), SCALE = (OPTIONS & 4) != 0 ? 2 : 1;
    private static final boolean PACE_FRAMES = (OPTIONS & 8) != 0;
    private static final boolean RELEASE = (OPTIONS & 16) != 0;
    private FrameLayout root;
    private Viewport viewport;
    private SharedPreferences preferences;
    private double[] saved;
    private int cutLeft, cutRight, cutY, quality;
    private final BroadcastReceiver powerChanges = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (running && quality == Viewport.AUTO) layoutPanel();
        }
    };
    private SurfaceView panel;
    private long handle;
    private final FrameClock frames = new FrameClock();
    private boolean running, ready, connect;
    private Link link;
    private int finger = -1;
    private final Contacts contacts = new Contacts();
    private final WeatherFeeds weather = (OPTIONS & 1) != 0
            ? new WeatherFeeds(() -> runOnUiThread(this::schedule)) : null;
    private final boolean usbButton = (OPTIONS & 2) != 0;
    private Dialog picker;
    private long nextSearch;
    private boolean searching;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (weather != null) weather.cache = getFilesDir().toPath();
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
        if (RELEASE) {
            loadPreferences();
            if (android.os.Build.VERSION.SDK_INT >= 28) {
                root.setOnApplyWindowInsetsListener((v, insets) -> {
                    DisplayCutout cut = insets.getDisplayCutout();
                    cutLeft = cut == null ? 0 : cut.getSafeInsetLeft();
                    cutRight = cut == null ? 0 : cut.getSafeInsetRight();
                    cutY = cut == null ? 0 : Math.max(cut.getSafeInsetTop(), cut.getSafeInsetBottom());
                    layoutPanel();
                    return insets;
                });
            }
        }
        root.addOnLayoutChangeListener((view,l,t,r,b,ol,ot,or,ob) -> {
            if (r-l != or-ol || b-t != ob-ot) layoutPanel();
        });
        panel.getHolder().setFormat(PixelFormat.RGB_565);
        if (!RELEASE) panel.getHolder().setFixedSize(W*SCALE, H*SCALE);
        panel.getHolder().addCallback(this);
        panel.setOnTouchListener(this::onTouch);
        setContentView(root);
        connect = !RELEASE && state == null && getIntent().getBooleanExtra("studio", false);
        updateRefreshPreference();
    }

    private void loadPreferences() {
        preferences = getSharedPreferences("observatory", MODE_PRIVATE);
        Map<String, ?> entries = preferences.getAll();
        Object choice = entries.get("quality"), view = entries.get("view");
        quality = choice instanceof Integer ? (Integer)choice : Viewport.AUTO;
        if (quality < Viewport.AUTO || quality > Viewport.ECONOMY) quality = Viewport.AUTO;
        if (view == null) return;
        String state = view instanceof String ? (String)view : "";
        if (state.length() <= 2048) {
            try {
                String[] fields = state.split(",", -1);
                double[] values = new double[fields.length];
                for (int i=0; i<fields.length; ++i) values[i] = Double.parseDouble(fields[i]);
                if (restore(handle, values)) {
                    saved = values;
                    return;
                }
            } catch (NumberFormatException invalid) {
                // Do not log preference contents, even if damaged.
            }
        }
        preferences.edit().remove("view").apply();
    }

    private void savePreferences() {
        double[] values = snapshot(handle);
        if (values == null || Arrays.equals(saved, values)) return;
        StringBuilder text = new StringBuilder();
        for (double value : values) {
            if (text.length() != 0) text.append(',');
            text.append(value);
        }
        preferences.edit().putString("view", text.toString()).apply();
        saved = values;
    }

    private void layoutPanel() {
        int w = root.getWidth(), h = root.getHeight();
        if (w <= 0 || h <= 0 || handle == 0) return;
        if (!RELEASE) {
            float scale = Math.min(w/(float)W, h/(float)H);
            panel.setLayoutParams(new FrameLayout.LayoutParams(Math.round(W*scale),
                    Math.round(H*scale), Gravity.CENTER));
            return;
        }
        boolean constrained = getSystemService(ActivityManager.class).isLowRamDevice()
                || getSystemService(PowerManager.class).isPowerSaveMode();
        Viewport next = new Viewport(w, h, cutLeft, cutRight, cutY, quality, constrained);
        boolean replace = viewport == null || viewport.bufferWidth != next.bufferWidth
                || viewport.bufferHeight != next.bufferHeight;
        if (!replace && viewport.width == next.width && viewport.height == next.height
                && viewport.shift == next.shift) return;
        finger = -1;
        contacts.clear();
        invalidate(handle);
        viewport = next;
        if (replace) {
            ready = false;
            panel.getHolder().setFixedSize(next.bufferWidth, next.bufferHeight);
        }
        panel.setLayoutParams(new FrameLayout.LayoutParams(next.width, next.height, Gravity.CENTER));
        schedule();
    }

    private void displayOptions() {
        if (picker != null || viewport == null) return;
        String title = "Render size · " + viewport.bufferWidth + " × " + viewport.bufferHeight;
        String[] choices = {"Automatic", "High detail (up to 1440p)", "Save power (up to 720p)"};
        showPicker(new AlertDialog.Builder(this).setTitle(title)
                .setSingleChoiceItems(choices, quality, (dialog, index) -> {
                    quality = index;
                    preferences.edit().putInt("quality", quality).apply();
                    dialog.dismiss();
                    layoutPanel();
                }).setNegativeButton("Cancel", null).create(), 0);
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        connect = !RELEASE && intent.getBooleanExtra("studio", false);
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

    private void updateRefreshPreference() {
        if (!PACE_FRAMES) return;
        // Request two refreshes per frame locally. Android can choose
        // another rate; Studio controls its own presentation cadence.
        WindowManager.LayoutParams params = getWindow().getAttributes();
        params.preferredRefreshRate = link == null ? 60 : 0;
        getWindow().setAttributes(params);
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
            updateRefreshPreference();
            link.start();
        } else clock.postFrameCallbackDelayed(this, delayMillis);
    }

    private void stopLink() {
        if (picker != null) picker.dismiss();
        if (link != null) {
            link.cancel();
            link = null;
            updateRefreshPreference();
        }
        frames.reset();
        finger = -1;
        contacts.clear();
        invalidate(handle);
    }

    @Override protected void onResume() {
        super.onResume();
        running = true;
        if (RELEASE && handle != 0) {
            registerReceiver(powerChanges, new IntentFilter(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED));
            layoutPanel();
        }
        schedule();
    }
    @Override protected void onPause() {
        running = false;
        if (RELEASE && handle != 0) {
            unregisterReceiver(powerChanges);
            savePreferences();
        }
        stopLink();
        schedule();
        super.onPause();
    }
    @Override protected void onDestroy() {
        if (weather != null) weather.close();
        destroy(handle);
        handle = 0;
        super.onDestroy();
    }
    @Override public void surfaceCreated(SurfaceHolder h) {}
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int height) {
        cancelGesture();
        invalidate(handle);
        frames.reset();
        if (RELEASE) {
            ready = viewport != null && viewport.bufferWidth == w && viewport.bufferHeight == height;
            if (ready && !resize(handle, w, height)) {
                ready = false;
                if (height > 720) {
                    quality = Viewport.ECONOMY;
                    layoutPanel();
                } else {
                    Toast.makeText(this, "Cannot allocate display buffer", Toast.LENGTH_LONG).show();
                    finish();
                }
            }
        } else ready = w == W*SCALE && height == H*SCALE;
        schedule();
    }
    @Override public void surfaceDestroyed(SurfaceHolder h) {
        ready = false;
        stopLink();
        schedule();
    }

    private float refreshRate() {
        Display display = panel.getDisplay();
        return display == null ? 60 : display.getRefreshRate();
    }

    @Override public void doFrame(long now) {
        if (!running || !ready || link != null) return;
        boolean touching = finger >= 0 || contacts.pending();
        boolean paced = PACE_FRAMES && frames.paced(now, touching);
        if (!frames.due(now) || (paced && !frames.onBeat(now, refreshRate()))) {
            schedule();
            return;
        }
        float dt = frames.advance(now, touching);
        long wall = System.currentTimeMillis()/1000L;
        int utc = 0, failed = 0;
        if (weather != null) {
            utc = (int)(wall/60);
            WeatherFeeds.Result result;
            while ((result = weather.ready.poll()) != null)
                weather.complete(result, update(handle, utc, result.packet));
            failed = weather.failed;
        }
        int touch = contacts.sample();
        long status = draw(handle, panel.getHolder().getSurface(), dt, touch,
                           utc, (int)(wall%60), failed, weather==null ? 0 : weather.launchRetry(SystemClock.elapsedRealtime()),
                           weather!=null && weather.launchLimited, paced, !ValueAnimator.areAnimatorsEnabled(),
                           RELEASE ? viewport.shift : 0);
        if (RELEASE && touching && touch >= 0) savePreferences();
        int request = (int)status & ~(REUSED | WEBCAST);
        if (weather != null && request != 0) weather.request(request);
        int ticket = (int)(status >>> 32);
        if (ticket != 0) address(ticket);
        if ((status & WEBCAST) != 0) webcast();
        boolean reused = (status & REUSED) != 0;
        long delay = frames.delayMillis(reused);
        if (reused && !touching && (request & (WeatherFeeds.ORBIT_MASK | 1<<WeatherFeeds.LAUNCHES |
                                                1<<WeatherFeeds.DSN | 1<<WeatherFeeds.FLEET)) != 0)
            delay = FrameClock.untilSecond(wall, System.currentTimeMillis());
        schedule(delay);
    }

    private void webcast() {
        String[] pairs = videos(handle);
        if (picker != null || pairs == null || pairs.length == 0) return;
        cancelGesture();
        CharSequence[] labels = new CharSequence[pairs.length/2];
        for (int i=0; i<labels.length; ++i) {
            String title = pairs[2*i].isEmpty() ? "Webcast" : pairs[2*i];
            String url = pairs[2*i+1];
            boolean youtube = MissionFeeds.youtubeId(url) != null;
            String hint = youtube ? "YouTube · Watch here" : Uri.parse(url).getHost()+" · Opens externally";
            SpannableString label = new SpannableString(title+"\n"+hint);
            label.setSpan(new RelativeSizeSpan(.8f), title.length()+1, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            label.setSpan(new ForegroundColorSpan(youtube ? 0xff75e4da : 0xffc1ccd8),
                    title.length()+1, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            labels[i] = label;
        }
        ArrayAdapter<CharSequence> rows = new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, labels);
        showPicker(new AlertDialog.Builder(this).setTitle("Mission videos")
                .setAdapter(rows, (dialog,index) -> {
                    if (picker != dialog || !running) return;
                    String url = pairs[2*index+1], id = MissionFeeds.youtubeId(url);
                    if (id == null) openVideo(url);
                    else showPicker(new YouTubeDialog(this, panel, pairs[2*index], id, () -> openVideo(url)), 0);
                }).setNegativeButton("Cancel",null).create(), 0);
    }

    private void openVideo(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)).addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (ActivityNotFoundException | SecurityException unavailable) {
            Toast.makeText(this,"No app could open this link",Toast.LENGTH_SHORT).show();
        }
    }

    private void showPicker(Dialog dialog, int ticket) {
        picker = dialog;
        dialog.setOnDismissListener(d -> {
            if (picker == d) {
                picker = null;
                if (ticket != 0) place(handle, -ticket, 0, 0);
                frames.reset();
                schedule();
            }
        });
        dialog.show();
    }

    private void choose(DialogInterface dialog, int ticket, Places match) {
        if (picker != dialog || !running) return;
        picker = null;
        dialog.dismiss();
        place(handle, ticket, match.lat, match.lon);
        frames.reset();
        schedule();
    }

    private void address(int ticket) {
        cancelGesture();
        EditText input = new EditText(this);
        input.setSingleLine();
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        input.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING |
                EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_ACTION_DONE);
        input.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        input.setFilters(new InputFilter[]{new InputFilter.LengthFilter(160)});
        input.setHint("Address, city or 34.1182, -118.3003");
        AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle("Observer location")
                .setMessage("Coordinates work offline. Search online sends your text to Photon.\n"
                        + "© OpenStreetMap contributors · openstreetmap.org/copyright")
                .setView(input).setNegativeButton("Cancel", null)
                .setNeutralButton("Use coordinates", null).setPositiveButton("Search online", null)
                .create();
        showPicker(dialog, ticket);
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> {
            Places match = Places.coordinates(input.getText().toString());
            if (match != null) choose(dialog, ticket, match);
            else input.setError("Latitude −90 to 90, longitude −180 to 180");
        });
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String query = input.getText().toString().trim();
            if (query.matches("[\\d\\s.,+−-]+") && !query.matches("\\d+")) {
                dialog.getButton(AlertDialog.BUTTON_NEUTRAL).performClick();
                return;
            }
            if (query.length()<2) { input.setError("Enter a place or address"); return; }
            if (searching || SystemClock.elapsedRealtime()<nextSearch) {
                input.setError("Please wait before another search");
                return;
            }
            searching = true;
            nextSearch = SystemClock.elapsedRealtime()+1000;
            v.setEnabled(false);
            dialog.setTitle("Searching…");
            new Thread(() -> {
                List<Places> matches = null;
                try {
                    matches = Places.search(query);
                } catch (IOException | JSONException | RuntimeException ignored) {
                    // Query URLs and provider responses must stay out of logs.
                }
                final List<Places> found = matches;
                runOnUiThread(() -> {
                    searching = false;
                    if (picker != dialog || !dialog.isShowing() || !running) return;
                    v.setEnabled(true);
                    dialog.setTitle("Observer location");
                    if (!query.equals(input.getText().toString().trim())) return;
                    if (found == null || found.isEmpty()) {
                        input.setError(found == null ? "Search unavailable. Try coordinates."
                                : "No matches. Add a city or country.");
                        return;
                    }
                    picker = null;
                    dialog.dismiss();
                    // Let long addresses wrap and keep the coordinates visible.
                    ArrayAdapter<Places> rows = new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, found);
                    showPicker(new AlertDialog.Builder(this)
                            .setTitle("Preview a match · © OpenStreetMap contributors")
                            .setAdapter(rows, (d,i) -> choose(d, ticket, found.get(i)))
                            .setNegativeButton("Cancel", null).create(), ticket);
                });
            }, "Address lookup").start();
        });
    }

    private void cancelGesture() {
        finger = -1;
        contacts.cancel();
    }

    private boolean onTouch(View view, MotionEvent e) {
        if (RELEASE && (!ready || viewport == null)) return true;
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
        int x = RELEASE ? viewport.x(e.getX(i)) : Math.max(0, Math.min(W-1, (int)(e.getX(i)*W/view.getWidth())));
        int y = RELEASE ? viewport.y(e.getY(i)) : Math.max(0, Math.min(H-1, (int)(e.getY(i)*H/view.getHeight())));
        if (RELEASE && action == MotionEvent.ACTION_DOWN && x >= 950 && x < 1160 && y >= 473) {
            cancelGesture();
            displayOptions();
            return true;
        }
        if (usbButton && action == MotionEvent.ACTION_DOWN && x >= 950 && x < 1160 && y >= 473) {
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
                        return contacts.sample();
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
