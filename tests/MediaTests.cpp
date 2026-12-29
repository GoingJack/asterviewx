#include "TestCapture.h"
#include "app/AppStartup.h"
#include "app/MainWindow.h"
#include "app/settings/AppSettings.h"
#include "app/settings/AppSettingsDialog.h"
#include "capture/recording/GifEncoder.h"
#include "capture/recording/RecordingWriter.h"
#include "capture/recording/ScreenRecordSetupDialog.h"
#include "capture/screenshot/ScreenshotEditor.h"
#include "media/MediaFiles.h"
#include "media/VideoPreviewLoader.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/library/ThumbnailLoader.h"
#include "media/player/VideoEngine.h"
#include "media/viewer/ImageViewerWindow.h"
#include "platform/GlobalShortcut.h"
#include "ui/controls/AppCheckBox.h"
#include "ui/controls/AppControls.h"
#include "ui/controls/AppRadioButton.h"
#include "ui/feedback/AppToolTip.h"
#ifdef Q_OS_WIN
#include "ui/menu/MenuPosition.h"
#endif

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QHelpEvent>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSignalSpy>
#include <QSlider>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeView>

#include <filesystem>
#include <future>

extern "C" {
#include <libavformat/avformat.h>
}

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
class BrokenInput final : public QBuffer {
 public:
  BrokenInput() {
    setData("incomplete");
    open(QIODevice::ReadOnly);
  }
  qint64 readData(char* data, qint64 length) override {
    if (!pos()) return QBuffer::readData(data, length);
    setErrorString("simulated read error");
    return -1;
  }
};

bool writeBytes(const QString& path, const QByteArray& bytes) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return file.readAll();
}

// Read the light knob on the track's center line independently of the
// slider's input mapping. Render in logical pixels even on Retina screens.
int paintedKnobCenter(QSlider* slider) {
  QImage image(slider->size(), QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  slider->render(&image);
  int left = -1, right = -1;
  for (int x = 0; x < image.width(); ++x) {
    const auto pixel = image.pixelColor(x, image.height() / 2);
    if (pixel.alpha() > 200 && pixel.red() > 200 && pixel.green() > 200) {
      if (left < 0) left = x;
      right = x;
    }
  }
  return left < 0 ? -1 : (left + right + 1) / 2;
}
}  // namespace

class MediaTests final : public QObject {
  Q_OBJECT
  QTemporaryDir profile_;
  QDir fixtures_{qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA")};

  static QPushButton* button(QWidget* widget, const char* source) {
    const auto caption = PlaylistPanel::tr(source);
    for (auto* button : widget->findChildren<QPushButton*>())
      if (button->text() == caption || button->toolTip() == caption) return button;
    return nullptr;
  }

 private slots:
  void initTestCase() {
    QVERIFY(profile_.isValid());
    QCoreApplication::setApplicationName("MediaTests");
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile_.path());
    QVERIFY(QSettings().fileName().startsWith(profile_.path()));
    QApplication::setQuitOnLastWindowClosed(false);
  }

  void init() {
    QSettings settings;
    settings.clear();
    settings.setValue("paths/pictures", profile_.path());
    settings.setValue("paths/movies", profile_.path());
    settings.setValue("player/autoPlay", false);
    settings.setValue("player/volume", 0);
  }

  void saveSafely() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto source = dir.filePath("原片.mp4");
    const auto dest = dir.filePath("目标.mp4");
    QVERIFY(writeBytes(source, "original"));
    QVERIFY(writeBytes(dest, "keep"));
    QVERIFY(!MediaFiles::copyOriginal(source, source).isEmpty());
    QCOMPARE(readBytes(source), QByteArray("original"));
    QVERIFY(!MediaFiles::copyOriginal(dir.filePath("missing"), dest).isEmpty());
    QCOMPARE(readBytes(dest), QByteArray("keep"));
    BrokenInput broken;
    QVERIFY(!MediaFiles::copyDevice(broken, dest).isEmpty());
    QCOMPARE(readBytes(dest), QByteArray("keep"));
    QVERIFY(MediaFiles::copyOriginal(source, dest).isEmpty());
    QCOMPARE(readBytes(dest), QByteArray("original"));
  }

  void hardLinkProtection() {
    QTemporaryDir dir;
    const QString original = dir.filePath("source.mp4");
    const QString link = dir.filePath("alias.mp4");
    QVERIFY(writeBytes(original, "keep"));
    std::error_code ec;
    std::filesystem::create_hard_link(std::filesystem::u8path(original.toUtf8().constData()),
                                      std::filesystem::u8path(link.toUtf8().constData()), ec);
    if (ec) QSKIP("Underlying filesystem does not support hard links");
    QVERIFY(MediaFiles::sameFile(original, link));
    QVERIFY(!MediaFiles::copyOriginal(original, link).isEmpty());
    const QString textLink = dir.filePath("alias.txt");
    std::filesystem::create_hard_link(std::filesystem::u8path(original.toUtf8().constData()),
                                      std::filesystem::u8path(textLink.toUtf8().constData()), ec);
    QVERIFY(!ec);
    QVERIFY(!MediaFiles::writeText("OCR", textLink, original).isEmpty());
    QCOMPARE(readBytes(textLink), QByteArray("keep"));
    QCOMPARE(readBytes(original), QByteArray("keep"));
    QCOMPARE(readBytes(link), QByteArray("keep"));
  }

  void writeEncodedImage() {
    QTemporaryDir dir;
    QImage image(48, 32, QImage::Format_RGB32);
    image.fill(Qt::red);
    const QString path = dir.filePath("照片.png");
    QVERIFY(MediaFiles::writeImage(image, path).isEmpty());
    QCOMPARE(QImageReader::imageFormat(path), QByteArray("png"));
    QCOMPARE(QImage(path).size(), image.size());
    QVERIFY(!MediaFiles::writeImage(image, path, path).isEmpty());
    QCOMPARE(MediaFiles::imageDestination("img", "JPEG (*.jpg *.jpeg)"), QString("img.jpg"));
  }

  void recordingsArePrivateUntilValidated() {
    QTemporaryDir dir;
    const QString dest = dir.filePath("test.mp4");
    MediaFiles::RecordingOutput output;
    QVERIFY(output.prepare(dest).isEmpty());
    const QString work = output.workingPath();
    QVERIFY(writeBytes(work, "incomplete file"));
    QVERIFY(!output.publish(false).isEmpty());
    QVERIFY(!QFile::exists(dest));
    output.discard();
    QVERIFY(!QFile::exists(work));
    QVERIFY(writeBytes(dest, "keep"));
    QVERIFY(!output.prepare(dest).isEmpty());
    QCOMPARE(readBytes(dest), QByteArray("keep"));
  }

  void failedRecordingAndRestart() {
    const QString dir = profile_.filePath("AsterViewX Recordings");
    const QString dest = QDir(dir).filePath("AsterViewX Recording failed.mp4");
    MediaFiles::RecordingOutput output;
    QVERIFY(output.prepare(dest).isEmpty());
    const QString part = output.workingPath();
    QVERIFY(writeBytes(part, "incomplete"));
    QVERIFY(!PlaylistModel::isSupportedVideo(part));
    MainWindow first;
    QCOMPARE(first.playlistModel_->rowCount(), 0);
    first.saveSettings();
    MainWindow restored;
    QCOMPARE(restored.playlistModel_->rowCount(), 0);
    QVERIFY(!QFile::exists(dest));
    QVERIFY(!output.publish(false).isEmpty());
    QVERIFY(!QFile::exists(dest));
    output.discard();
    QVERIFY(!QFile::exists(part));
  }

  void recordingCollision() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    QTemporaryDir dir;
    const QString dest = dir.filePath("screen.mp4");
    MediaFiles::RecordingOutput output;
    QVERIFY(output.prepare(dest).isEmpty());
    const auto part = output.workingPath();
    QVERIFY(QFile::copy(fixtures_.filePath("红色.mp4"), part));
    QVERIFY(writeBytes(dest, "do not replace"));
    const auto error = output.publish(false);
    QVERIFY(!error.isEmpty());
    QCOMPARE(readBytes(dest), QByteArray("do not replace"));
    QVERIFY(error.contains(QDir::toNativeSeparators(part)));
    output.discard();
    QCOMPARE(readBytes(part), readBytes(fixtures_.filePath("红色.mp4")));
  }

  void customRecordingLibrary_data() {
    QTest::addColumn<bool>("crossed");
    QTest::newRow("shared custom folder") << false;
    QTest::newRow("each format in the other's default folder") << true;
  }

  void customRecordingLibrary() {
    QFETCH(bool, crossed);
    QTemporaryDir folder;
    QSettings().setValue("paths/pictures", folder.path());
    QSettings().setValue("paths/movies", folder.path());
    const auto mp4 =
        folder.filePath(crossed ? "AsterViewX Screenshots/AsterViewX Recording test.mp4"
                                : "AsterViewX Recording test.mp4");
    const auto gif = folder.filePath(crossed ? "AsterViewX Recordings/AsterViewX Recording test.gif"
                                             : "AsterViewX Recording test.gif");
    QVERIFY(writeBytes(folder.filePath("other.mp4"), "unrelated"));
    MainWindow first;
    for (const auto& file : {mp4, gif}) {
      QSignalSpy finished(&first.screenRecorder_, &ScreenRecorderService::recordingFinished);
      QSignalSpy started(&first.screenRecorder_, &ScreenRecorderService::recordingStarted);
      ScreenRecordOptions options;
      options.outputDirectory = QFileInfo(file).absolutePath();
      if (file == gif) options.format = ScreenRecordOptions::Format::Gif;
      QVERIFY(first.screenRecorder_.startSource(std::make_unique<TestCapture>(TestCapture::Motion),
                                                file, options));
      QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 5000);
      QTest::qWait(240);
      first.screenRecorder_.stop();
      QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 6000);
    }
    QCOMPARE(first.playlistModel_->files(), QStringList{mp4});
    QCOMPARE(first.imageModel_->files(), QStringList{gif});
    // Simulate a restart before a deferred model write.
    QSettings().remove("playlist/items");
    QSettings().remove("images/items");
    MainWindow restored;
    QCOMPARE(restored.playlistModel_->files(), QStringList{mp4});
    QCOMPARE(restored.imageModel_->files(), QStringList{gif});
    restored.setListMode(false);
    QVERIFY(button(restored.playlistPanel_, "Recordings"));
    button(restored.playlistPanel_, "Recordings")->click();
    QCOMPARE(restored.playlistPanel_->browseCount(), 1);
    restored.setListMode(true);
    QVERIFY(button(restored.playlistPanel_, "Screenshots"));
    button(restored.playlistPanel_, "Screenshots")->click();
    QCOMPARE(restored.playlistPanel_->browseCount(), 1);
  }

  void galleryFollowsModel() {
    QTemporaryDir dir;
    QStringList files;
    QImage image(80, 32, QImage::Format_RGB32);
    image.fill(Qt::blue);
    for (int i = 0; i < 300; ++i) {
      const QString path = dir.filePath(QString("图%1.jpg").arg(i, 3, 10, QChar('0')));
      files.append(path);
      QVERIFY(image.save(path));
    }
    MainWindow window;
    window.openMediaFiles({files[0]});
    window.scanFolder(dir.path(), true, false);
    QTRY_COMPARE_WITH_TIMEOUT(window.imageModel_->rowCount(), 300, 10000);
    auto* model = window.imageModel_;
    auto* viewer = window.imageViewer_;
    window.showImageIndex(255);
    viewer->nextImage();
    QCOMPARE(model->currentIndex(), 256);
    QCOMPARE(viewer->currentFile(), model->fileAt(256));
    window.openMediaFiles({files[0]});
    QCOMPARE(viewer->currentFile(), files[0]);
    QCOMPARE(model->rowCount(), 300);
    const QString third = model->fileAt(2);
    model->removeRow(1);
    QCoreApplication::processEvents();
    viewer->nextImage();
    QCOMPARE(viewer->currentFile(), third);
    QVERIFY(window.windowTitle().contains(QFileInfo(third).fileName()));
    QVERIFY(model->moveRow({}, 1, {}, 0));
    QTRY_COMPARE(model->currentIndex(), 0);
    viewer->nextImage();
    QCOMPARE(viewer->currentFile(), files[0]);
    viewer->rotateRight();
    QCOMPARE(viewer->renderedImage().size(), QSize(32, 80));
    const QString exported = dir.filePath("export.png");
    QVERIFY(MediaFiles::writeImage(viewer->renderedImage(), exported, files[0]).isEmpty());
    QCOMPARE(QImageReader::imageFormat(exported), QByteArray("png"));
    QCOMPARE(QImage(exported).size(), QSize(32, 80));
    QCOMPARE(QImage(files[0]).size(), QSize(80, 32));
    model->clear();
    QTRY_VERIFY(viewer->currentFile().isEmpty());
    QVERIFY(viewer->renderedImage().isNull());
  }

  void filteredNavigation() {
    QTemporaryDir dir;
    QDir root(dir.path());
    QVERIFY(root.mkdir("other"));
    QVERIFY(root.mkdir("recordings"));
    QStringList files = {dir.filePath("other/c-foo.mp4"), dir.filePath("other/b.mp4"),
                         dir.filePath("other/a-foo.mp4"), dir.filePath("recordings/new.mp4")};
    for (int i = 0; i < files.size(); ++i) {
      QFile file(files[i]);
      QVERIFY(file.open(QIODevice::WriteOnly));
      const auto time = QDateTime::fromMSecsSinceEpoch(1600000000000LL).addDays(i);
      QVERIFY(file.setFileTime(time, QFileDevice::FileModificationTime));
    }
    PlaylistModel model;
    QCOMPARE(model.addFiles(files), 0);
    PlaylistPanel panel(&model);
    panel.setImageListActive(false);
    panel.setRecordingDirectory(dir.filePath("recordings"));
    auto* sort = panel.findChild<QComboBox*>("mediaSort");
    auto* search = panel.findChild<QLineEdit*>("mediaSearch");
    QVERIFY(sort && search);
    model.setFavorite(0, true);
    model.setFavorite(1, true);
    model.setFavorite(2, true);
    QVERIFY(button(&panel, "Favorites"));
    button(&panel, "Favorites")->click();
    search->setText("FOO");
    sort->setCurrentIndex(1);
    QCOMPARE(panel.browseCount(), 2);
    QCOMPARE(panel.sourceRowAt(0), 2);
    QCOMPARE(panel.sourceRowAt(1), 0);
    QCOMPARE(panel.browsePosition(0), 1);
    QCOMPARE(panel.browsePosition(1), -1);
    sort->setCurrentIndex(2);
    QCOMPARE(panel.sourceRowAt(0), 0);
    sort->setCurrentIndex(3);
    QCOMPARE(panel.sourceRowAt(0), 2);
    sort->setCurrentIndex(4);
    QCOMPARE(panel.sourceRowAt(0), 0);
    search->clear();
    sort->setCurrentIndex(0);
    QCOMPARE(panel.browseCount(), 3);
    QCOMPARE(panel.sourceRowAt(0), 0);
    QCOMPARE(model.files(), files);
    button(&panel, "Folders")->click();
    auto* tree = panel.findChild<QTreeView*>();
    QVERIFY(tree);
    QCOMPARE(tree->selectionBehavior(), QAbstractItemView::SelectRows);
    QVERIFY(tree->selectionModel()->isRowSelected(0, tree->currentIndex().parent()));
    QCOMPARE(panel.browseCount(), 3);
    QCOMPARE(panel.sourceRowAt(2), 2);
    button(&panel, "Recordings")->click();
    QCOMPARE(panel.browseCount(), 1);
    QCOMPARE(panel.sourceRowAt(0), 3);
    QCOMPARE(panel.browsePosition(0), -1);
    QSignalSpy removed(&panel, &PlaylistPanel::removeRequested);
    auto* remove = button(&panel, "Remove selected");
    QVERIFY(remove);
    remove->click();
    QCOMPARE(removed.count(), 0);
    model.setCurrentIndex(3);
    remove->click();
    QCOMPARE(removed.count(), 1);
    button(&panel, "All")->click();
    panel.view()->clearSelection();
    remove->click();
    QCOMPARE(removed.count(), 1);
    panel.view()->setCurrentIndex(panel.view()->model()->index(1, 0));
    QCOMPARE(panel.view()->selectionBehavior(), QAbstractItemView::SelectRows);
    QVERIFY(panel.view()->selectionModel()->isRowSelected(1));
    remove->click();
    QCOMPARE(removed.count(), 2);
    const auto selection = removed.last().first().value<QModelIndexList>();
    QCOMPARE(selection.size(), 1);
    QCOMPARE(selection.first().row(), 1);
  }

  void playbackStaysInResults() {
    MainWindow window;
    const QStringList paths = {"one/match-b.mp4", "two/match-d.mp4", "one/hidden.mp4",
                               "one/match-a.mp4", "one/match-c.mp4"};
    auto* model = window.playlistModel_;
    auto* panel = window.playlistPanel_;
    QCOMPARE(model->addFiles(paths, true), 0);
    for (int i : {0, 2, 3}) model->setFavorite(i, true);
    button(panel, "Favorites")->click();
    auto* query = panel->findChild<QLineEdit*>("mediaSearch");
    auto* sort = panel->findChild<QComboBox*>("mediaSort");
    QVERIFY(query && sort);
    query->setText("match");
    sort->setCurrentIndex(1);
    QCOMPARE(panel->browseCount(), 2);
    QCOMPARE(window.adjacentIndex(true, true), -1);
    QCOMPARE(window.adjacentIndex(false, false), 3);
    window.playMode_ = MainWindow::PlayMode::RepeatAll;
    QCOMPARE(window.adjacentIndex(true, true), 3);
    window.playMode_ = MainWindow::PlayMode::RepeatOne;
    QCOMPARE(window.adjacentIndex(true, true), 0);
    window.playMode_ = MainWindow::PlayMode::Shuffle;
    QCOMPARE(window.adjacentIndex(true, true), 3);
    model->setCurrentIndex(2);
    QCOMPARE(window.adjacentIndex(true, true), 3);
    QCOMPARE(window.adjacentIndex(false, false), 0);
    button(panel, "Folders")->click();
    QCOMPARE(panel->browseCount(), 3);
    QCOMPARE(window.adjacentIndex(true, true), 3);
    QCOMPARE(window.adjacentIndex(false, false), 4);
    query->setText("nothing");
    QCOMPARE(window.adjacentIndex(false, false), -1);
  }

  void folderDropAndImageFilter() {
    QTemporaryDir folder;
    QImage image(36, 20, QImage::Format_RGB32);
    image.fill(Qt::green);
    const auto current = folder.filePath("outside.png");
    const auto first = folder.filePath("visible-a.png");
    const auto last = folder.filePath("visible-b.png");
    for (const auto& file : {current, first, last}) QVERIFY(image.save(file));
    MainWindow window;
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(folder.path())});
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    window.dropEvent(&drop);
    QVERIFY(drop.isAccepted());
    QTRY_COMPARE(window.imageModel_->rowCount(), 3);
    QTRY_VERIFY(window.folderScanners_.isEmpty());
    window.openMediaFiles({folder.path(), current});
    QTRY_VERIFY(window.folderScanners_.isEmpty());
    QCOMPARE(window.imageModel_->rowCount(), 3);
    QCOMPARE(window.imageViewer_->currentFile(), current);
    auto* search = window.playlistPanel_->findChild<QLineEdit*>("mediaSearch");
    auto* sort = window.playlistPanel_->findChild<QComboBox*>("mediaSort");
    QVERIFY(search && sort);
    search->setText("visible");
    sort->setCurrentIndex(1);
    QCoreApplication::processEvents();
    window.imageViewer_->previousImage();
    QCOMPARE(window.imageViewer_->currentFile(), last);
    QTest::keyClick(&window, Qt::Key_Left);
    QCOMPARE(window.imageViewer_->currentFile(), first);
    QTest::keyClick(&window, Qt::Key_Right);
    QCOMPARE(window.imageViewer_->currentFile(), last);
    QTest::keyClick(&window, Qt::Key_Up);
    QCOMPARE(window.volumeSlider_->value(), 0);
    window.imageViewer_->nextImage();
    QCOMPARE(window.imageViewer_->currentFile(), last);
  }

  void removalUsesVisibleOrder() {
    QTemporaryDir folder;
    const auto first = folder.filePath("a.png");
    const auto hidden = folder.filePath("b.png");
    const auto last = folder.filePath("c.png");
    QImage image(36, 20, QImage::Format_RGB32);
    image.fill(Qt::red);
    for (const auto& path : {first, hidden, last}) QVERIFY(image.save(path));
    MainWindow window;
    window.openMediaFiles({first, hidden, last});
    window.imageModel_->setFavorite(0, true);
    window.imageModel_->setFavorite(2, true);
    auto* panel = window.playlistPanel_;
    button(panel, "Favorites")->click();
    auto* remove = button(panel, "Remove selected");
    QVERIFY(remove && remove->isEnabled());
    remove->click();
    QCOMPARE(window.imageViewer_->currentFile(), last);
    QCOMPARE(panel->browseCount(), 1);
    QCOMPARE(window.imageModel_->rowCount(), 2);
    QCOMPARE(window.imageModel_->fileAt(0), hidden);
    remove->click();
    QCOMPARE(panel->browseCount(), 0);
    QVERIFY(!remove->isEnabled());
    QCOMPARE(window.imageModel_->files(), QStringList{hidden});
    QVERIFY(QFileInfo::exists(first) && QFileInfo::exists(last));
  }

  void unavailableFolderIsNotPurged() {
    MainWindow window;
    auto* model = window.playlistModel_;
    const QStringList missing = {profile_.filePath("gone-a.mp4"), profile_.filePath("gone-b.mp4"),
                                 profile_.filePath("gone-c.mp4")};
    QCOMPARE(model->addFiles(missing, true), 0);
    window.previewVideoIndex(0);
    QCOMPARE(model->files(), (QStringList{missing[1], missing[2]}));
    QVERIFY(!window.canCaptureVideoFrame());
  }

  void adjacentTimestamps() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    QString error;
    const auto decode = [&](QString name, qint64 from, int step) {
      return VideoPreviewLoader::decode(fixtures_.filePath(name), from, step, {}, &error);
    };
    const auto frameId = [](const VideoFramePtr& frame) {
      int value = 0;
      for (int i = 0; i < 8; ++i)
        if (uchar(frame->planes[0][10 * int(frame->pitches[0]) + i * 20 + 10]) > 128)
          value |= 1 << i;
      return value;
    };
    for (const auto& name : {QString("numbered.mp4"), QString("vfr.mp4")}) {
      auto frame = decode(name, 0, 0);
      QVERIFY2(frame, qPrintable(error));
      QCOMPARE(frame->presentationUs, 0);
      QCOMPARE(frameId(frame), 0);
      for (int i = 0; i < 31; ++i) {
        auto next = decode(name, frame->presentationUs, 1);
        QVERIFY2(next, qPrintable(error));
        const int expected = name == "vfr.mp4" && i % 2 ? 50000 : 16667;
        QVERIFY(qAbs(next->presentationUs - frame->presentationUs - expected) <= 1);
        auto previous = decode(name, next->presentationUs, -1);
        QVERIFY2(previous, qPrintable(error));
        QCOMPARE(previous->presentationUs, frame->presentationUs);
        QCOMPARE(frameId(next), i + 1);
        QCOMPARE(frameId(previous), i);
        frame = next;
      }
    }
    // A timeline preview must not get stuck at the preceding keyframe.
    const auto numbered = fixtures_.filePath("numbered.mp4");
    const auto preview = VideoPreviewLoader::decode(numbered, 278000, 0, {160, 90}, &error);
    QVERIFY2(preview, qPrintable(error));
    QCOMPARE(preview->size, QSize(160, 90));
    QCOMPARE(preview->presentationUs, 266667);
    std::atomic_bool cancelled{true};
    QVERIFY(!VideoPreviewLoader::decode(numbered, 0, 0, {}, &error, &cancelled));
    QVERIFY(!VideoPreviewLoader::decodeThumbnail(numbered, {144, 84}, &cancelled));
    auto hours = decode("long.mp4", 7323000000LL, 0);
    QVERIFY2(hours, qPrintable(error));
    QCOMPARE(hours->presentationUs, 7323000000LL);
    auto rotated = decode("rotated.mp4", 0, 0);
    QVERIFY2(rotated, qPrintable(error));
    QCOMPARE(rotated->size, QSize(180, 320));
    auto last = decode("红色.mp4", 20000000, 0);
    QVERIFY2(last, qPrintable(error));
    QCOMPARE(last->presentationUs, 19983333);
  }

  void previewMatchesSelection() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const auto red = fixtures_.absoluteFilePath("红色.mp4");
    const auto blue = fixtures_.absoluteFilePath("蓝色.mp4");
    MainWindow window;
    window.openMediaFiles({red, blue});
    QTRY_VERIFY_WITH_TIMEOUT(window.canCaptureVideoFrame(), 5000);
    QVERIFY(window.currentVideoFrame().pixelColor(100, 100).red() > 200);
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.vlcPlaybackStarted_, 8000);
    window.previewVideoIndex(1);
    QCOMPARE(window.engine_.currentFile(), red);
    QCOMPARE(window.selectedVideoFile(), blue);
    QVERIFY(!window.canCaptureVideoFrame());
    QTRY_VERIFY_WITH_TIMEOUT(window.canCaptureVideoFrame(), 5000);
    QVERIFY(window.currentVideoFrame().pixelColor(100, 100).blue() > 200);
    QCOMPARE(window.previewTimeUs_, 0);
    window.stepVideoFrame(false);
    QTRY_VERIFY(!window.stepPending_);
    QCOMPARE(window.previewTimeUs_, 33333);
    window.stepVideoFrame(true);
    QTRY_VERIFY(!window.stepPending_);
    QCOMPARE(window.previewTimeUs_, 0);
    window.openMediaFiles({red});
    QCOMPARE(window.selectedVideoFile(), red);
    QCOMPARE(window.playlistModel_->rowCount(), 2);
    window.previewVideoIndex(1);
    window.saveSettings();
    MainWindow restored;
    QTRY_VERIFY_WITH_TIMEOUT(restored.canCaptureVideoFrame(), 5000);
    QCOMPARE(restored.selectedVideoFile(), blue);
    QVERIFY(restored.currentVideoFrame().pixelColor(100, 100).blue() > 200);
  }

  void reopenByDrop() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const auto red = fixtures_.absoluteFilePath("红色.mp4");
    const auto blue = fixtures_.absoluteFilePath("蓝色.mp4");
    MainWindow window;
    window.openMediaFiles({red, blue});
    window.previewVideoIndex(1);
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(red)});
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    window.dropEvent(&drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(window.playlistModel_->rowCount(), 2);
    QCOMPARE(window.selectedVideoFile(), red);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QVERIFY(window.currentVideoFrame().pixelColor(150, 90).red() > 200);
  }

  void timelinePixelMapping() {
    QWidget controls;
    controls.setObjectName("controls");
    PlayerSlider slider(Qt::Horizontal, &controls);
    // These spans catch rounding at the last pixel of long videos and
    // overflow on tracks wider than 4096 pixels. No decoder is required.
    for (int width : {384, 4800}) {
      slider.resize(width, 28);
      slider.setRange(0, 100);
      slider.setValue(0);
      const int first = paintedKnobCenter(&slider);
      slider.setValue(100);
      const int last = paintedKnobCenter(&slider);
      QVERIFY(first >= 0 && last > first);
      for (int duration : {250, 524287, 7325000}) {
        slider.setRange(0, duration);
        for (int x : {0, first, first + 1, width / 3, last - 1, last, width - 1}) {
          const int center = qBound(first, x, last);
          slider.setValueAt(x);
          QCOMPARE(paintedKnobCenter(&slider), center);
          QCOMPARE(slider.value(), qRound(double(center - first) * duration / (last - first)));
        }
        slider.setValue(0);
        QCOMPARE(paintedKnobCenter(&slider), first);
      }
    }
  }

  void timelineClickAlignment_data() {
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("duration");
    QTest::newRow("seconds") << QStringLiteral("红色.mp4") << 20000;
    QTest::newRow("hours") << QStringLiteral("long.mp4") << 7325000;
  }

  void timelineClickAlignment() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    QFETCH(QString, file);
    QFETCH(int, duration);
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.resize(1000, 562);
    window.show();
    window.openMediaFiles({fixtures_.absoluteFilePath(file)});
    auto* slider = window.positionSlider_;
    QTRY_VERIFY(window.canCaptureVideoFrame() && slider->maximum() == duration);
    window.showControlsTemporarily();

    // A correct timestamp alone cannot catch a shifted track after the
    // elapsed label changes digits or crosses the one-hour mark.
    const QRect track = slider->geometry();
    for (int x : {20, track.width() * 2 / 3, track.width() / 3, track.width() - 21,
                  track.width() / 2, track.width() / 2 + 1, 42}) {
      const QPoint point(x, track.height() / 2);
      window.updateTimelinePreview(x);
      const auto preview = window.pendingTimelinePreviewTimeMs_;
      QTest::mousePress(slider, Qt::LeftButton, {}, point);
      QCOMPARE(slider->value(), preview);
      QCOMPARE(paintedKnobCenter(slider), x);
      QVERIFY(window.timeLabel_->text().startsWith(window.timelinePreviewTime_->text() + " / "));
      QTest::mouseRelease(slider, Qt::LeftButton, {}, point);
      QTRY_VERIFY(window.canCaptureVideoFrame());
      window.layoutControls();
      QCOMPARE(slider->geometry(), track);
      QCOMPARE(paintedKnobCenter(slider), x);
      QCOMPARE(slider->value(), preview);
    }

    // The last mouse move can be fractional on scaled displays, and the
    // release can arrive at a new point without another move in between.
    const QPointF drag(track.width() / 4 + 0.75, track.height() / 2);
    QTest::mousePress(slider, Qt::LeftButton, {}, slider->rect().center());
    QMouseEvent move(QEvent::MouseMove, drag, slider->mapToGlobal(drag.toPoint()),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(slider, &move);
    QCOMPARE(paintedKnobCenter(slider), drag.toPoint().x());
    QCOMPARE(window.pendingTimelinePreviewTimeMs_, slider->value());
    const QPoint end(track.width() * 3 / 4, track.height() / 2);
    QTest::mouseRelease(slider, Qt::LeftButton, {}, end);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QCOMPARE(window.pendingTimelinePreviewTimeMs_, slider->value());
    QCOMPARE(paintedKnobCenter(slider), end.x());
    QVERIFY(!window.engine_.isPlaying());
  }

  void playbackArrows() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    MainWindow window;
    QTest::keyClick(&window, Qt::Key_Up);
    QCOMPARE(window.volumeSlider_->value(), 0);
    const auto movie = fixtures_.absoluteFilePath("红色.mp4");
    window.openMediaFiles({movie, fixtures_.absoluteFilePath("蓝色.mp4")});
    auto* progress = window.positionSlider_;
    QTRY_VERIFY(window.canCaptureVideoFrame() && progress->maximum() == 20000);

    QTest::keyClick(&window, Qt::Key_Right);
    QCOMPARE(window.selectedVideoFile(), movie);
    QCOMPARE(progress->value(), 5000);
    QTest::keyClick(progress, Qt::Key_Right);
    QCOMPARE(progress->value(), 10000);
    QTest::keyClick(window.playButton_, Qt::Key_Left, Qt::KeypadModifier);
    QCOMPARE(progress->value(), 5000);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QCOMPARE(window.previewTimeUs_, 5000000);
    QVERIFY(!window.engine_.isPlaying());

    QTest::keyClick(progress, Qt::Key_Up);
    QCOMPARE(window.engine_.volume(), 5);
    QCOMPARE(progress->value(), 5000);
    window.volumeSlider_->setValue(98);
    QTest::keyClick(&window, Qt::Key_Up);
    QCOMPARE(window.engine_.volume(), 100);
    QTest::keyClick(&window, Qt::Key_Down);
    QCOMPARE(window.engine_.volume(), 95);
    window.volumeSlider_->setValue(2);
    QTest::keyClick(window.videoStack_, Qt::Key_Down);
    QCOMPARE(window.engine_.volume(), 0);

    progress->setSliderDown(true);
    QTest::keyClick(progress, Qt::Key_Right);
    QCOMPARE(progress->value(), 5000);
    QVERIFY(window.seeking_);
    progress->setSliderDown(false);

    QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier, QString(), true);
    for (int i = 0; i < 3; ++i) QCoreApplication::sendEvent(progress, &repeat);
    QCOMPARE(progress->value(), 19999);
    const auto request = window.videoPreviewRequestId_;
    QCoreApplication::sendEvent(progress, &repeat);
    QCOMPARE(window.videoPreviewRequestId_, request);
    for (int i = 0; i < 4; ++i) QTest::keyClick(&window, Qt::Key_Left);
    QCOMPARE(progress->value(), 0);
    QCOMPARE(window.selectedVideoFile(), movie);

    window.playCurrent();
    QTRY_VERIFY(window.vlcPlaybackStarted_ && window.engine_.isPlaying());
    const int start = progress->value();
    QTest::keyClick(window.videoStack_, Qt::Key_Right);
    QTest::keyClick(window.videoStack_, Qt::Key_Right);
    QTest::keyClick(window.videoStack_, Qt::Key_Left);
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.time() >= start + 4900 &&
                             window.engine_.time() < start + 7000, 2500);
    QCOMPARE(window.selectedVideoFile(), movie);
    QVERIFY(window.engine_.isPlaying());
  }

  void playbackTransitions() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    MainWindow window;
    const auto movie = fixtures_.absoluteFilePath("红色.mp4");
    const auto photo = profile_.filePath("round-trip.png");
    QImage picture(26, 33, QImage::Format_RGB32);
    picture.fill(Qt::yellow);
    QVERIFY(picture.save(photo));
    window.openMediaFiles({movie});
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QTRY_VERIFY(window.positionSlider_->maximum() >= 19999);
    window.seekBy(10000);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QCOMPARE(window.previewTimeUs_, 10000000);
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.vlcPlaybackStarted_, 5000);
    // The initial seek must take effect before VLC displays the movie.
    QVERIFY2(window.engine_.time() >= 9500, qPrintable(QString::number(window.engine_.time())));
    auto* slider = window.positionSlider_;
    const QPoint point(slider->width() / 3, slider->height() / 2);
    {
      // Delay the decoder's response and deliver an old progress report from
      // a nearby position. The pointer owns the timeline until the seek lands.
      const QSignalBlocker block(&window.engine_);
      QTest::mousePress(slider, Qt::LeftButton, {}, point);
      const int target = slider->value();
      window.updatePosition(target - 250, slider->maximum());
      QCOMPARE(slider->value(), target);
      QTest::mouseRelease(slider, Qt::LeftButton, {}, point);
      window.updatePosition(target - 250, slider->maximum());
      QCOMPARE(slider->value(), target);
      QCOMPARE(paintedKnobCenter(slider), point.x());
      window.updatePosition(target, slider->maximum());
      QCOMPARE(window.pendingVlcSeekTimeMs_, -1);
    }
    QVERIFY(window.engine_.isPlaying());
    for (int position : {2000, 13500, 4000, 7000}) {
      window.beginSeek();
      window.positionSlider_->setValue(position);
      window.finishSeek();
    }
    QTRY_VERIFY_WITH_TIMEOUT(window.pendingVlcSeekTimeMs_ < 0, 2500);
    QTRY_VERIFY(window.engine_.time() >= 6500 && window.engine_.time() < 9500);
    window.engine_.pause();
    QTRY_VERIFY(!window.engine_.isPlaying());
    window.showPausedVideoFrameAt(5000);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    window.stepVideoFrame(false);
    window.stepVideoFrame(false);
    QTRY_VERIFY(!window.stepPending_);
    QCOMPARE(window.previewTimeUs_, 5033333);
    window.openMediaFiles({photo});
    QVERIFY(window.showingImage_);
    QTest::qWait(120);
    window.setListMode(false);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QCOMPARE(window.previewTimeUs_, 5033333);
    QVERIFY(!window.engine_.isPlaying());
    window.setListMode(true);
    window.imageModel_->clear();
    QTRY_VERIFY(!window.showingImage_);
    window.setListMode(false);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QCOMPARE(window.previewTimeUs_, 5033333);
    window.showPausedVideoFrameAt(20000);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QCOMPARE(window.previewTimeUs_, 19983333);
    window.seekBy(-10000);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QVERIFY(qAbs(window.previewTimeUs_ - 10000000) < 1000);
  }

  void rapidSelectionAndBusyUi() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const auto red = fixtures_.absoluteFilePath("红色.mp4");
    const auto blue = fixtures_.absoluteFilePath("蓝色.mp4");
    MainWindow window;
    window.openMediaFiles({red, blue});
    window.playCurrent();
    window.previewVideoIndex(1);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QTest::qWait(180);
    QVERIFY(!window.engine_.isPlaying());
    QCOMPARE(window.selectedVideoFile(), blue);
    for (int i = 0; i < 16; ++i) window.previewVideoIndex(i % 2);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QVERIFY(window.currentVideoFrame().pixelColor(100, 100).blue() > 200);
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.vlcPlaybackStarted_, 5000);
    int pictures = 0;
    connect(&window.engine_, &VideoEngine::frameReady, &window,
            [&](quint64, const VideoFramePtr&) { ++pictures; });
    QThread::msleep(400);
    QCoreApplication::sendPostedEvents(&window.engine_, QEvent::MetaCall);
    QVERIFY(pictures <= 2);
    QTRY_VERIFY(pictures >= 3);
    window.previewVideoIndex(0);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QTest::qWait(60);
    QVERIFY(window.currentVideoFrame().pixelColor(100, 100).red() > 200);
    QVERIFY(!window.engine_.isPlaying());
  }

  void playerTracksAndSpeed() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    VideoEngine engine;
    engine.setVolume(0);
    QVERIFY(engine.load(fixtures_.absoluteFilePath("tracks.mkv"), VideoEngine::RenderMode::OpenGL));
    engine.playFrom(2000);
    using Track = VideoEngine::TrackType;
    QTRY_VERIFY_WITH_TIMEOUT(engine.isPlaying(), 8000);
    QTRY_VERIFY_WITH_TIMEOUT(engine.tracks(Track::Audio).size() >= 3, 5000);
    QVERIFY(engine.setPlaybackRate(1.5f));
    QCOMPARE(engine.playbackRate(), 1.5f);
    const auto audio = engine.tracks(Track::Audio).last();
    QVERIFY(engine.selectTrack(Track::Audio, audio.id));
    QTRY_COMPARE(engine.selectedTrack(Track::Audio), audio.id);
    QVERIFY(engine.tracks(Track::Subtitle).size() >= 2);
    const auto subs = engine.tracks(Track::Subtitle);
    QVERIFY(engine.selectTrack(Track::Subtitle, subs.last().id));
    QTRY_COMPARE(engine.selectedTrack(Track::Subtitle), subs.last().id);
    QVERIFY(engine.addSubtitle(fixtures_.absoluteFilePath("外挂字幕.srt")));
    QTRY_VERIFY(engine.tracks(Track::Subtitle).size() > subs.size());
    QTRY_VERIFY(engine.time() >= 1500);
    engine.close();
  }

  void screenshotPixelsAndUndo() {
    QImage source(800, 600, QImage::Format_RGB32);
    for (int x = 0; x < source.width(); ++x)
      for (int y = 0; y < source.height(); ++y) source.setPixel(x, y, qRgb(x % 255, y % 255, 30));
    ScreenshotEditor editor;
    editor.reset(source, QSize(400, 300));
    const QRect tiny(4, 8, 16, 9);
    QCOMPARE(editor.selection(tiny), source.copy(8, 16, 32, 18));
    editor.add({ScreenshotEditor::Arrow, {8, 8}, {200, 100}, {}});
    QVERIFY(editor.image() != source);
    auto arrow = editor.image();
    editor.add({ScreenshotEditor::Text, {40, 20}, {}, "样本"});
    QVERIFY(editor.image() != arrow);
    auto text = editor.image();
    editor.add({ScreenshotEditor::Mosaic, {16, 16}, {140, 80}, {}});
    QVERIFY(editor.image() != text);
    const QRect area(0, 0, 180, 90);
    const auto exported = editor.selection(area);
    const auto path = profile_.filePath("annotated.png");
    QVERIFY(MediaFiles::writeImage(exported, path).isEmpty());
    QCOMPARE(QImage(path).convertToFormat(exported.format()), exported);
    editor.undo();
    QCOMPARE(editor.image(), text);
    editor.undo();
    QCOMPARE(editor.image(), arrow);
    editor.undo();
    QCOMPARE(editor.image(), source);
    QVERIFY(!editor.canUndo());
    QCOMPARE(
        ScreenCaptureSource::physicalArea(QRect(10, 10, 80, 40), QSize(100, 100), QSize(150, 150)),
        QRect(15, 15, 120, 60));
    QCOMPARE(
        ScreenCaptureSource::physicalArea(QRect(0, 0, 150, 80), QSize(150, 80), QSize(300, 160)),
        QRect(0, 0, 300, 160));
  }

  void screenshotAnnotations() {
    using Editor = ScreenshotEditor;
    QImage source(500, 375, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
      for (int x = 0; x < source.width(); ++x)
        source.setPixel(x, y, qRgb(x % 220, y % 230, ((x / 4) % 2) * 255));
    Editor editor;
    editor.reset(source, QSize(400, 300));
    const QRect clip(40, 32, 290, 160);
    QCOMPARE(Editor::dragRect(clip.topLeft(), clip.bottomRight()), clip);
    QCOMPARE(Editor::dragRect(clip.bottomRight(), clip.topLeft()), clip);
    QCOMPARE(Editor::dragRect(QPoint(3, 3), QPoint(2, 2)), QRect(2, 2, 2, 2));
    QCOMPARE(editor.pixelRect(clip), QRect(50, 40, 363, 200));
    for (auto tool : {Editor::Rectangle, Editor::Ellipse, Editor::Pen, Editor::Highlighter,
                      Editor::Line, Editor::Arrow, Editor::Number, Editor::Text, Editor::Mosaic}) {
      Editor::Stroke stroke{tool, {60, 65}, {230, 147}, QStringLiteral("图形\nAB")};
      stroke.style.color = QColor("#3ba7ff");
      stroke.style.size = 2;
      stroke.clip = clip;
      stroke.points = {{65, 80}, {80, 60}, {154, 120}};
      const auto before = editor.image();
      editor.add(stroke);
      const auto after = editor.image();
      QVERIFY2(after != before, qPrintable(QString::number(int(tool))));
      QVERIFY(!editor.canRedo());
      editor.undo();
      QCOMPARE(editor.image(), before);
      QVERIFY(editor.canRedo());
      editor.redo();
      QCOMPARE(editor.image(), after);
    }
    while (editor.canUndo()) editor.undo();
    QCOMPARE(editor.image(), source);
    Editor::Stroke mask{Editor::Mosaic, clip.bottomRight(), clip.topLeft(), {}};
    mask.style.mask = Editor::Cover;
    editor.add(mask);
    QVERIFY(!editor.canRedo());
    const auto pixels = editor.pixelRect(clip);
    QImage expected = source;
    QPainter painter(&expected);
    painter.fillRect(pixels, QColor("#171b24"));
    painter.end();
    QCOMPARE(editor.image(), expected);
    editor.undo();
    mask.style.mask = Editor::Blur;
    editor.add(mask);
    const auto blurred = editor.image();
    QVERIFY(blurred != expected && blurred != source);
    editor.undo();
    mask.style.mask = Editor::Pixelate;
    editor.add(mask);
    QVERIFY(editor.image() != blurred);

    // Expanding a selection later must not reveal paint outside its original bounds.
    editor.reset(source, {400, 300});
    Editor::Stroke filled{Editor::Rectangle, {10, 10}, {350, 250}, {}};
    filled.clip = clip;
    filled.style.filled = true;
    filled.style.color = QColor("#171b24");
    editor.add(filled);
    QCOMPARE(editor.image(), expected);
    editor.undo();
    QCOMPARE(editor.image(), source);
  }

#ifdef Q_OS_WIN
  void contextMenuPlacement() {
    const QRect work(-1440, -900, 1440, 852);
    const QSize size(240, 180);
    const auto popup = [&](QPoint pos, QRect anchor, QRect parent = {}) {
      return QRect(MenuPosition::forPopup(work, QRect(pos, size), anchor, parent), size);
    };
    const QRect middle(work.center(), QSize(1, 1));
    QCOMPARE(popup(middle.topLeft(), middle).topLeft(), middle.topLeft());

    // Fits on the monitor, but the last 24 pixels would cover the taskbar.
    const QRect click(-425, -204, 1, 1);
    const auto above = popup(click.topLeft(), click);
    QCOMPARE(above.bottom(), click.top() - 1);
    QCOMPARE(above.left(), click.left());
    const QRect button(-500, -105, 94, 34);
    QCOMPARE(popup(button.bottomLeft(), button).bottom(), button.top() - 1);
    const QRect side(-216, -600, 1, 1);
    QCOMPARE(popup(side.topLeft(), side).right(), side.left() - 1);

    const QRect parent(-385, -400, 175, 345);
    const auto submenu = popup({-216, -190}, {}, parent);
    QVERIFY(work.contains(submenu));
    QCOMPARE(submenu.right(), parent.left() - 1);
    QCOMPARE(submenu.bottom(), work.bottom());
    const auto keyboard = popup({-220, -190}, {});
    QCOMPARE(keyboard.bottomRight(), work.bottomRight());

    // At 1600 x 900 and 200% scaling the edit menu can be taller than
    // either half of the work area. Leave room for the point on one side.
    const QRect compact(0, 0, 800, 402);
    const QRect center(399, 191, 1, 1);
    const QRect tall(399, 1, 165, 233);
    const QRect edit(MenuPosition::forPopup(compact, tall, center), tall.size());
    const QSize traySize(264, 233);
    const QRect tray(MenuPosition::forTray(compact, center, traySize), traySize);
    for (const auto& rect : {edit, tray}) {
      QVERIFY(compact.contains(rect));
      QVERIFY(!rect.intersects(center));
    }
  }

  void trayMenuPlacement() {
    // A secondary display to the left and above the primary, in Qt coordinates.
    const QRect work(-1440, -900, 1440, 852);
    const QRect bottom(-400, -48, 32, 48);
    const QRect top(-400, -948, 32, 48);
    const QRect left(-1488, -400, 48, 32);
    const QRect right(0, -400, 48, 32);
    const QRect overflow(-160, -180, 40, 40);
    for (QSize size : {QSize(264, 226), QSize(301, 255)}) {
      const auto menu = [&](QRect icon) {
        return QRect(MenuPosition::forTray(work, icon, size), size);
      };
      for (auto icon : {bottom, top, left, right, overflow, QRect(-32, -48, 32, 48)}) {
        QVERIFY(work.contains(menu(icon)));
        QVERIFY(!menu(icon).intersects(icon));
      }
      QVERIFY(qAbs(menu(bottom).center().x() - bottom.center().x()) <= 1);
      QCOMPARE(menu(bottom).bottom(), work.bottom() - 4);
      QCOMPARE(menu(top).top(), work.top() + 4);
      QCOMPARE(menu(left).left(), work.left() + 4);
      QCOMPARE(menu(right).right(), work.right() - 4);
      QCOMPARE(menu(overflow).bottom(), overflow.top() - 5);
    }
  }
#endif

  void sharedControls() {
    QWidget host;
    auto* search = AppControls::searchEdit(&host, "Find");
    QCOMPARE(search->placeholderText(), QString("Find"));
    QCOMPARE(search->accessibleName(), search->placeholderText());
    QVERIFY(search->isClearButtonEnabled());
    QVERIFY(!search->actions().isEmpty());
    QVERIFY(!search->actions().first()->icon().isNull());
    auto* named = AppControls::searchEdit(&host, "Find…", "Search files");
    QCOMPARE(named->accessibleName(), QString("Search files"));

    auto* action = AppControls::iconButton(&host, "play", "Play", 19);
    QCOMPARE(action->iconSize(), QSize(19, 19));
    QVERIFY(!action->icon().isNull());
    QCOMPARE(action->toolTip(), QString("Play"));
    QCOMPARE(action->accessibleName(), action->toolTip());
    AppControls::setHint(action, "Pause");
    QCOMPARE(action->toolTip(), QString("Pause"));
    QCOMPARE(action->accessibleName(), action->toolTip());

    AppCheckBox option("Enable", &host);
    option.resize(280, 32);
    QTest::mouseClick(&option, Qt::LeftButton, Qt::NoModifier, QPoint(270, 16));
    QVERIFY(option.isChecked());
  }

  void appToolTips() {
    const auto visibleTip = []() -> QWidget* {
      for (auto* widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && widget->objectName() == "appToolTip") return widget;
      return nullptr;
    };
    const auto hover = [](QWidget* widget, QPoint pos) {
      QHelpEvent event(QEvent::ToolTip, pos, widget->mapToGlobal(pos));
      QApplication::sendEvent(widget, &event);
    };
    const auto screen = QApplication::primaryScreen()->availableGeometry();
    QWidget window(nullptr, Qt::FramelessWindowHint);
    window.resize(180, 100);
    window.move(screen.center() - window.rect().center());
    auto* action = new QPushButton(&window);
    action->setGeometry(window.width() - 32, window.height() - 32, 32, 32);
    action->setToolTip(QStringLiteral("创建"));
    window.show();
    // Hover off-center to distinguish control anchoring from cursor positioning.
    hover(action, {3, 3});
    auto* tip = visibleTip();
    QVERIFY(tip);
    QCOMPARE(tip->windowType(), Qt::ToolTip);
    QCOMPARE(tip->accessibleName(), action->toolTip());
    QVERIFY(!tip->hasFocus());
    QVERIFY(tip->testAttribute(Qt::WA_TransparentForMouseEvents));
    QVERIFY(tip->geometry().top() > action->mapToGlobal(action->rect().bottomLeft()).y());
    QVERIFY(qAbs(tip->geometry().center().x() - action->mapToGlobal(action->rect().center()).x()) <= 1);
    const auto image = tip->grab().toImage();
    // Only the arrow should be opaque near the top. The bottom corners are rounded.
    const int y = image.height() / 16;
    QVERIFY(image.pixelColor(image.width() / 2, y).alpha() > 128);
    QCOMPARE(image.pixelColor(image.width() / 4, y).alpha(), 0);
    QCOMPARE(image.pixelColor(0, image.height() - 1).alpha(), 0);
    const int singleLineHeight = tip->height();
    action->setToolTip(action->toolTip());
    QCOMPARE(visibleTip(), tip);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(action, &leave);
    QVERIFY(!visibleTip());

    AppToolTip::showText(action, "Message", AppToolTip::Placement::Above);
    QVERIFY(visibleTip());
    QVERIFY(visibleTip()->geometry().bottom() < action->mapToGlobal(QPoint()).y());
    AppToolTip::hideText();
    QVERIFY(!visibleTip());

    window.move(screen.bottomRight() - window.rect().bottomRight());
    hover(action, action->rect().center());
    tip = visibleTip();
    QVERIFY(tip);
    QVERIFY(screen.contains(tip->geometry()));
    QVERIFY(tip->geometry().bottom() < action->mapToGlobal(QPoint()).y());
    delete action;
    QVERIFY(!visibleTip());

    QListWidget list(&window);
    list.setGeometry(window.rect());
    auto* item = new QListWidgetItem("Preview", &list);
    const auto text = QStringLiteral("<b>A & B</b>\n") + QString(300, 'x');
    item->setToolTip(text);
    list.show();
    hover(list.viewport(), list.visualItemRect(item).center());
    tip = visibleTip();
    QVERIFY(tip);
    QCOMPARE(tip->accessibleName(), text);
    QVERIFY(tip->height() > singleLineHeight);
    QVERIFY(screen.contains(tip->geometry()));
    list.clear();
    QVERIFY(!visibleTip());
    hover(&window, window.rect().center());
    QVERIFY(!visibleTip());
    AppToolTip::showText(&window, "Message", AppToolTip::Placement::Center);
    QVERIFY(visibleTip());
    window.hide();
    QVERIFY(!visibleTip());
  }

  void recordingControls() {
    QSettings().setValue("screenRecord/fps", 60);
    ScreenRecordSetupDialog dialog;
    const auto initial = dialog.options();
    QCOMPARE(initial.frameRate(), 60);
    QVERIFY(!initial.hasAudio());
    auto* system = dialog.findChild<AppCheckBox*>("systemAudio");
    auto* mic = dialog.findChild<AppCheckBox*>("microphone");
    auto* gif = dialog.findChild<AppRadioButton*>("gifFormat");
    auto* mp4 = dialog.findChild<AppRadioButton*>("mp4Format");
    QVERIFY(system && mic && gif && mp4);
    QTest::mouseClick(system, Qt::LeftButton);
    QTest::mouseClick(mic, Qt::LeftButton);
    auto* path = dialog.findChild<QLineEdit*>("recordDirectory");
    QVERIFY(path);
    path->setText(profile_.path());
    QCOMPARE(dialog.options().outputDirectory, profile_.path());
    QVERIFY(dialog.options().hasAudio());
    QTest::mouseClick(gif, Qt::LeftButton);
    QCOMPARE(dialog.options().frameRate(), 10);
    QCOMPARE(dialog.options().limitSeconds(), 180);
    QVERIFY(!dialog.options().hasAudio());
    QTest::mouseClick(mp4, Qt::LeftButton);
    QCOMPARE(dialog.options().frameRate(), 60);
    QCOMPARE(dialog.options().limitSeconds(), 1800);
    QVERIFY(dialog.options().microphone && dialog.options().systemAudio);
    QTRY_COMPARE(mp4->property("checkedProgress").toDouble(), 1.0);
    QTRY_COMPARE(gif->property("checkedProgress").toDouble(), 0.0);
    const QString screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty()) {
      dialog.adjustSize();
      QVERIFY(dialog.grab().save(QDir(screenshots).filePath("settings.png")));
    }
    QTest::mouseClick(gif, Qt::LeftButton);
    QTRY_COMPARE(gif->property("checkedProgress").toDouble(), 1.0);
    QTRY_COMPARE(mp4->property("checkedProgress").toDouble(), 0.0);
    if (!screenshots.isEmpty()) {
      dialog.adjustSize();
      QVERIFY(dialog.grab().save(QDir(screenshots).filePath("gif-settings.png")));
    }
    auto* confirm = dialog.findChild<QPushButton*>("confirm");
    QVERIFY(confirm);
    confirm->click();
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    ScreenRecordSetupDialog restored;
    QCOMPARE(restored.options().frameRate(), 10);
    QVERIFY(!restored.options().hasAudio());
    QCOMPARE(restored.options().outputDirectory, profile_.path());
    auto* mp4Again = restored.findChild<AppRadioButton*>("mp4Format");
    QVERIFY(mp4Again);
    QTest::mouseClick(mp4Again, Qt::LeftButton);
    QCOMPARE(restored.options().frameRate(), 60);
    QVERIFY(restored.options().systemAudio && restored.options().microphone);
  }

  void hotkeyValidation() {
    QVERIFY(GlobalShortcut::supported(QKeySequence("Ctrl+Shift+A")));
    QVERIFY(GlobalShortcut::supported(QKeySequence("Alt+F9")));
    QVERIFY(!GlobalShortcut::supported(QKeySequence("A")));
    QVERIFY(!GlobalShortcut::supported(QKeySequence("Ctrl+A,Ctrl+B")));
#ifdef Q_OS_WIN
    GlobalShortcut first, other;
    const QKeySequence testKey("Ctrl+Shift+Alt+F8");
    QVERIFY(first.setSequence(testKey));
    bool occupied = false;
    QVERIFY(!other.setSequence(testKey, &occupied));
    QVERIFY(occupied);
    QVERIFY(first.setSequence({}));
    QVERIFY(other.setSequence(testKey, &occupied));
    QVERIFY(!occupied);
#endif
  }

  void shiftedDigitKeys() {
    const auto modifiers = Qt::ControlModifier | Qt::ShiftModifier;
    const QString symbols = ")!@#$%^&*(";
    for (int i = 0; i < 10; ++i) {
      const int digit = Qt::Key_0 + i;
      QKeyEvent key(QEvent::KeyPress, symbols.at(i).unicode(), modifiers);
      QCOMPARE(GlobalShortcut::baseKey(key), digit);
      QVERIFY(GlobalShortcut::supported(QKeySequence(int(modifiers) | digit)));
    }
    QKeyEvent plain(QEvent::KeyPress, Qt::Key_Dollar, Qt::ControlModifier);
    QCOMPARE(GlobalShortcut::baseKey(plain), int(Qt::Key_Dollar));
    QKeyEvent pad(QEvent::KeyPress, Qt::Key_Asterisk, modifiers | Qt::KeypadModifier);
    QCOMPARE(GlobalShortcut::baseKey(pad), int(Qt::Key_Asterisk));
#ifdef Q_OS_WIN
    // A non-US layout may put a different symbol on the same physical key.
    QKeyEvent digit(QEvent::KeyPress, Qt::Key_QuoteDbl, modifiers, 3, '2', 0);
    QCOMPARE(GlobalShortcut::baseKey(digit), int(Qt::Key_2));
    QKeyEvent symbol(QEvent::KeyPress, Qt::Key_Dollar, modifiers, 27, VK_OEM_6, 0);
    QCOMPARE(GlobalShortcut::baseKey(symbol), int(Qt::Key_Dollar));
#endif
  }

  void captureShortcutSettings() {
    QWidget window;
    AppSettings settings(&window);
    auto values = settings.values();
    QCOMPARE(values.screenshot, QKeySequence("Ctrl+Shift+A"));
    QCOMPARE(values.recording, QKeySequence("Ctrl+Shift+R"));
    QVERIFY(values.closeToTray);
    for (const char* invalid : {"Ctrl+Shift+A", "Ctrl+T", "Ctrl+Alt+Shift+P", "Ctrl+Alt+Shift+X",
                                "Ctrl+O", "Ctrl+F", "Ctrl+C", "F11", "Alt+F4", "A",
                                "Ctrl+A,Ctrl+B", ""}) {
      values.recording = QKeySequence(invalid);
      QVERIFY2(!settings.save(values).isEmpty(), invalid);
    }
    QCOMPARE(settings.values().recording, QKeySequence("Ctrl+Shift+R"));
    QVERIFY(!QSettings().contains("screenRecord/key"));
    values.screenshot = QKeySequence("Ctrl+Alt+Shift+F7");
    values.recording = QKeySequence("Ctrl+Alt+Shift+F8");
    values.closeToTray = false;
    QCOMPARE(settings.save(values), QString());
    // Another instance owns the keys. An unregistered action still has a local fallback.
    QWidget second;
    AppSettings restored(&second);
    QCOMPARE(restored.values().recording, values.recording);
    QVERIFY(!restored.values().closeToTray);
    QSignalSpy recording(&restored, &AppSettings::recordingRequested);
    for (auto* shortcut : second.findChildren<QShortcut*>()) {
      if (shortcut->key() == values.recording && shortcut->isEnabled()) emit shortcut->activated();
    }
    QCOMPARE(recording.count(), 1);

    // Upgrade from a profile that uses the new recording default for screenshots.
    QSettings().setValue("screenshot/key", "Ctrl+Shift+R");
    QSettings().remove("screenRecord/key");
    QWidget third;
    AppSettings upgraded(&third);
    QCOMPARE(upgraded.values().screenshot, QKeySequence("Ctrl+Shift+R"));
    QVERIFY(upgraded.values().screenshot != upgraded.values().recording);
  }

  void languagePreferences() {
    using Language = AppSettings::Language;
    QCOMPARE(AppSettings::savedLanguage(), Language::System);
    QSettings().setValue("application/language", "unknown");
    QCOMPARE(AppSettings::savedLanguage(), Language::System);
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    QSettings().setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
    QWidget owner;
    AppSettings settings(&owner);
    const auto initial = AppSettings::activeLanguage();
    if (AppSettings::resolveLanguage(Language::SimplifiedChinese) == Language::English)
      QSKIP("No Chinese catalog in this build");
    auto values = settings.values();
    for (auto language : {Language::English, Language::SimplifiedChinese}) {
      values.language = language;
      QCOMPARE(settings.save(values), QString());
      QCOMPARE(AppSettings::savedLanguage(), language);
      QCOMPARE(AppSettings::activeLanguage(), initial);
      QProcess nextLaunch;
      nextLaunch.start(QCoreApplication::applicationFilePath(), {"--language-probe", profile_.path()});
      QVERIFY(nextLaunch.waitForFinished(15000));
      QCOMPARE(nextLaunch.exitCode(), 0);
      QCOMPARE(nextLaunch.readAllStandardOutput().trimmed(),
               language == Language::English ? QByteArray("Open files|Selected area|Language")
                                             : QStringLiteral("打开文件|选区录制|界面语言").toUtf8());
    }
    values.language = Language::System;
    values.recording = values.screenshot;
    QVERIFY(!settings.save(values).isEmpty());
    QCOMPARE(AppSettings::savedLanguage(), Language::SimplifiedChinese);
    values.recording = settings.values().recording;
    QCOMPARE(settings.save(values), QString());
    QCOMPARE(AppSettings::savedLanguage(), Language::System);
  }

  void languageButtons() {
    using Language = AppSettings::Language;
    if (AppSettings::resolveLanguage(Language::SimplifiedChinese) == Language::English)
      QSKIP("No Chinese catalog in this build");
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    QSettings().setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
    QWidget owner;
    AppSettings settings(&owner);
    const bool chinese = AppSettings::activeLanguage() == Language::SimplifiedChinese;
    const auto target = chinese ? Language::English : Language::SimplifiedChinese;
    for (const auto* action : {"cancel", "confirm", "saveAndRestart"}) {
      AppSettingsDialog dialog(&settings, true);
      auto button = [&](const char* name) { return dialog.findChild<QPushButton*>(name); };
      auto* other = button(chinese ? "languageEnglish" : "languageChinese");
      auto* restart = button("saveAndRestart");
      auto* system = button("languageSystem");
      QVERIFY(other && restart && system && button("resetSettings") && button("confirm"));
      dialog.setAttribute(Qt::WA_DontShowOnScreen);
      dialog.setAttribute(Qt::WA_ShowWithoutActivating);
      dialog.show();
      QApplication::processEvents();
      const auto initialWidth = dialog.width();
      const auto row = system->geometry();
      for (const auto* name : {"languageSystem", "languageChinese", "languageEnglish"}) {
        const auto* option = button(name);
        QVERIFY(option);
        QVERIFY(qAbs(option->width() - row.width()) <= 1);
        QCOMPARE(option->y(), row.y());
        const int label = option->fontMetrics().horizontalAdvance(option->text());
        QVERIFY2(option->width() >= label + option->iconSize().width() + 4 + 2 * 16, name);
      }
      QCOMPARE(restart->isHidden(), settings.values().language != target);
      other->click();
      QApplication::processEvents();
      QCOMPARE(dialog.width(), initialWidth);
      QCOMPARE(system->geometry(), row);
      QVERIFY(other->isChecked() && !other->icon().isNull());
      QVERIFY(!system->isChecked() && system->icon().isNull());
      QVERIFY(!restart->isHidden());
      if (QByteArray(action) == "cancel") {
        button("resetSettings")->click();
        QVERIFY(system->isChecked() && !system->icon().isNull());
        QVERIFY(restart->isHidden());
        other->click();
        dialog.reject();
        QCOMPARE(AppSettings::savedLanguage(), Language::System);
      } else {
        button(action)->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(AppSettings::savedLanguage(), target);
      }
      QCOMPARE(dialog.restartRequested(), QByteArray(action) == "saveAndRestart");
    }
  }

#ifdef Q_OS_WIN
  void globalShortcutTransaction() {
    const QKeySequence a("Ctrl+Alt+Shift+F5"), b("Ctrl+Alt+Shift+F6");
    const QKeySequence c("Ctrl+Alt+Shift+F7"), d("Ctrl+Alt+Shift+F9");
    // A running player may own Ctrl+Alt+V. Use test chords for all three actions.
    const QKeySequence history("Ctrl+Alt+Shift+F8");
    QSettings().setValue("clipboard/key", history.toString());
    auto preferences = [&](QKeySequence shot, QKeySequence record, bool tray) {
      AppSettings::Preferences values;
      values.screenshot = shot;
      values.recording = record;
      values.closeToTray = tray;
      values.clipboardKey = history;
      return values;
    };
    // Opt-out flags written by older versions must not disable global shortcuts.
    QSettings().setValue("screenshot/key", a.toString());
    QSettings().setValue("screenRecord/key", b.toString());
    QSettings().setValue("screenshot/global", false);
    QSettings().setValue("screenRecord/global", false);
    GlobalShortcut occupied;
    QVERIFY(occupied.setSequence(d));
    {
      QWidget window;
      AppSettings settings(&window);
      QVERIFY(settings.registered(a) && settings.registered(b));
      QVERIFY(settings.registered(history));
      auto original = preferences(a, b, false);
      QCOMPARE(settings.save(original), QString());
      QVERIFY(!QSettings().contains("screenshot/global"));
      QVERIFY(!QSettings().contains("screenRecord/global"));
      auto candidate = preferences(c, d, true);
      QVERIFY(settings.check(candidate).contains(d.toString(QKeySequence::NativeText)));
      QVERIFY(settings.save(candidate).contains(d.toString(QKeySequence::NativeText)));
      QVERIFY(settings.registered(a) && settings.registered(b));
      QVERIFY(!settings.registered(c) && !settings.registered(d));
      QVERIFY(!QSettings().value("application/closeToTray").toBool());
      QCOMPARE(QSettings().value("screenshot/key").toString(), a.toString());
      GlobalShortcut probe;
      QVERIFY(!probe.setSequence(a));
      QVERIFY(!probe.setSequence(b));
      QVERIFY(probe.setSequence(c));
      std::swap(original.screenshot, original.recording);
      QCOMPARE(settings.save(original), QString());
      QCOMPARE(settings.values().screenshot, b);
      QCOMPARE(settings.values().recording, a);
      QVERIFY(settings.registered(a) && settings.registered(b));
      QVERIFY(probe.setSequence({}));
      original.recording = c;
      QCOMPARE(settings.save(original), QString());
      QVERIFY(probe.setSequence(a));
      QVERIFY(!probe.setSequence(b));
    }
    // A different application acquired b while the player was closed.
    QVERIFY(occupied.setSequence(b));
    QWidget window;
    AppSettings settings(&window);
    QVERIFY(settings.startupWarning().contains(b.toString(QKeySequence::NativeText)));
    QVERIFY(settings.registered(c));
    QVERIFY(!settings.registered(b));
    for (const auto* local : window.findChildren<QShortcut*>())
      QCOMPARE(local->isEnabled(), local->key() == b);
    auto engineOnly = settings.values();
    engineOnly.ocrEngine = Ocr::Engine::Tesseract;
    QCOMPARE(settings.save(engineOnly), QString());
    QCOMPARE(AppSettings::savedOcrEngine(), Ocr::Engine::Tesseract);
    QVERIFY(!settings.registered(b));
    // An unchanged, temporarily unavailable shortcut must not block a language change.
    auto languageOnly = settings.values();
    languageOnly.language = AppSettings::Language::English;
    QCOMPARE(settings.save(languageOnly), QString());
    QCOMPARE(AppSettings::savedLanguage(), AppSettings::Language::English);
    QVERIFY(!settings.registered(b));
    QVERIFY(!settings.startupWarning().isEmpty());
    languageOnly.recording = languageOnly.screenshot;
    QVERIFY(!settings.save(languageOnly).isEmpty());
    QVERIFY(occupied.setSequence({}));
    QCOMPARE(settings.save(settings.values()), QString());
    QVERIFY(settings.registered(b));
    QVERIFY(settings.startupWarning().isEmpty());
    QVERIFY(!occupied.setSequence(b));
    QCOMPARE(settings.save(preferences(a, c, false)), QString());
    QVERIFY(occupied.setSequence(b));
  }
#endif

  void audioClockAndMix() {
    RecordingAudio mixer(true);
    AudioBlock system, mic;
    mic.input = AudioBlock::Microphone;
    system.sampleRate = 48000;
    mic.sampleRate = 44100;
    system.stereo.assign(960, 0.5f);
    mic.stereo.assign(882, 0.25f);
    mixer.append(system, 0);
    mixer.append(mic, 0);
    float left[480]{}, right[480]{};
    mixer.read(left, right, 480);
    QCOMPARE(left[0], 0.375f);
    QCOMPARE(right[479], 0.375f);
    mixer.append(system, 20000);
    mixer.read(left, right, 480);
    QCOMPARE(left[0], 0.0f);
    QCOMPARE(right[479], 0.0f);
    mixer.read(left, right, 480);
    QCOMPARE(left[0], 0.25f);
  }

  void captureStateAndFailure() {
    QTemporaryDir directory;
    ScreenRecorderService recorder;
    QSignalSpy started(&recorder, &ScreenRecorderService::recordingStarted);
    QSignalSpy failed(&recorder, &ScreenRecorderService::recordingFailed);
    QSignalSpy finished(&recorder, &ScreenRecorderService::recordingFinished);
    ScreenRecordOptions options;
    options.format = ScreenRecordOptions::Format::Gif;
    const auto path = directory.filePath("pause.gif");
    QVERIFY(recorder.startSource(std::make_unique<TestCapture>(TestCapture::Fail), path, options));
    QTRY_COMPARE(failed.count(), 1);
    QCOMPARE(finished.count(), 0);
    QVERIFY(!recorder.isActive());
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(
        recorder.startSource(std::make_unique<TestCapture>(TestCapture::Static), path, options));
    QTRY_COMPARE(started.count(), 2);
    QTest::qWait(300);
    recorder.setPaused(true);
    QCOMPARE(recorder.state(), ScreenRecorderService::State::Paused);
    QTest::qWait(600);
    recorder.setPaused(false);
    QVERIFY(recorder.isRecording());
    QTest::qWait(300);
    recorder.stop();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(failed.count(), 1);
    QVERIFY(!recorder.isActive());
    const int count = QImageReader(path).imageCount();
    QVERIFY2(count >= 5 && count <= 9, qPrintable(QString::number(count)));
  }

  void recordingPreviewAfterStop() {
    QTemporaryDir directory;
    const QSize size(1394, 952);
    const auto path = directory.filePath("crop.mp4");
    QSettings().setValue("player/autoPlay", true);
    MainWindow window;
    QSignalSpy ready(&window.engine_, &VideoEngine::firstFrame);
    auto& recorder = window.screenRecorder_;
    QSignalSpy started(&recorder, &ScreenRecorderService::recordingStarted);
    QSignalSpy finished(&recorder, &ScreenRecorderService::recordingFinished);
    ScreenRecordOptions options;
    options.systemAudio = options.microphone = true;
    QVERIFY(recorder.startSource(std::make_unique<TestCapture>(TestCapture::Sync, size), path,
                                 options));
    QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 5000);
    QTest::qWait(480);
    recorder.stop();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 6000);
    QCOMPARE(window.playlistModel_->files(), QStringList{path});

    // This crop produces a 122-pixel thumbnail. A tightly packed RGB32
    // target allowed swscale to write 24 bytes past its last scanline.
    ThumbnailLoader loader;
    QSignalSpy thumbnails(&loader, &ThumbnailLoader::thumbnailReady);
    loader.request(path);
    QTRY_COMPARE_WITH_TIMEOUT(thumbnails.count(), 1, 5000);
    const auto image = thumbnails.first().at(1).value<QImage>();
    QCOMPARE(image.size(), QSize(122, 84));
    QVERIFY(image.bytesPerLine() >= 128 * 4);
    QVERIFY(image.pixelColor(121, 83).red() < 25);
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 5000);
    const auto frame = VideoPreviewLoader::decode(path, 0, 0, {}, nullptr);
    QVERIFY(frame);
    QCOMPARE(frame->size, size);
    QCOMPARE(frame->toImage().size(), size);
  }

  void videoThumbnailSelection_data() {
    QTest::addColumn<int>("durationMs");
    QTest::addColumn<QImage>("opening");
    QTest::addColumn<QImage>("secondCard");
    QTest::addColumn<QImage>("later");
    const auto card = [](Qt::GlobalColor color, bool striped = true) {
      QImage image(160, 96, QImage::Format_RGB32);
      image.fill(color);
      if (striped) {
        QPainter painter(&image);
        painter.fillRect(0, 0, 32, 96, Qt::white);
        painter.fillRect(128, 0, 32, 96, Qt::black);
      }
      return image;
    };
    const auto green = card(Qt::green);
    const auto black = card(Qt::black, false);
    auto title = black;
    QPainter(&title).fillRect(68, 45, 24, 6, Qt::white);
    const auto solid = card(Qt::magenta, false);
    const auto flatGreen = card(Qt::green, false);
    QTest::newRow("prefer ten percent") << 20000 << card(Qt::red) << green << card(Qt::blue);
    // At 1.7 s the picture is red, but the nearest keyframe at 2 s is green.
    QTest::newRow("nearer following keyframe") << 17000 << card(Qt::red) << green << card(Qt::blue);
    QTest::newRow("skip black") << 20000 << black << black << green;
    QTest::newRow("skip black with small title") << 20000 << black << title << green;
    QTest::newRow("skip solid color") << 20000 << solid << solid << green;
    QTest::newRow("all solid fallback") << 20000 << flatGreen << flatGreen << flatGreen;
    QTest::newRow("brief recording") << 200 << black << green << green;
  }

  void videoThumbnailSelection() {
    QFETCH(int, durationMs);
    QFETCH(QImage, opening);
    QFETCH(QImage, secondCard);
    QFETCH(QImage, later);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("thumbnail.mp4");
    const auto error = std::async(std::launch::async, [&]() -> QString {
                         RecordingWriter writer;
                         if (!writer.open(path, opening.size(), {})) return writer.error();
                         // Two-second GOPs at 30 fps. The six-frame clip changes
                         // after its opening frame to exercise non-keyframe fallback.
                         const int frames = durationMs * 30 / 1000;
                         const int changeFrame = frames < 60 ? 1 : 60;
                         for (int i = 0; i < qMin(frames, 120); ++i) {
                           const auto& frame = i < changeFrame ? opening : secondCard;
                           if (!writer.append(frame, (i * 1000000LL + 29) / 30)) return writer.error();
                         }
                         if (frames > 120 && !writer.append(later, 4000000)) return writer.error();
                         if (!writer.finish(durationMs * 1000LL)) return writer.error();
                         return {};
                       }).get();
    QVERIFY2(error.isEmpty(), qPrintable(error));
    ThumbnailLoader loader;
    QSignalSpy ready(&loader, &ThumbnailLoader::thumbnailReady);
    loader.request(path);
    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 5000);
    QCOMPARE(ready.first().at(0).toString(), path);
    const auto image = ready.first().at(1).value<QImage>();
    QVERIFY(!image.isNull());
    const auto center = image.pixelColor(image.rect().center());
    QVERIFY2(center.green() > 180 && center.red() < 80 && center.blue() < 80, qPrintable(center.name()));
  }

  void recordingDimensions_data() {
    QTest::addColumn<QSize>("size");
    QTest::addColumn<int>("fps");
    QTest::newRow("small crop") << QSize(96, 96) << 30;
    QTest::newRow("portrait") << QSize(720, 1280) << 30;
    QTest::newRow("4K 60 fps") << QSize(3840, 2160) << 60;
  }

  void recordingDimensions() {
    QFETCH(QSize, size);
    QFETCH(int, fps);
    QTemporaryDir folder;
    const auto file = folder.filePath("size.mp4");
    const auto result = std::async(std::launch::async, [&]() -> QString {
                          ScreenRecordOptions options;
                          options.fps = fps;
                          RecordingWriter writer;
                          if (!writer.open(file, size, options)) return writer.error();
                          QImage frame(size, QImage::Format_RGB32);
                          frame.fill(Qt::green);
                          if (!writer.append(frame, 0)) return writer.error();
                          frame.fill(Qt::red);
                          if (!writer.append(frame, 150000) || !writer.finish(180000))
                            return writer.error();
                          return {};
                        }).get();
    QVERIFY2(result.isEmpty(), qPrintable(result));
    QString error;
    auto frame = VideoPreviewLoader::decode(file, 180000, 0, {}, &error);
    QVERIFY2(frame, qPrintable(error));
    QCOMPARE(frame->size, size);
    QVERIFY(frame->toImage().pixelColor(size.width() / 2, size.height() / 2).red() >= 190);
  }

  void recordingOutput_data() {
    QTest::addColumn<bool>("gif");
    QTest::addColumn<bool>("audio");
    QTest::addColumn<int>("fps");
    QTest::newRow("silent MP4") << false << false << 30;
    QTest::newRow("stereo AAC MP4") << false << true << 60;
    QTest::newRow("GIF always silent") << true << true << 60;
  }

  void recordingOutput() {
    QFETCH(bool, gif);
    QFETCH(bool, audio);
    QFETCH(int, fps);
    QTemporaryDir directory;
    const QString destination = directory.filePath(gif ? "录制.gif" : "录制.mp4");
    ScreenRecordOptions options;
    options.format = gif ? ScreenRecordOptions::Format::Gif : ScreenRecordOptions::Format::Mp4;
    options.systemAudio = options.microphone = audio;
    options.fps = fps;
    QImage image(320, 180, QImage::Format_RGB32);
    const auto result = std::async(std::launch::async, [&]() -> QString {
                          RecordingWriter writer;
                          if (!writer.open(destination, image.size(), options))
                            return writer.error();
                          for (int i = 0; i < 200; ++i) {
                            AudioBlock block;
                            block.sampleRate = 48000;
                            block.stereo.assign(960, (i % 20 == 0) ? 0.4f : 0.0f);
                            writer.addAudio(block, i * 10000, 0);
                            if (i >= 60 && i < 120) continue;  // Simulate a stalled video producer.
                            image.fill(i % 20 == 0 ? Qt::white : Qt::black);
                            if (!writer.append(image, i * 10000)) return writer.error();
                          }
                          if (QFileInfo::exists(destination))
                            return "File published before finalization";
                          if (!writer.finish(2000000)) return writer.error();
                          return {};
                        }).get();
    QVERIFY2(result.isEmpty(), qPrintable(result));
    AVFormatContext* file = nullptr;
    QVERIFY(avformat_open_input(&file, destination.toUtf8(), nullptr, nullptr) >= 0);
    QVERIFY(avformat_find_stream_info(file, nullptr) >= 0);
    const auto duration = file->duration;
    const auto video = av_find_best_stream(file, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const auto sound = av_find_best_stream(file, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    const bool audioExpected = audio && !gif;
    QCOMPARE(sound >= 0, audioExpected);
    QVERIFY(video >= 0);
    QCOMPARE(file->streams[video]->codecpar->codec_id, gif ? AV_CODEC_ID_GIF : AV_CODEC_ID_H264);
    if (audioExpected) QCOMPARE(file->streams[sound]->codecpar->codec_id, AV_CODEC_ID_AAC);
    avformat_close_input(&file);
    QVERIFY2(qAbs(duration - 2000000) <= 120000, qPrintable(QString::number(duration)));
    QString error;
    auto frame = VideoPreviewLoader::decode(destination, 1800000, 0, {}, &error);
    QVERIFY2(frame, qPrintable(error));
    QCOMPARE(frame->size, image.size());
  }

  void gifRoundTrip() {
    QTemporaryDir dir;
    const QString destination = dir.filePath("动图.gif");
    MediaFiles::RecordingOutput output;
    QVERIFY(output.prepare(destination).isEmpty());
    {
      GifEncoder encoder(output.workingPath(), 160, 96, 10);
      QVERIFY2(encoder.isReady(), qPrintable(encoder.error()));
      QImage image(160, 96, QImage::Format_ARGB32);
      for (int i = 0; i < 10; ++i) {
        image.fill(i % 2 ? Qt::blue : Qt::red);
        QVERIFY(encoder.appendBgraFrame(image.bits(), image.bytesPerLine()));
      }
      QVERIFY(encoder.finish());
    }
    QVERIFY(!QFile::exists(destination));
    QCOMPARE(output.publish(false), QString());
    QImageReader reader(destination);
    QCOMPARE(reader.imageCount(), 10);
    const auto gif = readBytes(destination);
    const auto lastControl = gif.lastIndexOf(QByteArray::fromHex("21f904"));
    QVERIFY(lastControl >= 0 && lastControl + 5 < gif.size());
    // GIF stores the delay little-endian in hundredths of a second.
    QCOMPARE(int(uchar(gif.at(lastControl + 4))) + 256 * int(uchar(gif.at(lastControl + 5))), 10);
    const QString copy = dir.filePath("copy.gif");
    QVERIFY(MediaFiles::copyOriginal(destination, copy).isEmpty());
    QCOMPARE(readBytes(copy), readBytes(destination));
    QVERIFY(output.prepare(dir.filePath("broken.gif")).isEmpty());
    auto partial = readBytes(destination);
    partial.chop(1);
    QVERIFY(writeBytes(output.workingPath(), partial));
    QVERIFY(!output.publish(false).isEmpty());
    QVERIFY(!QFile::exists(output.destination()));
  }
};

int main(int argc, char** argv) {
  configureDesktop();
  QApplication app(argc, argv);
  if (app.arguments().value(1) == "--language-probe") {
    QCoreApplication::setApplicationName("MediaTests");
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, app.arguments().value(2));
    configureInterface();
    const auto text = MainWindow::tr("Open files") + "|" + ScreenRecordSetupDialog::tr("Selected area") +
                      "|" + AppSettingsDialog::tr("Language");
    QFile output;
    if (!output.open(stdout, QIODevice::WriteOnly)) return 1;
    output.write(text.toUtf8());
    return 0;
  }
  configureInterface();
  MediaTests tests;
  return QTest::qExec(&tests, argc, argv);
}
#include "MediaTests.moc"
