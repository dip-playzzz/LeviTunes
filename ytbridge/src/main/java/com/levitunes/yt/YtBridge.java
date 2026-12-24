package com.levitunes.yt;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import org.schabi.newpipe.extractor.InfoItem;
import org.schabi.newpipe.extractor.ListExtractor;
import org.schabi.newpipe.extractor.Page;
import org.schabi.newpipe.extractor.playlist.PlaylistInfo;
import org.schabi.newpipe.extractor.playlist.PlaylistInfoItem;
import org.schabi.newpipe.extractor.NewPipe;
import org.schabi.newpipe.extractor.ServiceList;
import org.schabi.newpipe.extractor.downloader.Downloader;
import org.schabi.newpipe.extractor.downloader.Request;
import org.schabi.newpipe.extractor.downloader.Response;
import org.schabi.newpipe.extractor.exceptions.ReCaptchaException;
import org.schabi.newpipe.extractor.localization.ContentCountry;
import org.schabi.newpipe.extractor.localization.Localization;
import org.schabi.newpipe.extractor.search.SearchExtractor;
import org.schabi.newpipe.extractor.services.youtube.linkHandler.YoutubeSearchQueryHandlerFactory;
import org.schabi.newpipe.extractor.stream.AudioStream;
import org.schabi.newpipe.extractor.stream.StreamInfo;
import org.schabi.newpipe.extractor.stream.StreamInfoItem;
import org.schabi.newpipe.extractor.MediaFormat;

/**
 * Called from the native LeviTunes mod over JNI (see src/YtClient.cpp).
 * Every request runs on a worker thread; the native side polls the state
 * getters, so nothing here ever blocks the game's threads.
 */
public final class YtBridge {
    public static final int IDLE = 0, BUSY = 1, DONE = 2, ERROR = 3;
    private static final int MAX_RESULTS = 20;
    private static final int MAX_LIST_ITEMS = 200;
    public static final int KIND_SONG = 0, KIND_ALBUM = 1, KIND_PLAYLIST = 2;
    private static final String USER_AGENT =
            "Mozilla/5.0 (Windows NT 10.0; rv:128.0) Gecko/20100101 Firefox/128.0";

    private static final ExecutorService POOL = Executors.newFixedThreadPool(2, r -> {
        Thread t = new Thread(r, "LeviTunes-yt");
        t.setDaemon(true);
        return t;
    });

    private static final Object INIT_LOCK = new Object();
    private static boolean initialised;

    private static final class Item {
        // id: YouTube video id for songs, a URL for albums / playlists.
        String title = "", artist = "", id = "";
        String thumb = "";  // cover image URL, "" when unknown
        int seconds;        // songs: duration; albums / playlists: track count
        int kind;           // KIND_*
    }

    // search state
    private static volatile int searchState = IDLE;
    private static volatile int searchGen;
    private static volatile List<Item> results = Collections.emptyList();
    private static volatile String listTitle = "";
    // stream state
    private static volatile int streamState = IDLE;
    private static volatile int streamGen;
    private static volatile String streamUrl = "";
    private static volatile String streamId = "";
    // last error text (shared; short, shown in the panel)
    private static volatile String error = "";

    private YtBridge() {}

    public static boolean ping() { return true; }
    /** Real-glass overlay on/off. No-op if GlassProto is not in this dex. */
    public static void glassProto(boolean on) {
        try {
            Class<?> c = Class.forName("com.levitunes.yt.GlassProto");
            c.getMethod("set", boolean.class).invoke(null, on);
        } catch (Throwable ignored) {
            // The helper was built without android.jar: the prototype is simply absent.
        }
    }

    /** Real-glass panel position (mod pixel space). No-op without GlassProto. */
    public static void glassRect(float x, float y, float w, float h, float radius,
                                 int viewW, int viewH, boolean show) {
        try {
            Class<?> c = Class.forName("com.levitunes.yt.GlassProto");
            c.getMethod("rect", float.class, float.class, float.class, float.class,
                        float.class, int.class, int.class, boolean.class)
                .invoke(null, x, y, w, h, radius, viewW, viewH, show);
        } catch (Throwable ignored) {
        }
    }

    public static String version() { return "1.12.1"; }

    // ---- search -----------------------------------------------------------

    public static void search(final String query) { searchEx(query, 0); }

    /** filter: 0 = songs, 1 = albums, 2 = playlists. */
    public static void searchEx(final String query, final int filter) {
        final int gen = ++searchGen;
        searchState = BUSY;
        error = "";
        listTitle = "";
        POOL.execute(() -> {
            try {
                ensureInit();
                List<Item> found;
                if (filter == 1) {
                    found = runSearch(query, YoutubeSearchQueryHandlerFactory.MUSIC_ALBUMS, KIND_ALBUM);
                } else if (filter == 2) {
                    found = runSearch(query, YoutubeSearchQueryHandlerFactory.MUSIC_PLAYLISTS, KIND_PLAYLIST);
                } else {
                    found = runSearch(query, YoutubeSearchQueryHandlerFactory.MUSIC_SONGS, KIND_SONG);
                    if (found.isEmpty())
                        found = runSearch(query, YoutubeSearchQueryHandlerFactory.VIDEOS, KIND_SONG);
                }
                if (gen != searchGen) return;
                results = found;
                searchState = DONE;
            } catch (Throwable t) {
                if (gen != searchGen) return;
                error = describe(t);
                searchState = ERROR;
            }
        });
    }

    private static List<Item> runSearch(String query, String filter, int kind) throws Exception {
        SearchExtractor extractor = ServiceList.YouTube.getSearchExtractor(
                query, Collections.singletonList(filter), "");
        extractor.fetchPage();
        List<InfoItem> items = extractor.getInitialPage().getItems();
        List<Item> out = new ArrayList<>();
        for (InfoItem info : items) {
            Item item = new Item();
            item.kind = kind;
            if (kind == KIND_SONG) {
                if (!(info instanceof StreamInfoItem)) continue;
                StreamInfoItem stream = (StreamInfoItem) info;
                String id = videoId(stream.getUrl());
                if (id.isEmpty()) continue;
                item.id = id;
                item.title = clean(stream.getName(), 90);
                item.artist = clean(stream.getUploaderName(), 60);
                long d = stream.getDuration();
                item.seconds = d > 0 && d < 86400 ? (int) d : 0;
                item.thumb = pickThumb(stream.getThumbnails());
            } else {
                if (!(info instanceof PlaylistInfoItem)) continue;
                PlaylistInfoItem list = (PlaylistInfoItem) info;
                String url = list.getUrl();
                if (url == null || url.isEmpty() || url.length() > 200) continue;
                item.id = url;
                item.title = clean(list.getName(), 90);
                item.artist = clean(list.getUploaderName(), 60);
                long n = list.getStreamCount();
                item.seconds = n > 0 && n < 100000 ? (int) n : 0;
                item.thumb = pickThumb(list.getThumbnails());
            }
            out.add(item);
            if (out.size() >= MAX_RESULTS) break;
        }
        return out;
    }

    // ---- albums / playlists by link ---------------------------------------

    /**
     * Loads the tracks of a YouTube / YouTube Music playlist or album. Accepts a
     * playlist link, a watch link carrying list=..., a music.youtube.com browse
     * link, or a bare playlist id. Up to MAX_LIST_ITEMS tracks.
     */
    public static void openList(final String link) {
        final int gen = ++searchGen;
        searchState = BUSY;
        error = "";
        listTitle = "";
        POOL.execute(() -> {
            try {
                ensureInit();
                String single = linkVideoId(link);
                if (!single.isEmpty()) {
                    // A link to one video: show it as a one-song list.
                    StreamInfo video = StreamInfo.getInfo("https://www.youtube.com/watch?v=" + single);
                    Item one = new Item();
                    one.kind = KIND_SONG;
                    one.id = single;
                    one.title = clean(video.getName(), 90);
                    one.artist = clean(video.getUploaderName(), 60);
                    long length = video.getDuration();
                    one.seconds = length > 0 && length < 86400 ? (int) length : 0;
                    one.thumb = pickThumb(video.getThumbnails());
                    if (gen != searchGen) return;
                    List<Item> single1 = new ArrayList<>();
                    single1.add(one);
                    listTitle = one.title;
                    results = single1;
                    searchState = DONE;
                    return;
                }
                String url = normalizeListUrl(link);
                PlaylistInfo info = PlaylistInfo.getInfo(url);
                List<Item> out = new ArrayList<>();
                String fallbackArtist = clean(info.getUploaderName(), 60);
                addTracks(out, info.getRelatedItems(), fallbackArtist);
                try {
                    // Later pages are best effort: keep what loaded so far if one fails.
                    Page next = info.getNextPage();
                    int guard = 0;
                    while (next != null && out.size() < MAX_LIST_ITEMS && guard++ < 12) {
                        ListExtractor.InfoItemsPage<StreamInfoItem> page =
                                PlaylistInfo.getMoreItems(ServiceList.YouTube, url, next);
                        addTracks(out, page.getItems(), fallbackArtist);
                        next = page.getNextPage();
                    }
                } catch (Throwable ignored) {
                    // partial list
                }
                if (gen != searchGen) return;
                listTitle = clean(info.getName(), 60);
                results = out;
                if (out.isEmpty()) error = "This playlist has no playable songs";
                searchState = out.isEmpty() ? ERROR : DONE;
            } catch (Throwable t) {
                if (gen != searchGen) return;
                String text = describe(t);
                error = text.contains("not accepted")
                        ? "That link is not a playlist or album" : text;
                searchState = ERROR;
            }
        });
    }

    /** Video id of a link to a single video (no list=), or "". */
    private static String linkVideoId(String link) {
        String s = link == null ? "" : link.trim();
        if (!s.startsWith("http") || s.contains("list=")) return "";
        String id;
        int at = s.indexOf("youtu.be/");
        if (at >= 0) id = s.substring(at + 9);
        else if ((at = s.indexOf("/shorts/")) >= 0) id = s.substring(at + 8);
        else id = videoId(s);
        int end = 0;
        while (end < id.length()) {
            char c = id.charAt(end);
            if (Character.isLetterOrDigit(c) || c == '_' || c == '-') end++;
            else break;
        }
        id = id.substring(0, end);
        return id.length() == 11 ? id : "";
    }

    private static void addTracks(List<Item> out, List<StreamInfoItem> items, String fallbackArtist) {
        if (items == null) return;
        for (StreamInfoItem stream : items) {
            if (out.size() >= MAX_LIST_ITEMS) return;
            String id = videoId(stream.getUrl());
            if (id.isEmpty()) continue;
            Item item = new Item();
            item.kind = KIND_SONG;
            item.id = id;
            item.title = clean(stream.getName(), 90);
            String artist = clean(stream.getUploaderName(), 60);
            item.artist = artist.isEmpty() ? fallbackArtist : artist;
            long d = stream.getDuration();
            item.seconds = d > 0 && d < 86400 ? (int) d : 0;
            item.thumb = pickThumb(stream.getThumbnails());
            out.add(item);
        }
    }

    private static String normalizeListUrl(String link) {
        String s = link == null ? "" : link.trim();
        int at = s.indexOf("list=");
        if (at >= 0) {
            int end = at + 5;
            while (end < s.length()) {
                char c = s.charAt(end);
                if (Character.isLetterOrDigit(c) || c == '_' || c == '-') end++;
                else break;
            }
            String id = s.substring(at + 5, end);
            if (!id.isEmpty()) return "https://www.youtube.com/playlist?list=" + id;
        }
        if (s.startsWith("http")) return s;     // e.g. a music.youtube.com browse link
        if (!s.isEmpty() && s.indexOf(' ') < 0 && s.indexOf('/') < 0)
            return "https://www.youtube.com/playlist?list=" + s;
        return s;
    }

    // ---- playlist import (Spotify / Apple Music public links) ----------------
    // Reads the song names from the public page, then finds each one on YouTube
    // Music. Runs on its own thread so normal searches keep working.
    private static final int IMPORT_CAP = 100;
    private static volatile int importState = IDLE;
    private static volatile int importGen;
    private static volatile int importDone, importTotal;
    private static volatile String importName = "";
    private static volatile String importNote = "";
    private static volatile List<Item> importFound = Collections.emptyList();
    private static volatile List<String> importMissed = Collections.emptyList();

    public static void importStart(final String link) {
        final int gen = ++importGen;
        importState = BUSY;
        importDone = 0;
        importTotal = 0;
        importName = "";
        importNote = "";
        importFound = Collections.emptyList();
        importMissed = Collections.emptyList();
        Thread t = new Thread(() -> runImport(gen, link == null ? "" : link.trim()), "LeviTunes-import");
        t.setDaemon(true);
        t.start();
    }

    public static void importCancel() { ++importGen; importState = IDLE; }
    public static int importState() { return importState; }
    public static int importCount() { return importFound.size(); }
    public static int importMissedCount() { return importMissed.size(); }

    /** "done TAB total TAB name TAB note" (note = why it failed, when it did). */
    public static String importInfo() {
        return importDone + "\t" + importTotal + "\t" + importName.replace('\t', ' ')
                + "\t" + importNote.replace('\t', ' ');
    }

    public static String importItem(int i) {
        List<Item> list = importFound;
        if (i < 0 || i >= list.size()) return "";
        Item it = list.get(i);
        return it.id + "\t" + it.title.replace('\t', ' ') + "\t" + it.artist.replace('\t', ' ')
                + "\t" + it.seconds + "\t" + it.thumb;
    }

    public static String importMissedItem(int i) {
        List<String> list = importMissed;
        return i < 0 || i >= list.size() ? "" : list.get(i);
    }

    private static void runImport(int gen, String link) {
        try {
            ensureInit();
            List<String[]> tracks = new ArrayList<>();   // title, artist, seconds
            String lower = link.toLowerCase(Locale.ROOT);
            String name;
            if (lower.contains("spotify.")) {
                name = readSpotify(link, tracks);
            } else if (lower.contains("music.apple.com")) {
                name = readApple(link, tracks);
            } else {
                throw new IOException("Not a Spotify or Apple Music link");
            }
            if (gen != importGen) return;
            if (tracks.isEmpty())
                throw new IOException("No songs found on that page (private, or the page changed)");
            if (tracks.size() > IMPORT_CAP) tracks = new ArrayList<>(tracks.subList(0, IMPORT_CAP));
            importName = clean(name, 60);
            importTotal = tracks.size();
            List<Item> found = new ArrayList<>();
            List<String> missed = new ArrayList<>();
            for (String[] tr : tracks) {
                if (gen != importGen) return;
                Item match = null;
                try {
                    match = matchTrack(tr[0], tr[1], parseIntSafe(tr[2]));
                } catch (Throwable ignored) { }
                if (match != null) found.add(match);
                else missed.add(clean(tr[1].isEmpty() ? tr[0] : tr[0] + " - " + tr[1], 70));
                importDone = importDone + 1;
            }
            if (gen != importGen) return;
            importFound = found;
            importMissed = missed;
            importState = found.isEmpty() ? ERROR : DONE;
            if (found.isEmpty()) importNote = "No song could be matched";
        } catch (Throwable t) {
            if (gen != importGen) return;
            importNote = describe(t);
            importState = ERROR;
        }
    }

    private static int parseIntSafe(String s) {
        try { return Integer.parseInt(s.trim()); } catch (Exception e) { return 0; }
    }

    private static String norm(String s) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            char c = Character.toLowerCase(s.charAt(i));
            if (Character.isLetterOrDigit(c)) sb.append(c);
        }
        return sb.toString();
    }

    private static boolean hasWord(String hay, String word) {
        return hay.toLowerCase(Locale.ROOT).contains(word);
    }

    private static Item matchTrack(String title, String artist, int seconds) throws Exception {
        String query = (title + " " + artist).trim();
        List<Item> found = runSearch(query, YoutubeSearchQueryHandlerFactory.MUSIC_SONGS, KIND_SONG);
        String nt = norm(title);
        String firstArtist = artist;
        int comma = firstArtist.indexOf(',');
        if (comma > 0) firstArtist = firstArtist.substring(0, comma);
        String na = norm(firstArtist);
        String[] bad = {"slowed", "sped up", "speed up", "reverb", "remix", "live", "cover",
                        "karaoke", "instrumental", "nightcore", "8d", "lofi", "mashup"};
        Item best = null;
        int bestScore = -100;
        int rank = 0;
        for (Item it : found) {
            int score = 0;
            String ct = norm(it.title);
            String ca = norm(it.artist);
            if (!nt.isEmpty() && (ct.contains(nt) || nt.contains(ct))) score += 3;
            if (!na.isEmpty() && (ca.contains(na) || ct.contains(na))) score += 2;
            if (seconds > 0 && it.seconds > 0) {
                int diff = Math.abs(seconds - it.seconds);
                if (diff <= 4) score += 2;
                else if (diff <= 12) score += 1;
                else if (diff > 40) score -= 2;
            }
            for (String w : bad)
                if (hasWord(it.title, w) && !hasWord(title, w)) { score -= 3; break; }
            score -= rank;   // earlier results are slightly preferred
            ++rank;
            if (score > bestScore) { bestScore = score; best = it; }
            if (rank >= 6) break;
        }
        return bestScore >= 2 ? best : null;
    }

    private static String fetchPage(String url, StringBuilder finalUrl) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        try {
            c.setConnectTimeout(12000);
            c.setReadTimeout(20000);
            c.setInstanceFollowRedirects(true);
            c.setRequestProperty("User-Agent", USER_AGENT);
            c.setRequestProperty("Accept-Language", "en-US,en;q=0.9");
            c.setRequestProperty("Accept", "text/html,application/xhtml+xml");
            int code = c.getResponseCode();
            if (finalUrl != null) finalUrl.append(c.getURL().toString());
            if (code != 200) throw new IOException("Page answered " + code);
            try (InputStream in = c.getInputStream()) {
                ByteArrayOutputStream buf = new ByteArrayOutputStream();
                byte[] chunk = new byte[16384];
                int n;
                while ((n = in.read(chunk)) > 0 && buf.size() < 8_000_000) buf.write(chunk, 0, n);
                return new String(buf.toByteArray(), StandardCharsets.UTF_8);
            }
        } finally {
            c.disconnect();
        }
    }

    /** Value of a JSON string field inside one object text, unescaped; "" if absent. */
    private static String objString(String obj, String key) {
        String needle = "\"" + key + "\"";
        int k = obj.indexOf(needle);
        while (k >= 0) {
            int i = k + needle.length();
            while (i < obj.length() && (obj.charAt(i) == ' ' || obj.charAt(i) == ':')) i++;
            if (i < obj.length() && obj.charAt(i) == '"') return readJsonString(obj, i + 1);
            k = obj.indexOf(needle, k + needle.length());
        }
        return "";
    }

    private static long objNumber(String obj, String key) {
        String needle = "\"" + key + "\"";
        int k = obj.indexOf(needle);
        if (k < 0) return 0;
        int i = k + needle.length();
        while (i < obj.length() && (obj.charAt(i) == ' ' || obj.charAt(i) == ':')) i++;
        long v = 0;
        boolean any = false;
        while (i < obj.length() && obj.charAt(i) >= '0' && obj.charAt(i) <= '9') {
            v = v * 10 + (obj.charAt(i) - '0');
            any = true;
            i++;
        }
        return any ? v : 0;
    }

    private static String readJsonString(String s, int i) {
        StringBuilder sb = new StringBuilder();
        for (; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"') break;
            if (c == '\\' && i + 1 < s.length()) {
                char n = s.charAt(++i);
                if (n == 'u' && i + 4 < s.length()) {
                    try { sb.append((char) Integer.parseInt(s.substring(i + 1, i + 5), 16)); } catch (Exception e) { }
                    i += 4;
                } else if (n == 'n' || n == 't' || n == 'r') {
                    sb.append(' ');
                } else {
                    sb.append(n);
                }
            } else {
                sb.append(c);
            }
        }
        return sb.toString();
    }

    /** The {...} object that contains position pos (balanced braces), or "". */
    private static String enclosingObject(String s, int pos) {
        int start = s.lastIndexOf('{', pos);
        int tries = 0;
        while (start >= 0 && tries++ < 6) {
            int end = matchBrace(s, start);
            if (end > pos) return s.substring(start, end + 1);
            start = s.lastIndexOf('{', start - 1);
        }
        return "";
    }

    private static int matchBrace(String s, int start) {
        int depth = 0;
        boolean inStr = false;
        int limit = Math.min(s.length(), start + 6000);
        for (int i = start; i < limit; i++) {
            char c = s.charAt(i);
            if (inStr) {
                if (c == '\\') i++;
                else if (c == '"') inStr = false;
            } else if (c == '"') {
                inStr = true;
            } else if (c == '{') {
                depth++;
            } else if (c == '}') {
                if (--depth == 0) return i;
            }
        }
        return -1;
    }

    private static String metaContent(String html, String property) {
        int k = html.indexOf("property=\"" + property + "\"");
        if (k < 0) return "";
        int a = html.lastIndexOf('<', k);
        int b = html.indexOf('>', k);
        if (a < 0 || b < 0) return "";
        String tag = html.substring(a, b);
        int c = tag.indexOf("content=\"");
        if (c < 0) return "";
        int e = tag.indexOf('"', c + 9);
        if (e < 0) return "";
        return tag.substring(c + 9, e).replace("&amp;", "&").replace("&#x27;", "'")
                .replace("&quot;", "\"").replace("&#39;", "'");
    }

    private static String readSpotify(String link, List<String[]> out) throws IOException {
        String url = link;
        if (!url.contains("open.spotify.com")) {
            StringBuilder fin = new StringBuilder();
            fetchPage(url, fin);               // short link: follow redirects
            url = fin.toString();
        }
        String kind = url.contains("/album/") ? "album" : "playlist";
        int k = url.indexOf("/" + kind + "/");
        if (k < 0) throw new IOException("Only Spotify playlist and album links work");
        int s = k + kind.length() + 2;
        int e = s;
        while (e < url.length() && Character.isLetterOrDigit(url.charAt(e))) e++;
        String id = url.substring(s, e);
        if (id.isEmpty()) throw new IOException("Could not read the Spotify link");
        String html = fetchPage("https://open.spotify.com/embed/" + kind + "/" + id, null);
        java.util.HashSet<String> seen = new java.util.HashSet<>();
        int from = 0;
        while (out.size() < IMPORT_CAP) {
            int p = html.indexOf("spotify:track:", from);
            if (p < 0) break;
            from = p + 14;
            String obj = enclosingObject(html, p);
            if (obj.isEmpty()) continue;
            String uri = obj.substring(Math.max(0, obj.indexOf("spotify:track:")));
            int q = uri.indexOf('"');
            if (q > 0) uri = uri.substring(0, q);
            if (!seen.add(uri)) continue;
            String title = objString(obj, "title");
            if (title.isEmpty()) title = objString(obj, "name");
            String artist = objString(obj, "subtitle");
            if (title.isEmpty()) continue;
            long ms = objNumber(obj, "duration");
            if (ms <= 0) ms = objNumber(obj, "duration_ms");
            out.add(new String[]{title, artist.replace('\u00a0', ' '), String.valueOf(ms > 1000 ? ms / 1000 : ms)});
        }
        String name = metaContent(html, "og:title");
        if (name.isEmpty()) name = objString(html, "name");
        return name.isEmpty() ? "Spotify import" : name;
    }

    private static int isoSeconds(String d) {
        // PT3M25S
        if (d == null || !d.startsWith("PT")) return 0;
        int total = 0, num = 0;
        for (int i = 2; i < d.length(); i++) {
            char c = d.charAt(i);
            if (c >= '0' && c <= '9') num = num * 10 + (c - '0');
            else { if (c == 'H') total += num * 3600; else if (c == 'M') total += num * 60; else if (c == 'S') total += num; num = 0; }
        }
        return total;
    }

    private static String readApple(String link, List<String[]> out) throws IOException {
        String html = fetchPage(link, null);
        java.util.HashSet<String> seen = new java.util.HashSet<>();
        // 1) schema.org data: MusicRecording entries.
        int from = 0;
        while (out.size() < IMPORT_CAP) {
            int p = html.indexOf("\"MusicRecording\"", from);
            if (p < 0) break;
            from = p + 16;
            String obj = enclosingObject(html, p);
            if (obj.isEmpty()) continue;
            String title = objString(obj, "name");
            if (title.isEmpty()) continue;
            String artist = "";
            int by = obj.indexOf("\"byArtist\"");
            if (by >= 0) artist = objString(obj.substring(by), "name");
            if (!seen.add(title + "|" + artist)) continue;
            out.add(new String[]{title, artist, String.valueOf(isoSeconds(objString(obj, "duration")))});
        }
        // 2) fallback: the page's own data (objects that hold a title and artistName).
        if (out.isEmpty()) {
            from = 0;
            while (out.size() < IMPORT_CAP) {
                int p = html.indexOf("\"artistName\"", from);
                if (p < 0) break;
                from = p + 12;
                String obj = enclosingObject(html, p);
                if (obj.isEmpty()) continue;
                String title = objString(obj, "title");
                String artist = objString(obj, "artistName");
                if (title.isEmpty() || artist.isEmpty()) continue;
                if (!seen.add(title + "|" + artist)) continue;
                long ms = objNumber(obj, "duration");
                out.add(new String[]{title, artist, String.valueOf(ms > 1000 ? ms / 1000 : 0)});
            }
        }
        String name = metaContent(html, "og:title");
        for (String cut : new String[]{" - Playlist by", " - Album by", " on Apple Music", " by "}) {
            int c = name.indexOf(cut);
            if (c > 0) { name = name.substring(0, c); break; }
        }
        return name.isEmpty() ? "Apple Music import" : name;
    }

    // ---- radio (songs like the one playing) --------------------------------
    // A separate channel, so it never disturbs the search / list on screen.
    private static volatile int radioState = IDLE;
    private static volatile int radioGen;
    private static volatile List<Item> radioItems = Collections.emptyList();

    /** Loads YouTube's mix ("radio") for a video; the seed itself is left out. */
    public static void radioStart(final String videoId) {
        final int gen = ++radioGen;
        radioState = BUSY;
        radioItems = Collections.emptyList();
        POOL.execute(() -> {
            try {
                ensureInit();
                String seed = videoId == null ? "" : videoId.trim();
                if (seed.isEmpty()) { radioState = ERROR; return; }
                PlaylistInfo info = PlaylistInfo.getInfo(
                        "https://www.youtube.com/watch?v=" + seed + "&list=RD" + seed);
                List<Item> out = new ArrayList<>();
                addTracks(out, info.getRelatedItems(), "");
                for (int i = out.size() - 1; i >= 0; --i)
                    if (out.get(i).id.equals(seed)) out.remove(i);
                if (gen != radioGen) return;
                radioItems = out;
                radioState = out.isEmpty() ? ERROR : DONE;
            } catch (Throwable t) {
                if (gen != radioGen) return;
                radioState = ERROR;
            }
        });
    }

    public static int radioState() { return radioState; }
    public static int radioCount() { return radioItems.size(); }

    /** One radio song as "id TAB title TAB artist TAB seconds TAB thumb". */
    public static String radioItem(int i) {
        List<Item> list = radioItems;
        if (i < 0 || i >= list.size()) return "";
        Item it = list.get(i);
        return it.id + "\t" + it.title.replace('\t', ' ') + "\t" + it.artist.replace('\t', ' ')
                + "\t" + it.seconds + "\t" + it.thumb;
    }

    public static int searchState() { return searchState; }
    public static int resultCount() { return results.size(); }
    public static String resultTitle(int i) { Item it = item(i); return it == null ? "" : it.title; }
    public static String resultArtist(int i) { Item it = item(i); return it == null ? "" : it.artist; }
    public static String resultId(int i) { Item it = item(i); return it == null ? "" : it.id; }
    public static int resultSeconds(int i) { Item it = item(i); return it == null ? 0 : it.seconds; }
    public static String resultThumb(int i) { Item it = item(i); return it == null ? "" : it.thumb; }
    public static int resultKind(int i) { Item it = item(i); return it == null ? 0 : it.kind; }
    public static String listTitle() { return listTitle; }

    private static Item item(int i) {
        List<Item> list = results;
        return i >= 0 && i < list.size() ? list.get(i) : null;
    }

    // ---- stream resolving ---------------------------------------------------

    // Verified stream URLs are kept for an hour, so replays and prefetched
    // tracks start without a lookup and a probe.
    private static final long CACHE_MS = 60L * 60 * 1000;
    private static final Map<String, Object[]> STREAM_CACHE = new HashMap<>();
    private static final java.util.Set<String> PREFETCHING = new java.util.HashSet<>();
    private static final ExecutorService PREFETCH_POOL = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "LeviTunes-prefetch");
        t.setDaemon(true);
        return t;
    });

    private static String cachedUrl(String id) {
        synchronized (STREAM_CACHE) {
            Object[] hit = STREAM_CACHE.get(id);
            if (hit == null) return null;
            if (System.currentTimeMillis() > (Long) hit[1]) {
                STREAM_CACHE.remove(id);
                return null;
            }
            return (String) hit[0];
        }
    }

    private static void cacheUrl(String id, String url) {
        synchronized (STREAM_CACHE) {
            if (STREAM_CACHE.size() >= 24) STREAM_CACHE.clear();
            STREAM_CACHE.put(id, new Object[] {url, System.currentTimeMillis() + CACHE_MS});
        }
    }

    /**
     * Finds a playable audio URL. `note[0]` is set when no stream could be
     * verified (the best one is still returned); null means no audio at all.
     */
    private static String resolveUrl(String id, String[] note) throws Exception {
        ensureInit();
        StreamInfo info = StreamInfo.getInfo("https://www.youtube.com/watch?v=" + id);
        // Best candidates first: AAC/M4A, then higher bitrate.
        List<AudioStream> candidates = new ArrayList<>();
        for (AudioStream s : info.getAudioStreams()) {
            if (!s.isUrl()) continue;
            int at = candidates.size();
            while (at > 0 && better(s, candidates.get(at - 1))) --at;
            candidates.add(at, s);
        }
        if (candidates.isEmpty()) {
            note[0] = "No playable audio stream";
            return null;
        }
        // Check that a stream is actually downloadable before handing it to the
        // player; the first failure is kept to explain a refusal.
        String firstProblem = "";
        boolean allNetwork = true;
        for (int i = 0; i < candidates.size() && i < 3; ++i) {
            String url = candidates.get(i).getContent();
            String problem = probe(url);
            if (problem.isEmpty()) return url;
            if (firstProblem.isEmpty()) firstProblem = problem;
            if (!problem.startsWith("network")) allNetwork = false;
        }
        note[0] = allNetwork
                ? "cannot reach YouTube's servers (" + firstProblem + ")"
                : "YouTube refused the stream (" + firstProblem + ")";
        return candidates.get(0).getContent();
    }

    public static void resolve(final String id) {
        final int gen = ++streamGen;
        streamId = id;
        error = "";
        String hit = cachedUrl(id);
        if (hit != null) {                 // already verified: no network needed
            streamUrl = hit;
            streamState = DONE;
            return;
        }
        streamState = BUSY;
        streamUrl = "";
        POOL.execute(() -> {
            try {
                String[] note = {""};
                String url = resolveUrl(id, note);
                if (url != null && note[0].isEmpty()) cacheUrl(id, url);
                if (gen != streamGen) return;
                if (url == null) {
                    error = note[0];
                    streamState = ERROR;
                    return;
                }
                error = note[0];
                streamUrl = url;
                streamState = DONE;
            } catch (Throwable t) {
                if (gen != streamGen) return;
                error = describe(t);
                streamState = ERROR;
            }
        });
    }

    /** Looks a track up ahead of time (next in the list, top search result). */
    public static void prefetch(final String id) {
        if (id == null || id.isEmpty() || cachedUrl(id) != null) return;
        synchronized (PREFETCHING) {
            if (!PREFETCHING.add(id)) return;
        }
        PREFETCH_POOL.execute(() -> {
            try {
                String[] note = {""};
                String url = resolveUrl(id, note);
                if (url != null && note[0].isEmpty()) cacheUrl(id, url);
            } catch (Throwable ignored) {
                // a normal resolve will report the problem if the user plays it
            } finally {
                synchronized (PREFETCHING) { PREFETCHING.remove(id); }
            }
        });
    }

    /** Returns "" when the first bytes of the stream can be fetched, else a reason. */
    private static String probe(String url) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setRequestMethod("GET");
            c.setConnectTimeout(6000);
            c.setReadTimeout(6000);
            c.setInstanceFollowRedirects(true);
            c.setRequestProperty("Range", "bytes=0-1");
            c.setRequestProperty("User-Agent", USER_AGENT);
            int code = c.getResponseCode();
            return code == 200 || code == 206 ? "" : "HTTP " + code;
        } catch (Throwable t) {
            return "network: " + describe(t);
        } finally {
            if (c != null) c.disconnect();
        }
    }

    // MediaPlayer handles AAC/M4A reliably; WebM/Opus only as a fallback.
    private static boolean better(AudioStream a, AudioStream b) {
        boolean am = a.getFormat() == MediaFormat.M4A;
        boolean bm = b.getFormat() == MediaFormat.M4A;
        if (am != bm) return am;
        return a.getAverageBitrate() > b.getAverageBitrate();
    }

    public static int streamState() { return streamState; }
    public static String streamUrl() { return streamUrl; }
    public static String streamId() { return streamId; }
    public static String error() { return error; }


    // ---- cover images -------------------------------------------------------
    private static final ExecutorService THUMB_POOL = Executors.newFixedThreadPool(2, r -> {
        Thread t = new Thread(r, "LeviTunes-thumb");
        t.setDaemon(true);
        return t;
    });
    private static volatile int thumbsFinished;

    /** Square-ish cover URL of about 226 px, or "". */
    private static String pickThumb(List<org.schabi.newpipe.extractor.Image> images) {
        if (images == null || images.isEmpty()) return "";
        String best = null, biggest = null;
        int bestW = Integer.MAX_VALUE, bigW = -2;
        for (org.schabi.newpipe.extractor.Image im : images) {
            String u = im.getUrl();
            if (u == null || u.isEmpty()) continue;
            int w = im.getWidth();
            if (biggest == null || w > bigW) { biggest = u; bigW = w; }
            if (w >= 120 && w < bestW) { best = u; bestW = w; }
        }
        String u = best != null ? best : biggest;
        if (u == null) return "";
        if (u.contains("googleusercontent.com") || u.contains("ggpht.com"))
            u = u.replaceAll("=[ws]\\d.*$", "=w226-h226-l90-rj");
        return u.length() > 400 ? "" : u;
    }

    /** Saves the image at `url` to `dest` in the background (skips existing files). */
    public static void thumbFetch(final String url, final String dest) {
        THUMB_POOL.execute(() -> {
            try {
                File out = new File(dest);
                if (out.exists() && out.length() > 0) return;
                File tmp = new File(dest + ".tmp");
                fetchToFile(url, tmp, 600_000, null);
                if (!tmp.renameTo(out)) tmp.delete();
            } catch (Throwable ignored) {
                // no cover; the row keeps its placeholder
            } finally {
                thumbsFinished++;
            }
        });
    }

    /** Number of thumbFetch jobs finished so far (success or not). */
    public static int thumbsFinished() { return thumbsFinished; }

    /** Plain GET of `url` into `out`; limit is the largest accepted size. */
    private static void fetchToFile(String url, File out, int limit, int[] progress)
            throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        try {
            c.setConnectTimeout(10000);
            c.setReadTimeout(15000);
            c.setRequestProperty("User-Agent", USER_AGENT);
            int code = c.getResponseCode();
            if (code != 200) throw new IOException("HTTP " + code);
            try (InputStream in = c.getInputStream(); OutputStream os = new FileOutputStream(out)) {
                byte[] chunk = new byte[8192];
                int n, total = 0;
                while ((n = in.read(chunk)) > 0) {
                    total += n;
                    if (total > limit) throw new IOException("image too large");
                    os.write(chunk, 0, n);
                }
            }
        } finally {
            c.disconnect();
        }
    }

    // ---- offline downloads ---------------------------------------------------
    private static final ExecutorService DL_POOL = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "LeviTunes-download");
        t.setDaemon(true);
        return t;
    });
    private static volatile int dlState = IDLE;
    private static volatile int dlProgress;
    private static volatile String dlId = "";
    private static volatile String dlError = "";
    private static final long MAX_DOWNLOAD_BYTES = 150L * 1024 * 1024;

    /**
     * Downloads the audio of video `id` as <dir>/<id>.m4a (or .mka for WebM), plus
     * <id>.info (title, artist, seconds), <id>.jpg (cover, when thumbUrl is set)
     * and <id>.lrc (synced lyrics, when found). The audio file is moved into
     * place last, so a half-finished download never shows up as a song.
     */
    public static void download(final String id, final String dir, final String title,
                                final String artist, final int seconds, final String thumbUrl) {
        dlState = BUSY;
        dlProgress = 0;
        dlId = id;
        dlError = "";
        DL_POOL.execute(() -> {
            File part = null;
            try {
                ensureInit();
                File folder = new File(dir);
                if (!folder.isDirectory() && !folder.mkdirs() && !folder.isDirectory())
                    throw new IOException("cannot create the downloads folder");

                StreamInfo info = StreamInfo.getInfo("https://www.youtube.com/watch?v=" + id);
                List<AudioStream> candidates = new ArrayList<>();
                for (AudioStream s : info.getAudioStreams()) {
                    if (!s.isUrl()) continue;
                    int at = candidates.size();
                    while (at > 0 && better(s, candidates.get(at - 1))) --at;
                    candidates.add(at, s);
                }
                if (candidates.isEmpty()) throw new IOException("no audio stream");
                AudioStream chosen = null;
                String firstProblem = "";
                for (int i = 0; i < candidates.size() && i < 4 && chosen == null; ++i) {
                    String problem = probe(candidates.get(i).getContent());
                    if (problem.isEmpty()) chosen = candidates.get(i);
                    else if (firstProblem.isEmpty()) firstProblem = problem;
                }
                if (chosen == null) throw new IOException("stream refused (" + firstProblem + ")");

                String ext = chosen.getFormat() == MediaFormat.M4A ? ".m4a" : ".mka";
                part = new File(folder, id + ext + ".part");
                downloadStream(chosen.getContent(), part);

                // Side files first, audio last.
                writeText(new File(folder, id + ".info"),
                        clean(title, 200) + "\n" + clean(artist, 120) + "\n" + seconds + "\n");
                if (thumbUrl != null && !thumbUrl.isEmpty()) {
                    try {
                        File jpg = new File(folder, id + ".jpg");
                        File tmp = new File(folder, id + ".jpg.tmp");
                        fetchToFile(thumbUrl, tmp, 1_500_000, null);
                        if (!tmp.renameTo(jpg)) tmp.delete();
                    } catch (Throwable ignored) { }
                }
                try {
                    String lrc = findSyncedLyrics(artist == null ? "" : artist,
                            title == null ? "" : title, seconds);
                    if (lrc != null) writeText(new File(folder, id + ".lrc"), lrc);
                } catch (Throwable ignored) { }

                File finalFile = new File(folder, id + ext);
                if (finalFile.exists()) finalFile.delete();
                if (!part.renameTo(finalFile)) throw new IOException("cannot save the file");
                dlProgress = 100;
                dlState = DONE;
            } catch (Throwable t) {
                if (part != null) part.delete();
                dlError = describe(t);
                dlState = ERROR;
            }
        });
    }

    /** Ranged download (1 MB pieces, as YouTube expects), or one GET if ranges are ignored. */
    private static void downloadStream(String url, File out) throws IOException {
        long total = -1;
        long pos = 0;
        try (OutputStream os = new FileOutputStream(out)) {
            byte[] chunk = new byte[16384];
            while (total < 0 || pos < total) {
                HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
                try {
                    c.setConnectTimeout(10000);
                    c.setReadTimeout(20000);
                    c.setInstanceFollowRedirects(true);
                    c.setRequestProperty("User-Agent", USER_AGENT);
                    c.setRequestProperty("Range", "bytes=" + pos + "-" + (pos + 1_048_575));
                    int code = c.getResponseCode();
                    boolean whole = code == 200;
                    if (code != 200 && code != 206) throw new IOException("HTTP " + code);
                    if (total < 0) {
                        String cr = c.getHeaderField("Content-Range");
                        if (cr != null && cr.indexOf('/') > 0) {
                            try { total = Long.parseLong(cr.substring(cr.indexOf('/') + 1).trim()); }
                            catch (NumberFormatException e) { total = -1; }
                        } else if (whole) {
                            total = c.getContentLengthLong();
                        }
                        if (total > MAX_DOWNLOAD_BYTES) throw new IOException("file too large");
                    }
                    long got = 0;
                    try (InputStream in = c.getInputStream()) {
                        int n;
                        while ((n = in.read(chunk)) > 0) {
                            os.write(chunk, 0, n);
                            got += n;
                            pos += n;
                            if (pos > MAX_DOWNLOAD_BYTES) throw new IOException("file too large");
                            if (total > 0) dlProgress = (int) Math.min(99, pos * 100 / total);
                        }
                    }
                    if (whole) break;            // the server sent everything
                    if (got == 0) break;         // nothing more
                    if (total < 0 && got < 1_048_576) break;   // short last piece
                } finally {
                    c.disconnect();
                }
            }
        }
        if (pos <= 0) throw new IOException("empty download");
    }

    private static void writeText(File f, String text) throws IOException {
        try (OutputStream os = new FileOutputStream(f)) {
            os.write(text.getBytes(StandardCharsets.UTF_8));
        }
    }

    public static int downloadState() { return dlState; }
    public static int downloadProgress() { return dlProgress; }
    public static String downloadId() { return dlId; }
    public static String downloadError() { return dlError; }

    /** Loads synced lyrics from a saved .lrc file (offline playback). */
    public static void lyricsFile(final String path) {
        final int gen = ++lyricsGen;
        lyricsState = BUSY;
        lyricsMessage = "";
        lyricLines = Collections.emptyList();
        POOL.execute(() -> {
            try {
                byte[] data = java.nio.file.Files.readAllBytes(new File(path).toPath());
                List<Line> lines = parseLrc(new String(data, StandardCharsets.UTF_8));
                if (gen != lyricsGen) return;
                lyricLines = lines;
                lyricsMessage = lines.isEmpty() ? "No synced lyrics found" : "";
                lyricsState = DONE;
            } catch (Throwable t) {
                if (gen != lyricsGen) return;
                lyricsMessage = "Lyrics error: " + describe(t);
                lyricsState = ERROR;
            }
        });
    }

    // ---- synced lyrics (LRCLIB, https://lrclib.net) -------------------------

    private static final class Line {
        final int ms;
        final String text;
        Line(int ms, String text) { this.ms = ms; this.text = text; }
    }

    private static volatile int lyricsState = IDLE;
    private static volatile int lyricsGen;
    private static volatile List<Line> lyricLines = Collections.emptyList();
    private static volatile String lyricsMessage = "";

    public static void lyrics(final String artist, final String title, final int seconds) {
        final int gen = ++lyricsGen;
        lyricsState = BUSY;
        lyricsMessage = "";
        lyricLines = Collections.emptyList();
        POOL.execute(() -> {
            try {
                String lrc = findSyncedLyrics(artist == null ? "" : artist,
                        title == null ? "" : title, seconds);
                if (gen != lyricsGen) return;
                List<Line> lines = lrc == null ? Collections.<Line>emptyList() : parseLrc(lrc);
                lyricLines = lines;
                lyricsMessage = lines.isEmpty() ? "No synced lyrics found" : "";
                lyricsState = DONE;
            } catch (Throwable t) {
                if (gen != lyricsGen) return;
                lyricsMessage = "Lyrics error: " + describe(t);
                lyricsState = ERROR;
            }
        });
    }

    public static int lyricsState() { return lyricsState; }
    public static int lyricsCount() { return lyricLines.size(); }
    public static int lyricTimeMs(int i) {
        List<Line> l = lyricLines;
        return i >= 0 && i < l.size() ? l.get(i).ms : 0;
    }
    public static String lyricText(int i) {
        List<Line> l = lyricLines;
        return i >= 0 && i < l.size() ? l.get(i).text : "";
    }
    public static String lyricsMessage() { return lyricsMessage; }

    private static String findSyncedLyrics(String artist, String title, int seconds)
            throws IOException {
        String track = stripDecorations(title);
        String by = clean(artist, 80);
        // "Artist - Song" titles: prefer the artist written in the title.
        String titleArtist = "";
        int dash = track.indexOf(" - ");
        if (dash > 0 && dash < track.length() - 3) {
            titleArtist = track.substring(0, dash).trim();
            track = track.substring(dash + 3).trim();
        }
        if (track.isEmpty()) return null;
        String dur = seconds > 0 ? "&duration=" + seconds : "";
        String[] artists = titleArtist.isEmpty() ? new String[] {by}
                : new String[] {titleArtist, by};
        for (String a : artists) {
            if (a.isEmpty()) continue;
            String body = httpGet("https://lrclib.net/api/get?artist_name=" + enc(a)
                    + "&track_name=" + enc(track) + dur);
            String lrc = jsonString(body, "syncedLyrics");
            if (lrc != null) return lrc;
        }
        for (String q : new String[] {
                (artists[0].isEmpty() ? "" : artists[0] + " ") + track, track}) {
            String body = httpGet("https://lrclib.net/api/search?q=" + enc(q));
            String lrc = jsonString(body, "syncedLyrics");
            if (lrc != null) return lrc;
        }
        return null;
    }

    private static String enc(String s) {
        try { return URLEncoder.encode(s, "UTF-8"); } catch (Exception e) { return ""; }
    }

    // Removes "(Official Video)", "[HD]", "- Topic" style noise from titles.
    private static String stripDecorations(String s) {
        if (s == null) return "";
        s = s.replaceAll("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]", " ");
        s = s.replaceAll("(?i)\\s*-\\s*topic\\s*$", " ");
        return s.replaceAll("\\s+", " ").trim();
    }

    /** GET returning the body, or null on 404 / other HTTP errors. */
    private static String httpGet(String url) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        try {
            c.setConnectTimeout(10000);
            c.setReadTimeout(15000);
            c.setRequestProperty("User-Agent",
                    "LeviTunes/0.1 (https://github.com/dip-playzzz/LeviTunes)");
            int code = c.getResponseCode();
            if (code != 200) return null;
            try (InputStream in = c.getInputStream()) {
                ByteArrayOutputStream buf = new ByteArrayOutputStream();
                byte[] chunk = new byte[8192];
                int n;
                while ((n = in.read(chunk)) > 0 && buf.size() < 2_000_000) buf.write(chunk, 0, n);
                return new String(buf.toByteArray(), StandardCharsets.UTF_8);
            }
        } finally {
            c.disconnect();
        }
    }

    /** First non-null string value of "key" in a JSON object/array body, or null. */
    private static String jsonString(String body, String key) {
        if (body == null) return null;
        String needle = "\"" + key + "\"";
        int from = 0;
        while (true) {
            int k = body.indexOf(needle, from);
            if (k < 0) return null;
            int i = k + needle.length();
            while (i < body.length() && (body.charAt(i) == ' ' || body.charAt(i) == ':')) i++;
            if (i < body.length() && body.charAt(i) == '"') {
                StringBuilder sb = new StringBuilder();
                for (i++; i < body.length(); i++) {
                    char c = body.charAt(i);
                    if (c == '"') break;
                    if (c == '\\' && i + 1 < body.length()) {
                        char e = body.charAt(++i);
                        switch (e) {
                            case 'n': sb.append('\n'); break;
                            case 't': sb.append(' '); break;
                            case 'r': break;
                            case 'u':
                                if (i + 4 < body.length()) {
                                    try { sb.append((char) Integer.parseInt(body.substring(i + 1, i + 5), 16)); }
                                    catch (NumberFormatException ignored) { }
                                    i += 4;
                                }
                                break;
                            default: sb.append(e);
                        }
                    } else {
                        sb.append(c);
                    }
                }
                String value = sb.toString();
                if (!value.trim().isEmpty()) return value;
            }
            from = k + needle.length();
        }
    }

    /** Parses "[mm:ss.xx] text" lines (several timestamps per line allowed). */
    private static List<Line> parseLrc(String lrc) {
        List<Line> out = new ArrayList<>();
        for (String raw : lrc.split("\n")) {
            String line = raw.trim();
            List<Integer> times = new ArrayList<>();
            while (line.startsWith("[")) {
                int close = line.indexOf(']');
                if (close < 0) break;
                int ms = parseStamp(line.substring(1, close));
                if (ms >= 0) times.add(ms);
                line = line.substring(close + 1);
            }
            if (times.isEmpty()) continue;       // [ar:..] / [ti:..] metadata
            String text = clean(line.trim(), 90);
            for (int ms : times) out.add(new Line(ms, text));
            if (out.size() >= 400) break;
        }
        Collections.sort(out, new Comparator<Line>() {
            @Override public int compare(Line a, Line b) { return Integer.compare(a.ms, b.ms); }
        });
        return out;
    }

    private static int parseStamp(String s) {
        try {
            int colon = s.indexOf(':');
            if (colon <= 0) return -1;
            int min = Integer.parseInt(s.substring(0, colon));
            double sec = Double.parseDouble(s.substring(colon + 1));
            return (int) Math.round((min * 60 + sec) * 1000);
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    // ---- helpers ------------------------------------------------------------

    private static void ensureInit() {
        synchronized (INIT_LOCK) {
            if (initialised) return;
            NewPipe.init(new Dl(), Localization.fromLocale(Locale.US), new ContentCountry("US"));
            initialised = true;
        }
    }

    private static String videoId(String url) {
        if (url == null) return "";
        int v = url.indexOf("v=");
        if (v < 0) return "";
        int end = url.indexOf('&', v);
        String id = end < 0 ? url.substring(v + 2) : url.substring(v + 2, end);
        return id.length() <= 15 ? id : "";
    }

    // Strips characters the in-game text renderer cannot draw (emoji, controls).
    private static String clean(String s, int max) {
        if (s == null) return "";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length() && sb.length() < max; i++) {
            char c = s.charAt(i);
            if (c < 0x20 || (c >= 0xD800 && c <= 0xDFFF)) continue;
            sb.append(c);
        }
        return sb.toString().trim();
    }

    private static String describe(Throwable t) {
        String name = t.getClass().getSimpleName();
        String msg = t.getMessage();
        String text = msg == null || msg.isEmpty() ? name : name + ": " + msg;
        return clean(text, 90);
    }

    /** NewPipeExtractor needs the app to supply HTTP; plain HttpURLConnection. */
    private static final class Dl extends Downloader {
        @Override
        public Response execute(Request request) throws IOException, ReCaptchaException {
            final String url = request.url();
            HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
            try {
                c.setRequestMethod(request.httpMethod());
                c.setConnectTimeout(15000);
                c.setReadTimeout(20000);
                c.setInstanceFollowRedirects(true);
                boolean hasUa = false;
                for (Map.Entry<String, List<String>> h : request.headers().entrySet()) {
                    String name = h.getKey();
                    // Let HttpURLConnection negotiate (and undo) compression itself.
                    if (name.equalsIgnoreCase("Accept-Encoding")) continue;
                    if (name.equalsIgnoreCase("User-Agent")) hasUa = true;
                    boolean first = true;
                    for (String value : h.getValue()) {
                        if (first) c.setRequestProperty(name, value);
                        else c.addRequestProperty(name, value);
                        first = false;
                    }
                }
                if (!hasUa) c.setRequestProperty("User-Agent", USER_AGENT);
                byte[] body = request.dataToSend();
                if (body != null && body.length > 0) {
                    c.setDoOutput(true);
                    try (OutputStream out = c.getOutputStream()) { out.write(body); }
                }
                int code = c.getResponseCode();
                if (code == 429) throw new ReCaptchaException("reCaptcha Challenge requested", url);
                InputStream in = code >= 400 ? c.getErrorStream() : c.getInputStream();
                String text = "";
                if (in != null) {
                    try (InputStream stream = in) {
                        ByteArrayOutputStream buf = new ByteArrayOutputStream();
                        byte[] chunk = new byte[16384];
                        int n;
                        while ((n = stream.read(chunk)) > 0) buf.write(chunk, 0, n);
                        text = new String(buf.toByteArray(), StandardCharsets.UTF_8);
                    }
                }
                Map<String, List<String>> headers = new HashMap<>();
                for (Map.Entry<String, List<String>> e : c.getHeaderFields().entrySet())
                    if (e.getKey() != null) headers.put(e.getKey(), e.getValue());
                return new Response(code, c.getResponseMessage(), headers, text,
                        c.getURL().toString());
            } finally {
                c.disconnect();
            }
        }
    }
}
