#!/usr/bin/env sh
# Builds the online-search helper: YtBridge + NewPipeExtractor (+ dependencies)
# are compiled with Gradle, then dexed with d8 into build/ytbridge/classes*.dex.
# package.sh ships those files next to the native library; the mod loads them at
# runtime with InMemoryDexClassLoader.
# Needs: JDK 17, Gradle, internet (JitPack/Maven Central), Android SDK
# (platform android.jar + build-tools d8). Without them the mod still builds;
# the Online source then reports itself unavailable.
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
OUT="$ROOT/build/ytbridge"
rm -rf "$OUT"
mkdir -p "$OUT"

skip() {
    echo "WARNING: online helper not built ($1); the Online source will be unavailable." >&2
    if [ "${REQUIRE_YTBRIDGE:-0}" = "1" ]; then
        echo "ERROR: REQUIRE_YTBRIDGE=1 but the online helper could not be built." >&2
        exit 1
    fi
    exit 0
}

SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[ -n "$SDK" ] && [ -d "$SDK" ] || skip "no Android SDK"
command -v javac >/dev/null 2>&1 || skip "no javac"
command -v gradle >/dev/null 2>&1 || skip "no gradle"
JAR="$(ls -d "$SDK"/platforms/android-*/android.jar 2>/dev/null | sort -V | tail -n 1 || true)"
D8="$(ls -d "$SDK"/build-tools/*/d8 2>/dev/null | sort -V | tail -n 1 || true)"
[ -n "$JAR" ] || skip "no platform android.jar"
[ -n "$D8" ] || skip "no d8"

gradle -p "$ROOT/ytbridge" --no-daemon --console=plain jar copyDeps copyPatcher || skip "gradle build failed"

# The helper's own jar goes first so its classes land in classes.dex.
RAW="$(ls "$ROOT"/ytbridge/build/libs/*.jar 2>/dev/null || true)
$(ls "$ROOT"/ytbridge/build/deps/*.jar 2>/dev/null || true)"
RAW="$(echo "$RAW" | sed '/^$/d')"
[ -n "$RAW" ] || skip "gradle produced no jars"

# Older Android versions lack a few Java library methods (API 33+) that
# NewPipeExtractor calls, e.g. URLEncoder.encode(String, Charset); that shows
# up as NoSuchMethodError. Redirect those calls to com.levitunes.yt.Compat.
command -v java >/dev/null 2>&1 || skip "no java"
ASMJAR="$(ls "$ROOT"/ytbridge/build/patcher/asm-*.jar 2>/dev/null | head -n 1 || true)"
[ -n "$ASMJAR" ] || skip "asm not downloaded"
PATCHBIN="$ROOT/ytbridge/build/patcher-classes"
PATCHED="$ROOT/ytbridge/build/patched"
rm -rf "$PATCHBIN" "$PATCHED"
mkdir -p "$PATCHBIN" "$PATCHED"
javac -cp "$ASMJAR" -d "$PATCHBIN" "$ROOT/tools/CompatPatcher.java" || skip "patcher compile failed"
APIV="$(ls -d "$SDK"/platforms/android-*/data/api-versions.xml 2>/dev/null | sort -V | tail -n 1 || true)"
APIARGS=""
[ -n "$APIV" ] && APIARGS="--api-versions $APIV --max-api 30"
# shellcheck disable=SC2086
java -cp "$ASMJAR:$PATCHBIN" CompatPatcher $APIARGS "$PATCHED" $RAW | tee "$OUT/compat-report.txt" || skip "patcher failed"
JARS=""
for j in $RAW; do JARS="$JARS $PATCHED/$(basename "$j")"; done
JARS="$(echo "$JARS" | tr ' ' '\n' | sed '/^$/d')"
[ -n "$JARS" ] || skip "patcher produced no jars"
echo "dexing: $(echo "$JARS" | wc -l) jars"
# shellcheck disable=SC2086
"$D8" --release --min-api 26 --lib "$JAR" --output "$OUT" $JARS || skip "d8 failed"
[ -f "$OUT/classes.dex" ] || skip "d8 produced no classes.dex"

echo "online helper: $(ls "$OUT"/classes*.dex | wc -l) dex file(s), $(cat "$OUT"/classes*.dex | wc -c) bytes"
