#pragma once
#include "Platform.hpp"

struct LeviTunesConfig {
    static constexpr int MaxMusicDirectories = 24;
    char musicDirectories[MaxMusicDirectories][512];
    int musicDirectoryCount;
    char selectedAudio[512];
    int maxTracks;
    int uiWidth;
    int uiHeight;
    int volumePercent;
    int uiOpacityPercent;
    int uiScalePercent;
    bool autoResolutionScale;
    int uiMode; // 0=follow system, 1=dark, 2=light
    int loopMode; // 0=off, 1=all, 2=one
    bool shuffleEnabled;
    bool autoRadio;
    bool worldGlow;
    int panelSize; // 0=compact, 1=large (Dex UI)

    // Persisted panel/UI state. The panel stays disabled by default; only its
    // geometry/navigation state is restored when the user opens it again.
    int uiPanelX;
    int uiPanelY;
    bool uiPanelPositionSaved;
    int uiSortMode;
    int uiPage;
    int uiSourceOffset;
    char uiActivePlaylist[512];

    // Floating headphone button that shows/hides the player panel.
    bool showFloatingButton;
    int uiButtonX;
    int uiButtonY;
    bool uiButtonPositionSaved;

    // Synced lyrics drawn on the game screen (above the hotbar).
    bool showLyricsOverlay;
    int lyricsStyle;      // 0 = normal, 1 = 3D drum, 2 = World (in-game 3D)
    int uiStyle;          // 0 = Classic, 1 = Glass
    int worldColorMode;   // World lyrics colour: 0 = mint, 1 = rainbow, 2 = custom
    unsigned worldColorRgb; // custom colour 0xRRGGBB
    int uiLyricsX;
    int uiLyricsY;
    bool uiLyricsPositionSaved;
};

class ConfigManager {
public:
    void initializePaths();
    void load();
    void reloadFromDisk();
    bool pollForExternalChange();
    void saveSelected(const char* selectedPath);
    void setVolumePercent(int volumePercent);
    void setUiOpacityPercent(int opacityPercent);
    void setUiScalePercent(int scalePercent);
    void setAutoResolutionScale(bool enabled);
    void setUiMode(int mode);
    void setMaxTracks(int maxTracks);
    void setLoopMode(int loopMode);
    void setLyricsStyle(int style);
    void setUiStyle(int style);
    void setWorldColorMode(int mode);
    void setWorldColor(const char* text);   // "#RRGGBB" or "#AARRGGBB"
    void setShuffleEnabled(bool enabled);
    void setAutoRadio(bool enabled);
    void setWorldGlow(bool enabled);
    void setPanelSize(int size);
    void setShowFloatingButton(bool enabled);
    void saveButtonPosition(int buttonX, int buttonY, bool positionSaved);
    void setShowLyricsOverlay(bool enabled);
    void saveLyricsPosition(int x, int y, bool positionSaved);
    void savePanelUiState(int panelX, int panelY, bool positionSaved,
                          const char* activePlaylist, int sortMode,
                          int page, int sourceOffset);
    void flushAutoSave();
    const LeviTunesConfig& config() const { return mConfig; }
    const char* configPath() const { return mConfigPath; }
    const char* modRoot() const { return mModRoot; }
    // Folder the in-game IMPORT button copies songs to (always scanned).
    const char* importDirectory() const { return mImportDir; }

private:
    void defaults();
    void parseArray(const char* json, const char* key);
    void parseString(const char* json, const char* key, char* out, usize outSize);
    int parseInteger(const char* json, const char* key, int fallback);
    bool parseBoolean(const char* json, const char* key, bool fallback);
    void addMusicDirectory(const char* value);
    void writeConfig();
    u64 hashBytes(const char* data, usize size) const;

    LeviTunesConfig mConfig{};
    char mModRoot[512]{};
    char mImportDir[600]{};
    char mConfigDir[512]{};
    char mConfigPath[512]{};
    u64 mLastFileHash{};
};
