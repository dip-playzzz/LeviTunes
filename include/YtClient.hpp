#pragma once
#include "Platform.hpp"

// Online search / streaming helper. The work is done by a Java layer
// (ytbridge/, com.levitunes.yt.YtBridge: NewPipeExtractor) that is loaded at
// runtime from <modRoot>/ytbridge/classes*.dex. Every request is asynchronous;
// callers poll().
namespace ytclient {

constexpr int MaxResults = 200;   // searches return 20; playlists up to 200

// Result kinds.
enum Kind { KindSong = 0, KindAlbum = 1, KindPlaylist = 2 };

enum State {
    Idle = 0,
    Busy = 1,
    Done = 2,
    Failed = 3,
};

struct Status {
    int search;       // State
    int stream;       // State
    int resultCount;
};

// Loads the helper dex files. Returns false (and fills `why`) when missing.
bool init(const char* modRoot, char* why, usize whyCapacity);
bool isReady();
// filter: 0 songs, 1 albums, 2 playlists.
bool search(const char* query, int filter = 0);
// False when the installed helper files are older than the mod (no albums /
// playlists); songs still work.
bool hasListSupport();
// Loads the tracks of a playlist / album from a link or id.
bool openList(const char* link);
bool listTitle(char* out, usize capacity);
bool resolve(const char* videoId);
Status poll();
// For songs `id` is the video id; for albums / playlists it is a URL and
// `seconds` is the track count. `kind` is a Kind value.
bool result(int index, char* title, usize titleCap, char* artist,
            usize artistCap, char* id, usize idCap, int& seconds, int& kind);
bool streamUrl(char* out, usize capacity);
bool streamId(char* out, usize capacity);
bool errorText(char* out, usize capacity);

// Synced lyrics (LRCLIB).
struct LyricsStatus {
    int state;   // State
    int count;
};
bool lyrics(const char* artist, const char* title, int seconds);
LyricsStatus lyricsPoll();
bool lyricLine(int index, char* text, usize textCap, int& timeMs);
bool lyricsMessage(char* out, usize capacity);

} // namespace ytclient
