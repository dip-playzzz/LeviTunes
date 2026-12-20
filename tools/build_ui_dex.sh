#!/usr/bin/env sh
# Compiles java/com/levitunes/ui/*.java to a dex and writes it as a C array
# (build/gen/UiDex.inc) that UiDexBridge.cpp embeds into the native library.
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
GEN="$ROOT/build/gen"
WORK="$ROOT/build/ui_dex"
mkdir -p "$GEN"
rm -rf "$WORK"
mkdir -p "$WORK/classes"

emit_empty() {
    printf '// generated: no dex available\nstatic const unsigned char kUiDex[] = {0};\nstatic const unsigned kUiDexSize = 0;\n' > "$GEN/UiDex.inc"
    echo "WARNING: ui dex not built ($1); embedded dex UI will be unavailable." >&2
    if [ "${REQUIRE_UI_DEX:-0}" = "1" ]; then
        echo "ERROR: REQUIRE_UI_DEX=1 but the dex could not be built." >&2
        exit 1
    fi
    exit 0
}

SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[ -n "$SDK" ] && [ -d "$SDK" ] || emit_empty "no Android SDK"
command -v javac >/dev/null 2>&1 || emit_empty "no javac"
JAR="$(ls -d "$SDK"/platforms/android-*/android.jar 2>/dev/null | sort -V | tail -n 1 || true)"
D8="$(ls -d "$SDK"/build-tools/*/d8 2>/dev/null | sort -V | tail -n 1 || true)"
[ -n "$JAR" ] || emit_empty "no platform android.jar"
[ -n "$D8" ] || emit_empty "no d8"

javac --release 11 -Xlint:-options -classpath "$JAR" -d "$WORK/classes" "$ROOT"/java/com/levitunes/ui/*.java || emit_empty "javac failed"
# shellcheck disable=SC2046
"$D8" --release --min-api 26 --lib "$JAR" --output "$WORK" $(find "$WORK/classes" -name '*.class') || emit_empty "d8 failed"
[ -f "$WORK/classes.dex" ] || emit_empty "d8 produced no classes.dex"

python3 - "$WORK/classes.dex" "$GEN/UiDex.inc" <<'PY'
import sys
data = open(sys.argv[1], 'rb').read()
rows = []
for i in range(0, len(data), 16):
    rows.append('    ' + ', '.join('0x%02x' % b for b in data[i:i+16]) + ',')
with open(sys.argv[2], 'w') as out:
    out.write('// generated from java/com/levitunes/ui by tools/build_ui_dex.sh\n')
    out.write('static const unsigned char kUiDex[] = {\n' + '\n'.join(rows) + '\n};\n')
    out.write('static const unsigned kUiDexSize = %d;\n' % len(data))
PY
echo "ui dex: $(wc -c < "$WORK/classes.dex") bytes"
