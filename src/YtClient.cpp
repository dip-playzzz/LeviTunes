#include "YtClient.hpp"
#include "JniBridge.hpp"

static constexpr const char* LogTag = "LeviTunes";

extern "C" long lseek(int, long, int);

namespace ytclient {
namespace {

jni::JClass gBridge{};
jni::JMethodId gSearch{}, gSearchState{}, gResultCount{}, gResultTitle{},
    gResultArtist{}, gResultId{}, gResultSeconds{}, gResolve{}, gStreamState{},
    gStreamUrl{}, gStreamId{}, gError{}, gLyrics{}, gLyricsState{},
    gLyricsCount{}, gLyricTime{}, gLyricText{}, gLyricsMessage{}, gSearchEx{},
    gOpenList{}, gResultKind{}, gListTitle{};
// Covers, downloads and offline lyrics (helper 1.4.5 and newer).
jni::JMethodId gResultThumb{}, gThumbFetch{}, gThumbsFinished{}, gDownload{},
    gDlState{}, gDlProgress{}, gDlId{}, gDlError{}, gLyricsFile{}, gVersion{},
    gPrefetch{}, gGlassProto{}, gGlassRect{}, gRadioStart{}, gRadioState{},
    gRadioCount{}, gRadioItem{}, gImportStart{}, gImportCancel{}, gImportState{},
    gImportInfo{}, gImportCount{}, gImportItem{}, gImportMissedCount{},
    gImportMissedItem{};
bool gHasMedia{};   // helper can fetch covers and download songs
bool gReady{};
bool gHasLists{};   // helper knows albums / playlists (YtBridge.searchEx etc.)

bool step(jni::Env* env, const char* what, const void* value) {
    if (value && !jni::checkAndClearException(env, what)) return true;
    levi_log(LOG_ERROR_VALUE, LogTag, "online helper: %s failed", what);
    jni::checkAndClearException(env, what);
    return false;
}

void setWhy(char* why, usize capacity, const char* text) {
    if (!why || capacity == 0) return;
    snprintf(why, capacity, "%s", text);
}

// Reads a whole file into a malloc'd buffer (caller frees). Returns size or -1.
long readFile(const char* path, unsigned char** out) {
    const int fd = open(path, 0 /* O_RDONLY */);
    if (fd < 0) return -1;
    const long size = lseek(fd, 0, 2 /* SEEK_END */);
    if (size <= 0 || size > 48L * 1024 * 1024 || lseek(fd, 0, 0) != 0) {
        close(fd);
        return -1;
    }
    unsigned char* buffer = static_cast<unsigned char*>(malloc(static_cast<usize>(size)));
    if (!buffer) { close(fd); return -1; }
    long total = 0;
    while (total < size) {
        const long got = read(fd, buffer + total, static_cast<usize>(size - total));
        if (got <= 0) break;
        total += got;
    }
    close(fd);
    if (total != size) { free(buffer); return -1; }
    *out = buffer;
    return size;
}

bool callString(jni::Env* env, jni::JMethodId method, const jni::JValue* args,
                char* out, usize capacity) {
    if (!out || capacity == 0) return false;
    out[0] = 0;
    jni::JString text = static_cast<jni::JString>(
        jni::callStaticObjectMethodA(env, gBridge, method, args));
    if (jni::checkAndClearException(env, "YtBridge string call") || !text)
        return false;
    const char* chars = jni::getStringUtfChars(env, text);
    if (chars) {
        snprintf(out, capacity, "%s", chars);
        jni::releaseStringUtfChars(env, text, chars);
    }
    jni::deleteLocalRef(env, text);
    return true;
}

int callInt(jni::Env* env, jni::JMethodId method, const jni::JValue* args) {
    const int value = jni::callStaticIntMethodA(env, gBridge, method, args);
    return jni::checkAndClearException(env, "YtBridge int call") ? 0 : value;
}

} // namespace

bool isReady() { return gReady; }
bool hasMediaSupport() { return gReady && gHasMedia; }
bool hasListSupport() { return gReady && gHasLists; }

bool init(const char* modRoot, char* why, usize whyCapacity) {
    if (gReady) return true;
    if (!modRoot || !modRoot[0]) {
        setWhy(why, whyCapacity, "mod folder unknown");
        return false;
    }
    jni::Vm* vm = jni::javaVm();
    if (!vm) { setWhy(why, whyCapacity, "no Java VM"); return false; }

    // Gather classes.dex, classes2.dex, ...
    unsigned char* data[8]{};
    long sizes[8]{};
    int count = 0;
    // dexcount.txt (written at packaging time) lists how many dex files belong
    // to this build, so leftovers of an older install are never loaded.
    int maxDex = 8;
    {
        char countPath[640];
        snprintf(countPath, sizeof(countPath), "%s/ytbridge/dexcount.txt", modRoot);
        unsigned char* text = nullptr;
        const long size = readFile(countPath, &text);
        if (size > 0 && text) {
            int value = 0;
            for (long i = 0; i < size && i < 4 && text[i] >= '0' && text[i] <= '9'; ++i)
                value = value * 10 + (text[i] - '0');
            if (value >= 1 && value <= 8) maxDex = value;
        }
        if (text) free(text);
    }
    for (int i = 1; i <= maxDex; ++i) {
        char path[640];
        if (i == 1) snprintf(path, sizeof(path), "%s/ytbridge/classes.dex", modRoot);
        else snprintf(path, sizeof(path), "%s/ytbridge/classes%d.dex", modRoot, i);
        sizes[count] = readFile(path, &data[count]);
        if (sizes[count] < 0) break;
        ++count;
    }
    if (count == 0) {
        levi_log(LOG_WARN_VALUE, LogTag,
                 "online helper: no dex files in %s/ytbridge", modRoot);
        setWhy(why, whyCapacity, "helper files missing (ytbridge folder)");
        return false;
    }

    auto freeAll = [&]() { for (int i = 0; i < count; ++i) free(data[i]); };

    jni::EnvScope scope(vm);
    jni::Env* env = scope.get();
    if (!env) { freeAll(); setWhy(why, whyCapacity, "no JNI env"); return false; }

    jni::JClass bufferClass = jni::findClass(env, "java/nio/ByteBuffer");
    jni::JMethodId wrap = jni::getStaticMethodId(env, bufferClass, "wrap",
                                                 "([B)Ljava/nio/ByteBuffer;");
    if (!step(env, "find ByteBuffer.wrap", wrap)) {
        freeAll(); setWhy(why, whyCapacity, "JNI error (ByteBuffer)"); return false;
    }
    jni::JArray buffers = jni::newObjectArray(env, count, bufferClass, nullptr);
    if (!step(env, "allocate ByteBuffer[]", buffers)) {
        freeAll(); setWhy(why, whyCapacity, "JNI error (array)"); return false;
    }
    for (int i = 0; i < count; ++i) {
        jni::JByteArray bytes = jni::newByteArray(env, static_cast<jni::JSize>(sizes[i]));
        if (!step(env, "allocate dex array", bytes)) {
            freeAll(); setWhy(why, whyCapacity, "out of memory loading helper"); return false;
        }
        jni::setByteArrayRegion(env, bytes, 0, static_cast<jni::JSize>(sizes[i]),
                                reinterpret_cast<const jni::JByte*>(data[i]));
        free(data[i]);
        data[i] = nullptr;
        jni::JValue wrapArg{};
        wrapArg.l = bytes;
        jni::JObject buffer = jni::callStaticObjectMethodA(env, bufferClass, wrap, &wrapArg);
        if (!step(env, "ByteBuffer.wrap", buffer)) {
            freeAll(); setWhy(why, whyCapacity, "JNI error (wrap)"); return false;
        }
        jni::setObjectArrayElement(env, buffers, i, buffer);
        jni::deleteLocalRef(env, buffer);
        jni::deleteLocalRef(env, bytes);
    }
    // Freed above one by one; make freeAll a no-op for the rest of the function.
    count = 0;

    jni::JClass loaderClass = jni::findClass(env, "dalvik/system/InMemoryDexClassLoader");
    if (!step(env, "find InMemoryDexClassLoader", loaderClass)) {
        setWhy(why, whyCapacity, "Android too old for the helper"); return false;
    }
    jni::JMethodId loaderCtor = jni::getMethodId(
        env, loaderClass, "<init>", "([Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
    if (!step(env, "find InMemoryDexClassLoader.<init>", loaderCtor)) {
        setWhy(why, whyCapacity, "Android too old for the helper (needs 8.1+)"); return false;
    }
    // Parent = boot loader: the helper brings its own copies of its libraries
    // and must not pick up different versions from the launcher app.
    jni::JValue loaderArgs[2]{};
    loaderArgs[0].l = buffers;
    loaderArgs[1].l = nullptr;
    jni::JObject loader = jni::newObjectA(env, loaderClass, loaderCtor, loaderArgs);
    if (!step(env, "create InMemoryDexClassLoader", loader)) {
        setWhy(why, whyCapacity, "could not load helper dex"); return false;
    }

    jni::JClass classLoaderClass = jni::findClass(env, "java/lang/ClassLoader");
    jni::JMethodId loadClass = jni::getMethodId(
        env, classLoaderClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    if (!step(env, "find ClassLoader.loadClass", loadClass)) {
        setWhy(why, whyCapacity, "JNI error (loadClass)"); return false;
    }
    jni::JString className = jni::newStringUtf(env, "com.levitunes.yt.YtBridge");
    jni::JValue nameArg{};
    nameArg.l = className;
    jni::JObject bridge = jni::callObjectMethodA(env, loader, loadClass, &nameArg);
    if (!step(env, "load YtBridge", bridge)) {
        setWhy(why, whyCapacity, "helper class not found in dex"); return false;
    }
    jni::JClass bridgeGlobal = static_cast<jni::JClass>(jni::newGlobalRef(env, bridge));
    if (!step(env, "pin YtBridge", bridgeGlobal)) {
        setWhy(why, whyCapacity, "JNI error (pin)"); return false;
    }

    // A missing method leaves a NoSuchMethodError pending; it must be cleared
    // before the next JNI call or the VM aborts the whole game.
    auto method = [&](const char* name, const char* signature) {
        jni::JMethodId id = jni::getStaticMethodId(env, bridgeGlobal, name, signature);
        if (jni::checkAndClearException(env, name)) return static_cast<jni::JMethodId>(nullptr);
        return id;
    };
    jni::JMethodId ping = method("ping", "()Z");
    gSearch = method("search", "(Ljava/lang/String;)V");
    gSearchEx = method("searchEx", "(Ljava/lang/String;I)V");
    gOpenList = method("openList", "(Ljava/lang/String;)V");
    gResultKind = method("resultKind", "(I)I");
    gListTitle = method("listTitle", "()Ljava/lang/String;");
    gResultThumb = method("resultThumb", "(I)Ljava/lang/String;");
    gThumbFetch = method("thumbFetch", "(Ljava/lang/String;Ljava/lang/String;)V");
    gThumbsFinished = method("thumbsFinished", "()I");
    gDownload = method("download",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;ILjava/lang/String;)V");
    gDlState = method("downloadState", "()I");
    gDlProgress = method("downloadProgress", "()I");
    gDlId = method("downloadId", "()Ljava/lang/String;");
    gDlError = method("downloadError", "()Ljava/lang/String;");
    gLyricsFile = method("lyricsFile", "(Ljava/lang/String;)V");
    gVersion = method("version", "()Ljava/lang/String;");
    gPrefetch = method("prefetch", "(Ljava/lang/String;)V");
    gGlassProto = method("glassProto", "(Z)V");
    gGlassRect = method("glassRect", "(FFFFFIIZ)V");
    gRadioStart = method("radioStart", "(Ljava/lang/String;)V");
    gRadioState = method("radioState", "()I");
    gRadioCount = method("radioCount", "()I");
    gRadioItem = method("radioItem", "(I)Ljava/lang/String;");
    gImportStart = method("importStart", "(Ljava/lang/String;)V");
    gImportCancel = method("importCancel", "()V");
    gImportState = method("importState", "()I");
    gImportInfo = method("importInfo", "()Ljava/lang/String;");
    gImportCount = method("importCount", "()I");
    gImportItem = method("importItem", "(I)Ljava/lang/String;");
    gImportMissedCount = method("importMissedCount", "()I");
    gImportMissedItem = method("importMissedItem", "(I)Ljava/lang/String;");
    gHasMedia = gResultThumb && gThumbFetch && gThumbsFinished && gDownload &&
                gDlState && gDlProgress && gDlId && gDlError && gLyricsFile;
    gSearchState = method("searchState", "()I");
    gResultCount = method("resultCount", "()I");
    gResultTitle = method("resultTitle", "(I)Ljava/lang/String;");
    gResultArtist = method("resultArtist", "(I)Ljava/lang/String;");
    gResultId = method("resultId", "(I)Ljava/lang/String;");
    gResultSeconds = method("resultSeconds", "(I)I");
    gResolve = method("resolve", "(Ljava/lang/String;)V");
    gStreamState = method("streamState", "()I");
    gStreamUrl = method("streamUrl", "()Ljava/lang/String;");
    gStreamId = method("streamId", "()Ljava/lang/String;");
    gError = method("error", "()Ljava/lang/String;");
    gLyrics = method("lyrics", "(Ljava/lang/String;Ljava/lang/String;I)V");
    gLyricsState = method("lyricsState", "()I");
    gLyricsCount = method("lyricsCount", "()I");
    gLyricTime = method("lyricTimeMs", "(I)I");
    gLyricText = method("lyricText", "(I)Ljava/lang/String;");
    gLyricsMessage = method("lyricsMessage", "()Ljava/lang/String;");
    const bool all = ping && gSearch && gSearchState && gResultCount &&
                     gResultTitle && gResultArtist && gResultId &&
                     gResultSeconds && gResolve && gStreamState && gStreamUrl &&
                     gStreamId && gError && gLyrics && gLyricsState &&
                     gLyricsCount && gLyricTime && gLyricText &&
                     gLyricsMessage;
    // Albums / playlists need a newer helper; an older one still searches songs.
    gHasLists = gSearchEx && gOpenList && gResultKind && gListTitle;
    if (!gHasLists)
        levi_log(LOG_WARN_VALUE, LogTag,
                 "online helper is older than the mod: albums and playlists are off");
    if (!gHasMedia)
        levi_log(LOG_WARN_VALUE, LogTag,
                 "online helper is older than the mod: covers and downloads are off");
    if (!step(env, "find YtBridge methods", all ? static_cast<const void*>(ping) : nullptr)) {
        char helper[24]{};
        if (gVersion) callString(env, gVersion, nullptr, helper, sizeof(helper));
        char text[120]{};
        snprintf(text, sizeof(text),
                 "Helper files do not match mod %s (helper %s). Reinstall the .levipack",
                 ModVersion, helper[0] ? helper : "old");
        setWhy(why, whyCapacity, text); return false;
    }
    // Run the class initialiser and prove the helper is alive.
    const bool alive = jni::callStaticBooleanMethodA(env, bridgeGlobal, ping, nullptr) != 0;
    if (jni::checkAndClearException(env, "YtBridge.ping") || !alive) {
        setWhy(why, whyCapacity, "helper failed to start"); return false;
    }
    gBridge = bridgeGlobal;
    gReady = true;
    levi_log(LOG_INFO_VALUE, LogTag, "online helper ready (%s/ytbridge)", modRoot);
    return true;
}

bool search(const char* query, int filter) {
    if (!gReady || !query || !query[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString text = jni::newStringUtf(env, query);
    if (!gHasLists) {
        // Older helper: songs only.
        if (filter != 0) { if (text) jni::deleteLocalRef(env, text); return false; }
        jni::JValue arg{};
        arg.l = text;
        jni::callStaticVoidMethodA(env, gBridge, gSearch, &arg);
        if (text) jni::deleteLocalRef(env, text);
        return !jni::checkAndClearException(env, "YtBridge.search");
    }
    jni::JValue args[2]{};
    args[0].l = text;
    args[1].i = filter;
    jni::callStaticVoidMethodA(env, gBridge, gSearchEx, args);
    if (text) jni::deleteLocalRef(env, text);
    return !jni::checkAndClearException(env, "YtBridge.searchEx");
}

bool openList(const char* link) {
    if (!gReady || !gHasLists || !link || !link[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString text = jni::newStringUtf(env, link);
    jni::JValue arg{};
    arg.l = text;
    jni::callStaticVoidMethodA(env, gBridge, gOpenList, &arg);
    if (text) jni::deleteLocalRef(env, text);
    return !jni::checkAndClearException(env, "YtBridge.openList");
}

bool listTitle(char* out, usize capacity) {
    if (!gReady || !gHasLists) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env && callString(env, gListTitle, nullptr, out, capacity) && out[0];
}

bool resolve(const char* videoId) {
    if (!gReady || !videoId || !videoId[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString text = jni::newStringUtf(env, videoId);
    jni::JValue arg{};
    arg.l = text;
    jni::callStaticVoidMethodA(env, gBridge, gResolve, &arg);
    if (text) jni::deleteLocalRef(env, text);
    return !jni::checkAndClearException(env, "YtBridge.resolve");
}

// Resolves a track in the background so playing it starts sooner.
void prefetch(const char* videoId) {
    if (!gReady || !gPrefetch || !videoId || !videoId[0]) return;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return;
    jni::JString text = jni::newStringUtf(env, videoId);
    jni::JValue arg{};
    arg.l = text;
    jni::callStaticVoidMethodA(env, gBridge, gPrefetch, &arg);
    if (text) jni::deleteLocalRef(env, text);
    jni::checkAndClearException(env, "YtBridge.prefetch");
}

Status poll() {
    Status status{};
    if (!gReady) return status;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return status;
    status.search = callInt(env, gSearchState, nullptr);
    status.stream = callInt(env, gStreamState, nullptr);
    status.resultCount = callInt(env, gResultCount, nullptr);
    if (status.resultCount > MaxResults) status.resultCount = MaxResults;
    return status;
}

bool result(int index, char* title, usize titleCap, char* artist,
            usize artistCap, char* id, usize idCap, int& seconds, int& kind) {
    if (!gReady) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.i = index;
    const bool ok = callString(env, gResultTitle, &arg, title, titleCap) &&
                    callString(env, gResultArtist, &arg, artist, artistCap) &&
                    callString(env, gResultId, &arg, id, idCap);
    seconds = callInt(env, gResultSeconds, &arg);
    kind = gHasLists ? callInt(env, gResultKind, &arg) : 0;
    return ok && id[0] != 0;
}

bool streamUrl(char* out, usize capacity) {
    if (!gReady) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env && callString(env, gStreamUrl, nullptr, out, capacity) && out[0];
}

bool streamId(char* out, usize capacity) {
    if (!gReady) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env && callString(env, gStreamId, nullptr, out, capacity);
}

bool errorText(char* out, usize capacity) {
    if (!gReady) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env && callString(env, gError, nullptr, out, capacity) && out[0];
}

bool lyrics(const char* artist, const char* title, int seconds) {
    if (!gReady || !title || !title[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString a = jni::newStringUtf(env, artist ? artist : "");
    jni::JString t = jni::newStringUtf(env, title);
    jni::JValue args[3]{};
    args[0].l = a;
    args[1].l = t;
    args[2].i = seconds;
    jni::callStaticVoidMethodA(env, gBridge, gLyrics, args);
    if (a) jni::deleteLocalRef(env, a);
    if (t) jni::deleteLocalRef(env, t);
    return !jni::checkAndClearException(env, "YtBridge.lyrics");
}

LyricsStatus lyricsPoll() {
    LyricsStatus status{};
    if (!gReady) return status;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return status;
    status.state = callInt(env, gLyricsState, nullptr);
    status.count = callInt(env, gLyricsCount, nullptr);
    return status;
}

bool lyricLine(int index, char* text, usize textCap, int& timeMs) {
    if (!gReady) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.i = index;
    timeMs = callInt(env, gLyricTime, &arg);
    callString(env, gLyricText, &arg, text, textCap);
    return true;
}

bool lyricsMessage(char* out, usize capacity) {
    if (!gReady) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env && callString(env, gLyricsMessage, nullptr, out, capacity) && out[0];
}

bool resultThumb(int index, char* out, usize capacity) {
    if (!gReady || !gHasMedia) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.i = index;
    return callString(env, gResultThumb, &arg, out, capacity) && out[0];
}

bool thumbFetch(const char* url, const char* destPath) {
    if (!gReady || !gHasMedia || !url || !url[0] || !destPath || !destPath[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString u = jni::newStringUtf(env, url);
    jni::JString d = jni::newStringUtf(env, destPath);
    jni::JValue args[2]{};
    args[0].l = u;
    args[1].l = d;
    jni::callStaticVoidMethodA(env, gBridge, gThumbFetch, args);
    if (u) jni::deleteLocalRef(env, u);
    if (d) jni::deleteLocalRef(env, d);
    return !jni::checkAndClearException(env, "YtBridge.thumbFetch");
}

int thumbsFinished() {
    if (!gReady || !gHasMedia) return 0;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env ? callInt(env, gThumbsFinished, nullptr) : 0;
}

bool download(const char* id, const char* dir, const char* title,
              const char* artist, int seconds, const char* thumbUrl) {
    if (!gReady || !gHasMedia || !id || !id[0] || !dir || !dir[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString a = jni::newStringUtf(env, id);
    jni::JString b = jni::newStringUtf(env, dir);
    jni::JString c = jni::newStringUtf(env, title ? title : "");
    jni::JString d = jni::newStringUtf(env, artist ? artist : "");
    jni::JString e = jni::newStringUtf(env, thumbUrl ? thumbUrl : "");
    jni::JValue args[6]{};
    args[0].l = a;
    args[1].l = b;
    args[2].l = c;
    args[3].l = d;
    args[4].i = seconds;
    args[5].l = e;
    jni::callStaticVoidMethodA(env, gBridge, gDownload, args);
    jni::JString all[5] = {a, b, c, d, e};
    for (jni::JString ref : all) if (ref) jni::deleteLocalRef(env, ref);
    return !jni::checkAndClearException(env, "YtBridge.download");
}

DownloadStatus downloadPoll() {
    DownloadStatus status{};
    if (!gReady || !gHasMedia) return status;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return status;
    status.state = callInt(env, gDlState, nullptr);
    status.percent = callInt(env, gDlProgress, nullptr);
    callString(env, gDlId, nullptr, status.id, sizeof(status.id));
    if (status.state == Failed)
        callString(env, gDlError, nullptr, status.error, sizeof(status.error));
    return status;
}

bool lyricsFromFile(const char* path) {
    if (!gReady || !gHasMedia || !path || !path[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString text = jni::newStringUtf(env, path);
    jni::JValue arg{};
    arg.l = text;
    jni::callStaticVoidMethodA(env, gBridge, gLyricsFile, &arg);
    if (text) jni::deleteLocalRef(env, text);
    return !jni::checkAndClearException(env, "YtBridge.lyricsFile");
}

// Real glass: master switch (helper 1.9.0+).
bool glassProto(bool on) {
    if (!gReady || !gGlassProto) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.z = on ? 1 : 0;
    jni::callStaticVoidMethodA(env, gBridge, gGlassProto, &arg);
    return !jni::checkAndClearException(env, "YtBridge.glassProto");
}

// Real glass: where the native panel is (helper 1.9.1+).
bool glassRect(float x, float y, float w, float h, float radius, int viewW,
               int viewH, bool visible) {
    if (!gReady || !gGlassRect) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue args[8]{};
    args[0].f = x; args[1].f = y; args[2].f = w; args[3].f = h; args[4].f = radius;
    args[5].i = viewW; args[6].i = viewH; args[7].z = visible ? 1 : 0;
    jni::callStaticVoidMethodA(env, gBridge, gGlassRect, args);
    return !jni::checkAndClearException(env, "YtBridge.glassRect");
}

// ---- radio: songs like the one playing (helper 1.10.1+) ------------------
bool hasRadioSupport() {
    return gReady && gRadioStart && gRadioState && gRadioCount && gRadioItem;
}

bool radioStart(const char* videoId) {
    if (!hasRadioSupport() || !videoId || !videoId[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString text = jni::newStringUtf(env, videoId);
    jni::JValue arg{};
    arg.l = text;
    jni::callStaticVoidMethodA(env, gBridge, gRadioStart, &arg);
    if (text) jni::deleteLocalRef(env, text);
    return !jni::checkAndClearException(env, "YtBridge.radioStart");
}

int radioState() {
    if (!hasRadioSupport()) return Idle;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return Idle;
    return callInt(env, gRadioState, nullptr);
}

int radioCount() {
    if (!hasRadioSupport()) return 0;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return 0;
    return callInt(env, gRadioCount, nullptr);
}

bool radioItem(int index, char* line, usize capacity) {
    if (!hasRadioSupport() || !line || capacity == 0) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.i = index;
    return callString(env, gRadioItem, &arg, line, capacity);
}

// ---- playlist import (helper 1.11.1+) -------------------------------------
bool hasImportSupport() {
    return gReady && gImportStart && gImportCancel && gImportState && gImportInfo &&
           gImportCount && gImportItem && gImportMissedCount && gImportMissedItem;
}

bool importStart(const char* link) {
    if (!hasImportSupport() || !link || !link[0]) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JString text = jni::newStringUtf(env, link);
    jni::JValue arg{};
    arg.l = text;
    jni::callStaticVoidMethodA(env, gBridge, gImportStart, &arg);
    if (text) jni::deleteLocalRef(env, text);
    return !jni::checkAndClearException(env, "YtBridge.importStart");
}

void importCancel() {
    if (!hasImportSupport()) return;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return;
    jni::callStaticVoidMethodA(env, gBridge, gImportCancel, nullptr);
    jni::checkAndClearException(env, "YtBridge.importCancel");
}

int importState() {
    if (!hasImportSupport()) return Idle;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env ? callInt(env, gImportState, nullptr) : Idle;
}

int importCount() {
    if (!hasImportSupport()) return 0;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env ? callInt(env, gImportCount, nullptr) : 0;
}

int importMissedCount() {
    if (!hasImportSupport()) return 0;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env ? callInt(env, gImportMissedCount, nullptr) : 0;
}

bool importInfo(char* line, usize capacity) {
    if (!hasImportSupport() || !line || capacity == 0) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    return env && callString(env, gImportInfo, nullptr, line, capacity);
}

bool importItem(int index, char* line, usize capacity) {
    if (!hasImportSupport() || !line || capacity == 0) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.i = index;
    return callString(env, gImportItem, &arg, line, capacity);
}

bool importMissedItem(int index, char* line, usize capacity) {
    if (!hasImportSupport() || !line || capacity == 0) return false;
    jni::EnvScope scope(jni::javaVm());
    jni::Env* env = scope.get();
    if (!env) return false;
    jni::JValue arg{};
    arg.i = index;
    return callString(env, gImportMissedItem, &arg, line, capacity);
}

} // namespace ytclient
