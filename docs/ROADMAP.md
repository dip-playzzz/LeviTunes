# LeviTunes roadmap

Architecture: an embedded dex. A Java layer (`YtBridge`) wraps NewPipeExtractor
and is compiled to a dex that is embedded in the native library and loaded at
runtime with `InMemoryDexClassLoader`, the same way the file picker already is.
The C++ side calls it over JNI and gives the stream URL to the MediaPlayer.

## Phase 1: housekeeping (done)
- Rename to LeviTunes, GPLv3 license, NOTICE with credits.

## Phase 2: prototype (code written, needs on-device testing)
- First test: can the game process reach the internet?
- `YtBridge`: search(query), streamUrl(videoId); build script adds the extractor
  and its dependencies to the dex.
- Search tab in the panel; play one track end to end, behind a Mod Menu toggle.

## Phase 3: polish
- Synced lyrics from LRCLIB (code written, needs on-device testing).
- On-screen lyrics overlay above the hotbar (draggable, transparent; code written, needs on-device testing).
- Playlists, favourites, albums and YouTube playlists by link (1.4.1; code written, needs on-device testing).
- Thumbnails / covers and offline downloads with lyrics (1.4.5; code written, needs on-device testing).
- Queue.

## Phase 4: hardening
- Clear errors when a stream is blocked; a way to update the extractor without
  a full release.

## Open items
- OfflineMusicPlayer license: written permission received (docs/PERMISSION-OfflineMusicPlayer.txt); public confirmation by the author is optional.
- Check the dex size and the JavaScript engine needed for signature decoding.
