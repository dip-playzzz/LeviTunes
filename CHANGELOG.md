# Changelog

Versions follow the rule: a hotfix adds 1 to the last number; a bigger update
jumps (for example 1.3.4 to 1.4.1).

## 1.12.4
- Fix: the headphones button now opens the panel on Minecraft's start menu too. Its taps
  were only read when the game drew a frame, which does not happen on the start menu.

## 1.12.3
- **The headphones button is now an Android view** (when the Dex UI is active), so it also
  shows on Minecraft's start menu and other screens, not only in a world. Tap to show or
  hide the panel, drag to move it (the position is saved), mint when the panel is open,
  a dot while music plays with the panel hidden. "Show floating button" still turns it
  on or off. If the Dex UI cannot load, the old drawn button is used as before.
- README: removed the "early development" status line.

## 1.12.2
- Large layout: smaller cover next to the title, artist and RADIO/SAVE/LYRICS, so the
  "Up next" list has room for more songs.

## 1.12.1
- **Draggable panel.** Drag the Dex UI card by its header (the top bar with the logo).
  The position is remembered. Double-tap the header to put it back in the middle.
- **Two sizes.** New Mod Menu setting "Panel size": Compact (as before) or Large. Large is
  wider and a bit taller: a big cover, title, seek bar, buttons and volume on the left,
  an "Up next" list under them (tap a song to play it now), and search plus the song list
  on the right.
- **Mod Menu:** "Pause Playback" removed ("Stop Playback" stays; the panel has Play/Pause).
- **Fix:** after changing UI Style or size, the playing song's cover and the cover colour
  accent come back at once instead of showing the placeholder note.

## 1.11.7
- **The panel is now the Android-view UI (Dex UI) for every style.** UI Style in the
  Mod Menu is back to three options: Classic, Glass and Blur. They are all drawn by the
  Dex UI. If the Dex part cannot load, the older built-in panel is used with the same
  style, so nothing is lost. An old config set to "Dex" becomes Blur.
- **Looks like the native panel**: cover pictures on every row, drawn icons, a header
  with the logo tile and the Playing pill, a lighter search field, a source chip with a
  dot, a mint Search chip, the playing row with an equalizer on its cover and a mint
  title, SAVE / LYRICS / RADIO as small labels, and a compact two-row bottom strip
  (transport buttons beside the song, seek and volume below) so the list shows about
  four rows. The card sits where the native panel sits and has its size.
- Mint is the default colour. It follows the colour of the current cover and goes
  back to mint when there is none. Dark covers (blue, purple) are lightened so text
  stays readable.
- The UI Style list uses short names ("Classic,Glass,Blur"), so no name is cut off.
- Covers of local songs are not shown yet (placeholder tile).

## 1.11.5
- **Dex UI (test).** New UI Style option "Dex" (test): the panel is built from
  real Android views (loaded from a small dex bundled in the mod) instead of being
  drawn by the module. It shows the same things as the other styles (search, source,
  list, now playing, queue, RADIO, shuffle, loop, playlists, import, downloads, the
  "..." menu) and uses the same playback code. Classic, Glass and Real glass are
  unchanged. Experimental: if the dex is missing from a build, the mod falls back to
  the Glass panel. Lyrics inside the panel are not in the Dex UI yet (the on-screen
  lyrics still work).
- Fixes the UI Style setting range so the new option can be saved.
- UI Style names are now short ("Classic, Glass, Blur, Dex"): the Mod Menu cuts the
  option list after 22 characters, which is why "Real glass" showed as "Real gla".
  "Blur" is the real-glass style.

## 1.11.1
- **Import playlists by link.** Paste a public Spotify (playlist or album) or
  Apple Music playlist link in the search box (or the Playlists tab) and press
  Search. LeviTunes reads the song list, finds each song on YouTube Music in the
  background (progress shows in the status line) and saves it as a new playlist.
  Up to 100 songs per import; songs it could not match are named at the end.
  Spotify and Apple change their pages now and then, so this may need a fix later.
- **Copy a YouTube list.** Open a YouTube / YouTube Music playlist or album, tap
  "..." on a song, and choose "Copy list to my playlists" for your own fixed copy.
- Needs the helper files from this version.

## 1.10.2
- **World Lyrics Glow** (Mod Menu, on by default): World lyrics get brighter side
  colours and a soft halo behind the blocks so they stay readable at night.
- The "What's New" button was removed from the Mod Menu (it made room for the
  Glow setting).
- UI Style option renamed from "Real glass (test)" to "Real glass" so the full
  name fits.

## 1.10.1
- **Play queue.** In a song's "..." menu: "Play next" and "Add to queue". "View
  queue (N)" shows what is coming; tap a song to jump to it, or remove it from
  its menu. The queue plays before anything else and lasts until the game closes.
- **Auto radio.** When a YouTube Music song ends and nothing is queued, similar
  songs (YouTube's mix for that song) are added to the queue and keep playing.
  Switch it with the small RADIO text above the shuffle button (on by default).
  Needs the helper files from this version.

## 1.9.1
- **Real glass (test) now sits behind the player panel.** UI Style > "Real glass
  (test)" blurs the game picture right behind the panel (an Android view from the
  online helper, placed under the launcher's overlay, so touches still go to the
  panel). The panel card is more see-through in this mode. If it cannot work, a
  short reason shows in the glass. Classic and Glass are unchanged.

## 1.9.0
- **Prototype (test only):** Mod Menu > UI Style > "Real glass (test)" shows a
  small panel at the top of the screen with a real blur of the game picture
  behind it (an Android view added by the online helper). It writes what worked
  in the panel text. The normal panel is unchanged (it uses the Glass look).
  Needs the online helper (dex) built with the Android SDK.

## 1.8.2
- Online: updated the embedded YouTube extractor (NewPipeExtractor v0.26.5 ->
  v0.27.1, with newer YouTube "n-sig" handling) to fix songs that showed
  "stream refused". No other changes.

## 1.8.1
- World lyrics now also works on **Minecraft 1.26.71.1** (ARM64), next to
  1.26.70.3. The mod picks the right game profile by the game's build ID.
  Tables credit: LeviMusic / Aurelis Lyra 1.9.5 by keilasenpai (GPL-3.0).
- New: **World Lyrics Color** in the Mod Menu: Mint (default), Rainbow or
  Custom, with a colour picker (**World Custom Color**) for Custom.
- Shuffle and Loop are no longer in the Mod Menu. They stay on the player
  panel and keep their saved values.

## 1.7.3
- Release packaging: the build now also makes `LeviTunes.mcmod` for the LeviMC
  Resources catalog (`lip.toml`, `assets/icon.png`). README has Requirements,
  Installation, Settings and Contact sections. No change to the mod itself.

## 1.7.2
- Fix: World lyrics never started drawing. The "steady player" check restarted
  itself on every tick, so the player was never accepted. Found with the
  1.7.1 status line ("waiting: no steady player").

## 1.7.1
- World lyrics troubleshooting: when World is selected but the blocks are not
  drawn, the flat lyrics now show a small status line ("World lyrics: ...")
  and `levitunes.log` records each stage. No other changes.

## 1.7.0
- New: **World lyrics**. Mod Menu > Lyrics Style > **World** draws the current
  lyric line as 3D blocks (with depth) in the game world, in front of you.
  It works only on **Minecraft 1.26.70.3** (ARM64). On any other build it stays
  off, shows "World lyrics is not available for this Minecraft version" and the
  3D drum is used instead. Normal and 3D never touch the game's code, so the
  mod works on older versions exactly as before.
- Crash guard: if the game stops while World lyrics is starting, World is
  turned off at the next start (it tells you).
- World mode uses a built-in pixel font (letters, digits, common symbols).
  Other characters (accents, non-Latin scripts) are skipped in World mode.
- Credits: the game bindings and drawing method come from LeviMusic (Aurelis /
  Lyra) by keilasenpai (GPL-3.0), based on World Analysis by Ekowat and
  BedrockTools by RadiantByte. See NOTICE.md.

## 1.6.2
- The player panel now starts closed when Minecraft launches. The floating
  button opens it. Turning the module on later from the Mod Menu still shows
  the panel. (If the floating button is off, the panel is shown as before so
  it can always be opened.)

## 1.6.1
- Glass style: brighter small text (artist, times, labels, subtitles), a darker
  card and a darker plate behind the player strip, so everything reads clearly
  over bright sky. Classic is unchanged.

## 1.6.0
- New: **UI Style** in the Mod Menu, **Classic** (default, unchanged) or
  **Glass**: a translucent liquid-glass panel with a bright rim, gloss band,
  soft shadows, glowing play button and seek knob. Pop-up menus stay readable.
  Credit: look inspired by STRV's LiquidGlass, used with his permission.
- The Mod Menu now uses all 16 setting slots.

## 1.5.1
- New: 3D on-screen lyrics. Pick **Lyrics Style: 3D** in the Mod Menu. The
  current line is drawn as thick, extruded text; the other lines sit on a drum
  that rolls as the song moves, shrinking and fading toward the back. **Normal**
  keeps the flat look and stays the default.
- On-screen lyric lines are now drawn as one piece (no gaps between words).

## 1.4.8
- Pasting a link to a single video (youtu.be, watch?v=, shorts) in the playlist
  view now shows that song so you can play or save it. Before, it failed with
  "URL not accepted". Other bad links say "That link is not a playlist or album".
- Downloads are saved in `.../Android/media/<launcher>/LeviTunes/downloads/`.

## 1.4.7
- The manifest now lists the supported Minecraft versions as patterns:
  `1.2x.xx.x` and `2x.xx` (before, the list was empty, meaning no limit).

## 1.4.6
- Fixed: the 15 second load limit added in 1.4.5 stopped songs that take
  longer to open from playing. The limit is now 90 seconds. Stop still cancels
  a loading song right away.
- Faster start: the next song of a list and the top search result are looked up
  in the background, and verified stream links are kept for an hour, so
  replaying or skipping to a prepared song skips the lookup. The stream check
  tries at most 3 streams with shorter time limits.
- Credit spelling changed to TheRealBatu, as the author asked.
- Note: the helper files changed. Reinstall the full `.levipack`.

## 1.4.5
- Fixed: stopping or pausing while a song is still loading froze the game
  (app not responding). Stop now cancels the load straight away.
- Streams that take too long to open are cancelled with "Stream took too
  long" (limit raised in 1.4.6).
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
