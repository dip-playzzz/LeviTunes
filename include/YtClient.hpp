#pragma once
#include "Platform.hpp"

// Online search / streaming helper. The work is done by a Java layer
// (ytbridge/, com.levitunes.yt.YtBridge: NewPipeExtractor) that is loaded at
// runtime from <modRoot>/ytbridge/classes*.dex. Every request is asynchronous;
// callers poll().
namespace ytclient {

constexpr int MaxResults = 20;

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
bool search(const char* query);
bool resolve(const char* videoId);
Status poll();
bool result(int index, char* title, usize titleCap, char* artist,
            usize artistCap, char* id, usize idCap, int& seconds);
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
