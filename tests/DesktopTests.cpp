// Explicit desktop integration tests. Only run in an unlocked test session.
// Every saved region is inside the test card. Audio endpoint tests require
// separate opt-in. The Windows probe counts frames entirely in memory.
#include "AppStartup.h"
#include "MediaFiles.h"
#include "RecordingWriter.h"
#include <QRandomGenerator>
#include "GlobalShortcut.h"
#include "MainWindow.h"
#include "VideoStill.h"
#include "PlaylistPanel.h"
#include "PlaylistModel.h"
#include "YuvOpenGLWidget.h"
#include <QComboBox>
#include <QSlider>
#include <QSettings>
#include <QStackedWidget>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
#include <QLineEdit>
#include <QLabel>
#include <QProcess>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QMessageBox>
#include <QTimer>
#include <QMimeData>
#include <QUrl>
#include "ScreenCaptureSource.h"
#include "ScreenRecorderService.h"
#include "ScreenRecordSetupDialog.h"
#include "ScreenSelectionOverlay.h"
#include "VideoPreviewLoader.h"

#include <QApplication>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>
#include <QWindow>
#ifdef Q_OS_WIN
#include "AudioEndpoint_win.h"
#include <mmsystem.h>
#include <future>
#endif

namespace {
class TestCard final : public QWidget {
 public:
  TestCard() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_ShowWithoutActivating);
  }
  QColor color = Qt::green;
  bool blueStrip = true;

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), color);
    if (blueStrip) painter.fillRect(width() - 100, 0, 100, height(), Qt::blue);
  }
};

bool solid(const QImage& image, int channel) {
  if (image.isNull()) return false;
  const auto color = image.pixelColor(image.width() / 2, image.height() / 2);
  const int components[]{color.red(), color.green(), color.blue()};
  for (int i = 0; i < 3; ++i)
    if (channel == i ? components[i] < 180 : components[i] > 75) return false;
  return true;
}

QWidget* toolbar(const ScreenSelectionOverlay& overlay) {
  for (auto* widget : QApplication::topLevelWidgets())
    if (widget->internalWinId() == overlay.toolbarId()) return widget;
  return nullptr;
}

void drag(QWidget* widget, QPoint from, QPoint to) {
  QTest::mousePress(widget, Qt::LeftButton, Qt::NoModifier, from);
  QTest::mouseRelease(widget, Qt::LeftButton, Qt::NoModifier, to);
}
}  // namespace

class DesktopTests final : public QObject {
  Q_OBJECT
  QTemporaryDir profile_;
  int caseId_ = 0;
#ifdef Q_OS_LINUX
  QUrl opened_;
  Q_INVOKABLE void captureUrl(const QUrl& url) { opened_ = url; }

  void answerFileDialog(const QString& path) {
    QTimer::singleShot(160, this, [path] {
      auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
      if (!dialog) return;
      if (path.isEmpty()) {
        dialog->reject();
        return;
      }
      dialog->setDirectory(QFileInfo(path).absolutePath());
      auto* name = dialog->findChild<QLineEdit*>("fileNameEdit");
      if (name)
        name->setText(QFileInfo(path).fileName());
      else
        dialog->selectFile(path);
      static_cast<QDialog*>(dialog)->accept();
    });
    // Avoid hanging if a platform dialog rejects the selected fixture.
    QTimer::singleShot(3000, this, [] {
      if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget()))
        dialog->reject();
    });
  }
#endif
 private slots:
  void initTestCase() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_DESKTOP") != "1")
      QSKIP("Set ASTERVIEWX_TEST_DESKTOP=1 in a test desktop session");
    QVERIFY(profile_.isValid());
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QCoreApplication::setApplicationName("DesktopTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile_.path());
    QVERIFY(QSettings().fileName().startsWith(profile_.path()));
    QApplication::setQuitOnLastWindowClosed(false);
  }

  void init() {
    QSettings settings;
    settings.clear();
    const auto media = profile_.filePath(QString("media-%1").arg(++caseId_));
    settings.setValue("paths/pictures", media);
    settings.setValue("paths/movies", media);
    settings.setValue("player/autoPlay", false);
    settings.setValue("player/volume", 0);
  }

  void rendererTransitions() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const QDir fixtures(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto red = fixtures.absoluteFilePath("红色.mp4");
    const auto blue = fixtures.absoluteFilePath("蓝色.mp4");
    const QString screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.resize(940, 560);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    if (!screenshots.isEmpty()) QVERIFY(window.grab().save(QDir(screenshots).filePath("home.png")));
    window.openMediaFiles({red, blue});
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QTRY_VERIFY(window.positionSlider_->maximum() >= 19999);
    window.togglePlaylistPanel();
    window.showControlsTemporarily();
    QTest::qWait(200);
    QVERIFY(window.recordButton_->isVisible());
    QVERIFY(!window.fpsLabel_->isVisible());
    QVERIFY(window.recordButton_->geometry().intersects(window.controls_->rect()));
    if (!screenshots.isEmpty())
      QVERIFY(window.grab().save(QDir(screenshots).filePath("player.png")));
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.vlcPlaybackStarted_, 8000);
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.isPlaying(), 5000);
    QTRY_COMPARE(window.videoStack_->currentWidget(), static_cast<QWidget*>(window.yuvWidget_));
    QTRY_VERIFY(window.yuvWidget_->isValid());
    QTRY_VERIFY(solid(window.yuvWidget_->grabFramebuffer(), 0));
    QTRY_VERIFY(window.fpsLabel_->isVisible());
    window.seekBy(10000);
    QTRY_VERIFY(window.engine_.time() >= 9500);
    const auto position = window.positionSlider_->value();
    window.rendererCombo_->setCurrentIndex(1);
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.renderMode() == VideoEngine::RenderMode::NativeWindow &&
                                 window.vlcPlaybackStarted_ && window.engine_.isPlaying(),
                             8000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(window.engine_.time() - position) <= 1800, 3000);
    QCOMPARE(window.videoStack_->currentWidget(), window.nativeWidget_);
    QVERIFY(!window.fpsLabel_->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(solid(window.currentVideoFrame(), 0), 5000);
    window.togglePlayback();
    QTRY_VERIFY(!window.engine_.isPlaying());
    const auto pausedAt = window.positionSlider_->value();
    window.rendererCombo_->setCurrentIndex(0);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QVERIFY(!window.engine_.isPlaying());
    QVERIFY(qAbs(window.positionSlider_->value() - pausedAt) < 350);
    window.togglePlayback();
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.renderMode() == VideoEngine::RenderMode::OpenGL &&
                                 window.vlcPlaybackStarted_ && window.engine_.isPlaying(),
                             8000);
    emit window.yuvWidget_->initializationFailed();
    QTRY_VERIFY_WITH_TIMEOUT(
        !window.openGlAvailable_ &&
            window.engine_.renderMode() == VideoEngine::RenderMode::NativeWindow &&
            window.engine_.isPlaying(),
        8000);
    window.previewVideoIndex(1);
    QTRY_VERIFY(solid(window.currentVideoFrame(), 2));
    QTRY_VERIFY(!window.engine_.isPlaying());
    QCOMPARE(window.selectedVideoFile(), blue);
    window.close();
  }

  void nativeCapture_data() {
    QTest::addColumn<bool>("gif");
    QTest::addColumn<int>("display");
    QTest::newRow("MP4") << false << 0;
    QTest::newRow("GIF") << true << 0;
    if (QGuiApplication::screens().size() > 1) QTest::newRow("Secondary display") << false << 1;
  }

  void nativeCapture() {
    QFETCH(bool, gif);
    QFETCH(int, display);
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    auto* screen = QGuiApplication::screens().at(display);
    QVERIFY(screen);
    const QPoint center = screen->availableGeometry().center();
    const QRect global(center - QPoint(160, 90), QSize(320, 180));
    TestCard card;
    const auto selectScreen = [screen](QWidget& widget) {
      widget.winId();
      widget.windowHandle()->setScreen(screen);
    };
    selectScreen(card);
    card.setGeometry(global.adjusted(-40, -40, 40, 40));
    card.show();
    card.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&card));
    QCOMPARE(card.windowHandle()->screen(), screen);
    QVERIFY(card.geometry().contains(global));
    WId overlay = 0, controls = 0;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Two independent synthetic windows simulate the mask and toolbar.
    TestCard mask, bar;
    mask.setAttribute(Qt::WA_TranslucentBackground);
    bar.setAttribute(Qt::WA_TranslucentBackground);
    selectScreen(mask);
    selectScreen(bar);
    mask.color = bar.color = Qt::magenta;
    mask.blueStrip = bar.blueStrip = false;
    mask.setGeometry(global.adjusted(10, 10, -10, -10));
    bar.setGeometry(QRect(center - QPoint(80, 20), QSize(160, 40)));
    mask.show();
    bar.show();
    mask.raise();
    bar.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&bar));
    overlay = mask.winId();
    controls = bar.winId();
#endif
    QTest::qWait(120);
    const auto crop = global.translated(-screen->geometry().topLeft());
    ScreenRecorderService recorder;
    QSignalSpy started(&recorder, &ScreenRecorderService::recordingStarted);
    QSignalSpy failed(&recorder, &ScreenRecorderService::recordingFailed);
    QSignalSpy finished(&recorder, &ScreenRecorderService::recordingFinished);
    ScreenRecordOptions options;
    options.format = gif ? ScreenRecordOptions::Format::Gif : ScreenRecordOptions::Format::Mp4;
    options.showCursor = false;
    const auto path = folder.filePath(gif ? "真实采集.gif" : "真实采集.mp4");
    QString error;
    QVERIFY2(recorder.requestScreenRecordingPermission(&error), qPrintable(error));
    QVERIFY(recorder.start(screen, crop, path, options, overlay, controls));
    QTRY_VERIFY_WITH_TIMEOUT(started.count() || failed.count(), 10000);
    const auto failure = [&] {
      return failed.isEmpty() ? QString() : failed.first().first().toString();
    };
    QVERIFY2(failed.isEmpty(), qPrintable(failure()));
    QTest::qWait(390);
    recorder.setPaused(true);
    card.color = Qt::blue;
    card.repaint();
    QTest::qWait(270);
    card.color = Qt::red;
    card.repaint();
    QTest::qWait(80);
    recorder.setPaused(false);
    QTest::qWait(450);
    recorder.stop();
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() || failed.count(), 10000);
    QVERIFY2(failed.isEmpty(), qPrintable(failure()));
    QCOMPARE(finished.first().first().toString(), path);
    const auto first = VideoPreviewLoader::decode(path, 0, 0, {}, &error);
    QVERIFY2(first, qPrintable(error));
    const auto last = VideoPreviewLoader::decode(path, 9000000, 0, {}, &error);
    QVERIFY2(last, qPrintable(error));
    const auto pixels = ScreenCaptureSource::physicalArea(
        crop, screen->size(), screen->size() * screen->devicePixelRatio());
    qInfo() << "Display scale" << screen->devicePixelRatio() << "pixels" << first->size
            << "last frame (us)" << last->presentationUs;
    QVERIFY(qAbs(first->size.width() - pixels.width()) <= 2);
    QVERIFY(qAbs(first->size.height() - pixels.height()) <= 2);
    const auto initial = first->toImage();
    const auto final = last->toImage();
    QVERIFY(solid(initial, 1));
    QVERIFY(solid(final, 0));
    for (const auto& frame : {initial, final}) {
      const int y = frame.height() / 4;
      QVERIFY(frame.pixelColor(frame.width() * 9 / 10, y).blue() > 180);
      QVERIFY(frame.pixelColor(frame.width() / 4, y).blue() < 75);
    }
    QVERIFY(last->presentationUs > 600000 && last->presentationUs < 1100000);
  }

  void screenshotSelection() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(screen, surface);
    drag(&overlay, {30, 50}, {45, 58});
    // The center must move the whole selection, even for a 16 x 9 icon.
    drag(&overlay, {38, 54}, {58, 74});
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 1);
    QCOMPARE(saved.first().first().value<QImage>().size(), QSize(32, 18));
    drag(&overlay, {150, 150}, {355, 295});
    auto* window = toolbar(overlay);
    QVERIFY(window && window->isVisible());
    QPushButton* arrow = nullptr;
    QPushButton* undo = nullptr;
    for (auto* button : window->findChildren<QPushButton*>()) {
      if (button->text() == "箭头") arrow = button;
      if (button->text() == "撤销") undo = button;
    }
    QVERIFY(arrow && undo);
    arrow->click();
    drag(&overlay, {170, 180}, {300, 220});
    QVERIFY(undo->isEnabled());
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 2);
    auto* save = window->findChild<QPushButton*>("captureAction");
    QVERIFY(save);
    undo->click();
    save->click();
    QCOMPARE(saved.count(), 3);
    const auto marked = saved.at(1).first().value<QImage>();
    const auto clean = saved.at(2).first().value<QImage>();
    QCOMPARE(clean.size(), QSize(412, 292));
    QVERIFY(marked != clean);
    QCOMPARE(clean, surface.copy(300, 300, 412, 292));
    QTest::keyClick(&overlay, Qt::Key_Escape);
    QVERIFY(!overlay.isVisible() && !window->isVisible());
  }

#ifdef Q_OS_WIN
  void wasapiInputs() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_WASAPI") != "both")
      QSKIP("Explicit ASTERVIEWX_TEST_WASAPI=both required to open Windows audio inputs");
    struct Result {
      QString systemError, micError;
      quint64 systemFrames = 0, micFrames = 0;
    };
    const auto report =
        std::async(std::launch::async, [] {
          winrt::init_apartment(winrt::apartment_type::multi_threaded);
          // A silent render stream gives loopback a clock even on an idle PC.
          // No endpoint settings are changed. Only aggregate frame counts leave
          // this thread, never audio samples or a recording file.
          WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
          HWAVEOUT output = nullptr;
          QByteArray silence(192000 * 3, '\0');
          WAVEHDR header{};
          header.lpData = silence.data();
          header.dwBufferLength = DWORD(silence.size());
          if (waveOutOpen(&output, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
            if (waveOutPrepareHeader(output, &header, sizeof(header)) == MMSYSERR_NOERROR)
              waveOutWrite(output, &header, sizeof(header));
          }

          Result result;
          AudioEndpoint system, microphone;
          result.systemError = system.open(AudioBlock::System);
          result.micError = microphone.open(AudioBlock::Microphone);
          QElapsedTimer clock;
          clock.start();
          while (clock.elapsed() < 2000) {
            std::vector<AudioBlock> blocks;
            if (result.systemError.isEmpty()) result.systemError = system.poll(blocks);
            if (result.micError.isEmpty()) result.micError = microphone.poll(blocks);
            QThread::msleep(5);
          }
          microphone.close();
          system.close();
          result.systemFrames = system.receivedFrames();
          result.micFrames = microphone.receivedFrames();
          if (output) {
            waveOutReset(output);
            waveOutUnprepareHeader(output, &header, sizeof(header));
            waveOutClose(output);
          }
          winrt::uninit_apartment();
          return result;
        }).get();
    qInfo() << "WASAPI sample frames" << report.systemFrames << report.micFrames;
    QVERIFY2(report.systemError.isEmpty(), qPrintable(report.systemError));
    QVERIFY2(report.micError.isEmpty(), qPrintable(report.micError));
    QVERIFY(report.systemFrames > 0);
    QVERIFY(report.micFrames > 0);
  }
#endif

#ifdef Q_OS_LINUX
  void fileActions() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_ISOLATED") != "1")
      QSKIP("Only run in an isolated X11 session with a private clipboard");
    const QDir fixtures(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto red = fixtures.absoluteFilePath("红色.mp4");
    const auto blue = fixtures.absoluteFilePath("蓝色.mp4");
    MainWindow window;
    window.show();
    window.openMediaFiles({red, blue});
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.vlcPlaybackStarted_, 8000);
    window.previewVideoIndex(1);
    QTRY_VERIFY(solid(window.currentVideoFrame(), 2));
    window.copyCurrentFile();
    QCOMPARE(QApplication::clipboard()->mimeData()->urls().first().toLocalFile(), blue);
    window.takeSnapshotToClipboard();
    QVERIFY(solid(QApplication::clipboard()->image(), 2));
    QDesktopServices::setUrlHandler("file", this, "captureUrl");
    window.openWithSystemPlayer();
    QDesktopServices::unsetUrlHandler("file");
    QCOMPARE(opened_.toLocalFile(), blue);

    const QString copy = profile_.filePath("copy.mp4");
    answerFileDialog(copy);
    window.saveCurrentFileAs();
    QFile output(copy);
    QFile source(blue);
    QVERIFY(source.open(QFile::ReadOnly) && output.open(QFile::ReadOnly));
    QCOMPARE(output.readAll(), source.readAll());
    output.close();
    source.seek(0);
    const auto original = source.readAll();
    source.close();
    answerFileDialog({});
    window.saveCurrentFileAs();
    QVERIFY(source.open(QFile::ReadOnly));
    QCOMPARE(source.readAll(), original);
    answerFileDialog(red);
    window.openFiles();
    QCOMPARE(window.selectedVideoFile(), red);
    QCOMPARE(window.playlistModel_->rowCount(), 2);

    QImage testImage(240, 150, QImage::Format_RGB32);
    testImage.fill(Qt::white);
    ScreenshotEditor editor;
    editor.reset(testImage, testImage.size());
    editor.add({ScreenshotEditor::Arrow, {5, 10}, {120, 100}, {}});
    editor.add({ScreenshotEditor::Text, {120, 20}, {}, "标注"});
    editor.add({ScreenshotEditor::Mosaic, {50, 30}, {100, 80}, {}});
    const auto shot = editor.selection(QRect(5, 7, 200, 120));
    window.handleScreenShot(shot);
    const auto png = window.imageModel_->fileAt(0);
    QVERIFY(QFileInfo::exists(png));
    const auto clipboard = QApplication::clipboard()->image();
    QCOMPARE(QImage(png).convertToFormat(shot.format()), shot);
    QCOMPARE(clipboard.convertToFormat(shot.format()), shot);
    window.close();
  }

  void commandLine() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_ISOLATED") != "1")
      QSKIP("Starts a separate player in a private X11 session");
    const QDir fixtures(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto red = fixtures.absoluteFilePath("红色.mp4");
    const auto blue = fixtures.absoluteFilePath("蓝色.mp4");
    QTemporaryDir home;
    const auto config = home.filePath("AsterViewX/AsterViewX.conf");
    QSettings settings(config, QSettings::IniFormat);
    settings.setValue("player/autoPlay", false);
    settings.setValue("player/volume", 0);
    settings.beginWriteArray("playlist/items");
    settings.setArrayIndex(0);
    settings.setValue("path", red);
    settings.setArrayIndex(1);
    settings.setValue("path", blue);
    settings.endArray();
    settings.setValue("playlist/currentIndex", 0);
    settings.sync();
    QProcessEnvironment env(QProcessEnvironment::systemEnvironment());
    env.insert("HOME", home.path());
    env.insert("XDG_CONFIG_HOME", home.path());
    QProcess player;
    player.setProcessEnvironment(env);
    player.start(QCoreApplication::applicationDirPath() + "/asterviewx", {blue});
    QVERIFY(player.waitForStarted(4000));
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000 && player.state() != QProcess::NotRunning) {
      QTest::qWait(100);
      settings.sync();
      if (settings.value("playlist/currentIndex").toInt() == 1) break;
    }
    player.terminate();
    if (!player.waitForFinished(1000)) {
      player.kill();
      player.waitForFinished(1000);
    }
    QCOMPARE(settings.value("playlist/currentIndex").toInt(), 1);
    QCOMPARE(settings.value("playlist/items/size").toInt(), 2);
  }

  void fullDisk() {
    const auto root = qEnvironmentVariable("ASTERVIEWX_TEST_TINY_FS");
    if (root.isEmpty()) QSKIP("Requires a private 64 KiB tmpfs");
    QTemporaryDir dir(QDir(root).filePath("qa-XXXXXX"));
    QVERIFY(dir.isValid());
    QImage pixels(1280, 720, QImage::Format_RGB32);
    QRandomGenerator random(42);
    for (int y = 0; y < pixels.height(); ++y) {
      auto* row = reinterpret_cast<QRgb*>(pixels.scanLine(y));
      for (int x = 0; x < pixels.width(); ++x) row[x] = 0xff000000u | random.generate();
    }
    const auto dest = dir.filePath("keep.png");
    QFile original(dest);
    QVERIFY(original.open(QIODevice::WriteOnly));
    QCOMPARE(original.write("keep"), qint64(4));
    original.close();
    QVERIFY(!MediaFiles::writeImage(pixels, dest).isEmpty());
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("keep"));
    original.close();
    for (bool gif : {false, true}) {
      const auto path = dir.filePath(gif ? "full.gif" : "full.mp4");
      ScreenRecordOptions options;
      if (gif) options.format = ScreenRecordOptions::Format::Gif;
      RecordingWriter writer;
      QVERIFY2(writer.open(path, pixels.size(), options), qPrintable(writer.error()));
      const bool ok =
          writer.append(pixels, 0) && writer.append(pixels, 120000) && writer.finish(200000);
      QVERIFY(!ok);
      QVERIFY(!writer.error().isEmpty());
      QVERIFY(!QFileInfo::exists(path));
    }
  }

  void virtualAudio() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_VIRTUAL_AUDIO") != "1")
      QSKIP("Requires a test PulseAudio server with two signal generators");
    ScreenRecordOptions options;
    options.systemAudio = options.microphone = true;
    options.showCursor = false;
    auto source = ScreenCaptureSource::create(QGuiApplication::primaryScreen(),
                                              QRect(15, 20, 140, 180), options, 0, 0);
    QString error = source->open();
    QVERIFY2(error.isEmpty(), qPrintable(error));
    int counts[2]{};
    float peak[2]{};
    QElapsedTimer timer;
    timer.start();
    // A virtual sink can queue up to two seconds before its monitor starts.
    // Require at least one full second of actual samples from both endpoints.
    while (timer.elapsed() < 5000 && (counts[0] < 48000 || counts[1] < 48000)) {
      QImage image;
      std::vector<AudioBlock> blocks;
      error = source->poll(image, blocks);
      QVERIFY2(error.isEmpty(), qPrintable(error));
      for (const auto& block : blocks) {
        counts[block.input] += int(block.stereo.size()) / 2;
        for (const auto value : block.stereo)
          peak[block.input] = std::max(peak[block.input], std::abs(value));
      }
      QTest::qWait(10);
    }
    source->close();
    qInfo() << "PulseAudio sample counts" << counts[0] << counts[1] << "peaks" << peak[0]
            << peak[1];
    for (int n : {0, 1}) {
      QVERIFY(counts[n] >= 48000);
      QVERIFY(peak[n] > 0.01);
    }
  }

  void globalScreenshotKey() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_ISOLATED") != "1" ||
        QStandardPaths::findExecutable("xdotool").isEmpty())
      QSKIP("Requires an isolated X11 desktop with xdotool");
    QSettings().setValue("screenshot/global", true);
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+J");
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    TestCard other;
    other.setGeometry(QGuiApplication::primaryScreen()->geometry());
    other.show();
    other.raise();
    other.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&other));
    QVERIFY(!window.globalScreenshot_->sequence().isEmpty());
    QVERIFY(!window.isActiveWindow());
    QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+j"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(window.screenSelectionOverlay_ != nullptr, 3500);
    auto* overlay = window.screenSelectionOverlay_;
    drag(overlay, {40, 40}, {53, 53});
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_VERIFY(window.screenSelectionOverlay_ == nullptr);
    QTRY_VERIFY(window.isVisible());
    const auto shot = QApplication::clipboard()->image();
    QVERIFY(solid(shot, 1));
    QVERIFY(shot.width() >= 13 && shot.width() <= 17);
    window.close();
  }

  void recordThroughUi_data() {
    QTest::addColumn<bool>("gif");
    QTest::newRow("MP4 hotkey stop") << false;
    QTest::newRow("GIF close while recording") << true;
  }

  void recordThroughUi() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_ISOLATED") != "1" ||
        QStandardPaths::findExecutable("xdotool").isEmpty())
      QSKIP("Only run on an isolated X11 display");
    QFETCH(bool, gif);
    QTemporaryDir storage(QStorageInfo(profile_.path()).bytesAvailable() >= 512LL * 1024 * 1024
                              ? profile_.filePath("ui-XXXXXX")
                              : "/dev/shm/asterviewx-XXXXXX");
    QVERIFY(storage.isValid());
    QSettings settings;
    settings.setValue("screenRecord/directory", storage.path());
    settings.setValue("screenRecord/fullScreen", true);
    settings.setValue("screenRecord/showCursor", false);
    settings.setValue("screenRecord/showCountdown", false);
    settings.setValue("screenRecord/hideMainWindow", true);
    settings.setValue("screenRecord/format", gif ? "gif" : "mp4");
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    QVERIFY(screen);
    TestCard card;
    card.blueStrip = false;
    card.setGeometry(screen->geometry());
    card.show();
    QVERIFY(QTest::qWaitForWindowExposed(&card));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QSignalSpy failed(&window.screenRecorder_, &ScreenRecorderService::recordingFailed);
    QSignalSpy finished(&window.screenRecorder_, &ScreenRecorderService::recordingFinished);
    QString dialogError;
    QTimer dismissErrors;
    connect(&dismissErrors, &QTimer::timeout, &window, [&] {
      if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
        dialogError = dialog->text();
        dialog->accept();
      }
    });
    dismissErrors.start(100);
    QTimer::singleShot(80, &window, [] {
      auto* dialog = qobject_cast<ScreenRecordSetupDialog*>(QApplication::activeModalWidget());
      if (!dialog) return;
      if (auto* confirm = dialog->findChild<QPushButton*>("confirm"))
        confirm->click();
      else
        dialog->reject();
    });
    QVERIFY(window.homeRecordButton_->isVisible());
    window.homeRecordButton_->click();
    QVERIFY2(window.screenSelectionOverlay_, qPrintable(dialogError));
    auto* controls = toolbar(*window.screenSelectionOverlay_);
    QVERIFY(controls && controls->isVisible());
    auto* start = controls->findChild<QPushButton*>("captureAction");
    QVERIFY(start);
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(
        window.screenRecorder_.isRecording() || failed.count() || !dialogError.isEmpty(), 8000);
    QVERIFY2(window.screenRecorder_.isRecording(), qPrintable(dialogError));
    QVERIFY(!window.isVisible());
    QVERIFY(!window.screenSelectionOverlay_->isVisible());
    QVERIFY(!controls->isVisible());
    QTest::qWait(400);
    using State = ScreenRecorderService::State;
    QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+p"}), 0);
    QTRY_COMPARE(window.screenRecorder_.state(), State::Paused);
    card.color = Qt::red;
    card.repaint();
    QTest::qWait(150);
    QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+p"}), 0);
    QTRY_COMPARE(window.screenRecorder_.state(), State::Recording);
    QTest::qWait(450);
    if (gif)
      window.close();
    else
      QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+x"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() || failed.count(), 10000);
    QVERIFY2(failed.isEmpty(), qPrintable(dialogError));
    QCOMPARE(finished.count(), 1);
    const QString path = finished.first().first().toString();
    QCOMPARE(QFileInfo(path).absolutePath(), storage.path());
    QCOMPARE(QFileInfo(path).suffix(), gif ? QStringLiteral("gif") : QStringLiteral("mp4"));
    QVERIFY(!window.screenSelectionOverlay_);
    QCOMPARE((gif ? window.imageModel_ : window.playlistModel_)->files(), QStringList{path});
    QTRY_COMPARE(window.isVisible(), !gif);
    QString error;
    auto first = VideoPreviewLoader::decode(path, 0, 0, {}, &error);
    auto last = VideoPreviewLoader::decode(path, 2000000, 0, {}, &error);
    QVERIFY2(first && last, qPrintable(error));
    // Test only the private X11 root. Its physical resolution can differ
    // from the logical size by a fractional scale factor.
    const auto pixels = screen->grabWindow(0).size();
    qInfo() << "Fullscreen pixels" << first->size << "display" << pixels;
    QCOMPARE(first->size, QSize(pixels.width() & ~1, pixels.height() & ~1));
    QVERIFY(solid(first->toImage(), 1));
    QVERIFY(solid(last->toImage(), 0));
    // The 40 px high recording toolbar would appear near this lower corner.
    const auto frame = last->toImage();
    QVERIFY(frame.pixelColor(frame.width() - 85, frame.height() - 27).green() < 80);
    if (window.isVisible()) window.close();
  }

  void x11FullscreenControls() {
    ScreenSelectionOverlay overlay;
    ScreenRecordOptions options;
    options.fullScreen = true;
    options.showCountdown = false;
    overlay.begin(options);
    auto* window = toolbar(overlay);
    QVERIFY(window && window->isVisible());
    auto* action = window->findChild<QPushButton*>("captureAction");
    QVERIFY(action);
    connect(&overlay, &ScreenSelectionOverlay::recordingRequested, &overlay, [&] {
      overlay.setStarting(true);
      overlay.setRecording(true);
    });
    action->click();
    QVERIFY(!overlay.isVisible());
    QVERIFY(!window->isVisible());
    GlobalShortcut occupied;
    QVERIFY(!occupied.setSequence(QKeySequence("Ctrl+Alt+Shift+X")));
    if (qEnvironmentVariable("ASTERVIEWX_TEST_ISOLATED") == "1" &&
        !QStandardPaths::findExecutable("xdotool").isEmpty()) {
      QSignalSpy pauses(&overlay, &ScreenSelectionOverlay::pauseRequested);
      QSignalSpy stops(&overlay, &ScreenSelectionOverlay::stopRequested);
      connect(&overlay, &ScreenSelectionOverlay::pauseRequested, &overlay,
              &ScreenSelectionOverlay::setPaused);
      for (bool paused : {true, false}) {
        QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+p"}), 0);
        QTRY_COMPARE(pauses.count(), 1);
        QCOMPARE(pauses.takeFirst().first().toBool(), paused);
        QVERIFY(!window->isVisible());
      }
      QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+x"}), 0);
      QTRY_COMPARE(stops.count(), 1);
    }
    overlay.setRecording(false);
    QVERIFY(occupied.setSequence(QKeySequence("Ctrl+Alt+Shift+X")));
  }
#endif
};

int main(int argc, char** argv) {
  configureDesktop();
  QApplication app(argc, argv);
  configureInterface();
  DesktopTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "DesktopTests.moc"
