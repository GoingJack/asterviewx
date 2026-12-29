#pragma once

#include "capture/CaptureController.h"
#include "capture/recording/ScreenRecorderService.h"
#include "media/library/PlaylistNavigation.h"
#include "media/player/PlaybackController.h"
#include "ui/controls/AppSlider.h"
#include "ui/window/CommonWindow.h"

#include <QHash>
#include <QModelIndex>
#include <QSet>
#include <QStringList>

class VideoStill;
class AppMenu;
class AppSettings;
class ClipboardDialog;
class ClipboardHistory;
class FileSearchDialog;
class QAction;
class QSystemTrayIcon;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QGraphicsOpacityEffect;
class QFrame;
class QKeyEvent;
class QLabel;
class ImageViewerWindow;
class LibraryController;
class PlaylistModel;
class PlaylistPanel;
class QPushButton;
class QPropertyAnimation;
class QResizeEvent;
class QShowEvent;
class QStackedWidget;
class QTimer;
class VideoPreviewLoader;
class VideoMetadataLoader;
class YuvOpenGLWidget;

class MainWindow final : public CommonWindow {
  Q_OBJECT
  friend class MediaTests;
  friend class DesktopTests;

 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;
  void handleLaunchRequest(const QStringList& files);
  void openMediaFiles(const QStringList& files);
  void enableSystemTray();
  bool restartRequested() const { return restartRequested_; }

 signals:
  void exitRequested();

 protected:
  void closeEvent(QCloseEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private slots:
  void openFiles();
  void openImages(const QStringList& files);
  void playCurrent();
  void previousMedia();
  void nextMedia();
  void togglePlayback();
  void stopPlayback();
  void applyPlaybackSettings();
  void switchRenderer();
  void updatePosition(qint64 timeMs, qint64 durationMs);
  void beginSeek();
  void finishSeek();
  void updateVolume(int value);
  void takeSnapshotToClipboard();
  void saveSnapshot();
  void copyCurrentFile();
  void saveCurrentFileAs();
  void openWithSystemPlayer();
  void showVideoMenu(const QPoint& position);
  void showControlsTemporarily();
  void addFolder();
  void togglePlaylistPanel();
  void recordScreenArea();
  void stopScreenRecording();
  void restoreRecordingControls();
  void takeScreenShot();
  void openAppSettings();
  void showClipboardHistory();
#ifdef ASTER_FILE_SEARCH
  FileSearchDialog* fileSearchDialog();
  void showFileSearch();
#endif

 private:
  static constexpr int kSeekStepMs = 5000;

  // A detached video uses the same playback pipeline and transport controls
  // with a single-file model and no application services or saved library.
  MainWindow(MainWindow& owner, const MainWindow& source, const QString& video);
  static QAction* createPreviewAction(QWidget* window);
  void setVideoTitle(const QString& file);
  void openIndependentPreview(const QString& file);
  void openImagePreview(const QString& file, QWidget* source, bool extractText = false);
  void openSnapshot(const QImage& image, const QString& title, QWidget* source = nullptr,
                    bool withOcr = true);
  void pasteImageForOcr();
#ifdef ASTER_SPEECH
  void openTranscription(const QString& path);
  QAction* transcribeAction_ = nullptr;
#endif
  void presentClipboard(bool fromShortcut);
  void showSettings(bool clipboardPage);
  void pinImage(const QImage& image, const QRect& geometry);
  QString clipboardActionText() const;
  ImageViewerWindow* createImagePreview(CommonWindow* window, QAction* action, const QString& title);
  void showPreviewWindow(CommonWindow* window, QWidget* source);
  void buildWelcomePage();
  void setupAppServices();
  void connectCaptureSignals();
  void connectLibrarySignals();
  void buildUi();
  void connectSignals();
  void connectPlaybackSignals();
  void connectPlaylistSignals();
  void showPlayer();
  void updateTray();
  bool trayAvailable() const;
  QString recordingActionText() const;
  void addToPlaylist(const QStringList& files, bool playFirstAdded);
  void addToImageList(const QStringList& files, bool showFirstAdded);
  void playPlaylistIndex(int index, bool play = true);
  void previewVideoIndex(int index);
  void showPausedVideoFrameAt(qint64 timeMs);
  void stepVideoFrame(bool backward);
  void seekBy(qint64 milliseconds);
  bool handlePlaybackArrow(QWidget* target, const QKeyEvent* event);
  void updatePlayButton(bool showPlay);
  void updatePlaybackRateControls();
  void populateVideoMenu(AppMenu& menu);
  void addPlaybackMenus(AppMenu& menu);
  void loadSubtitle(const QString& path);
  QString selectedVideoFile() const;
  bool canCaptureVideoFrame() const;
  QImage currentVideoFrame() const;
  void showLiveVideo();
  QString checkedVideoFile(int index);
  void updateTimelinePreview(int sliderX);
  void positionTimelinePreview();
  void hideTimelinePreview();
  void setVideoTimeline(qint64 timeMs, qint64 durationMs);
  void updateTimeLabel(qint64 timeMs, qint64 durationMs);
  void requestVideoDurations(const QModelIndex& parent, int first, int last);
  void showImageIndex(int index);
  void syncImageView();
  void activateList(bool images);
  void setListMode(bool images);
  void showEmptyMediaState();
  void setDropHighlight(bool active);
  void removePlaylistItems(const QModelIndexList& indexes);
  void clearPlaylist();
  void loadCurrent(qint64 timeMs);
  void handlePlaybackEnded();
  int adjacentIndex(bool forward, bool automatic) const;
  void restoreSettings();
  void saveSettings();
  void scheduleSaveSettings();
  void toggleFullScreen();
  VideoEngine::RenderMode selectedRenderMode() const;
  void layoutControls();
  void showVolumeSlider();
  void layoutNotices();
  void syncControlAvailability();
  void showVideoMenuAtGlobal(const QPoint& globalPosition);
  void updateControlsVisibility();
  void updateFpsVisibility();
  void updateVideoInfoVisibility();
  void fadeControls(bool visible);
  void updatePlaylistPanelMinimumWidth();
  void showRecordNotice(const QString& text);
  void showVolumeNotice(int value);

  MainWindow* previewOwner_ = nullptr;
  QSet<CommonWindow*> previews_;
  QAction* openPreviewAction_ = nullptr;
  VideoEngine engine_;
  PlaybackController playback_{engine_, [this] { return selectedVideoFile(); }};
  ScreenRecorderService screenRecorder_;
  CaptureController capture_{this, screenRecorder_};
  bool restoreWindowAfterRecording_ = false;
  bool recordingWasFullScreen_ = false;
  bool closeWhenSaved_ = false;
  AppSettings* settings_ = nullptr;
  ClipboardHistory* history_ = nullptr;
  ClipboardDialog* historyDialog_ = nullptr;
#ifdef ASTER_FILE_SEARCH
  FileSearchDialog* fileSearch_ = nullptr;
  QAction* fileSearchAction_ = nullptr;
#endif
  QSystemTrayIcon* tray_ = nullptr;
  QAction* trayScreenshot_ = nullptr;
  QAction* trayRecording_ = nullptr;
  QAction* trayPause_ = nullptr;
  QAction* trayClipboard_ = nullptr;
  QAction* traySettings_ = nullptr;
  QAction* trayQuit_ = nullptr;
  bool quitting_ = false;
  bool restartRequested_ = false;
  YuvOpenGLWidget* yuvWidget_ = nullptr;
  VideoStill* videoPreviewWidget_ = nullptr;
  QWidget* nativeWidget_ = nullptr;
  QWidget* emptyMediaWidget_ = nullptr;
  QStackedWidget* videoStack_ = nullptr;
  QWidget* controls_ = nullptr;
  QLabel* recordNotice_ = nullptr;
  QLabel* volumeNotice_ = nullptr;
  QLabel* fpsLabel_ = nullptr;
  QLabel* videoInfoLabel_ = nullptr;
  QWidget* timelinePreview_ = nullptr;
  QLabel* timelinePreviewImage_ = nullptr;
  QLabel* timelinePreviewTime_ = nullptr;
  QTimer* recordNoticeTimer_ = nullptr;
  QTimer* volumeNoticeTimer_ = nullptr;
  QPushButton* playButton_ = nullptr;
  AppMenu* playbackRateMenu_ = nullptr;
  QPushButton* muteButton_ = nullptr;
  QPushButton* homeRecordButton_ = nullptr;
  AppSlider* positionSlider_ = nullptr;
  AppSlider* volumeSlider_ = nullptr;
  QLabel* timeLabel_ = nullptr;
  QTimer* volumeHideTimer_ = nullptr;
  QTimer* controlsHideTimer_ = nullptr;
  QGraphicsOpacityEffect* controlsOpacity_ = nullptr;
  QPropertyAnimation* controlsAnimation_ = nullptr;
  LibraryController* library_ = nullptr;
  PlaylistModel* playlistModel_ = nullptr;
  PlaylistModel* imageModel_ = nullptr;
  QFrame* playlistSeparator_ = nullptr;
  PlaylistPanel* playlistPanel_ = nullptr;
  ImageViewerWindow* imageViewer_ = nullptr;
  VideoPreviewLoader* timelinePreviewLoader_ = nullptr;
  VideoMetadataLoader* videoMetadataLoader_ = nullptr;
  bool showingImage_ = false;
  bool showingImageList_ = false;
  bool autoPlay_ = true;
  bool nativeRenderer_ = false;
  bool showFps_ = true;
  bool showVideoInfo_ = false;
  double renderedFps_ = 0.0;

  struct VideoInfo {
    qint64 durationMs = 0;
    int width = 0;
    int height = 0;
    double frameRate = 0.0;
    QString codec;
    QString pixelFormat;
    qint64 bitRate = 0;
  };
  QHash<QString, VideoInfo> videoInfoCache_;

  using PlayMode = PlaylistNavigation::Order;
  PlayMode playMode_ = PlayMode::Sequential;
  QPoint lastControlsCursorPosition_;
  int controlsIdleTimeMs_ = 0;
  int collapsedMinimumWidth_ = 640;
  bool restoringSettings_ = false;
  bool startupSelectionPending_ = true;
  bool openGlAvailable_ = true;
  QHash<QString, QString> subtitles_;
  quint64 timelinePreviewRequestId_ = 0;
  qint64 pendingTimelinePreviewTimeMs_ = 0;
  int pendingTimelinePreviewSliderX_ = 0;
  QString timelinePreviewPath_;
  QTimer* timelinePreviewTimer_ = nullptr;
  QTimer* settingsSaveTimer_ = nullptr;
};
