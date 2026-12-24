# LeviTunes

> **Status: early development (1.12.2).** LeviTunes is the LeviMusic local
> player plus a floating headphone button and an experimental **Online** source
> (YouTube Music search and streaming, see below). Plans are in
> [docs/ROADMAP.md](docs/ROADMAP.md). Not affiliated with Spotify,
> YouTube, Google, Mojang or Microsoft.

In-game local music player for LeviLaunchroid (Minecraft Bedrock, Android, ARM64).
Built on the OfflineMusicPlayer V1.6.0 engine and UI, rebranded and verified
against the current `libpreloader.so`.

## Requirements
- Android, ARM64 (arm64-v8a), with **LeviLauncher / LeviLaunchroid** (mods are
  loaded by its preloader). Not a Windows mod.
- Local music, the floating button, Glass UI, normal and 3D lyrics work on
  Minecraft Bedrock 1.2x and newer builds the launcher supports.
- **World lyrics** (3D blocks in the game world) works **only** on Minecraft
  **1.26.70.3** and **1.26.71.1**. On other builds it stays off and the 3D
  drum is used.
- The Online source needs an internet connection. Singleplayer and
  multiplayer both work; the mod only plays audio and draws its own UI.

## Installation
1. Download `LeviTunes.mcmod` (or `LeviTunes_V1.12.2.levipack`) from the
   [latest release](https://github.com/dip-playzzz/LeviTunes/releases).
2. Open it with LeviLauncher (or import it in the launcher's mod list) and
   enable **LeviTunes**.
3. Start Minecraft. The panel starts closed: tap the floating headphone
   button to open it, or use the **LeviTunes** module in the Mod Menu.
4. Add songs: Mod Menu > **Import Songs**, or use the Online source.

## Features
- Compact single-card player (560x410 base units) in the LeviVC style: soft dark
  surfaces, mint accent, status chip, drag the header to move it
- Scrollable song list (drag to scroll, momentum fling, scroll indicator); the
  source chip cycles All music / each folder, the sort chip cycles the order
- Redraws only when something changes (about 7 fps while playing, once on
  state changes) instead of 20 times a second, so the game keeps its FPS
- Theme, scale and opacity options (dark/light/system theme)
- Folder scanning: `Music`, `Download`, `Downloads` + your own `music_directories`;
  every non-empty folder becomes a playlist tab; hot-reloads when the config changes
- Play / pause / stop / next / previous, seek bar, volume + mute
- Shuffle, loop off / all / one (scoped to the playlist playback started in)
- Search, sort (scan order, title, artist), paging
- Embedded album artwork and ID3 title/artist
- Real FFT spectrum (needs RECORD_AUDIO) or a permission-free animated fallback
- Mod Menu settings: volume, UI opacity/scale, auto-resolution scale, UI mode,
  library limit, loop, shuffle, Pause/Stop and Import Songs buttons
- Panel position, page, sort and playlist are remembered
- Never autoplays on game start
- Floating headphone button: tap it to show/hide the player panel without
  opening the Mod Menu; drag it to move it (position is remembered). A green
  dot appears on it while music plays with the panel hidden. Turn it off with
  "Show Floating Button" in the Mod Menu or `show_floating_button` in config.

## Importing songs
Open the **LeviTunes module** in the Mod Menu and press **Import Songs (Google
Files)**. Android's own file picker (Google Files / Documents UI) opens on top of
the game:

- Pick one or many audio files (mp3, m4a, aac, ogg, opus, wav, flac, ...).
- They are copied into `/storage/emulated/0/Android/media/<launcher package>/LeviTunes`
  (falls back to `<mod folder>/music`). That folder is always scanned, needs no
  storage permission, and survives mod re-imports and launcher updates.
- When the copy finishes the library refreshes by itself; check `levitunes.log`
  for `import finished`. Existing files are never overwritten (copies get `(2)`).

How it works: a tiny Java helper (`java/com/levitunes/picker`) is compiled to a
dex during the build, embedded into the `.so`, and loaded at runtime with
`InMemoryDexClassLoader`. It adds a headless Fragment to the running activity to
receive the picker result. If the dex is missing the module still works and the
log says `system file picker unavailable`.

## Config
`config/config.json` inside the mod folder (schema: `config.schema.json`):

```json
{
  "music_directories": ["/storage/emulated/0/Music", "/storage/emulated/0/Download"],
  "ui_mode": 0,
  "volume_percent": 80
}
```

## Build
Needs the Android NDK r28 (28.2.13676358).

```sh
export ANDROID_NDK_ROOT=/path/to/ndk/28.2.13676358
./package.sh          # -> LeviTunes_V1.12.2.levipack
```

GitHub Actions (`.github/workflows/android.yml`) does the same and uploads
the `.levipack` and the raw `.so`.

## Troubleshooting
The mod writes a log next to its library, in the same folder as `config/`:
`<mod folder>/levitunes.log` (also sent to logcat under the tag `LeviTunes`).
The first lines of a session show the build time (`build <date> <time>`), so
you can confirm which build is installed. Every load/enable step is logged, so the last line shows where something
failed or hung. Send that file when reporting a problem.

## Preloader compatibility
The mod mirrors a few preloader structs in `include/LeviAbi.hpp` and talks to
`libpreloader.so` through `dlsym`, so it has no SDK or libminecraftpe link-time
dependency. After a LeviLaunchroid update run:

```sh
tools/verify_preloader.sh /path/to/libpreloader.so
```

Last verified: build id `5790e73466e108098540d65efd7898e2c1a0490a`
(see `compat/verified-target.json`).

## Layout
- `src/main.cpp` – mod entry (`PLGetModRegistration`)
- `src/LeviTunesMod.cpp` – lifecycle and Mod Menu setting handling
- `src/AndroidMediaPlayer.cpp`, `src/JniBridge.cpp` – JNI MediaPlayer/Visualizer
- `src/MusicLibrary.cpp`, `src/MediaMetadata.cpp` – scanning, tags, artwork
- `src/NativeMusicUi.cpp` – HUD, input, playback queue
- `src/LeviAbi.cpp`, `src/Mod*Hook.cpp`, `src/Compatibility.cpp` – preloader glue
- `resources/ui/*.rgba` – panel textures (packed into the `.levipack`)

## Online source (experimental)
Tap the source chip until it says **YT Songs**, type a song or artist, then tap
**Search** (or press Enter). Tap a result to stream it. Next/previous, shuffle
and loop work on the result list. If something fails, the line under the title
shows the reason. Streaming from YouTube may violate YouTube's terms of
service, use it at your own risk.

How it is built: `ytbridge/` is a small Java library (NewPipeExtractor,
GPLv3). `tools/build_ytbridge.sh` compiles it with Gradle and dexes it with d8;
`package.sh` ships the result as `ytbridge/classes*.dex` inside the .levipack.
The mod loads it at runtime. The extractor version is in
`ytbridge/extractor-version.txt`; YouTube changes often, so bump it to the
newest NewPipeExtractor release when search or playback stops working.
Building it needs JDK 17, Gradle and internet access (the GitHub workflow
sets this up); without them the mod still builds, minus the Online source.

## Playlists, favourites and albums
The source chip cycles: All music, your folders, **YT Songs**, **YT Albums**,
**YT Lists** (YouTube playlists), **Playlists**.

- Every song row has a **...** button on its right. It opens a small menu:
  add or remove a favourite, add the song to one of your playlists (or a new
  one), show more from the same artist, or remove it from the playlist you are
  viewing. It works for local songs and online songs.
- **Playlists** tab: type a name in the search box and tap **Create**. Tap a
  playlist to open it, **Back** to leave. The **...** button on a playlist
  renames it (type the new name in the search box first) or deletes it (tap
  twice). **Favourites** is built in and cannot be deleted. Playlists may mix
  local and online songs and are saved in `playlists.tsv` in the mod folder.
- **YouTube playlist by link:** paste a YouTube or YouTube Music playlist link
  into the search box. On **Playlists** tap **Create** to keep it as a *live*
  playlist: only the link is saved and the songs are fetched each time you open
  it, so it follows changes on YouTube. In any YouTube tab, pressing Search
  with a link opens the playlist without saving it. Up to 200 songs are loaded.
- **Albums:** use the **YT Albums** chip, search, and tap an album to see its
  tracks. Albums and YouTube playlists also have a **...** menu with
  "Save as live playlist".

## Covers and offline downloads

- **Covers:** search results, albums, playlists and the player show the song's
  cover. Covers are cached in `thumbs/` inside the mod folder.
- **Download:** use the `...` menu of a song and pick **Download for offline**,
  or tap **SAVE** next to the title of the song that is playing. A toast shows
  when it is finished. Files go to `downloads/` in the mod folder as
  `<video id>.m4a`, with the lyrics (`.lrc`), cover (`.jpg`) and title
  (`.info`) next to them.
- Downloaded songs appear in the library (source **downloads**) and play
  without internet, with their lyrics. Delete them from the same `...` menu.
- Downloads are for your own offline listening.

## Synced lyrics
Tap the **song title or artwork** in the player strip (a small "LYRICS" label
sits beside the artist) to swap the list for a lyrics view. Lyrics come from
[LRCLIB](https://lrclib.net) and work for online and local tracks, using the
track's title and artist. Lines follow the playback position; if no synced
lyrics exist the view says so. Search, the source chip or the sort/search chip
take you back to the list. Lyrics need the online helper to be present.

### Lyrics on the game screen
Turn on **Show Lyrics On Screen** in the Mod Menu (off by default). The current
line and a dimmed next line appear above the hotbar on a fully transparent
background (text has a soft shadow for readability). To move it, open the
player panel: the overlay shows a faint frame and can be dragged anywhere
outside the panel; the position is remembered. While the panel is closed the
overlay never captures touches, so it can't block the game.

## Settings
Everything is in the **LeviTunes** module of the Mod Menu: volume, UI opacity
and scale, **UI Style** (Classic / Glass), **Lyrics Style** (Normal / 3D /
World), World Lyrics Color, Show Lyrics On Screen, floating button, Pause /
Stop, Import Songs and What's New. Shuffle and loop are on the player panel.

## Contact
Open an issue on the
[GitHub repository](https://github.com/dip-playzzz/LeviTunes/issues).

## Credits
See [NOTICE.md](NOTICE.md). The engine and UI derive from OfflineMusicPlayer by
TheRealBatu (via LeviMusic).

## License
LeviTunes is released under the **GNU General Public License v3.0**, see
[LICENSE](LICENSE). The original LeviMusic project is separate and is not
relicensed by this repository.

The OfflineMusicPlayer author (TheRealBatu) has given written permission to
release this tree under the GPLv3, see
[docs/PERMISSION-OfflineMusicPlayer.txt](docs/PERMISSION-OfflineMusicPlayer.txt).
Consider asking him to also confirm it publicly (for example on his repo).

## World lyrics (Minecraft 1.26.70.3 and 1.26.71.1 only)

Set **Lyrics Style** to **World** in the Mod Menu to see the current lyric line
as 3D blocks floating in front of you in the game world. A new line appears in
front of you and stays where it appeared. It needs the song to have synced
lyrics and "Show Lyrics On Screen" turned on.

- Works **only** on Minecraft **1.26.70.3** and **1.26.71.1** (ARM64). The mod checks the game's
  exact build and code before touching anything; on any other build it does
  nothing and the 3D drum is shown instead.
- **Normal** and **3D** never touch the game, so older versions are fine.
- Crash guard: if the game stops while World lyrics starts, it is switched
  off on the next launch.
- Built-in pixel font: letters, digits and common symbols only.
- **World Lyrics Color** (Mod Menu): **Mint** (default), **Rainbow** (colours
  flow along the line) or **Custom**. For Custom, pick a colour in
  **World Custom Color**.

This module is adapted from LeviMusic (Aurelis / Lyra) by keilasenpai, which is
adapted from World Analysis by Ekowat and BedrockTools by RadiantByte (all
GPL-3.0). See [NOTICE.md](NOTICE.md).

## Glass UI

Set **UI Style** to **Glass** in the Mod Menu to get the liquid-glass look:
a translucent panel with a bright rim, a gloss band, soft shadows and a glowing
play button. **Classic** stays the default and looks exactly as before. The mod
draws only flat shapes, so it cannot blur the game behind the panel; the glass
effect is made from translucent layers. Use **UI Opacity** to make it more or
less see-through. The pop-up menus stay almost solid so they are easy to read.

The look is inspired by **LiquidGlass** by STRV (a LeviLauncher mod that gives
the launcher's own Mod Menu a glass look). STRV allowed LeviTunes to use his
work, see [docs/PERMISSION-LiquidGlass.txt](docs/PERMISSION-LiquidGlass.txt).

## 3D lyrics

Turn on **Show Lyrics On Screen**, then set **Lyrics Style** to **3D** in the Mod
Menu. The 3D look is drawn with flat shapes only (the mod cannot draw inside the
game world), so it is a faked depth: stacked copies of the text give it
thickness, and the lines roll like a drum. Open the panel to drag the lyrics.
