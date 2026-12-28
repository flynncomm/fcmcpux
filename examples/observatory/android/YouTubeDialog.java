package com.flynncomm.fcmcpux.observatory;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Canvas;
import android.graphics.drawable.ColorDrawable;
import android.text.TextUtils;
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
    private final String embed;
    private WebView player;
    private View fullscreen;
    private WebChromeClient.CustomViewCallback callback;

    YouTubeDialog(Activity activity, View preview, String title, String id, Runnable external) {
        super(activity,android.R.style.Theme_Material_NoActionBar_Fullscreen);
        if (!id.matches("[A-Za-z0-9_-]{11}")) throw new IllegalArgumentException("Invalid video ID");
        embed = "https://www.youtube.com/embed/"+id+"?playsinline=1";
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
            v.post(() -> {
                if (!isShowing()) return;
                if (v.getWidth()<dp(200) || v.getHeight()<dp(200)) unavailable();
                else if (player==null) load();
            });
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

    private void load() {
        slot.removeAllViews();
        try {
            player = new WebView(getContext());
        } catch (RuntimeException missingWebView) {
            unavailable();
            return;
        }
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
            @Override public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (view==player && (request.isForMainFrame() || embed.equals(request.getUrl().toString())))
                    unavailable();
            }
            @Override public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
                if (view==player) unavailable();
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
                "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"+
                "<style>body{margin:0;background:#030b18}iframe{position:absolute;inset:0;width:100%;height:100%;border:0}</style>"+
                "<iframe title='YouTube video' src='"+embed+"' allow='encrypted-media; fullscreen' "+
                "referrerpolicy='strict-origin-when-cross-origin' allowfullscreen></iframe>",
                "text/html","UTF-8",null);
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

    private void unavailable() {
        release();
        TextView message=new TextView(getContext());
        message.setGravity(Gravity.CENTER);
        message.setText("Video unavailable here. Try Open on YouTube.");
        slot.addView(message);
    }

    @Override protected void onStop() {
        release();
        super.onStop();
    }
}
