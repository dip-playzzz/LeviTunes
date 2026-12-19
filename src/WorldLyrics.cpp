// SPDX-License-Identifier: GPL-3.0-only
//
// World lyrics for LeviTunes: the current lyric line is drawn as extruded 3D
// blocks inside the Minecraft world. Minecraft 1.26.70.3 and 1.26.71.1 (ARM64).
//
// Credits (GPL-3.0). The game bindings, the audited 1.26.70.3 and 1.26.71.1 byte patterns
// and offsets, the way the game's tessellator and material are driven, and
// the 5x7 glyph shapes are taken from "LeviMusic" (Aurelis / Lyra) by
// keilasenpai, which is adapted from "World Analysis" (Copyright 2026 Ekowat),
// itself derived from "BedrockTools" by RadiantByte.
//
// Modified for LeviTunes: rewritten as freestanding C++ (no libc++, no
// libm), reduced to a single lyric line with a simple placement, extruded
// layers for depth, and a crash guard. Nothing here runs until the user
// picks "World" in Lyrics Style.
//
// Safety rules (same as the original): the code is inert unless the ELF build
// id AND every audited code signature match; no memory is written in the game
// except the hook trampolines installed by the preloader.

#include "WorldLyrics.hpp"

#include "WorldFont.inc"
#include "WorldTables.inc"

// One entry per audited Minecraft build.
struct Profile {
    const char* name;
    const char* buildId;
    const Binding* bindings;       // 7: Tick, Render, Begin, Color, Vertex, Mesh, MaterialGroup
    const Binding* checks;         // material / renderer code that must match
    unsigned checkCount;
    unsigned long groupRva, ctorRva, deleteRva, lookupRva;
};
static const Profile kProfiles[2] = {
    {"1.26.70.3", kBuildId, kBindings, kMaterialChecks,
     sizeof(kMaterialChecks) / sizeof(kMaterialChecks[0]),
     0x14197b28ul, 0xd9fd320ul, 0xd9ce2c8ul, 0xa1baf90ul},
    {"1.26.71.1", kBuildId71, kBindings71, kMaterialChecks71,
     sizeof(kMaterialChecks71) / sizeof(kMaterialChecks71[0]),
     kGroupRva71, kCtorRva71, kDeleteRva71, kLookupRva71},
};

extern "C" {
int pthread_mutex_trylock(void*);
int pthread_mutex_unlock(void*);
}

namespace worldlyrics {
namespace {

constexpr const char* LogTag = "LeviTunesWorld";

// ---------------------------------------------------------------- basics --
struct Vec3 {
    float x, y, z;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }

inline float sqrtF(float x) {
    float r;
    __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(x));
    return r;
}
inline float absF(float x) { return x < 0.0f ? -x : x; }
inline bool finiteF(float x) { return __builtin_isfinite(x); }
inline float clampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
// sin() without libm (maximum error about 0.001).
float sinApprox(float x) {
    const float twoPi = 6.2831853f;
    const int k = static_cast<int>(x * (1.0f / twoPi) + (x >= 0.0f ? 0.5f : -0.5f));
    x -= static_cast<float>(k) * twoPi;
    float y = 1.27323954f * x - 0.405284735f * x * absF(x);
    y = 0.225f * (y * absF(y) - y) + y;
    return y;
}
inline float cosApprox(float x) { return sinApprox(x + 1.5707963f); }

long long nowMs() {
    TimeSpec ts{};
    clock_gettime(1, &ts);  // CLOCK_MONOTONIC
    return static_cast<long long>(ts.tv_sec) * 1000LL +
           static_cast<long long>(ts.tv_nsec / 1000000L);
}

inline bool plausible(uptr v) {
    return v > 0x10000 && v < 0x0001000000000000ULL && (v % 8) == 0;
}
inline bool lockTry(volatile int* l) {
    return __atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE) == 0;
}
inline void lockRelease(volatile int* l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }

// ------------------------------------------------------- readable memory --
// A snapshot of /proc/self/maps; every read of game memory is range-checked.
struct Range {
    uptr begin, end;
    bool exec, write;
};
constexpr int MaxRanges = 6144;

struct Maps {
    Range r[MaxRanges];
    int n = 0;
    long long refreshed = -1;

    static int hexv(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    void addLine(const char* s, int len) {
        int i = 0;
        uptr a = 0, b = 0;
        int digits = 0;
        while (i < len && hexv(s[i]) >= 0) { a = (a << 4) | static_cast<uptr>(hexv(s[i])); ++i; ++digits; }
        if (!digits || i >= len || s[i] != '-') return;
        ++i;
        digits = 0;
        while (i < len && hexv(s[i]) >= 0) { b = (b << 4) | static_cast<uptr>(hexv(s[i])); ++i; ++digits; }
        if (!digits || i + 5 > len || s[i] != ' ') return;
        ++i;
        if (s[i] != 'r' || a >= b || n >= MaxRanges) return;
        r[n++] = {a, b, s[i + 2] == 'x', s[i + 1] == 'w'};
    }
    bool refresh(long long now) {
        n = 0;
        refreshed = now;
        const int fd = open("/proc/self/maps", O_RDONLY_VALUE);
        if (fd < 0) return false;
        char buf[4096];
        char line[256];
        int len = 0;
        for (;;) {
            const long got = read(fd, buf, sizeof(buf));
            if (got <= 0) break;
            for (long i = 0; i < got; ++i) {
                const char c = buf[i];
                if (c == '\n') {
                    addLine(line, len);
                    len = 0;
                } else if (len < static_cast<int>(sizeof(line))) {
                    line[len++] = c;
                }
            }
        }
        if (len) addLine(line, len);
        close(fd);
        return n > 0;
    }
    bool ensure(long long now) {
        if (refreshed < 0 || now < refreshed || now - refreshed >= 1000) return refresh(now);
        return n > 0;
    }
    bool contains(uptr addr, usize size, bool exec = false, bool write = false) const {
        if (!addr || !size || n == 0) return false;
        int lo = 0, hi = n;  // last range with begin <= addr
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (r[mid].begin <= addr) lo = mid + 1; else hi = mid;
        }
        if (lo == 0) return false;
        const Range& g = r[lo - 1];
        return addr >= g.begin && addr < g.end && size <= g.end - addr &&
               (!exec || g.exec) && (!write || g.write);
    }
    template <class T>
    bool get(uptr addr, T& out) const {
        if (!contains(addr, sizeof(T))) return false;
        memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
        return true;
    }
};

// One snapshot per thread that reads game memory (no locking needed).
Maps gInstallMaps;
Maps gTickMaps;
Maps gRenderMaps;

// ------------------------------------------------------ pattern matching --
int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
usize patternBytes(const char* p) {
    if (!p || !*p) return 0;
    usize n = 1;
    for (; *p; ++p) if (*p == ' ') ++n;
    return n;
}
bool matchesPattern(const u8* bytes, const char* p) {
    usize i = 0;
    while (*p) {
        if (*p == '?') {
            while (*p && *p != ' ') ++p;
        } else {
            const int hi = hexNibble(p[0]);
            const int lo = hi >= 0 ? hexNibble(p[1]) : -1;
            if (lo < 0 || (p[2] != ' ' && p[2] != '\0')) return false;
            if (bytes[i] != static_cast<u8>(hi * 16 + lo)) return false;
            p += 2;
        }
        ++i;
        if (*p == ' ') ++p;
    }
    return true;
}
// Pattern without its first 16 bytes (used when another mod already placed a
// 16-byte hook stub at the function entry).
const char* patternTail(const char* p, int skip) {
    for (int i = 0; i < skip; ++i) {
        while (*p && *p != ' ') ++p;
        if (*p != ' ') return nullptr;
        ++p;
    }
    return p;
}

// ------------------------------------------------------------ ELF image --
constexpr u32 PF_X_ = 1, PF_R_ = 4;
constexpr u32 PT_LOAD_ = 1, PT_NOTE_ = 4;

struct Image {
    uptr base = 0;
    const Elf64Phdr* ph = nullptr;
    int count = 0;
    bool buildMatch = false;
    const Profile* profile = nullptr;
    bool contains(uptr at, usize size, u32 flags) const {
        for (int i = 0; i < count; ++i) {
            const Elf64Phdr& h = ph[i];
            if (h.p_type != PT_LOAD_ || (h.p_flags & flags) != flags) continue;
            const uptr start = base + h.p_vaddr;
            if (at >= start && at - start <= h.p_memsz && size <= h.p_memsz - (at - start))
                return true;
        }
        return false;
    }
};

// GNU build id note: {namesz, descsz, type, "GNU\0", desc bytes}.
bool buildIdMatches(const u8* notes, usize size, const char* hexId) {
    auto word = [&](usize at) {
        return static_cast<u32>(notes[at]) | (static_cast<u32>(notes[at + 1]) << 8) |
               (static_cast<u32>(notes[at + 2]) << 16) | (static_cast<u32>(notes[at + 3]) << 24);
    };
    const usize idLen = strlen(hexId);
    usize off = 0;
    while (size - off >= 12) {
        const u64 namesz = word(off), descsz = word(off + 4);
        const u32 type = word(off + 8);
        const u64 pn = (namesz + 3) & ~3ULL, pv = (descsz + 3) & ~3ULL;
        if (pn > size - off - 12 || pv > size - off - 12 - pn) return false;
        const u8* name = notes + off + 12;
        if (type == 3 && namesz == 4 && name[0] == 'G' && name[1] == 'N' &&
            name[2] == 'U' && name[3] == 0) {
            if (descsz * 2 != idLen) return false;
            const u8* desc = name + pn;
            static const char digits[] = "0123456789abcdef";
            for (u64 i = 0; i < descsz; ++i) {
                if (hexId[i * 2] != digits[desc[i] >> 4] ||
                    hexId[i * 2 + 1] != digits[desc[i] & 15]) return false;
            }
            return true;
        }
        off += 12 + pn + pv;
    }
    return false;
}

int imageCallback(DlPhdrInfo* info, usize, void* arg) {
    if (!info->dlpi_name) return 0;
    const char* slash = strrchr(info->dlpi_name, '/');
    const char* leaf = slash ? slash + 1 : info->dlpi_name;
    if (strcmp(leaf, "libminecraftpe.so") != 0) return 0;
    Image& image = *static_cast<Image*>(arg);
    image.base = info->dlpi_addr;
    image.ph = info->dlpi_phdr;
    image.count = info->dlpi_phnum;
    for (int i = 0; i < image.count; ++i) {
        const Elf64Phdr& h = image.ph[i];
        if (h.p_type != PT_NOTE_) continue;
        const uptr start = image.base + h.p_vaddr;
        if (!image.contains(start, h.p_memsz, PF_R_)) continue;
        for (const Profile& candidate : kProfiles) {
            if (buildIdMatches(reinterpret_cast<const u8*>(start), h.p_memsz, candidate.buildId)) {
                image.buildMatch = true;
                image.profile = &candidate;
            }
        }
    }
    return 1;
}

// ------------------------------------------------------------ game ABI ---
using TickFn = void (*)(void*);
using RenderFn = void (*)(void*, void*, void*);
using TessBeginFn = void (*)(void*, void*, int, int, int);
using TessColorFn = void (*)(void*, float, float, float, float);
using TessVertexFn = void (*)(void*, float, float, float);
using RenderMeshFn = void (*)(void*, void*, void*, char*);
using MaterialCtorFn = void (*)(void*, const char*, usize);
using MaterialDeleteFn = void (*)(void*);

// Layout of std::shared_ptr<void>. The user-provided destructor makes this
// type "non-trivial for the purpose of calls", so the game's lookup returns it
// through a hidden pointer exactly like a real shared_ptr. The destructor does
// nothing on purpose: one reference is kept for as long as the game runs.
struct MaterialRet {
    void* ptr;
    void* control;
    MaterialRet() : ptr(nullptr), control(nullptr) {}
    ~MaterialRet() {}
};
using MaterialLookupFn = MaterialRet (*)(void*, const void*);

struct MaterialBits {
    void* ptr;
    void* control;
};

// Key used by the game's material table (0x30 bytes).
struct alignas(8) MaterialKey {
    u64 hash;
    u8 storage[24];
    u32 discriminator;
    u32 padding;
    uptr cache;
};
static_assert(sizeof(MaterialKey) == 0x30, "MaterialKey layout");

// Object offsets (the same on 1.26.70.3 and 1.26.71.1).
constexpr usize OffRendererPlayer = 0x440, OffCamera = 0x61c, OffTessellator = 0xb0;
constexpr usize OffStateVector = 0x230, OffRotation = 0x240, OffLevel = 0x1f0;

// ---------------------------------------------------------------- state ---
leviabi::Api* gApi = nullptr;
char gMarkerPath[512];

volatile int gState = Idle;
volatile int gEnabled = 0;
volatile int gUnavailablePending = 0;
volatile long long gLastDrawMs = 0;

PThread gInstaller = 0;
bool gInstallerStarted = false;

// Hook bookkeeping.
void* gTickTarget = nullptr;
void* gRenderTarget = nullptr;
TickFn gOrigTick = nullptr;
RenderFn gOrigRender = nullptr;
volatile int gHooked = 0;

TessBeginFn gTessBegin = nullptr;
TessColorFn gTessColor = nullptr;
TessVertexFn gTessVertex = nullptr;
RenderMeshFn gRenderMesh = nullptr;
MaterialCtorFn gMatCtor = nullptr;
MaterialDeleteFn gMatDelete = nullptr;
uptr gMatLookupTarget = 0;
void* gMaterialGroup = nullptr;
MaterialBits gMaterial{nullptr, nullptr};
long long gMaterialRetry = 0;

// Pose published by the game's player tick.
struct Pose {
    float pitch, yaw;
    uptr player, world;
    long long time;
    Vec3 pos;
};
Pose gPose{};
volatile int gPoseLock = 0;
volatile uptr gLastPlayer = 0, gLastWorld = 0;
volatile long long gLastTickMs = 0;

// Lyric text from the UI thread.
char gText[160];
volatile int gPlaying = 0;
volatile unsigned gTextSerial = 0;
volatile int gTextLock = 0;

// Crash guard.
bool gMarkerArmed = false;
long long gHooksReadyMs = 0;
long long gDrawStreakStart = 0;

void writeMarker() {
    if (!gMarkerPath[0]) return;
    const int fd = open(gMarkerPath, O_WRONLY_VALUE | O_CREAT_VALUE | O_TRUNC_VALUE, 0644);
    if (fd < 0) return;
    const char text[] = "World lyrics was starting. Delete this file if it stays.\n";
    write(fd, text, sizeof(text) - 1);
    close(fd);
    gMarkerArmed = true;
}
void clearMarker() {
    if (!gMarkerPath[0]) return;
    unlink(gMarkerPath);
    gMarkerArmed = false;
}

// ------------------------------------------------------------- material ---
u64 materialHash(const char* name, usize len) {
    if (!len) return 0;
    u64 v = 0xcbf29ce484222325ULL;
    for (usize i = 0; i < len; ++i) v = (v * 0x100000001b3ULL) ^ static_cast<u8>(name[i]);
    return v;
}
bool keyMatches(const MaterialKey& key, const char* name, usize len, const Maps& maps) {
    if (!len || key.hash != materialHash(name, len)) return false;
    uptr ptr = 0;
    usize size = 0;
    if (key.discriminator == 0) {
        if (!(key.storage[0] & 1)) {
            size = key.storage[0] >> 1;
            return size <= 22 && size == len && memcmp(key.storage + 1, name, size) == 0;
        }
        memcpy(&size, key.storage + 8, 8);
        memcpy(&ptr, key.storage + 16, 8);
    } else if (key.discriminator == 1) {
        memcpy(&ptr, key.storage, 8);
        memcpy(&size, key.storage + 8, 8);
    } else {
        return false;
    }
    return size == len && maps.contains(ptr, size) &&
           memcmp(reinterpret_cast<const void*>(ptr), name, size) == 0;
}

// Only looks at material entries that already exist, under the same mutex the
// game's lookup uses. The mutex is never held across the lookup itself.
bool materialEntryReady(const char* name, usize len, const Maps& maps) {
    const uptr base = reinterpret_cast<uptr>(gMaterialGroup) - 0x20;
    if (!maps.contains(base, 0xa0) || !maps.contains(base + 0x98, 40, false, true)) return false;
    void* mutex = reinterpret_cast<void*>(base + 0x98);
    if (pthread_mutex_trylock(mutex) != 0) return false;
    bool ready = false;
    uptr node = 0;
    usize count = 0;
    if (maps.get(base + 0x38, node) && maps.get(base + 0x40, count) && count != 0 &&
        count <= 16384) {
        const u64 wanted = materialHash(name, len);
        for (usize i = 0; node && i < count; ++i) {
            uptr next = 0;
            u64 hash = 0;
            if (!maps.get(node, next) || !maps.get(node + 8, hash) || next == node) break;
            if (hash == wanted) {
                MaterialKey key;
                if (!maps.get(node + 0x10, key)) break;
                if (keyMatches(key, name, len, maps)) {
                    uptr ptr = 0, control = 0;
                    ready = maps.get(node + 0x40, ptr) && maps.get(node + 0x48, control) &&
                            plausible(ptr) && plausible(control) &&
                            maps.contains(ptr, 0x48) && maps.contains(control, 0x18);
                }
                break;
            }
            node = next;
        }
    }
    pthread_mutex_unlock(mutex);
    return ready;
}

struct alignas(16) KeyStorage {
    MaterialKey key;
    u8 tail[80];
};
KeyStorage gKeyStorage;  // render thread only

void resolveMaterial(long long now) {
    if (gMaterial.ptr || now < gMaterialRetry || !plausible(reinterpret_cast<uptr>(gMaterialGroup)))
        return;
    gMaterialRetry = now + 1000;
    if (!gMatCtor || !gMatDelete || !gMatLookupTarget) return;
    Maps& maps = gRenderMaps;
    uptr table = 0, target = 0;
    if (!maps.ensure(now) || !maps.get(reinterpret_cast<uptr>(gMaterialGroup), table) ||
        !plausible(table) || !maps.get(table + 2 * sizeof(void*), target) ||
        target != gMatLookupTarget || !maps.contains(target, 8, true))
        return;
    const MaterialLookupFn lookup = reinterpret_cast<MaterialLookupFn>(target);
    static const char* const names[3] = {"name_tag_depth_tested",
                                         "name_tag_depth_tested_with_backface",
                                         "selection_box"};
    for (int i = 0; i < 3; ++i) {
        const char* name = names[i];
        const usize len = strlen(name);
        if (!materialEntryReady(name, len, maps)) continue;
        KeyStorage& st = gKeyStorage;
        memset(&st.key, 0, sizeof(st.key));
        memset(st.tail, 0xa5, sizeof(st.tail));
        auto intact = [&]() {
            for (usize k = 0; k < sizeof(st.tail); ++k) if (st.tail[k] != 0xa5) return false;
            return true;
        };
        gMatCtor(&st.key, name, len);
        uptr heap = 0;
        if (st.key.discriminator == 0 && (st.key.storage[0] & 1)) {
            memcpy(&heap, st.key.storage + 16, 8);
            if (!maps.contains(heap, len)) maps.refresh(now);
        }
        const bool constructed = st.key.discriminator == 0 && st.key.cache == 0 &&
                                 keyMatches(st.key, name, len, maps);
        if (!intact() || !constructed) {
            levi_log(LOG_WARN_VALUE, LogTag, "material key rejected; World lyrics disabled this session");
            gMatCtor = nullptr;
            return;
        }
        MaterialRet result = lookup(gMaterialGroup, &st.key);
        if (!intact()) {
            levi_log(LOG_WARN_VALUE, LogTag, "material lookup overran key; World lyrics disabled this session");
            gMatCtor = nullptr;
            return;
        }
        if (heap) gMatDelete(reinterpret_cast<void*>(heap));
        if (result.ptr) {
            gMaterial.ptr = result.ptr;
            gMaterial.control = result.control;
            levi_log(LOG_INFO_VALUE, LogTag, "material resolved: %s", name);
            break;
        }
    }
}

// ------------------------------------------------------------- diagnostics -
const char* volatile gDiag = "starting";
long long gDiagLogMs = 0;
volatile int gTickCalls = 0;
volatile int gColorMode = 0;
volatile int gGlow = 1;
volatile unsigned gColorRgb = 0x52E3A4u;
volatile int gRenderCalls = 0;
void diag(const char* why) {
    if (gDiag == why) return;
    gDiag = why;
    const long long t = nowMs();
    if (t - gDiagLogMs < 700) return;
    gDiagLogMs = t;
    levi_log(LOG_INFO_VALUE, LogTag, "world status: %s (ticks seen %d)", why, gTickCalls);
}

// ----------------------------------------------------------- tick hook ----
void invalidatePlayer() {
    __atomic_store_n(&gLastPlayer, static_cast<uptr>(0), __ATOMIC_RELEASE);
}

void tickDetour(void* player) {
    if (gOrigTick) gOrigTick(player);
    ++gTickCalls;
    if (!plausible(reinterpret_cast<uptr>(player))) { diag("tick: bad player pointer"); invalidatePlayer(); return; }
    Maps& maps = gTickMaps;
    const long long stamp = nowMs();
    uptr rotation = 0, stateVector = 0, world = 0, ecs = 0;
    float pitch = 0.0f, yaw = 0.0f;
    Vec3 position{0, 0, 0};
    const uptr actor = reinterpret_cast<uptr>(player);
    if (!maps.ensure(stamp) || !maps.get(actor + OffRotation, rotation) || !plausible(rotation) ||
        !maps.get(rotation, pitch) || !maps.get(rotation + 4, yaw) ||
        !maps.get(actor + OffStateVector, stateVector) || !plausible(stateVector) ||
        !maps.get(stateVector, position) || !maps.get(actor + OffLevel, world) ||
        !maps.get(actor + 0x10, ecs) || !plausible(world) || !maps.contains(world, 8) ||
        !plausible(ecs) || !maps.contains(ecs, 8) || absF(position.y) > 4096.0f) {
        diag("tick: player data unreadable");
        invalidatePlayer();
        return;
    }
    if (!finiteF(pitch) || !finiteF(yaw) || absF(pitch) > 180.0f || !finiteF(position.x) ||
        !finiteF(position.y) || !finiteF(position.z) ||
        position.x * position.x + position.y * position.y + position.z * position.z > 1.0e14f) {
        diag("tick: pose values look wrong");
        invalidatePlayer();
        return;
    }
    // Accept a player only after a few steady ticks in the same world.
    static uptr stableActor = 0, stableWorld = 0;
    static int stableTicks = 0;
    static long long stableSince = 0, lastStableTick = 0;
    if (actor != stableActor || world != stableWorld || stamp - lastStableTick > 1000) {
        stableActor = actor;
        stableWorld = world;
        stableTicks = 0;
        stableSince = stamp;
    }
    lastStableTick = stamp;
    if (stableTicks < 100) ++stableTicks;
    if (stableTicks < 4 || stamp - stableSince < 750) { diag("tick: settling"); invalidatePlayer(); return; }
    diag("tick ok");

    // Keep the yaw within +-180 degrees.
    while (yaw > 180.0f) yaw -= 360.0f;
    while (yaw < -180.0f) yaw += 360.0f;

    if (lockTry(&gPoseLock)) {
        gPose = Pose{pitch, yaw, actor, world, stamp, position};
        lockRelease(&gPoseLock);
        __atomic_store_n(&gLastWorld, world, __ATOMIC_RELEASE);
        __atomic_store_n(&gLastPlayer, actor, __ATOMIC_RELEASE);
        __atomic_store_n(&gLastTickMs, stamp, __ATOMIC_RELEASE);
    }
}

// ------------------------------------------------------------- the text ---
constexpr int MaxPixels = 2400;
constexpr int MaxQuads = 4800;

struct Glyphs {
    float x[MaxPixels];
    float y[MaxPixels];
    int count = 0;
    float maxWidth = 0.0f;  // widest row, in pixel units
    float height = 0.0f;
    char text[160];
};
Glyphs gGlyphs;  // render thread only

// ASCII only; control characters become spaces; anything else is dropped.
int sanitize(const char* in, char* out, int cap) {
    int n = 0;
    bool lastSpace = true;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(in); *p && n < cap - 1; ++p) {
        char c;
        if (*p >= 128) continue;
        if (*p < 32) c = ' '; else if (*p == 127) continue; else c = static_cast<char>(*p);
        if (c == ' ') {
            if (lastSpace) continue;
            lastSpace = true;
        } else {
            lastSpace = false;
        }
        out[n++] = c;
    }
    while (n > 0 && out[n - 1] == ' ') --n;
    out[n] = '\0';
    return n;
}

void addRow(Glyphs& g, const char* s, int len, int rowIndex) {
    const float rowWidth = static_cast<float>(len * 6 - 1);
    if (rowWidth > g.maxWidth) g.maxWidth = rowWidth;
    const float left = -rowWidth * 0.5f;
    for (int k = 0; k < len; ++k) {
        const int code = static_cast<unsigned char>(s[k]);
        if (code < 32 || code > 126) continue;
        const unsigned char* rows = kFont5x7[code - 32];
        for (int ry = 0; ry < 7; ++ry) {
            for (int cx = 0; cx < 5; ++cx) {
                if (!(rows[ry] & (1 << (4 - cx)))) continue;
                if (g.count >= MaxPixels) return;
                g.x[g.count] = left + static_cast<float>(k * 6 + cx);
                g.y[g.count] = -static_cast<float>(rowIndex * 10 + ry);
                ++g.count;
            }
        }
    }
}

void buildGlyphs(const char* raw) {
    Glyphs& g = gGlyphs;
    g.count = 0;
    g.maxWidth = 0.0f;
    char clean[160];
    const int len = sanitize(raw, clean, sizeof(clean));
    copyString(g.text, sizeof(g.text), raw);
    if (len == 0) { g.height = 0.0f; return; }
    int rows = 1;
    int split = len;
    if (len > 26) {
        rows = 2;
        int best = -1;
        for (int d = 0; d < len / 2; ++d) {
            const int a = len / 2 - d, b = len / 2 + d;
            if (a > 0 && clean[a] == ' ') { best = a; break; }
            if (b < len && clean[b] == ' ') { best = b; break; }
        }
        split = best > 0 ? best : len / 2;
    }
    if (rows == 1) {
        addRow(g, clean, len > 40 ? 40 : len, 0);
        g.height = 7.0f;
    } else {
        int first = split > 40 ? 40 : split;
        int secondStart = split;
        while (secondStart < len && clean[secondStart] == ' ') ++secondStart;
        int second = len - secondStart;
        if (second > 40) second = 40;
        addRow(g, clean, first, 0);
        addRow(g, clean + secondStart, second, 1);
        g.height = 17.0f;
    }
    // Centre vertically around y = 0.
    const float mid = -(g.height - 1.0f) * 0.5f;
    for (int i = 0; i < g.count; ++i) g.y[i] -= mid;
}

// ------------------------------------------------------------ render hook --
// Placement state (render thread only).
struct Scene {
    bool valid = false;
    uptr world = 0, player = 0;
    unsigned serial = 0;
    Vec3 anchor{0, 0, 0};
    long long spawnMs = 0;
    long long lastFrame = 0;
    float fade = 0.0f;
};
Scene gScene;
char gRenderText[160];
bool gRenderPlaying = false;
unsigned gRenderSerial = 0xffffffffu;

float fract01(float v) {
    int i = static_cast<int>(v);
    v -= static_cast<float>(i);
    return v < 0.0f ? v + 1.0f : v;
}

void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    h = fract01(h) * 6.0f;
    const int i = static_cast<int>(h);
    const float f = h - static_cast<float>(i);
    const float p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
    switch (i) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

float easeOut(float t) {
    t = clampF(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

void drawLyrics(void* renderer, void* ctx, const Pose& view, long long now) {
    Maps& maps = gRenderMaps;
    // Text snapshot (the UI thread may be writing; keep the previous copy then).
    if (lockTry(&gTextLock)) {
        if (gRenderSerial != gTextSerial) {
            copyString(gRenderText, sizeof(gRenderText), gText);
            gRenderSerial = gTextSerial;
        }
        gRenderPlaying = gPlaying != 0;
        lockRelease(&gTextLock);
    }
    Scene& sc = gScene;
    const long long dt = sc.lastFrame ? (now - sc.lastFrame) : 0;
    sc.lastFrame = now;
    const bool hasText = gRenderText[0] != '\0';
    const float target = (hasText && gRenderPlaying) ? 1.0f : 0.0f;
    const float rate = static_cast<float>(dt) / (target > sc.fade ? 220.0f : 180.0f);
    if (target > sc.fade) {
        sc.fade = sc.fade + rate > target ? target : sc.fade + rate;
    } else {
        sc.fade = sc.fade - rate < target ? target : sc.fade - rate;
    }
    if (!hasText || sc.fade <= 0.01f) { diag("waiting: no lyric text"); return; }

    if (gGlyphs.text[0] == '\0' || strcmp(gGlyphs.text, gRenderText) != 0) buildGlyphs(gRenderText);
    if (gGlyphs.count == 0) { diag("text has no drawable glyphs"); return; }

    uptr rp = 0, tess = 0, colorsPtr = 0;
    if (!maps.ensure(now) || !maps.get(reinterpret_cast<uptr>(renderer) + OffRendererPlayer, rp) ||
        !plausible(rp) || !maps.contains(rp + OffCamera, sizeof(Vec3)) ||
        !maps.get(reinterpret_cast<uptr>(ctx) + OffTessellator, tess) || !plausible(tess) ||
        !maps.contains(tess, 8) || !maps.get(reinterpret_cast<uptr>(ctx) + 0x30, colorsPtr) ||
        !plausible(colorsPtr) || !maps.contains(colorsPtr, 16, false, true)) {
        diag("render: renderer data unreadable");
        return;
    }
    Vec3 cam{0, 0, 0};
    maps.get(rp + OffCamera, cam);
    if (!finiteF(cam.x) || !finiteF(cam.y) || !finiteF(cam.z)) { diag("render: camera invalid"); return; }
    const Vec3 offFeet = cam - view.pos;
    if (offFeet.x * offFeet.x + offFeet.y * offFeet.y + offFeet.z * offFeet.z > 1024.0f) {
        diag("render: camera far from player");
        return;
    }

    resolveMaterial(now);
    if (!gMaterial.ptr) { diag("render: material not found"); return; }
    diag("drawing");

    // Place the line in the world: in front of the player, and it stays there.
    const Vec3 eye = view.pos + Vec3{0.0f, 1.62f, 0.0f};
    const Vec3 gap = sc.anchor - cam;
    const bool far = gap.x * gap.x + gap.z * gap.z > 18.0f * 18.0f;
    if (!sc.valid || sc.world != view.world || sc.player != view.player ||
        sc.serial != gRenderSerial || far) {
        const float yaw = view.yaw * 0.017453292f;
        const Vec3 fwd{-sinApprox(yaw), 0.0f, cosApprox(yaw)};
        const Vec3 off = eye - cam;
        const bool third = off.x * off.x + off.y * off.y + off.z * off.z > 6.25f;
        const Vec3 from = third ? eye : cam;
        sc.anchor = from + fwd * (third ? 4.2f : 5.4f) + Vec3{0.0f, third ? 0.9f : 0.35f, 0.0f};
        sc.valid = true;
        sc.world = view.world;
        sc.player = view.player;
        sc.serial = gRenderSerial;
        sc.spawnMs = now;
    }

    // Billboard around the vertical axis, facing the camera.
    const Vec3 rel = sc.anchor - cam;
    const float hl = sqrtF(rel.x * rel.x + rel.z * rel.z);
    if (hl < 0.6f) return;
    const Vec3 dir{rel.x / hl, 0.0f, rel.z / hl};
    const Vec3 right{-dir.z, 0.0f, dir.x};
    const Vec3 up{0.0f, 1.0f, 0.0f};

    // Size: fit about 7 blocks of width and 1.7 blocks of height.
    float unit = 7.0f / (gGlyphs.maxWidth > 1.0f ? gGlyphs.maxWidth : 1.0f);
    const float hFit = 1.7f / (gGlyphs.height > 1.0f ? gGlyphs.height : 1.0f);
    if (hFit < unit) unit = hFit;
    if (unit > 0.085f) unit = 0.085f;
    const float enter = easeOut(static_cast<float>(now - sc.spawnMs) / 300.0f);
    unit *= 0.80f + 0.20f * enter;
    const float alpha = clampF(sc.fade * (0.25f + 0.75f * enter), 0.0f, 1.0f);
    if (alpha <= 0.01f) return;

    int layers = gGlyphs.count <= 500 ? 4 : (gGlyphs.count <= 1100 ? 3 : 2);
    const bool glow = __atomic_load_n(&gGlow, __ATOMIC_RELAXED) != 0;
    const int haloQuads = glow ? gGlyphs.count : 0;
    while (layers > 1 && gGlyphs.count * layers + haloQuads > MaxQuads) --layers;
    const int quads = gGlyphs.count * layers + haloQuads;
    const float thick = unit * 0.9f;
    const float size = unit * 0.98f;

    const int colorMode = __atomic_load_n(&gColorMode, __ATOMIC_RELAXED);
    const unsigned rgb = __atomic_load_n(&gColorRgb, __ATOMIC_RELAXED);
    const float cr = static_cast<float>((rgb >> 16) & 255) / 255.0f;
    const float cg = static_cast<float>((rgb >> 8) & 255) / 255.0f;
    const float cb = static_cast<float>(rgb & 255) / 255.0f;
    const float hueBase = static_cast<float>(now % 6000) / 6000.0f;

    gTessBegin(reinterpret_cast<void*>(tess), nullptr, 1, quads * 4, 0);
    if (glow) {
        // Soft halo: a larger, faint copy of every block behind the text, in the
        // text colour. It makes the line readable against a dark night sky.
        float hr = 0.25f, hg = 0.95f, hb = 0.75f;
        if (colorMode == 2) { hr = cr; hg = cg; hb = cb; }
        const float haloSize = size * 1.9f;
        const float pad = (haloSize - size) * 0.5f;
        const Vec3 origin = rel + dir * (thick * static_cast<float>(layers));
        for (int i = 0; i < gGlyphs.count; ++i) {
            const Vec3 tl = origin + right * (gGlyphs.x[i] * unit - pad) +
                            up * (gGlyphs.y[i] * unit + pad);
            const Vec3 tr = tl + right * haloSize;
            const Vec3 bl = tl - up * haloSize;
            const Vec3 br = tr - up * haloSize;
            if (colorMode == 1)
                hsvToRgb(hueBase + gGlyphs.x[i] * 0.012f, 0.8f, 1.0f, hr, hg, hb);
            gTessColor(reinterpret_cast<void*>(tess), hr, hg, hb, alpha * 0.22f);
            gTessVertex(reinterpret_cast<void*>(tess), bl.x, bl.y, bl.z);
            gTessVertex(reinterpret_cast<void*>(tess), br.x, br.y, br.z);
            gTessVertex(reinterpret_cast<void*>(tess), tr.x, tr.y, tr.z);
            gTessVertex(reinterpret_cast<void*>(tess), tl.x, tl.y, tl.z);
        }
    }
    for (int layer = layers - 1; layer >= 0; --layer) {
        float r, g, b;
        const float t = static_cast<float>(layer) / static_cast<float>(layers);
        if (colorMode == 2) {
            // Custom: the front is the colour (a little lighter), the sides darker.
            if (layer == 0) {
                r = cr + (1.0f - cr) * 0.25f; g = cg + (1.0f - cg) * 0.25f; b = cb + (1.0f - cb) * 0.25f;
            } else {
                const float k = 0.62f - 0.34f * t;
                r = cr * k; g = cg * k; b = cb * k;
            }
        } else if (layer == 0) {
            r = 0.93f; g = 0.98f; b = 1.0f;
        } else {
            r = 0.20f - 0.12f * t;
            g = 0.62f - 0.40f * t;
            b = 0.52f - 0.32f * t;
        }
        if (glow && layer > 0 && colorMode != 1) {
            r = r * 1.55f + 0.08f; g = g * 1.55f + 0.08f; b = b * 1.55f + 0.08f;
            if (r > 1.0f) r = 1.0f;
            if (g > 1.0f) g = 1.0f;
            if (b > 1.0f) b = 1.0f;
        }
        const Vec3 origin = rel + dir * (thick * static_cast<float>(layer));
        for (int i = 0; i < gGlyphs.count; ++i) {
            const Vec3 tl = origin + right * (gGlyphs.x[i] * unit) + up * (gGlyphs.y[i] * unit);
            const Vec3 tr = tl + right * size;
            const Vec3 bl = tl - up * size;
            const Vec3 br = tr - up * size;
            if (colorMode == 1) {
                // Rainbow: hue flows along the line and over time.
                const float h = hueBase + gGlyphs.x[i] * 0.012f;
                if (layer == 0) hsvToRgb(h, 0.55f, 1.0f, r, g, b);
                else hsvToRgb(h, 0.9f, (glow ? 0.95f : 0.62f) - (glow ? 0.2f : 0.34f) * t, r, g, b);
            }
            gTessColor(reinterpret_cast<void*>(tess), r, g, b, alpha);
            gTessVertex(reinterpret_cast<void*>(tess), bl.x, bl.y, bl.z);
            gTessVertex(reinterpret_cast<void*>(tess), br.x, br.y, br.z);
            gTessVertex(reinterpret_cast<void*>(tess), tr.x, tr.y, tr.z);
            gTessVertex(reinterpret_cast<void*>(tess), tl.x, tl.y, tl.z);
        }
    }
    alignas(8) char texture[0x58];
    memset(texture, 0, sizeof(texture));
    gRenderMesh(ctx, reinterpret_cast<void*>(tess), &gMaterial, texture);
    __atomic_store_n(&gLastDrawMs, now, __ATOMIC_RELEASE);
}

void renderDetour(void* renderer, void* ctx, void* arg) {
    if (gOrigRender) gOrigRender(renderer, ctx, arg);
    const long long now = nowMs();

    // Crash guard bookkeeping: hooks that ran for a while without drawing are
    // trusted; drawing must run clean for a few seconds.
    if (gMarkerArmed) {
        if (gDrawStreakStart) {
            if (now - gDrawStreakStart >= 10000) { clearMarker(); gDrawStreakStart = 0; }
        } else if (gHooksReadyMs && now - gHooksReadyMs >= 20000) {
            clearMarker();
        }
    }
    if (!__atomic_load_n(&gEnabled, __ATOMIC_RELAXED)) return;
    if (!plausible(reinterpret_cast<uptr>(renderer)) || !plausible(reinterpret_cast<uptr>(ctx))) {
        diag("render: bad pointers");
        return;
    }
    gRenderCalls = gRenderCalls + 1;

    const long long tick = __atomic_load_n(&gLastTickMs, __ATOMIC_ACQUIRE);
    if (!__atomic_load_n(&gLastWorld, __ATOMIC_ACQUIRE) || !tick || now < tick || now - tick > 1000) {
        diag(gTickCalls == 0 ? "waiting: game tick not seen" : "waiting: no steady player");
        return;
    }
    // Do not look up the material until there is something to show.
    if (!gMaterial.ptr && !(gText[0] && gPlaying)) { diag("waiting: no lyric playing"); return; }

    static Pose cached{};
    Pose view;
    if (lockTry(&gPoseLock)) {
        view = gPose;
        cached = view;
        lockRelease(&gPoseLock);
    } else {
        if (now < cached.time || now - cached.time > 100) return;
        view = cached;
    }
    if (!view.world || !view.player || view.time <= 0 || now < view.time || now - view.time > 1000)
        return;
    if (view.world != __atomic_load_n(&gLastWorld, __ATOMIC_ACQUIRE) ||
        view.player != __atomic_load_n(&gLastPlayer, __ATOMIC_ACQUIRE))
        return;

    // First real drawing: arm the crash guard again for the risky part.
    if (!gDrawStreakStart) {
        if (!gMarkerArmed) writeMarker();
        gDrawStreakStart = now;
    }
    drawLyrics(renderer, ctx, view, now);
    if (!__atomic_load_n(&gEnabled, __ATOMIC_RELAXED)) gDrawStreakStart = 0;
}

// -------------------------------------------------------------- installer --
void setState(State s) { __atomic_store_n(&gState, static_cast<int>(s), __ATOMIC_RELEASE); }

void markUnavailable(State s, const char* why) {
    levi_log(LOG_WARN_VALUE, LogTag, "World lyrics unavailable: %s", why);
    setState(s);
    __atomic_store_n(&gUnavailablePending, 1, __ATOMIC_RELEASE);
    clearMarker();  // nothing risky happened
}

bool patternAt(const Image& image, uptr rva, const char* pattern) {
    const uptr at = image.base + rva;
    const usize n = patternBytes(pattern);
    return image.contains(at, n, PF_R_ | PF_X_) &&
           matchesPattern(reinterpret_cast<const u8*>(at), pattern);
}

void prepare() {
    Image image;
    // At game start the mod can load before libminecraftpe.so; wait for it.
    for (int attempt = 0; attempt < 240; ++attempt) {
        dl_iterate_phdr(imageCallback, &image);
        if (image.ph) break;
        TimeSpec pause{0, 500 * 1000000L};
        nanosleep(&pause, nullptr);
    }
    if (!image.ph) { markUnavailable(Unsupported, "libminecraftpe.so not found"); return; }
    if (!image.buildMatch) { markUnavailable(Unsupported, "Minecraft build is not 1.26.70.3 or 1.26.71.1"); return; }

    uptr addr[7];
    for (int i = 0; i < 7; ++i) {
        const Binding& b = image.profile->bindings[i];
        const uptr at = image.base + b.rva;
        const usize n = patternBytes(b.pattern);
        if (!image.contains(at, n, PF_R_ | PF_X_)) {
            markUnavailable(Mismatch, "binding outside the executable image");
            return;
        }
        if (!matchesPattern(reinterpret_cast<const u8*>(at), b.pattern)) {
            // Another mod may already have put a 16-byte hook stub here. Accept
            // it only when the untouched code after the stub still matches.
            const char* tail = (i == 6) ? nullptr : patternTail(b.pattern, 16);
            if (!tail || !image.contains(at + 16, patternBytes(tail), PF_R_ | PF_X_) ||
                !matchesPattern(reinterpret_cast<const u8*>(at + 16), tail)) {
                markUnavailable(Mismatch, "game code differs from the audited build");
                return;
            }
            levi_log(LOG_INFO_VALUE, LogTag, "existing hook at binding %d; keeping the chain", i);
        }
        addr[i] = at;
    }

    // Material group: ADRP x0 / ADD x0 at the audited function, plus 32.
    {
        const uptr at = addr[6];
        u32 a = 0, b = 0;
        memcpy(&a, reinterpret_cast<void*>(at), 4);
        memcpy(&b, reinterpret_cast<void*>(at + 4), 4);
        if ((a & 0x9F00001F) != 0x90000000u || (b & 0xFF8003FF) != 0x91000000u) {
            markUnavailable(Mismatch, "material group code differs");
            return;
        }
        long imm = static_cast<long>(((a >> 5) & 0x7FFFF) * 4 + ((a >> 29) & 3));
        if (imm & (1L << 20)) imm -= (1L << 21);
        const uptr group =
            static_cast<uptr>(static_cast<long>(at & ~static_cast<uptr>(0xfff)) + imm * 4096) +
            ((static_cast<uptr>((b >> 10) & 0xfff)) << ((b & 0x400000) ? 12 : 0)) + 32;
        if (group != image.base + image.profile->groupRva || !image.contains(group, 8, PF_R_)) {
            markUnavailable(Mismatch, "material group address differs");
            return;
        }
        gMaterialGroup = reinterpret_cast<void*>(group);
    }
    for (unsigned i = 0; i < image.profile->checkCount; ++i) {
        if (!patternAt(image, image.profile->checks[i].rva, image.profile->checks[i].pattern)) {
            markUnavailable(Mismatch, "material code differs from the audited build");
            return;
        }
    }
    gMatCtor = reinterpret_cast<MaterialCtorFn>(image.base + image.profile->ctorRva);
    gMatDelete = reinterpret_cast<MaterialDeleteFn>(image.base + image.profile->deleteRva);
    gMatLookupTarget = image.base + image.profile->lookupRva;

    gTessBegin = reinterpret_cast<TessBeginFn>(addr[2]);
    gTessColor = reinterpret_cast<TessColorFn>(addr[3]);
    gTessVertex = reinterpret_cast<TessVertexFn>(addr[4]);
    gRenderMesh = reinterpret_cast<RenderMeshFn>(addr[5]);
    gTickTarget = reinterpret_cast<void*>(addr[0]);
    gRenderTarget = reinterpret_cast<void*>(addr[1]);

    if (!gApi || !gApi->hook || !gApi->unhook) {
        markUnavailable(HookFailed, "preloader has no hook API");
        return;
    }
    void* original = nullptr;
    int rc = gApi->hook(gTickTarget, reinterpret_cast<void*>(&tickDetour), &original, 100);
    if (rc != 0 || !original) { markUnavailable(HookFailed, "tick hook failed"); return; }
    gOrigTick = reinterpret_cast<TickFn>(original);
    original = nullptr;
    rc = gApi->hook(gRenderTarget, reinterpret_cast<void*>(&renderDetour), &original, 100);
    if (rc != 0 || !original) {
        gApi->unhook(gTickTarget, reinterpret_cast<void*>(&tickDetour));
        gOrigTick = nullptr;
        markUnavailable(HookFailed, "render hook failed");
        return;
    }
    gOrigRender = reinterpret_cast<RenderFn>(original);
    __atomic_store_n(&gHooked, 1, __ATOMIC_RELEASE);
    gHooksReadyMs = nowMs();
    setState(Ready);
    levi_log(LOG_INFO_VALUE, LogTag, "World lyrics ready (Minecraft %s)", image.profile->name);
}

void* installerMain(void*) {
    prepare();
    return nullptr;
}

}  // namespace

// -------------------------------------------------------------- public API --
void configure(leviabi::Api* api, const char* modRoot) {
    gApi = api;
    gMarkerPath[0] = '\0';
    if (modRoot && *modRoot) {
        copyString(gMarkerPath, sizeof(gMarkerPath), modRoot);
        appendString(gMarkerPath, sizeof(gMarkerPath), "/world_lyrics.guard");
    }
}

bool consumeCrashMarker() {
    if (!gMarkerPath[0]) return false;
    const int fd = open(gMarkerPath, O_RDONLY_VALUE);
    if (fd < 0) return false;
    close(fd);
    unlink(gMarkerPath);
    levi_log(LOG_WARN_VALUE, LogTag, "found the crash guard: World lyrics did not start cleanly last time");
    return true;
}

void request(bool on) {
    __atomic_store_n(&gEnabled, on ? 1 : 0, __ATOMIC_RELEASE);
    if (!on) return;
    if (gInstallerStarted) return;
    if (__atomic_load_n(&gState, __ATOMIC_ACQUIRE) != Idle) return;
    setState(Preparing);
    writeMarker();
    if (pthread_create(&gInstaller, nullptr, &installerMain, nullptr) != 0) {
        markUnavailable(HookFailed, "could not start the installer thread");
        return;
    }
    gInstallerStarted = true;
}

void publish(const char* line, bool playing) {
    char clean[160];
    copyString(clean, sizeof(clean), line ? line : "");
    bool locked = false;
    for (int spin = 0; spin < 5000 && !locked; ++spin) locked = lockTry(&gTextLock);
    if (!locked) return;  // the render thread holds it for microseconds only
    if (strcmp(gText, clean) != 0) {
        copyString(gText, sizeof(gText), clean);
        __atomic_store_n(&gTextSerial, gTextSerial + 1, __ATOMIC_RELEASE);
    }
    gPlaying = playing ? 1 : 0;
    lockRelease(&gTextLock);
}

void setGlow(bool on) {
    __atomic_store_n(&gGlow, on ? 1 : 0, __ATOMIC_RELAXED);
}

void setColor(int mode, unsigned rgb) {
    __atomic_store_n(&gColorMode, mode < 0 || mode > 2 ? 0 : mode, __ATOMIC_RELAXED);
    __atomic_store_n(&gColorRgb, rgb & 0xFFFFFFu, __ATOMIC_RELAXED);
}

State state() { return static_cast<State>(__atomic_load_n(&gState, __ATOMIC_ACQUIRE)); }

bool inWorld() {
    const long long t = __atomic_load_n(&gLastTickMs, __ATOMIC_ACQUIRE);
    return t > 0 && __atomic_load_n(&gLastWorld, __ATOMIC_ACQUIRE) != 0 && nowMs() - t < 1000;
}

const char* status() {
    const State st = state();
    if (st == Idle) return "off";
    if (st == Preparing) return "starting (looking for the game)";
    if (st == Unsupported) return "game version not supported";
    if (st == Mismatch) return "game code differs";
    if (st == HookFailed) return "hook failed";
    if (gRenderCalls == 0) return "waiting: game render not seen";
    return gDiag;
}

bool drawing() {
    const long long last = __atomic_load_n(&gLastDrawMs, __ATOMIC_ACQUIRE);
    return last > 0 && nowMs() - last < 500;
}

bool takeUnavailable() {
    return __atomic_exchange_n(&gUnavailablePending, 0, __ATOMIC_ACQ_REL) != 0;
}

void shutdown() {
    __atomic_store_n(&gEnabled, 0, __ATOMIC_RELEASE);
    if (gInstallerStarted) {
        pthread_join(gInstaller, nullptr);
        gInstallerStarted = false;
    }
    if (__atomic_exchange_n(&gHooked, 0, __ATOMIC_ACQ_REL) && gApi && gApi->unhook) {
        gApi->unhook(gRenderTarget, reinterpret_cast<void*>(&renderDetour));
        gApi->unhook(gTickTarget, reinterpret_cast<void*>(&tickDetour));
        TimeSpec pause{0, 80 * 1000000L};
        nanosleep(&pause, nullptr);
    }
    clearMarker();
}

}  // namespace worldlyrics
