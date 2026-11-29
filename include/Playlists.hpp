#pragma once
#include "Platform.hpp"

// User playlists and favourites, saved in <modRoot>/playlists.tsv.
// List 0 is always "Favourites". A "live" list holds a YouTube playlist link
// instead of songs; its tracks are fetched every time it is opened.
namespace playlists {

constexpr int MaxLists = 12;
constexpr int MaxItems = 120;
constexpr int NameCap = 48;
constexpr int RefCap = 224;
constexpr int LinkCap = 200;

enum ItemKind { ItemOnline = 0, ItemLocal = 5 };

struct Item {
    char ref[RefCap];     // YouTube video id, or a local file path
    char title[96];
    char artist[64];
    int seconds;
    int kind;             // ItemKind
};

struct List {
    char name[NameCap];
    char link[LinkCap];   // non-empty = live YouTube playlist
    int count;
    Item items[MaxItems];
};

class Store {
public:
    void load(const char* modRoot);
    int count() const { return mCount; }
    const List* at(int index) const;
    bool isLive(int index) const;
    // Returns the new index, or -1 when the limit is reached.
    int create(const char* name, const char* link);
    bool renameList(int index, const char* name);
    bool remove(int index);                 // not allowed for Favourites
    // 1 = added, 0 = already present, -1 = full / invalid.
    int add(int index, const Item& item);
    bool removeItem(int index, int itemIndex);
    bool contains(int index, const char* ref) const;
    bool inFavourites(const char* ref) const { return contains(0, ref); }
    // Removes the song from Favourites when present, adds it otherwise.
    // Returns true when it is a favourite afterwards.
    bool toggleFavourite(const Item& item);
    void save();

private:
    List mLists[MaxLists]{};
    int mCount{};
    char mPath[640]{};
    bool mLoaded{};
};

} // namespace playlists
