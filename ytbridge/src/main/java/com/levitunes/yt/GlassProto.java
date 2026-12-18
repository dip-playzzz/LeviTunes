package com.levitunes.yt;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Outline;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Gravity;
import android.view.PixelCopy;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import java.lang.reflect.Field;
import java.util.Map;

/**
 * PROTOTYPE (LeviTunes 1.9.0 test): shows a small "real glass" panel over the
 * game: a blurred copy of the game picture behind it, a light tint, and a rim.
 * It only exists to find out whether an Android view overlay with a real blur
 * works inside LeviLauncher. Its own status text says what worked.
 * Called by reflection from YtBridge.glassProto(); needs android.jar to compile.
 */
public final class GlassProto {
    private static final String TAG = "LeviTunesGlass";
    private static final Handler MAIN = new Handler(Looper.getMainLooper());

    private static FrameLayout panel;
    private static ImageView picture;
    private static TextView label;
    private static ViewGroup host;
    private static boolean wanted;
    private static boolean copying;
    private static long lastOkMs;

    private GlassProto() {}

    /** Safe to call from any thread. */
    public static void set(boolean on) {
        wanted = on;
        MAIN.post(on ? SHOW : HIDE);
    }

    private static final Runnable SHOW = new Runnable() {
        @Override public void run() {
            try {
                if (!wanted || panel != null) return;
                Activity activity = topActivity();
                if (activity == null) { Log.w(TAG, "no activity found"); MAIN.postDelayed(this, 1000); return; }
                build(activity);
                MAIN.post(TICK);
            } catch (Throwable t) {
                Log.w(TAG, "show failed", t);
            }
        }
    };

    private static final Runnable HIDE = new Runnable() {
        @Override public void run() {
            try {
                if (panel != null && host != null) host.removeView(panel);
            } catch (Throwable t) {
                Log.w(TAG, "hide failed", t);
            }
            panel = null; picture = null; label = null; host = null;
        }
    };

    private static final Runnable TICK = new Runnable() {
        @Override public void run() {
            if (!wanted || panel == null) return;
            try { capture(); } catch (Throwable t) { Log.w(TAG, "capture failed", t); say("error: " + t); }
            MAIN.postDelayed(this, 160);
        }
    };

    private static int dp(View v, float value) {
        return (int) (value * v.getResources().getDisplayMetrics().density + 0.5f);
    }

    private static void build(Activity activity) {
        host = (ViewGroup) activity.getWindow().getDecorView();
        panel = new FrameLayout(activity);
        panel.setClickable(false);
        panel.setFocusable(false);

        picture = new ImageView(activity);
        picture.setScaleType(ImageView.ScaleType.FIT_XY);
        picture.setImageBitmap(null);
        panel.addView(picture, new FrameLayout.LayoutParams(-1, -1));

        View tint = new View(activity);
        tint.setBackgroundColor(0x2CFFFFFF);
        panel.addView(tint, new FrameLayout.LayoutParams(-1, -1));

        label = new TextView(activity);
        label.setTextColor(Color.WHITE);
        label.setTextSize(13f);
        label.setGravity(Gravity.CENTER);
        label.setText("LeviTunes real glass (test)\nstarting...");
        panel.addView(label, new FrameLayout.LayoutParams(-1, -1));

        final float radius = dp(panel, 26);
        panel.setClipToOutline(true);
        panel.setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), radius);
            }
        });
        GradientDrawable rim = new GradientDrawable();
        rim.setColor(Color.TRANSPARENT);
        rim.setCornerRadius(radius);
        rim.setStroke(dp(panel, 1.5f), 0xB0FFFFFF);
        panel.setForeground(rim);

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(dp(panel, 270), dp(panel, 110));
        lp.gravity = Gravity.TOP | Gravity.CENTER_HORIZONTAL;
        lp.topMargin = dp(panel, 70);
        host.addView(panel, lp);
    }

    private static void say(String text) {
        if (label != null) label.setText("LeviTunes real glass (test)\n" + text);
    }

    private static void capture() {
        if (copying || panel == null || host == null) return;
        SurfaceView surface = findSurface(host, null);
        if (surface == null) { say("no game surface found"); return; }
        int[] ps = new int[2], ss = new int[2];
        panel.getLocationOnScreen(ps);
        surface.getLocationOnScreen(ss);
        int w = panel.getWidth(), h = panel.getHeight();
        if (w <= 0 || h <= 0) return;
        Rect src = new Rect(ps[0] - ss[0], ps[1] - ss[1], ps[0] - ss[0] + w, ps[1] - ss[1] + h);
        if (src.left < 0 || src.top < 0 || src.right > surface.getWidth() || src.bottom > surface.getHeight()) {
            say("panel is outside the game view");
            return;
        }
        final int bw = Math.max(8, w / 8), bh = Math.max(8, h / 8);
        final Bitmap bitmap = Bitmap.createBitmap(bw, bh, Bitmap.Config.ARGB_8888);
        copying = true;
        final long started = System.currentTimeMillis();
        try {
            PixelCopy.request(surface, src, bitmap, new PixelCopy.OnPixelCopyFinishedListener() {
                @Override public void onPixelCopyFinished(int result) {
                    copying = false;
                    if (result != PixelCopy.SUCCESS) { say("PixelCopy failed (" + result + ")"); return; }
                    blur(bitmap, 2);
                    blur(bitmap, 2);
                    if (picture != null) picture.setImageBitmap(bitmap);
                    lastOkMs = System.currentTimeMillis() - started;
                    say("blur OK  " + lastOkMs + " ms");
                }
            }, MAIN);
        } catch (Throwable t) {
            copying = false;
            say("PixelCopy error: " + t.getClass().getSimpleName());
            Log.w(TAG, "PixelCopy error", t);
        }
    }

    /** Small box blur (two passes of this = soft glass blur at 1/8 size). */
    private static void blur(Bitmap bmp, int radius) {
        final int w = bmp.getWidth(), h = bmp.getHeight();
        int[] px = new int[w * h];
        bmp.getPixels(px, 0, w, 0, 0, w, h);
        int[] tmp = new int[w * h];
        pass(px, tmp, w, h, radius, true);
        pass(tmp, px, w, h, radius, false);
        bmp.setPixels(px, 0, w, 0, 0, w, h);
    }

    private static void pass(int[] in, int[] out, int w, int h, int r, boolean horizontal) {
        final int lines = horizontal ? h : w, len = horizontal ? w : h;
        for (int l = 0; l < lines; l++) {
            for (int i = 0; i < len; i++) {
                int a = 0, rr = 0, g = 0, b = 0, n = 0;
                for (int k = -r; k <= r; k++) {
                    int j = i + k;
                    if (j < 0 || j >= len) continue;
                    int c = in[horizontal ? l * w + j : j * w + l];
                    a += c >>> 24; rr += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255; n++;
                }
                out[horizontal ? l * w + i : i * w + l] =
                    ((a / n) << 24) | ((rr / n) << 16) | ((g / n) << 8) | (b / n);
            }
        }
    }

    private static SurfaceView findSurface(View v, SurfaceView best) {
        if (v instanceof SurfaceView && v.isShown()) {
            SurfaceView s = (SurfaceView) v;
            if (best == null || s.getWidth() * s.getHeight() > best.getWidth() * best.getHeight()) best = s;
        }
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) best = findSurface(g.getChildAt(i), best);
        }
        return best;
    }

    /** The running game activity, through the hidden ActivityThread list. */
    private static Activity topActivity() {
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Object thread = at.getMethod("currentActivityThread").invoke(null);
            Field f = at.getDeclaredField("mActivities");
            f.setAccessible(true);
            Map<?, ?> map = (Map<?, ?>) f.get(thread);
            Activity found = null;
            for (Object record : map.values()) {
                Class<?> c = record.getClass();
                Field paused = c.getDeclaredField("paused");
                paused.setAccessible(true);
                Field act = c.getDeclaredField("activity");
                act.setAccessible(true);
                Activity a = (Activity) act.get(record);
                if (a != null && !paused.getBoolean(record)) return a;
                if (a != null) found = a;
            }
            return found;
        } catch (Throwable t) {
            Log.w(TAG, "activity lookup failed", t);
            return null;
        }
    }
}
