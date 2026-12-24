#include "NativeMusicUi.hpp"
#include "WorldLyrics.hpp"
#include "FilePicker.hpp"
#include "Config.hpp"
#include "JniBridge.hpp"

static NativeMusicUi* gNativeMusicUi = nullptr;
static constexpr const char* ModuleId = "levi_tunes";
static constexpr const char* LogTag = "LeviTunes";

// Compact single-card layout. All numbers are base units (scale == 1.0 -> px).
static constexpr float BasePanelWidth = 560.0f;
static constexpr float BasePanelHeight = 410.0f;
static constexpr float LargePanelWidth = 760.0f;
static constexpr float LargePanelHeight = 470.0f;
static constexpr int VisibleSources = 7;
static constexpr float HeaderH = 60.0f;
static constexpr float SearchRowY = 68.0f;
static constexpr float SearchRowH = 38.0f;
static constexpr float ListX = 14.0f;
static constexpr float ListY = 116.0f;
static constexpr float ListW = 532.0f;
static constexpr float ListH = 192.0f;
static constexpr float RowPitch = 48.0f;
static constexpr float RowHeight = 44.0f;
static constexpr float ScrollBarGutter = 12.0f;
static constexpr float PlayerX = 10.0f;
static constexpr float PlayerY = 316.0f;
static constexpr float PlayerW = 540.0f;
static constexpr float PlayerH = 82.0f;
static constexpr float SeekX = 62.0f;
static constexpr float SeekW = 248.0f;
static constexpr float VolX = 398.0f;
static constexpr float VolW = 136.0f;

static constexpr int ControlRescan = 1;
static constexpr int ControlPagePrev = 2;
static constexpr int ControlPageNext = 3;
static constexpr int ControlTrackPrev = 4;
static constexpr int ControlPlayPause = 5;
static constexpr int ControlStop = 6;
static constexpr int ControlTrackNext = 7;
static constexpr int ControlSeek = 8;
static constexpr int ControlVolumeBar = 9;
static constexpr int ControlShuffle = 10;
static constexpr int ControlLoop = 11;
static constexpr int ControlSourcePrev = 12;
static constexpr int ControlSourceNext = 13;
static constexpr int ControlSearch = 14;
static constexpr int ControlClearSearch = 15;
static constexpr int ControlSort = 16;
static constexpr int ControlMute = 17;
static constexpr int ControlAllSource = 18;
static constexpr int ControlSourceCycle = 19;
static constexpr int ControlListArea = 20;
static constexpr int ControlLyrics = 21;
static constexpr int ControlDownload = 22;
static constexpr int ControlRadio = 23;
static constexpr int ControlSourceBase = 40;
static constexpr int ControlRowBase = 100;
static constexpr int ControlRowMenuBase = 5000;   // "..." button of row N
static constexpr int ControlMenuDismiss = 6999;
static constexpr int ControlMenuItemBase = 7000;  // popup menu slot N

enum MenuAction {
    MaFav = 1, MaChoose, MaArtist, MaRemoveFromList, MaOpen, MaSaveLive,
    MaRename, MaDelete, MaAddTo, MaNewPlaylist, MaMore, MaDownload,
    MaDeleteDownload, MaPlayNext, MaAddQueue, MaViewQueue, MaRemoveQueue, MaCopyList
};

static long long monotonicMs() {
    TimeSpec ts{};
    clock_gettime(1, &ts);   // CLOCK_MONOTONIC
    return static_cast<long long>(ts.tv_sec) * 1000LL +
           static_cast<long long>(ts.tv_nsec / 1000000L);
}

static constexpr int CoverSize = 112;
// YouTube streams can take 25+ seconds to prepare on some phones.
static constexpr long long LoadTimeoutMs = 90000;

static u32 hashText(const char* text) {
    u32 hash = 2166136261u;
    if (text) for (usize i = 0; text[i]; ++i) {
        hash ^= static_cast<u8>(text[i]);
        hash *= 16777619u;
    }
    return hash;
}

static bool fileExists(const char* path) {
    if (!path || !*path) return false;
    const int fd = open(path, 0 /* O_RDONLY */);
    if (fd < 0) return false;
    close(fd);
    return true;
}

static float minFloat(float a, float b) { return a < b ? a : b; }
static float maxFloat(float a, float b) { return a > b ? a : b; }
static float clampFloat(float value, float low, float high) {
    if (high < low) return low;
    return maxFloat(low, minFloat(value, high));
}

static char lowerAscii(char value) {
    return value >= 'A' && value <= 'Z'
        ? static_cast<char>(value - 'A' + 'a') : value;
}

static int compareIgnoreCase(const char* left, const char* right) {
    if (!left) left = "";
    if (!right) right = "";
    usize i = 0;
    while (left[i] && right[i]) {
        const unsigned char a = static_cast<unsigned char>(lowerAscii(left[i]));
        const unsigned char b = static_cast<unsigned char>(lowerAscii(right[i]));
        if (a < b) return -1;
        if (a > b) return 1;
        ++i;
    }
    if (left[i]) return 1;
    if (right[i]) return -1;
    return 0;
}

static bool containsIgnoreCase(const char* text, const char* query) {
    if (!query || !*query) return true;
    if (!text || !*text) return false;
    const usize queryLength = strlen(query);
    const usize textLength = strlen(text);
    if (queryLength > textLength) return false;
    for (usize start = 0; start + queryLength <= textLength; ++start) {
        bool same = true;
        for (usize i = 0; i < queryLength; ++i) {
            if (lowerAscii(text[start + i]) != lowerAscii(query[i])) {
                same = false;
                break;
            }
        }
        if (same) return true;
    }
    return false;
}

class ScopedUiBusy {
public:
    ScopedUiBusy(volatile int* flag, bool wait) : mFlag(flag) {
        if (!mFlag) return;
        if (wait) {
            while (__atomic_exchange_n(mFlag, 1, __ATOMIC_ACQUIRE) != 0) {
                const TimeSpec delay{0, 500000L};
                nanosleep(&delay, nullptr);
            }
            mLocked = true;
        } else {
            int expected = 0;
            mLocked = __atomic_compare_exchange_n(
                mFlag, &expected, 1, false, __ATOMIC_ACQUIRE,
                __ATOMIC_RELAXED);
        }
    }
    ~ScopedUiBusy() {
        if (mLocked) __atomic_store_n(mFlag, 0, __ATOMIC_RELEASE);
    }
    bool locked() const { return mLocked; }
private:
    volatile int* mFlag{};
    bool mLocked{};
};

static void setConfigEntry(leviabi::ConfigEntry& entry, const char* key,
                           const char* displayName, leviabi::ConfigType type,
                           const char* defaultValue, const char* minValue = "",
                           const char* maxValue = "") {
    memset(&entry, 0, sizeof(entry));
    leviabi::setShortString(entry.key, key);
    leviabi::setShortString(entry.displayName, displayName);
    entry.type = type;
    leviabi::setShortString(entry.defaultValue, defaultValue);
    leviabi::setShortString(entry.minValue, minValue);
    leviabi::setShortString(entry.maxValue, maxValue);
}

bool NativeMusicUi::initialize(leviabi::Api* api, ConfigManager* config,
                               MusicLibrary* library,
                               AndroidMediaPlayer* player,
                               MediaMetadata* metadata,
                               VanillaUiAssets* assets) {
    mApi = api;
    mConfig = config;
    mLibrary = library;
    mPlayer = player;
    mMetadata = metadata;
    mAssets = assets;
    if (!mApi || !mConfig || !mLibrary || !mPlayer || !mMetadata ||
        !mAssets || !mAssets->ready()) return false;

    memset(&mModule, 0, sizeof(mModule));
    leviabi::initializeEmptyCallbacks(mModule);
    leviabi::setShortString(mModule.moduleId, ModuleId);
    leviabi::setShortString(mModule.displayName,
                            "LeviTunes");
    leviabi::setShortString(mModule.description, "Local music library");
    if (leviabi::ownerModId()[0]) leviabi::fillOwnerModId(mModule.modId);
    levi_log(LOG_INFO_VALUE, LogTag, "registering module id=%s modId=%s",
             ModuleId, leviabi::ownerModId());
    mModule.defaultEnabled = false;
    initializeSettingsEntries();
    if (mSettingCount <= 0 || mSettingCount > 16) return false;
    mModule.configs.begin = mSettings;
    mModule.configs.end = mSettings + mSettingCount;
    mModule.configs.capacityEnd = mSettings + mSettingCount;
    if (!leviabi::callbacksAreEmpty(mModule)) {
        levi_log(LOG_ERROR_VALUE, LogTag,
                            "Mod Menu callback ABI validation failed");
        return false;
    }
    mRegistered = mApi->registerModule(&mModule);
    levi_log(LOG_INFO_VALUE, LogTag, "registerModule returned %d",
             mRegistered ? 1 : 0);
    if (!mRegistered) return false;

    refreshViewport();
    bool detectedDark = true;
    if (jni::querySystemDarkMode(detectedDark))
        mSystemDarkMode = detectedDark;
    mVolumeBeforeMute = mConfig->config().volumePercent > 0
        ? mConfig->config().volumePercent : 80;
    restorePanelUiState();
    worldlyrics::configure(mApi, mConfig->modRoot());
    if (worldlyrics::consumeCrashMarker() && mConfig->config().lyricsStyle == 2) {
        // The game stopped while World lyrics was starting: turn it off.
        mConfig->setLyricsStyle(0);
        toast("World lyrics was turned off after a crash");
    }
    if (mConfig->config().lyricsStyle == 2) worldlyrics::request(true);
    mInitMs = monotonicMs();
    mLaunchToggleSeen = false;
    mStore.load(mConfig->modRoot());
    snprintf(mDownloadsDir, sizeof(mDownloadsDir), "%s/downloads", mConfig->modRoot());
    snprintf(mThumbsDir, sizeof(mThumbsDir), "%s/thumbs", mConfig->modRoot());
    mkdir(mDownloadsDir, 0755);
    mkdir(mThumbsDir, 0755);
    mLibrary->setDownloadsDir(mDownloadsDir);
    {
        // Show "What's new" once after an update.
        char seenPath[560]{};
        snprintf(seenPath, sizeof(seenPath), "%s/seen_version.txt", mConfig->modRoot());
        char seen[24]{};
        const int fd = open(seenPath, 0 /* O_RDONLY */);
        if (fd >= 0) {
            const long got = read(fd, seen, sizeof(seen) - 1);
            close(fd);
            if (got < 0) seen[0] = 0;
        }
        mChangelogPending = strcmp(seen, ytclient::ModVersion) != 0;
    }
    requestRescan();
    gNativeMusicUi = this;
    mApi->input->registerTouchCallback(&NativeMusicUi::touchThunk);
    if (mApi->input->registerKeyEventCallback)
        mApi->input->registerKeyEventCallback(&NativeMusicUi::keyThunk);
    if (mApi->input->registerTextInputCallback)
        mApi->input->registerTextInputCallback(&NativeMusicUi::textThunk);
    setOpenInternal(false);
    startAnimationThread();
    return true;
}

void NativeMusicUi::initializeSettingsEntries() {
    char volume[8]{};
    char opacity[8]{};
    char uiScale[8]{};
    char limit[8]{};
    char uiMode[4]{};
    char lyricsStyle[4]{};
    snprintf(lyricsStyle, sizeof(lyricsStyle), "%d", mConfig->config().lyricsStyle);
    snprintf(volume, sizeof(volume), "%d", mConfig->config().volumePercent);
    snprintf(opacity, sizeof(opacity), "%d",
             mConfig->config().uiOpacityPercent);
    snprintf(uiScale, sizeof(uiScale), "%d",
             mConfig->config().uiScalePercent);
    snprintf(limit, sizeof(limit), "%d", mConfig->config().maxTracks);
    snprintf(uiMode, sizeof(uiMode), "%d", mConfig->config().uiMode);
    mSettingCount = 0;
    setConfigEntry(mSettings[mSettingCount++], "volume_percent", "Volume",
                   leviabi::ConfigType::SliderInt, volume, "0", "100");
    setConfigEntry(mSettings[mSettingCount++], "ui_opacity_percent",
                   "UI Opacity", leviabi::ConfigType::SliderInt,
                   opacity, "20", "100");
    setConfigEntry(mSettings[mSettingCount++], "ui_scale_percent",
                   "UI Scale", leviabi::ConfigType::SliderInt,
                   uiScale, "40", "150");
    setConfigEntry(mSettings[mSettingCount++], "auto_resolution_scale",
                   "Auto Resolution Scale", leviabi::ConfigType::Toggle,
                   mConfig->config().autoResolutionScale ? "true" : "false");
    setConfigEntry(mSettings[mSettingCount++], "ui_mode", "UI Mode",
                   leviabi::ConfigType::Radio, uiMode,
                   "System,Dark,Light");
    setConfigEntry(mSettings[mSettingCount++], "max_tracks",
                   "Library Limit", leviabi::ConfigType::SliderInt,
                   limit, "1", "1024");
    setConfigEntry(mSettings[mSettingCount++], "show_floating_button",
                   "Show Floating Button", leviabi::ConfigType::Toggle,
                   mConfig->config().showFloatingButton ? "true" : "false");
    setConfigEntry(mSettings[mSettingCount++], "show_lyrics_overlay",
                   "Show Lyrics On Screen", leviabi::ConfigType::Toggle,
                   mConfig->config().showLyricsOverlay ? "true" : "false");
    setConfigEntry(mSettings[mSettingCount++], "lyrics_style",
                   "Lyrics Style", leviabi::ConfigType::Radio, lyricsStyle,
                   "Normal,3D,World");
    char worldMode[4]{};
    char worldColor[16]{};
    snprintf(worldMode, sizeof(worldMode), "%d", mConfig->config().worldColorMode);
    snprintf(worldColor, sizeof(worldColor), "#%06X",
             mConfig->config().worldColorRgb & 0xFFFFFFu);
    setConfigEntry(mSettings[mSettingCount++], "world_color_mode",
                   "World Lyrics Color", leviabi::ConfigType::Radio, worldMode,
                   "Mint,Rainbow,Custom");
    setConfigEntry(mSettings[mSettingCount++], "world_color",
                   "World Custom Color", leviabi::ConfigType::Color, worldColor);
    char uiStyle[4]{};
    snprintf(uiStyle, sizeof(uiStyle), "%d", mConfig->config().uiStyle);
    setConfigEntry(mSettings[mSettingCount++], "ui_style",
                   "UI Style", leviabi::ConfigType::Radio, uiStyle,
                   // The Mod Menu keeps only the first 22 characters of this list.
                   "Classic,Glass,Blur");
    char panelSize[4]{};
    snprintf(panelSize, sizeof(panelSize), "%d", mConfig->config().panelSize);
    setConfigEntry(mSettings[mSettingCount++], "panel_size",
                   "Panel size", leviabi::ConfigType::Radio, panelSize,
                   "Compact,Large");
    setConfigEntry(mSettings[mSettingCount++], "stop_playback",
                   "Stop Playback", leviabi::ConfigType::Button, "");
    setConfigEntry(mSettings[mSettingCount++], "import_songs",
                   "Import Songs (Google Files)",
                   leviabi::ConfigType::Button, "");
    setConfigEntry(mSettings[mSettingCount++], "world_glow",
                   "World Lyrics Glow", leviabi::ConfigType::Toggle,
                   mConfig->config().worldGlow ? "true" : "false");
}

void NativeMusicUi::shutdown() {
    worldlyrics::shutdown();
    __atomic_store_n(&mScanAbort, 1, __ATOMIC_RELEASE);
    if (mScanThreadStarted) {
        pthread_join(mScanThread, nullptr);
        mScanThreadStarted = false;
    }
    if (mScanStaging) {
        free(mScanStaging);
        mScanStaging = nullptr;
    }
    mInitialScanApplied = false;
    stopAnimationThread();
    if (mOnlineThreadStarted) {
        pthread_join(mOnlineThread, nullptr);
        mOnlineThreadStarted = false;
    }
    ScopedUiBusy guard(&mUiBusy, true);
    savePanelUiState();
    setSearchActive(false);
    mOpen = 0;
    mPanelShown = 0;
    mVisible = 0;
    mBtnPointerId = -1;
    mBtnPressed = false;
    mBtnMoved = false;
    mCapturedPointerMask = 0;
    mDragging = false;
    mDragPointerId = -1;
    mPressedControl = 0;
    if (mApi && mRegistered) {
        mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands, 0);
        mApi->unregisterModule(ModuleId, strlen(ModuleId));
    }
    mRegistered = false;
    if (gNativeMusicUi == this) gNativeMusicUi = nullptr;
}

bool NativeMusicUi::touchThunk(int action, int pointerId, float x, float y) {
    NativeMusicUi* self = gNativeMusicUi;
    if (!self || __atomic_load_n(&self->mOpen, __ATOMIC_ACQUIRE) == 0)
        return false;
    // The floating button sits on top of everything, so it sees touches first.
    if (self->handleButtonTouch(action, pointerId, x, y)) return true;
    if (self->handleLyricsTouch(action, pointerId, x, y)) return true;
    if (__atomic_load_n(&self->mDexOn, __ATOMIC_ACQUIRE) != 0) return false;   // Android views take the panel touches
    if (__atomic_load_n(&self->mPanelShown, __ATOMIC_ACQUIRE) == 0 ||
        __atomic_load_n(&self->mVisible, __ATOMIC_ACQUIRE) == 0) return false;

    const u32 pointerBit = 1u << (static_cast<u32>(pointerId) & 31u);
    const u32 capturedBefore = __atomic_load_n(
        &self->mCapturedPointerMask, __ATOMIC_ACQUIRE);
    const bool pointerCaptured = (capturedBefore & pointerBit) != 0;
    const bool inside = x >= self->mPanelX && y >= self->mPanelY &&
                        x <= self->mPanelX + self->mPanelW &&
                        y <= self->mPanelY + self->mPanelH;
    const leviabi::TouchEvent event{action, pointerId, x, y};
    const bool handled = self->onTouch(event);

    if ((action == 0 || action == 5) && (inside || handled)) {
        __atomic_fetch_or(&self->mCapturedPointerMask, pointerBit,
                          __ATOMIC_ACQ_REL);
    }
    const bool consume = inside || pointerCaptured || handled;
    if (action == 3) {
        __atomic_store_n(&self->mCapturedPointerMask, 0u,
                         __ATOMIC_RELEASE);
    } else if ((action == 1 || action == 6) && pointerCaptured) {
        __atomic_fetch_and(&self->mCapturedPointerMask, ~pointerBit,
                           __ATOMIC_ACQ_REL);
    }
    return consume;
}

bool NativeMusicUi::keyThunk(int keyCode, unsigned int unicodeChar,
                             bool isKeyDown) {
    NativeMusicUi* self = gNativeMusicUi;
    if (!self || __atomic_load_n(&self->mOpen, __ATOMIC_ACQUIRE) == 0 ||
        __atomic_load_n(&self->mPanelShown, __ATOMIC_ACQUIRE) == 0)
        return false;
    return self->onKey(keyCode, unicodeChar, isKeyDown);
}

bool NativeMusicUi::textThunk(const char* text, usize size) {
    NativeMusicUi* self = gNativeMusicUi;
    if (!self || __atomic_load_n(&self->mOpen, __ATOMIC_ACQUIRE) == 0 ||
        __atomic_load_n(&self->mPanelShown, __ATOMIC_ACQUIRE) == 0)
        return false;
    return self->onText(text, size);
}

void* NativeMusicUi::animationThreadThunk(void* pointer) {
    auto* self = static_cast<NativeMusicUi*>(pointer);
    if (!self) return nullptr;
    while (__atomic_load_n(&self->mAnimationStop, __ATOMIC_ACQUIRE) == 0) {
        ++self->mAnimationFrame;
        if (self->mSwitchCooldownFrames > 0) --self->mSwitchCooldownFrames;

        if (++self->mLifecyclePollFrames >= 5) {
            self->mLifecyclePollFrames = 0;
            const bool minecraftAlive = jni::isMinecraftActivityAlive();
            if (minecraftAlive) {
                self->mMinecraftActivitySeen = true;
                self->mMinecraftExitHandled = false;
            } else if (self->mMinecraftActivitySeen &&
                       !self->mMinecraftExitHandled) {
                self->mMinecraftExitHandled = true;
                self->mPlayer->stop();
                self->mPlaybackWasRunning = false;
                self->mCompletionHandled = false;
                self->mCompletionIdleFrames = 0;
                self->mLastPlaybackPositionMs = 0;
                self->mLastPlaybackDurationMs = 0;
                __atomic_store_n(&self->mOpen, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&self->mVisible, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&self->mCapturedPointerMask, 0u,
                                 __ATOMIC_RELEASE);
                if (self->mApi && self->mRegistered) {
                    self->mApi->submitDrawCommands(ModuleId,
                                                   strlen(ModuleId),
                                                   self->mCommands, 0);
                }
                levi_log(LOG_INFO_VALUE, LogTag,
                                    "MinecraftActivity closed; playback stopped immediately");
            }
        }

        if (++self->mConfigPollFrames >= 10) {
            self->mConfigPollFrames = 0;
            ScopedUiBusy guard(&self->mUiBusy, false);
            if (guard.locked() && self->mConfig->pollForExternalChange()) {
                const LeviTunesConfig& config = self->mConfig->config();
                self->mPlayer->setVolume(config.volumePercent / 100.0f);
                // Looping is handled by the native playlist state machine.
                // Keeping Android MediaPlayer looping disabled guarantees that
                // completion is observable on every vendor implementation.
                self->mPlayer->setLooping(false);
                self->rescanLibraryPreservingState();
                self->mPanelPositionValid = false;
                self->mBtnPositionValid = false;
                self->mLyrPositionValid = false;
                if (__atomic_load_n(&self->mOpen,
                                    __ATOMIC_ACQUIRE) != 0)
                    self->renderUnlocked();
                levi_log(LOG_INFO_VALUE, LogTag,
                                    "config.json changed on disk; music directories hot reloaded");
            }
        }

        if (__atomic_load_n(&self->mScanFinished, __ATOMIC_ACQUIRE) != 0) {
            ScopedUiBusy guard(&self->mUiBusy, false);
            if (guard.locked()) self->finishScan();
        }
        if (++self->mPickerPollFrames >= 20) {
            self->mPickerPollFrames = 0;
            if (filepicker::isReady() && filepicker::takeFinished()) {
                const filepicker::Status result = filepicker::poll();
                levi_log(LOG_INFO_VALUE, LogTag,
                         "import finished: %d of %d imported, %d failed",
                         result.total - result.failed, result.total,
                         result.failed);
                ScopedUiBusy guard(&self->mUiBusy, true);
                self->requestRescan();
            }
        }

        if (++self->mThemePollFrames >= 20) {
            self->mThemePollFrames = 0;
            if (self->mConfig->config().uiMode == 0) {
                bool detectedDark = self->mSystemDarkMode;
                if (jni::querySystemDarkMode(detectedDark) &&
                    detectedDark != self->mSystemDarkMode) {
                    self->mSystemDarkMode = detectedDark;
                    if (__atomic_load_n(&self->mOpen,
                                        __ATOMIC_ACQUIRE) != 0) {
                        ScopedUiBusy guard(&self->mUiBusy, false);
                        if (guard.locked()) self->renderUnlocked();
                    }
                }
            }
        }

        // Playback completion must be monitored even while the player window is
        // hidden. Previously this block ran only while the UI was open, so next,
        // Loop All and Loop One silently stopped working after the Mod Menu panel
        // was closed.
        {
            ScopedUiBusy guard(&self->mUiBusy, false);
            if (guard.locked()) {
                self->tickPlaybackUnlocked();
                self->pollOnlineUnlocked();
                if (self->mConfig->config().lyricsStyle == 2 &&
                    worldlyrics::takeUnavailable())
                    self->toast("World lyrics is not available for this Minecraft version");
                if (__atomic_load_n(&self->mOpen, __ATOMIC_ACQUIRE) != 0 &&
                    __atomic_load_n(&self->mPanelShown,
                                    __ATOMIC_ACQUIRE) == 0 &&
                    (self->mConfig->config().showFloatingButton ||
                     self->lyricsWanted() || self->mToastDrawn ||
                     (self->mToast[0] && monotonicMs() < self->mToastUntilMs))) {
                    // The Android-view button must work where the game draws no
                    // frames for us (the start menu), so its taps are read here.
                    if (self->mDexOn) self->syncDexButton();
                    // Panel hidden: only the button's "playing" dot and the
                    // overlay's current lyric line can change.
                    int btnSig = (self->mSnapshot.playing ? 1 : 0) |
                                 (self->mSnapshot.paused ? 2 : 0) |
                                 (self->mSnapshot.hasMedia ? 4 : 0);
                    if (self->mToast[0] && monotonicMs() < self->mToastUntilMs)
                        btnSig |= 1 << 20;
                    if (self->lyricsWanted())
                        btnSig |= (self->mLyricsState << 3) |
                                  ((self->currentLyricIndex() + 1) << 6);
                    if (self->lyricsWanted() && self->lyricsAnimating())
                        btnSig |= static_cast<int>((monotonicMs() / 40) & 0xFF) << 23;
                    if (btnSig != self->mLastBtnSig) {
                        self->mLastBtnSig = btnSig;
                        self->renderUnlocked();
                    }
                } else if (__atomic_load_n(&self->mOpen,
                                           __ATOMIC_ACQUIRE) != 0) {
                    // Redraw only when something visible can have changed.
                    bool redraw = false;
                    if (self->mFilterDirty) {
                        self->rebuildVisibleIndex();
                        redraw = true;
                    }
                    const int sig = (self->mSnapshot.playing ? 1 : 0) |
                                    (self->mSnapshot.paused ? 2 : 0) |
                                    (self->mSnapshot.hasMedia ? 4 : 0) |
                                    ((self->mSnapshot.positionMs / 1000) << 3) |
                                    ((self->lyricsWanted() && self->lyricsAnimating())
                                         ? static_cast<int>((monotonicMs() / 40) & 0x7F) << 24
                                         : 0);
                    if (sig != self->mLastUiSig) {
                        self->mLastUiSig = sig;
                        redraw = true;
                    }
                    if (self->mSnapshot.playing &&
                        (self->mAnimationFrame % 3) == 0) redraw = true;
                    if (self->mSearchActive &&
                        (self->mAnimationFrame % 8) == 0) redraw = true;
                    if (self->mDexOn && (self->mAnimationFrame % 2) == 0) redraw = true;
                    if (redraw) self->renderUnlocked();
                }
            }
        }
        // Sleep in ~16 ms slices so list momentum scrolling stays smooth
        // while the rest of the loop keeps its original ~50 ms cadence.
        const TimeSpec sliceDelay{0, 16000000L};
        for (int slice = 0; slice < 3; ++slice) {
            nanosleep(&sliceDelay, nullptr);
            if (self->mFlingVel != 0.0f) {
                ScopedUiBusy guard(&self->mUiBusy, false);
                if (guard.locked()) self->stepFling();
            }
        }
    }
    return nullptr;
}

void NativeMusicUi::startAnimationThread() {
    if (mAnimationStarted) return;
    __atomic_store_n(&mAnimationStop, 0, __ATOMIC_RELEASE);
    if (pthread_create(&mAnimationThread, nullptr,
                       &NativeMusicUi::animationThreadThunk, this) == 0)
        mAnimationStarted = true;
}

void NativeMusicUi::stopAnimationThread() {
    if (!mAnimationStarted) return;
    __atomic_store_n(&mAnimationStop, 1, __ATOMIC_RELEASE);
    pthread_join(mAnimationThread, nullptr);
    mAnimationStarted = false;
    mAnimationThread = 0;
}

void NativeMusicUi::handleModuleToggle(bool enabled) {
    levi_log(LOG_INFO_VALUE, LogTag, "module toggle -> %d: begin",
             enabled ? 1 : 0);
    // The launcher re-enables the module it remembered when the game starts.
    // That first enable (shortly after start) keeps the panel closed so it does
    // not cover the screen; the floating button opens it. A later enable from
    // the Mod Menu shows the panel as usual. Without the floating button there
    // would be no way to open it, so the panel is shown in that case.
    const bool atLaunch = enabled && !mLaunchToggleSeen &&
                          monotonicMs() - mInitMs < 60000;
    if (enabled) mLaunchToggleSeen = true;
    setOpenInternal(enabled,
                    !(atLaunch && mConfig && mConfig->config().showFloatingButton));
    levi_log(LOG_INFO_VALUE, LogTag, "module toggle -> %d: done",
             enabled ? 1 : 0);
}

void NativeMusicUi::forceDisabledDefault() {
    levi_log(LOG_INFO_VALUE, LogTag, "forceDisabledDefault: begin");
    setOpenInternal(false);
    if (mApi && mRegistered && mApi->setModuleEnabled) {
        levi_log(LOG_INFO_VALUE, LogTag, "forceDisabledDefault: setModuleEnabled(false)");
        mApi->setModuleEnabled(ModuleId, strlen(ModuleId), false);
    }
    levi_log(LOG_INFO_VALUE, LogTag, "forceDisabledDefault: done");
}

void NativeMusicUi::refreshViewport() {
    int width = 0;
    int height = 0;
    if (jni::queryDisplaySize(width, height) && width >= 320 && height >= 240) {
        mViewportWidth = width;
        mViewportHeight = height;
    } else {
        mViewportWidth = mConfig->config().uiWidth;
        mViewportHeight = mConfig->config().uiHeight;
        if (mViewportWidth < 320) mViewportWidth = 1280;
        if (mViewportHeight < 240) mViewportHeight = 720;
    }
}

void NativeMusicUi::restorePanelUiState() {
    if (!mConfig || !mLibrary) return;
    const LeviTunesConfig& config = mConfig->config();
    mSortMode = config.uiSortMode;
    mPage = config.uiPage < 0 ? 0 : config.uiPage;
    mScrollPx = static_cast<float>(mPage) * RowPitch;
    mSourceOffset = config.uiSourceOffset;
    mActiveTab = 0;
    if (config.uiActivePlaylist[0]) {
        for (int i = 0; i < mLibrary->sourceCount(); ++i) {
            const MusicSource* source = mLibrary->source(i);
            if (source && strcmp(source->path, config.uiActivePlaylist) == 0) {
                mActiveTab = i + 1;
                break;
            }
        }
    }
    ensureSourceVisible();
    mPanelPositionValid = false;
}

void NativeMusicUi::savePanelUiState() {
    if (!mConfig) return;
    char activePlaylist[512]{};
    if (mLibrary && mActiveTab > 0) {
        const MusicSource* source = mLibrary->source(mActiveTab - 1);
        if (source) copyString(activePlaylist, sizeof(activePlaylist),
                               source->path);
    }
    const LeviTunesConfig& previous = mConfig->config();
    const int x = mPanelPositionValid
        ? (mPanelX > 0.0f ? static_cast<int>(mPanelX + 0.5f) : 0)
        : previous.uiPanelX;
    const int y = mPanelPositionValid
        ? (mPanelY > 0.0f ? static_cast<int>(mPanelY + 0.5f) : 0)
        : previous.uiPanelY;
    const bool positionSaved = mPanelPositionValid
        ? true : previous.uiPanelPositionSaved;
    mConfig->savePanelUiState(x, y, positionSaved,
                              activePlaylist, mSortMode, mPage,
                              mSourceOffset);
}

void NativeMusicUi::setOpenInternal(bool open, bool showPanel) {
    ScopedUiBusy guard(&mUiBusy, true);
    const bool wasOpen = mOpen != 0;
    mOpen = open ? 1 : 0;
    // Enabling the module in the Mod Menu shows the panel (as before); the
    // floating button can then hide/show it without touching the Mod Menu.
    mPanelShown = (open && showPanel) ? 1 : 0;
    mBtnPointerId = -1;
    mBtnPressed = false;
    mBtnMoved = false;
    mLastBtnSig = -1;
    if (!open) {
        if (worldlyrics::state() != worldlyrics::Idle) worldlyrics::publish("", false);
        if (wasOpen || mPanelPositionValid) savePanelUiState();
        if (mDexOn) uidex::update("{\"bn\":0}");   // hide the Android-view button
        mVisible = 0;
        setSearchActive(false);
    }
    mDragging = false;
    mDragPointerId = -1;
    mPressedControl = 0;
    if (open) {
        refreshViewport();
        mPlayer->snapshot(mSnapshot);
        mPlaybackWasRunning = mSnapshot.playing;
        mCompletionHandled = false;
        mCompletionIdleFrames = 0;
        mLastPlaybackPositionMs = mSnapshot.positionMs;
        mLastPlaybackDurationMs = mSnapshot.durationMs;
        markFilterDirty();
        refreshUnlocked();
        renderUnlocked();
    } else if (mApi && mRegistered) {
        mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands, 0);
    }
}

bool NativeMusicUi::hit(float px, float py, float x, float y,
                        float w, float h) const {
    return px >= x && py >= y && px <= x + w && py <= y + h;
}

// Tells the helper where the panel is so it can blur the game picture behind it.
// Sends only when something changed (about 4 times a second at most while dragging).
void NativeMusicUi::syncGlass(bool visible, float x, float y, float w, float h,
                              float radius) {
    if (!mProtoShown || !ytclient::isReady()) return;
    const int cur[4] = {static_cast<int>(x + 0.5f), static_cast<int>(y + 0.5f),
                        static_cast<int>(w + 0.5f), static_cast<int>(h + 0.5f)};
    const bool same = cur[0] == mGlassSent[0] && cur[1] == mGlassSent[1] &&
                      cur[2] == mGlassSent[2] && cur[3] == mGlassSent[3];
    if (visible == mGlassVisible && (!visible || same)) return;
    ytclient::glassRect(x, y, w, h, radius, mViewportWidth, mViewportHeight, visible);
    mGlassVisible = visible;
    if (visible) {
        for (int i = 0; i < 4; ++i) mGlassSent[i] = cur[i];
    }
}

void NativeMusicUi::calculateLayout(float& x, float& y, float& w, float& h,
                                    float& scale) {
    const float screenW = static_cast<float>(mViewportWidth);
    const float screenH = static_cast<float>(mViewportHeight);
    const float manualScale = clampFloat(
        mConfig->config().uiScalePercent / 100.0f, 0.40f, 1.50f);
    const bool large = mDexOn && mConfig->config().panelSize == 1;
    const float baseW = large ? LargePanelWidth : BasePanelWidth;
    const float baseH = large ? LargePanelHeight : BasePanelHeight;
    if (mConfig->config().autoResolutionScale) {
        float fitScale = minFloat((screenW - 8.0f) / baseW,
                                  (screenH - 8.0f) / baseH);
        fitScale = clampFloat(fitScale, 0.30f, 1.50f);
        scale = minFloat(manualScale, fitScale);
    } else {
        scale = manualScale;
    }
    scale = clampFloat(scale, 0.30f, 1.50f);
    w = baseW * scale;
    h = baseH * scale;
    if (!mPanelPositionValid) {
        if (mConfig->config().uiPanelPositionSaved) {
            mPanelX = static_cast<float>(mConfig->config().uiPanelX);
            mPanelY = static_cast<float>(mConfig->config().uiPanelY);
        } else {
            mPanelX = maxFloat(0.0f, (screenW - w) * 0.5f);
            mPanelY = maxFloat(0.0f, (screenH - h) * 0.5f);
        }
        mPanelPositionValid = true;
    }
    mPanelX = clampFloat(mPanelX, 0.0f,
                         maxFloat(0.0f, screenW - w));
    mPanelY = clampFloat(mPanelY, 0.0f,
                         maxFloat(0.0f, screenH - h));
    mPanelW = w;
    mPanelH = h;
    x = mPanelX;
    y = mPanelY;
}

int NativeMusicUi::currentSourceFilter() const {
    return mActiveTab <= 0 ? -1 : mActiveTab - 1;
}

bool NativeMusicUi::trackMatches(int globalIndex) const {
    const MusicTrack* track = mLibrary ? mLibrary->track(globalIndex) : nullptr;
    if (!track) return false;
    const int source = currentSourceFilter();
    if (source >= 0 && track->sourceIndex != source) return false;
    if (!mSearchText[0]) return true;
    return containsIgnoreCase(track->title, mSearchText) ||
           containsIgnoreCase(track->artist, mSearchText) ||
           containsIgnoreCase(track->name, mSearchText) ||
           containsIgnoreCase(track->path, mSearchText) ||
           containsIgnoreCase(track->format, mSearchText);
}

int NativeMusicUi::compareTracks(int leftGlobal, int rightGlobal) const {
    const MusicTrack* left = mLibrary ? mLibrary->track(leftGlobal) : nullptr;
    const MusicTrack* right = mLibrary ? mLibrary->track(rightGlobal) : nullptr;
    if (!left || !right) return left ? -1 : (right ? 1 : 0);
    if (mSortMode == 2) {
        int artist = compareIgnoreCase(left->artist, right->artist);
        if (artist != 0) return artist;
    }
    const char* leftTitle = left->title[0] ? left->title : left->name;
    const char* rightTitle = right->title[0] ? right->title : right->name;
    return compareIgnoreCase(leftTitle, rightTitle);
}

void NativeMusicUi::markFilterDirty() { mFilterDirty = true; }

void NativeMusicUi::rebuildVisibleIndex() {
    mVisibleCount = 0;
    if (!mLibrary) {
        mFilterDirty = false;
        return;
    }
    for (int global = 0; global < mLibrary->count(); ++global) {
        if (!trackMatches(global)) continue;
        int insert = mVisibleCount;
        if (mSortMode != 0) {
            while (insert > 0 &&
                   compareTracks(global, mVisibleIndices[insert - 1]) < 0) {
                mVisibleIndices[insert] = mVisibleIndices[insert - 1];
                --insert;
            }
        }
        mVisibleIndices[insert] = global;
        ++mVisibleCount;
    }
    clampScroll();
    mFilterDirty = false;
}

int NativeMusicUi::visibleTrackCount() const { return mVisibleCount; }

int NativeMusicUi::selectedGlobalIndex() const {
    if (!mLibrary || !mConfig || !mConfig->config().selectedAudio[0])
        return -1;
    for (int i = 0; i < mLibrary->count(); ++i) {
        const MusicTrack* track = mLibrary->track(i);
        if (track &&
            strcmp(track->path, mConfig->config().selectedAudio) == 0)
            return i;
    }
    return -1;
}

int NativeMusicUi::globalIndexForRow(int row) const {
    const int visible = row;   // absolute row in the filtered list
    return visible >= 0 && visible < mVisibleCount
        ? mVisibleIndices[visible] : -1;
}

int NativeMusicUi::visibleIndexOfGlobal(int globalIndex) const {
    if (globalIndex < 0) return -1;
    for (int i = 0; i < mVisibleCount; ++i)
        if (mVisibleIndices[i] == globalIndex) return i;
    return -1;
}

void NativeMusicUi::ensureSourceVisible() {
    const int total = mLibrary ? mLibrary->sourceCount() + 1 : 1;
    if (mActiveTab < 0) mActiveTab = 0;
    if (mActiveTab >= total) mActiveTab = total - 1;
    const int activeSource = mActiveTab - 1;
    if (activeSource >= 0) {
        if (activeSource < mSourceOffset) mSourceOffset = activeSource;
        if (activeSource >= mSourceOffset + VisibleSources)
            mSourceOffset = activeSource - VisibleSources + 1;
    }
    const int sourceCount = total - 1;
    const int maxOffset = sourceCount > VisibleSources
        ? sourceCount - VisibleSources : 0;
    if (mSourceOffset > maxOffset) mSourceOffset = maxOffset;
    if (mSourceOffset < 0) mSourceOffset = 0;
}


// Player-strip control centres (panel base units) and radii.
static constexpr float ControlCenterX[5] = {318.0f, 360.0f, 412.0f, 464.0f, 506.0f};
static constexpr float ControlRadius[5] = {15.0f, 16.0f, 21.0f, 16.0f, 15.0f};
static constexpr float ControlCenterY = PlayerY + 27.0f;

int NativeMusicUi::classifyControl(float x, float y, float panelX,
                                   float panelY, float panelW, float panelH,
                                   float scale) const {
    (void)panelW;
    if (mMenuOpen) {
        // The popup menu is modal: anything else just closes it.
        float mx{}, my{}, mw{}, mh{};
        menuGeometry(panelX, panelY, panelH, scale, mx, my, mw, mh);
        const float top = my + (4.0f + (mMenuMode == 1 ? 22.0f : 0.0f)) * scale;
        for (int i = 0; i < mMenuCount; ++i)
            if (hit(x, y, mx, top + i * 34.0f * scale, mw, 34.0f * scale))
                return ControlMenuItemBase + i;
        return ControlMenuDismiss;
    }
    const float rowY = panelY + SearchRowY * scale;
    const float rowH = SearchRowH * scale;
    const float searchX = panelX + 14.0f * scale;
    const float searchW = 258.0f * scale;
    if (mSearchText[0] &&
        hit(x, y, searchX + searchW - 40.0f * scale, rowY,
            40.0f * scale, rowH))
        return ControlClearSearch;
    if (hit(x, y, searchX, rowY, searchW, rowH)) return ControlSearch;
    if (hit(x, y, panelX + 280.0f * scale, rowY, 140.0f * scale, rowH))
        return ControlSourceCycle;
    if (hit(x, y, panelX + 428.0f * scale, rowY, 118.0f * scale, rowH))
        return ControlSort;

    const float listX = panelX + ListX * scale;
    const float listY = panelY + ListY * scale;
    const float listW = ListW * scale;
    const float listH = ListH * scale;
    if (hit(x, y, listX, listY, listW, listH)) {
        if (mShowLyrics) return ControlListArea;
        const float rel = (y - listY) / scale + mScrollPx;
        const int index = static_cast<int>(rel / RowPitch);
        const float within = rel - static_cast<float>(index) * RowPitch;
        if (rel >= 0.0f && index >= 0 && index < listCount() &&
            within <= RowHeight &&
            x <= listX + (ListW - ScrollBarGutter) * scale) {
            if (index < 4800 &&
                x >= listX + (ListW - ScrollBarGutter - 44.0f) * scale)
                return ControlRowMenuBase + index;
            return ControlRowBase + index;
        }
        return ControlListArea;
    }

    // "SAVE" of the song that is streaming right now.
    if (mSnapshot.hasMedia && strncmp(mSnapshot.path, "yt:", 3) == 0 &&
        ytclient::hasMediaSupport() &&
        hit(x, y, panelX + (PlayerX + 240.0f) * scale,
            panelY + (PlayerY + 4.0f) * scale, 48.0f * scale, 24.0f * scale))
        return ControlDownload;

    // Small "RADIO" switch above the shuffle button (auto radio on/off).
    if (hit(x, y, panelX + (ControlCenterX[0] - 20.0f) * scale,
            panelY + (PlayerY - 3.0f) * scale, 70.0f * scale, 12.0f * scale))
        return ControlRadio;

    // Song title / artwork area of the player strip opens the lyrics view.
    if (hit(x, y, panelX + (PlayerX + 2.0f) * scale,
            panelY + (PlayerY + 2.0f) * scale,
            286.0f * scale, 48.0f * scale)) return ControlLyrics;

    static const int ids[5] = {ControlShuffle, ControlTrackPrev,
                               ControlPlayPause, ControlTrackNext,
                               ControlLoop};
    for (int i = 0; i < 5; ++i) {
        const float r = ControlRadius[i] + 5.0f;
        if (hit(x, y, panelX + (ControlCenterX[i] - r) * scale,
                panelY + (ControlCenterY - r) * scale,
                r * 2.0f * scale, r * 2.0f * scale)) return ids[i];
    }

    const float barY = panelY + (PlayerY + 62.0f) * scale;
    if (hit(x, y, panelX + (SeekX - 8.0f) * scale, barY - 12.0f * scale,
            (SeekW + 16.0f) * scale, 26.0f * scale)) return ControlSeek;
    if (hit(x, y, panelX + 362.0f * scale, barY - 12.0f * scale,
            28.0f * scale, 26.0f * scale)) return ControlMute;
    if (hit(x, y, panelX + (VolX - 6.0f) * scale, barY - 12.0f * scale,
            (VolW + 12.0f) * scale, 26.0f * scale)) return ControlVolumeBar;
    return 0;
}

void NativeMusicUi::seekFromPointer(float x, float panelX, float panelY,
                                    float scale) {
    (void)panelY;
    if (!mPlayer || !mPlayer->hasMedia()) return;
    const float begin = panelX + SeekX * scale;
    const float width = SeekW * scale;
    const float fraction = clampFloat((x - begin) / width, 0.0f, 1.0f);
    const int duration = mPlayer->durationMs();
    if (duration > 0)
        mPlayer->seekToMs(static_cast<int>(duration * fraction));
}

void NativeMusicUi::volumeFromPointer(float x, float panelX, float panelY,
                                      float scale) {
    (void)panelY;
    const float begin = panelX + VolX * scale;
    const float width = VolW * scale;
    const float fraction = clampFloat((x - begin) / width, 0.0f, 1.0f);
    const int percent = static_cast<int>(fraction * 100.0f + 0.5f);
    if (percent > 0) mVolumeBeforeMute = percent;
    mConfig->setVolumePercent(percent);
    mPlayer->setVolume(fraction);
}

float NativeMusicUi::maxScroll() const {
    const float content = static_cast<float>(listCount()) * RowPitch;
    return maxFloat(0.0f, content - ListH);
}

void NativeMusicUi::clampScroll() {
    if (listCount() <= 0) return;   // keep the restored position until a scan lands
    mScrollPx = clampFloat(mScrollPx, 0.0f, maxScroll());
    syncPageFromScroll();
}

void NativeMusicUi::syncPageFromScroll() {
    mPage = static_cast<int>(mScrollPx / RowPitch + 0.5f);
    if (mPage < 0) mPage = 0;
}

void NativeMusicUi::scrollToVisibleIndex(int visibleIndex) {
    if (visibleIndex < 0) return;
    const float top = static_cast<float>(visibleIndex) * RowPitch;
    if (top < mScrollPx) mScrollPx = top;
    else if (top + RowHeight > mScrollPx + ListH)
        mScrollPx = top + RowHeight - ListH;
    mFlingVel = 0.0f;
    clampScroll();
}

void NativeMusicUi::stepFling() {
    if (mFlingVel == 0.0f || !mOpen) {
        mFlingVel = 0.0f;
        return;
    }
    mScrollPx += mFlingVel;
    const float limit = maxScroll();
    if (mScrollPx <= 0.0f) { mScrollPx = 0.0f; mFlingVel = 0.0f; }
    else if (mScrollPx >= limit) { mScrollPx = limit; mFlingVel = 0.0f; }
    mFlingVel *= 0.93f;
    if (mFlingVel > -0.35f && mFlingVel < 0.35f) mFlingVel = 0.0f;
    if (mFlingVel == 0.0f) syncPageFromScroll();
    renderUnlocked();
}

void NativeMusicUi::addRaised(float x, float y, float w, float h,
                              float radius, float scale, u32 face,
                              u32 darkEdge, u32 lightEdge) {
    if (mGlass) {
        // Glass: soft shadow below, bright rim, translucent face, gloss band.
        addRect(x + 3.0f * scale, y + h - 1.0f * scale, w - 6.0f * scale,
                3.5f * scale, 0x30000000u, 2.0f * scale);
        addRect(x, y, w, h, 0x46FFFFFFu, radius);
        const float rim = 1.2f * scale;
        addRect(x + rim, y + rim, w - rim * 2.0f, h - rim * 2.0f, face,
                maxFloat(radius - rim, 1.0f));
        const float gh = minFloat(h * 0.42f, 18.0f * scale);
        addRect(x + radius * 0.6f + rim, y + rim + 0.5f * scale,
                w - radius * 1.2f - rim * 2.0f, gh, 0x18FFFFFFu,
                minFloat(gh * 0.5f, radius));
        return;
    }
    addRect(x + 2.0f * scale, y + 3.0f * scale, w, h, darkEdge, radius);
    addRect(x - 1.5f * scale, y - 1.5f * scale, w, h, lightEdge, radius);
    addRect(x, y, w, h, face, radius);
}

void NativeMusicUi::addInset(float x, float y, float w, float h,
                             float radius, float scale, u32 face,
                             u32 darkEdge, u32 lightEdge) {
    addRect(x, y, w, h, face, radius);
    const float inner = maxFloat(radius * 0.8f, 2.0f * scale);
    addRect(x + inner, y + 1.0f * scale, w - inner * 2.0f, 1.6f * scale,
            darkEdge, 0.8f * scale);
    addRect(x + inner, y + h - 2.0f * scale, w - inner * 2.0f, 1.0f * scale,
            lightEdge, 0.5f * scale);
}

int NativeMusicUi::randomVisibleIndex(int count, int current) {
    if (count <= 1) return count > 0 ? 0 : -1;
    mShuffleSeed = mShuffleSeed * 1664525u + 1013904223u +
                   static_cast<u32>(mSnapshot.positionMs + current * 97);
    int candidate = static_cast<int>(mShuffleSeed %
                                     static_cast<u32>(count));
    if (candidate == current) candidate = (candidate + 1) % count;
    return candidate;
}

void NativeMusicUi::selectTrackInternal(int globalIndex, bool autoplay,
                                        bool renderAfter,
                                        int playbackSourceFilter) {
    MusicTrack* track = mLibrary ? mLibrary->trackMutable(globalIndex) : nullptr;
    if (!track) return;
    if (mSwitchCooldownFrames > 0 && autoplay &&
        mPlayer->hasMedia() &&
        strcmp(mPlayer->currentPath(), track->path) == 0) return;

    mSwitchCooldownFrames = 2;
    mConfig->saveSelected(track->path);
    mMetadata->ensure(*track);
    if (autoplay) {
        if (playbackSourceFilter == -999)
            playbackSourceFilter = currentSourceFilter();
        if (playbackSourceFilter >= mLibrary->sourceCount())
            playbackSourceFilter = -1;
        mPlaybackSourceFilter = playbackSourceFilter;
        mPlaybackSourcePath[0] = 0;
        if (mPlaybackSourceFilter >= 0) {
            const MusicSource* playbackSource =
                mLibrary->source(mPlaybackSourceFilter);
            if (playbackSource)
                copyString(mPlaybackSourcePath, sizeof(mPlaybackSourcePath),
                           playbackSource->path);
        }
        // Native completion handling implements Off / Loop All / Loop One.
        // Android MediaPlayer looping is deliberately disabled because several
        // vendor implementations do not report a reliable looping/completion
        // state after rapid track replacement.
        mPlayer->setLooping(false);
        const bool started = startPlayback(track->path);
        mPlaybackWasRunning = started;
        mCompletionHandled = !started;
        mCompletionIdleFrames = 0;
        mLastPlaybackPositionMs = 0;
        mLastPlaybackDurationMs = 0;
        mPlayer->snapshot(mSnapshot);
        if (started) {
            mLastPlaybackPositionMs = mSnapshot.positionMs;
            mLastPlaybackDurationMs = mSnapshot.durationMs;
        }
    }
    const int visible = visibleIndexOfGlobal(globalIndex);
    if (visible >= 0) scrollToVisibleIndex(visible);
    if (renderAfter) renderUnlocked();
}

bool NativeMusicUi::startPlayback(const char* path) {
    ++mStartSerial;
    return mPlayer->play(path);
}

bool NativeMusicUi::queuePush(const OnlineItem& item, bool front) {
    if (!item.id[0] || mQueueCount >= QueueCap) return false;
    if (front) {
        for (int i = mQueueCount; i > 0; --i) mQueue[i] = mQueue[i - 1];
        mQueue[0] = item;
    } else {
        mQueue[mQueueCount] = item;
    }
    ++mQueueCount;
    return true;
}

void NativeMusicUi::queueRemove(int index) {
    if (index < 0 || index >= mQueueCount) return;
    for (int i = index; i + 1 < mQueueCount; ++i) mQueue[i] = mQueue[i + 1];
    --mQueueCount;
}

bool NativeMusicUi::queuePopAndStart() {
    while (mQueueCount > 0) {
        OnlineItem item = mQueue[0];
        queueRemove(0);
        const unsigned before = mStartSerial;
        if (startListItem(item) && (mStartSerial != before || item.kind == OiLocal))
            return true;
    }
    return false;
}

void NativeMusicUi::openQueueView() {
    saveBackState();
    mOnlineView = ViewList;
    mListSource = -3;   // the play queue
    copyString(mListTitle, sizeof(mListTitle), "Up next");
    mOnlineCount = 0;
    for (int i = 0; i < mQueueCount && mOnlineCount < ytclient::MaxResults; ++i)
        mOnlineItems[mOnlineCount++] = mQueue[i];
    mOnlineSearchState = ytclient::Done;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    setOnlineStatus(mQueueCount ? "" : "The queue is empty");
}

void NativeMusicUi::refreshQueueView() {
    if (!(mOnlineView == ViewList && mListSource == -3)) return;
    mOnlineCount = 0;
    for (int i = 0; i < mQueueCount && mOnlineCount < ytclient::MaxResults; ++i)
        mOnlineItems[mOnlineCount++] = mQueue[i];
    setOnlineStatus(mQueueCount ? "" : "The queue is empty");
    clampScroll();
}

bool NativeMusicUi::isImportLink(const char* text) const {
    if (!text) return false;
    return strstr(text, "open.spotify.com/") || strstr(text, "spotify.link/") ||
           strstr(text, "music.apple.com/");
}

void NativeMusicUi::startImport(const char* link) {
    if (mImportActive) {
        setOnlineStatus("An import is already running...");
        return;
    }
    if (!ytclient::hasImportSupport()) {
        setOnlineStatus("Helper files are outdated: reinstall the .levipack");
        toast("Helper files are outdated: reinstall the .levipack");
        return;
    }
    if (!ytclient::importStart(link)) {
        setOnlineStatus("Could not start the import");
        return;
    }
    mImportActive = true;
    mImportShown = -1;
    setOnlineStatus("Importing: reading the playlist page...");
}

void NativeMusicUi::pollImport() {
    if (!mImportActive) return;
    const int st = ytclient::importState();
    char info[240]{};
    char* f[4] = {info, nullptr, nullptr, nullptr};
    if (ytclient::importInfo(info, sizeof(info))) {
        int n = 1;
        for (char* p = info; *p && n < 4; ++p)
            if (*p == '\t') { *p = 0; f[n++] = p + 1; }
    }
    auto num = [](const char* s) {
        int v = 0;
        for (; s && *s >= '0' && *s <= '9'; ++s) v = v * 10 + (*s - '0');
        return v;
    };
    const int done = num(f[0]);
    const int total = num(f[1]);
    const char* name = f[2] ? f[2] : "";
    const char* note = f[3] ? f[3] : "";
    char text[112]{};
    if (st == ytclient::Busy) {
        if (total > 0 && done != mImportShown) {
            mImportShown = done;
            snprintf(text, sizeof(text), "Importing \"%s\": %d / %d songs matched...", name, done, total);
            setOnlineStatus(text);
        }
        return;
    }
    mImportActive = false;
    if (st != ytclient::Done) {
        snprintf(text, sizeof(text), "Import failed: %s", note[0] ? note : "unknown error");
        setOnlineStatus(text);
        toast("Import failed");
        return;
    }
    const int index = mStore.create(name[0] ? name : "Imported playlist", "");
    if (index < 0) {
        setOnlineStatus("Playlist limit reached: delete a playlist first");
        toast("Playlist limit reached");
        return;
    }
    const int count = ytclient::importCount();
    int added = 0;
    for (int i = 0; i < count; ++i) {
        char line[560]{};
        if (!ytclient::importItem(i, line, sizeof(line))) continue;
        char* g[5] = {line, nullptr, nullptr, nullptr, nullptr};
        int found = 1;
        for (char* p = line; *p && found < 5; ++p)
            if (*p == '\t') { *p = 0; g[found++] = p + 1; }
        if (found < 2 || !g[0][0]) continue;
        OnlineItem item{};
        item.kind = OiSong;
        copyString(item.id, sizeof(item.id), g[0]);
        copyString(item.title, sizeof(item.title), g[1]);
        if (found > 2) copyString(item.artist, sizeof(item.artist), g[2]);
        item.seconds = found > 3 ? num(g[3]) : 0;
        if (mStore.add(index, toStoreItem(item)) == 1) ++added;
    }
    const int missed = ytclient::importMissedCount();
    openStoredList(index);
    char names[80]{};
    int used = 0;
    for (int i = 0; i < missed && i < 3; ++i) {
        char line[96]{};
        if (!ytclient::importMissedItem(i, line, sizeof(line))) continue;
        used += snprintf(names + used, sizeof(names) - used, "%s%s", used ? "; " : "", line);
        if (used >= static_cast<int>(sizeof(names)) - 24) break;
    }
    if (missed > 0)
        snprintf(text, sizeof(text), "Imported %d. Not found (%d): %s%s", added, missed, names,
                 missed > 3 ? "..." : "");
    else
        snprintf(text, sizeof(text), "Imported all %d songs", added);
    setOnlineStatus(text);
    snprintf(text, sizeof(text), "Imported \"%s\": %d songs", name, added);
    toast(text);
}

void NativeMusicUi::copyListToPlaylist() {
    const int index = mStore.create(mListTitle[0] ? mListTitle : "Copied playlist", "");
    if (index < 0) { toast("Playlist limit reached"); return; }
    int added = 0;
    for (int i = 0; i < mOnlineCount; ++i) {
        const OnlineItem& it = mOnlineItems[i];
        if (it.kind != OiSong && it.kind != OiLocal) continue;
        if (mStore.add(index, toStoreItem(it)) == 1) ++added;
    }
    char msg[72]{};
    snprintf(msg, sizeof(msg), "Copied %d songs to \"%s\"", added, mStore.at(index)->name);
    toast(msg);
}

bool NativeMusicUi::requestRadio() {
    if (mRadioPending) return true;
    if (!ytclient::hasRadioSupport()) return false;
    if (mOnlinePlay.kind != OiSong || strlen(mOnlinePlay.id) != 11) return false;
    if (!ytclient::radioStart(mOnlinePlay.id)) return false;
    copyString(mRadioRecent[mRadioRecentPos], sizeof(mRadioRecent[0]), mOnlinePlay.id);
    mRadioRecentPos = (mRadioRecentPos + 1) % 32;
    mRadioPending = true;
    mRadioSerial = mStartSerial;
    mRadioStartMs = monotonicMs();
    setOnlineStatus("Auto radio: finding similar songs...");
    return true;
}

void NativeMusicUi::pollRadio() {
    if (!mRadioPending) return;
    const int st = ytclient::radioState();
    const bool timedOut = monotonicMs() - mRadioStartMs > 30000;
    if (st == ytclient::Busy && !timedOut) return;
    mRadioPending = false;
    if (mStartSerial != mRadioSerial) return;   // the user picked something else
    if (st != ytclient::Done) {
        setOnlineStatus(timedOut ? "Auto radio: took too long" : "Auto radio: nothing found");
        return;
    }
    const int n = ytclient::radioCount();
    for (int i = 0; i < n && mQueueCount < QueueCap; ++i) {
        char line[560]{};
        if (!ytclient::radioItem(i, line, sizeof(line))) continue;
        char* f[5] = {line, nullptr, nullptr, nullptr, nullptr};
        int found = 1;
        for (char* p = line; *p && found < 5; ++p)
            if (*p == '\t') { *p = 0; f[found++] = p + 1; }
        if (found < 2 || strlen(f[0]) != 11) continue;
        bool dup = false;
        for (int r = 0; r < 32 && !dup; ++r)
            if (strcmp(mRadioRecent[r], f[0]) == 0) dup = true;
        for (int q = 0; q < mQueueCount && !dup; ++q)
            if (strcmp(mQueue[q].id, f[0]) == 0) dup = true;
        if (dup) continue;
        OnlineItem item{};
        item.kind = OiSong;
        copyString(item.id, sizeof(item.id), f[0]);
        copyString(item.title, sizeof(item.title), f[1]);
        if (found > 2) copyString(item.artist, sizeof(item.artist), f[2]);
        if (found > 3 && f[3]) {
            int sec = 0;
            for (const char* d = f[3]; *d >= '0' && *d <= '9'; ++d) sec = sec * 10 + (*d - '0');
            item.seconds = sec;
        }
        if (found > 4 && f[4]) copyString(item.thumb, sizeof(item.thumb), f[4]);
        if (queuePush(item, false)) {
            copyString(mRadioRecent[mRadioRecentPos], sizeof(mRadioRecent[0]), item.id);
            mRadioRecentPos = (mRadioRecentPos + 1) % 32;
        }
    }
    if (mQueueCount > 0) {
        mRadioMode = true;
        setOnlineStatus("");
        queuePopAndStart();
    } else {
        setOnlineStatus("Auto radio: nothing new found");
    }
}

void NativeMusicUi::advanceTrack(int direction, bool fromCompletion) {
    const bool yt = mSnapshot.hasMedia && strncmp(mSnapshot.path, "yt:", 3) == 0;
    const bool loopOne = fromCompletion && mConfig->config().loopMode == 2;
    if (direction > 0 && !loopOne) {
        if (mQueueCount > 0 && queuePopAndStart()) return;
        if (yt && mRadioMode && mConfig->config().autoRadio && requestRadio()) return;
    }
    const unsigned before = mStartSerial;
    advanceCore(direction, fromCompletion);
    if (fromCompletion && direction > 0 && yt && !loopOne &&
        mStartSerial == before && mConfig->config().autoRadio &&
        !mOnlinePendingActive)
        requestRadio();
}

void NativeMusicUi::advanceCore(int direction, bool fromCompletion) {
    if (mSnapshot.hasMedia && strncmp(mSnapshot.path, "yt:", 3) == 0) {
        advanceOnline(direction, fromCompletion);
        return;
    }
    if (mListContext && mSnapshot.hasMedia) {
        // A local song started from a playlist: next/previous follow the list.
        if (listIndexOfPath(mSnapshot.path) >= 0 || !fromCompletion) {
            advanceOnline(direction, fromCompletion);
            return;
        }
        if (fromCompletion) return;   // the list was replaced: just stop
    }
    int sourceFilter = -1;
    if (mSnapshot.hasMedia) {
        sourceFilter = mPlaybackSourceFilter;
        if (sourceFilter >= 0 && mPlaybackSourcePath[0]) {
            const int remapped = mLibrary->sourceIndexForPath(mPlaybackSourcePath);
            if (remapped >= 0) {
                sourceFilter = remapped;
                mPlaybackSourceFilter = remapped;
            }
        }
    } else {
        sourceFilter = currentSourceFilter();
    }
    if (sourceFilter >= mLibrary->sourceCount()) sourceFilter = -1;

    const int count = mLibrary ? mLibrary->filteredCount(sourceFilter) : 0;
    if (count <= 0) return;

    // Resolve the actually playing file rather than the UI selection. This keeps
    // completion/loop behavior stable after searches, tab changes, config hot
    // reloads, and source-index remaps.
    int currentGlobal = -1;
    if (mSnapshot.path[0])
        currentGlobal = mLibrary->globalIndexForPath(mSnapshot.path);
    if (currentGlobal < 0) currentGlobal = selectedGlobalIndex();
    int current = mLibrary->filteredIndexOfGlobal(sourceFilter, currentGlobal);

    // Loop One always reopens the exact playing file. If the library was rescanned
    // while it was playing, fall back to the current path so the loop still works.
    if (fromCompletion && mConfig->config().loopMode == 2) {
        if (currentGlobal >= 0) {
            selectTrackInternal(currentGlobal, true, false, sourceFilter);
        } else if (mSnapshot.path[0]) {
            const bool started = startPlayback(mSnapshot.path);
            mPlaybackWasRunning = started;
            mCompletionHandled = !started;
            mCompletionIdleFrames = 0;
            mLastPlaybackPositionMs = 0;
            mLastPlaybackDurationMs = 0;
        }
        return;
    }

    int next = 0;
    if (mConfig->config().shuffleEnabled) {
        next = randomVisibleIndex(count, current < 0 ? 0 : current);
    } else if (current < 0) {
        next = direction < 0 ? count - 1 : 0;
    } else {
        next = current + direction;
        if (next < 0) next = count - 1;
        if (next >= count) {
            // At playlist end, Loop All wraps. Loop Off stops.
            if (fromCompletion && mConfig->config().loopMode == 0) return;
            next = 0;
        }
    }

    if (fromCompletion && count == 1 &&
        mConfig->config().loopMode == 0) return;

    const int nextGlobal = mLibrary->filteredGlobalIndex(sourceFilter, next);
    if (nextGlobal >= 0)
        selectTrackInternal(nextGlobal, true, false, sourceFilter);
}

void NativeMusicUi::setSearchActive(bool active) {
    mSearchActive = active;
    if (!mApi || !mApi->input) return;
    if (active) {
        if (mApi->input->showKeyboard) mApi->input->showKeyboard();
    } else {
        if (mApi->input->hideKeyboard) mApi->input->hideKeyboard();
    }
}

void NativeMusicUi::clearSearch() {
    mSearchText[0] = 0;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    markFilterDirty();
    rebuildVisibleIndex();
}

void NativeMusicUi::eraseLastSearchGlyph() {
    usize length = strlen(mSearchText);
    if (length == 0) return;
    --length;
    while (length > 0 &&
           (static_cast<u8>(mSearchText[length]) & 0xC0u) == 0x80u)
        --length;
    mSearchText[length] = 0;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    markFilterDirty();
    rebuildVisibleIndex();
}

void NativeMusicUi::appendSearchText(const char* text, usize size) {
    if (!text || size == 0) return;
    usize at = strlen(mSearchText);
    for (usize i = 0; i < size && at + 1 < sizeof(mSearchText); ++i) {
        const unsigned char value = static_cast<unsigned char>(text[i]);
        if (value == '\r' || value == '\n' || value == '\t') continue;
        if (value < 0x20u && value != ' ') continue;
        mSearchText[at++] = static_cast<char>(value);
    }
    mSearchText[at] = 0;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    markFilterDirty();
    rebuildVisibleIndex();
}

bool NativeMusicUi::onKey(int keyCode, unsigned int, bool isKeyDown) {
    if (!mSearchActive) return false;
    if (!isKeyDown) return true;
    ScopedUiBusy guard(&mUiBusy, true);
    if (keyCode == 67) {
        eraseLastSearchGlyph();
    } else if (keyCode == 66) {
        if (mOnline && mOnlineView != ViewPlaylists) submitOnlineSearch();
        setSearchActive(false);
    } else if (keyCode == 4 || keyCode == 111) {
        setSearchActive(false);
    }
    renderUnlocked();
    return true;
}

bool NativeMusicUi::onText(const char* text, usize size) {
    if (!mSearchActive) return false;
    ScopedUiBusy guard(&mUiBusy, true);
    appendSearchText(text, size);
    renderUnlocked();
    return true;
}

void NativeMusicUi::activateControl(int control) {
    if (control == ControlMenuDismiss) {
        closeMenu();
        renderUnlocked();
        return;
    }
    if (control >= ControlMenuItemBase && control < ControlMenuItemBase + 8) {
        activateMenu(control - ControlMenuItemBase);
        return;
    }
    if (control >= ControlRowMenuBase && control < ControlMenuDismiss) {
        openMenuForRow(control - ControlRowMenuBase);
        renderUnlocked();
        return;
    }
    // Browsing/searching always leaves the lyrics view.
    if (control == ControlSearch || control == ControlClearSearch ||
        control == ControlSourceCycle || control == ControlAllSource ||
        control == ControlSort || control == ControlRescan)
        mShowLyrics = false;
    if (control == ControlDownload) {
        OnlineItem now = mOnlinePlay;
        if (now.kind == OiSong && now.id[0]) queueDownload(now);
        renderUnlocked();
        return;
    }
    if (control != ControlListArea && mShowChangelog) {
        // Any other control closes the changelog before doing its job.
        mShowChangelog = false;
        mShowLyrics = false;
    }
    if (control == ControlLyrics) {
        mShowLyrics = !mShowLyrics;
        if (mShowLyrics) updateLyricsFetch();
        savePanelUiState();
        renderUnlocked();
        return;
    }
    if (control == ControlRescan) {
        refreshUnlocked();
        return;
    }
    if (control == ControlTrackPrev) {
        advanceTrack(-1, false);
    } else if (control == ControlTrackNext) {
        advanceTrack(1, false);
    } else if (control == ControlRadio) {
        const bool now = !mConfig->config().autoRadio;
        mConfig->setAutoRadio(now);
        toast(now ? "Auto radio on: similar songs play after the queue"
                  : "Auto radio off");
    } else if (control == ControlShuffle) {
        mConfig->setShuffleEnabled(!mConfig->config().shuffleEnabled);
    } else if (control == ControlLoop) {
        mConfig->setLoopMode((mConfig->config().loopMode + 1) % 3);
        mPlayer->setLooping(false);
    } else if (control == ControlPlayPause &&
               mSnapshot.hasMedia && strncmp(mSnapshot.path, "yt:", 3) == 0) {
        if (mPlayer->isPlaying()) mPlayer->pause();
        else if (mPlayer->paused()) mPlayer->resume();
        else if (mOnlinePlay.id[0]) startOnlineItem(mOnlinePlay);
    } else if (control == ControlPlayPause && mOnline) {
        for (int i = 0; i < mOnlineCount; ++i) {
            if (mOnlineItems[i].kind == OiSong || mOnlineItems[i].kind == OiLocal) {
                startListItem(mOnlineItems[i]);
                break;
            }
        }
    } else if (control == ControlPlayPause) {
        int selected = selectedGlobalIndex();
        if (visibleIndexOfGlobal(selected) < 0 && mVisibleCount > 0)
            selected = mVisibleIndices[0];
        const MusicTrack* track = mLibrary->track(selected);
        if (track) {
            if (mPlayer->hasMedia() &&
                strcmp(mPlayer->currentPath(), track->path) == 0) {
                if (mPlayer->isPlaying()) mPlayer->pause();
                else if (mPlayer->paused()) mPlayer->resume();
                else selectTrackInternal(selected, true, false,
                                         currentSourceFilter());
            } else {
                selectTrackInternal(selected, true, false,
                                    currentSourceFilter());
            }
        } else if (mVisibleCount > 0) {
            selectTrackInternal(mVisibleIndices[0], true, false,
                                currentSourceFilter());
        }
    } else if (control == ControlStop) {
        mPlayer->stop();
        mPlaybackWasRunning = false;
        mCompletionHandled = false;
        mCompletionIdleFrames = 0;
        mLastPlaybackPositionMs = 0;
        mLastPlaybackDurationMs = 0;
    } else if (control == ControlSearch) {
        setSearchActive(true);
    } else if (control == ControlClearSearch) {
        clearSearch();
        setSearchActive(true);
    } else if (control == ControlSort && mOnline) {
        if (mOnlineView == ViewList) leaveList();
        else if (mOnlineView == ViewPlaylists) createPlaylistFromSearch();
        else submitOnlineSearch();
    } else if (control == ControlSort) {
        mSortMode = (mSortMode + 1) % 3;
        mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
        markFilterDirty();
        rebuildVisibleIndex();
    } else if (control == ControlMute) {
        const int current = mConfig->config().volumePercent;
        if (current > 0) {
            mVolumeBeforeMute = current;
            mConfig->setVolumePercent(0);
            mPlayer->setVolume(0.0f);
        } else {
            const int restored = mVolumeBeforeMute > 0
                ? mVolumeBeforeMute : 80;
            mConfig->setVolumePercent(restored);
            mPlayer->setVolume(restored / 100.0f);
        }
    } else if (control == ControlSourceCycle || control == ControlAllSource) {
        // The source chip cycles: All music -> folder 1 -> ... -> last folder
        // -> YT Songs -> YT Albums -> YT Lists -> Playlists -> All music.
        const int total = mLibrary ? mLibrary->sourceCount() + 1 : 1;
        if (control == ControlAllSource) {
            mOnline = false;
            mActiveTab = 0;
        } else if (mOnline) {
            if (mOnlineView == ViewPlaylists) {
                mOnline = false;
                mActiveTab = 0;
            } else {
                mOnlineView = ViewSearch;
                mListSource = -1;
                mOnlineCount = 0;
                mOnlineSearchState = ytclient::Idle;
                setOnlineStatus("");
                if (mOnlineFilter < 2) ++mOnlineFilter;
                else showPlaylistsView();
            }
        } else if (mActiveTab >= total - 1) {
            mOnline = true;       // keep mActiveTab on the last folder
            mOnlineView = ViewSearch;
            mOnlineFilter = 0;
            mListSource = -1;
            mOnlineCount = 0;
            mOnlineSearchState = ytclient::Idle;
            setOnlineStatus("");
            ensureOnlineReady();
        } else {
            mActiveTab = mActiveTab + 1;
        }
        mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
        markFilterDirty();
        rebuildVisibleIndex();
        ensureSourceVisible();
    } else if (control >= ControlRowBase) {
        const int visible = control - ControlRowBase;
        if (mOnline) {
            if (visible >= 0 && visible < mOnlineCount)
                activateOnlineRow(visible);
        } else if (visible >= 0 && visible < mVisibleCount) {
            mListContext = false;
            selectTrackInternal(mVisibleIndices[visible],
                                true, false, currentSourceFilter());
        }
    }
    // Navigation/panel state is auto-saved alongside config changes. Seek and
    // volume drags use their dedicated setters and avoid extra disk writes.
    savePanelUiState();
    renderUnlocked();
}

bool NativeMusicUi::onTouch(const leviabi::TouchEvent& event) {
    ScopedUiBusy guard(&mUiBusy, true);
    if (!mOpen || !mPanelShown) return false;
    float panelX{}, panelY{}, panelW{}, panelH{}, scale{};
    calculateLayout(panelX, panelY, panelW, panelH, scale);
    const bool inside = hit(event.x, event.y, panelX, panelY,
                            panelW, panelH);

    if (event.action == 0 || event.action == 5) {
        if (!inside) return false;
        mFlingVel = 0.0f;   // a touch stops momentum scrolling
        mPressedControl = classifyControl(event.x, event.y, panelX,
                                          panelY, panelW, panelH, scale);
        if ((mPressedControl >= ControlRowBase &&
             mPressedControl < ControlMenuDismiss) ||
            mPressedControl == ControlListArea) {
            // Possible tap or scroll: decide once the finger moves.
            mScrollTouching = true;
            mScrolling = false;
            mScrollPointerId = event.pointerId;
            if (mShowChangelog && mPressedControl == ControlListArea) {
                mShowChangelog = false;
                mShowLyrics = false;
                mScrollTouching = false;
                mPressedControl = 0;
                renderUnlocked();
                return true;
            }
            mTouchStartY = event.y;
            mLastTouchY = event.y;
            mLastTouchMs = monotonicMs();
            mScrollVelPerMs = 0.0f;
            mScrollStartPx = mScrollPx;
            if (mPressedControl == ControlListArea) mPressedControl = 0;
            renderUnlocked();
            return true;
        }
        if (mPressedControl != 0) {
            renderUnlocked();
            return true;
        }
        const bool dragRegion = event.y <= panelY + HeaderH * scale;
        if (dragRegion) {
            mDragging = true;
            mDragPointerId = event.pointerId;
            mDragOffsetX = event.x - panelX;
            mDragOffsetY = event.y - panelY;
        }
        return true;
    }

    if (event.action == 2) {
        if (mDragging && event.pointerId == mDragPointerId) {
            mPanelX = event.x - mDragOffsetX;
            mPanelY = event.y - mDragOffsetY;
            calculateLayout(panelX, panelY, panelW, panelH, scale);
            renderUnlocked();
            return true;
        }
        if (mScrollTouching && event.pointerId == mScrollPointerId) {
            const float dy = event.y - mTouchStartY;
            if (!mScrolling && (dy > 10.0f * scale || dy < -10.0f * scale)) {
                mScrolling = true;
                mPressedControl = 0;   // it is a scroll, not a tap
            }
            if (mScrolling) {
                const long long now = monotonicMs();
                const float dt = static_cast<float>(now - mLastTouchMs);
                if (dt >= 1.0f) {
                    const float instant =
                        -(event.y - mLastTouchY) / scale / dt;
                    mScrollVelPerMs = 0.7f * mScrollVelPerMs +
                                      0.3f * instant;
                    mLastTouchMs = now;
                    mLastTouchY = event.y;
                }
                mScrollPx = clampFloat(mScrollStartPx - dy / scale,
                                       0.0f, maxScroll());
                renderUnlocked();
            }
            return true;
        }
        if (mPressedControl == ControlSeek) {
            seekFromPointer(event.x, panelX, panelY, scale);
            renderUnlocked();
            return true;
        }
        if (mPressedControl == ControlVolumeBar) {
            volumeFromPointer(event.x, panelX, panelY, scale);
            renderUnlocked();
            return true;
        }
        return inside || mPressedControl != 0;
    }

    if (event.action == 1 || event.action == 6) {
        if (mDragging && event.pointerId == mDragPointerId) {
            mDragging = false;
            mDragPointerId = -1;
            savePanelUiState();
            renderUnlocked();
            return true;
        }
        if (mScrollTouching && event.pointerId == mScrollPointerId) {
            mScrollTouching = false;
            mScrollPointerId = -1;
            if (mScrolling) {
                mScrolling = false;
                mPressedControl = 0;
                const long long idle = monotonicMs() - mLastTouchMs;
                float fling = idle > 90 ? 0.0f : mScrollVelPerMs * 16.0f;
                if (fling > 60.0f) fling = 60.0f;
                if (fling < -60.0f) fling = -60.0f;
                mFlingVel = (fling > -2.0f && fling < 2.0f) ? 0.0f : fling;
                syncPageFromScroll();
                if (mFlingVel == 0.0f) savePanelUiState();
                renderUnlocked();
                return true;
            }
        }
        const int pressed = mPressedControl;
        const int released = classifyControl(event.x, event.y, panelX,
                                             panelY, panelW, panelH, scale);
        mPressedControl = 0;
        if (pressed == ControlSeek) {
            seekFromPointer(event.x, panelX, panelY, scale);
            renderUnlocked();
            return true;
        }
        if (pressed == ControlVolumeBar) {
            volumeFromPointer(event.x, panelX, panelY, scale);
            renderUnlocked();
            return true;
        }
        if (pressed != 0 && pressed == released) {
            activateControl(pressed);
            return true;
        }
        renderUnlocked();
        return inside || pressed != 0;
    }

    if (event.action == 3) {
        mDragging = false;
        mDragPointerId = -1;
        mPressedControl = 0;
        mScrollTouching = false;
        mScrolling = false;
        mScrollPointerId = -1;
        savePanelUiState();
        renderUnlocked();
        return true;
    }
    return inside;
}

void NativeMusicUi::applyScannedLibrary() {
    char activeSourcePath[512]{};
    char playbackSourcePath[512]{};
    if (mActiveTab > 0) {
        const MusicSource* source = mLibrary->source(mActiveTab - 1);
        if (source) copyString(activeSourcePath, sizeof(activeSourcePath),
                               source->path);
    }
    if (mPlaybackSourceFilter >= 0) {
        const MusicSource* source = mLibrary->source(mPlaybackSourceFilter);
        if (source) copyString(playbackSourcePath,
                               sizeof(playbackSourcePath), source->path);
    }

    // The very first scan finishes after the saved panel state was loaded, so
    // restore the remembered playlist tab from the config instead.
    if (!mInitialScanApplied) {
        mInitialScanApplied = true;
        copyString(activeSourcePath, sizeof(activeSourcePath),
                   mConfig->config().uiActivePlaylist);
    }

    *mLibrary = *mScanStaging;

    mActiveTab = 0;
    if (activeSourcePath[0]) {
        for (int i = 0; i < mLibrary->sourceCount(); ++i) {
            const MusicSource* source = mLibrary->source(i);
            if (source && strcmp(source->path, activeSourcePath) == 0) {
                mActiveTab = i + 1;
                break;
            }
        }
    }

    if (mPlaybackSourceFilter >= 0) {
        mPlaybackSourceFilter = -1;
        if (playbackSourcePath[0]) {
            for (int i = 0; i < mLibrary->sourceCount(); ++i) {
                const MusicSource* source = mLibrary->source(i);
                if (source && strcmp(source->path,
                                     playbackSourcePath) == 0) {
                    mPlaybackSourceFilter = i;
                    break;
                }
            }
        }
        if (mPlaybackSourceFilter < 0) {
            const int selected = selectedGlobalIndex();
            const MusicTrack* track = mLibrary->track(selected);
            if (track) mPlaybackSourceFilter = track->sourceIndex;
        }
    }

    ensureSourceVisible();
    markFilterDirty();
    rebuildVisibleIndex();
    clampScroll();
}

void NativeMusicUi::rescanLibraryPreservingState() {
    requestRescan();
}

void NativeMusicUi::requestRescan() {
    if (mScanRunning) {
        mScanQueued = 1;   // run once more when the current scan ends
        return;
    }
    if (!mScanStaging) {
        mScanStaging = static_cast<MusicLibrary*>(malloc(sizeof(MusicLibrary)));
        if (!mScanStaging) return;
    }
    memset(static_cast<void*>(mScanStaging), 0, sizeof(MusicLibrary));
    mScanStaging->setAbortFlag(&mScanAbort);
    mScanConfig = mConfig->config();
    mScanAbort = 0;
    mScanQueued = 0;
    mScanFinished = 0;
    mScanRunning = 1;
    if (pthread_create(&mScanThread, nullptr, &scanThreadThunk, this) != 0) {
        mScanRunning = 0;
        levi_log(LOG_ERROR_VALUE, LogTag, "could not start the library scan thread");
        return;
    }
    mScanThreadStarted = true;
}

void* NativeMusicUi::scanThreadThunk(void* self) {
    static_cast<NativeMusicUi*>(self)->scanWorker();
    return nullptr;
}

void NativeMusicUi::scanWorker() {
    mScanStaging->scan(mScanConfig);
    __atomic_store_n(&mScanRunning, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&mScanFinished, 1, __ATOMIC_RELEASE);
}

// UI side: swaps in the finished scan.
void NativeMusicUi::finishScan() {
    if (mScanThreadStarted) {
        pthread_join(mScanThread, nullptr);
        mScanThreadStarted = false;
    }
    __atomic_store_n(&mScanFinished, 0, __ATOMIC_RELEASE);
    if (!mScanAbort && mScanStaging) {
        applyScannedLibrary();
        levi_log(LOG_INFO_VALUE, LogTag, "library scan finished: %d tracks in %d folders",
                 mLibrary->count(), mLibrary->sourceCount());
        if (__atomic_load_n(&mOpen, __ATOMIC_ACQUIRE) != 0) renderUnlocked();
    }
    if (mScanQueued) requestRescan();
}

void NativeMusicUi::refreshUnlocked() {
    rescanLibraryPreservingState();
    renderUnlocked();
}

void NativeMusicUi::refresh() {
    ScopedUiBusy guard(&mUiBusy, true);
    refreshUnlocked();
}

void NativeMusicUi::markVersionSeen() {
    char seenPath[560]{};
    snprintf(seenPath, sizeof(seenPath), "%s/seen_version.txt", mConfig->modRoot());
    const int fd = open(seenPath, 0x241 /* O_WRONLY|O_CREAT|O_TRUNC */, 0644);
    if (fd < 0) return;
    write(fd, ytclient::ModVersion, strlen(ytclient::ModVersion));
    close(fd);
}

void NativeMusicUi::showChangelog() {
    ScopedUiBusy guard(&mUiBusy, true);
    mChangelogPending = true;
    renderUnlocked();
}

void NativeMusicUi::redraw() {
    ScopedUiBusy guard(&mUiBusy, true);
    renderUnlocked();
}

void NativeMusicUi::tickPlaybackUnlocked() {
    mPlayer->snapshot(mSnapshot);
    const bool uiOpen = __atomic_load_n(&mOpen, __ATOMIC_ACQUIRE) != 0 &&
                        __atomic_load_n(&mPanelShown, __ATOMIC_ACQUIRE) != 0;
    // The visualizer is polled over JNI, so only do it at the redraw rate
    // while something is actually playing.
    if (uiOpen && mSnapshot.playing && (mAnimationFrame % 3) == 0)
        mPlayer->captureSpectrum(mSpectrum, 24);

    if (mSnapshot.playing) {
        mPlaybackWasRunning = true;
        mCompletionHandled = false;
        mCompletionIdleFrames = 0;
        mLastPlaybackPositionMs = mSnapshot.positionMs;
        mLastPlaybackDurationMs = mSnapshot.durationMs;
        return;
    }

    if (!mSnapshot.hasMedia) {
        mPlaybackWasRunning = false;
        mCompletionHandled = false;
        mCompletionIdleFrames = 0;
        mLastPlaybackPositionMs = 0;
        mLastPlaybackDurationMs = 0;
        return;
    }

    // A paused track is intentional and must never be interpreted as complete.
    if (mSnapshot.paused || !mPlaybackWasRunning || mCompletionHandled) {
        return;
    }

    // Android/vendor MediaPlayer implementations disagree about the final
    // position after EOS. Some report duration, some reset to zero, and some keep
    // a stale position well before the end. Once this player has definitely been
    // observed running, any sustained non-playing state that is not an explicit
    // pause is therefore treated as completion. Strong end-of-stream evidence gets
    // a short debounce; otherwise use a longer debounce to reject transient
    // isPlaying() glitches.
    const int currentDuration = mSnapshot.durationMs > 0
        ? mSnapshot.durationMs : mLastPlaybackDurationMs;
    const int currentNearEndAt = currentDuration > 2000
        ? currentDuration - 1200 : (currentDuration * 3) / 4;
    const int previousNearEndAt = mLastPlaybackDurationMs > 2000
        ? mLastPlaybackDurationMs - 1600
        : (mLastPlaybackDurationMs * 3) / 4;
    const bool currentNearEnd = currentDuration > 0 &&
        mSnapshot.positionMs >= currentNearEndAt;
    const bool previousNearEnd = mLastPlaybackDurationMs > 0 &&
        mLastPlaybackPositionMs >= previousNearEndAt;
    const bool resetAfterProgress = mLastPlaybackPositionMs > 1500 &&
        mSnapshot.positionMs + 1000 < mLastPlaybackPositionMs;
    const bool strongCompletionEvidence =
        currentNearEnd || previousNearEnd || resetAfterProgress;

    ++mCompletionIdleFrames;
    const int requiredIdleFrames = strongCompletionEvidence ? 2 : 8;
    if (mCompletionIdleFrames < requiredIdleFrames) return;

    // Mark handled before advancing so a failed restart cannot spin every frame.
    // selectTrackInternal() clears this flag again whenever the next/looped track
    // successfully starts.
    mCompletionHandled = true;
    mCompletionIdleFrames = 0;
    advanceTrack(1, true);
    mPlayer->snapshot(mSnapshot);
}

void NativeMusicUi::formatTime(int ms, char* out, usize capacity) const {
    if (!out || capacity == 0) return;
    if (ms < 0) ms = 0;
    const int seconds = ms / 1000;
    snprintf(out, capacity, "%d:%02d", seconds / 60, seconds % 60);
}

u32 NativeMusicUi::trackAccent(const char* text) const {
    u32 hash = 2166136261u;
    if (text) {
        for (int i = 0; text[i]; ++i) {
            hash ^= static_cast<u8>(text[i]);
            hash *= 16777619u;
        }
    }
    static constexpr u32 colors[] = {
        0xFF1DB954u, 0xFF2D9CDBu, 0xFF9B51E0u,
        0xFFF2994Au, 0xFFEB5757u, 0xFF56CCF2u
    };
    return colors[hash % 6u];
}

bool NativeMusicUi::useDarkTheme() const {
    if (!mConfig) return true;
    const int mode = mConfig->config().uiMode;
    if (mode == 1) return true;
    if (mode == 2) return false;
    return mSystemDarkMode;
}

u32 NativeMusicUi::applyUiOpacity(u32 color) const {
    int percent = mConfig ? mConfig->config().uiOpacityPercent : 100;
    if (percent < 20) percent = 20;
    if (percent > 100) percent = 100;
    const u32 alpha = (color >> 24) & 0xFFu;
    const u32 scaled = (alpha * static_cast<u32>(percent) + 50u) / 100u;
    return (color & 0x00FFFFFFu) | (scaled << 24);
}

void NativeMusicUi::addRect(float x, float y, float w, float h,
                            u32 color, float radius) {
    if (mCommandCount >= 768) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::RectFilled;
    c.x = x;
    c.y = y;
    c.w = w;
    c.h = h;
    c.x3 = radius;
    c.color = applyUiOpacity(color);
}

void NativeMusicUi::addCircle(float x, float y, float radius, u32 color) {
    if (mCommandCount >= 768) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::CircleFilled;
    c.x = x;
    c.y = y;
    c.size = radius;
    c.color = applyUiOpacity(color);
}

void NativeMusicUi::addTriangle(float x1, float y1, float x2, float y2,
                                float x3, float y3, u32 color) {
    if (mCommandCount >= 768) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::TriangleFilled;
    c.x = x1;
    c.y = y1;
    c.w = x2;
    c.h = y2;
    c.x3 = x3;
    c.y3 = y3;
    c.color = applyUiOpacity(color);
}

void NativeMusicUi::addLine(float x1, float y1, float x2, float y2,
                            float width, u32 color) {
    if (mCommandCount >= 768) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::Line;
    c.x = x1;
    c.y = y1;
    c.w = x2 - x1;
    c.h = y2 - y1;
    c.size = width;
    c.color = applyUiOpacity(color);
}

void NativeMusicUi::addText(float x, float y, float size,
                            const char* text, u32 color) {
    if (mCommandCount >= 768 || !text) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::Text;
    c.x = x;
    c.y = y + size * 0.82f;
    c.size = size;
    c.color = applyUiOpacity(color);
    setCommandText(c.text, text);
}

// Short text is stored inline; longer text goes through the slot ring.
void NativeMusicUi::setCommandText(leviabi::NdkString& out, const char* text) {
    const usize total = strlen(text);
    if (total <= 22) {
        leviabi::setShortString(out, text);
        return;
    }
    char* slot = mTextPool[mTextPoolNext];
    mTextPoolNext = (mTextPoolNext + 1) % TextSlots;
    usize limit = total < TextSlotBytes - 1 ? total : TextSlotBytes - 1;
    // Never cut a UTF-8 sequence in half.
    while (limit > 0 && (static_cast<u8>(text[limit]) & 0xC0u) == 0x80u) --limit;
    memcpy(slot, text, limit);
    slot[limit] = 0;
    leviabi::setLongString(out, slot, limit, TextSlotBytes - 1);
}

void NativeMusicUi::addTextCentered(float x, float y, float w, float h,
                                    float size, const char* text, u32 color) {
    if (mCommandCount >= 768) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::Text;
    c.x = x;
    c.y = y;
    c.w = w;
    c.h = h;
    c.size = size;
    c.color = applyUiOpacity(color);
    setCommandText(c.text, text);
}

void NativeMusicUi::addTextRight(float rightX, float y, float size,
                                 const char* text, u32 color) {
    if (mCommandCount >= 768) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::Text;
    c.x = rightX;
    c.y = y + size * 0.82f;
    c.w = -1.0f;
    c.size = size;
    c.color = applyUiOpacity(color);
    leviabi::setShortString(c.text, text);
}

void NativeMusicUi::addTextSegment(float x, float y, float size,
                                   const char* text, int startGlyph,
                                   int maxBytes, u32 color) {
    char segment[23]{};
    if (maxBytes > 22) maxBytes = 22;
    if (text && startGlyph >= 0) {
        usize cursor = 0;
        int glyph = 0;
        while (text[cursor] && glyph < startGlyph) {
            const u8 lead = static_cast<u8>(text[cursor]);
            usize width = (lead & 0x80u) == 0 ? 1 :
                          ((lead & 0xE0u) == 0xC0u ? 2 :
                          ((lead & 0xF0u) == 0xE0u ? 3 : 4));
            cursor += width;
            ++glyph;
        }
        int out = 0;
        while (text[cursor] && out < maxBytes) {
            const u8 lead = static_cast<u8>(text[cursor]);
            int width = (lead & 0x80u) == 0 ? 1 :
                        ((lead & 0xE0u) == 0xC0u ? 2 :
                        ((lead & 0xF0u) == 0xE0u ? 3 : 4));
            if (out + width > maxBytes) break;
            for (int i = 0; i < width && text[cursor + i]; ++i)
                segment[out++] = text[cursor + i];
            cursor += width;
        }
        segment[out] = 0;
    }
    addText(x, y, size, segment, color);
}


float NativeMusicUi::estimateTextWidth(const char* text, float size) const {
    if (!text || !*text || size <= 0.0f) return 0.0f;
    float width = 0.0f;
    usize cursor = 0;
    while (text[cursor]) {
        const u8 lead = static_cast<u8>(text[cursor]);
        if ((lead & 0x80u) != 0) {
            usize bytes = (lead & 0xE0u) == 0xC0u ? 2 :
                          ((lead & 0xF0u) == 0xE0u ? 3 : 4);
            width += size * 0.92f;
            cursor += bytes;
            continue;
        }
        const char c = text[cursor++];
        float factor = 0.55f;
        if (c == ' ') factor = 0.30f;
        else if (c == 'i' || c == 'l' || c == 'I' || c == '!' ||
                 c == '|' || c == '.' || c == ',' || c == ':' ||
                 c == ';' || c == '\'' || c == '`') factor = 0.27f;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W' ||
                 c == '@' || c == '#' || c == '%' || c == '&')
            factor = 0.82f;
        else if (c >= 'A' && c <= 'Z') factor = 0.61f;
        width += size * factor;
    }
    return width;
}

void NativeMusicUi::addTextFlow(float x, float y, float size,
                                const char* text, float maxWidth,
                                u32 color) {
    if (!text || !*text || maxWidth <= 0.0f) return;
    // One draw command for the whole line, so there are no seams to show.
    // The width estimate only decides where the line is cut.
    char line[TextSlotBytes]{};
    int out = 0;
    usize cursor = 0;
    float width = 0.0f;
    while (text[cursor] && out < TextSlotBytes - 5) {
        const u8 lead = static_cast<u8>(text[cursor]);
        const int byteWidth = (lead & 0x80u) == 0 ? 1 :
                              ((lead & 0xE0u) == 0xC0u ? 2 :
                              ((lead & 0xF0u) == 0xE0u ? 3 : 4));
        char glyph[5]{};
        for (int i = 0; i < byteWidth && text[cursor + i]; ++i)
            glyph[i] = text[cursor + i];
        const float glyphWidth = estimateTextWidth(glyph, size);
        if (width + glyphWidth > maxWidth) break;
        for (int i = 0; i < byteWidth && text[cursor + i]; ++i)
            line[out++] = text[cursor + i];
        cursor += static_cast<usize>(byteWidth);
        width += glyphWidth;
    }
    if (out <= 0) return;
    line[out] = 0;
    addText(x, y, size, line, color);
}

void NativeMusicUi::addTextWrapped(float x, float y, float size,
                                   const char* text, float maxWidth,
                                   float lineHeight, int maxLines,
                                   u32 color) {
    if (!text || !*text || maxWidth <= 0.0f || maxLines <= 0) return;
    usize cursor = 0;
    for (int line = 0; line < maxLines && text[cursor]; ++line) {
        char lineText[257]{};
        int out = 0;
        int lastSpaceOut = -1;
        usize lastSpaceCursor = 0;
        float width = 0.0f;

        while (text[cursor] && out < 255) {
            const u8 lead = static_cast<u8>(text[cursor]);
            const int byteWidth = (lead & 0x80u) == 0 ? 1 :
                                  ((lead & 0xE0u) == 0xC0u ? 2 :
                                  ((lead & 0xF0u) == 0xE0u ? 3 : 4));
            char glyph[5]{};
            for (int i = 0; i < byteWidth && text[cursor + i]; ++i)
                glyph[i] = text[cursor + i];
            const float glyphWidth = estimateTextWidth(glyph, size);
            if (out > 0 && width + glyphWidth > maxWidth) break;
            if (out + byteWidth >= 256) break;

            for (int i = 0; i < byteWidth && text[cursor + i]; ++i)
                lineText[out++] = text[cursor + i];
            cursor += static_cast<usize>(byteWidth);
            width += glyphWidth;
            if (byteWidth == 1 && glyph[0] == ' ') {
                lastSpaceOut = out - 1;
                lastSpaceCursor = cursor;
            }
        }

        if (text[cursor] && lastSpaceOut > 0 && line + 1 < maxLines) {
            cursor = lastSpaceCursor;
            out = lastSpaceOut;
            while (text[cursor] == ' ') ++cursor;
        }
        while (out > 0 && lineText[out - 1] == ' ') --out;
        lineText[out] = 0;
        if (out > 0)
            addTextFlow(x, y + line * lineHeight, size,
                        lineText, maxWidth, color);
    }
}

void NativeMusicUi::addImage(float x, float y, float w, float h,
                             const char* imageId, u32 color) {
    if (mCommandCount >= 768 || !imageId || !*imageId) return;
    auto& c = mCommands[mCommandCount++];
    memset(&c, 0, sizeof(c));
    c.type = leviabi::DrawCommandType::Image;
    c.x = x;
    c.y = y;
    c.w = w;
    c.h = h;
    c.color = applyUiOpacity(color);
    leviabi::setShortString(c.imageId, imageId);
}

void NativeMusicUi::drawPreviousIcon(float x, float y, float s, u32 color) {
    addRect(x - 11 * s, y - 9 * s, 3 * s, 18 * s, color, 1 * s);
    addTriangle(x - 7 * s, y, x + 7 * s, y - 10 * s,
                x + 7 * s, y + 10 * s, color);
}

void NativeMusicUi::drawNextIcon(float x, float y, float s, u32 color) {
    addRect(x + 8 * s, y - 9 * s, 3 * s, 18 * s, color, 1 * s);
    addTriangle(x + 7 * s, y, x - 7 * s, y - 10 * s,
                x - 7 * s, y + 10 * s, color);
}

void NativeMusicUi::drawPlayPauseIcon(float x, float y, float s,
                                      bool playing, u32 color) {
    if (playing) {
        addRect(x - 8 * s, y - 11 * s, 5 * s, 22 * s, color, 1 * s);
        addRect(x + 3 * s, y - 11 * s, 5 * s, 22 * s, color, 1 * s);
    } else {
        addTriangle(x - 7 * s, y - 12 * s, x - 7 * s, y + 12 * s,
                    x + 13 * s, y, color);
    }
}

void NativeMusicUi::drawStopIcon(float x, float y, float s, u32 color) {
    addRect(x - 8 * s, y - 8 * s, 16 * s, 16 * s, color, 2 * s);
}

void NativeMusicUi::drawShuffleIcon(float x, float y, float s, u32 color) {
    addLine(x - 11 * s, y - 7 * s, x - 3 * s, y - 7 * s, 2 * s, color);
    addLine(x - 3 * s, y - 7 * s, x + 8 * s, y + 7 * s, 2 * s, color);
    addTriangle(x + 8 * s, y + 7 * s, x + 3 * s, y + 2 * s,
                x + 13 * s, y + 2 * s, color);
    addLine(x - 11 * s, y + 7 * s, x - 3 * s, y + 7 * s, 2 * s, color);
    addLine(x - 3 * s, y + 7 * s, x + 8 * s, y - 7 * s, 2 * s, color);
    addTriangle(x + 8 * s, y - 7 * s, x + 3 * s, y - 2 * s,
                x + 13 * s, y - 2 * s, color);
}

void NativeMusicUi::drawLoopIcon(float x, float y, float s,
                                 int mode, u32 color) {
    addLine(x - 10 * s, y - 6 * s, x + 8 * s, y - 6 * s, 2 * s, color);
    addLine(x + 10 * s, y - 4 * s, x + 10 * s, y + 5 * s, 2 * s, color);
    addTriangle(x + 10 * s, y - 9 * s, x + 5 * s, y - 4 * s,
                x + 15 * s, y - 4 * s, color);
    addLine(x + 10 * s, y + 6 * s, x - 8 * s, y + 6 * s, 2 * s, color);
    addLine(x - 10 * s, y + 4 * s, x - 10 * s, y - 5 * s, 2 * s, color);
    addTriangle(x - 10 * s, y + 9 * s, x - 5 * s, y + 4 * s,
                x - 15 * s, y + 4 * s, color);
    if (mode == 2)
        addTextCentered(x - 7 * s, y - 7 * s, 14 * s, 14 * s,
                        8 * s, "1", color);
}

void NativeMusicUi::drawSearchIcon(float x, float y, float s, u32 color,
                                   u32 hole) {
    addLine(x + 3 * s, y + 3 * s, x + 10 * s, y + 10 * s,
            2 * s, color);
    addCircle(x - 2 * s, y - 2 * s, 7 * s, color);
    addCircle(x - 2 * s, y - 2 * s, 4.5f * s, hole);
}

void NativeMusicUi::drawCloseIcon(float x, float y, float s, u32 color) {
    addLine(x - 6 * s, y - 6 * s, x + 6 * s, y + 6 * s, 2 * s, color);
    addLine(x + 6 * s, y - 6 * s, x - 6 * s, y + 6 * s, 2 * s, color);
}

void NativeMusicUi::drawSortIcon(float x, float y, float s, u32 color) {
    addLine(x - 9 * s, y - 7 * s, x + 9 * s, y - 7 * s, 2 * s, color);
    addLine(x - 6 * s, y, x + 6 * s, y, 2 * s, color);
    addLine(x - 3 * s, y + 7 * s, x + 3 * s, y + 7 * s, 2 * s, color);
}

void NativeMusicUi::drawVolumeIcon(float x, float y, float s,
                                   bool muted, u32 color) {
    addRect(x - 10 * s, y - 5 * s, 6 * s, 10 * s, color, 1 * s);
    addTriangle(x - 4 * s, y - 5 * s, x + 3 * s, y - 11 * s,
                x + 3 * s, y + 11 * s, color);
    if (muted) {
        addLine(x + 7 * s, y - 7 * s, x + 16 * s, y + 7 * s, 2 * s, color);
        addLine(x + 16 * s, y - 7 * s, x + 7 * s, y + 7 * s, 2 * s, color);
    } else {
        addLine(x + 7 * s, y - 7 * s, x + 12 * s, y - 3 * s, 2 * s, color);
        addLine(x + 12 * s, y - 3 * s, x + 12 * s, y + 3 * s, 2 * s, color);
        addLine(x + 12 * s, y + 3 * s, x + 7 * s, y + 7 * s, 2 * s, color);
    }
}

// ---- Dex UI (experiment): the panel as Android views -----------------------
// All logic stays here. The dex gets a small JSON state a few times a second and
// the song list when it changes; taps come back as short text actions that are
// run through activateControl(), the same path as a touch on the native panel.
namespace {

struct Jw {
    char* b;
    usize cap;
    usize n;
};

void jwRaw(Jw& w, const char* s) {
    while (s && *s && w.n + 1 < w.cap) w.b[w.n++] = *s++;
    w.b[w.n] = 0;
}

void jwInt(Jw& w, int v) {
    char t[16]{};
    snprintf(t, sizeof(t), "%d", v);
    jwRaw(w, t);
}

// JSON string that is also valid "modified UTF-8" for JNI: 4-byte characters
// (emoji) and broken sequences are dropped instead of crashing the VM.
void jwStr(Jw& w, const char* s) {
    jwRaw(w, "\"");
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s ? s : "");
    while (*p && w.n + 8 < w.cap) {
        const unsigned char c = *p;
        if (c == '"' || c == '\\') {
            w.b[w.n++] = '\\';
            w.b[w.n++] = static_cast<char>(c);
            ++p;
        } else if (c < 0x20) {
            w.b[w.n++] = ' ';
            ++p;
        } else if (c < 0x80) {
            w.b[w.n++] = static_cast<char>(c);
            ++p;
        } else {
            int len = 0;
            if (c >= 0xC2 && c <= 0xDF) len = 2;
            else if (c >= 0xE0 && c <= 0xEF) len = 3;
            else if (c >= 0xF0 && c <= 0xF4) len = 4;
            bool ok = len > 0;
            for (int i = 1; ok && i < len; ++i)
                if ((p[i] & 0xC0) != 0x80) ok = false;
            if (!ok) { ++p; continue; }
            if (len == 4 || w.n + len + 8 >= w.cap) { p += len; continue; }
            for (int i = 0; i < len; ++i) w.b[w.n++] = static_cast<char>(p[i]);
            p += len;
        }
    }
    w.b[w.n] = 0;
    jwRaw(w, "\"");
}

char gDexState[4096];
char gDexRows[40960];
char gDexRowsPrev[40960];

} // namespace

bool NativeMusicUi::ensureDex() {
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (uidex::init()) levi_log(LOG_INFO_VALUE, LogTag, "dex UI ready");
        else {
            levi_log(LOG_WARN_VALUE, LogTag, "dex UI unavailable; using the built-in panel");
            toast("Dex UI is not available: using the built-in panel");
        }
    }
    return uidex::isReady();
}

// Cover image URL for a row or the playing song ("" = no cover).
template <class T>
static void dexCoverUrl(const T& it, bool downloaded, char* out, usize cap) {
    out[0] = 0;
    if (it.kind == 0 || it.kind == 1 || it.kind == 2) {            // song / album / list
        if (it.thumb[0]) snprintf(out, cap, "%s", it.thumb);
        else if (it.kind == 0 && it.id[0])
            snprintf(out, cap, "https://i.ytimg.com/vi/%.20s/mqdefault.jpg", it.id);
    } else if (it.kind == 5 && downloaded) {                        // saved song: file name = video id
        const char* name = strrchr(it.id, '/');
        name = name ? name + 1 : it.id;
        char vid[24]{};
        int n = 0;
        while (name[n] && name[n] != '.' && n < 20) { vid[n] = name[n]; ++n; }
        if (n >= 6) snprintf(out, cap, "https://i.ytimg.com/vi/%s/mqdefault.jpg", vid);
    }
}

void NativeMusicUi::buildDexState(char* out, usize cap) {
    Jw w{out, cap, 0};
    out[0] = 0;
    const bool playing = mSnapshot.playing;
    const int selected = selectedGlobalIndex();
    const bool onlineNow = mSnapshot.hasMedia &&
                           strncmp(mSnapshot.path, "yt:", 3) == 0;
    const bool loading = mOnlinePendingActive ||
        __atomic_load_n(&mOnlineThreadState, __ATOMIC_ACQUIRE) == 1;
    const MusicTrack* track = onlineNow ? nullptr : mLibrary->track(selected);
    const char* title = onlineNow ? mOnlinePlay.title
        : (track ? (track->title[0] ? track->title : track->name) : "Choose a song");
    const char* artist = onlineNow
        ? (mOnlinePlay.artist[0] ? mOnlinePlay.artist : "YouTube Music")
        : (track && track->artist[0] ? track->artist : "LeviTunes");

    char listSub[128]{};
    const char* sub = "LOCAL PLAYER";
    if (mOnline) {
        if (mOnlineStatus[0]) sub = mOnlineStatus;
        else if (mOnlineView == ViewList && mListTitle[0]) {
            snprintf(listSub, sizeof(listSub), "%s  -  %d song%s", mListTitle,
                     mOnlineCount, mOnlineCount == 1 ? "" : "s");
            sub = listSub;
        } else if (mOnlineView == ViewPlaylists) sub = "MY PLAYLISTS";
        else sub = "ONLINE - YOUTUBE MUSIC";
    }
    const char* chip = "Idle";
    if (loading) chip = "Loading";
    else if (playing) chip = "Playing";
    else if (mSnapshot.hasMedia) chip = "Paused";

    const char* src = "All music";
    if (mOnline) {
        src = mOnlineView == ViewPlaylists ? "Playlists"
            : mOnlineFilter == 1 ? "YT Albums"
            : mOnlineFilter == 2 ? "YT Lists" : "YT Songs";
    } else if (mActiveTab > 0) {
        const MusicSource* source = mLibrary->source(mActiveTab - 1);
        if (source) src = source->label;
    }
    const char* act = "Sort";
    if (mOnline && mOnlineView == ViewList) act = "Back";
    else if (mOnline && mOnlineView == ViewPlaylists) act = "Create";
    else if (mOnline) act = mOnlineSearchState == ytclient::Busy ? "Searching" : "Search";
    else act = mSortMode == 0 ? "Custom" : (mSortMode == 1 ? "Title A-Z" : "Artist A-Z");
    const char* ph = "Search songs, artists";
    if (mOnline) {
        if (mOnlineView == ViewPlaylists) ph = "Name, or paste a playlist link";
        else if (mOnlineFilter == 1) ph = "Search albums";
        else if (mOnlineFilter == 2) ph = "Search playlists or paste link";
        else ph = "Search, or paste a link";
    }
    char save[12]{};
    if (onlineNow && ytclient::hasMediaSupport()) {
        if (downloadActiveFor(mOnlinePlay.id))
            snprintf(save, sizeof(save), "%d%%", mDlLastPercent < 0 ? 0 : mDlLastPercent);
        else if (downloadedPath(mOnlinePlay.id, nullptr, 0)) snprintf(save, sizeof(save), "SAVED");
        else snprintf(save, sizeof(save), "SAVE");
    }

    jwRaw(w, "{\"t\":");    jwStr(w, title);
    jwRaw(w, ",\"a\":");    jwStr(w, artist);
    jwRaw(w, ",\"sub\":");  jwStr(w, sub);
    jwRaw(w, ",\"chip\":"); jwStr(w, chip);
    jwRaw(w, ",\"src\":");  jwStr(w, src);
    jwRaw(w, ",\"act\":");  jwStr(w, act);
    jwRaw(w, ",\"ph\":");   jwStr(w, ph);
    jwRaw(w, ",\"q\":");    jwStr(w, mSearchText);
    jwRaw(w, ",\"save\":"); jwStr(w, save);
    jwRaw(w, ",\"play\":"); jwInt(w, playing ? 1 : 0);
    jwRaw(w, ",\"pos\":");  jwInt(w, mSnapshot.positionMs);
    jwRaw(w, ",\"dur\":");  jwInt(w, mSnapshot.durationMs);
    jwRaw(w, ",\"vol\":");  jwInt(w, mConfig->config().volumePercent);
    jwRaw(w, ",\"shuf\":"); jwInt(w, mConfig->config().shuffleEnabled ? 1 : 0);
    jwRaw(w, ",\"loop\":"); jwInt(w, mConfig->config().loopMode);
    jwRaw(w, ",\"radio\":"); jwInt(w, mConfig->config().autoRadio ? 1 : 0);
    {
        float lx = 0, ly = 0, lw = 0, lh = 0, ls = 1;
        calculateLayout(lx, ly, lw, lh, ls);
        const float vw = static_cast<float>(mViewportWidth > 0 ? mViewportWidth : 1280);
        const float vh = static_cast<float>(mViewportHeight > 0 ? mViewportHeight : 720);
        jwRaw(w, ",\"gx\":"); jwInt(w, static_cast<int>(lx / vw * 1000.0f + 0.5f));
        jwRaw(w, ",\"gy\":"); jwInt(w, static_cast<int>(ly / vh * 1000.0f + 0.5f));
        jwRaw(w, ",\"gw\":"); jwInt(w, static_cast<int>(lw / vw * 1000.0f + 0.5f));
        jwRaw(w, ",\"gh\":"); jwInt(w, static_cast<int>(lh / vh * 1000.0f + 0.5f));
    }
    {
        char cv[200]{};
        if (onlineNow) dexCoverUrl(mOnlinePlay, false, cv, sizeof(cv));
        jwRaw(w, ",\"cv\":"); jwStr(w, cv);
    }
    jwRaw(w, ",\"lyr\":"); jwInt(w, mConfig->config().showLyricsOverlay ? 1 : 0);
    jwRaw(w, ",\"lk\":");  jwInt(w, mConfig->config().uiStyle);
    jwRaw(w, ",\"sz\":");  jwInt(w, mConfig->config().panelSize);
    {
        char btn[200]{};
        buildDexButtonJson(btn, sizeof(btn));
        jwRaw(w, ",");
        jwRaw(w, btn);
    }
    jwRaw(w, ",\"ts\":");   jwInt(w, mToastSeq);
    jwRaw(w, ",\"tm\":");   jwStr(w, mToast);
    if (mMenuOpen && mMenuCount > 0) {
        jwRaw(w, ",\"mt\":");
        jwStr(w, mMenuMode == 1 ? "Add to playlist" : mMenuItem.title);
        jwRaw(w, ",\"menu\":[");
        for (int i = 0; i < mMenuCount && i < 8; ++i) {
            if (i) jwRaw(w, ",");
            jwStr(w, mMenuLabel[i]);
        }
        jwRaw(w, "]");
    }
    jwRaw(w, "}");
}

void NativeMusicUi::buildDexRows(char* out, usize cap) {
    Jw w{out, cap, 0};
    out[0] = 0;
    jwRaw(w, "{\"r\":[");
    int count = 0;
    const int selected = selectedGlobalIndex();
    if (!mOnline) {
        for (int i = 0; i < mVisibleCount && count < 400 && w.n + 520 < cap; ++i) {
            const MusicTrack* t = mLibrary->track(mVisibleIndices[i]);
            if (!t) continue;
            if (count++) jwRaw(w, ",");
            jwRaw(w, "{\"t\":");
            jwStr(w, t->title[0] ? t->title : t->name);
            jwRaw(w, ",\"a\":");
            jwStr(w, t->artist[0] ? t->artist : "Unknown artist");
            jwRaw(w, ",\"s\":");
            jwInt(w, mVisibleIndices[i] == selected ? 1 : 0);
            jwRaw(w, "}");
        }
    } else {
        for (int i = 0; i < mOnlineCount && count < 400 && w.n + 520 < cap; ++i) {
            const OnlineItem& it = mOnlineItems[i];
            char meta[160]{};
            if (it.kind == OiSong || it.kind == OiLocal) {
                if (it.seconds > 0)
                    snprintf(meta, sizeof(meta), "%s  -  %d:%02d", it.artist,
                             it.seconds / 60, it.seconds % 60);
                else snprintf(meta, sizeof(meta), "%s", it.artist);
            } else if (it.kind == OiPlaylistRow) {
                snprintf(meta, sizeof(meta), "%s", it.artist);
            } else if (it.seconds > 0) {
                snprintf(meta, sizeof(meta), "%s  -  %d tracks", it.artist, it.seconds);
            } else {
                snprintf(meta, sizeof(meta), "%s", it.artist);
            }
            if (count++) jwRaw(w, ",");
            jwRaw(w, "{\"t\":");
            jwStr(w, it.title);
            jwRaw(w, ",\"a\":");
            jwStr(w, meta);
            {
                char cv[200]{};
                dexCoverUrl(it, it.kind == OiLocal && inDownloads(it.id), cv, sizeof(cv));
                jwRaw(w, ",\"c\":");
                jwStr(w, cv);
            }
            jwRaw(w, ",\"s\":");
            jwInt(w, itemMatchesPath(it, mSnapshot.path) ? 1 : 0);
            jwRaw(w, "}");
        }
    }
    jwRaw(w, "],\"q\":[");
    if (mConfig->config().panelSize == 1) {   // "Up next" (large layout)
        for (int i = 0; i < mQueueCount && i < 24 && w.n + 700 < cap; ++i) {
            const OnlineItem& it = mQueue[i];
            char cv[200]{};
            dexCoverUrl(it, it.kind == OiLocal && inDownloads(it.id), cv, sizeof(cv));
            if (i) jwRaw(w, ",");
            jwRaw(w, "{\"t\":");  jwStr(w, it.title);
            jwRaw(w, ",\"a\":");  jwStr(w, it.artist);
            jwRaw(w, ",\"c\":");  jwStr(w, cv);
            jwRaw(w, ",\"s\":0}");
        }
    }
    jwRaw(w, "]}");
}

static int dexInt(const char* s) {
    int sign = 1, v = 0;
    if (!s) return 0;
    if (*s == '-') { sign = -1; ++s; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return sign * v;
}

void NativeMusicUi::handleDexAction(const char* action, const char* arg) {
    if (!action || !action[0]) return;
    if (!arg) arg = "";
    int control = 0;
    if (strcmp(action, "play") == 0) control = ControlPlayPause;
    else if (strcmp(action, "prev") == 0) control = ControlTrackPrev;
    else if (strcmp(action, "next") == 0) control = ControlTrackNext;
    else if (strcmp(action, "stop") == 0) control = ControlStop;
    else if (strcmp(action, "shuf") == 0) control = ControlShuffle;
    else if (strcmp(action, "loop") == 0) control = ControlLoop;
    else if (strcmp(action, "radio") == 0) control = ControlRadio;
    else if (strcmp(action, "src") == 0) control = ControlSourceCycle;
    else if (strcmp(action, "mute") == 0) control = ControlMute;
    else if (strcmp(action, "save") == 0) control = ControlDownload;
    else if (strcmp(action, "row") == 0) control = ControlRowBase + dexInt(arg);
    else if (strcmp(action, "rowmenu") == 0) control = ControlRowMenuBase + dexInt(arg);
    else if (strcmp(action, "menu") == 0) control = ControlMenuItemBase + dexInt(arg);
    else if (strcmp(action, "menux") == 0) control = ControlMenuDismiss;
    if (control != 0) {
        if (control >= ControlRowBase && control < ControlRowMenuBase &&
            dexInt(arg) < 0) return;
        activateControl(control);
        return;
    }
    if (strcmp(action, "lyr") == 0) {
        const bool now = !mConfig->config().showLyricsOverlay;
        mConfig->setShowLyricsOverlay(now);
        toast(now ? "Lyrics on screen: on" : "Lyrics on screen: off");
        return;
    }
    if (strcmp(action, "btn") == 0) {
        setPanelShownUnlocked(mPanelShown == 0);
        return;
    }
    if (strcmp(action, "btndrag") == 0) {
        const char* comma = strchr(arg, ',');
        if (comma) {
            const float vw = static_cast<float>(mViewportWidth > 0 ? mViewportWidth : 1280);
            const float vh = static_cast<float>(mViewportHeight > 0 ? mViewportHeight : 720);
            mBtnX = dexInt(arg) * vw / 1000.0f;
            mBtnY = dexInt(comma + 1) * vh / 1000.0f;
            mBtnPositionValid = true;
        }
        return;
    }
    if (strcmp(action, "btnend") == 0) {
        saveButtonPosition();
        return;
    }
    if (strcmp(action, "drag") == 0) {
        const char* comma = strchr(arg, ',');
        if (comma) {
            const float vw = static_cast<float>(mViewportWidth > 0 ? mViewportWidth : 1280);
            const float vh = static_cast<float>(mViewportHeight > 0 ? mViewportHeight : 720);
            mPanelX = dexInt(arg) * vw / 1000.0f;
            mPanelY = dexInt(comma + 1) * vh / 1000.0f;
            mPanelPositionValid = true;
        }
        return;
    }
    if (strcmp(action, "dragend") == 0) {
        if (mPanelPositionValid) savePanelUiState();
        return;
    }
    if (strcmp(action, "dragreset") == 0) {
        float lx = 0, ly = 0, lw = 0, lh = 0, ls = 1;
        calculateLayout(lx, ly, lw, lh, ls);
        mPanelX = maxFloat(0.0f, (static_cast<float>(mViewportWidth) - lw) * 0.5f);
        mPanelY = maxFloat(0.0f, (static_cast<float>(mViewportHeight) - lh) * 0.5f);
        mPanelPositionValid = true;
        savePanelUiState();
        return;
    }
    if (strcmp(action, "qrow") == 0) {
        const int i = dexInt(arg);
        if (i >= 0 && i < mQueueCount) {
            OnlineItem item = mQueue[i];
            queueRemove(i);
            refreshQueueView();
            startListItem(item);
        }
        return;
    }
    if (strcmp(action, "hide") == 0) {
        setPanelShownUnlocked(false);
        return;
    }
    if (strcmp(action, "type") == 0 || strcmp(action, "submit") == 0) {
        copyString(mSearchText, sizeof(mSearchText), arg);
        mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
        markFilterDirty();
        rebuildVisibleIndex();
        if (strcmp(action, "submit") == 0) {
            if (mOnline && mOnlineView == ViewPlaylists) createPlaylistFromSearch();
            else if (mOnline) submitOnlineSearch();
        }
        return;
    }
    if (strcmp(action, "seek") == 0) {
        const int dur = mSnapshot.durationMs;
        if (dur > 0 && mSnapshot.hasMedia) {
            int perm = dexInt(arg);
            if (perm < 0) perm = 0;
            if (perm > 1000) perm = 1000;
            mPlayer->seekToMs(static_cast<int>(static_cast<long long>(dur) * perm / 1000));
        }
        return;
    }
    if (strcmp(action, "vol") == 0) {
        int v = dexInt(arg);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        mConfig->setVolumePercent(v);
        mPlayer->setVolume(v / 100.0f);
        return;
    }
}

bool NativeMusicUi::pollDexActions() {
    // Nested render calls from activateControl() return at once.
    mDexSyncing = true;
    char action[32]{};
    char arg[600]{};
    int guard = 0;
    bool any = false;
    while (guard++ < 16 && uidex::pollAction(action, sizeof(action), arg, sizeof(arg))) {
        handleDexAction(action, arg);
        any = true;
    }
    mDexSyncing = false;
    return any;
}

// The round headphones button (an Android view). Fields only, no braces.
void NativeMusicUi::buildDexButtonJson(char* out, usize cap) {
    Jw w{out, cap, 0};
    out[0] = 0;
    const bool on = mOpen && mDexOn && mConfig && mConfig->config().showFloatingButton;
    if (!on) { jwRaw(w, "\"bn\":0"); return; }
    float bx{}, by{}, d{};
    calculateButtonLayout(bx, by, d);
    const float vw = static_cast<float>(mViewportWidth > 0 ? mViewportWidth : 1280);
    const float vh = static_cast<float>(mViewportHeight > 0 ? mViewportHeight : 720);
    jwRaw(w, "\"bn\":1,\"bx\":"); jwInt(w, static_cast<int>(bx / vw * 1000.0f + 0.5f));
    jwRaw(w, ",\"by\":");         jwInt(w, static_cast<int>(by / vh * 1000.0f + 0.5f));
    jwRaw(w, ",\"bd\":");         jwInt(w, static_cast<int>(d / vw * 1000.0f + 0.5f));
    jwRaw(w, ",\"bp\":");         jwInt(w, mSnapshot.playing ? 1 : 0);
    jwRaw(w, ",\"ba\":");         jwInt(w, mPanelShown ? 1 : 0);
    jwRaw(w, ",\"bk\":");         jwInt(w, useDarkTheme() ? 1 : 0);
}

// Panel hidden or module off: only the button needs the Android views.
void NativeMusicUi::syncDexButton() {
    pollDexActions();
    char fields[200]{};
    buildDexButtonJson(fields, sizeof(fields));
    char json[216]{};
    snprintf(json, sizeof(json), "{%s}", fields);
    static char last[216];
    static long long lastMs;
    const long long now = monotonicMs();
    if (strcmp(json, last) != 0 || now - lastMs > 1000) {
        memcpy(last, json, strlen(json) + 1);
        lastMs = now;
        uidex::update(json);
    }
}

void NativeMusicUi::syncDexUi() {
    // Taps first.
    const bool any = pollDexActions();
    const long long now = monotonicMs();
    if (!any && !mDexForce && now - mDexLastMs < 140) return;
    mDexLastMs = now;
    mDexForce = false;
    buildDexRows(gDexRows, sizeof(gDexRows));
    if (strcmp(gDexRows, gDexRowsPrev) != 0) {
        memcpy(gDexRowsPrev, gDexRows, strlen(gDexRows) + 1);
        uidex::setRows(gDexRows);
    }
    buildDexState(gDexState, sizeof(gDexState));
    uidex::update(gDexState);
}

void NativeMusicUi::renderDex() {
    if (!mOpen) {
        if (mDexShown) { uidex::hide(); mDexShown = false; }
        syncDexButton();
        mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands, 0);
        mVisible = 0;
        return;
    }
    if (!mPanelShown) {
        if (mDexShown) { uidex::hide(); mDexShown = false; }
        syncDexButton();
        syncGlass(false, 0, 0, 0, 0, 0);
        drawLyricsOverlay();
        drawFloatingButton();
        drawScreenToast();
        mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands,
                                 static_cast<usize>(mCommandCount));
        mVisible = 0;
        return;
    }
    if (!mDexShown) {
        mDexShown = true;
        mDexForce = true;
        gDexRowsPrev[0] = 0;
        uidex::show();
    }
    {   // Blur look: the real blur sits behind the Android card.
        const bool wantBlur = mConfig->config().uiStyle == 2 && ytclient::isReady();
        if (wantBlur != mProtoShown && ytclient::isReady()) {
            ytclient::glassProto(wantBlur);
            mProtoShown = wantBlur;
            mGlassVisible = false;
            mGlassSent[0] = mGlassSent[1] = mGlassSent[2] = mGlassSent[3] = -1;
        }
        if (wantBlur) {
            float lx = 0, ly = 0, lw = 0, lh = 0, ls = 1;
            calculateLayout(lx, ly, lw, lh, ls);
            syncGlass(true, lx, ly, lw, lh, lw * (20.0f / 560.0f));
        } else {
            syncGlass(false, 0, 0, 0, 0, 0);
        }
    }
    mVisible = 1;
    mShowLyrics = false;
    mShowChangelog = false;
    mChangelogPending = false;
    if (mFilterDirty) rebuildVisibleIndex();
    syncDexUi();
    if (!mPanelShown) {   // the dex asked to hide the panel
        renderDex();
        return;
    }
    drawLyricsOverlay();
    drawFloatingButton();
    mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands,
                             static_cast<usize>(mCommandCount));
}

void NativeMusicUi::renderUnlocked() {
    if (!mApi || !mRegistered || !mConfig) return;
    if (mDexSyncing) return;   // a tap from the dex UI is being handled
    mCommandCount = 0;
    mCoverBudget = 2;
    mEnsureBudget = 1;
    {   // The panel is the Dex UI (Android views); the old native panel is the fallback.
        const bool wantDex = ensureDex();
        if (wantDex != (mDexOn != 0)) {
            mDexOn = wantDex ? 1 : 0;
            mLastBtnSig = -1;
            if (wantDex && mProtoShown && ytclient::isReady()) {
                ytclient::glassProto(false);   // the blur overlay belongs to style 2
                mProtoShown = false;
                mGlassVisible = false;
            }
            if (!wantDex && mDexShown) { uidex::hide(); mDexShown = false; }
        }
        if (wantDex) {
            renderDex();
            return;
        }
    }
    {   // UI Style 2 = Glass + a real blur behind the panel (Android view in the helper).
        const bool wantReal = mConfig->config().uiStyle == 2;
        if (wantReal != mProtoShown && ytclient::isReady()) {
            ytclient::glassProto(wantReal);
            mProtoShown = wantReal;
            mGlassVisible = false;
            mGlassSent[0] = mGlassSent[1] = mGlassSent[2] = mGlassSent[3] = -1;
        }
    }
    if (!mOpen) {
        syncGlass(false, 0, 0, 0, 0, 0);
        mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands, 0);
        mVisible = 0;
        return;
    }
    if (!mPanelShown) {
        // Panel hidden: draw only the floating button (if enabled).
        syncGlass(false, 0, 0, 0, 0, 0);
        drawLyricsOverlay();
        drawFloatingButton();
        drawScreenToast();
        mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands,
                                 static_cast<usize>(mCommandCount));
        mVisible = 0;
        return;
    }
    if (mChangelogPending) {
        mChangelogPending = false;
        mShowChangelog = true;
        mShowLyrics = true;      // the changelog takes the lyrics area
        markVersionSeen();
    }
    // Drawn first so the panel covers it when they overlap.
    drawLyricsOverlay();
    if (mFilterDirty) rebuildVisibleIndex();

    float panelX{}, panelY{}, panelW{}, panelH{}, s{};
    calculateLayout(panelX, panelY, panelW, panelH, s);
    ensureSourceVisible();
    clampScroll();

    // --- palette (LeviVC-style soft dark surfaces, mint accent) -----------
    const bool dark = useDarkTheme();
    mGlass = mConfig->config().uiStyle >= 1;
    mRealGlass = mConfig->config().uiStyle == 2;
    // Glass keeps the small grey text brighter so it reads on a see-through card.
    const u32 textC     = mGlass ? (dark ? 0xFFFFFFFFu : 0xFF12151Bu)
                                 : (dark ? 0xFFF2F4F8u : 0xFF1B1E25u);
    const u32 softC     = mGlass ? (dark ? 0xFFEBEEF4u : 0xFF1B1F27u)
                                 : (dark ? 0xFFD5D9E2u : 0xFF2B303Au);
    const u32 mutedC    = mGlass ? (dark ? 0xFFC3C9D6u : 0xFF353B48u)
                                 : (dark ? 0xFF8B92A3u : 0xFF5B6272u);
    const u32 dimC      = mGlass ? (dark ? 0xFF9AA2B3u : 0xFF535A69u)
                                 : (dark ? 0xFF5B6272u : 0xFF8B92A3u);
    const u32 accent    = dark ? 0xFF52E3A4u : 0xFF12A56Eu;
    const u32 accentDn  = dark ? 0xFF3FC48Cu : 0xFF0E8A5Cu;
    const u32 onAccent  = dark ? 0xFF08261Au : 0xFFFFFFFFu;
    const u32 amber     = dark ? 0xFFF2B84Au : 0xFFC98A12u;
    const u32 edgeDark  = dark ? 0x99050709u : 0x33000000u;
    const u32 edgeLight = dark ? 0x12FFFFFFu : 0xAAFFFFFFu;
    // Glass style: translucent veils instead of solid surfaces.
    const u32 cardC     = mRealGlass ? (dark ? 0x8C080B12u : 0xA0EEF2F8u)
                        : mGlass ? (dark ? 0xD00C0F15u : 0xC8EEF2F8u)
                                 : (dark ? 0xFA1B1E25u : 0xFAE9ECF2u);
    const u32 raisedC   = mGlass ? (dark ? 0x26FFFFFFu : 0x80FFFFFFu)
                                 : (dark ? 0xFF21252Du : 0xFFF3F5F9u);
    const u32 insetC    = mGlass ? (dark ? 0x40000000u : 0x28000000u)
                                 : (dark ? 0xFF15181Eu : 0xFFDCE0E8u);
    const u32 selC      = mGlass ? (dark ? 0x1CFFFFFFu : 0x90FFFFFFu)
                                 : (dark ? 0xFF272C36u : 0xFFFFFFFFu);
    const u32 hoverC    = mGlass ? (dark ? 0x3AFFFFFFu : 0x40FFFFFFu)
                                 : (dark ? 0xFF20242Cu : 0xFFE0E4EBu);
    const u32 menuC     = mGlass ? (dark ? 0xF2181B22u : 0xF2EEF1F6u)
                                 : raisedC;
    const u32 accentSoft = (accent & 0x00FFFFFFu) | 0x30000000u;

    const float titleFont = maxFloat(14.0f, 22.0f * s);
    const float bodyFont  = maxFloat(10.0f, 14.0f * s);
    const float smallFont = maxFloat(9.0f, 11.0f * s);

    const bool playing = mSnapshot.playing;
    const int selected = selectedGlobalIndex();
    const bool onlineNow = mSnapshot.hasMedia &&
                           strncmp(mSnapshot.path, "yt:", 3) == 0;
    const bool onlineLoading = mOnlinePendingActive ||
        __atomic_load_n(&mOnlineThreadState, __ATOMIC_ACQUIRE) == 1;

    syncGlass(mRealGlass, panelX, panelY, panelW, panelH, 22 * s);

    // --- card -------------------------------------------------------------
    if (mGlass) {
        // Soft shadow only below the card (a full shadow would show through).
        addRect(panelX + 12 * s, panelY + panelH - 3 * s, panelW - 24 * s,
                12 * s, dark ? 0x38000000u : 0x22000000u, 10 * s);
        addRect(panelX, panelY, panelW, panelH, dark ? 0x58FFFFFFu : 0x90FFFFFFu,
                22 * s);
        addRect(panelX + 1.5f * s, panelY + 1.5f * s, panelW - 3 * s,
                panelH - 3 * s, cardC, 20.5f * s);
        // Gloss band across the top of the card.
        addRect(panelX + 16 * s, panelY + 3 * s, panelW - 32 * s, 40 * s,
                dark ? 0x12FFFFFFu : 0x30FFFFFFu, 18 * s);
        addRect(panelX + 28 * s, panelY + 2 * s, panelW - 56 * s, 1.2f * s,
                dark ? 0x70FFFFFFu : 0xE0FFFFFFu, 0.6f * s);
    } else {
        addRect(panelX + 3 * s, panelY + 7 * s, panelW, panelH,
                dark ? 0x55000000u : 0x33000000u, 24 * s);
        addRect(panelX, panelY, panelW, panelH, cardC, 22 * s);
        addRect(panelX + 24 * s, panelY + 1 * s, panelW - 48 * s, 1 * s,
                edgeLight, 0.5f * s);
    }

    // --- header -----------------------------------------------------------
    addRect(panelX + 14 * s, panelY + 15 * s, 30 * s, 30 * s, accent, 9 * s);
    static constexpr float idleBars[3] = {7.0f, 13.0f, 9.0f};
    for (int bar = 0; bar < 3; ++bar) {
        const float level = clampFloat(mSpectrum[bar], 0.0f, 1.0f);
        const float height = playing ? 6.0f + level * 14.0f : idleBars[bar];
        addRect(panelX + (22 + bar * 6.5f) * s,
                panelY + (38 - height) * s, 4 * s, height * s,
                onAccent, 1.5f * s);
    }
    addText(panelX + 54 * s, panelY + 10 * s, titleFont, "LeviTunes", textC);
    {
        const bool toastOn = mToast[0] && monotonicMs() < mToastUntilMs;
        char listSubtitle[128]{};
        const char* subtitle = "LOCAL PLAYER";
        u32 subtitleColor = mutedC;
        if (toastOn) {
            subtitle = mToast;
            subtitleColor = accent;
        } else if (mOnline) {
            if (mOnlineStatus[0]) subtitle = mOnlineStatus;
            else if (mOnlineView == ViewList && mListTitle[0]) {
                snprintf(listSubtitle, sizeof(listSubtitle), "%s  -  %d song%s",
                         mListTitle, mOnlineCount, mOnlineCount == 1 ? "" : "s");
                subtitle = listSubtitle;
            }
            else if (mOnlineView == ViewPlaylists) subtitle = "MY PLAYLISTS";
            else subtitle = "ONLINE - YOUTUBE MUSIC";
        }
        addTextFlow(panelX + 54 * s, panelY + 38 * s, smallFont, subtitle,
                    panelW - 54 * s - 134 * s, subtitleColor);
    }

    {
        const float chipW = 104 * s, chipH = 28 * s;
        const float chipX = panelX + panelW - 14 * s - chipW;
        const float chipY = panelY + 16 * s;
        const char* status = "Idle";
        u32 statusColor = mutedC;
        u32 dotColor = dimC;
        if (onlineLoading) { status = "Loading"; statusColor = amber; dotColor = amber; }
        else if (playing) { status = "Playing"; statusColor = accent; dotColor = accent; }
        else if (mSnapshot.hasMedia) { status = "Paused"; statusColor = amber; dotColor = amber; }
        addInset(chipX, chipY, chipW, chipH, 14 * s, s,
                 insetC, edgeDark, edgeLight);
        addCircle(chipX + 17 * s, chipY + 14 * s, 4 * s, dotColor);
        addTextCentered(chipX + 26 * s, chipY, chipW - 32 * s, chipH,
                        smallFont + 1 * s, status, statusColor);
    }

    // --- search / source / sort row ---------------------------------------
    const float rowY = panelY + SearchRowY * s;
    const float rowH = SearchRowH * s;
    {
        const float searchX = panelX + 14 * s;
        const float searchW = 258 * s;
        const bool searchOn = mSearchActive || mPressedControl == ControlSearch;
        if (searchOn)
            addRect(searchX - 1.5f * s, rowY - 1.5f * s,
                    searchW + 3 * s, rowH + 3 * s, accentSoft, 20.5f * s);
        addInset(searchX, rowY, searchW, rowH, 19 * s, s,
                 insetC, edgeDark, edgeLight);
        drawSearchIcon(searchX + 21 * s, rowY + 18 * s, 0.7f * s, mutedC, insetC);
        const float textX = searchX + 42 * s;
        float caretX = textX;
        if (mSearchText[0]) {
            addTextFlow(textX, rowY + 10 * s, bodyFont, mSearchText,
                        searchW - 84 * s, textC);
            caretX += minFloat(estimateTextWidth(mSearchText, bodyFont),
                               searchW - 84 * s);
            drawCloseIcon(searchX + searchW - 20 * s, rowY + 19 * s,
                          0.55f * s, mutedC);
        } else {
            const char* placeholder = "Search songs, artists";
            if (mOnline) {
                if (mOnlineView == ViewPlaylists) placeholder = "Name, or paste a playlist link";
                else if (mOnlineFilter == 1) placeholder = "Search albums";
                else if (mOnlineFilter == 2) placeholder = "Search playlists or paste link";
                else placeholder = "Search, or paste a link";
            }
            addText(textX, rowY + 10 * s, bodyFont, placeholder, mutedC);
        }
        if (mSearchActive && ((mAnimationFrame / 8) & 1) == 0)
            addRect(caretX + 1 * s, rowY + 9 * s, 1.5f * s, 20 * s,
                    accent, 0.75f * s);

        // Source chip: tap to cycle All music -> each folder.
        const float chipX = panelX + 280 * s;
        const float chipW = 140 * s;
        if (mPressedControl == ControlSourceCycle)
            addInset(chipX, rowY, chipW, rowH, 19 * s, s,
                     insetC, edgeDark, edgeLight);
        else
            addRaised(chipX, rowY, chipW, rowH, 19 * s, s,
                      raisedC, edgeDark, edgeLight);
        const char* sourceLabel = "All music";
        if (mOnline) {
            sourceLabel = mOnlineView == ViewPlaylists ? "Playlists"
                        : mOnlineFilter == 1 ? "YT Albums"
                        : mOnlineFilter == 2 ? "YT Lists" : "YT Songs";
        } else if (mActiveTab > 0) {
            const MusicSource* source = mLibrary->source(mActiveTab - 1);
            if (source) sourceLabel = source->label;
        }
        addCircle(chipX + 17 * s, rowY + 19 * s, 4 * s,
                  (mOnline || mActiveTab > 0) ? accent : mutedC);
        addTextFlow(chipX + 30 * s, rowY + 10 * s, bodyFont, sourceLabel,
                    chipW - 58 * s, softC);
        addTriangle(chipX + chipW - 23 * s, rowY + 16 * s,
                    chipX + chipW - 13 * s, rowY + 16 * s,
                    chipX + chipW - 18 * s, rowY + 23 * s, mutedC);

        // Sort chip.
        const float sortX = panelX + 428 * s;
        const float sortW = 118 * s;
        if (mPressedControl == ControlSort)
            addInset(sortX, rowY, sortW, rowH, 19 * s, s,
                     insetC, edgeDark, edgeLight);
        else
            addRaised(sortX, rowY, sortW, rowH, 19 * s, s,
                      raisedC, edgeDark, edgeLight);
        if (mOnline && mOnlineView == ViewList) {
            addTriangle(sortX + 20 * s, rowY + 19 * s, sortX + 27 * s, rowY + 14 * s,
                        sortX + 27 * s, rowY + 24 * s, accent);
            addText(sortX + 36 * s, rowY + 10 * s, bodyFont, "Back", accent);
        } else if (mOnline && mOnlineView == ViewPlaylists) {
            addText(sortX + 22 * s, rowY + 8 * s, bodyFont + 4 * s, "+", accent);
            addText(sortX + 40 * s, rowY + 10 * s, bodyFont, "Create", accent);
        } else if (mOnline) {
            drawSearchIcon(sortX + 22 * s, rowY + 18 * s, 0.6f * s, accent, insetC);
            addText(sortX + 38 * s, rowY + 10 * s, bodyFont,
                    mOnlineSearchState == ytclient::Busy ? "Searching" : "Search",
                    accent);
        } else {
            drawSortIcon(sortX + 18 * s, rowY + 19 * s, 0.6f * s, mutedC);
            const char* sortText = mSortMode == 0 ? "Custom" :
                                   (mSortMode == 1 ? "Title A-Z" : "Artist A-Z");
            addText(sortX + 34 * s, rowY + 10 * s, bodyFont, sortText, softC);
        }
    }

    // --- scrolling song list ----------------------------------------------
    const float listX = panelX + ListX * s;
    const float listY = panelY + ListY * s;
    const float listW = ListW * s;
    const float listH = ListH * s;
    const float rowW = (ListW - ScrollBarGutter) * s;
    addInset(panelX + 10 * s, listY - 5 * s, panelW - 20 * s, listH + 10 * s,
             16 * s, s, insetC, edgeDark, edgeLight);

    const float viewTop = listY;
    const float viewBottom = listY + listH;
    int firstRow = static_cast<int>(mScrollPx / RowPitch);
    if (firstRow < 0) firstRow = 0;
    for (int index = firstRow;
         index < ((mOnline || mShowLyrics) ? 0 : mVisibleCount); ++index) {
        const float top = listY + (static_cast<float>(index) * RowPitch -
                                   mScrollPx) * s;
        if (top >= viewBottom) break;
        const float bottom = top + RowHeight * s;
        if (bottom <= viewTop) continue;
        const int globalIndex = mVisibleIndices[index];
        MusicTrack* mutableTrack = mLibrary->trackMutable(globalIndex);
        const MusicTrack* track = mutableTrack;
        if (!track) continue;
        const bool full = top >= viewTop && bottom <= viewBottom;
        const bool selectedRow = globalIndex == selected;
        const bool pressed = mPressedControl == ControlRowBase + index;

        // Rows that are cut by the list edge only show their background.
        const float clipTop = maxFloat(top, viewTop);
        const float clipBottom = minFloat(bottom, viewBottom);
        if (pressed || selectedRow)
            addRect(listX, clipTop, rowW, clipBottom - clipTop,
                    pressed ? hoverC : selC,
                    minFloat(12 * s, (clipBottom - clipTop) * 0.5f));
        if (!full) continue;
        if (selectedRow && mutableTrack) mMetadata->ensure(*mutableTrack);

        if (selectedRow)
            addRect(listX + 1 * s, top + 10 * s, 3 * s, 24 * s,
                    accent, 1.5f * s);
        const bool hasCover = localCover(mutableTrack, true);
        if (hasCover)
            addImage(listX + 10 * s, top + 4 * s, 36 * s, 36 * s,
                     track->artworkId, 0xFFFFFFFFu);
        if (selectedRow && playing) {
            if (hasCover)
                addRect(listX + 10 * s, top + 4 * s, 36 * s, 36 * s,
                        0xA0000000u, 4 * s);
            for (int bar = 0; bar < 3; ++bar) {
                const float level = clampFloat(mSpectrum[bar], 0.0f, 1.0f);
                const float height = (5.0f + level * 14.0f) * s;
                addRect(listX + (14 + bar * 6) * s,
                        top + 30 * s - height, 3.5f * s, height,
                        accent, 1.5f * s);
            }
        } else if (!hasCover) {
            char number[12]{};
            snprintf(number, sizeof(number), "%d", index + 1);
            addTextCentered(listX + 4 * s, top, 34 * s, RowHeight * s,
                            smallFont, number, selectedRow ? accent : dimC);
        }
        const char* rowTitle = track->title[0] ? track->title : track->name;
        addTextFlow(listX + (hasCover ? 52.0f : 46.0f) * s, top + 6 * s, bodyFont, rowTitle,
                    rowW - (hasCover ? 106.0f : 100.0f) * s, selectedRow ? accent : textC);
        const char* rowArtist = track->artist[0] ? track->artist
                                                 : "Unknown artist";
        addTextFlow(listX + (hasCover ? 52.0f : 46.0f) * s, top + 25 * s, smallFont, rowArtist,
                    rowW - (hasCover ? 106.0f : 100.0f) * s, mutedC);
        drawRowMenuDots(listX + rowW - 24 * s, top, s,
                        mPressedControl == ControlRowMenuBase + index,
                        mStore.inFavourites(track->path) ? accent : mutedC,
                        hoverC);
    }

    // Online results / playlists / playlist contents.
    for (int index = firstRow;
         mOnline && !mShowLyrics && index < mOnlineCount; ++index) {
        const float top = listY + (static_cast<float>(index) * RowPitch -
                                   mScrollPx) * s;
        if (top >= viewBottom) break;
        const float bottom = top + RowHeight * s;
        if (bottom <= viewTop) continue;
        const OnlineItem& item = mOnlineItems[index];
        const bool isSong = item.kind == OiSong || item.kind == OiLocal;
        const bool full = top >= viewTop && bottom <= viewBottom;
        const bool selectedRow = isSong && itemIsPlaying(item);
        const bool loadingRow = isSong && item.kind == OiSong &&
                                mOnlinePendingActive &&
                                strcmp(item.id, mOnlinePending.id) == 0;
        const bool pressed = mPressedControl == ControlRowBase + index;
        const float clipTop = maxFloat(top, viewTop);
        const float clipBottom = minFloat(bottom, viewBottom);
        if (pressed || selectedRow || loadingRow)
            addRect(listX, clipTop, rowW, clipBottom - clipTop,
                    pressed ? hoverC : selC,
                    minFloat(12 * s, (clipBottom - clipTop) * 0.5f));
        if (!full) continue;
        if (selectedRow)
            addRect(listX + 1 * s, top + 10 * s, 3 * s, 24 * s,
                    accent, 1.5f * s);
        char coverId[24]{};
        bool hasCover = false;
        if (item.kind == OiLocal) {
            MusicTrack* localTrack =
                mLibrary->trackMutable(mLibrary->globalIndexForPath(item.id));
            if (localCover(localTrack, true)) {
                copyString(coverId, sizeof(coverId), localTrack->artworkId);
                hasCover = true;
            }
        } else {
            hasCover = coverFor(item, coverId, sizeof(coverId));
        }
        const float textX = listX + (hasCover ? 52.0f : 46.0f) * s;
        const float textW = rowW - (hasCover ? 106.0f : 100.0f) * s;
        if (hasCover)
            addImage(listX + 10 * s, top + 4 * s, 36 * s, 36 * s, coverId, 0xFFFFFFFFu);
        if (selectedRow && playing) {
            if (hasCover)
                addRect(listX + 10 * s, top + 4 * s, 36 * s, 36 * s, 0xA0000000u, 4 * s);
            for (int bar = 0; bar < 3; ++bar) {
                const float level = clampFloat(mSpectrum[bar], 0.0f, 1.0f);
                const float height = (5.0f + level * 14.0f) * s;
                addRect(listX + (14 + bar * 6) * s,
                        top + 30 * s - height, 3.5f * s, height,
                        accent, 1.5f * s);
            }
        } else if (!hasCover) {
            char number[12]{};
            if (item.kind == OiAlbum) snprintf(number, sizeof(number), "ALB");
            else if (item.kind == OiYtList) snprintf(number, sizeof(number), "PL");
            else if (item.kind == OiPlaylistRow)
                snprintf(number, sizeof(number), "%s",
                         item.seconds == 0 ? "FAV"
                         : mStore.isLive(item.seconds) ? "LIVE" : "PL");
            else snprintf(number, sizeof(number), "%d", index + 1);
            addTextCentered(listX + 4 * s, top, 34 * s, RowHeight * s,
                            smallFont, number,
                            (selectedRow || loadingRow || !isSong) ? accent : dimC);
        }
        addTextFlow(textX, top + 6 * s, bodyFont,
                    item.title[0] ? item.title : "Untitled",
                    textW, (selectedRow || loadingRow) ? accent : textC);
        char meta[112]{};
        if (isSong) {
            if (item.seconds > 0)
                snprintf(meta, sizeof(meta), "%s  -  %d:%02d", item.artist,
                         item.seconds / 60, item.seconds % 60);
            else
                snprintf(meta, sizeof(meta), "%s", item.artist);
        } else if (item.kind == OiPlaylistRow) {
            snprintf(meta, sizeof(meta), "%s", item.artist);
        } else if (item.seconds > 0) {
            snprintf(meta, sizeof(meta), "%s  -  %d tracks", item.artist, item.seconds);
        } else {
            snprintf(meta, sizeof(meta), "%s", item.artist);
        }
        addTextFlow(textX, top + 25 * s, smallFont, meta,
                    textW, mutedC);
        const bool fav = isSong && mStore.inFavourites(item.id);
        drawRowMenuDots(listX + rowW - 24 * s, top, s,
                        mPressedControl == ControlRowMenuBase + index,
                        fav ? accent : mutedC, hoverC);
    }

    if (mShowLyrics && mShowChangelog) {
        static const char* const lines[] = {
            "New: play queue. Song \"...\" menu > Play next / Add to queue",
            "New: auto radio keeps similar songs playing (RADIO above shuffle)",
            "World lyrics also work on Minecraft 1.26.71.1",
            "World Lyrics Color (Mint, Rainbow or Custom) in the Mod Menu",
            "Shuffle and Loop moved out of the Mod Menu (still on the player)",
        };
        char heading[40]{};
        snprintf(heading, sizeof(heading), "What's new in %s", ytclient::ModVersion);
        addText(listX + 14 * s, listY + 6 * s, bodyFont + 2 * s, heading, accent);
        for (int i = 0; i < 6; ++i)
            addTextFlow(listX + 14 * s, listY + (32 + i * 20) * s, smallFont,
                        lines[i], listW - 40 * s, i == 0 ? textC : softC);
        addText(listX + 14 * s, listY + (listH / s - 18) * s, smallFont - 1 * s,
                "Tap here to close", dimC);
    } else if (mShowLyrics) {
        const float lx = listX + listW * 0.5f;
        const float lw = listW - 48 * s;
        const float cy = listY + listH * 0.5f;
        addText(listX + 14 * s, listY + 2 * s, smallFont, "LYRICS", mutedC);
        const char* message = nullptr;
        if (!mSnapshot.hasMedia) message = "Play a song to see its lyrics";
        else if (mLyricsState == ytclient::Busy ||
                 mLyricsState == ytclient::Idle) message = "Loading lyrics...";
        else if (mLyricsCount == 0)
            message = mLyricsMessage[0] ? mLyricsMessage : "No synced lyrics found";
        if (message) {
            addLyricLine(lx, cy - 10 * s, bodyFont + 2 * s, message, lw, softC);
        } else {
            int current = -1;
            for (int i = 0; i < mLyricsCount; ++i) {
                if (mLyrics[i].timeMs <= mSnapshot.positionMs + 200) current = i;
                else break;
            }
            for (int offset = -2; offset <= 2; ++offset) {
                const int index = current + offset;
                if (index < 0 || index >= mLyricsCount) continue;
                const bool now = offset == 0;
                const float size = now ? bodyFont + 5 * s : bodyFont + 1 * s;
                const u32 color = now ? accent
                                      : (offset == -1 || offset == 1 ? softC : dimC);
                addLyricLine(lx, cy + offset * 36 * s - size * 0.5f, size,
                             mLyrics[index].text, lw, color);
            }
        }
    } else if (mOnline && mOnlineCount == 0) {
        const bool inList = mOnlineView == ViewList;
        const char* headline = mOnlineFilter == 1 ? "Search albums"
                             : mOnlineFilter == 2 ? "Search playlists"
                             : "Search YouTube Music";
        const char* detail = mOnlineFilter == 0
            ? "Type a song or artist, then tap Search"
            : "Type a name or paste a link, then tap Search";
        if (mOnlineView == ViewPlaylists) {
            headline = "No playlists yet";
            detail = "Type a name (or paste a YouTube playlist link), then tap Create";
        } else if (mOnlineSearchState == ytclient::Busy) {
            headline = inList ? "Loading playlist..." : "Searching...";
            detail = "";
        } else if (mOnlineSearchState == ytclient::Failed) {
            headline = inList ? "Could not load playlist" : "Search failed";
            detail = mOnlineStatus;
        } else if (mOnlineSearchState == ytclient::Done) {
            headline = inList ? "This playlist is empty" : "No results";
            detail = inList ? "Add songs with the ... menu on any song"
                            : "Try another search";
        } else if (mOnlineStatus[0]) {
            headline = "Online unavailable";
            detail = mOnlineStatus;
        }
        addTextCentered(listX, listY + 62 * s, listW, 30 * s, bodyFont + 2 * s,
                        headline, softC);
        addTextFlow(listX + 24 * s, listY + 98 * s, smallFont, detail,
                    listW - 48 * s, mutedC);
    } else if (!mOnline && mVisibleCount == 0 && !mShowLyrics) {
        addTextCentered(listX, listY + 62 * s, listW, 30 * s, bodyFont + 2 * s,
                        mScanRunning ? "Scanning music folders..."
                                     : (mSearchText[0] ? "No matching songs"
                                                       : "No audio found"),
                        softC);
        addTextCentered(listX, listY + 96 * s, listW, 24 * s, smallFont,
                        mSearchText[0] ? "Try another search"
                                       : "Use IMPORT to add songs",
                        mutedC);
    } else if (maxScroll() > 0.5f) {
        const float content = static_cast<float>(listCount()) * RowPitch;
        const float thumbH = minFloat(ListH, maxFloat(28.0f,
                                                      ListH * ListH / content));
        const float thumbY = (ListH - thumbH) * (mScrollPx / maxScroll());
        addRect(listX + listW - 6 * s, listY + thumbY * s, 3 * s,
                thumbH * s, (mScrolling || mFlingVel != 0.0f) ? accent : dimC,
                1.5f * s);
    }

    // --- player strip -----------------------------------------------------
    const float stripX = panelX + PlayerX * s;
    const float stripY = panelY + PlayerY * s;
    if (mGlass)  // darker plate behind the strip so its small text reads well
        addRect(stripX, stripY, PlayerW * s, PlayerH * s,
                dark ? 0x58000000u : 0x18000000u, 18 * s);
    addRaised(stripX, stripY, PlayerW * s, PlayerH * s, 18 * s, s,
              raisedC, edgeDark, edgeLight);

    const MusicTrack* selectedTrack = onlineNow ? nullptr
                                                : mLibrary->track(selected);
    const char* songTitle = onlineNow
        ? mOnlinePlay.title
        : (selectedTrack
            ? (selectedTrack->title[0] ? selectedTrack->title : selectedTrack->name)
            : "Choose a song");
    const char* artist = onlineNow
        ? (mOnlinePlay.artist[0] ? mOnlinePlay.artist : "YouTube Music")
        : (selectedTrack && selectedTrack->artist[0]
            ? selectedTrack->artist : "LeviTunes");
    if (selectedTrack) {
        MusicTrack* mutableTrack = mLibrary->trackMutable(selected);
        if (mutableTrack) mMetadata->ensure(*mutableTrack);
    }

    const float artX = stripX + 10 * s;
    const float artY = stripY + 9 * s;
    const float artSize = 44 * s;
    char nowCover[24]{};
    const bool haveNowCover = onlineNow && coverFor(mOnlinePlay, nowCover, sizeof(nowCover));
    if (haveNowCover) {
        addImage(artX, artY, artSize, artSize, nowCover, 0xFFFFFFFFu);
    } else if (selectedTrack && selectedTrack->metadataState == 2 &&
        selectedTrack->artworkId[0]) {
        addImage(artX, artY, artSize, artSize, selectedTrack->artworkId,
                 0xFFFFFFFFu);
    } else {
        const u32 tile = trackAccent(songTitle);
        addRect(artX, artY, artSize, artSize, tile, 10 * s);
        addCircle(artX + 22 * s, artY + 22 * s, 15 * s,
                  dark ? 0xCC101010u : 0xCCFFFFFFu);
        addCircle(artX + 22 * s, artY + 22 * s, 4.5f * s, tile);
        addCircle(artX + 22 * s, artY + 22 * s, 2 * s,
                  dark ? 0xFF101010u : 0xFFFFFFFFu);
    }
    const bool saveShown = onlineNow && ytclient::hasMediaSupport();
    addTextFlow(stripX + 64 * s, stripY + 9 * s, bodyFont + 1 * s, songTitle,
                (saveShown ? 176.0f : 226.0f) * s, textC);
    if (saveShown) {
        char label[12]{};
        u32 labelColor = accent;
        if (downloadActiveFor(mOnlinePlay.id)) {
            snprintf(label, sizeof(label), "%d%%", mDlLastPercent < 0 ? 0 : mDlLastPercent);
            labelColor = mutedC;
        } else if (downloadedPath(mOnlinePlay.id, nullptr, 0)) {
            snprintf(label, sizeof(label), "SAVED");
            labelColor = dimC;
        } else {
            snprintf(label, sizeof(label), "SAVE");
        }
        addText(stripX + 246 * s, stripY + 10 * s, smallFont - 1 * s, label, labelColor);
    }
    addTextFlow(stripX + 64 * s, stripY + 31 * s, smallFont, artist,
                176 * s, mutedC);
    addText(stripX + 246 * s, stripY + 33 * s, smallFont - 1 * s, "LYRICS",
            mShowLyrics ? accent : dimC);

    {
        const bool radioOn = mConfig->config().autoRadio;
        addText(panelX + (ControlCenterX[0] - 12.0f) * s, stripY + 1 * s, smallFont - 1 * s,
                "RADIO",
                mPressedControl == ControlRadio || radioOn ? accent : dimC);
        if (mQueueCount > 0) {
            char qn[8]{};
            snprintf(qn, sizeof(qn), "%d", mQueueCount);
            addText(panelX + (ControlCenterX[0] + 44.0f) * s, stripY + 1 * s,
                    smallFont - 1 * s, qn, mutedC);
        }
    }
    // Transport controls.
    static const int controlIds[5] = {ControlShuffle, ControlTrackPrev,
                                      ControlPlayPause, ControlTrackNext,
                                      ControlLoop};
    const float controlY = panelY + ControlCenterY * s;
    const bool shuffleOn = mConfig->config().shuffleEnabled;
    const int loopMode = mConfig->config().loopMode;
    for (int i = 0; i < 5; ++i) {
        const float cx = panelX + ControlCenterX[i] * s;
        const float r = ControlRadius[i] * s;
        const bool pressed = mPressedControl == controlIds[i];
        const bool active = (controlIds[i] == ControlShuffle && shuffleOn) ||
                            (controlIds[i] == ControlLoop && loopMode != 0);
        if (controlIds[i] == ControlPlayPause) {
            if (mGlass) {
                addCircle(cx, controlY, r + 5 * s, 0x1A000000u | (accent & 0x00FFFFFFu));
                addCircle(cx, controlY, r + 2.5f * s, 0x30000000u | (accent & 0x00FFFFFFu));
            }
            addCircle(cx + 1 * s, controlY + 2.5f * s, r, mGlass ? 0x30000000u : edgeDark);
            addCircle(cx, controlY, r, pressed ? accentDn : accent);
        } else if (pressed) {
            addCircle(cx, controlY, r, insetC);
        } else if (active) {
            addCircle(cx, controlY, r, accentSoft);
        }
    }
    drawShuffleIcon(panelX + ControlCenterX[0] * s, controlY, 0.7f * s,
                    shuffleOn ? accent : softC);
    drawPreviousIcon(panelX + ControlCenterX[1] * s, controlY, 0.72f * s, softC);
    drawPlayPauseIcon(panelX + ControlCenterX[2] * s, controlY, 0.85f * s,
                      playing, onAccent);
    drawNextIcon(panelX + ControlCenterX[3] * s, controlY, 0.72f * s, softC);
    drawLoopIcon(panelX + ControlCenterX[4] * s, controlY, 0.7f * s, loopMode,
                 loopMode != 0 ? accent : softC);

    // Seek bar with elapsed / total time.
    const float barY = panelY + (PlayerY + 62.0f) * s;
    const float seekX = panelX + SeekX * s;
    const float seekW = SeekW * s;
    const float progress = mSnapshot.durationMs > 0
        ? clampFloat(static_cast<float>(mSnapshot.positionMs) /
                     static_cast<float>(mSnapshot.durationMs), 0.0f, 1.0f)
        : 0.0f;
    char elapsed[16]{};
    char duration[16]{};
    formatTime(mSnapshot.positionMs, elapsed, sizeof(elapsed));
    formatTime(mSnapshot.durationMs, duration, sizeof(duration));
    addText(stripX + 10 * s, barY - 7 * s, smallFont, elapsed, mutedC);
    addText(seekX + seekW + 8 * s, barY - 7 * s, smallFont, duration, mutedC);
    addRect(seekX, barY - 2 * s, seekW, 4 * s, insetC, 2 * s);
    if (progress > 0.0f)
        addRect(seekX, barY - 2 * s, maxFloat(4 * s, seekW * progress),
                4 * s, accent, 2 * s);
    if (mGlass)
        addCircle(seekX + seekW * progress, barY,
                  (mPressedControl == ControlSeek ? 11.0f : 8.5f) * s,
                  0x30000000u | (accent & 0x00FFFFFFu));
    addCircle(seekX + seekW * progress, barY,
              (mPressedControl == ControlSeek ? 7.0f : 5.0f) * s, textC);

    // Volume.
    const int volumePercent = mConfig->config().volumePercent;
    const float volume = volumePercent / 100.0f;
    const float volX = panelX + VolX * s;
    const float volW = VolW * s;
    drawVolumeIcon(panelX + 376 * s, barY, 0.7f * s, volumePercent == 0,
                   mPressedControl == ControlMute ? accent : mutedC);
    addRect(volX, barY - 2 * s, volW, 4 * s, insetC, 2 * s);
    if (volume > 0.0f)
        addRect(volX, barY - 2 * s, volW * volume, 4 * s,
                mPressedControl == ControlVolumeBar ? accent : softC, 2 * s);
    addCircle(volX + volW * volume, barY,
              (mPressedControl == ControlVolumeBar ? 6.0f : 4.0f) * s, textC);

    // "..." popup menu (modal; drawn above everything in the panel).
    if (mMenuOpen && mMenuCount > 0) {
        float mx{}, my{}, mw{}, mh{};
        menuGeometry(panelX, panelY, panelH, s, mx, my, mw, mh);
        addRect(mx + 2 * s, my + 4 * s, mw, mh, dark ? 0x66000000u : 0x33000000u, 14 * s);
        addRaised(mx, my, mw, mh, 14 * s, s, menuC, edgeDark, edgeLight);
        float itemTop = my + 4 * s;
        if (mMenuMode == 1) {
            addText(mx + 14 * s, my + 8 * s, smallFont, "ADD TO PLAYLIST", mutedC);
            itemTop += 22 * s;
        }
        for (int i = 0; i < mMenuCount; ++i) {
            const float iy = itemTop + i * 34 * s;
            if (mPressedControl == ControlMenuItemBase + i)
                addRect(mx + 4 * s, iy, mw - 8 * s, 34 * s, hoverC, 10 * s);
            const int action = mMenuAction[i];
            const u32 color = action == MaDelete ? 0xFFEB5757u
                            : (action == MaFav || action == MaNewPlaylist) ? accent : textC;
            addTextFlow(mx + 16 * s, iy + 9 * s, bodyFont, mMenuLabel[i],
                        mw - 32 * s, color);
        }
    }

    // The floating button is drawn last so it stays on top of the panel.
    drawFloatingButton();

    mApi->submitDrawCommands(ModuleId, strlen(ModuleId), mCommands,
                             static_cast<usize>(mCommandCount));
    mVisible = mCommandCount > 0 ? 1 : 0;
}

// ---------------------------------------------------------------------------
// Online (YouTube Music) source
// ---------------------------------------------------------------------------

void NativeMusicUi::setOnlineStatus(const char* text) {
    snprintf(mOnlineStatus, sizeof(mOnlineStatus), "%s", text ? text : "");
}

bool NativeMusicUi::ensureOnlineReady() {
    if (ytclient::isReady()) return true;
    char why[96]{};
    if (ytclient::init(mConfig->modRoot(), why, sizeof(why))) {
        mOnlineStatus[0] = 0;
        return true;
    }
    char text[112]{};
    snprintf(text, sizeof(text), "%s", why);
    setOnlineStatus(text);
    return false;
}

void NativeMusicUi::submitOnlineSearch() {
    if (mOnlineView == ViewPlaylists) return;
    if (!mSearchText[0]) {
        setOnlineStatus(mOnlineFilter == 0 ? "Type a song or artist first"
                                            : "Type a search first");
        return;
    }
    if (!ensureOnlineReady()) return;
    if (isImportLink(mSearchText)) {
        startImport(mSearchText);
        return;
    }
    if ((mOnlineFilter != 0 || looksLikeLink(mSearchText)) &&
        !ytclient::hasListSupport()) {
        setOnlineStatus("Helper files are outdated: reinstall the .levipack");
        mOnlineSearchState = ytclient::Failed;
        mOnlineCount = 0;
        return;
    }
    if (looksLikeLink(mSearchText)) {
        openRemoteList(mSearchText, "", -1);
        return;
    }
    if (mOnlineView == ViewList) mOnlineView = ViewSearch;
    mListSource = -1;
    if (!ytclient::search(mSearchText, mOnlineFilter)) {
        setOnlineStatus("Could not start the search");
        mOnlineSearchState = ytclient::Failed;
        return;
    }
    mOnlineSearchState = ytclient::Busy;
    mOnlineCount = 0;
    mScrollPx = 0.0f;
    mFlingVel = 0.0f;
    setOnlineStatus("Searching...");
}

void NativeMusicUi::startOnlineItem(const OnlineItem& item) {
    if (!item.id[0]) return;
    if (!ensureOnlineReady()) return;
    if (__atomic_load_n(&mOnlineThreadState, __ATOMIC_ACQUIRE) == 1) {
        setOnlineStatus("Still loading the previous track...");
        return;
    }
    ++mStartSerial;
    // Copy first: `item` may point into mOnlineItems.
    OnlineItem copy = item;
    {
        // A downloaded song plays from its file, no network needed.
        char saved[560]{};
        if (downloadedPath(copy.id, saved, sizeof(saved))) {
            char identity[40]{};
            snprintf(identity, sizeof(identity), "yt:%s", copy.id);
            mOnlinePending = copy;
            mOnlinePendingActive = true;
            mOnlineStreamState = ytclient::Idle;
            launchOnlineThread(saved, identity);
            return;
        }
    }
    if (!ytclient::resolve(copy.id)) {
        setOnlineStatus("Could not start loading the track");
        return;
    }
    mOnlinePending = copy;
    mOnlinePendingActive = true;
    mOnlineStreamState = ytclient::Busy;
    setOnlineStatus("Loading stream...");
}

// Starts the thread that opens `url` (stream or saved file) in the player.
void NativeMusicUi::launchOnlineThread(const char* url, const char* identity) {
    if (url != mOnlineThreadUrl)
        snprintf(mOnlineThreadUrl, sizeof(mOnlineThreadUrl), "%s", url);
    snprintf(mOnlineThreadIdentity, sizeof(mOnlineThreadIdentity), "%s", identity);
    mOnlineLoadStartMs = monotonicMs();
    mLoadTimedOut = false;
    __atomic_store_n(&mOnlineThreadState, 1, __ATOMIC_RELEASE);
    if (pthread_create(&mOnlineThread, nullptr, &NativeMusicUi::onlinePlayThreadMain,
                       this) == 0) {
        mOnlineThreadStarted = true;
        setOnlineStatus(strncmp(url, "http", 4) == 0 ? "Buffering..." : "Opening...");
    } else {
        __atomic_store_n(&mOnlineThreadState, 0, __ATOMIC_RELEASE);
        mOnlinePendingActive = false;
        setOnlineStatus("Could not start playback");
    }
}

void* NativeMusicUi::onlinePlayThreadMain(void*) {
    NativeMusicUi* self = gNativeMusicUi;
    int result = 3;
    if (self) {
        self->mPlayer->setLooping(false);
        result = self->mPlayer->playAs(self->mOnlineThreadUrl,
                                       self->mOnlineThreadIdentity) ? 2 : 3;
    }
    if (self) __atomic_store_n(&self->mOnlineThreadState, result, __ATOMIC_RELEASE);
    return nullptr;
}

// Caller holds mUiBusy.
void NativeMusicUi::pollOnlineUnlocked() {
    bool changed = false;
    if (mRadioPending) { pollRadio(); changed = true; }
    if (mImportActive) { pollImport(); changed = true; }

    const int threadState = __atomic_load_n(&mOnlineThreadState, __ATOMIC_ACQUIRE);
    if (threadState == 2 || threadState == 3) {
        if (mOnlineThreadStarted) {
            pthread_join(mOnlineThread, nullptr);
            mOnlineThreadStarted = false;
        }
        __atomic_store_n(&mOnlineThreadState, 0, __ATOMIC_RELEASE);
        if (threadState == 2) {
            mOnlinePlay = mOnlinePending;
            mPlaybackWasRunning = true;
            mCompletionHandled = false;
            mCompletionIdleFrames = 0;
            mLastPlaybackPositionMs = 0;
            mLastPlaybackDurationMs = 0;
            mOnlineStatus[0] = 0;
            mPlayer->snapshot(mSnapshot);
            // Look up the next song of the list while this one plays.
            for (int i = 0; i + 1 < mOnlineCount; ++i) {
                if (strcmp(mOnlineItems[i].id, mOnlinePending.id) != 0) continue;
                for (int n = i + 1; n < mOnlineCount; ++n)
                    if (mOnlineItems[n].kind == OiSong) {
                        ytclient::prefetch(mOnlineItems[n].id);
                        break;
                    }
                break;
            }
        } else if (mPlayer->takeCancelled()) {
            if (mLoadTimedOut) setOnlineStatus("Stream took too long. Try again");
            else setOnlineStatus("Stopped");
            mLoadTimedOut = false;
            mCompletionHandled = true;
        } else {
            char note[96]{};
            if (ytclient::errorText(note, sizeof(note)) && note[0]) {
                char text[160]{};
                snprintf(text, sizeof(text), "Could not play this track: %s", note);
                setOnlineStatus(text);
            } else {
                setOnlineStatus("Could not play this track (stream refused)");
            }
            mCompletionHandled = true;   // do not auto-advance on a failure
        }
        mOnlinePendingActive = false;
        changed = true;
    }

    if (threadState == 1 && mPlayer->loading() && mOnlineLoadStartMs &&
        monotonicMs() - mOnlineLoadStartMs > LoadTimeoutMs) {
        mLoadTimedOut = true;
        mPlayer->cancelLoad();
    }

    if (mOnlineSearchState == ytclient::Busy ||
        mOnlineStreamState == ytclient::Busy) {
        const ytclient::Status st = ytclient::poll();
        if (mOnlineSearchState == ytclient::Busy && st.search != ytclient::Busy) {
            if (st.search == ytclient::Done) {
                int count = 0;
                for (int i = 0; i < st.resultCount && i < ytclient::MaxResults; ++i) {
                    OnlineItem& item = mOnlineItems[count];
                    int kind = 0;
                    item.thumb[0] = 0;
                    if (ytclient::result(i, item.title, sizeof(item.title),
                                         item.artist, sizeof(item.artist),
                                         item.id, sizeof(item.id), item.seconds,
                                         kind)) {
                        item.kind = kind == ytclient::KindAlbum ? OiAlbum
                                  : kind == ytclient::KindPlaylist ? OiYtList
                                  : OiSong;
                        ytclient::resultThumb(i, item.thumb, sizeof(item.thumb));
                        ++count;
                    }
                }
                mOnlineCount = count;
                // Warm up the top result so pressing play on it starts sooner.
                for (int i = 0; i < count; ++i)
                    if (mOnlineItems[i].kind == OiSong) {
                        ytclient::prefetch(mOnlineItems[i].id);
                        break;
                    }
                mOnlineSearchState = ytclient::Done;
                char text[48]{};
                snprintf(text, sizeof(text), "%d results", count);
                setOnlineStatus(count > 0 ? text : "");
                if (mOnlineView == ViewList) {
                    char title[96]{};
                    if (ytclient::listTitle(title, sizeof(title))) {
                        if (!mListTitle[0] ||
                            strcmp(mListTitle, "YouTube playlist") == 0) {
                            copyString(mListTitle, sizeof(mListTitle), title);
                            // A live playlist saved with the placeholder name
                            // takes the real title once it is known.
                            const playlists::List* stored = mStore.at(mListSource);
                            if (stored && stored->link[0] &&
                                strcmp(stored->name, "YouTube playlist") == 0)
                                mStore.renameList(mListSource, title);
                        }
                    }
                    setOnlineStatus("");   // the header shows "<title> - N songs"
                }
            } else {
                char error[96]{};
                if (!ytclient::errorText(error, sizeof(error)))
                    snprintf(error, sizeof(error), "unknown error");
                mOnlineSearchState = ytclient::Failed;
                setOnlineStatus(error);
            }
            changed = true;
        }
        if (mOnlineStreamState == ytclient::Busy && st.stream != ytclient::Busy) {
            mOnlineStreamState = st.stream;
            char id[16]{};
            ytclient::streamId(id, sizeof(id));
            if (st.stream == ytclient::Done && id[0] &&
                strcmp(id, mOnlinePending.id) == 0 &&
                ytclient::streamUrl(mOnlineThreadUrl, sizeof(mOnlineThreadUrl))) {
                char identity[40]{};
                snprintf(identity, sizeof(identity), "yt:%s", mOnlinePending.id);
                launchOnlineThread(mOnlineThreadUrl, identity);
            } else {
                char error[96]{};
                if (!ytclient::errorText(error, sizeof(error)))
                    snprintf(error, sizeof(error), "no stream available");
                mOnlinePendingActive = false;
                setOnlineStatus(error);
            }
            changed = true;
        }
    }

    pollDownloadsUnlocked(changed);
    {
        const int finished = ytclient::thumbsFinished();
        if (finished != mThumbTick) { mThumbTick = finished; changed = true; }
        if (mNeedRerender) { mNeedRerender = false; changed = true; }
    }

    if (mShowLyrics || lyricsWanted()) {
        const int before = mLyricsState;
        const int countBefore = mLyricsCount;
        updateLyricsFetch();
        pollLyricsUnlocked();
        if (before != mLyricsState || countBefore != mLyricsCount) changed = true;
    }

    if (changed && mOpen && (mPanelShown || lyricsWanted())) renderUnlocked();
}

// Starts a lyrics lookup when the lyrics view is open and the playing track
// differs from the one the current lyrics belong to. Caller holds mUiBusy.
void NativeMusicUi::updateLyricsFetch() {
    if (!mShowLyrics && !lyricsWanted()) return;
    const char* key = mSnapshot.hasMedia ? mSnapshot.path : "";
    if (strcmp(key, mLyricsKey) == 0) return;
    // A freshly started online track: wait until its title/artist are known.
    if (strncmp(key, "yt:", 3) == 0 && strcmp(key + 3, mOnlinePlay.id) != 0)
        return;
    snprintf(mLyricsKey, sizeof(mLyricsKey), "%s", key);
    mLyricsCount = 0;
    mLyricsState = ytclient::Idle;
    mLyricsMessage[0] = 0;
    if (!key[0]) return;

    char artist[96]{};
    char title[160]{};
    int seconds = mSnapshot.durationMs > 0 ? mSnapshot.durationMs / 1000 : 0;
    if (strncmp(key, "yt:", 3) == 0) {
        snprintf(artist, sizeof(artist), "%s", mOnlinePlay.artist);
        snprintf(title, sizeof(title), "%s", mOnlinePlay.title);
        if (seconds <= 0) seconds = mOnlinePlay.seconds;
    } else {
        const MusicTrack* track =
            mLibrary ? mLibrary->track(mLibrary->globalIndexForPath(key))
                     : nullptr;
        if (!track) {
            mLyricsState = ytclient::Failed;
            snprintf(mLyricsMessage, sizeof(mLyricsMessage),
                     "Track not in library");
            return;
        }
        snprintf(title, sizeof(title), "%s",
                 track->title[0] ? track->title : track->name);
        snprintf(artist, sizeof(artist), "%s", track->artist);
    }
    if (!ensureOnlineReady()) {
        mLyricsState = ytclient::Failed;
        snprintf(mLyricsMessage, sizeof(mLyricsMessage), "%s", mOnlineStatus);
        return;
    }
    {
        // Lyrics saved with a download load from disk, no network needed.
        char lrc[560]{};
        if (offlineLyricsPath(key, lrc, sizeof(lrc)) && ytclient::lyricsFromFile(lrc)) {
            mLyricsState = ytclient::Busy;
            return;
        }
    }
    if (!ytclient::lyrics(artist, title, seconds)) {
        mLyricsState = ytclient::Failed;
        snprintf(mLyricsMessage, sizeof(mLyricsMessage),
                 "Could not start the lyrics lookup");
        return;
    }
    mLyricsState = ytclient::Busy;
}

void NativeMusicUi::pollLyricsUnlocked() {
    if (mLyricsState != ytclient::Busy) return;
    const ytclient::LyricsStatus st = ytclient::lyricsPoll();
    if (st.state == ytclient::Busy) return;
    if (st.state == ytclient::Done) {
        int count = 0;
        const int total = st.count < 400 ? st.count : 400;
        for (int i = 0; i < total; ++i) {
            LyricLine& line = mLyrics[count];
            line.text[0] = 0;
            if (ytclient::lyricLine(i, line.text, sizeof(line.text),
                                    line.timeMs))
                ++count;
        }
        mLyricsCount = count;
        mLyricsState = ytclient::Done;
        mLyricsMessage[0] = 0;
        if (count == 0 &&
            !ytclient::lyricsMessage(mLyricsMessage, sizeof(mLyricsMessage)))
            snprintf(mLyricsMessage, sizeof(mLyricsMessage),
                     "No synced lyrics found");
    } else {
        mLyricsCount = 0;
        mLyricsState = ytclient::Failed;
        if (!ytclient::lyricsMessage(mLyricsMessage, sizeof(mLyricsMessage)))
            snprintf(mLyricsMessage, sizeof(mLyricsMessage),
                     "Lyrics unavailable");
    }
}

// Draws one lyric line centred on centerX. It is drawn word by word so the
// rough width estimate can only shift whole words, never split one.
void NativeMusicUi::addLyricLine(float centerX, float y, float size,
                                 const char* text, float maxWidth, u32 color) {
    if (!text || !*text) return;
    char line[96]{};
    snprintf(line, sizeof(line), "%s", text);
    // Drop trailing words until it fits.
    while (estimateTextWidth(line, size) > maxWidth) {
        char* space = strrchr(line, ' ');
        if (!space) break;
        *space = 0;
    }
    // One command for the whole line: no word gaps to estimate.
    addText(centerX - minFloat(estimateTextWidth(line, size), maxWidth) * 0.5f,
            y, size, line, color);
}

// Sine for the 3D drum (the mod does not link libm). x in radians, |x| <= pi.
static float sineApprox(float x) {
    const float pi = 3.14159265f;
    while (x > pi) x -= 2.0f * pi;
    while (x < -pi) x += 2.0f * pi;
    const float ax = x < 0.0f ? -x : x;
    float y = 1.27323954f * x - 0.405284735f * x * ax;
    const float ay = y < 0.0f ? -y : y;
    return 0.225f * (y * ay - y) + y;
}

static u32 withAlpha(u32 color, float alpha) {
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    const u32 a = static_cast<u32>(static_cast<float>(color >> 24) * alpha);
    return (color & 0x00FFFFFFu) | (a << 24);
}

static u32 mixColor(u32 from, u32 to, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    u32 out = 0xFF000000u;
    for (int shift = 0; shift <= 16; shift += 8) {
        const float a = static_cast<float>((from >> shift) & 0xFFu);
        const float b = static_cast<float>((to >> shift) & 0xFFu);
        out |= static_cast<u32>(a + (b - a) * t) << shift;
    }
    return out;
}

// The 3D drum is used when chosen, and also as the fallback when World lyrics
// cannot work on this Minecraft build.
bool NativeMusicUi::lyricsDrum() const {
    if (!mConfig) return false;
    const int style = mConfig->config().lyricsStyle;
    if (style == 1) return true;
    if (style != 2) return false;
    const worldlyrics::State st = worldlyrics::state();
    return st == worldlyrics::Unsupported || st == worldlyrics::Mismatch ||
           st == worldlyrics::HookFailed;
}

bool NativeMusicUi::lyricsAnimating() const {
    return lyricsDrum() && mLyr3dPrev >= 0 && monotonicMs() - mLyr3dStartMs < 340;
}

// Lyrics Style changed in the Mod Menu: start or park the World module.
void NativeMusicUi::onLyricsStyleChanged() {
    const bool world = mConfig && mConfig->config().lyricsStyle == 2;
    if (world) {
        worldlyrics::request(true);
    } else {
        worldlyrics::publish("", false);
        worldlyrics::request(false);
    }
    redraw();
}

// 3D lyrics: the lines sit on a drum that rolls toward the viewer. The line in
// front is large and extruded (stacked darker copies give it thickness); lines
// further round the drum shrink, dim and lose their thickness.
void NativeMusicUi::drawLyrics3d(float x, float y, float w, float h, float s,
                                 int current, const char* hint) {
    const long long now = monotonicMs();
    if (current != mLyr3dCur) {
        mLyr3dPrev = mLyr3dCur;
        mLyr3dCur = current;
        mLyr3dStartMs = now;
    }
    float roll = 0.0f;   // lines still to roll before the current one is in front
    if (mLyr3dPrev >= 0 && current >= 0 && mLyr3dPrev != current &&
        now - mLyr3dStartMs < 340) {
        float t = static_cast<float>(now - mLyr3dStartMs) / 340.0f;
        const float inv = 1.0f - t;
        const float eased = 1.0f - inv * inv * inv;   // ease out
        int jump = current - mLyr3dPrev;
        if (jump > 3) jump = 3;
        if (jump < -3) jump = -3;
        roll = static_cast<float>(jump) * (1.0f - eased);
    }

    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float step = 0.62f;                 // radians between lines
    const float radius = h * 0.50f;
    const float baseSize = maxFloat(13.0f, 22.0f * s);
    const u32 dark = 0xFF06201Au;
    const u32 accent = 0xFF2FB787u;

    if (hint) {
        const float size = baseSize;
        for (int k = 6; k >= 1; --k)
            addLyricLine(cx + k * 0.8f * s, cy - size * 0.5f + k * 1.0f * s, size,
                         hint, w, mixColor(dark, accent, 1.0f - k / 6.0f));
        addLyricLine(cx, cy - size * 0.5f, size, hint, w, 0xFFFFFFFFu);
        return;
    }
    if (current < 0 || mLyricsCount <= 0) return;

    // Back to front, so the front line is drawn last.
    static const int order[7] = {-3, 3, -2, 2, -1, 1, 0};
    for (int o = 0; o < 7; ++o) {
        const int index = current + order[o];
        if (index < 0 || index >= mLyricsCount) continue;
        const float angle = (static_cast<float>(order[o]) + roll) * step;
        const float z = sineApprox(angle + 1.5707963f);       // cos
        if (z < 0.15f) continue;
        const float rise = sineApprox(angle);
        const float z2 = z * z;
        const float size = baseSize * (0.45f + 0.55f * z2);
        const float alpha = z > 1.0f ? 1.0f : z;
        const float lineY = cy + radius * rise - size * 0.5f;
        const char* text = mLyrics[index].text;
        const int layers = static_cast<int>(6.0f * z2 * z2 + 0.5f);
        for (int k = layers; k >= 1; --k) {
            const u32 layer = mixColor(dark, accent, 1.0f - (static_cast<float>(k) - 1.0f) /
                                                        (layers > 1 ? static_cast<float>(layers - 1) : 1.0f));
            addLyricLine(cx + k * 0.8f * s, lineY + k * 1.0f * s, size, text, w,
                         withAlpha(layer, alpha));
        }
        addLyricLine(cx, lineY, size, text, w,
                     withAlpha(order[o] == 0 && roll == 0.0f ? 0xFFFFFFFFu : 0xFFE6F6EFu, alpha));
    }
}

void NativeMusicUi::advanceOnline(int direction, bool fromCompletion) {
    const char* playing = mSnapshot.hasMedia ? mSnapshot.path : "";
    if (!playing[0]) return;
    const bool playingYt = strncmp(playing, "yt:", 3) == 0;
    const int loopMode = mConfig->config().loopMode;
    if (fromCompletion && loopMode == 2) {
        if (playingYt) {
            if (!mOnlinePlay.id[0]) return;
            OnlineItem again = mOnlinePlay;
            startOnlineItem(again);
        } else {
            char path[512]{};
            copyString(path, sizeof(path), playing);
            restartLocal(path);
        }
        return;
    }
    const int count = mOnlineCount;
    int current = listIndexOfPath(playing);
    if (count <= 0) return;
    // The playing track is not in the current list (new search): manual
    // next/previous starts from the list, automatic advance just stops.
    if (current < 0 && fromCompletion) return;
    // Only songs are playable; albums / playlist rows are skipped.
    int songs = 0;
    for (int i = 0; i < count; ++i)
        if (mOnlineItems[i].kind == OiSong || mOnlineItems[i].kind == OiLocal) ++songs;
    if (songs == 0) return;
    if (fromCompletion && songs == 1 && loopMode == 0) return;
    int next = 0;
    if (mConfig->config().shuffleEnabled) {
        next = randomVisibleIndex(count, current < 0 ? 0 : current);
    } else if (current < 0) {
        next = direction < 0 ? count - 1 : 0;
    } else {
        next = current + direction;
        if (next < 0) next = count - 1;
        if (next >= count) {
            if (fromCompletion && loopMode == 0) return;
            next = 0;
        }
    }
    // Step over non-song rows in the travel direction.
    const int step = direction < 0 ? -1 : 1;
    for (int guard = 0; guard < count; ++guard) {
        const int kind = mOnlineItems[next].kind;
        if (kind == OiSong || kind == OiLocal) break;
        next += step;
        if (next < 0) next = count - 1;
        if (next >= count) next = 0;
    }
    OnlineItem item = mOnlineItems[next];
    startListItem(item);
}

void NativeMusicUi::restartLocal(const char* path) {
    mPlayer->setLooping(false);
    const bool started = startPlayback(path);
    mPlaybackWasRunning = started;
    mCompletionHandled = !started;
    mCompletionIdleFrames = 0;
    mLastPlaybackPositionMs = 0;
    mLastPlaybackDurationMs = 0;
    mPlayer->snapshot(mSnapshot);
}

// ---------------------------------------------------------------------------
// Playlists, favourites, albums and the per-row "..." menu
// ---------------------------------------------------------------------------

bool NativeMusicUi::looksLikeLink(const char* text) {
    if (!text) return false;
    return strstr(text, "list=") || strstr(text, "youtube.com/") ||
           strstr(text, "youtu.be/") || strncmp(text, "http", 4) == 0;
}

bool NativeMusicUi::itemMatchesPath(const OnlineItem& item, const char* path) const {
    if (!path || !path[0]) return false;
    if (item.kind == OiLocal) return strcmp(item.id, path) == 0;
    if (item.kind == OiSong)
        return strncmp(path, "yt:", 3) == 0 && strcmp(path + 3, item.id) == 0;
    return false;
}

int NativeMusicUi::listIndexOfPath(const char* path) const {
    for (int i = 0; i < mOnlineCount; ++i)
        if (itemMatchesPath(mOnlineItems[i], path)) return i;
    return -1;
}

bool NativeMusicUi::itemIsPlaying(const OnlineItem& item) const {
    return mSnapshot.hasMedia && itemMatchesPath(item, mSnapshot.path);
}

playlists::Item NativeMusicUi::toStoreItem(const OnlineItem& item) const {
    playlists::Item out{};
    copyString(out.ref, sizeof(out.ref), item.id);
    copyString(out.title, sizeof(out.title), item.title);
    copyString(out.artist, sizeof(out.artist), item.artist);
    out.seconds = item.seconds;
    out.kind = item.kind == OiLocal ? playlists::ItemLocal : playlists::ItemOnline;
    return out;
}

void NativeMusicUi::toast(const char* text) {
    snprintf(mToast, sizeof(mToast), "%s", text ? text : "");
    ++mToastSeq;
    mToastUntilMs = monotonicMs() + 3500;
    mLastBtnSig = -1;   // makes the hidden-panel loop redraw the toast
}

// A small pill on the game screen, used while the panel is closed.
void NativeMusicUi::drawScreenToast() {
    mToastDrawn = false;
    if (!mToast[0] || monotonicMs() >= mToastUntilMs) return;
    mToastDrawn = true;
    const float screenW = static_cast<float>(mViewportWidth);
    const float screenH = static_cast<float>(mViewportHeight);
    const float s = clampFloat(mConfig->config().uiScalePercent / 100.0f, 0.5f, 1.4f);
    const float size = maxFloat(12.0f, 15.0f * s);
    const float w = minFloat(estimateTextWidth(mToast, size) + 32.0f * s, screenW * 0.8f);
    const float h = size + 18.0f * s;
    const float x = (screenW - w) * 0.5f;
    const float y = screenH * 0.12f;
    addRect(x, y, w, h, 0xE61B1E25u, h * 0.5f);
    addTextFlow(x + 16.0f * s, y + 9.0f * s, size, mToast, w - 32.0f * s, 0xFF52E3A4u);
}

// ---- covers -----------------------------------------------------------------

// Returns true when a cover for `item` is registered and can be drawn as
// `imageId`. Starts the download on first sight; later calls pick the file up.
bool NativeMusicUi::coverFor(const OnlineItem& item, char* imageId, usize capacity) {
    if (!ytclient::hasMediaSupport() || !mThumbsDir[0]) return false;
    if (item.kind != OiSong && item.kind != OiAlbum && item.kind != OiYtList) return false;
    if (!item.id[0]) return false;
    char url[256]{};
    if (item.thumb[0]) snprintf(url, sizeof(url), "%s", item.thumb);
    else if (item.kind == OiSong)
        snprintf(url, sizeof(url), "https://i.ytimg.com/vi/%.20s/mqdefault.jpg", item.id);
    else return false;

    const u32 hash = hashText(item.id);
    snprintf(imageId, capacity, "lt_cv_%08x", hash);
    int index = -1;
    for (int i = 0; i < mCoverCount; ++i)
        if (mCovers[i].hash == hash) { index = i; break; }
    if (index < 0) {
        if (mCoverCount < 256) index = mCoverCount++;
        else { index = mCoverNext; mCoverNext = (mCoverNext + 1) % 256; }
        mCovers[index] = CoverEntry{hash, 0, 0, -1};
    }
    CoverEntry& entry = mCovers[index];
    if (entry.state == 1) return true;
    if (entry.state == 2) return false;

    char path[560]{};
    snprintf(path, sizeof(path), "%s/%08x.jpg", mThumbsDir, hash);
    if (!entry.requested) {
        entry.requested = 1;
        if (!fileExists(path)) {
            ytclient::thumbFetch(url, path);
            entry.checkedTick = mThumbTick;
            return false;
        }
    } else if (entry.checkedTick == mThumbTick) {
        return false;                       // nothing finished since the last look
    }
    entry.checkedTick = mThumbTick;
    if (!fileExists(path)) return false;
    if (mCoverBudget <= 0) { mNeedRerender = true; entry.checkedTick = -1; return false; }
    --mCoverBudget;
    if (mMetadata->registerFile(path, imageId, CoverSize)) {
        entry.state = 1;
        return true;
    }
    entry.state = 2;
    return false;
}

// Cover of a local / downloaded song (embedded picture or saved cover file).
bool NativeMusicUi::localCover(MusicTrack* track, bool allowEnsure) {
    if (!track) return false;
    if (track->metadataState == 0 && allowEnsure) {
        if (mEnsureBudget > 0) { --mEnsureBudget; mMetadata->ensure(*track); }
        else mNeedRerender = true;
    }
    return track->metadataState == 2 && track->artworkId[0];
}

// ---- offline downloads ------------------------------------------------------

bool NativeMusicUi::inDownloads(const char* path) const {
    return path && mDownloadsDir[0] &&
           strncmp(path, mDownloadsDir, strlen(mDownloadsDir)) == 0;
}

// Fills `out` with the saved file of a video id; false when not downloaded.
bool NativeMusicUi::downloadedPath(const char* videoId, char* out, usize capacity) const {
    if (!videoId || !videoId[0] || !mDownloadsDir[0] || strlen(videoId) > 20) return false;
    static const char* const extensions[2] = {".m4a", ".mka"};
    for (int i = 0; i < 2; ++i) {
        char path[560]{};
        snprintf(path, sizeof(path), "%s/%s%s", mDownloadsDir, videoId, extensions[i]);
        if (fileExists(path)) {
            if (out && capacity) snprintf(out, capacity, "%s", path);
            return true;
        }
    }
    return false;
}

// The id a download is stored under: the video id, or the file name of a
// downloaded song that is shown as a local track.
void NativeMusicUi::downloadIdOf(const OnlineItem& item, char* out, usize capacity) const {
    out[0] = 0;
    if (item.kind == OiSong) { snprintf(out, capacity, "%s", item.id); return; }
    if (item.kind == OiLocal && inDownloads(item.id)) {
        const char* name = strrchr(item.id, '/');
        name = name ? name + 1 : item.id;
        snprintf(out, capacity, "%s", name);
        char* dot = strrchr(out, '.');
        if (dot) *dot = 0;
    }
}

bool NativeMusicUi::downloadActiveFor(const char* videoId) const {
    if (!videoId || !videoId[0]) return false;
    if (mDlActive && strcmp(mDlCurrent.id, videoId) == 0) return true;
    for (int i = 0; i < mDlQueued; ++i)
        if (strcmp(mDlQueue[i].id, videoId) == 0) return true;
    return false;
}

void NativeMusicUi::queueDownload(const OnlineItem& item) {
    if (item.kind != OiSong || !item.id[0] || strlen(item.id) > 20) return;
    if (!ytclient::hasMediaSupport()) {
        toast("Helper files are outdated: reinstall the .levipack");
        return;
    }
    if (downloadedPath(item.id, nullptr, 0)) { toast("Already downloaded"); return; }
    if (downloadActiveFor(item.id)) { toast("Already downloading"); return; }
    if (mDlQueued >= 8) { toast("Download queue is full"); return; }
    DlJob& job = mDlQueue[mDlQueued++];
    memset(&job, 0, sizeof(job));
    snprintf(job.id, sizeof(job.id), "%s", item.id);
    snprintf(job.title, sizeof(job.title), "%s", item.title);
    snprintf(job.artist, sizeof(job.artist), "%s", item.artist);
    snprintf(job.thumb, sizeof(job.thumb), "%s", item.thumb);
    if (!job.thumb[0])
        snprintf(job.thumb, sizeof(job.thumb),
                 "https://i.ytimg.com/vi/%.20s/mqdefault.jpg", item.id);
    job.seconds = item.seconds;
    char text[72]{};
    snprintf(text, sizeof(text), "Downloading: %.50s", item.title[0] ? item.title : item.id);
    toast(text);
    if (!mDlActive) startNextDownload();
}

void NativeMusicUi::startNextDownload() {
    while (!mDlActive && mDlQueued > 0) {
        mDlCurrent = mDlQueue[0];
        for (int i = 1; i < mDlQueued; ++i) mDlQueue[i - 1] = mDlQueue[i];
        --mDlQueued;
        if (!ensureOnlineReady()) { toast("Online helper is not ready"); continue; }
        mDlLastPercent = 0;
        if (ytclient::download(mDlCurrent.id, mDownloadsDir, mDlCurrent.title,
                               mDlCurrent.artist, mDlCurrent.seconds, mDlCurrent.thumb)) {
            mDlActive = true;
        } else {
            toast("Could not start the download");
        }
    }
}

void NativeMusicUi::pollDownloadsUnlocked(bool& changed) {
    if (!mDlActive) return;
    const ytclient::DownloadStatus st = ytclient::downloadPoll();
    if (st.state == ytclient::Busy) {
        if (st.percent != mDlLastPercent) { mDlLastPercent = st.percent; changed = true; }
        return;
    }
    if (strcmp(st.id, mDlCurrent.id) != 0) return;   // not our job's result yet
    mDlActive = false;
    mDlLastPercent = -1;
    char text[72]{};
    if (st.state == ytclient::Done) {
        snprintf(text, sizeof(text), "Downloaded: %.52s",
                 mDlCurrent.title[0] ? mDlCurrent.title : mDlCurrent.id);
        toast(text);
        requestRescan();          // the new song shows up in the library
    } else {
        snprintf(text, sizeof(text), "Download failed: %.48s",
                 st.error[0] ? st.error : "unknown error");
        toast(text);
    }
    changed = true;
    startNextDownload();
}

void NativeMusicUi::deleteDownload(const OnlineItem& item) {
    char id[24]{};
    downloadIdOf(item, id, sizeof(id));
    if (!id[0]) return;
    static const char* const extensions[7] = {".m4a", ".mka", ".info", ".jpg", ".lrc",
                                              ".m4a.part", ".mka.part"};
    for (int i = 0; i < 7; ++i) {
        char path[560]{};
        snprintf(path, sizeof(path), "%s/%s%s", mDownloadsDir, id, extensions[i]);
        unlink(path);
    }
    toast("Download deleted");
    requestRescan();
}

// Where the saved lyrics of a downloaded song live; false when there are none.
bool NativeMusicUi::offlineLyricsPath(const char* key, char* out, usize capacity) const {
    char path[560]{};
    if (strncmp(key, "yt:", 3) == 0) {
        if (strlen(key + 3) > 20) return false;
        snprintf(path, sizeof(path), "%s/%s.lrc", mDownloadsDir, key + 3);
    } else if (inDownloads(key)) {
        snprintf(path, sizeof(path), "%s", key);
        char* dot = strrchr(path, '.');
        if (!dot) return false;
        snprintf(dot, sizeof(path) - static_cast<usize>(dot - path), ".lrc");
    } else {
        return false;
    }
    if (!fileExists(path)) return false;
    snprintf(out, capacity, "%s", path);
    return true;
}

bool NativeMusicUi::startListItem(const OnlineItem& item) {
    if (item.kind == OiLocal) {
        if (!item.id[0]) return false;
        mListContext = true;
        mSwitchCooldownFrames = 2;
        mPlayer->setLooping(false);
        const bool started = startPlayback(item.id);
        mPlaybackWasRunning = started;
        mCompletionHandled = !started;
        mCompletionIdleFrames = 0;
        mLastPlaybackPositionMs = 0;
        mLastPlaybackDurationMs = 0;
        mPlayer->snapshot(mSnapshot);
        if (!started) toast("Could not play this file (moved or deleted?)");
        return started;
    }
    if (item.kind == OiSong) {
        mListContext = false;
        startOnlineItem(item);
        return true;
    }
    return false;
}

void NativeMusicUi::activateOnlineRow(int row) {
    if (row < 0 || row >= mOnlineCount) return;
    OnlineItem item = mOnlineItems[row];   // the list may be replaced below
    mRadioMode = false;                    // the user picked a song themselves
    if (mOnlineView == ViewList && mListSource == -3 &&
        (item.kind == OiSong || item.kind == OiLocal)) {
        queueRemove(row);                  // jump to it: it leaves the queue
        refreshQueueView();
    }
    if (item.kind == OiSong || item.kind == OiLocal) startListItem(item);
    else if (item.kind == OiAlbum || item.kind == OiYtList)
        openRemoteList(item.id, item.title, -1);
    else if (item.kind == OiPlaylistRow) openStoredList(item.seconds);
}

void NativeMusicUi::buildPlaylistRows() {
    mOnlineCount = 0;
    for (int i = 0; i < mStore.count() && mOnlineCount < ytclient::MaxResults; ++i) {
        const playlists::List* list = mStore.at(i);
        if (!list) continue;
        OnlineItem& item = mOnlineItems[mOnlineCount++];
        memset(&item, 0, sizeof(item));
        item.kind = OiPlaylistRow;
        item.seconds = i;
        copyString(item.title, sizeof(item.title), list->name);
        if (list->link[0]) snprintf(item.artist, sizeof(item.artist), "YouTube playlist (live link)");
        else snprintf(item.artist, sizeof(item.artist), "%d song%s", list->count,
                      list->count == 1 ? "" : "s");
    }
    mOnlineSearchState = ytclient::Done;
}

void NativeMusicUi::showPlaylistsView() {
    mOnline = true;
    mOnlineView = ViewPlaylists;
    mListSource = -1;
    mListTitle[0] = 0;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    buildPlaylistRows();
    setOnlineStatus("");
}

void NativeMusicUi::saveBackState() {
    if (mOnlineView == ViewList) return;          // already have one
    mBackView = mOnlineView;
    mBackCount = mOnlineCount < 20 ? mOnlineCount : 20;
    for (int i = 0; i < mBackCount; ++i) mBackItems[i] = mOnlineItems[i];
    mBackScroll = mScrollPx;
}

void NativeMusicUi::leaveList() {
    mListSource = -1;
    mListTitle[0] = 0;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    // Anything still loading is ignored: its result is never read.
    mOnlineSearchState = ytclient::Done;
    if (mBackView == ViewPlaylists) {
        showPlaylistsView();
        return;
    }
    mOnlineView = ViewSearch;
    mOnlineCount = mBackCount;
    for (int i = 0; i < mBackCount; ++i) mOnlineItems[i] = mBackItems[i];
    mScrollPx = mBackScroll;
    char text[48]{};
    snprintf(text, sizeof(text), "%d results", mOnlineCount);
    setOnlineStatus(mOnlineCount > 0 ? text : "");
    if (mOnlineCount == 0) mOnlineSearchState = ytclient::Idle;
}

void NativeMusicUi::openStoredList(int index) {
    const playlists::List* list = mStore.at(index);
    if (!list) return;
    if (list->link[0]) {
        openRemoteList(list->link, list->name, index);
        return;
    }
    saveBackState();
    mOnlineView = ViewList;
    mListSource = index;
    copyString(mListTitle, sizeof(mListTitle), list->name);
    mOnlineCount = 0;
    for (int i = 0; i < list->count && mOnlineCount < ytclient::MaxResults; ++i) {
        const playlists::Item& src = list->items[i];
        OnlineItem& item = mOnlineItems[mOnlineCount++];
        memset(&item, 0, sizeof(item));
        item.kind = src.kind == playlists::ItemLocal ? OiLocal : OiSong;
        item.seconds = src.seconds;
        copyString(item.id, sizeof(item.id), src.ref);
        copyString(item.title, sizeof(item.title), src.title);
        copyString(item.artist, sizeof(item.artist), src.artist);
    }
    mOnlineSearchState = ytclient::Done;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    setOnlineStatus("");
}

void NativeMusicUi::openRemoteList(const char* link, const char* titleHint,
                                   int sourceIndex) {
    if (!link || !link[0]) return;
    if (!ensureOnlineReady()) return;
    if (!ytclient::hasListSupport()) {
        setOnlineStatus("Helper files are outdated: reinstall the .levipack");
        toast("Helper files are outdated: reinstall the .levipack");
        return;
    }
    saveBackState();
    mOnlineView = ViewList;
    mListSource = sourceIndex;
    copyString(mListTitle, sizeof(mListTitle), titleHint ? titleHint : "");
    if (!ytclient::openList(link)) {
        setOnlineStatus("Could not start loading the playlist");
        mOnlineSearchState = ytclient::Failed;
        mOnlineCount = 0;
        return;
    }
    mOnlineSearchState = ytclient::Busy;
    mOnlineCount = 0;
    mScrollPx = 0.0f; mFlingVel = 0.0f; mPage = 0;
    setOnlineStatus("Loading playlist...");
}

void NativeMusicUi::createPlaylistFromSearch() {
    // The search box doubles as the name / link field of the Playlists tab.
    char text[sizeof(mSearchText)]{};
    copyString(text, sizeof(text), mSearchText);
    usize len = strlen(text);
    while (len > 0 && text[len - 1] == ' ') text[--len] = 0;
    if (isImportLink(text)) {
        startImport(text);
        return;
    }
    const bool isLink = looksLikeLink(text);
    const int index = mStore.create(isLink ? "YouTube playlist" : text,
                                    isLink ? text : "");
    if (index < 0) {
        char message[48]{};
        snprintf(message, sizeof(message), "Playlist limit reached (%d)",
                 playlists::MaxLists);
        toast(message);
        return;
    }
    mSearchText[0] = 0;
    markFilterDirty();
    buildPlaylistRows();
    if (isLink) {
        toast("Live playlist added, loading...");
        openStoredList(index);
    } else {
        const playlists::List* list = mStore.at(index);
        char message[72]{};
        snprintf(message, sizeof(message), "Created \"%s\"", list ? list->name : "playlist");
        toast(message);
    }
}

bool NativeMusicUi::rowItem(int row, OnlineItem& out) const {
    memset(&out, 0, sizeof(out));
    if (mOnline) {
        if (row < 0 || row >= mOnlineCount) return false;
        out = mOnlineItems[row];
        return true;
    }
    if (row < 0 || row >= mVisibleCount) return false;
    const MusicTrack* track = mLibrary->track(mVisibleIndices[row]);
    if (!track) return false;
    out.kind = OiLocal;
    copyString(out.id, sizeof(out.id), track->path);
    copyString(out.title, sizeof(out.title), track->title[0] ? track->title : track->name);
    copyString(out.artist, sizeof(out.artist), track->artist);
    return true;
}

void NativeMusicUi::openMenuForRow(int row) {
    if (!rowItem(row, mMenuItem)) return;
    mMenuRow = row;
    mMenuMode = 0;
    mMenuPage = 0;
    mMenuOpen = true;
    buildMenu();
}

void NativeMusicUi::closeMenu() {
    mMenuOpen = false;
    mMenuCount = 0;
    mMenuMode = 0;
    mMenuPage = 0;
}

void NativeMusicUi::buildMenu() {
    mMenuCount = 0;
    auto add = [&](const char* label, int action, int arg = 0) {
        if (mMenuCount >= 8) return;
        snprintf(mMenuLabel[mMenuCount], sizeof(mMenuLabel[0]), "%s", label);
        mMenuAction[mMenuCount] = action;
        mMenuArg[mMenuCount] = arg;
        ++mMenuCount;
    };
    const OnlineItem& item = mMenuItem;
    if (mMenuMode == 1) {
        // Choose a playlist for the song (Favourites has its own action).
        add("+ New playlist", MaNewPlaylist);
        int shown = 0, seen = 0;
        for (int i = 1; i < mStore.count(); ++i) {
            if (mStore.isLive(i)) continue;
            if (seen++ < mMenuPage * 4) continue;
            if (shown >= 4) { add("More...", MaMore); break; }
            add(mStore.at(i)->name, MaAddTo, i);
            ++shown;
        }
        return;
    }
    if (item.kind == OiSong || item.kind == OiLocal) {
        if (mOnlineView == ViewList && mListSource == -3)
            add("Remove from queue", MaRemoveQueue, mMenuRow);
        else {
            add("Play next", MaPlayNext);
            add("Add to queue", MaAddQueue);
        }
        const bool fav = mStore.inFavourites(item.id);
        add(fav ? "Remove from favourites" : "Add to favourites", MaFav);
        add("Add to playlist...", MaChoose);
        if (item.kind == OiSong && item.artist[0]) add("More from this artist", MaArtist);
        {
            char dlId[24]{};
            downloadIdOf(item, dlId, sizeof(dlId));
            if (item.kind == OiSong && ytclient::hasMediaSupport() &&
                !downloadedPath(item.id, nullptr, 0) && !downloadActiveFor(item.id))
                add("Download for offline", MaDownload);
            else if (dlId[0] && (item.kind == OiLocal ||
                                 downloadedPath(item.id, nullptr, 0)))
                add("Delete download", MaDeleteDownload);
        }
        if (mOnline && mOnlineView == ViewList && mListSource >= 0 &&
            !mStore.isLive(mListSource))
            add("Remove from this playlist", MaRemoveFromList, mMenuRow);
        if (mOnline && mOnlineView == ViewList && mListSource == -1 && mOnlineCount > 1)
            add("Copy list to my playlists", MaCopyList);
        if (mQueueCount > 0 && !(mOnlineView == ViewList && mListSource == -3)) {
            char label[44]{};
            snprintf(label, sizeof(label), "View queue (%d)", mQueueCount);
            add(label, MaViewQueue);
        }
    } else if (item.kind == OiAlbum || item.kind == OiYtList) {
        add("Open", MaOpen);
        add("Save as live playlist", MaSaveLive);
    } else if (item.kind == OiPlaylistRow) {
        add("Open", MaOpen);
        if (item.seconds > 0) {
            add("Rename (name in search box)", MaRename);
            add("Delete playlist", MaDelete);
        }
    }
}

void NativeMusicUi::activateMenu(int slot) {
    if (slot < 0 || slot >= mMenuCount) { closeMenu(); renderUnlocked(); return; }
    const int action = mMenuAction[slot];
    const int arg = mMenuArg[slot];
    OnlineItem item = mMenuItem;
    char message[96]{};
    switch (action) {
    case MaFav: {
        const bool now = mStore.toggleFavourite(toStoreItem(item));
        toast(now ? "Added to favourites" : "Removed from favourites");
        if (!now && mOnline && mOnlineView == ViewList && mListSource == 0) {
            // Viewing Favourites: drop the row straight away.
            openStoredList(0);
        }
        closeMenu();
        break;
    }
    case MaPlayNext:
    case MaAddQueue:
        if (queuePush(item, action == MaPlayNext)) {
            snprintf(message, sizeof(message), action == MaPlayNext
                     ? "Plays next (%d in queue)" : "Added to queue (%d)", mQueueCount);
            toast(message);
        } else {
            toast("Queue is full");
        }
        closeMenu();
        break;
    case MaCopyList:
        closeMenu();
        copyListToPlaylist();
        break;
    case MaViewQueue:
        closeMenu();
        openQueueView();
        break;
    case MaRemoveQueue:
        queueRemove(arg);
        refreshQueueView();
        toast("Removed from queue");
        closeMenu();
        break;
    case MaChoose:
        mMenuMode = 1;
        mMenuPage = 0;
        buildMenu();
        renderUnlocked();
        return;
    case MaMore:
        ++mMenuPage;
        buildMenu();
        if (mMenuCount <= 1) { mMenuPage = 0; buildMenu(); }
        renderUnlocked();
        return;
    case MaNewPlaylist: {
        const char* name = mSearchText[0] && !looksLikeLink(mSearchText) ? mSearchText : "";
        const int index = mStore.create(name, "");
        if (index < 0) { toast("Playlist limit reached"); closeMenu(); break; }
        const int added = mStore.add(index, toStoreItem(item));
        snprintf(message, sizeof(message), added == 1 ? "Added to \"%s\"" : "Could not add to \"%s\"",
                 mStore.at(index)->name);
        toast(message);
        closeMenu();
        break;
    }
    case MaAddTo: {
        const int result = mStore.add(arg, toStoreItem(item));
        const playlists::List* list = mStore.at(arg);
        if (result == 1) snprintf(message, sizeof(message), "Added to \"%s\"", list ? list->name : "playlist");
        else if (result == 0) snprintf(message, sizeof(message), "Already in \"%s\"", list ? list->name : "playlist");
        else snprintf(message, sizeof(message), "Could not add (playlist full or path too long)");
        toast(message);
        closeMenu();
        break;
    }
    case MaArtist:
        closeMenu();
        copyString(mSearchText, sizeof(mSearchText), item.artist);
        mOnlineFilter = 1;
        mOnlineView = ViewSearch;
        submitOnlineSearch();
        break;
    case MaDownload:
        closeMenu();
        queueDownload(item);
        break;
    case MaDeleteDownload:
        closeMenu();
        deleteDownload(item);
        break;
    case MaRemoveFromList:
        if (mListSource >= 0 && mStore.removeItem(mListSource, arg)) {
            toast("Removed from playlist");
            const float keepScroll = mScrollPx;
            openStoredList(mListSource);
            mScrollPx = keepScroll;
            clampScroll();
        }
        closeMenu();
        break;
    case MaOpen:
        closeMenu();
        activateOnlineRow(mMenuRow);
        break;
    case MaSaveLive: {
        const int index = mStore.create(item.title, item.id);
        if (index < 0) toast("Playlist limit reached");
        else {
            snprintf(message, sizeof(message), "Saved \"%s\" to Playlists", item.title);
            toast(message);
        }
        closeMenu();
        break;
    }
    case MaRename:
        if (mSearchText[0] && mStore.renameList(item.seconds, mSearchText)) {
            toast("Renamed");
            mSearchText[0] = 0;
            markFilterDirty();
            buildPlaylistRows();
        } else {
            toast("Type the new name in the search box first");
        }
        closeMenu();
        break;
    case MaDelete:
        if (mMenuArg[slot] == 0) {
            // Ask for a second tap before deleting.
            mMenuArg[slot] = 1;
            snprintf(mMenuLabel[slot], sizeof(mMenuLabel[0]), "Tap again to delete");
            renderUnlocked();
            return;
        }
        if (mStore.remove(item.seconds)) {
            toast("Playlist deleted");
            buildPlaylistRows();
            clampScroll();
        }
        closeMenu();
        break;
    default:
        closeMenu();
        break;
    }
    renderUnlocked();
}

void NativeMusicUi::menuGeometry(float panelX, float panelY, float panelH,
                                 float scale, float& x, float& y, float& w,
                                 float& h) const {
    w = 214.0f * scale;
    h = (8.0f + (mMenuMode == 1 ? 22.0f : 0.0f) + mMenuCount * 34.0f) * scale;
    x = panelX + (ListX + ListW - ScrollBarGutter - 214.0f - 4.0f) * scale;
    const float listY = panelY + ListY * scale;
    const float rowTop = listY + (static_cast<float>(mMenuRow) * RowPitch - mScrollPx) * scale;
    y = rowTop + 30.0f * scale;
    const float minY = panelY + 56.0f * scale;
    const float maxY = panelY + panelH - h - 8.0f * scale;
    if (y > maxY) y = maxY;
    if (y < minY) y = minY;
}

// ---------------------------------------------------------------------------
// Floating headphone button
// ---------------------------------------------------------------------------

void NativeMusicUi::calculateButtonLayout(float& x, float& y, float& d) {
    const float screenW = static_cast<float>(mViewportWidth);
    const float screenH = static_cast<float>(mViewportHeight);
    const float scale = clampFloat(
        mConfig->config().uiScalePercent / 100.0f, 0.5f, 1.4f);
    d = maxFloat(56.0f, 68.0f * scale);
    if (!mBtnPositionValid) {
        if (mConfig->config().uiButtonPositionSaved) {
            mBtnX = static_cast<float>(mConfig->config().uiButtonX);
            mBtnY = static_cast<float>(mConfig->config().uiButtonY);
        } else {
            // Default: right edge, below the launcher's own round button.
            mBtnX = screenW * 0.957f - d * 0.5f;
            mBtnY = screenH * 0.26f - d * 0.5f;
        }
        mBtnPositionValid = true;
    }
    mBtnX = clampFloat(mBtnX, 0.0f, maxFloat(0.0f, screenW - d));
    mBtnY = clampFloat(mBtnY, 0.0f, maxFloat(0.0f, screenH - d));
    x = mBtnX;
    y = mBtnY;
}

void NativeMusicUi::saveButtonPosition() {
    mConfig->saveButtonPosition(static_cast<int>(mBtnX),
                                static_cast<int>(mBtnY), true);
}

void NativeMusicUi::drawHeadphoneIcon(float cx, float cy, float s, u32 color) {
    // Headband: upper half circle (radius 11) as 8 rounded segments.
    static const float cosv[9] = {-1.0f, -0.9239f, -0.7071f, -0.3827f, 0.0f,
                                  0.3827f, 0.7071f, 0.9239f, 1.0f};
    static const float sinv[9] = {0.0f, 0.3827f, 0.7071f, 0.9239f, 1.0f,
                                  0.9239f, 0.7071f, 0.3827f, 0.0f};
    const float R = 11.0f * s;
    const float top = cy - 1.0f * s;          // icon is ~23 units tall
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i < 9; ++i) {
        const float x = cx + R * cosv[i];
        const float y = top - R * sinv[i] + 1.0f * s;
        addCircle(x, y, 1.6f * s, color);
        if (i > 0) addLine(px, py, x, y, 3.2f * s, color);
        px = x;
        py = y;
    }
    // Ear cups.
    addRect(cx - R - 3.6f * s, top + 0.5f * s, 7.2f * s, 11.0f * s, color,
            3.2f * s);
    addRect(cx + R - 3.6f * s, top + 0.5f * s, 7.2f * s, 11.0f * s, color,
            3.2f * s);
}

void NativeMusicUi::drawFloatingButton() {
    if (!mConfig || !mConfig->config().showFloatingButton) return;
    if (mDexOn) return;   // the Dex UI draws its own button (Android view)
    float bx{}, by{}, d{};
    calculateButtonLayout(bx, by, d);
    const bool dark = useDarkTheme();
    const float r = d * 0.5f;
    const float cx = bx + r;
    const float cy = by + r;
    const bool active = mPanelShown != 0;

    const u32 faceC   = dark ? 0xF21B1E25u : 0xF2E9ECF2u;
    const u32 ringC   = dark ? 0x30FFFFFFu : 0x40000000u;
    const u32 shadowC = dark ? 0x66000000u : 0x33000000u;
    const u32 textC   = dark ? 0xFFF2F4F8u : 0xFF1B1E25u;
    const u32 accent  = dark ? 0xFF52E3A4u : 0xFF12A56Eu;
    const u32 pressC  = dark ? 0x26FFFFFFu : 0x26000000u;

    addCircle(cx + 1.5f, cy + 3.0f, r + 1.0f, shadowC);
    addCircle(cx, cy, r, ringC);
    addCircle(cx, cy, r - 1.5f, faceC);
    if (mBtnPressed) addCircle(cx, cy, r - 1.5f, pressC);
    drawHeadphoneIcon(cx, cy + d * 0.02f, d * 0.02f,
                      active ? accent : textC);
    // Small dot when music is playing while the panel is hidden.
    if (!active && mSnapshot.playing)
        addCircle(cx + r * 0.62f, cy - r * 0.62f, d * 0.085f, accent);
}

bool NativeMusicUi::handleButtonTouch(int action, int pointerId,
                                      float x, float y) {
    if (!mConfig || !mConfig->config().showFloatingButton) return false;
    if (__atomic_load_n(&mDexOn, __ATOMIC_ACQUIRE) != 0) return false;   // the Android-view button takes the touches
    const bool isDown = action == 0 || action == 5;
    // Fast path without locking: only a finger-down can start a button
    // gesture, afterwards only that pointer's events matter.
    if (!isDown && (mBtnPointerId < 0 ||
                    (action != 3 && pointerId != mBtnPointerId)))
        return false;

    ScopedUiBusy guard(&mUiBusy, true);
    if (!mOpen) return false;
    float bx{}, by{}, d{};
    calculateButtonLayout(bx, by, d);
    const float r = d * 0.5f;
    const float cx = bx + r;
    const float cy = by + r;
    const float dx = x - cx;
    const float dy = y - cy;
    const bool inside = dx * dx + dy * dy <= r * r * 1.21f;

    if (isDown) {
        if (mBtnPointerId >= 0 || !inside) return false;
        mBtnPointerId = pointerId;
        mBtnPressed = true;
        mBtnMoved = false;
        mBtnDownX = x;
        mBtnDownY = y;
        mBtnDragOffX = x - bx;
        mBtnDragOffY = y - by;
        renderUnlocked();
        return true;
    }
    if (mBtnPointerId < 0) return false;

    if (action == 3) {   // cancelled: forget the gesture, let others see it
        const bool moved = mBtnMoved;
        mBtnPointerId = -1;
        mBtnPressed = false;
        mBtnMoved = false;
        if (moved) saveButtonPosition();
        renderUnlocked();
        return false;
    }
    if (pointerId != mBtnPointerId) return false;

    if (action == 2) {
        const float mx = x - mBtnDownX;
        const float my = y - mBtnDownY;
        const float threshold = maxFloat(12.0f, d * 0.2f);
        if (!mBtnMoved && mx * mx + my * my > threshold * threshold)
            mBtnMoved = true;
        if (mBtnMoved) {
            mBtnX = x - mBtnDragOffX;
            mBtnY = y - mBtnDragOffY;
            renderUnlocked();
        }
        return true;
    }
    if (action == 1 || action == 6) {
        const bool moved = mBtnMoved;
        mBtnPointerId = -1;
        mBtnPressed = false;
        mBtnMoved = false;
        if (moved) {
            saveButtonPosition();
            renderUnlocked();
        } else if (inside) {
            setPanelShownUnlocked(mPanelShown == 0);
        } else {
            renderUnlocked();
        }
        return true;
    }
    return true;
}

// Caller holds mUiBusy.
void NativeMusicUi::setPanelShownUnlocked(bool shown) {
    if (!mOpen) return;
    if (shown == (mPanelShown != 0)) {
        renderUnlocked();
        return;
    }
    if (!shown) {
        if (mPanelPositionValid) savePanelUiState();
        setSearchActive(false);
        closeMenu();
        mPanelShown = 0;
        mVisible = 0;
        mDragging = false;
        mDragPointerId = -1;
        mPressedControl = 0;
        mScrollTouching = false;
        mScrolling = false;
        mScrollPointerId = -1;
        mFlingVel = 0.0f;
        mCapturedPointerMask = 0;
        mLastBtnSig = -1;
    } else {
        mPanelShown = 1;
        refreshViewport();
        mPlayer->snapshot(mSnapshot);
        mLastUiSig = -1;
        markFilterDirty();
    }
    renderUnlocked();
}

void NativeMusicUi::onFloatingButtonSettingChanged() {
    ScopedUiBusy guard(&mUiBusy, true);
    if (!mOpen) return;
    mLastBtnSig = -1;
    // Without the button there would be no way to bring a hidden panel back.
    if (!mConfig->config().showFloatingButton && !mPanelShown) {
        setPanelShownUnlocked(true);
        return;
    }
    renderUnlocked();
}

// ---------------------------------------------------------------------------
// On-screen lyrics overlay
// ---------------------------------------------------------------------------

bool NativeMusicUi::lyricsWanted() const {
    return mOpen && mConfig && mConfig->config().showLyricsOverlay;
}

// Last line whose timestamp has been reached (with a small lookahead).
int NativeMusicUi::currentLyricIndex() const {
    int current = -1;
    if (mLyricsState != ytclient::Done) return current;
    for (int i = 0; i < mLyricsCount; ++i) {
        if (mLyrics[i].timeMs <= mSnapshot.positionMs + 200) current = i;
        else break;
    }
    return current;
}

void NativeMusicUi::calculateLyricsLayout(float& x, float& y, float& w,
                                          float& h, float& s) {
    const float screenW = static_cast<float>(mViewportWidth);
    const float screenH = static_cast<float>(mViewportHeight);
    s = clampFloat(mConfig->config().uiScalePercent / 100.0f, 0.5f, 1.4f);
    w = minFloat(screenW * 0.62f, 1000.0f * s);
    h = (lyricsDrum() ? 112.0f : 52.0f) * s;
    if (!mLyrPositionValid) {
        if (mConfig->config().uiLyricsPositionSaved) {
            mLyrX = static_cast<float>(mConfig->config().uiLyricsX);
            mLyrY = static_cast<float>(mConfig->config().uiLyricsY);
        } else {
            // Default: centred, just above the hearts/hotbar.
            mLyrX = (screenW - w) * 0.5f;
            mLyrY = screenH * 0.72f - h;
        }
        mLyrPositionValid = true;
    }
    mLyrX = clampFloat(mLyrX, 0.0f, maxFloat(0.0f, screenW - w));
    mLyrY = clampFloat(mLyrY, 0.0f, maxFloat(0.0f, screenH - h));
    x = mLyrX;
    y = mLyrY;
}

void NativeMusicUi::drawLyricsOverlay() {
    if (!lyricsWanted()) {
        if (worldlyrics::state() != worldlyrics::Idle) worldlyrics::publish("", false);
        return;
    }
    float x{}, y{}, w{}, h{}, s{};
    calculateLyricsLayout(x, y, w, h, s);
    const bool editMode = mPanelShown != 0;
    const bool dragging = mLyrPointerId >= 0;

    const int current = currentLyricIndex();
    const char* first = nullptr;
    const char* second = nullptr;
    const char* hint = nullptr;
    if (mLyricsState == ytclient::Done && mLyricsCount > 0) {
        if (current >= 0) first = mLyrics[current].text;
        if (current + 1 < mLyricsCount) second = mLyrics[current + 1].text;
    } else if (editMode) {
        hint = !mSnapshot.hasMedia ? "Lyrics appear here"
             : (mLyricsState == ytclient::Busy ||
                mLyricsState == ytclient::Idle)
                   ? "Loading lyrics..." : "No synced lyrics for this song";
    }

    if (editMode) {
        // Faint frame so the draggable area is visible while arranging.
        addRect(x, y, w, h, dragging ? 0x5052E3A4u : 0x30FFFFFFu, 8.0f * s);
    }

    if (mConfig->config().lyricsStyle == 2) {
        // World lyrics: the module draws the line inside the game. The flat
        // lyrics only show while it cannot (menus, loading, or no support).
        worldlyrics::setColor(mConfig->config().worldColorMode,
                              mConfig->config().worldColorRgb);
        worldlyrics::setGlow(mConfig->config().worldGlow);
        worldlyrics::publish(first ? first : "", mSnapshot.playing);
        if (worldlyrics::state() == worldlyrics::Ready && worldlyrics::inWorld() &&
            worldlyrics::drawing())
            return;
        // Small status line so a screenshot shows why the blocks are missing.
        char note[96];
        snprintf(note, sizeof(note), "World lyrics: %s", worldlyrics::status());
        addText(x + 4.0f * s, y + h - 14.0f * s, maxFloat(9.0f, 11.0f * s), note, 0xCCFFD27Fu);
    }
    if (lyricsDrum()) {
        drawLyrics3d(x, y, w, h, s, mLyricsState == ytclient::Done ? current : -1, hint);
        return;
    }

    const float cx = x + w * 0.5f;
    const float curSize = maxFloat(12.0f, 20.0f * s);
    const float nextSize = maxFloat(10.0f, 15.0f * s);
    const u32 shadow = 0xC0000000u;
    const u32 curColor = 0xFFFFFFFFu;
    const u32 nextColor = 0x99FFFFFFu;
    const float pad = 2.0f * s;
    if (hint) {
        addLyricLine(cx + 1.2f, y + pad + 1.2f, curSize, hint, w, shadow);
        addLyricLine(cx, y + pad, curSize, hint, w, curColor);
        return;
    }
    if (first) {
        addLyricLine(cx + 1.2f, y + pad + 1.2f, curSize, first, w, shadow);
        addLyricLine(cx, y + pad, curSize, first, w, curColor);
    }
    if (second) {
        const float ny = y + pad + curSize + 6.0f * s;
        addLyricLine(cx + 1.0f, ny + 1.0f, nextSize, second, w, shadow);
        addLyricLine(cx, ny, nextSize, second, w, nextColor);
    }
}

// Dragging is only possible while the panel is open, so the transparent
// overlay never swallows taps meant for the game. The panel wins any overlap.
bool NativeMusicUi::handleLyricsTouch(int action, int pointerId,
                                      float x, float y) {
    if (!mConfig || !mConfig->config().showLyricsOverlay) return false;
    const bool isDown = action == 0 || action == 5;
    if (!isDown && (mLyrPointerId < 0 ||
                    (action != 3 && pointerId != mLyrPointerId)))
        return false;
    if (isDown && __atomic_load_n(&mPanelShown, __ATOMIC_ACQUIRE) == 0)
        return false;

    ScopedUiBusy guard(&mUiBusy, true);
    if (!mOpen) return false;
    float lx{}, ly{}, lw{}, lh{}, s{};
    calculateLyricsLayout(lx, ly, lw, lh, s);

    if (isDown) {
        if (!mPanelShown || mLyrPointerId >= 0) return false;
        if (x >= mPanelX && y >= mPanelY && x <= mPanelX + mPanelW &&
            y <= mPanelY + mPanelH) return false;   // panel has priority
        if (x < lx || y < ly || x > lx + lw || y > ly + lh) return false;
        mLyrPointerId = pointerId;
        mLyrDragOffX = x - lx;
        mLyrDragOffY = y - ly;
        renderUnlocked();
        return true;
    }
    if (action == 3) {
        mLyrPointerId = -1;
        mConfig->saveLyricsPosition(static_cast<int>(mLyrX),
                                    static_cast<int>(mLyrY), true);
        renderUnlocked();
        return false;
    }
    if (action == 2) {
        mLyrX = x - mLyrDragOffX;
        mLyrY = y - mLyrDragOffY;
        renderUnlocked();
        return true;
    }
    if (action == 1 || action == 6) {
        mLyrPointerId = -1;
        mConfig->saveLyricsPosition(static_cast<int>(mLyrX),
                                    static_cast<int>(mLyrY), true);
        renderUnlocked();
        return true;
    }
    return true;
}

void NativeMusicUi::drawRowMenuDots(float centerX, float rowTop, float scale,
                                    bool pressed, u32 color, u32 hoverColor) {
    if (pressed)
        addRect(centerX - 14 * scale, rowTop + 4 * scale, 28 * scale,
                36 * scale, hoverColor, 10 * scale);
    for (int i = 0; i < 3; ++i)
        addCircle(centerX, rowTop + (14 + i * 8) * scale, 2.2f * scale, color);
}
