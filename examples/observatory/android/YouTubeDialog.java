package com.flynncomm.fcmcpux.observatory;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Canvas;
import android.graphics.drawable.ColorDrawable;
import android.os.SystemClock;
import android.text.TextUtils;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;
import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

/** A user-selected video beside the live launch card. */
final class YouTubeDialog extends Dialog {
    private final FrameLayout screen, slot;
    private final Embed embed;
    private WebView player;
    private Failure failure;
    private View fullscreen;
    private WebChromeClient.CustomViewCallback callback;

    static final class Embed {
        final String url;

        Embed(String id) {
            if (!id.matches("[A-Za-z0-9_-]{11}")) throw new IllegalArgumentException("Invalid video ID");
            url = "https://www.youtube.com/embed/"+id+"?playsinline=1";
        }

        String html() {
            // Start the thumbnail and Play icon connections with the iframe.
            // Keep favicon requests off the synthetic package-name origin.
            return "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"+
                    "<link rel=icon href='data:,'><link rel=preconnect href='https://i.ytimg.com'>"+
                    "<link rel=preconnect href='https://www.gstatic.com' crossorigin>"+
                    "<style>body{margin:0;background:#030b18;color:#c1ccd8;font:16px sans-serif;"+
                    "display:grid;place-items:center;height:100vh}"+
                    "iframe{position:absolute;inset:0;width:100%;height:100%;border:0}</style>"+
                    "<span role=status>Loading YouTube…</span>"+
                    "<iframe title='YouTube video' src='"+url+"' allow='encrypted-media; fullscreen' "+
                    "onload='this.previousElementSibling.hidden=true' "+
                    "referrerpolicy='strict-origin-when-cross-origin' allowfullscreen></iframe>";
        }
    }

    enum Failure {
        CONNECTION("Couldn't reach YouTube. Check your connection.",true),
        SECURE("Couldn't connect securely to YouTube.",true),
        PLAYER("The YouTube player couldn't load.",true),
        WEBVIEW("Android WebView is unavailable.",false),
        SIZE("Enlarge the window to play this video.",false);

        final String message;
        final boolean retry;

        Failure(String message, boolean retry) {
            this.message=message;
            this.retry=retry;
        }

        static Failure forRequest(String embed, String url, boolean mainFrame, int code) {
            // A missing thumbnail or other subresource must not tear down a working player.
            if (!mainFrame && !embed.equals(url)) return null;
            switch (code) {
                case WebViewClient.ERROR_HOST_LOOKUP:
                case WebViewClient.ERROR_CONNECT:
                case WebViewClient.ERROR_TIMEOUT:
                case WebViewClient.ERROR_IO:
                    return CONNECTION;
                case WebViewClient.ERROR_FAILED_SSL_HANDSHAKE:
                    return SECURE;
                default:
                    return PLAYER;
            }
        }
    }

    YouTubeDialog(Activity activity, View preview, String title, String id, Runnable external) {
        super(activity,android.R.style.Theme_Material_NoActionBar_Fullscreen);
        embed = new Embed(id);
        getWindow().setBackgroundDrawable(new ColorDrawable(0x00000000));
        screen = new FrameLayout(getContext()) {
            private final int[] position = new int[2];
            @Override protected void onDraw(Canvas canvas) {
                // Hide the inactive navigation and footer without obscuring the countdown.
                preview.getLocationOnScreen(position);
                int top = position[1], height = preview.getHeight();
                getLocationOnScreen(position);
                top -= position[1];
                canvas.save();
                canvas.clipOutRect(0, top+height*12/100, getWidth(), top+height*87/100);
                canvas.drawColor(0xff030b18);
                canvas.restore();
            }
        };
        screen.setWillNotDraw(false);
        LinearLayout pane = new LinearLayout(getContext());
        pane.setOrientation(LinearLayout.VERTICAL);
        pane.setBackgroundColor(0xff030b18);
        LinearLayout bar = new LinearLayout(getContext());
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(0xff101e2e);
        TextView label = new TextView(getContext());
        label.setText(title.isEmpty() ? "Webcast" : title);
        label.setSingleLine();
        label.setEllipsize(TextUtils.TruncateAt.END);
        label.setPadding(dp(16),0,0,0);
        label.setTextColor(0xfff6fcff);
        bar.addView(label,new LinearLayout.LayoutParams(0,WRAP_CONTENT,1));
        bar.addView(action("Open on YouTube",v -> { dismiss(); external.run(); }));
        bar.addView(action("Close",v -> dismiss()));
        pane.addView(bar,MATCH_PARENT,WRAP_CONTENT);
        slot = new FrameLayout(getContext());
        pane.addView(slot,new LinearLayout.LayoutParams(MATCH_PARENT,0,1));
        screen.addView(pane);
        screen.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> {
            if (r-l==or-ol && b-t==ob-ot) return;
            // The mission card ends at x=391 on the centered 1200x540 grid.
            int left = Math.max(v.getWidth()*35/100,v.getWidth()/2-v.getHeight()/3);
            int width = v.getWidth()-left;
            pane.setLayoutParams(new FrameLayout.LayoutParams(
                    width>=dp(360) ? width : MATCH_PARENT,MATCH_PARENT,Gravity.RIGHT));
        });
        slot.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> {
            if (r-l==or-ol && b-t==ob-ot) return;
            // Add children after layout so the player or fallback gets measured.
            v.post(this::layoutPlayer);
        });
        setContentView(screen);
    }

    private int dp(int n) {
        return Math.round(n*getContext().getResources().getDisplayMetrics().density);
    }

    private Button action(String text, View.OnClickListener listener) {
        Button button = new Button(getContext(),null,android.R.attr.borderlessButtonStyle);
        button.setAllCaps(false);
        button.setText(text);
        button.setTextColor(0xff75e4da);
        button.setOnClickListener(listener);
        return button;
    }

    private void layoutPlayer() {
        // A resize can fix a small window. Only Retry should repeat a failed request.
        if (!isShowing() || (failure!=null && failure!=Failure.SIZE)) return;
        if (slot.getWidth()<dp(200) || slot.getHeight()<dp(200)) {
            unavailable(Failure.SIZE);
            return;
        }
        if (player!=null) return;
        failure=null;
        slot.removeAllViews();
        long start=SystemClock.elapsedRealtime();
        try {
            player = new WebView(getContext());
        } catch (RuntimeException missingWebView) {
            unavailable(Failure.WEBVIEW);
            return;
        }
        long created=SystemClock.elapsedRealtime()-start;
        player.setBackgroundColor(0xff030b18);
        player.getSettings().setAllowFileAccess(false);
        player.getSettings().setAllowContentAccess(false);
        player.getSettings().setDomStorageEnabled(true);
        player.getSettings().setJavaScriptEnabled(true);
        player.getSettings().setMediaPlaybackRequiresUserGesture(true);
        player.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                // Only the explicit external button leaves the player.
                return request.isForMainFrame() || !"https".equals(request.getUrl().getScheme());
            }
            @Override public void onPageFinished(WebView view, String url) {
                // Document load includes subresources and can finish after Play appears.
                if (view==player) Log.d("Observatory","Video WebView created in "+created+
                        " ms, document finished in "+(SystemClock.elapsedRealtime()-start)+" ms");
            }
            @Override public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (view!=player) return;
                int code=error.getErrorCode();
                Failure reason=Failure.forRequest(embed.url,request.getUrl().toString(),request.isForMainFrame(),code);
                if (reason==null) return;
                Log.w("Observatory","Video player load failed (WebView error "+code+")");
                unavailable(reason);
            }
            @Override public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
                if (view==player) unavailable(Failure.PLAYER);
                return true;
            }
        });
        player.setWebChromeClient(new WebChromeClient() {
            @Override public void onShowCustomView(View view, CustomViewCallback hidden) {
                if (fullscreen!=null || player==null) { hidden.onCustomViewHidden(); return; }
                callback=hidden;
                fullscreen=view;
                screen.addView(view,MATCH_PARENT,MATCH_PARENT);
            }
            @Override public void onHideCustomView() { exitFullscreen(); }
        });
        slot.addView(player);
        // The installed app ID supplies YouTube's required HTTPS Referer.
        player.loadDataWithBaseURL("https://"+getContext().getPackageName()+"/",
                embed.html(),"text/html","UTF-8",null);
    }

    private void exitFullscreen() {
        if (fullscreen==null) return;
        WebChromeClient.CustomViewCallback hidden=callback;
        screen.removeView(fullscreen);
        fullscreen=null;
        callback=null;
        hidden.onCustomViewHidden();
    }

    @Override public void cancel() {
        if (fullscreen!=null) exitFullscreen();
        else super.cancel();
    }

    private void release() {
        exitFullscreen();
        slot.removeAllViews();
        if (player!=null) {
            player.destroy();
            player=null;
        }
    }

    private void unavailable(Failure reason) {
        release();
        failure=reason;
        LinearLayout panel=new LinearLayout(getContext());
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER);
        TextView message=new TextView(getContext());
        message.setPadding(dp(16),0,dp(16),0);
        message.setGravity(Gravity.CENTER);
        message.setText(reason.message);
        panel.addView(message);
        if (reason.retry) panel.addView(action("Retry",v -> {
            if (!v.isAttachedToWindow()) return;
            failure=null;
            layoutPlayer();
        }),WRAP_CONTENT,WRAP_CONTENT);
        slot.addView(panel);
    }

    @Override protected void onStop() {
        release();
        super.onStop();
    }
}
