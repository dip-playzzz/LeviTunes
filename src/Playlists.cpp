#include "Playlists.hpp"

namespace playlists {
namespace {

void cleanField(char* dst, usize capacity, const char* src) {
    copyString(dst, capacity, src ? src : "");
    for (usize i = 0; dst[i]; ++i)
        if (dst[i] == '\t' || dst[i] == '\n' || dst[i] == '\r') dst[i] = ' ';
}

void ensureFavourites(List* lists, int& count) {
    if (count > 0 && strcmp(lists[0].name, "Favourites") == 0) return;
    // Shift everything up to make room at index 0.
    if (count >= MaxLists) count = MaxLists - 1;
    for (int i = count; i > 0; --i) lists[i] = lists[i - 1];
    memset(&lists[0], 0, sizeof(List));
    copyString(lists[0].name, sizeof(lists[0].name), "Favourites");
    ++count;
}

// Splits `line` in place on tabs; returns the number of fields found.
int splitTabs(char* line, char** fields, int maxFields) {
    int n = 0;
    char* p = line;
    while (n < maxFields) {
        fields[n++] = p;
        char* tab = strchr(p, '\t');
        if (!tab) break;
        *tab = 0;
        p = tab + 1;
    }
    return n;
}

int toInt(const char* text) {
    int value = 0;
    bool neg = false;
    if (*text == '-') { neg = true; ++text; }
    while (*text >= '0' && *text <= '9' && value < 100000000)
        value = value * 10 + (*text++ - '0');
    return neg ? -value : value;
}

} // namespace

const List* Store::at(int index) const {
    return index >= 0 && index < mCount ? &mLists[index] : nullptr;
}

bool Store::isLive(int index) const {
    const List* list = at(index);
    return list && list->link[0] != 0;
}

void Store::load(const char* modRoot) {
    memset(mLists, 0, sizeof(mLists));
    mCount = 0;
    snprintf(mPath, sizeof(mPath), "%s/playlists.tsv", modRoot ? modRoot : "");
    mLoaded = true;

    const int fd = open(mPath, O_RDONLY_VALUE);
    if (fd >= 0) {
        // One chunk at a time so no big buffer is needed.
        static char chunk[16384];
        static char line[2048];
        usize lineLen = 0;
        bool overflow = false;
        int current = -1;
        for (;;) {
            const long got = read(fd, chunk, sizeof(chunk));
            if (got <= 0) break;
            for (long i = 0; i < got; ++i) {
                const char c = chunk[i];
                if (c != '\n') {
                    if (lineLen + 1 < sizeof(line)) line[lineLen++] = c;
                    else overflow = true;
                    continue;
                }
                line[lineLen] = 0;
                const bool skip = overflow;
                lineLen = 0;
                overflow = false;
                if (skip || !line[0]) continue;
                char* f[8]{};
                const int n = splitTabs(line, f, 8);
                if (f[0][0] == 'L' && n >= 2 && mCount < MaxLists) {
                    current = mCount++;
                    List& l = mLists[current];
                    memset(&l, 0, sizeof(l));
                    copyString(l.name, sizeof(l.name), f[1]);
                    if (n >= 3) copyString(l.link, sizeof(l.link), f[2]);
                } else if (f[0][0] == 'I' && n >= 6 && current >= 0) {
                    List& l = mLists[current];
                    if (l.count >= MaxItems) continue;
                    Item& item = l.items[l.count];
                    memset(&item, 0, sizeof(item));
                    item.kind = toInt(f[1]) == ItemLocal ? ItemLocal : ItemOnline;
                    item.seconds = toInt(f[2]);
                    copyString(item.ref, sizeof(item.ref), f[3]);
                    copyString(item.title, sizeof(item.title), f[4]);
                    copyString(item.artist, sizeof(item.artist), f[5]);
                    if (item.ref[0]) ++l.count;
                }
            }
        }
        close(fd);
    }
    ensureFavourites(mLists, mCount);
}

void Store::save() {
    if (!mLoaded || !mPath[0]) return;
    char temp[660];
    snprintf(temp, sizeof(temp), "%s.tmp", mPath);
    const int fd = open(temp, O_WRONLY_VALUE | O_CREAT_VALUE | O_TRUNC_VALUE, 0644);
    if (fd < 0) {
        levi_log(LOG_ERROR_VALUE, "LeviTunes", "playlists: cannot write %s", temp);
        return;
    }
    static char buffer[16384];
    usize used = 0;
    auto flush = [&]() {
        usize done = 0;
        while (done < used) {
            const long put = write(fd, buffer + done, used - done);
            if (put <= 0) break;
            done += static_cast<usize>(put);
        }
        used = 0;
    };
    auto put = [&](const char* text) {
        const usize n = strlen(text);
        if (used + n > sizeof(buffer)) flush();
        if (n > sizeof(buffer)) return;
        memcpy(buffer + used, text, n);
        used += n;
    };
    char number[24];
    for (int i = 0; i < mCount; ++i) {
        const List& l = mLists[i];
        put("L\t"); put(l.name); put("\t"); put(l.link); put("\n");
        for (int k = 0; k < l.count; ++k) {
            const Item& item = l.items[k];
            put("I\t");
            snprintf(number, sizeof(number), "%d\t%d\t", item.kind, item.seconds);
            put(number);
            put(item.ref); put("\t");
            put(item.title); put("\t");
            put(item.artist); put("\n");
        }
    }
    flush();
    close(fd);
    ::rename(temp, mPath);
}

int Store::create(const char* name, const char* link) {
    if (mCount >= MaxLists) return -1;
    List& l = mLists[mCount];
    memset(&l, 0, sizeof(l));
    cleanField(l.name, sizeof(l.name), name);
    if (!l.name[0]) snprintf(l.name, sizeof(l.name), "Playlist %d", mCount);
    cleanField(l.link, sizeof(l.link), link);
    const int index = mCount++;
    save();
    return index;
}

bool Store::renameList(int index, const char* name) {
    if (index <= 0 || index >= mCount || !name || !name[0]) return false;
    cleanField(mLists[index].name, sizeof(mLists[index].name), name);
    save();
    return true;
}

bool Store::remove(int index) {
    if (index <= 0 || index >= mCount) return false;
    for (int i = index; i + 1 < mCount; ++i) mLists[i] = mLists[i + 1];
    memset(&mLists[mCount - 1], 0, sizeof(List));
    --mCount;
    save();
    return true;
}

bool Store::contains(int index, const char* ref) const {
    const List* l = at(index);
    if (!l || !ref) return false;
    for (int i = 0; i < l->count; ++i)
        if (strcmp(l->items[i].ref, ref) == 0) return true;
    return false;
}

int Store::add(int index, const Item& item) {
    if (index < 0 || index >= mCount || mLists[index].link[0] || !item.ref[0])
        return -1;
    List& l = mLists[index];
    if (strlen(item.ref) >= RefCap - 1) return -1;
    if (contains(index, item.ref)) return 0;
    if (l.count >= MaxItems) return -1;
    Item& slot = l.items[l.count++];
    memset(&slot, 0, sizeof(slot));
    slot.kind = item.kind == ItemLocal ? ItemLocal : ItemOnline;
    slot.seconds = item.seconds;
    cleanField(slot.ref, sizeof(slot.ref), item.ref);
    cleanField(slot.title, sizeof(slot.title), item.title);
    cleanField(slot.artist, sizeof(slot.artist), item.artist);
    save();
    return 1;
}

bool Store::removeItem(int index, int itemIndex) {
    if (index < 0 || index >= mCount) return false;
    List& l = mLists[index];
    if (itemIndex < 0 || itemIndex >= l.count) return false;
    for (int i = itemIndex; i + 1 < l.count; ++i) l.items[i] = l.items[i + 1];
    memset(&l.items[l.count - 1], 0, sizeof(Item));
    --l.count;
    save();
    return true;
}

bool Store::toggleFavourite(const Item& item) {
    List& l = mLists[0];
    for (int i = 0; i < l.count; ++i) {
        if (strcmp(l.items[i].ref, item.ref) == 0) {
            removeItem(0, i);
            return false;
        }
    }
    return add(0, item) == 1;
}

} // namespace playlists
