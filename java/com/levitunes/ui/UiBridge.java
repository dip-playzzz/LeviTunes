package com.levitunes.ui;

import android.animation.ArgbEvaluator;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.LruCache;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.AdapterView;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * LeviTunes "Dex UI": the music panel as Android views.
 *
 * Native code owns all music logic. This class only shows the state it is given
 * (update / setRows) and reports taps as small text actions (takeAction).
 * Every call from native is safe to make from any thread.
 *
 * Everything is laid out in a 560 x 410 design space (the native panel's size),
 * scaled to wherever the native panel would be.
 */
public final class UiBridge {
    private static final int MINT = 0xFF52E3A4;
    private static final int TEXT = 0xFFF2F4F8;
    private static final int MUTED = 0xFF9AA2B3;

    // look: 0 Classic (solid), 1 Glass (translucent), 2 Blur (glass + blurred game)
    private static int look;
    private static int accent = MINT;
    private static float U = 1.6f;

    private static Application app;
    private static Handler main;
    private static Activity hostActivity;
    private static FrameLayout card;
    private static boolean wantShown;

    // card geometry from native (permille of the screen)
    private static int gx = 200, gy = 150, gw = 600, gh = 700;
    private static int builtW, builtH;
    private static int builtLook = -1;
    private static boolean big, builtBig;
    private static Fab fab;
    private static long fabCheckMs, fabHoldUntil;
    private static int fbx = 957, fby = 200, fbd = 45;
    private static boolean fabPlaying, fabActive, fabDark = true;
    private static long dragHoldUntil;
    private static ListView queueList;
    private static RowAdapter queueAdapter;
    private static TextView queueLabel;

    private static EditText searchBox;
    private static Icon clearIcon;
    private static TextView subtitleView, pillText, sourceText, actionText;
    private static Icon pillDot, srcDot, playIcon, shufIcon, loopIcon, radioIcon, speakerIcon;
    private static TextView titleView, artistView, saveBtn, lyrBtn, radioBtn, curTime, durTime, searchLabel;
    private static CoverView nowCover;
    private static Slim seekBar, volumeBar;
    private static ListView listView;
    private static RowAdapter adapter;
    private static boolean seeking, volumeDragging, applyingText;
    private static long lastUserVolumeMs;
    private static boolean playing;
    private static int loopMode;

    private static FrameLayout menuLayer;
    private static String menuSig = "";
    private static int lastToastSeq = -1;
    private static String lastRows = "[]";
    private static String lastState = "{}";
    private static String lastCv = "";
    private static ValueAnimator accentAnim;
    private static final ArrayList<View> accentViews = new ArrayList<View>();

    // ---- native <-> java queue -------------------------------------------
    private static final ArrayList<String> actions = new ArrayList<String>();

    public static synchronized void enqueueAction(String action, String arg) {
        if (actions.size() > 64) return;
        actions.add((action == null ? "" : action) + "\n" + (arg == null ? "" : arg));
    }

    public static synchronized String takeAction() {
        if (actions.isEmpty()) return "";
        return actions.remove(0);
    }

    private static void act(String action, String arg) {
        try { enqueueAction(action, arg); } catch (Throwable ignored) { }
    }

    // ---- entry points called from native ---------------------------------
    public static void install(Application application) {
        app = application;
        main = new Handler(Looper.getMainLooper());
    }

    public static void show() {
        if (main == null) return;
        wantShown = true;
        main.post(new Runnable() { public void run() { showUi(); } });
    }

    public static void hide() {
        if (main == null) return;
        wantShown = false;
        main.post(new Runnable() { public void run() { hideUi(); } });
    }

    public static void update(final String json) {
        final String st = json == null ? "{}" : json;
        if (st.indexOf("\"t\":") >= 0) lastState = st;   // a full panel state
        if (main == null) return;
        main.post(new Runnable() { public void run() { applyState(st); } });
    }

    public static void setRows(final String json) {
        final String rows = json == null ? "[]" : json;
        if (main == null) return;
        main.post(new Runnable() { public void run() { applyRows(rows); } });
    }

    public static void toast(final String msg) {
        if (main == null) return;
        main.post(new Runnable() { public void run() { showToast(msg); } });
    }

    private static void showToast(String msg) {
        try {
            if (app != null && msg != null && msg.length() > 0)
                Toast.makeText(app, msg, Toast.LENGTH_SHORT).show();
        } catch (Throwable ignored) { }
    }

    // ---- units and colours --------------------------------------------------
    private static int d(float v) { return Math.max(1, Math.round(v * U)); }

    private static int withAlpha(int c, int a) { return (c & 0x00FFFFFF) | (a << 24); }

    private static int scaleRgb(int c, float f) {
        int r = Math.min(255, Math.max(0, Math.round(Color.red(c) * f)));
        int g = Math.min(255, Math.max(0, Math.round(Color.green(c) * f)));
        int b = Math.min(255, Math.max(0, Math.round(Color.blue(c) * f)));
        return Color.argb(Color.alpha(c), r, g, b);
    }

    private static int cardFill() { return look == 0 ? 0xFF1B1E23 : (look == 1 ? 0xA6222529 : 0x8C1B1E22); }
    private static int sunkFill() { return look == 0 ? 0xFF14161A : (look == 1 ? 0x59000000 : 0x4D000000); }
    private static int stripFill() { return look == 0 ? 0xFF23272D : (look == 1 ? 0x30FFFFFF : 0x2AFFFFFF); }
    private static int fieldFill() { return look == 0 ? 0xFF2A2E35 : (look == 1 ? 0x2EFFFFFF : 0x2AFFFFFF); }
    private static int buttonBase() { return look == 0 ? 0xFF2C3139 : (look == 1 ? 0x40FFFFFF : 0x38FFFFFF); }

    // ---- drawables ----------------------------------------------------------

    /** The card: fill + a thin rim in the accent colour that fades along the edge. */
    private static final class Rim extends Drawable {
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint glow = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final float radius;
        private int w, h;
        private Shader rimShader, glowShader;
        private int shaderAccent;

        Rim(float radius) {
            this.radius = radius;
            stroke.setStyle(Paint.Style.STROKE);
            glow.setStyle(Paint.Style.STROKE);
        }

        @Override protected void onBoundsChange(Rect b) { w = b.width(); h = b.height(); shaderAccent = 0; }

        @Override public void draw(Canvas c) {
            if (w <= 0) return;
            if (shaderAccent != accent) {
                shaderAccent = accent;
                rimShader = new LinearGradient(0, 0, w, h,
                        new int[] {withAlpha(accent, 0xFF), withAlpha(accent, 0x70),
                                   withAlpha(accent, 0x50), withAlpha(accent, 0xE0)},
                        new float[] {0f, 0.35f, 0.65f, 1f}, Shader.TileMode.CLAMP);
                glowShader = new LinearGradient(0, 0, w, h,
                        new int[] {withAlpha(accent, 0x6A), withAlpha(accent, 0x00),
                                   withAlpha(accent, 0x00), withAlpha(accent, 0x50)},
                        new float[] {0f, 0.4f, 0.6f, 1f}, Shader.TileMode.CLAMP);
            }
            float sw = Math.max(1f, d(1.2f));
            RectF r = new RectF(sw, sw, w - sw, h - sw);
            fill.setColor(cardFill());
            c.drawRoundRect(r, radius, radius, fill);
            glow.setShader(glowShader);
            glow.setStrokeWidth(sw * 4f);
            c.drawRoundRect(r, radius, radius, glow);
            stroke.setShader(rimShader);
            stroke.setStrokeWidth(sw);
            c.drawRoundRect(r, radius, radius, stroke);
        }

        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(android.graphics.ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** A flat rounded surface (list background, strip, search field, menu). */
    private static final class Surface extends Drawable {
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final float radius;
        private final boolean sunk;
        private int kind;   // 0 sunk, 1 strip, 2 menu

        Surface(float radius, int kind) {
            this.radius = radius;
            this.kind = kind;
            this.sunk = kind == 0;
            line.setStyle(Paint.Style.STROKE);
        }

        @Override public void draw(Canvas c) {
            Rect b = getBounds();
            float sw = Math.max(1f, d(1f));
            RectF r = new RectF(b.left + sw / 2, b.top + sw / 2, b.right - sw / 2, b.bottom - sw / 2);
            fill.setColor(kind == 0 ? sunkFill() : (kind == 1 ? stripFill()
                    : (kind == 3 ? fieldFill() : (look == 0 ? 0xFF1F232A : 0xE61F232A))));
            c.drawRoundRect(r, radius, radius, fill);
            line.setStrokeWidth(sw);
            line.setColor(kind == 0 || kind == 3 ? 0x1AFFFFFF : withAlpha(accent, 0x40));
            c.drawRoundRect(r, radius, radius, line);
        }

        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(android.graphics.ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** Raised button: light top edge, darker bottom edge, pressed = sinks. */
    private static final class Raised extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final float radius;
        private final int base;
        boolean pressed;
        boolean lit;       // accent outline
        boolean filled;    // accent fill (play button)
        private Shader face;
        private int faceKey;
        private int fw, fh;

        Raised(int base, float radius) {
            this.base = base;
            this.radius = radius;
            line.setStyle(Paint.Style.STROKE);
        }

        @Override public void draw(Canvas c) {
            Rect b = getBounds();
            if (b.width() <= 0 || b.height() <= 0) return;
            float edge = pressed ? Math.max(1f, d(0.8f)) : Math.max(2f, d(2.2f));
            int fillColor = filled ? accent : base;
            int top = filled ? scaleRgb(accent, 1.12f) : scaleRgb(fillColor, 1.35f);
            int dark = scaleRgb(filled ? accent : fillColor, 0.45f);
            if (!filled && (Color.alpha(fillColor) < 0xF0)) dark = withAlpha(0xFF000000, Math.min(0xAA, Color.alpha(fillColor) + 0x40));
            RectF all = new RectF(b.left, b.top + (pressed ? edge - Math.max(1f, d(0.8f)) : 0), b.right, b.bottom);
            paint.setShader(null);
            paint.setColor(dark);
            c.drawRoundRect(all, radius, radius, paint);
            RectF faceRect = new RectF(b.left, b.top + (pressed ? edge : 0), b.right, b.bottom - edge);
            int key = (int) faceRect.height() * 31 + fillColor + (filled ? 7 : 0);
            if (face == null || key != faceKey || fw != b.width()) {
                faceKey = key;
                fw = b.width();
                face = new LinearGradient(0, faceRect.top, 0, faceRect.bottom, top, fillColor,
                        Shader.TileMode.CLAMP);
            }
            paint.setShader(face);
            c.save();
            c.translate(0, 0);
            c.drawRoundRect(faceRect, radius, radius, paint);
            c.restore();
            paint.setShader(null);
            // top highlight
            float sw = Math.max(1f, d(0.9f));
            line.setStrokeWidth(sw);
            RectF inner = new RectF(faceRect.left + sw / 2, faceRect.top + sw / 2,
                    faceRect.right - sw / 2, faceRect.bottom - sw / 2);
            line.setShader(new LinearGradient(0, inner.top, 0, inner.bottom,
                    filled ? 0x66FFFFFF : 0x4DFFFFFF, 0x05FFFFFF, Shader.TileMode.CLAMP));
            c.drawRoundRect(inner, radius, radius, line);
            line.setShader(null);
            if (lit && !filled) {
                line.setColor(withAlpha(accent, 0xB0));
                c.drawRoundRect(inner, radius, radius, line);
            }
        }

        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(android.graphics.ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    private static final class RowBg extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        boolean sel;

        @Override public void draw(Canvas c) {
            if (!sel) return;
            Rect b = getBounds();
            float r = d(10);
            paint.setColor(withAlpha(accent, 0x22));
            c.drawRoundRect(new RectF(b.left, b.top, b.right, b.bottom), r, r, paint);
            paint.setColor(accent);
            float bw = d(2.6f);
            c.drawRoundRect(new RectF(b.left + d(2), b.top + d(8), b.left + d(2) + bw, b.bottom - d(8)),
                    bw, bw, paint);
        }

        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(android.graphics.ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    private static final View.OnTouchListener PRESS = new View.OnTouchListener() {
        public boolean onTouch(View v, MotionEvent e) {
            Drawable bg = v.getBackground();
            if (bg instanceof Raised) {
                int a = e.getActionMasked();
                boolean was = ((Raised) bg).pressed;
                if (a == MotionEvent.ACTION_DOWN) ((Raised) bg).pressed = true;
                else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL)
                    ((Raised) bg).pressed = false;
                if (was != ((Raised) bg).pressed) v.invalidate();
            }
            return false;
        }
    };

    private static Raised raise(View v, int base, float radius) {
        Raised r = new Raised(base, d(radius));
        v.setBackground(r);
        v.setOnTouchListener(PRESS);
        v.setClickable(true);
        accentViews.add(v);
        return r;
    }

    // ---- glyphs -------------------------------------------------------------
    static final int SHUF = 0, PREV = 1, PLAY = 2, PAUSE = 3, NEXT = 4, LOOP = 5, LOOP1 = 6,
            RADIO = 7, DOTS = 8, SEARCH = 9, CLEAR = 10, SPEAKER = 11, MUTE = 12, CLOSE = 13,
            ARROW = 14, EQ = 15, NOTE = 16, DOT = 17, BARS = 18, TRI = 19;

    private static void glyph(Canvas c, int kind, float cx, float cy, float size, int color,
                              Paint fill, Paint stroke, float phase) {
        float u = size / 24f;
        float ox = cx - size / 2f, oy = cy - size / 2f;
        fill.setColor(color);
        stroke.setColor(color);
        stroke.setStrokeWidth(Math.max(1.4f, 2f * u));
        Path p = new Path();
        switch (kind) {
            case PLAY:
                p.moveTo(ox + 7 * u, oy + 4.5f * u); p.lineTo(ox + 20 * u, oy + 12 * u);
                p.lineTo(ox + 7 * u, oy + 19.5f * u); p.close();
                c.drawPath(p, fill);
                break;
            case PAUSE:
                c.drawRoundRect(new RectF(ox + 6 * u, oy + 5 * u, ox + 10.5f * u, oy + 19 * u), u, u, fill);
                c.drawRoundRect(new RectF(ox + 13.5f * u, oy + 5 * u, ox + 18 * u, oy + 19 * u), u, u, fill);
                break;
            case NEXT:
                p.moveTo(ox + 5 * u, oy + 5.5f * u); p.lineTo(ox + 15 * u, oy + 12 * u);
                p.lineTo(ox + 5 * u, oy + 18.5f * u); p.close();
                c.drawPath(p, fill);
                c.drawRoundRect(new RectF(ox + 16.5f * u, oy + 5.5f * u, ox + 19 * u, oy + 18.5f * u), u, u, fill);
                break;
            case PREV:
                p.moveTo(ox + 19 * u, oy + 5.5f * u); p.lineTo(ox + 9 * u, oy + 12 * u);
                p.lineTo(ox + 19 * u, oy + 18.5f * u); p.close();
                c.drawPath(p, fill);
                c.drawRoundRect(new RectF(ox + 5 * u, oy + 5.5f * u, ox + 7.5f * u, oy + 18.5f * u), u, u, fill);
                break;
            case SHUF:
                p.moveTo(ox + 3.5f * u, oy + 7 * u); p.lineTo(ox + 8 * u, oy + 7 * u);
                p.lineTo(ox + 15 * u, oy + 17 * u); p.lineTo(ox + 18 * u, oy + 17 * u);
                c.drawPath(p, stroke);
                p.reset();
                p.moveTo(ox + 3.5f * u, oy + 17 * u); p.lineTo(ox + 8 * u, oy + 17 * u);
                p.lineTo(ox + 15 * u, oy + 7 * u); p.lineTo(ox + 18 * u, oy + 7 * u);
                c.drawPath(p, stroke);
                p.reset();
                p.moveTo(ox + 17 * u, oy + 3.5f * u); p.lineTo(ox + 21.5f * u, oy + 7 * u);
                p.lineTo(ox + 17 * u, oy + 10.5f * u); p.close();
                c.drawPath(p, fill);
                p.reset();
                p.moveTo(ox + 17 * u, oy + 13.5f * u); p.lineTo(ox + 21.5f * u, oy + 17 * u);
                p.lineTo(ox + 17 * u, oy + 20.5f * u); p.close();
                c.drawPath(p, fill);
                break;
            case LOOP:
            case LOOP1: {
                c.drawRoundRect(new RectF(ox + 3.5f * u, oy + 7 * u, ox + 20.5f * u, oy + 17 * u),
                        5 * u, 5 * u, stroke);
                p.moveTo(ox + 13 * u, oy + 3.5f * u); p.lineTo(ox + 18 * u, oy + 7 * u);
                p.lineTo(ox + 13 * u, oy + 10.5f * u); p.close();
                c.drawPath(p, fill);
                if (kind == LOOP1) {
                    fill.setTextSize(9f * u);
                    fill.setTypeface(Typeface.DEFAULT_BOLD);
                    fill.setTextAlign(Paint.Align.CENTER);
                    c.drawText("1", cx, oy + 15.2f * u, fill);
                }
                break;
            }
            case RADIO:
                c.drawCircle(cx, cy, 2.3f * u, fill);
                c.drawArc(new RectF(cx - 6 * u, cy - 6 * u, cx + 6 * u, cy + 6 * u), -50, 100, false, stroke);
                c.drawArc(new RectF(cx - 6 * u, cy - 6 * u, cx + 6 * u, cy + 6 * u), 130, 100, false, stroke);
                c.drawArc(new RectF(cx - 10 * u, cy - 10 * u, cx + 10 * u, cy + 10 * u), -45, 90, false, stroke);
                c.drawArc(new RectF(cx - 10 * u, cy - 10 * u, cx + 10 * u, cy + 10 * u), 135, 90, false, stroke);
                break;
            case DOTS:
                c.drawCircle(cx, oy + 5 * u, 2f * u, fill);
                c.drawCircle(cx, cy, 2f * u, fill);
                c.drawCircle(cx, oy + 19 * u, 2f * u, fill);
                break;
            case SEARCH:
                c.drawCircle(ox + 10 * u, oy + 10 * u, 5.8f * u, stroke);
                c.drawLine(ox + 14.4f * u, oy + 14.4f * u, ox + 20 * u, oy + 20 * u, stroke);
                break;
            case CLEAR: {
                int dim = withAlpha(color, 0x55);
                fill.setColor(dim);
                c.drawCircle(cx, cy, 9 * u, fill);
                stroke.setColor(0xFF0C0E12);
                stroke.setStrokeWidth(Math.max(1.3f, 1.8f * u));
                c.drawLine(ox + 8.5f * u, oy + 8.5f * u, ox + 15.5f * u, oy + 15.5f * u, stroke);
                c.drawLine(ox + 15.5f * u, oy + 8.5f * u, ox + 8.5f * u, oy + 15.5f * u, stroke);
                break;
            }
            case SPEAKER:
            case MUTE:
                p.moveTo(ox + 3 * u, oy + 9 * u); p.lineTo(ox + 7.5f * u, oy + 9 * u);
                p.lineTo(ox + 13 * u, oy + 4.5f * u); p.lineTo(ox + 13 * u, oy + 19.5f * u);
                p.lineTo(ox + 7.5f * u, oy + 15 * u); p.lineTo(ox + 3 * u, oy + 15 * u);
                p.close();
                c.drawPath(p, fill);
                if (kind == SPEAKER) {
                    c.drawArc(new RectF(ox + 8 * u, oy + 7.5f * u, ox + 18 * u, oy + 16.5f * u), -50, 100, false, stroke);
                    c.drawArc(new RectF(ox + 6 * u, oy + 4 * u, ox + 21 * u, oy + 20 * u), -50, 100, false, stroke);
                } else {
                    c.drawLine(ox + 16 * u, oy + 9 * u, ox + 22 * u, oy + 15 * u, stroke);
                    c.drawLine(ox + 22 * u, oy + 9 * u, ox + 16 * u, oy + 15 * u, stroke);
                }
                break;
            case CLOSE:
                c.drawLine(ox + 6.5f * u, oy + 6.5f * u, ox + 17.5f * u, oy + 17.5f * u, stroke);
                c.drawLine(ox + 17.5f * u, oy + 6.5f * u, ox + 6.5f * u, oy + 17.5f * u, stroke);
                break;
            case ARROW:
                p.moveTo(ox + 6 * u, oy + 9 * u); p.lineTo(cx, oy + 15 * u); p.lineTo(ox + 18 * u, oy + 9 * u);
                c.drawPath(p, stroke);
                break;
            case EQ: {
                float t = phase;
                for (int i = 0; i < 3; i++) {
                    float hgt = 6f + 10f * (0.5f + 0.5f * (float) Math.sin(t * (2.2f + i * 0.9f) + i * 1.7f));
                    float bx = ox + (5 + i * 5.6f) * u;
                    c.drawRoundRect(new RectF(bx, oy + (20 - hgt) * u, bx + 3.4f * u, oy + 20 * u), u, u, fill);
                }
                break;
            }
            case NOTE:
                c.drawCircle(ox + 8.5f * u, oy + 17.5f * u, 3.6f * u, fill);
                c.drawLine(ox + 11.7f * u, oy + 17.5f * u, ox + 11.7f * u, oy + 5 * u, stroke);
                p.moveTo(ox + 11.7f * u, oy + 5 * u); p.lineTo(ox + 18 * u, oy + 8 * u);
                p.lineTo(ox + 18 * u, oy + 12 * u); p.lineTo(ox + 11.7f * u, oy + 9 * u);
                p.close();
                c.drawPath(p, fill);
                break;
            case BARS:
                for (int i = 0; i < 3; i++) {
                    float bx = ox + (4.5f + i * 5.6f) * u;
                    c.drawRoundRect(new RectF(bx, oy + 4 * u, bx + 3.4f * u, oy + 20 * u), 1.4f * u, 1.4f * u, fill);
                }
                break;
            case TRI:
                p.moveTo(ox + 6 * u, oy + 9 * u); p.lineTo(ox + 18 * u, oy + 9 * u);
                p.lineTo(cx, oy + 16 * u); p.close();
                c.drawPath(p, fill);
                break;
            case DOT:
            default:
                c.drawCircle(cx, cy, 4.2f * u, fill);
                break;
        }
        fill.setTextSize(10f);
    }

    private static final class Icon extends View {
        int kind;
        int color = TEXT;
        boolean useAccent;
        float scale = 0.56f;
        boolean animate;
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);

        Icon(Activity a, int kind) {
            super(a);
            this.kind = kind;
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeCap(Paint.Cap.ROUND);
            stroke.setStrokeJoin(Paint.Join.ROUND);
            fill.setStyle(Paint.Style.FILL);
        }

        void set(int kind, int color, boolean useAccent) {
            if (this.kind != kind || this.color != color || this.useAccent != useAccent) {
                this.kind = kind; this.color = color; this.useAccent = useAccent;
                invalidate();
            }
        }

        @Override protected void onDraw(Canvas c) {
            float s = Math.min(getWidth(), getHeight()) * scale;
            float phase = (System.currentTimeMillis() % 100000L) / 1000f;
            glyph(c, kind, getWidth() / 2f, getHeight() / 2f, s, useAccent ? accent : color,
                    fill, stroke, phase);
            if (animate && isShown()) postInvalidateOnAnimation();
        }
    }

    private static final class CoverView extends View {
        private Bitmap bmp;
        String url = "";
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final float radiusUnits;
        boolean overlay;      // playing row: dark scrim + equalizer
        boolean overlayMoves;

        CoverView(Activity a, float radiusUnits) {
            super(a);
            this.radiusUnits = radiusUnits;
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        void set(String u) {
            if (u == null) u = "";
            if (u.equals(url) && (bmp != null || u.length() == 0)) return;
            url = u;
            bmp = u.length() > 0 ? Covers.get(u) : null;
            if (bmp == null && u.length() > 0) Covers.request(u);
            invalidate();
        }

        void refresh() {
            if (bmp == null && url.length() > 0) {
                bmp = Covers.get(url);
                if (bmp != null) invalidate();
            }
        }

        Bitmap bitmap() { return bmp; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float r = d(radiusUnits);
            RectF rect = new RectF(0, 0, w, h);
            if (bmp != null) {
                Path clip = new Path();
                clip.addRoundRect(rect, r, r, Path.Direction.CW);
                c.save();
                c.clipPath(clip);
                c.drawBitmap(bmp, null, new Rect(0, 0, (int) w, (int) h), paint);
                c.restore();
            } else {
                fill.setShader(new LinearGradient(0, 0, w, h, 0xFF2A313D, 0xFF181C23,
                        Shader.TileMode.CLAMP));
                c.drawRoundRect(rect, r, r, fill);
                Paint f2 = new Paint(Paint.ANTI_ALIAS_FLAG);
                glyph(c, NOTE, w / 2f, h / 2f, Math.min(w, h) * 0.52f, 0xFF6C7686, f2, stroke, 0f);
            }
            if (overlay) {
                fill.setShader(null);
                fill.setColor(0x99000000);
                c.drawRoundRect(rect, r, r, fill);
                Paint f3 = new Paint(Paint.ANTI_ALIAS_FLAG);
                float phase = overlayMoves ? (System.currentTimeMillis() % 100000L) / 1000f : 1.2f;
                glyph(c, EQ, w / 2f, h / 2f, Math.min(w, h) * 0.62f, accent, f3, stroke, phase);
                if (overlayMoves && isShown()) postInvalidateOnAnimation();
            }
        }
    }

    // ---- covers -------------------------------------------------------------
    private static final class Covers {
        private static final LruCache<String, Bitmap> cache = new LruCache<String, Bitmap>(180);
        private static final ExecutorService pool = Executors.newFixedThreadPool(3);
        private static final HashSet<String> busy = new HashSet<String>();
        private static final HashSet<String> failed = new HashSet<String>();
        private static boolean posted;

        static Bitmap get(String url) { return cache.get(url); }

        static void request(final String url) {
            if (!url.startsWith("https://")) return;
            synchronized (busy) {
                if (busy.contains(url) || failed.contains(url)) return;
                busy.add(url);
            }
            pool.execute(new Runnable() {
                public void run() {
                    Bitmap b = null;
                    try { b = fetch(url); } catch (Throwable ignored) { }
                    synchronized (busy) {
                        busy.remove(url);
                        if (b == null) failed.add(url);
                    }
                    if (b != null) cache.put(url, b);
                    if (main != null) main.post(new Runnable() { public void run() { changed(); } });
                }
            });
        }

        static void changed() {
            if (posted || main == null) return;
            posted = true;
            main.postDelayed(new Runnable() {
                public void run() {
                    posted = false;
                    onCoversChanged();
                }
            }, 90);
        }

        private static byte[] readAll(InputStream in, int cap) throws Exception {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
                if (out.size() > cap) throw new Exception("too big");
            }
            in.close();
            return out.toByteArray();
        }

        private static Bitmap fetch(String url) throws Exception {
            File dir = new File(app.getCacheDir(), "lt_dex_cv");
            dir.mkdirs();
            File f = new File(dir, Integer.toHexString(url.hashCode()) + ".jpg");
            byte[] data = null;
            if (f.exists() && f.length() > 100) {
                try { data = readAll(new FileInputStream(f), 700000); } catch (Throwable ignored) { }
            }
            if (data == null) {
                HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
                c.setConnectTimeout(8000);
                c.setReadTimeout(8000);
                c.setRequestProperty("User-Agent", "Mozilla/5.0");
                if (c.getResponseCode() != 200) return null;
                data = readAll(c.getInputStream(), 700000);
                try {
                    FileOutputStream o = new FileOutputStream(f);
                    o.write(data);
                    o.close();
                } catch (Throwable ignored) { }
            }
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inJustDecodeBounds = true;
            BitmapFactory.decodeByteArray(data, 0, data.length, o);
            int side = Math.min(o.outWidth, o.outHeight);
            if (side <= 0) return null;
            int sample = 1;
            while (side / (sample * 2) >= 160) sample *= 2;
            o = new BitmapFactory.Options();
            o.inSampleSize = sample;
            Bitmap raw = BitmapFactory.decodeByteArray(data, 0, data.length, o);
            if (raw == null) return null;
            int s = Math.min(raw.getWidth(), raw.getHeight());
            Bitmap sq = Bitmap.createBitmap(raw, (raw.getWidth() - s) / 2, (raw.getHeight() - s) / 2, s, s);
            return Bitmap.createScaledBitmap(sq, 128, 128, true);
        }
    }

    // ---- slim bar -------------------------------------------------------------
    private interface SlimListener {
        void onStart();
        void onChange(int value, boolean user);
        void onStop(int value);
    }

    private static final class Slim extends View {
        int max = 1000;
        int progress;
        boolean dragging;
        SlimListener listener;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

        Slim(Activity a) { super(a); }

        void setProgressValue(int v) {
            v = Math.max(0, Math.min(max, v));
            if (v != progress) { progress = v; invalidate(); }
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float th = Math.max(3f, d(3.6f));
            float pad = d(6);
            float cy = h / 2f;
            float l = pad, r = w - pad;
            paint.setColor(0x33FFFFFF);
            c.drawRoundRect(new RectF(l, cy - th / 2, r, cy + th / 2), th, th, paint);
            float x = l + (r - l) * progress / (float) max;
            paint.setColor(accent);
            c.drawRoundRect(new RectF(l, cy - th / 2, Math.max(l + th, x), cy + th / 2), th, th, paint);
            paint.setColor(0xFFF4FFFA);
            c.drawCircle(x, cy, dragging ? d(5.6f) : d(4.2f), paint);
        }

        private int valueAt(float x) {
            float pad = d(6);
            float f = (x - pad) / Math.max(1f, getWidth() - 2 * pad);
            return Math.max(0, Math.min(max, Math.round(f * max)));
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) {
                dragging = true;
                if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
                progress = valueAt(e.getX());
                if (listener != null) { listener.onStart(); listener.onChange(progress, true); }
                invalidate();
                return true;
            }
            if (a == MotionEvent.ACTION_MOVE && dragging) {
                progress = valueAt(e.getX());
                if (listener != null) listener.onChange(progress, true);
                invalidate();
                return true;
            }
            if ((a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) && dragging) {
                dragging = false;
                progress = valueAt(e.getX());
                if (listener != null) listener.onStop(progress);
                invalidate();
                return true;
            }
            return true;
        }
    }

    private static final class Logo extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);

        Logo(Activity a) {
            super(a);
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float r = d(11);
            paint.setShader(new LinearGradient(0, 0, 0, h, scaleRgb(accent, 1.06f), scaleRgb(accent, 0.86f),
                    Shader.TileMode.CLAMP));
            c.drawRoundRect(new RectF(0, 0, w, h), r, r, paint);
            paint.setShader(null);
            Paint f2 = new Paint(Paint.ANTI_ALIAS_FLAG);
            glyph(c, BARS, w / 2f, h / 2f, Math.min(w, h) * 0.66f, 0xFF0B2A20, f2, stroke, 0f);
        }
    }

    // ---- small view helpers ----------------------------------------------------
    private static LinearLayout.LayoutParams lp(int w, int h, float weight) {
        return new LinearLayout.LayoutParams(w, h, weight);
    }

    private static LinearLayout.LayoutParams lpm(int w, int h, float weight, float l, float t, float r, float b) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(w, h, weight);
        p.setMargins(d(l), d(t), d(r), d(b));
        return p;
    }

    private static TextView tv(Activity a, String s, float units, int color, boolean bold) {
        TextView t = new TextView(a);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_PX, d(units));
        t.setTextColor(color);
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        t.setIncludeFontPadding(false);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private static TextView button(Activity a, String label, float units, float padH, float padV,
                                   float radius, final String action) {
        TextView t = tv(a, label, units, TEXT, true);
        t.setGravity(Gravity.CENTER);
        t.setPadding(d(padH), d(padV), d(padH), d(padV + 2));
        raise(t, buttonBase(), radius);
        if (action != null) {
            t.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { act(action, ""); }
            });
        }
        return t;
    }

    private static Icon iconButton(Activity a, int kind, float box, float radius, final String action) {
        Icon i = new Icon(a, kind);
        raise(i, buttonBase(), radius);
        i.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act(action, ""); }
        });
        return i;
    }

    // ---- show / hide ------------------------------------------------------------
    private static Activity findActivity() {
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Object thread = at.getMethod("currentActivityThread").invoke(null);
            java.lang.reflect.Field f = at.getDeclaredField("mActivities");
            f.setAccessible(true);
            java.util.Map<?, ?> map = (java.util.Map<?, ?>) f.get(thread);
            if (map == null) return null;
            Activity fallback = null;
            for (Object rec : map.values()) {
                java.lang.reflect.Field act = rec.getClass().getDeclaredField("activity");
                act.setAccessible(true);
                Activity a = (Activity) act.get(rec);
                if (a == null) continue;
                java.lang.reflect.Field paused = rec.getClass().getDeclaredField("paused");
                paused.setAccessible(true);
                if (!paused.getBoolean(rec)) return a;
                fallback = a;
            }
            return fallback;
        } catch (Throwable ignored) { }
        return null;
    }

    private static void showUi() {
        try {
            Activity a = findActivity();
            if (a == null) return;
            if (card != null && hostActivity == a) {
                card.setVisibility(View.VISIBLE);
                ensureGeometry();
                applyState(lastState);
                return;
            }
            if (card != null) removeCard();
            hostActivity = a;
            buildCard(a);
            applyRows(lastRows);
            applyState(lastState);
        } catch (Throwable t) {
            showToast("LeviTunes Dex UI error: " + t);
        }
    }

    private static void removeCard() {
        try {
            if (accentAnim != null) accentAnim.cancel();
            if (card != null && card.getParent() instanceof ViewGroup)
                ((ViewGroup) card.getParent()).removeView(card);
        } catch (Throwable ignored) { }
        card = null;
        menuLayer = null;
        menuSig = "";
        accentViews.clear();
        queueList = null; queueAdapter = null; queueLabel = null;
        lastCv = "\u0000";   // the next state sets the cover and the accent again
    }

    private static void hideUi() {
        try {
            dismissMenu();
            if (card != null) card.setVisibility(View.GONE);
            Activity a = hostActivity;
            if (a != null && searchBox != null) {
                InputMethodManager im = (InputMethodManager) a.getSystemService(
                        Activity.INPUT_METHOD_SERVICE);
                if (im != null) im.hideSoftInputFromWindow(searchBox.getWindowToken(), 0);
            }
        } catch (Throwable ignored) { }
    }

    /** Card size and place from the native panel rect (permille of the screen). */
    private static void ensureGeometry() {
        Activity a = hostActivity;
        if (a == null || card == null) return;
        android.util.DisplayMetrics dm = a.getResources().getDisplayMetrics();
        int w = Math.round(dm.widthPixels * gw / 1000f);
        int h = Math.round(dm.heightPixels * gh / 1000f);
        float dens = dm.density;
        w = Math.max(w, Math.round((big ? 420 : 300) * dens));
        h = Math.max(h, Math.round((big ? 250 : 230) * dens));
        w = Math.min(w, dm.widthPixels);
        h = Math.min(h, dm.heightPixels);
        float newU = Math.min(w / (big ? 760f : 560f), h / (big ? 470f : 410f));
        newU = Math.max(newU, dens * 0.62f);
        if (builtLook != look || builtBig != big || Math.abs(newU - U) / U > 0.04f) {
            // scale or look changed: build again at the new size
            removeCard();
            U = newU;
            buildCard(a);
            applyRows(lastRows);
            applyState(lastState);
            return;
        }
        int x = Math.round(dm.widthPixels * gx / 1000f);
        int y = Math.round(dm.heightPixels * gy / 1000f);
        x = Math.max(0, Math.min(x, dm.widthPixels - w));
        y = Math.max(0, Math.min(y, dm.heightPixels - h));
        if (card.getLayoutParams() instanceof FrameLayout.LayoutParams) {
            FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) card.getLayoutParams();
            if (p.width != w || p.height != h || p.leftMargin != x || p.topMargin != y) {
                p.width = w; p.height = h; p.leftMargin = x; p.topMargin = y;
                card.setLayoutParams(p);
            }
        }
    }

    private static void buildCard(Activity a) {
        android.util.DisplayMetrics dm = a.getResources().getDisplayMetrics();
        int w = Math.min(dm.widthPixels, Math.max(Math.round(dm.widthPixels * gw / 1000f), Math.round((big ? 420 : 300) * dm.density)));
        int h = Math.min(dm.heightPixels, Math.max(Math.round(dm.heightPixels * gh / 1000f), Math.round((big ? 250 : 230) * dm.density)));
        U = Math.max(Math.min(w / (big ? 760f : 560f), h / (big ? 470f : 410f)), dm.density * 0.62f);
        builtLook = look;
        builtBig = big;
        builtW = w;
        builtH = h;
        accentViews.clear();
        build(a);
        ViewGroup content = (ViewGroup) a.findViewById(android.R.id.content);
        if (content == null) content = (ViewGroup) a.getWindow().getDecorView();
        int x = Math.max(0, Math.min(Math.round(dm.widthPixels * gx / 1000f), dm.widthPixels - w));
        int y = Math.max(0, Math.min(Math.round(dm.heightPixels * gy / 1000f), dm.heightPixels - h));
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(w, h, Gravity.TOP | Gravity.LEFT);
        p.leftMargin = x;
        p.topMargin = y;
        content.addView(card, p);
        if (fab != null && fab.getParent() == content) {   // keep the button above the card
            content.removeView(fab);
            content.addView(fab, fab.getLayoutParams());
        }
    }

    // ---- build the card -----------------------------------------------------------
    private static void build(final Activity a) {
        card = new FrameLayout(a);
        card.setClickable(true);   // the card swallows its own touches
        LinearLayout root = new LinearLayout(a);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(d(14), d(11), d(14), d(12));
        root.setBackground(new Rim(d(20)));
        accentViews.add(root);
        card.addView(root, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // ---- header (same as the native panel: logo tile, title, state pill)
        LinearLayout header = new LinearLayout(a);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        Logo logo = new Logo(a);
        accentViews.add(logo);
        header.addView(logo, lpm(d(38), d(38), 0f, 0, 0, 10, 0));
        LinearLayout titles = new LinearLayout(a);
        titles.setOrientation(LinearLayout.VERTICAL);
        titles.addView(tv(a, "LeviTunes", 17, TEXT, true));
        subtitleView = tv(a, "", 9.5f, MUTED, false);
        titles.addView(subtitleView, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 2, 0, 0));
        header.addView(titles, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        LinearLayout pill = new LinearLayout(a);
        pill.setOrientation(LinearLayout.HORIZONTAL);
        pill.setGravity(Gravity.CENTER);
        pill.setMinimumWidth(d(96));
        pill.setPadding(d(14), d(6), d(14), d(6));
        pill.setBackground(new Surface(d(16), 0));
        pillDot = new Icon(a, DOT);
        pillDot.scale = 0.9f;
        pillDot.useAccent = true;
        accentViews.add(pillDot);
        pill.addView(pillDot, lpm(d(9), d(9), 0f, 0, 0, 7, 0));
        pillText = tv(a, "Idle", 11, MUTED, false);
        pill.addView(pillText);
        header.addView(pill, lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        root.addView(header, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        header.setClickable(true);
        header.setOnTouchListener(new HeaderDrag());

        // ---- search row + list
        final LinearLayout row = makeSearchRow(a);
        root.addView(row, lpm(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 9, 0, 8));
        root.addView(makeList(a), lp(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        if (big) { buildLargeBody(a, root, row); return; }
        // ---- now playing strip: two rows, like the native panel
        LinearLayout strip = new LinearLayout(a);
        strip.setOrientation(LinearLayout.VERTICAL);
        strip.setPadding(d(10), d(7), d(10), d(6));
        strip.setBackground(new Surface(d(15), 1));

        LinearLayout nowRow = new LinearLayout(a);
        nowRow.setOrientation(LinearLayout.HORIZONTAL);
        nowRow.setGravity(Gravity.CENTER_VERTICAL);
        nowCover = new CoverView(a, 7);
        nowRow.addView(nowCover, lpm(d(38), d(38), 0f, 0, 0, 9, 0));
        LinearLayout names = new LinearLayout(a);
        names.setOrientation(LinearLayout.VERTICAL);
        titleView = tv(a, "Choose a song", 14, TEXT, false);
        artistView = tv(a, "LeviTunes", 10.5f, MUTED, false);
        names.addView(titleView);
        names.addView(artistView, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 3, 0, 0));
        nowRow.addView(names, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        LinearLayout tags = new LinearLayout(a);
        tags.setOrientation(LinearLayout.VERTICAL);
        tags.setGravity(Gravity.CENTER);
        radioBtn = tag(a, "RADIO", "radio");
        saveBtn = tag(a, "SAVE", "save");
        saveBtn.setVisibility(View.GONE);
        lyrBtn = tag(a, "LYRICS", "lyr");
        tags.addView(radioBtn);
        tags.addView(saveBtn);
        tags.addView(lyrBtn);
        nowRow.addView(tags, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 4, 0, 4, 0));

        shufIcon = flat(a, SHUF, "shuf");
        Icon prev = flat(a, PREV, "prev");
        playIcon = new Icon(a, PLAY);
        playIcon.scale = 0.5f;
        playIcon.color = 0xFF08221A;
        Raised pr = raise(playIcon, buttonBase(), 21);
        pr.filled = true;
        playIcon.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act("play", ""); }
        });
        Icon next = flat(a, NEXT, "next");
        loopIcon = flat(a, LOOP, "loop");
        nowRow.addView(shufIcon, lp(d(32), d(36), 0f));
        nowRow.addView(prev, lp(d(32), d(36), 0f));
        nowRow.addView(playIcon, lpm(d(46), d(42), 0f, 2, 0, 2, 0));
        nowRow.addView(next, lp(d(32), d(36), 0f));
        nowRow.addView(loopIcon, lp(d(32), d(36), 0f));
        strip.addView(nowRow, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        LinearLayout seekRow = new LinearLayout(a);
        seekRow.setOrientation(LinearLayout.HORIZONTAL);
        seekRow.setGravity(Gravity.CENTER_VERTICAL);
        curTime = tv(a, "0:00", 9.5f, MUTED, false);
        seekRow.addView(curTime);
        seekBar = new Slim(a);
        seekBar.max = 1000;
        seekBar.listener = new SlimListener() {
            public void onStart() { seeking = true; }
            public void onChange(int v, boolean user) { }
            public void onStop(int v) { seeking = false; act("seek", String.valueOf(v)); }
        };
        accentViews.add(seekBar);
        seekRow.addView(seekBar, lpm(0, d(20), 1f, 4, 0, 4, 0));
        durTime = tv(a, "0:00", 9.5f, MUTED, false);
        seekRow.addView(durTime, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 0, 10, 0));
        speakerIcon = new Icon(a, SPEAKER);
        speakerIcon.color = MUTED;
        speakerIcon.scale = 0.78f;
        speakerIcon.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act("mute", ""); }
        });
        seekRow.addView(speakerIcon, lp(d(24), d(24), 0f));
        volumeBar = new Slim(a);
        volumeBar.max = 100;
        volumeBar.progress = 80;
        volumeBar.listener = new SlimListener() {
            public void onStart() { volumeDragging = true; }
            public void onChange(int v, boolean user) {
                if (user) { lastUserVolumeMs = System.currentTimeMillis(); act("vol", String.valueOf(v)); }
            }
            public void onStop(int v) { volumeDragging = false; }
        };
        accentViews.add(volumeBar);
        seekRow.addView(volumeBar, lp(d(130), d(22), 0f));
        strip.addView(seekRow, lpm(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 2, 0, 0));
        root.addView(strip, lpm(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 8, 0, 0));
    }


    /** Drag the card by its header; a double tap puts it back in the middle. */
    private static final class HeaderDrag implements View.OnTouchListener {
        float downX, downY;
        int startL, startT;
        boolean moved;
        long lastTapMs, lastSendMs;

        public boolean onTouch(View v, MotionEvent e) {
            if (card == null || !(card.getLayoutParams() instanceof FrameLayout.LayoutParams)) return false;
            FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) card.getLayoutParams();
            android.util.DisplayMetrics dm = card.getResources().getDisplayMetrics();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    downX = e.getRawX(); downY = e.getRawY();
                    startL = p.leftMargin; startT = p.topMargin;
                    moved = false;
                    return true;
                case MotionEvent.ACTION_MOVE: {
                    float dx = e.getRawX() - downX, dy = e.getRawY() - downY;
                    if (!moved && Math.abs(dx) + Math.abs(dy) < 8 * dm.density) return true;
                    moved = true;
                    int x = Math.max(0, Math.min(Math.round(startL + dx), dm.widthPixels - p.width));
                    int y = Math.max(0, Math.min(Math.round(startT + dy), dm.heightPixels - p.height));
                    p.leftMargin = x; p.topMargin = y;
                    card.setLayoutParams(p);
                    long now = System.currentTimeMillis();
                    dragHoldUntil = now + 600;
                    gx = Math.round(x * 1000f / dm.widthPixels);
                    gy = Math.round(y * 1000f / dm.heightPixels);
                    if (now - lastSendMs > 50) { lastSendMs = now; act("drag", gx + "," + gy); }
                    return true;
                }
                case MotionEvent.ACTION_UP:
                    if (moved) {
                        act("drag", gx + "," + gy);
                        act("dragend", "");
                        lastTapMs = 0;
                    } else {
                        long now = System.currentTimeMillis();
                        if (now - lastTapMs < 350) { act("dragreset", ""); lastTapMs = 0; dragHoldUntil = 0; }
                        else lastTapMs = now;
                    }
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    if (moved) act("dragend", "");
                    return true;
            }
            return true;
        }
    }

    private static LinearLayout makeSearchRow(Activity a) {
        LinearLayout row = new LinearLayout(a);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout field = new LinearLayout(a);
        field.setOrientation(LinearLayout.HORIZONTAL);
        field.setGravity(Gravity.CENTER_VERTICAL);
        field.setBackground(new Surface(d(18), 3));
        field.setPadding(d(12), 0, d(8), 0);
        Icon mag = new Icon(a, SEARCH);
        mag.color = 0xFFC3CAD6;
        mag.scale = 0.9f;
        field.addView(mag, lp(d(18), d(18), 0f));
        searchBox = new EditText(a);
        searchBox.setSingleLine(true);
        searchBox.setTextSize(TypedValue.COMPLEX_UNIT_PX, d(12.5f));
        searchBox.setTextColor(TEXT);
        searchBox.setHintTextColor(0xFF8A93A3);
        searchBox.setBackground(null);
        searchBox.setIncludeFontPadding(false);
        searchBox.setPadding(d(8), 0, d(4), 0);
        searchBox.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        searchBox.setHorizontallyScrolling(true);
        searchBox.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence s, int st, int c, int af) { }
            public void onTextChanged(CharSequence s, int st, int b, int c) { }
            public void afterTextChanged(android.text.Editable e) {
                if (clearIcon != null)
                    clearIcon.setVisibility(e != null && e.length() > 0 ? View.VISIBLE : View.GONE);
                if (!applyingText) act("type", e == null ? "" : e.toString());
            }
        });
        searchBox.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int actionId, android.view.KeyEvent ev) {
                submitSearch();
                return true;
            }
        });
        field.addView(searchBox, lp(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f));
        clearIcon = new Icon(a, CLEAR);
        clearIcon.color = 0xFFC3CAD6;
        clearIcon.scale = 0.7f;
        clearIcon.setVisibility(View.GONE);
        clearIcon.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                searchBox.setText("");
                act("submit", "");
            }
        });
        field.addView(clearIcon, lp(d(26), d(26), 0f));
        row.addView(field, lp(0, d(38), 1f));

        LinearLayout src = new LinearLayout(a);
        src.setOrientation(LinearLayout.HORIZONTAL);
        src.setGravity(Gravity.CENTER_VERTICAL);
        src.setPadding(d(13), 0, d(9), d(2));
        raise(src, buttonBase(), 19);
        srcDot = new Icon(a, DOT);
        srcDot.useAccent = true;
        srcDot.scale = 0.9f;
        accentViews.add(srcDot);
        src.addView(srcDot, lpm(d(9), d(9), 0f, 0, 0, 6, 0));
        sourceText = tv(a, "All music", 11.5f, TEXT, false);
        src.addView(sourceText);
        Icon arrow = new Icon(a, TRI);
        arrow.color = 0xFFC3CAD6;
        arrow.scale = 0.9f;
        src.addView(arrow, lpm(d(18), d(18), 0f, 8, 0, 0, 0));
        src.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act("src", ""); }
        });
        row.addView(src, lpm(ViewGroup.LayoutParams.WRAP_CONTENT, d(38), 0f, 8, 0, 0, 0));

        LinearLayout go = new LinearLayout(a);
        go.setOrientation(LinearLayout.HORIZONTAL);
        go.setGravity(Gravity.CENTER_VERTICAL);
        go.setPadding(d(12), 0, d(14), d(2));
        raise(go, buttonBase(), 19);
        Icon goIcon = new Icon(a, SEARCH);
        goIcon.useAccent = true;
        goIcon.scale = 0.9f;
        accentViews.add(goIcon);
        go.addView(goIcon, lpm(d(18), d(18), 0f, 0, 0, 6, 0));
        actionText = tv(a, "Search", 11.5f, accent, false);
        searchLabel = actionText;
        go.addView(actionText);
        go.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { submitSearch(); }
        });
        row.addView(go, lpm(ViewGroup.LayoutParams.WRAP_CONTENT, d(38), 0f, 8, 0, 0, 0));
        return row;
    }

    private static ListView makeList(Activity a) {
        adapter = new RowAdapter(a, 46, 38, false);
        listView = new ListView(a);
        listView.setAdapter(adapter);
        listView.setDivider(null);
        listView.setDividerHeight(0);
        listView.setSelector(new ColorDrawable(Color.TRANSPARENT));
        listView.setCacheColorHint(Color.TRANSPARENT);
        listView.setVerticalScrollBarEnabled(true);
        listView.setScrollBarSize(Math.max(2, d(2.5f)));
        listView.setOverScrollMode(View.OVER_SCROLL_NEVER);
        listView.setBackground(new Surface(d(14), 0));
        listView.setPadding(0, d(3), 0, d(3));
        listView.setClipToPadding(false);
        listView.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            public void onItemClick(AdapterView<?> p, View v, int pos, long id) {
                act("row", String.valueOf(pos));
            }
        });
        return listView;
    }

    /** Large layout: now playing + Up next on the left, search + songs on the right. */
    private static void buildLargeBody(final Activity a, LinearLayout root, LinearLayout searchRow) {
        LinearLayout body = new LinearLayout(a);
        body.setOrientation(LinearLayout.HORIZONTAL);
        root.addView(body, lpm(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f, 0, 9, 0, 0));

        // ---- left column
        LinearLayout left = new LinearLayout(a);
        left.setOrientation(LinearLayout.VERTICAL);
        body.addView(left, lpm(d(246), ViewGroup.LayoutParams.MATCH_PARENT, 0f, 0, 0, 10, 0));

        LinearLayout now = new LinearLayout(a);
        now.setOrientation(LinearLayout.VERTICAL);
        now.setPadding(d(10), d(9), d(10), d(7));
        now.setBackground(new Surface(d(15), 1));

        LinearLayout top = new LinearLayout(a);
        top.setOrientation(LinearLayout.HORIZONTAL);
        top.setGravity(Gravity.CENTER_VERTICAL);
        nowCover = new CoverView(a, 10);
        top.addView(nowCover, lpm(d(84), d(84), 0f, 0, 0, 10, 0));
        LinearLayout names = new LinearLayout(a);
        names.setOrientation(LinearLayout.VERTICAL);
        titleView = tv(a, "Choose a song", 14, TEXT, false);
        artistView = tv(a, "LeviTunes", 10.5f, MUTED, false);
        names.addView(titleView);
        names.addView(artistView, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 3, 0, 0));
        LinearLayout tags = new LinearLayout(a);
        tags.setOrientation(LinearLayout.HORIZONTAL);
        radioBtn = tag(a, "RADIO", "radio");
        saveBtn = tag(a, "SAVE", "save");
        saveBtn.setVisibility(View.GONE);
        lyrBtn = tag(a, "LYRICS", "lyr");
        tags.addView(radioBtn);
        tags.addView(saveBtn);
        tags.addView(lyrBtn);
        names.addView(tags, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, -6, 5, 0, 0));
        top.addView(names, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        now.addView(top, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        LinearLayout seekRow = new LinearLayout(a);
        seekRow.setOrientation(LinearLayout.HORIZONTAL);
        seekRow.setGravity(Gravity.CENTER_VERTICAL);
        curTime = tv(a, "0:00", 9.5f, MUTED, false);
        seekRow.addView(curTime);
        seekBar = new Slim(a);
        seekBar.max = 1000;
        seekBar.listener = new SlimListener() {
            public void onStart() { seeking = true; }
            public void onChange(int v, boolean user) { }
            public void onStop(int v) { seeking = false; act("seek", String.valueOf(v)); }
        };
        accentViews.add(seekBar);
        seekRow.addView(seekBar, lpm(0, d(20), 1f, 4, 0, 4, 0));
        durTime = tv(a, "0:00", 9.5f, MUTED, false);
        seekRow.addView(durTime);
        now.addView(seekRow, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        LinearLayout tr = new LinearLayout(a);
        tr.setOrientation(LinearLayout.HORIZONTAL);
        tr.setGravity(Gravity.CENTER);
        shufIcon = flat(a, SHUF, "shuf");
        Icon prev = flat(a, PREV, "prev");
        playIcon = new Icon(a, PLAY);
        playIcon.scale = 0.5f;
        playIcon.color = 0xFF08221A;
        Raised pr = raise(playIcon, buttonBase(), 21);
        pr.filled = true;
        playIcon.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act("play", ""); }
        });
        Icon next = flat(a, NEXT, "next");
        loopIcon = flat(a, LOOP, "loop");
        tr.addView(shufIcon, lp(d(32), d(34), 0f));
        tr.addView(prev, lp(d(32), d(34), 0f));
        tr.addView(playIcon, lpm(d(46), d(42), 0f, 3, 0, 3, 0));
        tr.addView(next, lp(d(32), d(34), 0f));
        tr.addView(loopIcon, lp(d(32), d(34), 0f));
        now.addView(tr, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        LinearLayout volRow = new LinearLayout(a);
        volRow.setOrientation(LinearLayout.HORIZONTAL);
        volRow.setGravity(Gravity.CENTER_VERTICAL);
        speakerIcon = new Icon(a, SPEAKER);
        speakerIcon.color = MUTED;
        speakerIcon.scale = 0.78f;
        speakerIcon.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act("mute", ""); }
        });
        volRow.addView(speakerIcon, lp(d(24), d(24), 0f));
        volumeBar = new Slim(a);
        volumeBar.max = 100;
        volumeBar.progress = 80;
        volumeBar.listener = new SlimListener() {
            public void onStart() { volumeDragging = true; }
            public void onChange(int v, boolean user) {
                if (user) { lastUserVolumeMs = System.currentTimeMillis(); act("vol", String.valueOf(v)); }
            }
            public void onStop(int v) { volumeDragging = false; }
        };
        accentViews.add(volumeBar);
        volRow.addView(volumeBar, lp(0, d(22), 1f));
        now.addView(volRow, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        left.addView(now, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        queueLabel = tv(a, "Up next", 10.5f, MUTED, true);
        left.addView(queueLabel, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 4, 7, 0, 4));
        queueAdapter = new RowAdapter(a, 40, 30, true);
        queueList = new ListView(a);
        queueList.setAdapter(queueAdapter);
        queueList.setDivider(null);
        queueList.setDividerHeight(0);
        queueList.setSelector(new ColorDrawable(Color.TRANSPARENT));
        queueList.setCacheColorHint(Color.TRANSPARENT);
        queueList.setVerticalScrollBarEnabled(true);
        queueList.setOverScrollMode(View.OVER_SCROLL_NEVER);
        queueList.setBackground(new Surface(d(14), 0));
        queueList.setPadding(0, d(2), 0, d(2));
        queueList.setClipToPadding(false);
        queueList.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            public void onItemClick(AdapterView<?> p, View v, int pos, long id) {
                act("qrow", String.valueOf(pos));
            }
        });
        left.addView(queueList, lp(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        // ---- right column
        LinearLayout right = new LinearLayout(a);
        right.setOrientation(LinearLayout.VERTICAL);
        body.addView(right, lp(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f));
        ((ViewGroup) searchRow.getParent()).removeView(searchRow);
        right.addView(searchRow, lpm(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 0, 0, 8));
        ViewGroup old = (ViewGroup) listView.getParent();
        if (old != null) old.removeView(listView);
        right.addView(listView, lp(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
    }

    /** Small text-only label button (SAVE / LYRICS / RADIO). */
    private static TextView tag(Activity a, String label, final String action) {
        TextView t = tv(a, label, 8.5f, MUTED, true);
        t.setGravity(Gravity.CENTER);
        t.setPadding(d(6), d(3), d(6), d(3));
        t.setClickable(true);
        t.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act(action, ""); }
        });
        return t;
    }

    /** Flat icon button (no card), like the native transport buttons. */
    private static Icon flat(Activity a, int kind, final String action) {
        Icon i = new Icon(a, kind);
        i.scale = 0.62f;
        i.setClickable(true);
        i.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act(action, ""); }
        });
        return i;
    }

    private static void submitSearch() {
        try {
            String q = searchBox.getText() == null ? "" : searchBox.getText().toString();
            act("submit", q);
            Activity a = hostActivity;
            if (a != null) {
                InputMethodManager im = (InputMethodManager) a.getSystemService(
                        Activity.INPUT_METHOD_SERVICE);
                if (im != null) im.hideSoftInputFromWindow(searchBox.getWindowToken(), 0);
            }
        } catch (Throwable ignored) { }
    }

    // ---- rows -----------------------------------------------------------------
    private static final class RowHolder {
        TextView title, sub;
        CoverView cover;
        Icon dots;
        RowBg bg;
        boolean sel;
    }

    private static final class RowAdapter extends BaseAdapter {
        final Activity a;
        String[] title = new String[0];
        String[] sub = new String[0];
        String[] cov = new String[0];
        boolean[] sel = new boolean[0];
        final int rowH, cvSize;
        final boolean queue;

        RowAdapter(Activity act, int rowH, int cvSize, boolean queue) {
            a = act; this.rowH = rowH; this.cvSize = cvSize; this.queue = queue;
        }

        public int getCount() { return title.length; }
        public Object getItem(int i) { return title[i]; }
        public long getItemId(int i) { return i; }

        public View getView(final int position, View convert, ViewGroup parent) {
            RowHolder h;
            View root = convert;
            if (root == null || !(root.getTag() instanceof RowHolder)) {
                FrameLayout outer = new FrameLayout(a);
                outer.setPadding(d(5), d(1.5f), d(5), d(1.5f));
                LinearLayout inner = new LinearLayout(a);
                inner.setOrientation(LinearLayout.HORIZONTAL);
                inner.setGravity(Gravity.CENTER_VERTICAL);
                inner.setPadding(d(9), d(4), d(2), d(4));
                h = new RowHolder();
                h.bg = new RowBg();
                inner.setBackground(h.bg);
                h.cover = new CoverView(a, queue ? 6 : 8);
                inner.addView(h.cover, lpm(d(cvSize), d(cvSize), 0f, 0, 0, 10, 0));
                LinearLayout col = new LinearLayout(a);
                col.setOrientation(LinearLayout.VERTICAL);
                h.title = tv(a, "", 13.5f, TEXT, false);
                h.sub = tv(a, "", 10, MUTED, false);
                col.addView(h.title);
                col.addView(h.sub, lpm(ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT, 0f, 0, 3, 0, 0));
                inner.addView(col, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
                h.dots = new Icon(a, DOTS);
                h.dots.color = MUTED;
                h.dots.scale = 0.62f;
                h.dots.setVisibility(queue ? View.GONE : View.VISIBLE);
                inner.addView(h.dots, lp(d(32), d(38), 0f));
                outer.addView(inner, new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, d(rowH)));
                outer.setTag(h);
                root = outer;
            } else {
                h = (RowHolder) root.getTag();
            }
            h.sel = sel[position];
            h.bg.sel = h.sel;
            h.title.setText(title[position]);
            h.sub.setText(sub[position]);
            h.title.setTextColor(h.sel ? accent : TEXT);
            h.title.setTypeface(Typeface.DEFAULT);
            h.cover.overlay = h.sel;
            h.cover.overlayMoves = h.sel && playing;
            h.cover.set(cov[position]);
            ((View) h.title.getParent().getParent()).invalidate();
            h.dots.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { act("rowmenu", String.valueOf(position)); }
            });
            return root;
        }
    }

    private static void applyRows(String json) {
        if (adapter == null || json == null) return;
        if (json.equals(lastRows) && adapter.getCount() > 0) return;
        lastRows = json;
        try {
            JSONArray arr;
            JSONArray qarr = null;
            if (json.startsWith("{")) {
                JSONObject top = new JSONObject(json);
                arr = top.optJSONArray("r");
                qarr = top.optJSONArray("q");
                if (arr == null) arr = new JSONArray();
            } else {
                arr = new JSONArray(json);
            }
            int first = listView.getFirstVisiblePosition();
            fillAdapter(adapter, arr);
            if (first > 0 && first < adapter.getCount()) listView.setSelection(first);
            if (queueAdapter != null) {
                fillAdapter(queueAdapter, qarr == null ? new JSONArray() : qarr);
                if (queueLabel != null) {
                    int qn = queueAdapter.getCount();
                    queueLabel.setText(qn == 0 ? "Up next - empty" : "Up next - " + qn);
                }
            }
        } catch (Throwable ignored) { }
    }

    private static void fillAdapter(RowAdapter ad, JSONArray arr) throws Exception {
        int n = arr.length();
        String[] t = new String[n];
        String[] s = new String[n];
        String[] c = new String[n];
        boolean[] sel = new boolean[n];
        for (int i = 0; i < n; i++) {
            JSONObject o = arr.getJSONObject(i);
            t[i] = o.optString("t", "");
            s[i] = o.optString("a", "");
            c[i] = o.optString("c", "");
            sel[i] = o.optInt("s", 0) != 0;
        }
        ad.title = t;
        ad.sub = s;
        ad.cov = c;
        ad.sel = sel;
        ad.notifyDataSetChanged();
    }

    // ---- accent from the cover ---------------------------------------------------
    private static int accentFrom(Bitmap b) {
        try {
            Bitmap s = Bitmap.createScaledBitmap(b, 24, 24, true);
            float sx = 0, sy = 0, sw = 0, ss = 0;
            float[] hsv = new float[3];
            for (int y = 0; y < 24; y++) {
                for (int x = 0; x < 24; x++) {
                    Color.colorToHSV(s.getPixel(x, y), hsv);
                    float wgt = hsv[1] * hsv[2] * hsv[2];
                    if (hsv[2] < 0.18f) wgt = 0;
                    double rad = Math.toRadians(hsv[0]);
                    sx += Math.cos(rad) * wgt;
                    sy += Math.sin(rad) * wgt;
                    sw += wgt;
                    ss += hsv[1] * wgt;
                }
            }
            if (sw < 1.2f) return MINT;   // grey or dark cover
            float hue = (float) Math.toDegrees(Math.atan2(sy, sx));
            if (hue < 0) hue += 360f;
            float sat = Math.max(0.45f, Math.min(0.85f, ss / sw * 1.15f));
            return brighten(Color.HSVToColor(new float[] {hue, sat, 0.97f}));
        } catch (Throwable t) {
            return MINT;
        }
    }

    /** Lifts dark hues (blue, purple) until text in that colour is easy to read. */
    private static int brighten(int c) {
        for (int i = 0; i < 12; i++) {
            float lum = (0.2126f * Color.red(c) + 0.7152f * Color.green(c) + 0.0722f * Color.blue(c)) / 255f;
            if (lum >= 0.62f) break;
            c = Color.rgb(Color.red(c) + (255 - Color.red(c)) / 6,
                          Color.green(c) + (255 - Color.green(c)) / 6,
                          Color.blue(c) + (255 - Color.blue(c)) / 6);
        }
        return c;
    }

    private static void setAccent(int target) {
        if (target == accent) return;
        if (accentAnim != null) accentAnim.cancel();
        accentAnim = ValueAnimator.ofObject(new ArgbEvaluator(), accent, target);
        accentAnim.setDuration(420);
        accentAnim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
            public void onAnimationUpdate(ValueAnimator v) {
                accent = (Integer) v.getAnimatedValue();
                paintAccent();
            }
        });
        accentAnim.start();
    }

    private static void paintAccent() {
        for (int i = 0; i < accentViews.size(); i++) accentViews.get(i).invalidate();
        if (listView != null) {
            for (int i = 0; i < listView.getChildCount(); i++) {
                View ch = listView.getChildAt(i);
                if (ch.getTag() instanceof RowHolder) {
                    RowHolder h = (RowHolder) ch.getTag();
                    if (h.sel) h.title.setTextColor(accent);
                    ch.invalidate();
                    ((ViewGroup) ch).getChildAt(0).invalidate();
                }
            }
        }
        if (pillDot != null) pillDot.invalidate();
        if (radioBtn != null) radioBtn.setTextColor(radioOn ? accent : MUTED);
        if (lyrBtn != null) lyrBtn.setTextColor(lyrOn ? accent : MUTED);
        if (searchLabel != null) searchLabel.setTextColor(accent);
    }

    private static void onCoversChanged() {
        if (adapter != null) adapter.notifyDataSetChanged();
        if (queueAdapter != null) queueAdapter.notifyDataSetChanged();
        if (nowCover != null) {
            nowCover.refresh();
            Bitmap b = nowCover.bitmap();
            setAccent(b != null ? accentFrom(b) : MINT);
        }
    }


    // ---- the round headphones button ----------------------------------------------
    private static final class Fab extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rf = new RectF();
        boolean pressed, moved;
        float downX, downY;
        int startL, startT;
        long lastSendMs;

        Fab(Activity a) { super(a); setClickable(true); }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float r = Math.min(w, h) / 2f - Math.max(2f, w * 0.04f);
            float cx = w / 2f, cy = h / 2f;
            int face = fabDark ? 0xF21B1E25 : 0xF2E9ECF2;
            int ring = fabDark ? 0x30FFFFFF : 0x40000000;
            int ink = fabActive ? (fabDark ? MINT : 0xFF12A56E) : (fabDark ? TEXT : 0xFF1B1E25);
            p.setStyle(Paint.Style.FILL);
            p.setColor(fabDark ? 0x66000000 : 0x33000000);
            c.drawCircle(cx + w * 0.02f, cy + w * 0.04f, r + 1f, p);
            p.setColor(ring);
            c.drawCircle(cx, cy, r, p);
            p.setColor(face);
            c.drawCircle(cx, cy, r - Math.max(1f, w * 0.02f), p);
            if (pressed) { p.setColor(fabDark ? 0x26FFFFFF : 0x26000000); c.drawCircle(cx, cy, r - 2f, p); }
            // headphones: band + two ear cups
            float s = r * 0.62f;
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeCap(Paint.Cap.ROUND);
            p.setStrokeWidth(Math.max(2f, r * 0.13f));
            p.setColor(ink);
            rf.set(cx - s, cy - s * 1.05f, cx + s, cy + s * 0.95f);
            c.drawArc(rf, 180f, 180f, false, p);
            p.setStyle(Paint.Style.FILL);
            float cw = s * 0.42f, ch = s * 0.78f;
            rf.set(cx - s - cw * 0.55f, cy - s * 0.1f, cx - s + cw * 0.45f, cy - s * 0.1f + ch);
            c.drawRoundRect(rf, cw * 0.4f, cw * 0.4f, p);
            rf.set(cx + s - cw * 0.45f, cy - s * 0.1f, cx + s + cw * 0.55f, cy - s * 0.1f + ch);
            c.drawRoundRect(rf, cw * 0.4f, cw * 0.4f, p);
            if (!fabActive && fabPlaying) {
                p.setColor(fabDark ? MINT : 0xFF12A56E);
                c.drawCircle(cx + r * 0.62f, cy - r * 0.62f, w * 0.085f, p);
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            if (!(getLayoutParams() instanceof FrameLayout.LayoutParams)) return false;
            FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) getLayoutParams();
            android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    downX = e.getRawX(); downY = e.getRawY();
                    startL = lp.leftMargin; startT = lp.topMargin;
                    pressed = true; moved = false;
                    invalidate();
                    return true;
                case MotionEvent.ACTION_MOVE: {
                    float dx = e.getRawX() - downX, dy = e.getRawY() - downY;
                    float th = Math.max(12f, lp.width * 0.2f);
                    if (!moved && dx * dx + dy * dy < th * th) return true;
                    moved = true;
                    int x = Math.max(0, Math.min(Math.round(startL + dx), dm.widthPixels - lp.width));
                    int y = Math.max(0, Math.min(Math.round(startT + dy), dm.heightPixels - lp.height));
                    lp.leftMargin = x; lp.topMargin = y;
                    setLayoutParams(lp);
                    long now = System.currentTimeMillis();
                    fabHoldUntil = now + 600;
                    fbx = Math.round(x * 1000f / dm.widthPixels);
                    fby = Math.round(y * 1000f / dm.heightPixels);
                    if (now - lastSendMs > 50) { lastSendMs = now; act("btndrag", fbx + "," + fby); }
                    return true;
                }
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    pressed = false;
                    invalidate();
                    if (moved) {
                        act("btndrag", fbx + "," + fby);
                        act("btnend", "");
                    } else if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                        act("btn", "");
                    }
                    return true;
            }
            return true;
        }
    }

    private static void removeFab() {
        try {
            if (fab != null && fab.getParent() instanceof ViewGroup)
                ((ViewGroup) fab.getParent()).removeView(fab);
        } catch (Throwable ignored) { }
        fab = null;
    }

    private static void applyButton(JSONObject o) {
        if (o.optInt("bn", 0) == 0) { removeFab(); return; }
        long now = System.currentTimeMillis();
        if (fab != null && (fab.getParent() == null || now - fabCheckMs > 1500)) {
            fabCheckMs = now;
            Activity cur = findActivity();
            if (fab.getParent() == null || (cur != null && fab.getContext() != cur)) removeFab();
        }
        if (fab == null) {
            Activity a = findActivity();
            if (a == null) return;
            fabCheckMs = now;
            fab = new Fab(a);
            ViewGroup content = (ViewGroup) a.findViewById(android.R.id.content);
            if (content == null) content = (ViewGroup) a.getWindow().getDecorView();
            content.addView(fab, new FrameLayout.LayoutParams(60, 60, Gravity.TOP | Gravity.LEFT));
        }
        fabPlaying = o.optInt("bp", 0) != 0;
        fabActive = o.optInt("ba", 0) != 0;
        fabDark = o.optInt("bk", 1) != 0;
        if (now >= fabHoldUntil) { fbx = o.optInt("bx", fbx); fby = o.optInt("by", fby); }
        fbd = o.optInt("bd", fbd);
        android.util.DisplayMetrics dm = fab.getResources().getDisplayMetrics();
        int dia = Math.max(Math.round(40 * dm.density), Math.round(dm.widthPixels * fbd / 1000f));
        dia = Math.min(dia, Math.min(dm.widthPixels, dm.heightPixels));
        int x = Math.max(0, Math.min(Math.round(dm.widthPixels * fbx / 1000f), dm.widthPixels - dia));
        int y = Math.max(0, Math.min(Math.round(dm.heightPixels * fby / 1000f), dm.heightPixels - dia));
        FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) fab.getLayoutParams();
        if (p.width != dia || p.height != dia || p.leftMargin != x || p.topMargin != y) {
            p.width = dia; p.height = dia; p.leftMargin = x; p.topMargin = y;
            fab.setLayoutParams(p);
        }
        fab.invalidate();
    }

    // ---- state -------------------------------------------------------------------
    private static boolean radioOn, lyrOn;

    private static String fmt(int ms) {
        if (ms < 0) ms = 0;
        int total = ms / 1000;
        int sec = total % 60;
        return (total / 60) + ":" + (sec < 10 ? "0" : "") + sec;
    }

    private static void applyState(String json) {
        try {
            JSONObject b = new JSONObject(json == null || json.length() == 0 ? "{}" : json);
            if (b.has("bn")) applyButton(b);
        } catch (Throwable ignored) { }
        if (card == null || titleView == null) return;
        try {
            JSONObject o = new JSONObject(json == null || json.length() == 0 ? "{}" : json);
            if (!o.has("t")) return;   // button-only update
            int lk = o.optInt("lk", look);
            if (lk < 0 || lk > 2) lk = 0;
            if (lk != look) {
                look = lk;
                ensureGeometry();   // builds again with the new look
                if (card == null) return;
            }
            boolean nb = o.optInt("sz", big ? 1 : 0) == 1;
            if (nb != big) {
                big = nb;
                gx = o.optInt("gx", gx); gy = o.optInt("gy", gy);
                gw = o.optInt("gw", gw); gh = o.optInt("gh", gh);
                ensureGeometry();   // builds again for the new size
                if (card == null) return;
            }
            int nx = o.optInt("gx", gx), ny = o.optInt("gy", gy);
            int nw = o.optInt("gw", gw), nh = o.optInt("gh", gh);
            if (System.currentTimeMillis() < dragHoldUntil) { nx = gx; ny = gy; }
            if (nx != gx || ny != gy || nw != gw || nh != gh) {
                gx = nx; gy = ny; gw = nw; gh = nh;
                ensureGeometry();
                if (card == null) return;
            }
            titleView.setText(o.optString("t", ""));
            artistView.setText(o.optString("a", ""));
            subtitleView.setText(o.optString("sub", ""));
            String chip = o.optString("chip", "Idle");
            pillText.setText(chip);
            pillDot.useAccent = "Playing".equals(chip) || "Loading".equals(chip);
            pillDot.color = 0xFF6F7888;
            pillDot.invalidate();
            pillText.setTextColor("Idle".equals(chip) ? MUTED : TEXT);
            sourceText.setText(o.optString("src", ""));
            actionText.setText(o.optString("act", ""));
            searchBox.setHint(o.optString("ph", "Search"));
            String q = o.optString("q", "");
            if (!searchBox.hasFocus() && !q.equals(searchBox.getText().toString())) {
                applyingText = true;
                searchBox.setText(q);
                applyingText = false;
            }
            String save = o.optString("save", "");
            saveBtn.setVisibility(save.length() > 0 ? View.VISIBLE : View.GONE);
            saveBtn.setText(save);
            saveBtn.setTextColor("SAVED".equals(save) ? accent : MUTED);

            playing = o.optInt("play", 0) != 0;
            playIcon.set(playing ? PAUSE : PLAY, 0xFF08221A, false);
            actionText.setTextColor(accent);
            boolean shuf = o.optInt("shuf", 0) != 0;
            loopMode = o.optInt("loop", 0);
            radioOn = o.optInt("radio", 0) != 0;
            lyrOn = o.optInt("lyr", 0) != 0;
            shufIcon.set(SHUF, shuf ? accent : TEXT, shuf);
            loopIcon.set(loopMode == 2 ? LOOP1 : LOOP, loopMode != 0 ? accent : TEXT, loopMode != 0);
            radioBtn.setTextColor(radioOn ? accent : MUTED);
            lyrBtn.setTextColor(lyrOn ? accent : MUTED);
            int dur = o.optInt("dur", 0);
            int pos = o.optInt("pos", 0);
            if (!seeking) {
                int perm = dur > 0 ? (int) ((long) pos * 1000L / (long) dur) : 0;
                seekBar.setProgressValue(perm);
                curTime.setText(fmt(pos));
            }
            durTime.setText(fmt(dur));
            int vol = o.optInt("vol", 80);
            if (!volumeDragging && System.currentTimeMillis() - lastUserVolumeMs > 800)
                volumeBar.setProgressValue(vol);
            speakerIcon.set(vol <= 0 ? MUTE : SPEAKER, MUTED, false);

            String cv = o.optString("cv", "");
            if (!cv.equals(lastCv)) {
                lastCv = cv;
                nowCover.set(cv);
                Bitmap b = nowCover.bitmap();
                setAccent(b != null ? accentFrom(b) : MINT);
            }

            int ts = o.optInt("ts", 0);
            if (lastToastSeq < 0) lastToastSeq = ts;
            if (ts != lastToastSeq) {
                lastToastSeq = ts;
                showToast(o.optString("tm", ""));
            }
            applyMenu(o.optJSONArray("menu"), o.optString("mt", ""));
        } catch (Throwable ignored) { }
    }

    private static void setLit(View v, boolean on) {
        Drawable bg = v.getBackground();
        if (bg instanceof Raised && ((Raised) bg).lit != on) {
            ((Raised) bg).lit = on;
            v.invalidate();
        }
    }

    // ---- row menu (drawn inside the card) ------------------------------------------
    private static void dismissMenu() {
        try {
            if (menuLayer != null && card != null) card.removeView(menuLayer);
        } catch (Throwable ignored) { }
        menuLayer = null;
        menuSig = "";
    }

    private static void applyMenu(JSONArray items, String title) {
        if (items == null || items.length() == 0) {
            if (menuLayer != null) dismissMenu();
            return;
        }
        StringBuilder sig = new StringBuilder(title);
        final String[] labels = new String[items.length()];
        for (int i = 0; i < labels.length; i++) {
            labels[i] = items.optString(i, "");
            sig.append('|').append(labels[i]);
        }
        if (menuLayer != null && sig.toString().equals(menuSig)) return;
        Activity a = hostActivity;
        if (a == null || card == null) return;
        if (menuLayer != null) dismissMenu();
        menuSig = sig.toString();

        FrameLayout scrim = new FrameLayout(a);
        scrim.setBackgroundColor(0x99000000);
        scrim.setClickable(true);
        scrim.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { act("menux", ""); }
        });
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(d(12), d(11), d(12), d(12));
        box.setBackground(new Surface(d(16), 2));
        box.setClickable(true);
        TextView head = tv(a, title, 12, MUTED, true);
        head.setPadding(d(2), 0, d(2), d(8));
        box.addView(head);
        for (int i = 0; i < labels.length; i++) {
            final int idx = i;
            TextView b = tv(a, labels[i], 12.5f, TEXT, true);
            b.setGravity(Gravity.CENTER_VERTICAL);
            b.setPadding(d(12), d(8), d(12), d(10));
            raise(b, buttonBase(), 12);
            b.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { act("menu", String.valueOf(idx)); }
            });
            box.addView(b, lpm(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                    0f, 0, 0, 0, 6));
        }
        FrameLayout.LayoutParams bp = new FrameLayout.LayoutParams(
                Math.round(builtW * 0.62f), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER);
        scrim.addView(box, bp);
        menuLayer = scrim;
        card.addView(scrim, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }
}
