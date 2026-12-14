# Notice and credits

LeviTunes is a new project by dip-playzzz, started from the author's own
LeviMusic source tree. Copyright (C) 2026 dip-playzzz. Licensed under the GNU
General Public License v3.0 (see LICENSE).

## Origins
- **LeviMusic** (dip-playzzz): the direct base of this tree, including the
  floating headphone button. LeviMusic itself stays a separate project.
- **OfflineMusicPlayer V1.6.0** by TheRealBatu: LeviMusic's engine and UI are
  derived from it. The author granted written permission (28 November 2026)
  to use, modify and redistribute his code in LeviMusic and LeviTunes and to
  release LeviTunes under the GPLv3, see
  [docs/PERMISSION-OfflineMusicPlayer.txt](docs/PERMISSION-OfflineMusicPlayer.txt).
  The permission does not change the license of the original
  OfflineMusicPlayer project.

- **LeviMusic (Aurelis / Lyra)** by keilasenpai, GPL-3.0: the World lyrics
  module (`src/WorldLyrics.cpp`) is adapted from it. That includes the audited
  1.26.70.3 game bindings and byte patterns, the way the game's tessellator and
  material are driven, and the 5x7 glyph shapes. It is in turn adapted from
  **World Analysis** (Copyright 2026 Ekowat), derived from **BedrockTools** by
  **RadiantByte**. The code was rewritten as freestanding C++, trimmed to one
  lyric line and given its own placement and extruded layers. keilasenpai was
  not asked in advance; the GPL-3.0 licence of that project allows this use,
  and the original notices are kept.
- **LiquidGlass** by STRV: the liquid-glass look (translucent tint, rim light,
  gloss) is inspired by his LeviLauncher mod. STRV allowed LeviTunes to use his
  work (verbal permission, relayed by dip-playzzz), see
  [docs/PERMISSION-LiquidGlass.txt](docs/PERMISSION-LiquidGlass.txt). The mod's
  own code is not copied in 1.6.0; the effect is redrawn with LeviTunes' own
  draw commands. If any of his code is added later, keep his name in that file.

## Dependencies
- NewPipeExtractor (GPLv3): YouTube search and stream extraction. Built from
  the `ytbridge/` project and shipped as dex files; it brings its own
  dependencies (for example jsoup, Mozilla Rhino, protobuf, nanojson) under
  their own licenses, see their projects for details.

- LRCLIB (https://lrclib.net): open synced-lyrics service, used over its
  public API. Lyrics remain the property of their rights holders.

## Planned
- Ideas and behavior studied from Metrolist and SimpMusic. No code from them is
  included. If any is copied later, add the project, license and files here.

## Bundled assets
- Panel textures in `resources/` come from the LeviMusic tree.

## Disclaimer
Accessing YouTube Music or any streaming service through a third-party client
may violate that service's terms. Users are responsible for complying with
those terms and local copyright law. LeviTunes does not host any media.
LeviTunes is not affiliated with or endorsed by Spotify, YouTube, Google,
Mojang or Microsoft.
