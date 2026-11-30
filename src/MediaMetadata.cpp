#include "MediaMetadata.hpp"

static constexpr const char* LogTag = "LeviTunes";
static constexpr int ArtworkSize = 256;
extern "C" long lseek(int, long, int);

bool MediaMetadata::initialize(jni::Vm* vm, leviabi::Api* api) {
    mVm = vm;
    mApi = api;
    mReady = mVm && mApi && mApi->registerImage;
    return mReady;
}

void MediaMetadata::shutdown() {
    mVm = nullptr;
    mApi = nullptr;
    mReady = false;
}

u32 MediaMetadata::hashPath(const char* path) const {
    u32 hash = 2166136261u;
    if (path) for (usize i = 0; path[i]; ++i) {
        hash ^= static_cast<u8>(path[i]);
        hash *= 16777619u;
    }
    return hash;
}

bool MediaMetadata::knownArtwork(u32 hash) const {
    for (int i = 0; i < mRegisteredCount; ++i)
        if (mRegisteredHashes[i] == hash) return true;
    return false;
}

void MediaMetadata::rememberArtwork(u32 hash) {
    if (knownArtwork(hash)) return;
    if (mRegisteredCount < static_cast<int>(sizeof(mRegisteredHashes) / sizeof(mRegisteredHashes[0])))
        mRegisteredHashes[mRegisteredCount++] = hash;
}

bool MediaMetadata::extractString(jni::Env* env, jni::JObject retriever,
                                  jni::JMethodId extractMethod, int key,
                                  char* out, usize outSize) {
    if (!env || !retriever || !extractMethod || !out || outSize == 0) return false;
    jni::JValue arg{};
    arg.i = key;
    jni::JString value = reinterpret_cast<jni::JString>(
        jni::callObjectMethodA(env, retriever, extractMethod, &arg));
    if (!value || jni::checkAndClearException(env, "MediaMetadataRetriever.extractMetadata")) {
        if (value) jni::deleteLocalRef(env, value);
        return false;
    }
    const char* chars = jni::getStringUtfChars(env, value, nullptr);
    if (!chars || jni::checkAndClearException(env, "GetStringUTFChars(metadata)")) {
        if (chars) jni::releaseStringUtfChars(env, value, chars);
        jni::deleteLocalRef(env, value);
        return false;
    }
    copyString(out, outSize, chars);
    jni::releaseStringUtfChars(env, value, chars);
    jni::deleteLocalRef(env, value);
    return out[0] != 0;
}

bool MediaMetadata::decodeArtwork(jni::Env* env, jni::JByteArray picture,
                                  const char* imageId, int size) {
    if (!env || !picture || !imageId || !*imageId) return false;
    const int byteCount = jni::getArrayLength(env, picture);
    if (byteCount <= 0 || byteCount > 8 * 1024 * 1024) return false;

    jni::JClass factoryClass = jni::findClass(env, "android/graphics/BitmapFactory");
    jni::JClass bitmapClass = jni::findClass(env, "android/graphics/Bitmap");
    if (!factoryClass || !bitmapClass ||
        jni::checkAndClearException(env, "FindClass(BitmapFactory/Bitmap)")) {
        if (factoryClass) jni::deleteLocalRef(env, factoryClass);
        if (bitmapClass) jni::deleteLocalRef(env, bitmapClass);
        return false;
    }

    jni::JMethodId decode = jni::getStaticMethodId(
        env, factoryClass, "decodeByteArray", "([BII)Landroid/graphics/Bitmap;");
    jni::JMethodId scale = jni::getStaticMethodId(
        env, bitmapClass, "createScaledBitmap",
        "(Landroid/graphics/Bitmap;IIZ)Landroid/graphics/Bitmap;");
    jni::JMethodId getPixels = jni::getMethodId(
        env, bitmapClass, "getPixels", "([IIIIIII)V");
    if (!decode || !scale || !getPixels ||
        jni::checkAndClearException(env, "resolve Bitmap methods")) {
        jni::deleteLocalRef(env, factoryClass);
        jni::deleteLocalRef(env, bitmapClass);
        return false;
    }

    jni::JValue decodeArgs[3]{};
    decodeArgs[0].l = picture;
    decodeArgs[1].i = 0;
    decodeArgs[2].i = byteCount;
    jni::JObject bitmap = jni::callStaticObjectMethodA(env, factoryClass, decode, decodeArgs);
    if (!bitmap || jni::checkAndClearException(env, "BitmapFactory.decodeByteArray")) {
        if (bitmap) jni::deleteLocalRef(env, bitmap);
        jni::deleteLocalRef(env, factoryClass);
        jni::deleteLocalRef(env, bitmapClass);
        return false;
    }

    // Wide pictures (video thumbnails) are cut to a centred square first.
    {
        jni::JMethodId getWidth = jni::getMethodId(env, bitmapClass, "getWidth", "()I");
        jni::JMethodId getHeight = jni::getMethodId(env, bitmapClass, "getHeight", "()I");
        jni::JMethodId cut = jni::getStaticMethodId(
            env, bitmapClass, "createBitmap",
            "(Landroid/graphics/Bitmap;IIII)Landroid/graphics/Bitmap;");
        if (!jni::checkAndClearException(env, "resolve Bitmap crop methods") &&
            getWidth && getHeight && cut) {
            const int w = jni::callIntMethodA(env, bitmap, getWidth, nullptr);
            const int h = jni::callIntMethodA(env, bitmap, getHeight, nullptr);
            if (!jni::checkAndClearException(env, "Bitmap.getWidth/Height") &&
                w > 0 && h > 0 && w != h) {
                const int side = w < h ? w : h;
                jni::JValue cutArgs[5]{};
                cutArgs[0].l = bitmap;
                cutArgs[1].i = (w - side) / 2;
                cutArgs[2].i = (h - side) / 2;
                cutArgs[3].i = side;
                cutArgs[4].i = side;
                jni::JObject square = jni::callStaticObjectMethodA(env, bitmapClass, cut, cutArgs);
                if (square && !jni::checkAndClearException(env, "Bitmap.createBitmap(crop)")) {
                    jni::deleteLocalRef(env, bitmap);
                    bitmap = square;
                } else if (square) {
                    jni::deleteLocalRef(env, square);
                }
            }
        }
    }

    jni::JValue scaleArgs[4]{};
    scaleArgs[0].l = bitmap;
    scaleArgs[1].i = size;
    scaleArgs[2].i = size;
    scaleArgs[3].z = 1;
    jni::JObject scaled = jni::callStaticObjectMethodA(env, bitmapClass, scale, scaleArgs);
    if (!scaled || jni::checkAndClearException(env, "Bitmap.createScaledBitmap")) {
        if (scaled) jni::deleteLocalRef(env, scaled);
        jni::deleteLocalRef(env, bitmap);
        jni::deleteLocalRef(env, factoryClass);
        jni::deleteLocalRef(env, bitmapClass);
        return false;
    }

    const int pixelCount = size * size;
    jni::JIntArray pixelsArray = jni::newIntArray(env, pixelCount);
    jni::JInt* argb = static_cast<jni::JInt*>(malloc(pixelCount * sizeof(jni::JInt)));
    u8* rgba = static_cast<u8*>(malloc(pixelCount * 4u));
    bool ok = pixelsArray && argb && rgba;
    if (ok) {
        jni::JValue pixelArgs[7]{};
        pixelArgs[0].l = pixelsArray;
        pixelArgs[1].i = 0;
        pixelArgs[2].i = size;
        pixelArgs[3].i = 0;
        pixelArgs[4].i = 0;
        pixelArgs[5].i = size;
        pixelArgs[6].i = size;
        jni::callVoidMethodA(env, scaled, getPixels, pixelArgs);
        ok = !jni::checkAndClearException(env, "Bitmap.getPixels");
    }
    if (ok) {
        jni::getIntArrayRegion(env, pixelsArray, 0, pixelCount, argb);
        ok = !jni::checkAndClearException(env, "GetIntArrayRegion(artwork)");
    }
    if (ok) {
        for (int i = 0; i < pixelCount; ++i) {
            const u32 pixel = static_cast<u32>(argb[i]);
            rgba[i * 4 + 0] = static_cast<u8>((pixel >> 16) & 0xFFu);
            rgba[i * 4 + 1] = static_cast<u8>((pixel >> 8) & 0xFFu);
            rgba[i * 4 + 2] = static_cast<u8>(pixel & 0xFFu);
            rgba[i * 4 + 3] = static_cast<u8>((pixel >> 24) & 0xFFu);
        }
        ok = mApi->registerImage(imageId, strlen(imageId), rgba,
                                 static_cast<usize>(pixelCount) * 4u,
                                 size, size);
    }

    if (pixelsArray) jni::deleteLocalRef(env, pixelsArray);
    if (argb) free(argb);
    if (rgba) free(rgba);
    jni::deleteLocalRef(env, scaled);
    jni::deleteLocalRef(env, bitmap);
    jni::deleteLocalRef(env, factoryClass);
    jni::deleteLocalRef(env, bitmapClass);
    return ok;
}


// Decodes an image file (a cached cover) and registers it under `imageId`.
bool MediaMetadata::registerFile(const char* path, const char* imageId, int size) {
    if (!mReady || !path || !*path || !imageId || !*imageId) return false;
    const int fd = open(path, 0 /* O_RDONLY */);
    if (fd < 0) return false;
    const long length = lseek(fd, 0, 2 /* SEEK_END */);
    if (length <= 0 || length > 2 * 1024 * 1024 || lseek(fd, 0, 0) != 0) {
        close(fd);
        return false;
    }
    u8* buffer = static_cast<u8*>(malloc(static_cast<usize>(length)));
    if (!buffer) { close(fd); return false; }
    long total = 0;
    while (total < length) {
        const long got = read(fd, buffer + total, static_cast<usize>(length - total));
        if (got <= 0) break;
        total += got;
    }
    close(fd);
    bool ok = false;
    if (total == length) {
        jni::EnvScope scope(mVm);
        jni::Env* env = scope.get();
        if (env) {
            jni::JByteArray array = jni::newByteArray(env, static_cast<jni::JSize>(length));
            if (array && !jni::checkAndClearException(env, "NewByteArray(cover)")) {
                jni::setByteArrayRegion(env, array, 0, static_cast<jni::JSize>(length),
                                        reinterpret_cast<const jni::JByte*>(buffer));
                if (!jni::checkAndClearException(env, "SetByteArrayRegion(cover)"))
                    ok = decodeArtwork(env, array, imageId, size);
            }
            if (array) jni::deleteLocalRef(env, array);
        }
    }
    free(buffer);
    return ok;
}

void MediaMetadata::ensure(MusicTrack& track) {
    if (track.metadataState != 0 || !mReady || !track.path[0]) return;
    track.metadataState = 1;

    jni::EnvScope scope(mVm);
    jni::Env* env = scope.get();
    if (!env) return;
    jni::JClass retrieverClass = jni::findClass(env, "android/media/MediaMetadataRetriever");
    if (!retrieverClass || jni::checkAndClearException(env, "FindClass(MediaMetadataRetriever)")) {
        if (retrieverClass) jni::deleteLocalRef(env, retrieverClass);
        return;
    }
    jni::JMethodId ctor = jni::getMethodId(env, retrieverClass, "<init>", "()V");
    jni::JMethodId setSource = jni::getMethodId(
        env, retrieverClass, "setDataSource", "(Ljava/lang/String;)V");
    jni::JMethodId extract = jni::getMethodId(
        env, retrieverClass, "extractMetadata", "(I)Ljava/lang/String;");
    jni::JMethodId getPicture = jni::getMethodId(
        env, retrieverClass, "getEmbeddedPicture", "()[B");
    jni::JMethodId release = jni::getMethodId(env, retrieverClass, "release", "()V");
    if (!ctor || !setSource || !extract || !getPicture || !release ||
        jni::checkAndClearException(env, "resolve MediaMetadataRetriever methods")) {
        jni::deleteLocalRef(env, retrieverClass);
        return;
    }

    jni::JObject retriever = jni::newObjectA(env, retrieverClass, ctor, nullptr);
    jni::JString path = jni::newStringUtf(env, track.path);
    if (!retriever || !path || jni::checkAndClearException(env, "create metadata retriever")) {
        if (path) jni::deleteLocalRef(env, path);
        if (retriever) jni::deleteLocalRef(env, retriever);
        jni::deleteLocalRef(env, retrieverClass);
        return;
    }
    jni::JValue sourceArg{};
    sourceArg.l = path;
    jni::callVoidMethodA(env, retriever, setSource, &sourceArg);
    const bool sourceFailed = jni::checkAndClearException(env, "MediaMetadataRetriever.setDataSource");
    jni::deleteLocalRef(env, path);
    if (!sourceFailed) {
        extractString(env, retriever, extract, 7, track.title, sizeof(track.title));
        extractString(env, retriever, extract, 2, track.artist, sizeof(track.artist));
        jni::JByteArray picture = reinterpret_cast<jni::JByteArray>(
            jni::callObjectMethodA(env, retriever, getPicture, nullptr));
        if (!jni::checkAndClearException(env, "MediaMetadataRetriever.getEmbeddedPicture") && picture) {
            const u32 hash = hashPath(track.path);
            snprintf(track.artworkId, sizeof(track.artworkId), "lm_art_%08x", hash);
            if (knownArtwork(hash) || decodeArtwork(env, picture, track.artworkId, ArtworkSize)) {
                rememberArtwork(hash);
                track.metadataState = 2;
            }
            jni::deleteLocalRef(env, picture);
        }
    }
    jni::callVoidMethodA(env, retriever, release, nullptr);
    jni::checkAndClearException(env, "MediaMetadataRetriever.release");
    jni::deleteLocalRef(env, retriever);
    jni::deleteLocalRef(env, retrieverClass);

    // A downloaded song keeps its cover next to it (<id>.jpg).
    if (track.metadataState != 2 && strstr(track.path, "/downloads/")) {
        char cover[560]{};
        copyString(cover, sizeof(cover), track.path);
        char* dot = strrchr(cover, '.');
        if (dot) {
            copyString(dot, sizeof(cover) - static_cast<usize>(dot - cover), ".jpg");
            const u32 hash = hashPath(track.path);
            snprintf(track.artworkId, sizeof(track.artworkId), "lm_art_%08x", hash);
            if (knownArtwork(hash) || registerFile(cover, track.artworkId, ArtworkSize)) {
                rememberArtwork(hash);
                track.metadataState = 2;
            } else {
                track.artworkId[0] = 0;
            }
        }
    }
}
