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
 * Real glass (LeviTunes 1.9.1): a blurred copy of the game picture placed
 * exactly behind the native player panel. The view is inserted right above the
 * game's SurfaceView, so the launcher's overlay (the panel) is still drawn on
 * top of it and keeps receiving touches. Only the game surface is captured, so
 * the panel never blurs itself. On any problem a short status text shows in
 * the glass. Called by reflection from YtBridge; needs android.jar to compile.
 */
public final class GlassProto {
    private static final String TAG = "LeviTunesGlass";
    private static final Handler MAIN = new Handler(Looper.getMainLooper());

    private static FrameLayout panel;
    private static ImageView picture;
    private static TextView label;
    private static ViewGroup parent;
    private static SurfaceView surfaceRef;
    private static boolean wanted;
    private static boolean copying;
    private static boolean ticking;
    private static float rx, ry, rw, rh, rr;
    private static int vw = 1, vh = 1;
    private static boolean visible;
    private static float appliedRadius = -1f;

    private GlassProto() {}

    /** Master switch. Safe from any thread. */
    public static void set(boolean on) {
        wanted = on;
        MAIN.post(APPLY);
    }

    /** Where the native panel is, in the mod's own pixel space. Safe from any thread. */
    public static void rect(float x, float y, float w, float h, float radius,
                            int viewW, int viewH, boolean show) {
        rx = x; ry = y; rw = w; rh = h; rr = radius;
        vw = Math.max(1, viewW); vh = Math.max(1, viewH);
        visible = show;
        MAIN.post(APPLY);
    }

    private static final Runnable APPLY = new Runnable() {
        @Override public void run() {
            try {
                if (!wanted) { remove(); return; }
                if (!visible) {
                    if (panel != null) panel.setVisibility(View.GONE);
                    return;
                }
                if (panel == null && !build()) { MAIN.postDelayed(this, 1000); return; }
                position();
                if (!ticking) { ticking = true; MAIN.post(TICK); }
            } catch (Throwable t) {
                Log.w(TAG, "apply failed", t);
            }
        }
    };

    private static final Runnable TICK = new Runnable() {
        @Override public void run() {
            if (!wanted || !visible || panel == null) { ticking = false; return; }
            try { capture(); } catch (Throwable t) { Log.w(TAG, "capture failed", t); say("error: " + t); }
            MAIN.postDelayed(this, 120);
        }
    };

    private static void remove() {
        try {
            if (panel != null && parent != null) parent.removeView(panel);
        } catch (Throwable t) {
            Log.w(TAG, "remove failed", t);
        }
        panel = null; picture = null; label = null; parent = null; surfaceRef = null;
        ticking = false; appliedRadius = -1f;
    }

    private static boolean build() {
        Activity activity = topActivity();
        if (activity == null) return false;
        ViewGroup decor = (ViewGroup) activity.getWindow().getDecorView();
        SurfaceView surface = findSurface(decor, null);
        if (surface == null) return false;
        surfaceRef = surface;

        panel = new FrameLayout(activity);
        panel.setClickable(false);
        panel.setFocusable(false);
        panel.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);

        picture = new ImageView(activity);
        picture.setScaleType(ImageView.ScaleType.FIT_XY);
        panel.addView(picture, new FrameLayout.LayoutParams(-1, -1));

        View tint = new View(activity);
        tint.setBackgroundColor(0x1CFFFFFF);
        panel.addView(tint, new FrameLayout.LayoutParams(-1, -1));

        label = new TextView(activity);
        label.setTextColor(Color.WHITE);
        label.setTextSize(12f);
        label.setGravity(Gravity.CENTER);
        label.setVisibility(View.GONE);
        panel.addView(label, new FrameLayout.LayoutParams(-1, -1));

        panel.setClipToOutline(true);
        panel.setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), appliedRadius);
            }
        });

        ViewGroup p = (ViewGroup) surface.getParent();
        if (p instanceof FrameLayout) {
            // Right above the game picture, below the launcher's overlay.
            parent = p;
            p.addView(panel, p.indexOfChild(surface) + 1, new FrameLayout.LayoutParams(10, 10));
        } else {
            // Fallback: on top of everything (covers the panel, so say so).
            parent = decor;
            decor.addView(panel, new FrameLayout.LayoutParams(10, 10));
            say("glass is above the panel (fallback)");
        }
        return true;
    }

    private static void position() {
        if (panel == null || surfaceRef == null) return;
        final float sx = (float) surfaceRef.getWidth() / vw;
        final float sy = (float) surfaceRef.getHeight() / vh;
        final int w = Math.max(1, Math.round(rw * sx)), h = Math.max(1, Math.round(rh * sy));
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(w, h);
        lp.gravity = Gravity.TOP | Gravity.LEFT;
        lp.leftMargin = surfaceRef.getLeft() + Math.round(rx * sx);
        lp.topMargin = surfaceRef.getTop() + Math.round(ry * sy);
        panel.setLayoutParams(lp);
        final float radius = rr * sx;
        if (radius != appliedRadius) { appliedRadius = radius; panel.invalidateOutline(); }
        panel.setVisibility(View.VISIBLE);
    }

    private static void say(String text) {
        if (label == null) return;
        label.setText(text);
        label.setVisibility(text.length() == 0 ? View.GONE : View.VISIBLE);
    }

    private static void capture() {
        if (copying || panel == null || surfaceRef == null) return;
        final SurfaceView surface = surfaceRef;
        if (!surface.isShown() || surface.getWidth() <= 0) { say("no game surface"); return; }
        final float sx = (float) surface.getWidth() / vw, sy = (float) surface.getHeight() / vh;
        Rect src = new Rect(Math.round(rx * sx), Math.round(ry * sy),
                            Math.round((rx + rw) * sx), Math.round((ry + rh) * sy));
        src.intersect(0, 0, surface.getWidth(), surface.getHeight());
        if (src.width() < 8 || src.height() < 8) return;
        final int bw = Math.max(8, src.width() / 8), bh = Math.max(8, src.height() / 8);
        final Bitmap bitmap = Bitmap.createBitmap(bw, bh, Bitmap.Config.ARGB_8888);
        copying = true;
        try {
            PixelCopy.request(surface, src, bitmap, new PixelCopy.OnPixelCopyFinishedListener() {
                @Override public void onPixelCopyFinished(int result) {
                    copying = false;
                    if (result != PixelCopy.SUCCESS) { say("PixelCopy failed (" + result + ")"); return; }
                    blur(bitmap, 2);
                    blur(bitmap, 2);
                    if (picture != null) picture.setImageBitmap(bitmap);
                    say("");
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
