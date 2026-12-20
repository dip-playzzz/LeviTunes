#pragma once
#include "Platform.hpp"

// Online search / streaming helper. The work is done by a Java layer
// (ytbridge/, com.levitunes.yt.YtBridge: NewPipeExtractor) that is loaded at
// runtime from <modRoot>/ytbridge/classes*.dex. Every request is asynchronous;
// callers poll().
namespace ytclient {

constexpr const char* ModVersion = "1.11.7";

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
// False when the helper files are older than the mod (no covers / downloads).
bool hasMediaSupport();
// filter: 0 songs, 1 albums, 2 playlists.
bool search(const char* query, int filter = 0);
// False when the installed helper files are older than the mod (no albums /
// playlists); songs still work.
bool hasListSupport();
// Loads the tracks of a playlist / album from a link or id.
bool openList(const char* link);
bool listTitle(char* out, usize capacity);
bool resolve(const char* videoId);
// Looks a track up in the background (helper 1.4.6+; ignored by older helpers).
void prefetch(const char* videoId);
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

// ---- covers ----------------------------------------------------------------
// Cover URL of a search / list result; false when it has none.
bool resultThumb(int index, char* out, usize capacity);
// Saves the image at `url` to `destPath` in the background.
bool thumbFetch(const char* url, const char* destPath);
// Number of finished thumbFetch jobs; changes when new files may exist.
int thumbsFinished();

// ---- offline downloads ---------------------------------------------------------
struct DownloadStatus {
    int state;        // State (Idle until the first download)
    int percent;      // 0..100 while Busy
    char id[24];      // video id of the current / last download
    char error[96];   // reason when Failed
};
// Saves <dir>/<id>.m4a plus .info, .jpg and .lrc next to it.
bool download(const char* id, const char* dir, const char* title,
              const char* artist, int seconds, const char* thumbUrl);
DownloadStatus downloadPoll();
// Loads synced lyrics from a saved .lrc file instead of the network.
bool lyricsFromFile(const char* path);

// Real glass (UI Style 2): master switch, and the native panel's rectangle in
// the mod's pixel space (the helper blurs the game picture behind it).
bool glassProto(bool on);

// Radio: songs like a given video. Separate from search, so the list on screen
// is never touched. radioItem() fills "id<TAB>title<TAB>artist<TAB>seconds<TAB>thumb".
bool hasRadioSupport();
bool radioStart(const char* videoId);
int radioState();   // State
int radioCount();
bool radioItem(int index, char* line, usize capacity);

// Playlist import from a public Spotify / Apple Music link. The helper reads the
// page and matches every song on YouTube Music in the background (cap 100).
// importInfo() fills "done<TAB>total<TAB>name<TAB>error note".
bool hasImportSupport();
bool importStart(const char* link);
void importCancel();
int importState();   // State
int importCount();
int importMissedCount();
bool importInfo(char* line, usize capacity);
bool importItem(int index, char* line, usize capacity);       // like radioItem
bool importMissedItem(int index, char* line, usize capacity); // "Title - Artist"
bool glassRect(float x, float y, float w, float h, float radius, int viewW,
               int viewH, bool visible);

} // namespace ytclient
