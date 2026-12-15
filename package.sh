#!/usr/bin/env sh
# Builds and packs LeviTunes.levipack (LeviLaunchroid mod package).
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
DIST="$ROOT/dist"
MOD_ID="LeviTunes"
LIB=liblevi_tunes.so
VERSION="$(sed -n 's/.*"version": *"\([^"]*\)".*/\1/p' "$ROOT/manifest.json")"
OUT="${1:-$ROOT/LeviTunes_V$VERSION.levipack}"
# Optional second argument: also write a .mcmod (the same files, no wrapper folder).
MCMOD="${2:-}"

"$ROOT/build_arm64.sh"
# Online helper dex files (optional; see tools/build_ytbridge.sh).
"$ROOT/tools/build_ytbridge.sh"

rm -rf "$DIST"
mkdir -p "$DIST/$MOD_ID/config" "$DIST/$MOD_ID/resources/ui"
cp "$ROOT/build/$LIB" "$DIST/$MOD_ID/$LIB"
cp "$ROOT/config/config.json" "$ROOT/config/config.schema.json" "$DIST/$MOD_ID/config/"
cp "$ROOT/resources/ui/"*.rgba "$ROOT/resources/ui/assets.json" "$DIST/$MOD_ID/resources/ui/"
if ls "$ROOT/build/ytbridge/"classes*.dex >/dev/null 2>&1; then
  mkdir -p "$DIST/$MOD_ID/ytbridge"
  cp "$ROOT/build/ytbridge/"classes*.dex "$DIST/$MOD_ID/ytbridge/"
  # Tells the mod how many dex files belong to this build (old installs may
  # leave extra classesN.dex files behind).
  ls "$ROOT/build/ytbridge/"classes*.dex | wc -l | tr -d ' ' > "$DIST/$MOD_ID/ytbridge/dexcount.txt"
fi
# Manifest last so LeviLaunchroid's directory observer never sees a manifest
# whose entry library is still being installed.
cp "$ROOT/manifest.json" "$DIST/$MOD_ID/manifest.json"

rm -f "$OUT"
(
  cd "$DIST"
  # Entry library first, manifest last in the ZIP stream.
  zip -q "$OUT" "$MOD_ID/$LIB"
  zip -q "$OUT" "$MOD_ID/config/config.json" "$MOD_ID/config/config.schema.json"
  for f in "$MOD_ID"/resources/ui/*.rgba; do zip -q "$OUT" "$f"; done
  zip -q "$OUT" "$MOD_ID/resources/ui/assets.json"
  for f in "$MOD_ID"/ytbridge/classes*.dex; do [ -f "$f" ] && zip -q "$OUT" "$f"; done
  [ -f "$MOD_ID/ytbridge/dexcount.txt" ] && zip -q "$OUT" "$MOD_ID/ytbridge/dexcount.txt"
  zip -q "$OUT" "$MOD_ID/manifest.json"
)
echo "$OUT"

if [ -n "$MCMOD" ]; then
  rm -f "$MCMOD"
  (
    cd "$DIST/$MOD_ID"
    zip -q "$MCMOD" "$LIB"
    zip -q "$MCMOD" config/config.json config/config.schema.json
    for f in resources/ui/*.rgba; do zip -q "$MCMOD" "$f"; done
    zip -q "$MCMOD" resources/ui/assets.json
    for f in ytbridge/classes*.dex; do [ -f "$f" ] && zip -q "$MCMOD" "$f"; done
    [ -f ytbridge/dexcount.txt ] && zip -q "$MCMOD" ytbridge/dexcount.txt
    zip -q "$MCMOD" manifest.json
  )
  echo "$MCMOD"
fi
