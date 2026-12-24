#pragma once

#include "AndroidMediaPlayer.hpp"
#include "LeviAbi.hpp"
#include "MediaMetadata.hpp"
#include "MusicLibrary.hpp"
#include "Playlists.hpp"
#include "UiDexBridge.hpp"
#include "VanillaUiAssets.hpp"
#include "YtClient.hpp"

class ConfigManager;

class NativeMusicUi {
public:
    bool initialize(leviabi::Api* api, ConfigManager* config,
                    MusicLibrary* library, AndroidMediaPlayer* player,
                    MediaMetadata* metadata, VanillaUiAssets* assets);
    void shutdown();
    void handleModuleToggle(bool enabled);
    void forceDisabledDefault();
    void refresh();
    void redraw();
    bool isOpen() const { return mOpen != 0; }
    // Called after the "Show floating button" setting changed.
    void onFloatingButtonSettingChanged();
    void onLyricsStyleChanged();
    // Opens the "What's new" card the next time the panel is shown.
    void showChangelog();

private:
    static bool touchThunk(int action, int pointerId, float x, float y);
    static bool keyThunk(int keyCode, unsigned int unicodeChar, bool isKeyDown);
    static bool textThunk(const char* text, usize size);
    static void* animationThreadThunk(void* self);

    bool onTouch(const leviabi::TouchEvent& event);
    bool onKey(int keyCode, unsigned int unicodeChar, bool isKeyDown);
    bool onText(const char* text, usize size);
    void renderUnlocked();
    void refreshUnlocked();
    void rescanLibraryPreservingState();   // asks for a background rescan
    void requestRescan();
    void applyScannedLibrary();
    void finishScan();
    void scanWorker();
    static void* scanThreadThunk(void* self);
    void tickPlaybackUnlocked();
    void startAnimationThread();
    void stopAnimationThread();
    void initializeSettingsEntries();
    void setOpenInternal(bool open, bool showPanel = true);
    // Floating headphone button (shows/hides the panel).
    bool handleButtonTouch(int action, int pointerId, float x, float y);
    void calculateButtonLayout(float& x, float& y, float& diameter);
    void drawFloatingButton();
    void drawHeadphoneIcon(float centerX, float centerY, float scale,
                           u32 color);
    void setPanelShownUnlocked(bool shown);
    void saveButtonPosition();
    // On-screen lyrics overlay (above the hotbar, draggable while the panel
    // is open so it never steals game taps).
    bool handleLyricsTouch(int action, int pointerId, float x, float y);
    void calculateLyricsLayout(float& x, float& y, float& w, float& h,
                               float& scale);
    void drawLyricsOverlay();
    int currentLyricIndex() const;
    bool lyricsWanted() const;
    // Online (YouTube Music) source.
    // One row of the Online / Playlists list. `id` holds a YouTube video id
    // (kind song), a local file path (kind local), or a URL (album / playlist).
    struct OnlineItem {
        char title[96];
        char artist[64];
        char id[256];
        int seconds;    // duration; track count for albums / playlists;
                        // list index for kind OiPlaylistRow
        int kind;       // OiSong, OiAlbum, OiYtList, OiPlaylistRow, OiLocal
        char thumb[192];   // cover image URL ("" = derive from the video id)
    };
    enum { OiSong = 0, OiAlbum = 1, OiYtList = 2, OiPlaylistRow = 4, OiLocal = 5 };
    enum { ViewSearch = 0, ViewList = 1, ViewPlaylists = 2 };
    // Playlists, favourites and the per-row "..." menu.
    void buildPlaylistRows();
    void showPlaylistsView();
    void openStoredList(int index);
    void openRemoteList(const char* link, const char* titleHint, int sourceIndex);
    void saveBackState();
    void leaveList();
    void createPlaylistFromSearch();
    void activateOnlineRow(int row);
    bool startListItem(const OnlineItem& item);
    bool itemMatchesPath(const OnlineItem& item, const char* path) const;
    int listIndexOfPath(const char* path) const;
    bool itemIsPlaying(const OnlineItem& item) const;
    static bool looksLikeLink(const char* text);
    playlists::Item toStoreItem(const OnlineItem& item) const;
    bool rowItem(int row, OnlineItem& out) const;
    void openMenuForRow(int row);
    void buildMenu();
    void closeMenu();
    void activateMenu(int slot);
    void menuGeometry(float panelX, float panelY, float panelH, float scale,
                      float& x, float& y, float& w, float& h) const;
    void toast(const char* text);
    void drawScreenToast();
    void drawLyrics3d(float x, float y, float w, float h, float s,
                      int current, const char* hint);
    bool lyricsAnimating() const;
    bool lyricsDrum() const;   // 3D drum look (chosen, or World fallback)
    void markVersionSeen();
    // Covers (thumbnails) and offline downloads.
    bool coverFor(const OnlineItem& item, char* imageId, usize capacity);
    bool localCover(MusicTrack* track, bool allowEnsure);
    bool downloadedPath(const char* videoId, char* out, usize capacity) const;
    bool inDownloads(const char* path) const;
    void downloadIdOf(const OnlineItem& item, char* out, usize capacity) const;
    void queueDownload(const OnlineItem& item);
    void startNextDownload();
    void pollDownloadsUnlocked(bool& changed);
    void deleteDownload(const OnlineItem& item);
    bool downloadActiveFor(const char* videoId) const;
    void launchOnlineThread(const char* url, const char* identity);
    bool offlineLyricsPath(const char* key, char* out, usize capacity) const;
    void drawRowMenuDots(float centerX, float rowTop, float scale, bool pressed,
                         u32 color, u32 hoverColor);
    void restartLocal(const char* path);
    int listCount() const { return mOnline ? mOnlineCount : mVisibleCount; }
    bool ensureOnlineReady();
    void submitOnlineSearch();
    void startOnlineItem(const OnlineItem& item);
    void pollOnlineUnlocked();
    void advanceOnline(int direction, bool fromCompletion);
    void advanceCore(int direction, bool fromCompletion);
    // Dex UI (Android views), UI Style 3
    bool ensureDex();
    void renderDex();
    void syncDexUi();
    bool pollDexActions();
    void syncDexButton();
    void buildDexButtonJson(char* out, usize cap);
    void handleDexAction(const char* action, const char* arg);
    void buildDexState(char* out, usize cap);
    void buildDexRows(char* out, usize cap);
    bool queuePush(const OnlineItem& item, bool front);
    bool queuePopAndStart();
    void queueRemove(int index);
    void openQueueView();
    void refreshQueueView();
    bool requestRadio();
    void pollRadio();
    bool isImportLink(const char* text) const;
    void startImport(const char* link);
    void pollImport();
    void copyListToPlaylist();
    void setOnlineStatus(const char* text);
    // Synced lyrics view (tap the song title in the player strip).
    struct LyricLine {
        int timeMs;
        char text[96];
    };
    void updateLyricsFetch();
    void pollLyricsUnlocked();
    void addLyricLine(float centerX, float y, float size, const char* text,
                      float maxWidth, u32 color);
    static void* onlinePlayThreadMain(void* self);
    void refreshViewport();
    void restorePanelUiState();
    void savePanelUiState();

    void addRect(float x, float y, float w, float h, u32 color,
                 float radius = 0.0f);
    void addCircle(float x, float y, float radius, u32 color);
    void addTriangle(float x1, float y1, float x2, float y2,
                     float x3, float y3, u32 color);
    void addLine(float x1, float y1, float x2, float y2,
                 float width, u32 color);
    void addText(float x, float y, float size, const char* text, u32 color);
    void setCommandText(leviabi::NdkString& out, const char* text);
    void addTextCentered(float x, float y, float w, float h,
                         float size, const char* text, u32 color);
    void addTextRight(float rightX, float y, float size,
                      const char* text, u32 color);
    void addTextSegment(float x, float y, float size, const char* text,
                        int startGlyph, int maxBytes, u32 color);
    void addTextFlow(float x, float y, float size, const char* text,
                     float maxWidth, u32 color);
    void addTextWrapped(float x, float y, float size, const char* text,
                        float maxWidth, float lineHeight, int maxLines,
                        u32 color);
    float estimateTextWidth(const char* text, float size) const;
    // Soft "neomorphic" surfaces: a dark and a light offset copy under the face.
    void addRaised(float x, float y, float w, float h, float radius,
                   float scale, u32 face, u32 darkEdge, u32 lightEdge);
    void addInset(float x, float y, float w, float h, float radius,
                  float scale, u32 face, u32 darkEdge, u32 lightEdge);
    float maxScroll() const;
    void clampScroll();
    void syncPageFromScroll();
    void scrollToVisibleIndex(int visibleIndex);
    void stepFling();
    void addImage(float x, float y, float w, float h,
                  const char* imageId, u32 color = 0xFFFFFFFFu);
    u32 applyUiOpacity(u32 color) const;

    bool hit(float px, float py, float x, float y, float w, float h) const;
    void calculateLayout(float& panelX, float& panelY,
                         float& panelW, float& panelH, float& scale);
    int classifyControl(float x, float y, float panelX, float panelY,
                        float panelW, float panelH, float scale) const;
    void activateControl(int control);
    void seekFromPointer(float x, float panelX, float panelY, float scale);
    void volumeFromPointer(float x, float panelX, float panelY, float scale);

    int currentSourceFilter() const;
    int visibleTrackCount() const;
    int selectedGlobalIndex() const;
    int globalIndexForRow(int row) const;
    int visibleIndexOfGlobal(int globalIndex) const;
    bool trackMatches(int globalIndex) const;
    int compareTracks(int leftGlobal, int rightGlobal) const;
    void rebuildVisibleIndex();
    void markFilterDirty();
    void selectTrackInternal(int globalIndex, bool autoplay, bool renderAfter,
                             int playbackSourceFilter = -999);
    void advanceTrack(int direction, bool fromCompletion);
    bool startPlayback(const char* path);
    int randomVisibleIndex(int count, int current);
    void ensureSourceVisible();
    void setSearchActive(bool active);
    void clearSearch();
    void eraseLastSearchGlyph();
    void appendSearchText(const char* text, usize size);
    void formatTime(int milliseconds, char* out, usize capacity) const;
    u32 trackAccent(const char* text) const;
    bool useDarkTheme() const;

    void drawPreviousIcon(float centerX, float centerY, float scale, u32 color);
    void drawNextIcon(float centerX, float centerY, float scale, u32 color);
    void drawPlayPauseIcon(float centerX, float centerY, float scale,
                           bool playing, u32 color);
    void drawStopIcon(float centerX, float centerY, float scale, u32 color);
    void drawShuffleIcon(float centerX, float centerY, float scale, u32 color);
    void drawLoopIcon(float centerX, float centerY, float scale,
                      int loopMode, u32 color);
    void drawSearchIcon(float centerX, float centerY, float scale, u32 color,
                        u32 hole = 0xFF242424u);
    void drawCloseIcon(float centerX, float centerY, float scale, u32 color);
    void drawSortIcon(float centerX, float centerY, float scale, u32 color);
    void drawVolumeIcon(float centerX, float centerY, float scale,
                        bool muted, u32 color);

    leviabi::Api* mApi{};
    ConfigManager* mConfig{};
    MusicLibrary* mLibrary{};
    AndroidMediaPlayer* mPlayer{};
    MediaMetadata* mMetadata{};
    VanillaUiAssets* mAssets{};
    leviabi::ModuleInfo mModule{};
    leviabi::ConfigEntry mSettings[16]{};
    leviabi::DrawCommand mCommands[768]{};
    struct DlJob {
        char id[24];
        char title[96];
        char artist[64];
        char thumb[192];
        int seconds;
    };
    DlJob mDlQueue[8]{};
    int mDlQueued{};
    DlJob mDlCurrent{};
    bool mDlActive{};
    int mDlLastPercent{-1};
    char mDownloadsDir[512]{};
    char mThumbsDir[512]{};
    struct CoverEntry {
        u32 hash;
        u8 state;        // 0 waiting for the file, 1 registered, 2 unusable
        u8 requested;
        int checkedTick;
    };
    CoverEntry mCovers[256]{};
    int mCoverCount{};
    int mCoverNext{};
    int mCoverBudget{};      // image decodes allowed in this frame
    int mEnsureBudget{};     // local tag reads allowed in this frame
    int mThumbTick{};        // ytclient::thumbsFinished() last seen
    bool mNeedRerender{};
    bool mToastDrawn{};      // a toast pill is on the game screen
    // Text longer than 22 bytes does not fit a short std::string, so it lives
    // in a ring of slots that outlives the frame that drew it.
    static constexpr int TextSlots = 192;
    static constexpr int TextSlotBytes = 128;
    char mTextPool[TextSlots][TextSlotBytes]{};
    int mTextPoolNext{};

    AndroidMediaPlayer::Snapshot mSnapshot{};
    float mSpectrum[24]{};
    int mVisibleIndices[MusicLibrary::MaxTracks]{};
    char mSearchText[256]{};
    char mPlaybackSourcePath[512]{};
    int mVisibleCount{};
    int mCommandCount{};
    int mSettingCount{};
    int mPage{};           // first visible row (persisted as ui_page)
    int mLastUiSig{-1};
    int mScrollPointerId{-1};
    float mScrollPx{};     // list scroll offset in base (unscaled) units
    float mFlingVel{};     // base units per ~16 ms step
    float mScrollVelPerMs{};
    float mTouchStartY{};
    float mScrollStartPx{};
    float mLastTouchY{};
    long long mLastTouchMs{};
    bool mScrollTouching{};
    bool mScrolling{};
    int mActiveTab{}; // 0 = All, 1..N = source index + 1
    int mSourceOffset{};
    int mPressedControl{};
    int mDragPointerId{-1};
    int mViewportWidth{};
    int mViewportHeight{};
    int mSortMode{}; // 0=scan order, 1=title A-Z, 2=artist A-Z
    int mPlaybackSourceFilter{-1}; // -1=All, otherwise source index
    int mAnimationFrame{};
    int mSwitchCooldownFrames{};
    int mLastPlaybackPositionMs{};
    int mLastPlaybackDurationMs{};
    int mCompletionIdleFrames{};
    int mVolumeBeforeMute{80};
    u32 mShuffleSeed{0xA5C31E27u};

    float mPanelX{};
    float mPanelY{};
    float mPanelW{};
    float mPanelH{};
    float mBtnX{};
    float mBtnY{};
    float mBtnDragOffX{};
    float mBtnDragOffY{};
    float mBtnDownX{};
    float mBtnDownY{};
    volatile int mBtnPointerId{-1};
    bool mBtnPositionValid{};
    bool mBtnPressed{};
    bool mBtnMoved{};
    int mLastBtnSig{-1};
    // Lyrics overlay geometry / drag state.
    float mLyrX{};
    float mLyrY{};
    float mLyrW{};
    float mLyrH{};
    float mLyrDragOffX{};
    float mLyrDragOffY{};
    volatile int mLyrPointerId{-1};
    bool mLyrPositionValid{};
    int mLastLyrSig{-1};
    int mLyr3dCur{-2};
    int mLyr3dPrev{-1};
    long long mLyr3dStartMs{};
    // Online source state.
    bool mOnline{};
    int mOnlineView{};          // ViewSearch / ViewList / ViewPlaylists
    int mOnlineFilter{};        // YouTube search: 0 songs, 1 albums, 2 playlists
    int mListSource{-1};        // ViewList: stored playlist index, -1 = remote
    char mListTitle[96]{};
    OnlineItem mBackItems[20]{};
    int mBackCount{};
    int mBackView{};
    float mBackScroll{};
    playlists::Store mStore{};
    bool mListContext{};        // local song playing from a list: next/prev follow it
    long long mToastUntilMs{};
    char mToast[72]{};
    // "..." menu
    bool mMenuOpen{};
    int mMenuRow{};
    int mMenuMode{};            // 0 actions, 1 choose playlist
    int mMenuPage{};
    OnlineItem mMenuItem{};
    int mMenuCount{};
    char mMenuLabel[8][44]{};
    int mMenuAction[8]{};
    int mMenuArg[8]{};
    OnlineItem mOnlineItems[ytclient::MaxResults]{};
    static constexpr int QueueCap = 64;
    OnlineItem mQueue[QueueCap]{};
    int mQueueCount{};
    unsigned mStartSerial{};
    int mDexOn{};
    bool mDexShown{};
    bool mDexSyncing{};
    bool mDexForce{};
    long long mDexLastMs{};
    int mToastSeq{};
    bool mImportActive{};
    int mImportShown{-1};
    bool mRadioMode{};          // radio songs are the current context
    bool mRadioPending{};
    unsigned mRadioSerial{};
    long long mRadioStartMs{};
    char mRadioRecent[32][16]{};
    int mRadioRecentPos{};
    int mOnlineCount{};
    int mOnlineSearchState{};
    int mOnlineStreamState{};
    OnlineItem mOnlinePending{};
    bool mOnlinePendingActive{};
    OnlineItem mOnlinePlay{};
    char mOnlineStatus[112]{};
    PThread mOnlineThread{};
    bool mOnlineThreadStarted{};
    long long mOnlineLoadStartMs{};
    bool mLoadTimedOut{};
    volatile int mOnlineThreadState{};   // 0 idle, 1 running, 2 ok, 3 failed
    char mOnlineThreadUrl[4096]{};
    char mOnlineThreadIdentity[40]{};
    // Lyrics state.
    bool mShowLyrics{};
    long long mInitMs{};       // when initialize() finished (launch detection)
    bool mLaunchToggleSeen{};  // first "module enabled" event already handled
    bool mProtoShown{};        // real-glass overlay currently on
    bool mRealGlass{};         // UI Style = Real glass (set each frame)
    bool mGlassVisible{};      // last visibility sent to the helper
    int mGlassSent[4]{};       // last rectangle sent (rounded px)
    long long mGlassSentMs{};
    void syncGlass(bool visible, float x, float y, float w, float h, float radius);
    bool mGlass{};             // UI Style = Glass (set each frame in renderUnlocked)
    bool mShowChangelog{};     // the lyrics area shows "What's new" instead
    bool mChangelogPending{};
    char mLyricsKey[512]{};       // identity of the track the lyrics belong to
    int mLyricsState{};           // ytclient::State
    int mLyricsCount{};
    LyricLine mLyrics[400]{};
    char mLyricsMessage[96]{};
    float mDragOffsetX{};
    float mDragOffsetY{};

    PThread mAnimationThread{};
    volatile int mUiBusy{};
    volatile int mAnimationStop{};
    volatile int mOpen{};        // module enabled (button + panel allowed)
    volatile int mPanelShown{};  // player panel currently visible
    volatile int mVisible{};
    volatile u32 mCapturedPointerMask{};
    bool mRegistered{};
    bool mPanelPositionValid{};
    bool mDragging{};
    bool mAnimationStarted{};
    bool mPlaybackWasRunning{};
    bool mCompletionHandled{};
    bool mMinecraftExitHandled{};
    bool mMinecraftActivitySeen{};
    bool mSearchActive{};
    bool mFilterDirty{true};
    bool mSystemDarkMode{true};
    int mPickerPollFrames{};
    MusicLibrary* mScanStaging{};
    LeviTunesConfig mScanConfig{};
    PThread mScanThread{};
    bool mScanThreadStarted{};
    bool mInitialScanApplied{};
    volatile int mScanRunning{};
    volatile int mScanFinished{};
    volatile int mScanQueued{};
    volatile int mScanAbort{};
    int mLifecyclePollFrames{};
    int mConfigPollFrames{};
    int mThemePollFrames{};
};
