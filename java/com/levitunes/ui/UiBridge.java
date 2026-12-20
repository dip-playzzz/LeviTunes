package com.levitunes.ui;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Application;
import android.content.DialogInterface;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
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
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;

/**
 * LeviTunes "Dex UI" (experiment): the panel as Android views.
 *
 * Native code owns all music logic. This class only shows the state it is given
 * (update / setRows) and reports taps as small text actions (takeAction).
 * Every call from native is safe to make from any thread.
 */
public final class UiBridge {
    private static final int ACCENT = 0xFF52E3A4;
    private static final int TEXT = 0xFFF2F4F8;
    private static final int MUTED = 0xFF9AA2B3;
    private static final int CARD = 0xE0161A21;
    private static final int CHIP = 0x26FFFFFF;

    private static Application app;
    private static Handler main;
    private static Activity hostActivity;
    private static FrameLayout card;
    private static boolean wantShown;

    private static TextView subtitleView, chipView, closeView;
    private static EditText searchBox;
    private static TextView sourceView, actionView;
    private static ListView listView;
    private static RowAdapter adapter;
    private static TextView titleView, artistView, saveView, timeView;
    private static SeekBar seekBar, volumeBar;
    private static TextView shufView, prevView, playView, nextView, loopView, radioView;
    private static boolean seeking, volumeDragging, applyingText;
    private static long lastUserVolumeMs;

    private static AlertDialog menuDialog;
    private static String menuSig = "";
    private static boolean closingMenuMyself;
    private static int lastToastSeq = -1;
    private static String lastRows = "";
    private static String lastState = "{}";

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
        lastState = json == null ? "{}" : json;
        if (main == null) return;
        main.post(new Runnable() { public void run() { applyState(lastState); } });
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

    // ---- helpers -----------------------------------------------------------
    private static void showToast(String msg) {
        try {
            if (app != null && msg != null && msg.length() > 0)
                Toast.makeText(app, msg, Toast.LENGTH_SHORT).show();
        } catch (Throwable ignored) { }
    }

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

    private static int dp(Activity a, float v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v,
                a.getResources().getDisplayMetrics());
    }

    private static GradientDrawable rounded(Activity a, int color, float radiusDp, int stroke) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(a, radiusDp));
        if (stroke != 0) d.setStroke(Math.max(1, dp(a, 1)), stroke);
        return d;
    }

    private static TextView text(Activity a, String s, float sp, int color, boolean bold) {
        TextView t = new TextView(a);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private static TextView chip(Activity a, String label, final String action) {
        TextView t = text(a, label, 11, TEXT, true);
        t.setGravity(Gravity.CENTER);
        t.setPadding(dp(a, 9), dp(a, 6), dp(a, 9), dp(a, 6));
        t.setBackground(rounded(a, CHIP, 12, 0));
        if (action != null) {
            t.setClickable(true);
            t.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { act(action, ""); }
            });
        }
        return t;
    }

    private static LinearLayout.LayoutParams lp(int w, int h, float weight) {
        return new LinearLayout.LayoutParams(w, h, weight);
    }

    // ---- build -------------------------------------------------------------
    private static void showUi() {
        try {
            Activity a = findActivity();
            if (a == null) return;
            if (card != null && hostActivity == a) {
                card.setVisibility(View.VISIBLE);
                applyState(lastState);
                return;
            }
            if (card != null) removeCard();
            hostActivity = a;
            build(a);
            ViewGroup content = (ViewGroup) a.findViewById(android.R.id.content);
            if (content == null) content = (ViewGroup) a.getWindow().getDecorView();
            android.util.DisplayMetrics dm = a.getResources().getDisplayMetrics();
            int w = Math.max(dp(a, 300), Math.min(dp(a, 470), (int) (dm.widthPixels * 0.46f)));
            w = Math.min(w, dm.widthPixels - dp(a, 16));
            int h = Math.min(dp(a, 330), (int) (dm.heightPixels * 0.90f));
            FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(w, h, Gravity.CENTER);
            content.addView(card, p);
            applyRows(lastRows);
            applyState(lastState);
        } catch (Throwable t) {
            showToast("LeviTunes Dex UI error: " + t);
        }
    }

    private static void removeCard() {
        try {
            if (card != null && card.getParent() instanceof ViewGroup)
                ((ViewGroup) card.getParent()).removeView(card);
        } catch (Throwable ignored) { }
        card = null;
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

    private static void build(final Activity a) {
        card = new FrameLayout(a);
        card.setClickable(true);   // the card swallows its own touches
        LinearLayout root = new LinearLayout(a);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(a, 10), dp(a, 8), dp(a, 10), dp(a, 8));
        root.setBackground(rounded(a, CARD, 18, 0x33FFFFFF));
        card.addView(root, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // header
        LinearLayout header = new LinearLayout(a);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout titles = new LinearLayout(a);
        titles.setOrientation(LinearLayout.VERTICAL);
        titles.addView(text(a, "LeviTunes", 16, TEXT, true));
        subtitleView = text(a, "", 10, MUTED, false);
        titles.addView(subtitleView);
        header.addView(titles, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        chipView = chip(a, "Idle", null);
        header.addView(chipView, lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        closeView = chip(a, "X", "hide");
        LinearLayout.LayoutParams cl = lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f);
        cl.leftMargin = dp(a, 6);
        header.addView(closeView, cl);
        root.addView(header, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        // search row
        LinearLayout row = new LinearLayout(a);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, dp(a, 6), 0, dp(a, 6));
        searchBox = new EditText(a);
        searchBox.setSingleLine(true);
        searchBox.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        searchBox.setTextColor(TEXT);
        searchBox.setHintTextColor(MUTED);
        searchBox.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        searchBox.setBackground(rounded(a, 0x40000000, 14, 0));
        searchBox.setPadding(dp(a, 12), dp(a, 6), dp(a, 12), dp(a, 6));
        searchBox.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence s, int st, int c, int af) { }
            public void onTextChanged(CharSequence s, int st, int b, int c) { }
            public void afterTextChanged(android.text.Editable e) {
                if (!applyingText) act("type", e == null ? "" : e.toString());
            }
        });
        searchBox.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int actionId, android.view.KeyEvent ev) {
                submitSearch();
                return true;
            }
        });
        row.addView(searchBox, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        sourceView = chip(a, "All music", "src");
        LinearLayout.LayoutParams sl = lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f);
        sl.leftMargin = dp(a, 6);
        row.addView(sourceView, sl);
        actionView = chip(a, "Sort", null);
        actionView.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { submitSearch(); }
        });
        LinearLayout.LayoutParams al = lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f);
        al.leftMargin = dp(a, 6);
        row.addView(actionView, al);
        root.addView(row, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        // list
        adapter = new RowAdapter(a);
        listView = new ListView(a);
        listView.setAdapter(adapter);
        listView.setDivider(null);
        listView.setBackground(rounded(a, 0x33000000, 14, 0));
        listView.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            public void onItemClick(AdapterView<?> p, View v, int pos, long id) {
                act("row", String.valueOf(pos));
            }
        });
        root.addView(listView, lp(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        // now playing strip
        LinearLayout strip = new LinearLayout(a);
        strip.setOrientation(LinearLayout.VERTICAL);
        strip.setPadding(dp(a, 8), dp(a, 6), dp(a, 8), dp(a, 4));
        strip.setBackground(rounded(a, 0x22FFFFFF, 14, 0));
        LinearLayout nowRow = new LinearLayout(a);
        nowRow.setOrientation(LinearLayout.HORIZONTAL);
        nowRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout names = new LinearLayout(a);
        names.setOrientation(LinearLayout.VERTICAL);
        titleView = text(a, "Choose a song", 13, TEXT, true);
        artistView = text(a, "LeviTunes", 11, MUTED, false);
        names.addView(titleView);
        names.addView(artistView);
        nowRow.addView(names, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        saveView = chip(a, "SAVE", "save");
        saveView.setVisibility(View.GONE);
        nowRow.addView(saveView, lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        strip.addView(nowRow, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        LinearLayout seekRow = new LinearLayout(a);
        seekRow.setOrientation(LinearLayout.HORIZONTAL);
        seekRow.setGravity(Gravity.CENTER_VERTICAL);
        seekBar = new SeekBar(a);
        seekBar.setMax(1000);
        seekBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar s, int p, boolean user) { }
            public void onStartTrackingTouch(SeekBar s) { seeking = true; }
            public void onStopTrackingTouch(SeekBar s) {
                seeking = false;
                act("seek", String.valueOf(s.getProgress()));
            }
        });
        seekRow.addView(seekBar, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        timeView = text(a, "0:00 / 0:00", 10, MUTED, false);
        seekRow.addView(timeView, lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        strip.addView(seekRow, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        LinearLayout ctl = new LinearLayout(a);
        ctl.setOrientation(LinearLayout.HORIZONTAL);
        ctl.setGravity(Gravity.CENTER_VERTICAL);
        shufView = chip(a, "SHUF", "shuf");
        prevView = chip(a, "PREV", "prev");
        playView = chip(a, "PLAY", "play");
        nextView = chip(a, "NEXT", "next");
        loopView = chip(a, "LOOP", "loop");
        radioView = chip(a, "RADIO", "radio");
        TextView[] all = {shufView, prevView, playView, nextView, loopView, radioView};
        for (int i = 0; i < all.length; i++) {
            LinearLayout.LayoutParams p = lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            p.leftMargin = dp(a, 2);
            p.rightMargin = dp(a, 2);
            ctl.addView(all[i], p);
        }
        playView.setBackground(rounded(a, ACCENT, 12, 0));
        playView.setTextColor(0xFF08261A);
        strip.addView(ctl, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));

        volumeBar = new SeekBar(a);
        volumeBar.setMax(100);
        volumeBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar s, int p, boolean user) {
                if (user) { lastUserVolumeMs = System.currentTimeMillis(); act("vol", String.valueOf(p)); }
            }
            public void onStartTrackingTouch(SeekBar s) { volumeDragging = true; }
            public void onStopTrackingTouch(SeekBar s) { volumeDragging = false; }
        });
        strip.addView(volumeBar, lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
        LinearLayout.LayoutParams stripLp = lp(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, 0f);
        stripLp.topMargin = dp(a, 6);
        root.addView(strip, stripLp);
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

    // ---- rows --------------------------------------------------------------
    private static final class RowAdapter extends BaseAdapter {
        final Activity a;
        String[] title = new String[0];
        String[] sub = new String[0];
        boolean[] sel = new boolean[0];

        RowAdapter(Activity act) { a = act; }

        public int getCount() { return title.length; }
        public Object getItem(int i) { return title[i]; }
        public long getItemId(int i) { return i; }

        public View getView(final int position, View convert, ViewGroup parent) {
            LinearLayout row;
            if (convert instanceof LinearLayout) {
                row = (LinearLayout) convert;
            } else {
                row = new LinearLayout(a);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setPadding(dp(a, 10), dp(a, 5), dp(a, 2), dp(a, 5));
                LinearLayout col = new LinearLayout(a);
                col.setOrientation(LinearLayout.VERTICAL);
                col.addView(text(a, "", 13, TEXT, false));
                col.addView(text(a, "", 10, MUTED, false));
                row.addView(col, lp(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
                TextView dots = text(a, "...", 16, MUTED, true);
                dots.setGravity(Gravity.CENTER);
                dots.setPadding(dp(a, 12), dp(a, 4), dp(a, 12), dp(a, 4));
                row.addView(dots, lp(ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT, 0f));
            }
            LinearLayout col = (LinearLayout) row.getChildAt(0);
            TextView t = (TextView) col.getChildAt(0);
            TextView s = (TextView) col.getChildAt(1);
            t.setText(title[position]);
            s.setText(sub[position]);
            t.setTextColor(sel[position] ? ACCENT : TEXT);
            row.setBackgroundColor(sel[position] ? 0x1AFFFFFF : Color.TRANSPARENT);
            View dots = row.getChildAt(1);
            dots.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { act("rowmenu", String.valueOf(position)); }
            });
            return row;
        }
    }

    private static void applyRows(String json) {
        if (adapter == null || json == null) return;
        if (json.equals(lastRows) && adapter.getCount() > 0) return;
        lastRows = json;
        try {
            JSONArray arr = new JSONArray(json);
            int n = arr.length();
            String[] t = new String[n];
            String[] s = new String[n];
            boolean[] sel = new boolean[n];
            for (int i = 0; i < n; i++) {
                JSONObject o = arr.getJSONObject(i);
                t[i] = o.optString("t", "");
                s[i] = o.optString("a", "");
                sel[i] = o.optInt("s", 0) != 0;
            }
            int first = listView.getFirstVisiblePosition();
            adapter.title = t;
            adapter.sub = s;
            adapter.sel = sel;
            adapter.notifyDataSetChanged();
            if (first > 0 && first < n) listView.setSelection(first);
        } catch (Throwable ignored) { }
    }

    // ---- state -------------------------------------------------------------
    private static String fmt(int ms) {
        if (ms < 0) ms = 0;
        int total = ms / 1000;
        int sec = total % 60;
        return (total / 60) + ":" + (sec < 10 ? "0" : "") + sec;
    }

    private static void setChipOn(TextView v, boolean on) {
        if (v == null) return;
        v.setTextColor(on ? ACCENT : TEXT);
    }

    private static void applyState(String json) {
        if (card == null || titleView == null) return;
        try {
            JSONObject o = new JSONObject(json == null || json.length() == 0 ? "{}" : json);
            titleView.setText(o.optString("t", ""));
            artistView.setText(o.optString("a", ""));
            subtitleView.setText(o.optString("sub", ""));
            chipView.setText(o.optString("chip", "Idle"));
            sourceView.setText(o.optString("src", ""));
            actionView.setText(o.optString("act", ""));
            searchBox.setHint(o.optString("ph", "Search"));
            String q = o.optString("q", "");
            if (!searchBox.hasFocus() && !q.equals(searchBox.getText().toString())) {
                applyingText = true;
                searchBox.setText(q);
                applyingText = false;
            }
            String save = o.optString("save", "");
            saveView.setVisibility(save.length() > 0 ? View.VISIBLE : View.GONE);
            saveView.setText(save);
            boolean playing = o.optInt("play", 0) != 0;
            playView.setText(playing ? "PAUSE" : "PLAY");
            setChipOn(shufView, o.optInt("shuf", 0) != 0);
            setChipOn(radioView, o.optInt("radio", 0) != 0);
            int loop = o.optInt("loop", 0);
            loopView.setText(loop == 0 ? "LOOP" : (loop == 1 ? "LOOP ALL" : "LOOP 1"));
            setChipOn(loopView, loop != 0);
            if (!seeking) {
                int dur = o.optInt("dur", 0);
                int pos = o.optInt("pos", 0);
                int perm = dur > 0 ? (int) ((long) pos * 1000L / (long) dur) : 0;
                seekBar.setProgress(Math.max(0, Math.min(1000, perm)));
                timeView.setText(fmt(pos) + " / " + fmt(dur));
            }
            if (!volumeDragging && System.currentTimeMillis() - lastUserVolumeMs > 800)
                volumeBar.setProgress(o.optInt("vol", 80));

            int ts = o.optInt("ts", 0);
            if (lastToastSeq < 0) lastToastSeq = ts;
            if (ts != lastToastSeq) {
                lastToastSeq = ts;
                showToast(o.optString("tm", ""));
            }
            applyMenu(o.optJSONArray("menu"), o.optString("mt", ""));
        } catch (Throwable ignored) { }
    }

    // ---- row menu ----------------------------------------------------------
    private static void dismissMenu() {
        try {
            if (menuDialog != null) {
                closingMenuMyself = true;
                menuDialog.dismiss();
            }
        } catch (Throwable ignored) { }
        menuDialog = null;
        menuSig = "";
        closingMenuMyself = false;
    }

    private static void applyMenu(JSONArray items, String title) {
        if (items == null || items.length() == 0) {
            if (menuDialog != null) dismissMenu();
            return;
        }
        StringBuilder sig = new StringBuilder(title);
        final String[] labels = new String[items.length()];
        for (int i = 0; i < labels.length; i++) {
            labels[i] = items.optString(i, "");
            sig.append('|').append(labels[i]);
        }
        if (menuDialog != null && sig.toString().equals(menuSig)) return;
        Activity a = hostActivity;
        if (a == null) return;
        if (menuDialog != null) dismissMenu();
        menuSig = sig.toString();
        AlertDialog.Builder b = new AlertDialog.Builder(a);
        b.setTitle(title);
        b.setItems(labels, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int which) {
                menuDialog = null;
                menuSig = "";
                act("menu", String.valueOf(which));
            }
        });
        b.setOnCancelListener(new DialogInterface.OnCancelListener() {
            public void onCancel(DialogInterface d) {
                if (closingMenuMyself) return;
                menuDialog = null;
                menuSig = "";
                act("menux", "");
            }
        });
        menuDialog = b.create();
        closingMenuMyself = false;
        menuDialog.show();
    }
}
