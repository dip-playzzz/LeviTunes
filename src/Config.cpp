#include "Config.hpp"

extern "C" void* PLGetModRegistration();

static const char* skipSpaces(const char* p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

static const char* findKey(const char* json, const char* key) {
    if (!json || !key) return nullptr;
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    return strstr(json, pattern);
}

u64 ConfigManager::hashBytes(const char* data, usize size) const {
    u64 hash = 1469598103934665603ull;
    if (!data) return hash;
    for (usize i = 0; i < size; ++i) {
        hash ^= static_cast<u8>(data[i]);
        hash *= 1099511628211ull;
    }
    return hash;
}

void ConfigManager::defaults() {
    memset(&mConfig, 0, sizeof(mConfig));
    mConfig.maxTracks = 1024;
    mConfig.uiWidth = 2400;
    mConfig.uiHeight = 1080;
    mConfig.volumePercent = 80;
    mConfig.uiOpacityPercent = 92;
    mConfig.uiScalePercent = 100;
    mConfig.autoResolutionScale = false;
    mConfig.uiMode = 0;
    mConfig.loopMode = 0;
    mConfig.shuffleEnabled = false;
    mConfig.autoRadio = true;
    mConfig.worldGlow = true;
    mConfig.panelSize = 0;
    mConfig.uiPanelX = 0;
    mConfig.uiPanelY = 0;
    mConfig.uiPanelPositionSaved = false;
    mConfig.uiSortMode = 0;
    mConfig.uiPage = 0;
    mConfig.uiSourceOffset = 0;
    mConfig.uiActivePlaylist[0] = 0;
    mConfig.showFloatingButton = true;
    mConfig.uiButtonX = 0;
    mConfig.uiButtonY = 0;
    mConfig.uiButtonPositionSaved = false;
    mConfig.showLyricsOverlay = false;
    mConfig.lyricsStyle = 0;
    mConfig.uiStyle = 0;
    mConfig.worldColorMode = 0;
    mConfig.worldColorRgb = 0x52E3A4u;
    mConfig.uiLyricsX = 0;
    mConfig.uiLyricsY = 0;
    mConfig.uiLyricsPositionSaved = false;
    // Songs imported with the in-game picker live here and are always scanned.
    // The launcher's own app-specific media folder needs no storage permission
    // and survives launcher updates; Google Files can also copy songs into it.
    mImportDir[0] = 0;
    {
        static const char* const prefixes[] = {"/data/data/", "/data/user/0/"};
        for (usize i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
            const usize prefixLength = strlen(prefixes[i]);
            if (strncmp(mModRoot, prefixes[i], prefixLength) != 0) continue;
            const char* package = mModRoot + prefixLength;
            const char* end = strchr(package, '/');
            const int length = end ? static_cast<int>(end - package)
                                   : static_cast<int>(strlen(package));
            if (length > 0)
                snprintf(mImportDir, sizeof(mImportDir),
                         "/storage/emulated/0/Android/media/%.*s/LeviTunes",
                         length, package);
            break;
        }
        if (!mImportDir[0])
            snprintf(mImportDir, sizeof(mImportDir), "%s/music", mModRoot);
        mkdir(mImportDir, 0755);
    }
    addMusicDirectory(mImportDir);
    addMusicDirectory("/storage/emulated/0/Music");
    addMusicDirectory("/storage/emulated/0/Download");
    addMusicDirectory("/storage/emulated/0/Downloads");
}

void ConfigManager::addMusicDirectory(const char* value) {
    if (!value || !*value ||
        mConfig.musicDirectoryCount >= LeviTunesConfig::MaxMusicDirectories) return;
    for (int i = 0; i < mConfig.musicDirectoryCount; ++i)
        if (strcmp(mConfig.musicDirectories[i], value) == 0) return;
    copyString(mConfig.musicDirectories[mConfig.musicDirectoryCount++], 512, value);
}

void ConfigManager::initializePaths() {
    DlInfo info{};
    if (dladdr(reinterpret_cast<const void*>(&PLGetModRegistration), &info) &&
        info.dli_fname) {
        copyString(mModRoot, sizeof(mModRoot), info.dli_fname);
        char* slash = strrchr(mModRoot, '/');
        if (slash) *slash = 0;
    } else {
        copyString(mModRoot, sizeof(mModRoot), ".");
    }
    copyString(mConfigDir, sizeof(mConfigDir), mModRoot);
    appendString(mConfigDir, sizeof(mConfigDir), "/config");
    mkdir(mConfigDir, 0755);
    copyString(mConfigPath, sizeof(mConfigPath), mConfigDir);
    appendString(mConfigPath, sizeof(mConfigPath), "/config.json");
}

// "#RRGGBB" or "#AARRGGBB" (also without the #): keeps the RGB part.
static bool parseHexColor(const char* text, unsigned* out) {
    if (!text) return false;
    if (*text == '#') ++text;
    unsigned value = 0;
    int digits = 0;
    for (; *text; ++text, ++digits) {
        const char c = *text;
        unsigned d;
        if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
        else return false;
        if (digits >= 8) return false;
        value = (value << 4) | d;
    }
    if (digits != 6 && digits != 8) return false;
    *out = value & 0xFFFFFFu;
    return true;
}

void ConfigManager::parseString(const char* json, const char* key,
                                char* out, usize outSize) {
    const char* at = findKey(json, key);
    if (!at) return;
    at = strchr(at + strlen(key) + 2, ':');
    if (!at) return;
    at = skipSpaces(at + 1);
    if (!at || *at != '"') return;
    ++at;
    usize n = 0;
    while (*at && *at != '"' && n + 1 < outSize) {
        if (*at == '\\' && at[1]) ++at;
        out[n++] = *at++;
    }
    out[n] = 0;
}

void ConfigManager::parseArray(const char* json, const char* key) {
    const char* at = findKey(json, key);
    if (!at) return;
    at = strchr(at + strlen(key) + 2, '[');
    if (!at) return;
    ++at;
    while (*at && *at != ']') {
        at = skipSpaces(at);
        if (*at != '"') { ++at; continue; }
        ++at;
        char value[512]{};
        usize n = 0;
        while (*at && *at != '"' && n + 1 < sizeof(value)) {
            if (*at == '\\' && at[1]) ++at;
            value[n++] = *at++;
        }
        value[n] = 0;
        addMusicDirectory(value);
        if (*at == '"') ++at;
    }
}

int ConfigManager::parseInteger(const char* json, const char* key, int fallback) {
    const char* at = findKey(json, key);
    if (!at) return fallback;
    at = strchr(at + strlen(key) + 2, ':');
    if (!at) return fallback;
    at = skipSpaces(at + 1);
    int value = 0;
    bool any = false;
    while (*at >= '0' && *at <= '9') {
        any = true;
        value = value * 10 + (*at++ - '0');
    }
    return any ? value : fallback;
}

bool ConfigManager::parseBoolean(const char* json, const char* key, bool fallback) {
    const char* at = findKey(json, key);
    if (!at) return fallback;
    at = strchr(at + strlen(key) + 2, ':');
    if (!at) return fallback;
    at = skipSpaces(at + 1);
    if (strncmp(at, "true", 4) == 0) return true;
    if (strncmp(at, "false", 5) == 0) return false;
    return fallback;
}

void ConfigManager::load() {
    defaults();
    int fd = open(mConfigPath, O_RDONLY_VALUE);
    if (fd < 0) { writeConfig(); return; }
    static char json[65536];
    long count = read(fd, json, sizeof(json) - 1);
    close(fd);
    if (count <= 0) return;
    json[count] = 0;
    mLastFileHash = hashBytes(json, static_cast<usize>(count));

    // Built-in Android music roots always remain active. Any additional
    // entries in music_directories are appended and hot-reloaded.
    parseArray(json, "music_directories");

    parseString(json, "selected_audio", mConfig.selectedAudio,
                sizeof(mConfig.selectedAudio));
    mConfig.maxTracks = parseInteger(json, "max_tracks", mConfig.maxTracks);
    if (mConfig.maxTracks < 1) mConfig.maxTracks = 1;
    if (mConfig.maxTracks > 1024) mConfig.maxTracks = 1024;
    mConfig.uiWidth = parseInteger(json, "ui_width", mConfig.uiWidth);
    mConfig.uiHeight = parseInteger(json, "ui_height", mConfig.uiHeight);
    mConfig.volumePercent = parseInteger(json, "volume_percent", mConfig.volumePercent);
    if (mConfig.volumePercent < 0) mConfig.volumePercent = 0;
    if (mConfig.volumePercent > 100) mConfig.volumePercent = 100;
    mConfig.uiOpacityPercent = parseInteger(json, "ui_opacity_percent",
                                             mConfig.uiOpacityPercent);
    if (mConfig.uiOpacityPercent < 20) mConfig.uiOpacityPercent = 20;
    if (mConfig.uiOpacityPercent > 100) mConfig.uiOpacityPercent = 100;
    mConfig.uiScalePercent = parseInteger(json, "ui_scale_percent",
                                          mConfig.uiScalePercent);
    if (mConfig.uiScalePercent < 40) mConfig.uiScalePercent = 40;
    if (mConfig.uiScalePercent > 150) mConfig.uiScalePercent = 150;
    mConfig.autoResolutionScale = parseBoolean(json, "auto_resolution_scale", false);
    mConfig.uiMode = parseInteger(json, "ui_mode", mConfig.uiMode);
    if (mConfig.uiMode < 0 || mConfig.uiMode > 2) mConfig.uiMode = 0;
    mConfig.loopMode = parseInteger(json, "loop_mode", mConfig.loopMode);
    if (mConfig.loopMode < 0 || mConfig.loopMode > 2) mConfig.loopMode = 0;
    mConfig.shuffleEnabled = parseBoolean(json, "shuffle_enabled", false);
    mConfig.autoRadio = parseBoolean(json, "auto_radio", true);
    mConfig.worldGlow = parseBoolean(json, "world_glow", true);
    mConfig.panelSize = parseInteger(json, "panel_size", 0);
    if (mConfig.panelSize < 0 || mConfig.panelSize > 1) mConfig.panelSize = 0;

    mConfig.uiPanelX = parseInteger(json, "ui_panel_x", mConfig.uiPanelX);
    mConfig.uiPanelY = parseInteger(json, "ui_panel_y", mConfig.uiPanelY);
    mConfig.uiPanelPositionSaved = parseBoolean(
        json, "ui_panel_position_saved", mConfig.uiPanelPositionSaved);
    mConfig.uiSortMode = parseInteger(json, "ui_sort_mode", mConfig.uiSortMode);
    if (mConfig.uiSortMode < 0 || mConfig.uiSortMode > 2) mConfig.uiSortMode = 0;
    mConfig.uiPage = parseInteger(json, "ui_page", mConfig.uiPage);
    if (mConfig.uiPage < 0) mConfig.uiPage = 0;
    mConfig.uiSourceOffset = parseInteger(
        json, "ui_source_offset", mConfig.uiSourceOffset);
    if (mConfig.uiSourceOffset < 0) mConfig.uiSourceOffset = 0;
    parseString(json, "ui_active_playlist", mConfig.uiActivePlaylist,
                sizeof(mConfig.uiActivePlaylist));
    mConfig.showFloatingButton = parseBoolean(
        json, "show_floating_button", true);
    mConfig.uiButtonX = parseInteger(json, "ui_button_x", mConfig.uiButtonX);
    mConfig.uiButtonY = parseInteger(json, "ui_button_y", mConfig.uiButtonY);
    if (mConfig.uiButtonX < 0) mConfig.uiButtonX = 0;
    if (mConfig.uiButtonY < 0) mConfig.uiButtonY = 0;
    mConfig.uiButtonPositionSaved = parseBoolean(
        json, "ui_button_position_saved", false);
    mConfig.showLyricsOverlay = parseBoolean(
        json, "show_lyrics_overlay", false);
    mConfig.lyricsStyle = parseInteger(json, "lyrics_style", 0);
    if (mConfig.lyricsStyle < 0 || mConfig.lyricsStyle > 2) mConfig.lyricsStyle = 0;
    mConfig.uiStyle = parseInteger(json, "ui_style", 0);
    if (mConfig.uiStyle == 3) mConfig.uiStyle = 2;   // the old "Dex" option is now Blur
    if (mConfig.uiStyle < 0 || mConfig.uiStyle > 3) mConfig.uiStyle = 0;
    mConfig.worldColorMode = parseInteger(json, "world_color_mode", 0);
    if (mConfig.worldColorMode < 0 || mConfig.worldColorMode > 2) mConfig.worldColorMode = 0;
    {
        char hex[16]{};
        parseString(json, "world_color", hex, sizeof(hex));
        unsigned rgb = 0;
        if (parseHexColor(hex, &rgb)) mConfig.worldColorRgb = rgb;
    }
    mConfig.uiLyricsX = parseInteger(json, "ui_lyrics_x", mConfig.uiLyricsX);
    mConfig.uiLyricsY = parseInteger(json, "ui_lyrics_y", mConfig.uiLyricsY);
    if (mConfig.uiLyricsX < 0) mConfig.uiLyricsX = 0;
    if (mConfig.uiLyricsY < 0) mConfig.uiLyricsY = 0;
    mConfig.uiLyricsPositionSaved = parseBoolean(
        json, "ui_lyrics_position_saved", false);

}

void ConfigManager::writeConfig() {
    char temp[600];
    copyString(temp, sizeof(temp), mConfigPath);
    appendString(temp, sizeof(temp), ".tmp");
    int fd = open(temp, O_WRONLY_VALUE | O_CREAT_VALUE | O_TRUNC_VALUE, 0644);
    if (fd < 0) return;

    static char json[32768];
    int at = 0;
    at += snprintf(json + at, sizeof(json) - at,
                   "{\n  \"music_directories\": [\n");
    for (int i = 0; i < mConfig.musicDirectoryCount && at < 30000; ++i) {
        at += snprintf(json + at, sizeof(json) - at, "    \"%s\"%s\n",
                       mConfig.musicDirectories[i],
                       i + 1 == mConfig.musicDirectoryCount ? "" : ",");
    }
    at += snprintf(json + at, sizeof(json) - at,
                   "  ],\n  \"selected_audio\": \"%s\",\n"
                   "  \"max_tracks\": %d,\n"
                   "  \"ui_width\": %d,\n"
                   "  \"ui_height\": %d,\n"
                   "  \"volume_percent\": %d,\n"
                   "  \"ui_opacity_percent\": %d,\n"
                   "  \"ui_scale_percent\": %d,\n"
                   "  \"auto_resolution_scale\": %s,\n"
                   "  \"ui_mode\": %d,\n"
                   "  \"loop_mode\": %d,\n"
                   "  \"shuffle_enabled\": %s,\n"
                   "  \"auto_radio\": %s,\n"
                   "  \"world_glow\": %s,\n"
                   "  \"panel_size\": %d,\n"
                   "  \"ui_panel_x\": %d,\n"
                   "  \"ui_panel_y\": %d,\n"
                   "  \"ui_panel_position_saved\": %s,\n"
                   "  \"ui_sort_mode\": %d,\n"
                   "  \"ui_page\": %d,\n"
                   "  \"ui_source_offset\": %d,\n"
                   "  \"ui_active_playlist\": \"%s\",\n"
                   "  \"show_floating_button\": %s,\n"
                   "  \"ui_button_x\": %d,\n"
                   "  \"ui_button_y\": %d,\n"
                   "  \"ui_button_position_saved\": %s,\n"
                   "  \"show_lyrics_overlay\": %s,\n"
                   "  \"lyrics_style\": %d,\n"
                   "  \"ui_style\": %d,\n"
                   "  \"world_color_mode\": %d,\n"
                   "  \"world_color\": \"#%06X\",\n"
                   "  \"ui_lyrics_x\": %d,\n"
                   "  \"ui_lyrics_y\": %d,\n"
                   "  \"ui_lyrics_position_saved\": %s\n}\n",
                   mConfig.selectedAudio, mConfig.maxTracks,
                   mConfig.uiWidth, mConfig.uiHeight, mConfig.volumePercent,
                   mConfig.uiOpacityPercent, mConfig.uiScalePercent,
                   mConfig.autoResolutionScale ? "true" : "false",
                   mConfig.uiMode, mConfig.loopMode,
                   mConfig.shuffleEnabled ? "true" : "false",
                   mConfig.autoRadio ? "true" : "false",
                   mConfig.worldGlow ? "true" : "false",
                   mConfig.panelSize,
                   mConfig.uiPanelX, mConfig.uiPanelY,
                   mConfig.uiPanelPositionSaved ? "true" : "false",
                   mConfig.uiSortMode, mConfig.uiPage, mConfig.uiSourceOffset,
                   mConfig.uiActivePlaylist,
                   mConfig.showFloatingButton ? "true" : "false",
                   mConfig.uiButtonX, mConfig.uiButtonY,
                   mConfig.uiButtonPositionSaved ? "true" : "false",
                   mConfig.showLyricsOverlay ? "true" : "false",
                   mConfig.lyricsStyle, mConfig.uiStyle,
                   mConfig.worldColorMode, mConfig.worldColorRgb & 0xFFFFFFu,
                   mConfig.uiLyricsX, mConfig.uiLyricsY,
                   mConfig.uiLyricsPositionSaved ? "true" : "false");
    write(fd, json, static_cast<usize>(at));
    close(fd);
    rename(temp, mConfigPath);
    mLastFileHash = hashBytes(json, static_cast<usize>(at));
}

bool ConfigManager::pollForExternalChange() {
    int fd = open(mConfigPath, O_RDONLY_VALUE);
    if (fd < 0) return false;
    static char json[65536];
    const long count = read(fd, json, sizeof(json) - 1);
    close(fd);
    if (count <= 0) return false;
    const u64 hash = hashBytes(json, static_cast<usize>(count));
    if (hash == mLastFileHash) return false;
    load();
    return true;
}

void ConfigManager::saveSelected(const char* selectedPath) {
    copyString(mConfig.selectedAudio, sizeof(mConfig.selectedAudio),
               selectedPath ? selectedPath : "");
    writeConfig();
}

void ConfigManager::setVolumePercent(int value) {
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    mConfig.volumePercent = value;
    writeConfig();
}

void ConfigManager::setUiOpacityPercent(int value) {
    if (value < 20) value = 20;
    if (value > 100) value = 100;
    mConfig.uiOpacityPercent = value;
    writeConfig();
}

void ConfigManager::setUiScalePercent(int value) {
    if (value < 40) value = 40;
    if (value > 150) value = 150;
    mConfig.uiScalePercent = value;
    writeConfig();
}

void ConfigManager::setAutoResolutionScale(bool enabled) {
    mConfig.autoResolutionScale = enabled;
    writeConfig();
}

void ConfigManager::setUiMode(int value) {
    if (value < 0 || value > 2) value = 0;
    mConfig.uiMode = value;
    writeConfig();
}

void ConfigManager::setMaxTracks(int value) {
    if (value < 1) value = 1;
    if (value > 1024) value = 1024;
    mConfig.maxTracks = value;
    writeConfig();
}

void ConfigManager::setLyricsStyle(int value) {
    if (value < 0 || value > 2) value = 0;
    mConfig.lyricsStyle = value;
    writeConfig();
}

void ConfigManager::setUiStyle(int value) {
    if (value == 3) value = 2;
    if (value < 0 || value > 2) value = 0;
    mConfig.uiStyle = value;
    writeConfig();
}

void ConfigManager::setWorldColorMode(int value) {
    if (value < 0 || value > 2) value = 0;
    mConfig.worldColorMode = value;
    writeConfig();
}

void ConfigManager::setWorldColor(const char* text) {
    unsigned rgb = 0;
    if (!parseHexColor(text, &rgb)) return;
    if (rgb == mConfig.worldColorRgb) return;
    mConfig.worldColorRgb = rgb;
    writeConfig();
}

void ConfigManager::setLoopMode(int value) {
    if (value < 0 || value > 2) value = 0;
    mConfig.loopMode = value;
    writeConfig();
}

void ConfigManager::setShuffleEnabled(bool enabled) {
    mConfig.shuffleEnabled = enabled;
    writeConfig();
}


void ConfigManager::setAutoRadio(bool enabled) {
    mConfig.autoRadio = enabled;
    writeConfig();
}

void ConfigManager::setWorldGlow(bool enabled) {
    mConfig.worldGlow = enabled;
    writeConfig();
}

void ConfigManager::setPanelSize(int size) {
    mConfig.panelSize = size == 1 ? 1 : 0;
    writeConfig();
}

void ConfigManager::setShowFloatingButton(bool enabled) {
    mConfig.showFloatingButton = enabled;
    writeConfig();
}

void ConfigManager::saveButtonPosition(int buttonX, int buttonY,
                                       bool positionSaved) {
    if (buttonX < 0) buttonX = 0;
    if (buttonY < 0) buttonY = 0;
    mConfig.uiButtonX = buttonX;
    mConfig.uiButtonY = buttonY;
    mConfig.uiButtonPositionSaved = positionSaved;
    writeConfig();
}

void ConfigManager::setShowLyricsOverlay(bool enabled) {
    mConfig.showLyricsOverlay = enabled;
    writeConfig();
}

void ConfigManager::saveLyricsPosition(int x, int y, bool positionSaved) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    mConfig.uiLyricsX = x;
    mConfig.uiLyricsY = y;
    mConfig.uiLyricsPositionSaved = positionSaved;
    writeConfig();
}

void ConfigManager::savePanelUiState(int panelX, int panelY,
                                     bool positionSaved,
                                     const char* activePlaylist,
                                     int sortMode, int page,
                                     int sourceOffset) {
    if (panelX < 0) panelX = 0;
    if (panelY < 0) panelY = 0;
    if (sortMode < 0 || sortMode > 2) sortMode = 0;
    if (page < 0) page = 0;
    if (sourceOffset < 0) sourceOffset = 0;
    mConfig.uiPanelX = panelX;
    mConfig.uiPanelY = panelY;
    mConfig.uiPanelPositionSaved = positionSaved;
    mConfig.uiSortMode = sortMode;
    mConfig.uiPage = page;
    mConfig.uiSourceOffset = sourceOffset;
    copyString(mConfig.uiActivePlaylist, sizeof(mConfig.uiActivePlaylist),
               activePlaylist ? activePlaylist : "");
    // Atomic temp-file + rename makes every panel/config change durable
    // without a manual Save/Reload button.
    writeConfig();
}

void ConfigManager::flushAutoSave() {
    // Existing setters already auto-save immediately. This explicit flush is
    // used by lifecycle shutdown to persist the final combined UI state too.
    writeConfig();
}

void ConfigManager::reloadFromDisk() { load(); }
