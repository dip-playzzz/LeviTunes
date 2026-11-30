# Changelog

Versions follow the rule: a hotfix adds 1 to the last number; a bigger update
jumps (for example 1.3.4 to 1.4.1).

## 1.4.5
- Fixed: stopping or pausing while a song is still loading froze the game
  (app not responding). Stop now cancels the load straight away.
- Streams that take more than 15 seconds to open are cancelled with
  "Stream took too long".
- New: album covers and thumbnails in search results, albums, playlists and the
  player. Local songs show their embedded cover in the list too.
- New: download songs for offline playback (`...` menu or **SAVE** in the
  player). A toast shows when the download is finished. Lyrics, cover and
  title are saved with it; downloaded songs play and show lyrics offline.
- New: "What's new" card after an update, and a **What's New** button in the
  Mod Menu settings.
- Fixed: random gaps inside long titles (text is now drawn as one piece).
- Clearer message when the helper files do not match the mod version: it shows
  both versions and says to reinstall the `.levipack`.
- Note: the helper files changed. Reinstall the full `.levipack`.

## 1.4.3
- Stream probing and clearer errors when YouTube refuses a stream.

## 1.4.2
- Crash hardening: a helper that is older than the mod no longer aborts the
  game; albums and playlists switch off instead.

## 1.4.1
- Playlists, favourites, albums and YouTube playlists by link; `...` row menu.

## 1.3.4
- Android 11 compatibility fixes for the online helper; lyrics on the game
  screen; synced lyrics panel.
