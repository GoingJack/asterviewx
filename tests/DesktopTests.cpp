// Explicit desktop integration tests. Only run in an unlocked test session.
// Every saved region is inside the test card. Audio endpoint tests require
// separate opt-in. The Windows probe counts frames entirely in memory.
#include "TestCapture.h"
#include "app/AppStartup.h"
#include "app/MainWindow.h"
#include "app/SingleInstance.h"
#include "app/settings/AppSettingsDialog.h"
#include "capture/ScreenSelectionOverlay.h"
#include "capture/recording/RecordingWriter.h"
#include "capture/recording/ScreenRecordSetupDialog.h"
#include "capture/recording/ScreenRecorderService.h"
#include "capture/screenshot/ScreenshotPicker.h"
#include "capture/screenshot/ScreenshotToolbar.h"
#include "capture/source/ScreenCaptureSource.h"
#include "clipboard/ClipboardDialog.h"
#include "clipboard/ClipboardHistory.h"
#include "media/ImageExport.h"
#include "media/VideoPreviewLoader.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/player/VideoStill.h"
#include "media/player/YuvOpenGLWidget.h"
#include "media/viewer/ImageViewerWindow.h"
#include "media/viewer/PinnedScreenshot.h"
#include "platform/GlobalShortcut.h"
#include "ui/menu/AppMenu.h"
#ifdef ASTER_FILE_SEARCH
#include "filesearch/FileSearchDialog.h"
#include <QTableView>
#endif
#ifdef ASTER_SPEECH
#include "speech/SpeechDialog.h"
#endif

#include <QApplication>
#include <QBackingStore>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileOpenEvent>
#include <QGraphicsView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QScopedPointer>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSystemTrayIcon>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QWheelEvent>
#include <QWidget>
#include <QWindow>

#ifdef Q_OS_MACOS
#include <CoreGraphics/CGWindow.h>
void dragOnMac(WId windowId, QPoint start, QPoint end);
qreal macTestScale(QScreen* screen);
bool screenshotCoversDock(WId id);
bool screenshotPanelMatchesDisplay(WId id, int topInset);
bool macWindowHasKeyboardFocus(WId id);
qint64 frontmostProcessId();
void disableTestWindowAnimation(WId id);
#endif
#ifdef Q_OS_WIN
#include "capture/source/AudioEndpoint_win.h"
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

// Only the inside of this synthetic page is selected. No clipboard access or
// disk screenshots are necessary to exercise the actual desktop frame source.
class ScrollCard final : public QWidget {
 public:
  ScrollCard() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_OpaquePaintEvent);
  }
  QImage page;
  int offset = 0;
  int step = 101;

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.scale(1 / devicePixelRatioF(), 1 / devicePixelRatioF());
    painter.drawImage(0, -offset, page);
  }

  void wheelEvent(QWheelEvent* event) override {
    offset = qBound(0, offset + (event->angleDelta().y() < 0 ? step : -step), step * 5);
    update();
    event->accept();
  }
};

bool solid(QColor color, int channel) {
  const int components[]{color.red(), color.green(), color.blue()};
  for (int i = 0; i < 3; ++i)
    if (channel == i ? components[i] < 180 : components[i] > 75) return false;
  return true;
}

bool solid(const QImage& image, int channel) {
  return !image.isNull() && solid(image.pixelColor(image.width() / 2, image.height() / 2), channel);
}

QWidget* toolbar(const ScreenSelectionOverlay& overlay) {
  if (auto* embedded = overlay.findChild<QWidget*>("screenshotToolbar", Qt::FindDirectChildrenOnly);
      embedded && embedded->isVisible()) return embedded;
  for (auto* widget : QApplication::topLevelWidgets())
    if (widget->internalWinId() == overlay.toolbarId()) return widget;
  return nullptr;
}

void drag(QWidget* widget, QPoint from, QPoint to) {
  QTest::mousePress(widget, Qt::LeftButton, Qt::NoModifier, from);
  QTest::mouseRelease(widget, Qt::LeftButton, Qt::NoModifier, to);
}

#ifdef Q_OS_MACOS
QRect screenshotTestArea(const QVector<QRect>& screens, bool& rising) {
  if (screens.size() == 2) {
    const auto a = screens.first();
    const auto b = screens.last();
    const auto edge = a.adjusted(-1, -1, 1, 1).intersected(b);
    if (edge.isEmpty() || a.intersects(b)) return {};
    // Span empty corners at short seams and sample below the menu bar.
    const auto size = qMax(edge.width(), edge.height()) < 320
        ? QSize(424, 464) : QSize(192, edge.width() > edge.height() ? 256 : 144);
    const QRect area(edge.center() - QPoint(size.width() / 2, size.height() / 2), size);
    const auto spans = [&](QPoint p, QPoint q) {
      return (a.contains(p) && b.contains(q)) || (a.contains(q) && b.contains(p));
    };
    rising = !spans(area.topLeft(), area.bottomRight());
    if (rising && !spans(area.bottomLeft(), area.topRight())) return {};
    return area;
  }

  // A staggered row, a column and a T arrangement have different usable
  // diagonals. Find a drag with space for a color sample on every screen.
  QVector<QPoint> points;
  for (const auto& screen : screens) {
    const auto r = screen.adjusted(168, 168, -168, -168);
    points << r.topLeft() << r.topRight() << r.bottomLeft() << r.bottomRight();
  }
  QRect best;
  for (auto from : points) {
    for (auto to : points) {
      if (from.x() >= to.x()) continue;
      const auto area = ScreenshotEditor::dragRect(from, to);
      if (!best.isEmpty() && qint64(area.width()) * area.height() >= qint64(best.width()) * best.height())
        continue;
      bool fits = true;
      for (const auto& screen : screens) {
        const auto part = area.intersected(screen);
        if (part.width() < 144 || part.height() < 144) fits = false;
      }
      if (fits) {
        rising = from.y() > to.y();
        best = area;
      }
    }
  }
  return best;
}
#endif
}  // namespace

class DesktopTests final : public QObject {
  Q_OBJECT
  QTemporaryDir profile_;
  int caseId_ = 0;
#ifdef Q_OS_LINUX
  QUrl opened_;
  Q_INVOKABLE void captureUrl(const QUrl& url) { opened_ = url; }
#endif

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
    settings.setValue("ocr/engine", qEnvironmentVariable("ASTERVIEWX_TEST_OCR_ENGINE", "auto"));
    const auto media = profile_.filePath(QString("media-%1").arg(++caseId_));
    settings.setValue("paths/pictures", media);
    settings.setValue("paths/movies", media);
    settings.setValue("player/autoPlay", false);
    settings.setValue("player/volume", 0);
  }

  void commonWindowFrame() {
    MainWindow player;
    player.show();
    QVERIFY(QTest::qWaitForWindowExposed(&player));
    auto* bar = player.titleBar();
    QVERIFY(bar);
#ifndef Q_OS_MACOS
    auto* referenceClose = bar->findChild<QPushButton*>("closeWindowButton");
    QVERIFY(referenceClose && referenceClose->isVisible());
    player.showFullScreen();
    QTRY_VERIFY(bar->isHidden());
    player.showNormal();
    QTRY_VERIFY(bar->isVisible());
    QTest::mouseDClick(bar, Qt::LeftButton);
    QTRY_VERIFY(player.isMaximized());
    QTest::mouseDClick(bar, Qt::LeftButton);
    QTRY_VERIFY(!player.isMaximized());
#endif
    ClipboardDialog history(player.history_);
    ClipboardDialog popup(player.history_, true);
    QVERIFY(!popup.titleBar());
    QCOMPARE(popup.windowType(), Qt::Tool);
    AppSettingsDialog settings(player.settings_, true, &player);
    ScreenRecordSetupDialog recording(&player);
    QList<CommonDialog*> dialogs{&history, &settings, &recording};
#ifdef ASTER_FILE_SEARCH
    FileSearchDialog search(profile_.filePath("frame-index"));
    dialogs.append(&search);  // show() alone never starts disk indexing.
#endif
#ifdef ASTER_SPEECH
    SpeechDialog speech({}, &player);
    dialogs.append(&speech);
#endif
    for (auto* dialog : dialogs) {
      const bool fixed = dialog == &settings || dialog == &recording;
      dialog->show();
      QVERIFY(QTest::qWaitForWindowExposed(dialog));
      auto* title = dialog->titleBar();
      QVERIFY(title);
      QCOMPARE(dialog->minimumSize() == dialog->maximumSize(), fixed);
      QCOMPARE(title->isVisible(), bar->isVisible());
#ifdef Q_OS_MACOS
      QVERIFY(title->isHidden());
      QVERIFY(!dialog->windowFlags().testFlag(Qt::FramelessWindowHint));
      dialog->close();
#else
      QVERIFY2(dialog->windowFlags().testFlag(Qt::FramelessWindowHint),
               qPrintable(dialog->objectName()));
      QCOMPARE(title->height(), bar->height());
      QCOMPARE(title->width(), dialog->width());
      const auto* label = title->findChild<QLabel*>("commonTitleLabel");
      const auto* reference = bar->findChild<QLabel*>("commonTitleLabel");
      QVERIFY(label && reference);
      QCOMPARE(label->font().pixelSize(), reference->font().pixelSize());
      QCOMPARE(label->text(), dialog->windowTitle());
      auto* close = title->findChild<QPushButton*>("closeWindowButton");
      QVERIFY(close && !close->autoDefault() && !close->isDefault());
      QCOMPARE(close->size(), referenceClose->size());
      auto controls = title->findChildren<QPushButton*>("windowButton");
      QCOMPARE(controls.size(), fixed ? 0 : 2);
      for (auto* button : controls) {
        QCOMPARE(button->focusPolicy(), Qt::NoFocus);
        QVERIFY(!button->autoDefault() && !button->isDefault());
      }
#ifdef Q_OS_WIN
      if (QGuiApplication::platformName() == "windows") {
        auto hwnd = reinterpret_cast<HWND>(dialog->winId());
        const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        QCOMPARE(bool(style & WS_THICKFRAME), !fixed);
        QCOMPARE(bool(style & WS_MAXIMIZEBOX), !fixed);
        QCOMPARE(bool(style & WS_MINIMIZEBOX), !fixed);
        POINT point{1, 1};
        QVERIFY(ClientToScreen(hwnd, &point));
        const auto hit = SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y));
        QCOMPARE(int(hit), fixed ? HTCLIENT : HTTOPLEFT);
      }
#endif
      const auto normalSize = dialog->size();
      QTest::mouseDClick(title, Qt::LeftButton);
      QTRY_COMPARE(dialog->isMaximized(), !fixed);
      if (!fixed) {
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows") {
          const auto hwnd = reinterpret_cast<HWND>(dialog->winId());
          MONITORINFO info{sizeof(MONITORINFO)};
          QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info));
          RECT client{};
          POINT origin{};
          QVERIFY(GetClientRect(hwnd, &client) && ClientToScreen(hwnd, &origin));
          OffsetRect(&client, origin.x, origin.y);
          QVERIFY(EqualRect(&client, &info.rcWork));
          // Qt can recreate an HWND on close. A reusable dialog must keep
          // both the full work area and its previous restore dimensions.
          const auto maximizedSize = dialog->size();
          dialog->close();
          QVERIFY(!dialog->isVisible());
          dialog->showAndActivate();
          QVERIFY(QTest::qWaitForWindowExposed(dialog));
          QTRY_VERIFY(dialog->isMaximized());
          QTRY_COMPARE(dialog->size(), maximizedSize);
        }
#endif
        auto* maximize = controls.last();
        QCOMPARE(maximize->accessibleName(), CommonWindow::tr("Restore"));
        maximize->click();
        QTRY_VERIFY(!dialog->isMaximized());
        QTRY_COMPARE(dialog->size(), normalSize);
        QCOMPARE(maximize->accessibleName(), CommonWindow::tr("Maximize"));
      }
      QSignalSpy rejected(dialog, &QDialog::rejected);
      close->click();
      QCOMPARE(rejected.count(), 1);
#endif
      QVERIFY(!dialog->isVisible());
      QVERIFY(player.isVisible() && !player.isMaximized());
    }
  }

#ifdef ASTER_FILE_SEARCH
  void fileSearchIntegration() {
    QSettings().setValue("fileSearch/persist", false);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    QImage picture(40, 40, QImage::Format_RGB32);
    picture.fill(Qt::cyan);
    const auto path = files.filePath("Ocean 海岸.png");
    QVERIFY(picture.save(path));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(!window.fileSearch_);
    const auto* action = window.findChild<QAction*>("openFileSearch");
    QVERIFY(action);
    QCOMPARE(action->shortcut(), QKeySequence("Ctrl+Shift+F"));
    auto* button = window.findChild<QPushButton*>("welcomeFileSearch");
    QVERIFY(button && button->isVisible());
    // Set a private scope before opening the window. Tests never index the desktop.
    auto* search = window.fileSearchDialog();
    search->setFolder(files.path());
    button->click();
    QTRY_VERIFY(search->isVisible());
    auto* input = search->findChild<QLineEdit*>("fileQuery");
    auto* table = search->findChild<QTableView*>("fileResults");
    QVERIFY(table && input);
    QTRY_COMPARE(table->model()->rowCount(), 1);
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty())
      QVERIFY(search->grab().save(QDir(screenshots).filePath("file-search.png")));
#ifndef Q_OS_MACOS
    const auto controls = search->titleBar()->findChildren<QPushButton*>("windowButton");
    QCOMPARE(controls.size(), 2);
    search->resize(search->minimumSize());
    QTRY_COMPARE(search->size(), search->minimumSize());
    controls.last()->click();
    QTRY_VERIFY(search->isMaximized());
    controls.first()->click();
    QTRY_VERIFY(search->isMinimized());
    search->setWindowState(search->windowState() & ~Qt::WindowMinimized);
    QTRY_VERIFY(!search->isMinimized());
    QTRY_VERIFY(search->isMaximized());
    controls.last()->click();
    QTRY_VERIFY(!search->isMaximized());
    QTRY_COMPARE(search->size(), search->minimumSize());
    input->setText("no-such-file");
    QTRY_COMPARE(table->model()->rowCount(), 0);
    input->clear();
    QTRY_COMPARE(table->model()->rowCount(), 1);
    QTRY_COMPARE(table->model()->index(0, 0).data().toString(), QFileInfo(path).fileName());
#endif
    QTest::keyClick(input, Qt::Key_Escape);
    QTRY_VERIFY(!search->isVisible());
    window.activateWindow();
    QTRY_VERIFY(window.isActiveWindow());
    // Windows can mark the widget active before Qt delivers the native
    // focus change. Window shortcuts still belong to the previous window.
    QTRY_COMPARE(QGuiApplication::focusWindow(), window.windowHandle());
    QSignalSpy triggered(action, &QAction::triggered);
    QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE(triggered.count(), 1);
    QTRY_VERIFY(search->isVisible());
    QTest::keyClick(input, Qt::Key_Return);
    QTRY_VERIFY(!search->isVisible());
    QTRY_COMPARE(window.imageModel_->rowCount(), 1);
    QCOMPARE(window.imageModel_->fileAt(0), QFileInfo(path).canonicalFilePath());
  }
#endif

  void minimumWindowSize() {
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    for (const bool expanded : {false, true, false}) {
      if (window.playlistPanel_->isVisible() != expanded) window.togglePlaylistPanel();
      const int expected = 640 + (expanded ? window.playlistPanel_->minimumWidth() + 1 : 0);
      QCOMPARE(window.minimumWidth(), expected);
      QVERIFY(window.minimumHeight() >= 440);
#ifdef Q_OS_WIN
      // QWidget::resize alone cannot catch a native resize bypassing Qt.
      const auto hwnd = reinterpret_cast<HWND>(window.winId());
      MINMAXINFO limits{};
      SendMessageW(hwnd, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits));
      RECT outer{}, client{};
      QVERIFY(GetWindowRect(hwnd, &outer) && GetClientRect(hwnd, &client));
      const auto scale = window.devicePixelRatioF();
      QCOMPARE(limits.ptMinTrackSize.x - (outer.right - outer.left - client.right),
               static_cast<LONG>(qRound(expected * scale)));
      QCOMPARE(limits.ptMinTrackSize.y - (outer.bottom - outer.top - client.bottom),
               static_cast<LONG>(qRound(window.minimumHeight() * scale)));
      QVERIFY(SetWindowPos(hwnd, nullptr, 0, 0, 120, 80,
                           SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
      QVERIFY(GetClientRect(hwnd, &client));
      QVERIFY(client.right >= qRound(expected * scale));
      QVERIFY(client.bottom >= qRound(window.minimumHeight() * scale));
      const auto hit = [&](LONG x, LONG y) {
        POINT p{x, y};
        ClientToScreen(hwnd, &p);
        return static_cast<int>(SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)));
      };
      QCOMPARE(hit(1, 1), HTTOPLEFT);
      QCOMPARE(hit(client.right / 2, 1), HTTOP);
      QCOMPARE(hit(client.right - 2, 1), HTTOPRIGHT);
      QCOMPARE(hit(1, client.bottom / 2), HTLEFT);
      QCOMPARE(hit(client.right - 2, client.bottom / 2), HTRIGHT);
      QCOMPARE(hit(1, client.bottom - 2), HTBOTTOMLEFT);
      QCOMPARE(hit(client.right / 2, client.bottom - 2), HTBOTTOM);
      QCOMPARE(hit(client.right - 2, client.bottom - 2), HTBOTTOMRIGHT);
#else
      window.resize(120, 80);
      QTRY_COMPARE(window.size(), window.minimumSize());
#endif
      QTRY_VERIFY(window.videoStack_->width() >= 640);
    }
    window.close();
  }

  void singleInstance() {
    const auto scope = profile_.path();
    SingleInstance instance(scope);
    QCOMPARE(instance.start({}), SingleInstance::Result::Primary);
    MainWindow window;
    connect(&instance, &SingleInstance::launchRequested, &window, &MainWindow::handleLaunchRequest);
    QSignalSpy deliveries(&instance, &SingleInstance::launchRequested);
    const auto path = profile_.filePath("预览 空格.png");
    QVERIFY(QFile::copy(":/player-icons/app-mark.png", path));
    window.showMinimized();
    QTRY_VERIFY(window.isMinimized());
    QProcess launcher;
    launcher.start(QCoreApplication::applicationFilePath(), {"--instance-launch", scope});
    QTRY_COMPARE(launcher.state(), QProcess::NotRunning);
    QCOMPARE(launcher.exitStatus(), QProcess::NormalExit);
    QCOMPARE(launcher.exitCode(), 0);
    QCOMPARE(deliveries.size(), 1);
    QVERIFY(window.isVisible() && !window.isMinimized());

    if (QSystemTrayIcon::isSystemTrayAvailable()) {
      window.enableSystemTray();
      QVERIFY(!window.close());
    } else {
      window.hide();
    }
    QVERIFY(!window.isVisible());
    launcher.start(QCoreApplication::applicationFilePath(), {"--instance-launch", scope, path});
    QTRY_COMPARE(launcher.state(), QProcess::NotRunning);
    QCOMPARE(launcher.exitStatus(), QProcess::NormalExit);
    QCOMPARE(launcher.exitCode(), 0);
    QCOMPARE(deliveries.size(), 2);
    QVERIFY(window.isVisible());
    QCOMPARE(window.imageViewer_->currentFile(), path);
    QProcess burst[4];
    for (auto& process : burst)
      process.start(QCoreApplication::applicationFilePath(), {"--instance-launch", scope});
    for (auto& process : burst) {
      QTRY_COMPARE(process.state(), QProcess::NotRunning);
      QCOMPARE(process.exitStatus(), QProcess::NormalExit);
      QCOMPARE(process.exitCode(), 0);
    }
    QCOMPARE(deliveries.size(), 6);
    QCOMPARE(window.imageViewer_->currentFile(), path);
    const auto opened = profile_.filePath("打开文稿.png");
    QVERIFY(QFile::copy(path, opened));
    window.hide();
    QFileOpenEvent event(opened);
    QVERIFY(QCoreApplication::sendEvent(qApp, &event));
    QVERIFY(window.isVisible());
    QCOMPARE(window.imageViewer_->currentFile(), opened);
    window.quitting_ = true;
    window.close();
  }

  void concurrentLaunch() {
    // Race the very first start, when a launcher can see a lock before
    // the winning process has bound its endpoint.
    QTemporaryDir scope;
    QVERIFY(scope.isValid());
    QProcess candidates[4];
    for (auto& process : candidates) {
      process.start(QCoreApplication::applicationFilePath(), {"--instance-candidate", scope.path()});
    }
    auto runningCount = [&] {
      int count = 0;
      for (auto& process : candidates)
        if (process.state() != QProcess::NotRunning) ++count;
      return count;
    };
    QTRY_COMPARE_WITH_TIMEOUT(runningCount(), 1, 8000);
    QProcess* owner = nullptr;
    for (auto& process : candidates) {
      if (process.state() != QProcess::NotRunning) {
        owner = &process;
      } else {
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);
      }
    }
    QVERIFY(owner);
    // This isolated helper has no media or settings. Simulate a crash
    // so that Qt must recover the lock without a normal destructor.
    owner->kill();
    QVERIFY(owner->waitForFinished(3000));
    SingleInstance recovered(scope.path());
    QCOMPARE(recovered.start({}), SingleInstance::Result::Primary);
  }

  void independentImages() {
    const auto file = profile_.filePath("可重复预览.png");
    QImage pixels(320, 180, QImage::Format_RGB32);
    pixels.fill(QColor("#3561b2"));
    QVERIFY(pixels.save(file));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(!window.openPreviewAction_->isEnabled());
    window.openMediaFiles({file});
    QVERIFY(window.openPreviewAction_->isEnabled());
    QCOMPARE(window.openPreviewAction_->shortcut(), QKeySequence(QKeySequence::New));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keySequence(&window, QKeySequence::New);
    QCOMPARE(window.previews_.size(), 1);
    QPointer<CommonWindow> first = *window.previews_.begin();
    QVERIFY(first->isVisible() && !first->parentWidget());
    auto* image = first->findChild<ImageViewerWindow*>();
    QVERIFY(image);
    QCOMPARE(image->currentFile(), file);
    QVERIFY(!first->findChild<PlaylistPanel*>());
    image->rotateRight();
    QCOMPARE(image->renderedImage().size(), pixels.size().transposed());
    QCOMPARE(window.imageViewer_->renderedImage().size(), pixels.size());
    auto* another = first->findChild<QAction*>("openInNewWindow");
    QVERIFY(another);
    another->trigger();
    QCOMPARE(window.previews_.size(), 2);
    window.hide();
    for (auto* preview : window.previews_) QVERIFY(preview->isVisible());
    first->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(first));
    QTest::keySequence(first, QKeySequence::Close);
    QTRY_VERIFY(!first);
    QCOMPARE(window.previews_.size(), 1);
    QPointer<CommonWindow> second = *window.previews_.begin();
    QCOMPARE(second->findChild<ImageViewerWindow*>()->renderedImage().size(), pixels.size());
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty()) {
      QTest::qWait(100);
      QVERIFY(second->grab().save(QDir(screenshots).filePath("independent-image.png")));
    }
    window.show();
    for (int i = 0; i < 9; ++i) window.openPreviewAction_->trigger();
    QCOMPARE(window.previews_.size(), 10);
    window.close();
    QTRY_VERIFY(window.previews_.isEmpty());
    QVERIFY(!second);
  }

  void ocrKeyboard() {
    const auto first = profile_.filePath("OCR-first.png");
    const auto second = profile_.filePath("OCR-second.png");
    QImage card(640, 180, QImage::Format_RGB32);
    card.fill(Qt::white);
    QPainter painter(&card);
    QFont font("Arial");
    font.setPixelSize(48);
    painter.setFont(font);
    painter.drawText(60, 100, "82937465");
    painter.end();
    QVERIFY(card.save(first));
    QVERIFY(card.save(second));
    MainWindow window;
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    window.openMediaFiles({first, second});
    auto* viewer = window.imageViewer_;
    auto* view = viewer->findChild<QGraphicsView*>();
    auto* pick = viewer->findChild<QPushButton*>("ocrPick");
    auto* text = viewer->findChild<QPlainTextEdit*>("ocrText");
    QVERIFY(view && pick && text);
    QTest::keyClick(view, Qt::Key_T, Qt::ControlModifier);
    QVERIFY(pick->isVisible());
    pick->setFocus();
    QTest::keyClick(pick, Qt::Key_Space);
    QVERIFY(pick->isChecked());
    QTest::keyClick(pick, Qt::Key_Escape);
    QVERIFY(!pick->isChecked() && pick->isVisible());
    view->setFocus();
    QTest::keyClick(view, Qt::Key_Right);
    QCOMPARE(viewer->currentFile(), second);
    QTest::keyClick(view, Qt::Key_Left);
    QCOMPARE(viewer->currentFile(), first);
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR")) {
      QTRY_COMPARE_WITH_TIMEOUT(text->toPlainText(), QString("82937465"), 15000);
      text->setFocus();
      text->moveCursor(QTextCursor::Start);
      QTest::keyClick(text, Qt::Key_Right, Qt::ShiftModifier);
      QCOMPARE(text->textCursor().selectedText(), QString("8"));
      QCOMPARE(viewer->currentFile(), first);
    }
    window.close();
  }

#ifdef Q_OS_WIN
  void ocrEngineChange() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR") ||
        !QFileInfo::exists(QCoreApplication::applicationDirPath() + "/ocr/tesseract.exe"))
      QSKIP("Run with the bundled engine and ASTERVIEWX_TEST_OCR=1");
    QSettings().setValue("ocr/engine", "windows");
    const auto path = profile_.filePath("OCR-engines.png");
    QImage card(640, 320, QImage::Format_RGB32);
    card.fill(Qt::white);
    QPainter painter(&card);
    QFont font("Arial");
    font.setPixelSize(48);
    painter.setFont(font);
    painter.drawText(60, 100, "82937465");
    painter.drawText(60, 240, "246810");
    painter.end();
    QVERIFY(card.save(path));

    MainWindow window;
    window.show();
    window.openMediaFiles({path});
    auto* primary = window.imageViewer_;
    primary->extractText();
    auto* view = primary->findChild<QGraphicsView*>();
    auto* pick = primary->findChild<QPushButton*>("ocrPick");
    QVERIFY(view && pick && pick->isVisible());
    pick->click();
    QTest::mousePress(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(30, 30));
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(400, 145));
    QVERIFY(!pick->isChecked());
    window.openSnapshot(card, "OCR");
    QCOMPARE(window.previews_.size(), 1);
    auto* preview = (*window.previews_.begin())->findChild<ImageViewerWindow*>();
    QVERIFY(preview);
    QTimer::singleShot(0, &window, [] {
      auto* dialog = qobject_cast<AppSettingsDialog*>(QApplication::activeModalWidget());
      if (!dialog) return;
      QTimer::singleShot(3000, dialog, &QDialog::reject);
      auto* combo = dialog->findChild<QComboBox*>("ocrEngine");
      if (!combo) return dialog->reject();
      combo->setCurrentIndex(combo->findData(int(Ocr::Engine::Tesseract)));
      dialog->findChild<QPushButton*>("confirm")->click();
    });
    window.openAppSettings();
    QCOMPARE(AppSettings::savedOcrEngine(), Ocr::Engine::Tesseract);
    for (auto* viewer : {primary, preview}) {
      auto* label = viewer->findChild<QLabel*>("ocrEngineLabel");
      auto* text = viewer->findChild<QPlainTextEdit*>("ocrText");
      QVERIFY(label && text);
      QTRY_COMPARE_WITH_TIMEOUT(label->text(), QString("Tesseract"), 15000);
      QVERIFY(text->toPlainText().contains("82937465"));
      QCOMPARE(text->toPlainText().contains("246810"), viewer == preview);
    }
    window.close();
  }
#endif

  void previewMenus() {
    const auto first = profile_.filePath("主窗口.png");
    const auto second = profile_.filePath("独立窗口.png");
    QVERIFY(QFile::copy(":/player-icons/app-mark.png", first));
    QVERIFY(QFile::copy(":/player-icons/app-mark.png", second));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openMediaFiles({first, second});
    window.togglePlaylistPanel();
    auto* panel = window.playlistPanel_;
    auto* list = panel->view();
    auto* tree = panel->findChild<QTreeView*>();
    QVERIFY(list && tree);
    const auto chooseNewWindow = [&](QAbstractItemView* view, const QModelIndex& item,
                                     bool extractText = false) {
      const auto rect = view->visualRect(item);
      QVERIFY(!rect.isEmpty());
      QTimer::singleShot(0, view, [extractText] {
        auto* menu = qobject_cast<AppMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        for (auto* action : menu->actions()) {
          const auto name = extractText ? PlaylistPanel::tr("Extract text (OCR)")
                                        : PlaylistPanel::tr("Open in new window");
          if (action->text() != name) continue;
          menu->setActiveAction(action);
          QTest::keyClick(menu, Qt::Key_Return);
          return;
        }
        menu->close();
      });
      emit view->customContextMenuRequested(rect.center());
    };
    QTRY_VERIFY(list->isVisible());
    chooseNewWindow(list, list->model()->index(1, 0));
    QCOMPARE(window.previews_.size(), 1);
    chooseNewWindow(list, list->model()->index(1, 0), true);
    QCOMPARE(window.previews_.size(), 2);
    for (auto* button : panel->findChildren<QPushButton*>("browseTab"))
      if (button->text() == PlaylistPanel::tr("Folders")) button->click();
    QTRY_VERIFY(tree->isVisible());
    tree->expandAll();
    const auto folder = tree->model()->index(0, 0);
    chooseNewWindow(tree, tree->model()->index(1, 0, folder));
    chooseNewWindow(tree, tree->model()->index(1, 0, folder), true);
    QCOMPARE(window.previews_.size(), 4);
    int extracting = 0;
    for (auto* preview : window.previews_) {
      QCOMPARE(preview->findChild<ImageViewerWindow*>()->currentFile(), second);
      if (preview->findChild<QAction*>("extractText")->isChecked()) ++extracting;
    }
    QCOMPARE(extracting, 2);
    QCOMPARE(window.imageViewer_->currentFile(), first);
    window.close();
  }

  void extractVideoFrame() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const QDir fixtures(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    MainWindow window;
    window.openMediaFiles({fixtures.absoluteFilePath("红色.mp4")});
    QTRY_VERIFY(window.canCaptureVideoFrame());
    const auto frame = window.currentVideoFrame();
    AppMenu menu(&window);
    window.populateVideoMenu(menu);
    for (auto* submenu : menu.findChildren<AppMenu*>())
      for (auto* action : submenu->actions())
        if (action->text() == MainWindow::tr("Extract text from frame")) action->trigger();
    QCOMPARE(window.previews_.size(), 1);
    auto* viewer = (*window.previews_.cbegin())->findChild<ImageViewerWindow*>();
    QVERIFY(viewer && viewer->currentFile().isEmpty());
    QCOMPARE(viewer->renderedImage().convertToFormat(frame.format()), frame);
    QVERIFY(viewer->findChild<QAction*>("extractText")->isChecked());
    QCOMPARE(window.imageModel_->rowCount(), 0);
  }

  void independentVideos() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const QDir fixtures(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto red = fixtures.absoluteFilePath("红色.mp4");
    const auto blue = fixtures.absoluteFilePath("蓝色.mp4");
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openMediaFiles({red, blue});
    QTRY_VERIFY(window.canCaptureVideoFrame() && window.positionSlider_->maximum() > 9000);
    window.showPausedVideoFrameAt(5000);
    QTRY_VERIFY(window.canCaptureVideoFrame());
    window.saveSettings();
    AppMenu menu(&window);
    window.populateVideoMenu(menu);
    QVERIFY(menu.actions().contains(window.openPreviewAction_));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keySequence(&window, QKeySequence::New);
    QCOMPARE(window.previews_.size(), 1);
    QPointer<MainWindow> first = qobject_cast<MainWindow*>(*window.previews_.begin());
    QVERIFY(first && first->isVisible() && !first->parentWidget());
    QVERIFY(!first->tray_ && !first->settings_ && !first->playlistPanel_);
    QCOMPARE(first->controls_->findChildren<QPushButton*>().size(), 2);
    QCOMPARE(first->selectedVideoFile(), red);
    QVERIFY(first->windowTitle() != window.windowTitle());
    QTRY_VERIFY(first->canCaptureVideoFrame() && first->positionSlider_->maximum() > 9000);
    QVERIFY(qAbs(first->positionSlider_->value() - 5000) < 100);
    QVERIFY(!first->engine_.isPlaying());
    QTest::keyClick(first.data(), Qt::Key_Right);
    QTest::keyClick(first.data(), Qt::Key_Up);
    QCOMPARE(first->positionSlider_->value(), 10000);
    QCOMPARE(first->engine_.volume(), 5);
    QCOMPARE(window.positionSlider_->value(), 5000);
    QCOMPARE(window.engine_.volume(), 0);
    QTest::keyClick(first.data(), Qt::Key_Left);
    QTest::keyClick(first.data(), Qt::Key_Down);
    QTRY_VERIFY(first->canCaptureVideoFrame());
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty()) {
      first->resize(first->minimumSize());
      first->showControlsTemporarily();
      QTest::qWait(220);
      QVERIFY(first->grab().save(QDir(screenshots).filePath("independent-video.png")));
    }
    first->togglePlayback();
    QTRY_VERIFY(first->engine_.isPlaying() && first->engine_.time() > 5100);
    first->openPreviewAction_->trigger();
    QCOMPARE(window.previews_.size(), 2);
    QPointer<MainWindow> second;
    for (auto* preview : window.previews_) {
      if (preview != first) second = qobject_cast<MainWindow*>(preview);
    }
    QVERIFY(second);
    QTRY_VERIFY(second->canCaptureVideoFrame());
    QVERIFY(first->engine_.isPlaying());
    QVERIFY(!second->engine_.isPlaying());
    second->togglePlayback();
    QTRY_VERIFY(second->engine_.isPlaying() && first->engine_.isPlaying());
    QVERIFY(!window.engine_.isPlaying());
    QCOMPARE(window.positionSlider_->value(), 5000);
    first->close();
    QTRY_VERIFY(!first);
    QVERIFY(second->engine_.isPlaying());
    second->togglePlayback();
    QTRY_VERIFY(!second->engine_.isPlaying());
    second->volumeSlider_->setValue(18);
    QCOMPARE(window.volumeSlider_->value(), 0);
    second->saveSettings();
    QCOMPARE(QSettings().value("playlist/items/size").toInt(), 2);
    QCOMPARE(QSettings().value("player/volume").toInt(), 0);
    emit window.playlistPanel_->openInNewWindowRequested(blue);
    QCOMPARE(window.previews_.size(), 2);
    QCOMPARE(window.selectedVideoFile(), red);
    for (auto* preview : window.previews_) {
      if (preview == second) continue;
      auto* other = qobject_cast<MainWindow*>(preview);
      QVERIFY(other);
      QCOMPARE(other->selectedVideoFile(), blue);
      QTRY_VERIFY(other->canCaptureVideoFrame());
    }
    window.close();
    QTRY_VERIFY(window.previews_.isEmpty());
    QVERIFY(!second);
  }

  void libraryLayout() {
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    const QString name = QStringLiteral(
        "AsterViewX - 桌面应用图标设计稿（深色背景）- 高清预览与多平台图标资源 - "
        "Windows、macOS 与 Linux 桌面环境 - 设计评审归档-01.png");
    const auto path = profile_.filePath(name);
    QVERIFY(QFile::copy(":/player-icons/app-mark.png", path));
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter({40, 60}, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    window.dragEnterEvent(&enter);
    QVERIFY(enter.isAccepted());
    QVERIFY(window.emptyMediaWidget_->property("dragActive").toBool());
    if (!screenshots.isEmpty())
      QVERIFY(window.grab().save(QDir(screenshots).filePath("drag.png")));
    QDragLeaveEvent leave;
    window.dragLeaveEvent(&leave);
    QVERIFY(!window.emptyMediaWidget_->property("dragActive").toBool());
    window.togglePlaylistPanel();
    window.resize(window.minimumSize());
    auto* panel = window.playlistPanel_;
    auto* empty = panel->findChild<QLabel*>("emptyLibrary");
    auto* search = panel->findChild<QLineEdit*>("mediaSearch");
    QVERIFY(empty && search);
    QTRY_VERIFY(empty->isVisible());
    window.dragEnterEvent(&enter);
    QDropEvent drop({40, 60}, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    window.dropEvent(&drop);
    QVERIFY(drop.isAccepted());
    QVERIFY(!window.emptyMediaWidget_->property("dragActive").toBool());
    window.imageModel_->setFavorite(0, true);
    QTRY_VERIFY(panel->view()->isVisible());
    QVERIFY(!empty->isVisible());
    auto* title = window.findChild<QLabel*>("commonTitleLabel");
    auto* nameLabel = window.imageViewer_->findChild<QLabel*>("imageName");
    auto* details = window.imageViewer_->findChild<QLabel*>("imageDetails");
    QVERIFY(title && nameLabel && details);
#ifndef Q_OS_MACOS
    QTRY_COMPARE(title->text(), title->fontMetrics().elidedText(
                                   window.windowTitle(), Qt::ElideMiddle, title->width()));
#endif
    QTRY_VERIFY(nameLabel->text().contains(QChar(0x2026)));
    QVERIFY(nameLabel->text().endsWith("-01.png"));
    QCOMPARE(nameLabel->toolTip(), name);
    const auto pixels = window.imageViewer_->renderedImage().size();
    QVERIFY(details->text().contains(QString("%1 × %2").arg(pixels.width()).arg(pixels.height())));
    QVERIFY(details->width() >= details->fontMetrics().horizontalAdvance(details->text()));
    QVERIFY(nameLabel->geometry().right() < details->geometry().left());
    if (!screenshots.isEmpty()) {
      QTest::qWait(150);
      QVERIFY(window.grab().save(QDir(screenshots).filePath("image.png")));
    }
    search->setText("未匹配");
    QTRY_VERIFY(empty->isVisible());
    QCOMPARE(empty->text(), PlaylistPanel::tr("No matching files"));
    if (!screenshots.isEmpty()) {
      QTest::qWait(220);
      QVERIFY(panel->grab().save(QDir(screenshots).filePath("search.png")));
    }
    search->clear();
    QTRY_VERIFY(panel->view()->isVisible());
    window.close();

    MainWindow restored;
    restored.resize(restored.minimumSize());
    restored.setAttribute(Qt::WA_ShowWithoutActivating);
    restored.show();
    QTRY_VERIFY(restored.playlistPanel_->isVisible());
    QVERIFY(restored.videoStack_->width() >= restored.collapsedMinimumWidth_);
  }

  void librarySearchWidth_data() {
    QTest::addColumn<bool>("images");
    QTest::addColumn<bool>("folders");
    QTest::newRow("images") << true << false;
    QTest::newRow("videos") << false << false;
    QTest::newRow("folders") << true << true;
  }

  void librarySearchWidth() {
    QFETCH(bool, images);
    QFETCH(bool, folders);
    const QString source = images ? QStringLiteral(":/player-icons/app-mark.png")
        : QDir(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA")).filePath("蓝色.mp4");
    if (!images && !QFileInfo::exists(source)) QSKIP("Requires video fixtures");
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto suffix = QFileInfo(source).suffix();
    QStringList files;
    for (int i = 0; i < 24; ++i) {
      const auto path = folder.filePath(QString("sample-%1.%2").arg(i).arg(suffix));
      QVERIFY(QFile::copy(source, path));
      files << path;
    }

    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.togglePlaylistPanel();
    auto* panel = window.playlistPanel_;
    auto* search = panel->findChild<QLineEdit*>("mediaSearch");
    auto* sort = panel->findChild<QComboBox*>("mediaSort");
    auto* empty = panel->findChild<QLabel*>("emptyLibrary");
    QVERIFY(search && sort && empty);
    auto* model = images ? window.imageModel_ : window.playlistModel_;
    model->addFiles(files, false, images);
    window.activateList(images);
    QAbstractItemView* view = panel->view();
    if (folders) {
      for (auto* tab : panel->findChildren<QPushButton*>("browseTab")) {
        if (tab->text() == PlaylistPanel::tr("Folders")) tab->click();
      }
      view = panel->findChild<QTreeView*>();
    }
    QVERIFY(view && view->isVisible());
    auto* bar = view->verticalScrollBar();
    QTRY_COMPARE(panel->browseCount(), 24);
    const auto geometry = [&] {
      return QList<QRect>{panel->geometry(), window.videoStack_->geometry(), search->geometry(),
                          sort->geometry(), view->viewport()->geometry()};
    };
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    for (int width : {1220, window.minimumWidth()}) {
      window.resize(width, 660);
      panel->focusSearch();
      QTRY_VERIFY(bar->isEnabled() && bar->maximum() > 0);
      QTest::qWait(100);
      const auto initial = geometry();
      QTest::keyClicks(search, "sample");
      QTest::qWait(200);  // Allow the clear button to appear and the layout to settle.
      QCOMPARE(panel->browseCount(), 24);
      QCOMPARE(geometry(), initial);
      if (images && !folders && width == 1220 && !screenshots.isEmpty())
        QVERIFY(panel->grab().save(QDir(screenshots).filePath("search-many.png")));

      QTest::keyClicks(search, "-0");
      QTRY_COMPARE(panel->browseCount(), 1);
      QTRY_VERIFY(!bar->isEnabled());
      QCOMPARE(geometry(), initial);
      if (images && !folders && width == 1220 && !screenshots.isEmpty())
        QVERIFY(panel->grab().save(QDir(screenshots).filePath("search-one.png")));

      QTest::keyClicks(search, "zzz");
      QTRY_VERIFY(empty->isVisible());
      QCOMPARE(geometry(), initial);
      QToolButton* clear = nullptr;
      for (auto* button : search->findChildren<QToolButton*>()) {
        if (button->isVisible() && button->geometry().center().x() > search->width() / 2)
          clear = button;
      }
      QVERIFY(clear);
      QTest::mouseClick(clear, Qt::LeftButton);
      QTRY_VERIFY(search->text().isEmpty());
      QTRY_VERIFY(view->isVisible() && bar->isEnabled());
      QTest::qWait(200);
      QCOMPARE(panel->browseCount(), 24);
      QCOMPARE(geometry(), initial);
      QTest::keyClick(search, Qt::Key_S);
      QCoreApplication::processEvents();
      QCOMPARE(geometry(), initial);
      QTest::keyClick(search, Qt::Key_Backspace);
      QVERIFY(search->text().isEmpty());
      QCoreApplication::processEvents();
      QCOMPARE(geometry(), initial);
      search->setText("未匹配");
      QTRY_VERIFY(empty->isVisible());
      QTest::keyClick(search, Qt::Key_Escape);
      QTRY_VERIFY(view->isVisible() && bar->isEnabled());
      QCOMPARE(geometry(), initial);
    }
  }

  void recordingLayout() {
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    ScreenRecordSetupDialog dialog;
    dialog.setAttribute(Qt::WA_ShowWithoutActivating);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* gear = dialog.findChild<QPushButton*>("gear");
    auto* popup = dialog.findChild<QWidget*>("settingsPopup");
    auto* rates = dialog.findChild<QWidget*>("frameRates");
    auto* gif = dialog.findChild<QRadioButton*>("gifFormat");
    auto* mp4 = dialog.findChild<QRadioButton*>("mp4Format");
    QVERIFY(gear && popup && rates && gif && mp4);
    const auto initial = dialog.size();
    gear->click();
    QTRY_VERIFY(popup->isVisible() && rates->isVisible());
    const int mp4Height = popup->height();
    if (!screenshots.isEmpty()) {
      QVERIFY(dialog.grab().save(QDir(screenshots).filePath("record.png")));
      QVERIFY(popup->grab().save(QDir(screenshots).filePath("options.png")));
    }
    popup->hide();
    QTest::keyClick(gif, Qt::Key_Space);
    QTRY_VERIFY(dialog.options().gif());
    QTRY_VERIFY(dialog.height() < initial.height());
    QCOMPARE(dialog.width(), initial.width());
    gear->click();
    QTRY_VERIFY(popup->isVisible() && !rates->isVisible());
    QTRY_VERIFY(popup->height() < mp4Height);
    if (!screenshots.isEmpty())
      QVERIFY(popup->grab().save(QDir(screenshots).filePath("gif-options.png")));
    popup->hide();
    QTest::keyClick(mp4, Qt::Key_Space);
    QTRY_VERIFY(!dialog.options().gif());
    QTRY_COMPARE(dialog.size(), initial);
  }

  void shortcutEntry() {
    // The desktop player might already own the default shortcuts.
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    QSettings().setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
    QWidget owner;
    AppSettings settings(&owner);
    AppSettingsDialog dialog(&settings, true, nullptr);
    dialog.setModal(true);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* shot = dialog.findChild<QLineEdit*>("screenshotKey");
    auto* record = dialog.findChild<QLineEdit*>("recordingKey");
    auto* warning = dialog.findChild<QLabel*>("settingsWarning");
    QVERIFY(shot && record && warning);
    const auto original = shot->text();
    const auto ctrl = Qt::ControlModifier;
    const auto both = ctrl | Qt::ShiftModifier;
    auto key = [&](QEvent::Type type, int code, Qt::KeyboardModifiers mods) {
      QKeyEvent event(type, code, mods);
      QApplication::sendEvent(shot, &event);
    };
    const auto native = QKeySequence("Ctrl+Shift+4").toString(QKeySequence::NativeText);
    const QDir images(qEnvironmentVariable("ASTERVIEWX_TEST_UI"));
    shot->setFocus();
    key(QEvent::KeyPress, Qt::Key_Control, Qt::NoModifier);
    const auto first = shot->text();
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI"))
      QVERIFY(dialog.grab().save(images.filePath("input-ctrl.png")));
    key(QEvent::KeyPress, Qt::Key_Shift, ctrl);
    const auto second = shot->text();
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI"))
      QVERIFY(dialog.grab().save(images.filePath("input-shift.png")));
    QVERIFY(!warning->isVisible());
    key(QEvent::KeyPress, Qt::Key_Dollar, both);
    key(QEvent::KeyRelease, Qt::Key_Dollar, both);
    key(QEvent::KeyRelease, Qt::Key_Shift, both);
    key(QEvent::KeyRelease, Qt::Key_Control, ctrl);
    QCOMPARE(shot->text(), native);
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI"))
      QVERIFY(dialog.grab().save(images.filePath("input-4.png")));
#ifndef Q_OS_MACOS
    QCOMPARE(first, QStringLiteral("Ctrl"));
    QCOMPARE(second, QStringLiteral("Ctrl+Shift"));
#endif
    QVERIFY(first != original && second != first && second != native);
    key(QEvent::KeyPress, Qt::Key_Control, Qt::NoModifier);
    key(QEvent::KeyPress, Qt::Key_Shift, ctrl);
    key(QEvent::KeyRelease, Qt::Key_Shift, both);
    QCOMPARE(shot->text(), first);
    key(QEvent::KeyRelease, Qt::Key_Control, ctrl);
    QCOMPARE(shot->text(), native);
    key(QEvent::KeyPress, Qt::Key_Alt, Qt::NoModifier);
    QVERIFY(shot->text() != native);
    QFocusEvent leave(QEvent::FocusOut);
    QApplication::sendEvent(shot, &leave);
    QCOMPARE(shot->text(), native);
    // The released modifier must not leak into the next key.
    QTest::keyClick(shot, Qt::Key_F7);
    QCOMPARE(shot->text(), QKeySequence("F7").toString(QKeySequence::NativeText));
    QTest::keyClick(shot, Qt::Key_4, both);
    QCOMPARE(shot->text(), native);
    QCOMPARE(settings.values().screenshot, QKeySequence("Ctrl+Alt+Shift+F7"));
    QTest::keyClick(record, Qt::Key_Dollar, both);
    QCOMPARE(record->text(), native);
    QVERIFY(warning->isVisible() && warning->text().contains(
        AppSettings::tr("Choose different shortcuts for screenshots and recording.")));
    dialog.reject();
    QCOMPARE(QSettings().value("screenshot/key").toString(), QStringLiteral("Ctrl+Alt+Shift+F7"));
  }

  void clipboardHistoryIntegration() {
    if (QApplication::platformName() != "offscreen")
      QSKIP("Clipboard integration requires an isolated clipboard");
    auto* clipboard = QApplication::clipboard();
    clipboard->setText("before startup");
    MainWindow window;
    QVERIFY(window.history_->options().enabled);
    QVERIFY(!window.history_->options().persistent);
    QVERIFY(!window.history_->options().directPaste);
    QVERIFY(window.history_->entries().isEmpty());
    clipboard->setText("after startup");
    QCOMPARE(window.history_->entries().size(), 1);
    QCOMPARE(window.history_->entries().first().text, QString("after startup"));
    window.enableSystemTray();
    QVERIFY(window.trayClipboard_);
    AppMenu menu;
    window.populateVideoMenu(menu);
    bool found = false;
    for (auto* item : menu.actions())
      if (item->text() == window.clipboardActionText()) found = true;
    QVERIFY(!found);

    window.trayClipboard_->trigger();
    QPointer<ClipboardDialog> dialog = window.historyDialog_;
    QVERIFY(dialog && dialog->isVisible() && !window.isVisible());
    QVERIFY(!dialog->findChild<QPushButton*>("historyEnable")->isVisible());
    QCOMPARE(dialog->findChild<QListWidget*>("historyList")->count(), 1);
    dialog->hide();
    emit window.settings_->clipboardRequested();
    QVERIFY(dialog->isVisible() && window.historyDialog_ == dialog);
    QCOMPARE(dialog->findChild<QListWidget*>("historyList")->count(), 1);
    QImage picture(120, 80, QImage::Format_ARGB32);
    picture.fill(Qt::red);
    clipboard->setImage(picture);
    emit dialog->previewRequested(picture, false);
    QCOMPARE(window.previews_.size(), 1);
    auto* viewer = (*window.previews_.begin())->findChild<ImageViewerWindow*>();
    QVERIFY(viewer && !viewer->dismissOcr());
    QCOMPARE(viewer->renderedImage().size(), picture.size());
    dialog->hide();
    emit viewer->historyRequested();
    QVERIFY(dialog->isVisible() && !window.isVisible());
    bool opened = false;
    QTimer::singleShot(0, &window, [&] {
      auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!modal) return;
      auto* page = modal->findChild<QWidget*>("historySettings");
      opened = page && page->isVisible();
      emit window.settings_->clipboardRequested();
      modal->reject();
    });
    dialog->findChild<QPushButton*>("historyPreferences")->click();
    QVERIFY(opened && dialog->isVisible());
    for (const bool popup : {true, false}) {
      QTimer::singleShot(0, &window, [popup] {
        auto* modal = QApplication::activeModalWidget();
        if (!modal) return;
        modal->findChild<QPushButton*>(popup ? "clipboardPopup" : "clipboardClassic")->click();
        modal->findChild<QPushButton*>("confirm")->click();
      });
      dialog->findChild<QPushButton*>("historyPreferences")->click();
      dialog = window.historyDialog_;
      QCoreApplication::processEvents();
      QVERIFY(dialog && dialog->isVisible());
      QCOMPARE(dialog->isQuickPopup(), popup);
      QCOMPARE(dialog->findChild<QListWidget*>("historyList")->count(), 2);
    }
    dialog->findChild<QPushButton*>("historyPause")->click();
    clipboard->setText("paused");
    QCOMPARE(window.history_->entries().size(), 2);
    auto disabled = window.settings_->values();
    disabled.clipboard.enabled = false;
    QVERIFY(window.settings_->save(disabled).isEmpty());
    QVERIFY(!window.history_->options().enabled);
    QVERIFY(window.history_->entries().isEmpty());
    QVERIFY(dialog->findChild<QPushButton*>("historyEnable")->isVisible());
    dialog->findChild<QPushButton*>("historyEnable")->click();
    QVERIFY(window.history_->options().enabled);
    QVERIFY(window.history_->entries().isEmpty());
    window.trayQuit_->trigger();
    QVERIFY(!dialog->isVisible());
  }

  void settingsPageTabs() {
    QWidget owner;
    AppSettings settings(&owner);
    AppSettingsDialog dialog(&settings, true);
    dialog.setAttribute(Qt::WA_DontShowOnScreen);
    dialog.show();
    // Native font and DPI changes can post a second layout request on show.
    QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
    auto* tabs = dialog.findChild<QTabBar*>("settingsTabs");
    auto* pages = dialog.findChild<QStackedWidget*>();
    QVERIFY(tabs && pages);
    QCOMPARE(tabs->count(), 3);
    const auto initial = dialog.size();
    for (const int page : {0, 1, 2, 0}) {
      const auto tab = tabs->tabRect(page);
      QTest::mouseClick(tabs, Qt::LeftButton, Qt::NoModifier, tab.center());
      QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
      QCOMPARE(tabs->currentIndex(), page);
      QCOMPARE(pages->currentIndex(), page);
      QCOMPARE(dialog.size(), initial);
      if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI")) {
        const QDir images(qEnvironmentVariable("ASTERVIEWX_TEST_UI"));
        const QStringList files{"tabs-general.png", "tabs-playback.png", "tabs-history.png"};
        QVERIFY(dialog.grab().save(images.filePath(files.at(page))));
      }
      // The bar can have sufficient height while its individual labels clip
      // under the native Windows style. Check the clickable tab rectangles.
      QVERIFY(tabs->rect().contains(tab));
      QVERIFY(tab.height() >= 34);
      QVERIFY(tab.height() >= tabs->fontMetrics().height() + 8);
      QVERIFY(tab.width() >= tabs->fontMetrics().horizontalAdvance(tabs->tabText(page)) + 24);
      QVERIFY(qAbs(tabs->tabRect(0).width() - tab.width()) <= 1);
    }
  }

  void settingsLayout() {
    const QDir images(qEnvironmentVariable("ASTERVIEWX_TEST_UI"));
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
#ifndef Q_OS_MACOS
    auto* gear = window.findChild<QPushButton*>("appSettingsButton");
    QVERIFY(gear && gear->isVisible());
    bool opened = false;
    QTimer::singleShot(0, &window, [&] {
      auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      opened = qobject_cast<AppSettingsDialog*>(modal) != nullptr;
      if (modal) modal->reject();
    });
    gear->click();
    QVERIFY(opened);
#endif
    AppSettingsDialog dialog(window.settings_, true, &window);
    dialog.setModal(true);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* shot = dialog.findChild<QLineEdit*>("screenshotKey");
    auto* record = dialog.findChild<QLineEdit*>("recordingKey");
    auto* general = dialog.findChild<QWidget*>("generalSettings");
    QVERIFY(general && general->isVisible());
    QCOMPARE(general->findChildren<QCheckBox*>().size(), 1);
    QVERIFY(dialog.findChild<QLineEdit*>("clipboardKey"));
    auto* close = dialog.findChild<QCheckBox*>("closeToTray");
    auto* message = dialog.findChild<QLabel*>("settingsWarning");
    auto* save = dialog.findChild<QPushButton*>("confirm");
    auto* reset = dialog.findChild<QPushButton*>("resetSettings");
    QVERIFY(shot && record && close && message && save && reset);
    QVERIFY(close->isChecked());
    QVERIFY(!message->isVisible());
    // The title bar and the tab strip are now part of the client area.
    // Keep the page compact and all actions reachable on this screen.
    QVERIFY(dialog.width() <= 600 && general->height() <= 500);
    const auto workArea = dialog.windowHandle()->screen()->availableGeometry();
    QVERIFY(dialog.frameGeometry().height() <= workArea.height());
    QCOMPARE(shot->width(), record->width());
    QVERIFY(!shot->geometry().intersects(record->geometry()));
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI"))
      QVERIFY(dialog.grab().save(images.filePath("settings.png")));
    QTest::keyClick(record, Qt::Key_A, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY(message->isVisible());
    save->click();
    QVERIFY(dialog.isVisible());
    QVERIFY(!QSettings().contains("screenRecord/key"));
    QTest::keyClick(record, Qt::Key_F, Qt::ControlModifier);
    QVERIFY(message->isVisible());
    QCOMPARE(window.settings_->values().recording, QKeySequence("Ctrl+Shift+R"));
    close->click();
    QVERIFY(!close->isChecked());
    reset->click();
    QVERIFY(close->isChecked());
    QTRY_VERIFY(!message->isVisible());
    auto* choose = record->findChild<QAction*>("chooseKeys");
    QVERIFY(choose);
    bool picked = false;
    bool framed = false;
    QTimer::singleShot(100, &dialog, [&] {
      auto* popup = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!popup || popup == &dialog) return;
      auto* chooser = qobject_cast<CommonDialog*>(popup);
      framed = chooser && chooser->titleBar() && chooser->minimumSize() == chooser->maximumSize();
      if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI"))
        popup->grab().save(images.filePath("choose-keys.png"));
      for (auto* button : popup->findChildren<QPushButton*>()) {
        if (button->text() == "F7") {
          picked = true;
          button->click();
          return;
        }
      }
      popup->reject();
    });
    choose->trigger();
    QVERIFY(framed);
    QVERIFY(picked);
    QCOMPARE(record->text(), QKeySequence("Ctrl+Shift+F7").toString(QKeySequence::NativeText));
    QVERIFY(!message->isVisible());
#ifdef Q_OS_WIN
    GlobalShortcut owner;
    QVERIFY(owner.setSequence(QKeySequence("Ctrl+Shift+Alt+F3")));
    QTest::keyClick(record, Qt::Key_F3, Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
    QTRY_VERIFY(message->isVisible());
    QVERIFY(message->text().contains("F3"));
    save->click();
    QVERIFY(dialog.isVisible());
    QVERIFY(!QSettings().contains("screenRecord/key"));
    QVERIFY(!window.screenRecorder_.isActive() && !window.capture_.screenshotPending());
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI"))
      QVERIFY(dialog.grab().save(images.filePath("settings-conflict.png")));
    QVERIFY(owner.setSequence({}));
    save->click();
    QTRY_COMPARE(dialog.result(), int(QDialog::Accepted));
    QVERIFY(window.settings_->registered(QKeySequence("Ctrl+Shift+Alt+F3")));
    QVERIFY(!QSettings().contains("screenRecord/global"));
    QVERIFY(!QSettings().contains("screenshot/global"));
    QVERIFY(QSettings().value("application/closeToTray").toBool());
#else
    dialog.reject();
#endif
    AppSettingsDialog cancelled(window.settings_, false, &window);
    QVERIFY(!cancelled.findChild<QCheckBox*>("closeToTray")->isEnabled());
    const auto prior = window.settings_->values();
    cancelled.findChild<QPushButton*>("resetSettings")->click();
    cancelled.reject();
    QCOMPARE(window.settings_->values().recording, prior.recording);
    // No tray was enabled on this test window. A saved close-to-tray option
    // must not make the player unreachable.
    QSignalSpy exit(&window, &MainWindow::exitRequested);
    QVERIFY(window.close());
    QCOMPARE(exit.count(), 1);
  }

#ifdef Q_OS_WIN
  void occupiedShortcutRelease() {
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    QSettings().setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
    QWidget owner;
    AppSettings settings(&owner);
    const auto original = settings.values();
    const QKeySequence busy("Ctrl+Shift+M");
    GlobalShortcut occupier;
    bool alreadyOccupied = false;
    QVERIFY(occupier.setSequence(busy, &alreadyOccupied) || alreadyOccupied);
    AppSettingsDialog editor(&settings, true, nullptr);
    editor.setModal(true);
    editor.show();
    auto* shot = editor.findChild<QLineEdit*>("screenshotKey");
    auto* record = editor.findChild<QLineEdit*>("recordingKey");
    auto* message = editor.findChild<QLabel*>("settingsWarning");
    QVERIFY(shot && record && message);
    record->setFocus();
    QVERIFY(QTest::qWaitForWindowActive(&editor));
    QTRY_VERIFY(record->hasFocus());
    const auto hwnd = reinterpret_cast<HWND>(editor.winId());
    // Replay just the unpaired releases in this dialog. Do not send a
    // system shortcut to any other application or change the keyboard state.
    const auto release = [hwnd](int vk) {
      SendMessageW(hwnd, WM_KEYUP, vk, LPARAM(0xc0000001));
    };
    const auto releaseChord = [&] {
      release(VK_SHIFT);
      release(VK_CONTROL);
      release('M');
    };
    releaseChord();
    QTRY_COMPARE(record->text(), busy.toString(QKeySequence::NativeText));
    QVERIFY(message->isVisible() && message->text().contains(record->text()));
    QCOMPARE(shot->text(), original.screenshot.toString(QKeySequence::NativeText));
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI")) {
      const QDir images(qEnvironmentVariable("ASTERVIEWX_TEST_UI"));
      QVERIFY(editor.grab().save(images.filePath("occupied-m.png")));
    }
    QTest::keyClick(record, Qt::Key_F8, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
    QTRY_VERIFY(!message->isVisible());
    // If the user changes fields before deferred validation, discard the edit.
    releaseChord();
    shot->setFocus();
    QCoreApplication::processEvents();
    QCOMPARE(shot->text(), original.screenshot.toString(QKeySequence::NativeText));
    QCOMPARE(record->text(), original.recording.toString(QKeySequence::NativeText));
    editor.reject();
    QCOMPARE(settings.values().recording, original.recording);
  }

  void occupiedShortcutEntry() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_HOTKEYS") != "1")
      QSKIP("Requires Ctrl+Shift+K in the test shortcut editor");
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    QSettings().setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
    const QKeySequence busy("Ctrl+Shift+K");
    GlobalShortcut occupier;
    QVERIFY(occupier.setSequence(busy));
    QSignalSpy received(&occupier, &GlobalShortcut::triggered);
    QWidget owner;
    AppSettings settings(&owner);
    AppSettingsDialog editor(&settings, true, nullptr);
    editor.setWindowTitle("AsterViewX occupied shortcut test");
    editor.setModal(true);
    editor.show();
    auto* shot = editor.findChild<QLineEdit*>("screenshotKey");
    auto* message = editor.findChild<QLabel*>("settingsWarning");
    auto* save = editor.findChild<QPushButton*>("confirm");
    QVERIFY(shot && save && message);
    shot->setFocus();
    QTRY_COMPARE_WITH_TIMEOUT(received.count(), 1, 45000);
    QTest::qWait(200);  // The shortcut must remain visible after all keys are up.
    QCOMPARE(shot->text(), busy.toString(QKeySequence::NativeText));
    QVERIFY(message->isVisible() && message->text().contains(shot->text()));
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI")) {
      const QDir images(qEnvironmentVariable("ASTERVIEWX_TEST_UI"));
      QVERIFY(editor.grab().save(images.filePath("occupied-shortcut.png")));
    }
    save->click();
    QVERIFY(editor.isVisible());
    QCOMPARE(settings.values().screenshot, QKeySequence("Ctrl+Alt+Shift+F7"));
    QCOMPARE(QSettings().value("screenshot/key").toString(), QStringLiteral("Ctrl+Alt+Shift+F7"));
    QVERIFY(occupier.setSequence({}));
    save->click();
    QCOMPARE(editor.result(), int(QDialog::Accepted));
    QVERIFY(settings.registered(busy));
  }

  void digitShortcutDelivery() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_HOTKEYS") != "1")
      QSKIP("Requires Ctrl+Shift+4 twice, first in the editor and then in a separate process");
    QSettings().setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    QSettings().setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
    const QKeySequence shortcut("Ctrl+Shift+4");
    {
      QWidget owner;
      AppSettings settings(&owner);
      AppSettingsDialog editor(&settings, true, nullptr);
      editor.setWindowTitle("AsterViewX shortcut input test");
      editor.setModal(true);
      editor.show();
      auto* shot = editor.findChild<QLineEdit*>("screenshotKey");
      auto* save = editor.findChild<QPushButton*>("confirm");
      QVERIFY(shot && save);
      shot->setFocus();
      QSignalSpy edits(shot, &QLineEdit::textChanged);
      QTRY_COMPARE_WITH_TIMEOUT(shot->text(), shortcut.toString(QKeySequence::NativeText), 45000);
      QVERIFY(edits.size() >= 3);
      QCOMPARE(edits.at(0).first().toString(), QStringLiteral("Ctrl"));
      QCOMPARE(edits.at(1).first().toString(), QStringLiteral("Ctrl+Shift"));
      save->click();
      QCOMPARE(editor.result(), int(QDialog::Accepted));
      QVERIFY(settings.registered(shortcut));
    }
    MainWindow window;
    QVERIFY(window.settings_->registered(shortcut));
    QCOMPARE(window.settings_->values().screenshot, shortcut);
    bool started = false;
    connect(window.settings_, &AppSettings::screenshotRequested, &window, [&] {
      started = window.capture_.screenshotPending();
      window.capture_.cancelSelection();  // Stop before the deferred desktop grab.
    });
    QSignalSpy shots(window.settings_, &AppSettings::screenshotRequested);
    QProcess target;
    target.start(QCoreApplication::applicationFilePath(), QStringList{"--hotkey-target", "Ctrl+Shift+4"});
    const auto cleanup = qScopeGuard([&] {
      target.terminate();
      target.waitForFinished(2000);
    });
    QVERIFY(target.waitForStarted());
    QTRY_COMPARE_WITH_TIMEOUT(shots.count(), 1, 45000);
    QVERIFY(started && !window.capture_.screenshotPending());
  }

  // Optional interactive probe. Only the target window receives physical key
  // presses. The hidden player must receive its own WM_HOTKEY notifications.
  void globalShortcutDelivery() {
    if (qEnvironmentVariable("ASTERVIEWX_TEST_HOTKEYS") != "1")
      QSKIP("Requires three key presses in the test window");
    QTemporaryDir folder;
    MainWindow window;
    window.enableSystemTray();
    QVERIFY2(window.settings_->registered(QKeySequence("Ctrl+Shift+A")),
             qPrintable(window.settings_->startupWarning()));
    QVERIFY2(window.settings_->registered(QKeySequence("Ctrl+Shift+R")),
             qPrintable(window.settings_->startupWarning()));
    // Verify that the real slot ran, then cancel before the deferred desktop grab.
    bool captureStarted = false;
    connect(window.settings_, &AppSettings::screenshotRequested, &window, [&] {
      captureStarted = window.capture_.screenshotPending();
      window.capture_.cancelSelection();
    });
    QSignalSpy shots(window.settings_, &AppSettings::screenshotRequested);
    QSignalSpy records(window.settings_, &AppSettings::recordingRequested);
    QProcess target;
    target.start(QCoreApplication::applicationFilePath(), QStringList{"--hotkey-target"});
    const auto cleanup = qScopeGuard([&] {
      target.terminate();
      target.waitForFinished(2000);
    });
    QVERIFY(target.waitForStarted());
    QTRY_COMPARE_WITH_TIMEOUT(shots.count(), 1, 45000);
    QVERIFY(captureStarted);
    bool configured = false;
    QTimer dismiss;
    connect(&dismiss, &QTimer::timeout, this, [&] {
      auto* prompt = qobject_cast<ScreenRecordSetupDialog*>(QApplication::activeModalWidget());
      if (!prompt) return;
      configured = true;
      prompt->reject();
    });
    dismiss.start(80);
    QTRY_VERIFY_WITH_TIMEOUT(configured, 45000);
    dismiss.stop();
    QCOMPARE(records.count(), 1);
    QVERIFY(!window.isVisible());

    auto& recorder = window.screenRecorder_;
    const auto path = folder.filePath("key-test.mp4");
    QSignalSpy saved(&recorder, &ScreenRecorderService::recordingFinished);
    QVERIFY(recorder.startSource(std::make_unique<TestCapture>(TestCapture::Motion), path, {}));
    QTRY_VERIFY(recorder.isRecording());
    QTRY_COMPARE_WITH_TIMEOUT(records.count(), 2, 45000);
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 8000);
    QVERIFY(!window.isVisible() && !window.engine_.isPlaying());
    QVERIFY(VideoPreviewLoader::decode(path, 0, 0, {}, nullptr));
  }
#endif

#ifdef Q_OS_MACOS
  void macPlayerActivation() {
    MainWindow window;
    window.enableSystemTray();
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    const auto hidePlayer = [&] {
      if (window.trayAvailable())
        window.close();
      else
        window.hide();
    };
    const auto activate = [] {
      emit qApp->applicationStateChanged(Qt::ApplicationActive);
      QCoreApplication::processEvents();
    };

    // A Dock reopen is delivered even if the app was already active.
    hidePlayer();
    QVERIFY(!window.isVisible());
    activate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 1000);
    QVERIFY(!window.isMinimized());

    window.showMinimized();
    QTRY_VERIFY(window.isMinimized());
    emit qApp->applicationStateChanged(Qt::ApplicationInactive);
    QVERIFY(window.isMinimized());
    activate();
    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible() && !window.isMinimized(), 1500);
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    hidePlayer();
    window.capture_.scheduleScreenshot(true, ScreenshotUnit::Points);
    // The shortcut can finish before the deferred activation check runs.
    emit qApp->applicationStateChanged(Qt::ApplicationActive);
    window.capture_.cancelSelection();
    QCoreApplication::processEvents();
    QVERIFY(!window.isVisible());
    window.capture_.createOverlay();
    activate();
    QVERIFY(!window.isVisible());
    window.capture_.cancelSelection();
    activate();
    QTRY_VERIFY(window.isVisible());
    hidePlayer();
    window.showClipboardHistory();
    activate();
    QVERIFY(window.historyDialog_->isVisible() && !window.isVisible());
    window.historyDialog_->hide();
    auto preferences = window.settings_->values();
    preferences.clipboardPopup = true;
    QVERIFY(window.settings_->save(preferences).isEmpty());
    emit window.settings_->clipboardRequested();
    // A click can activate the app and dismiss the popup in the same turn.
    emit qApp->applicationStateChanged(Qt::ApplicationActive);
    window.historyDialog_->reject();
    QCoreApplication::processEvents();
    QVERIFY(!window.isVisible());
    activate();
    QTRY_VERIFY(window.isVisible());
    hidePlayer();
    QDialog settings;
    settings.setModal(true);
    settings.show();
    activate();
    QVERIFY(!window.isVisible());
    settings.close();
    window.trayQuit_->trigger();
    activate();
    QVERIFY(!window.isVisible());
  }

  void clipboardPopupKeepsOtherAppActive() {
    if (QGuiApplication::platformName() != "cocoa") QSKIP("Requires native macOS windows");
    QSettings().setValue("clipboard/popup", true);
    MainWindow window;
    window.history_->setPaused(true);
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QProcess target;
    target.start(QCoreApplication::applicationFilePath(), {"--hotkey-target", "Clipboard test"});
    const auto cleanup = qScopeGuard([&] {
      target.terminate();
      target.waitForFinished(2000);
    });
    QVERIFY(target.waitForStarted());
    QTRY_COMPARE(qApp->applicationState(), Qt::ApplicationInactive);
    QTRY_COMPARE(frontmostProcessId(), target.processId());
    QSignalSpy states(qApp, &QGuiApplication::applicationStateChanged);

    for (const auto state : {QWindow::Windowed, QWindow::Minimized, QWindow::Hidden}) {
      if (state == QWindow::Minimized) window.showMinimized();
      if (state == QWindow::Hidden) window.hide();
      QTRY_COMPARE(window.windowHandle()->visibility(), state);
      QSignalSpy visibility(window.windowHandle(), &QWindow::visibilityChanged);
      emit window.settings_->clipboardRequested();
      auto* popup = window.historyDialog_;
      QVERIFY(popup && popup->isQuickPopup());
      QVERIFY(QTest::qWaitForWindowExposed(popup));
      QTRY_VERIFY(macWindowHasKeyboardFocus(popup->winId()));
      auto* search = popup->findChild<QLineEdit*>("historySearch");
      QVERIFY(search);
      QTRY_VERIFY(search->hasFocus());
      QTest::keyClicks(search, "film");
      QCOMPARE(search->text(), QString("film"));
      QTest::qWait(150);  // Cocoa delivers process activation asynchronously.
      QCOMPARE(frontmostProcessId(), target.processId());
      QCOMPARE(window.windowHandle()->visibility(), state);
      if (state == QWindow::Windowed)
        QTest::keyClick(search, Qt::Key_Escape);
      else
        emit window.settings_->clipboardRequested();
      QTRY_VERIFY(!popup->isVisible());
      QVERIFY(visibility.isEmpty());
      QCOMPARE(frontmostProcessId(), target.processId());
      QVERIFY(states.isEmpty());
    }
  }
#endif

  void systemTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) QSKIP("System tray unavailable");
    const QDir images(qEnvironmentVariable("ASTERVIEWX_TEST_UI"));
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.enableSystemTray();
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.trayAvailable());
    QVERIFY(!window.tray_->icon().isNull());
    auto* menu = window.tray_->contextMenu();
    QVERIFY(menu);
#ifdef Q_OS_MACOS
    QVERIFY(window.tray_->icon().isMask());
    QVERIFY(!menu->actions().first()->icon().isMask());
    QVERIFY(!window.trayRecording_->icon().isMask());  // Red record dot.
    for (auto* action : {window.trayScreenshot_, window.trayClipboard_,
                         window.traySettings_, window.trayQuit_})
      QVERIFY2(action->icon().isMask(), qPrintable(action->text()));
#endif
    QVERIFY(!QSettings().contains("application/closeToTray"));
    QVERIFY(window.settings_->values().closeToTray);
    QSignalSpy exit(&window, &MainWindow::exitRequested);
    QVERIFY(!window.close());
    QVERIFY(!window.isVisible() && window.trayAvailable());
    QCOMPARE(exit.count(), 0);
#ifdef Q_OS_WIN
    // Dispatch the player's pending deactivation before opening another popup.
    QCoreApplication::processEvents();
    const QRect icon = window.tray_->geometry();
    if (!icon.isEmpty()) {
      auto* screen = QGuiApplication::screenAt(icon.center());
      QVERIFY(screen);
      menu->popup(icon.center());
      QVERIFY(QTest::qWaitForWindowExposed(menu));
      QVERIFY(screen->availableGeometry().contains(menu->geometry()));
      QVERIFY(!menu->geometry().intersects(icon));
      QVERIFY(!window.isVisible());
      QTest::keyClick(menu, Qt::Key_Escape);
      QTRY_VERIFY(!menu->isVisible());
    }
#endif
    bool opened = false;
    QTimer::singleShot(0, &window, [&] {
      auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      opened = qobject_cast<AppSettingsDialog*>(modal) != nullptr;
      if (modal) modal->reject();
    });
    window.traySettings_->trigger();
    QVERIFY(opened && !window.isVisible());
    menu->actions().first()->trigger();
    QTRY_VERIFY(window.isVisible());
    window.updateTray();
    QVERIFY(window.trayScreenshot_->isEnabled());
    QVERIFY(!window.trayPause_->isVisible());
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI")) {
      menu->adjustSize();
      QVERIFY(menu->grab().save(images.filePath("tray.png")));
    }

    QTemporaryDir directory;
    const auto output = directory.filePath("stop-and-exit.mp4");
    auto& recorder = window.screenRecorder_;
    QSignalSpy saved(&recorder, &ScreenRecorderService::recordingFinished);
    QVERIFY(recorder.startSource(std::make_unique<TestCapture>(TestCapture::Motion), output, {}));
    QTRY_VERIFY(window.trayPause_->isVisible());
    QVERIFY(!window.trayScreenshot_->isEnabled());
#ifdef Q_OS_MACOS
    QVERIFY(window.trayRecording_->icon().isMask());  // Stop.
    QVERIFY(window.trayPause_->icon().isMask());
#endif
    window.trayPause_->trigger();
    QCOMPARE(recorder.state(), ScreenRecorderService::State::Paused);
#ifdef Q_OS_MACOS
    QVERIFY(window.trayPause_->icon().isMask());  // Resume.
#endif
    window.trayPause_->trigger();
    QCOMPARE(recorder.state(), ScreenRecorderService::State::Recording);
    QTest::qWait(320);
    QVERIFY(!window.close());
    QVERIFY(!window.isVisible() && recorder.isRecording());
    window.trayQuit_->trigger();
    QCOMPARE(exit.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 8000);
    QTRY_COMPARE(exit.count(), 1);
    QVERIFY(!window.tray_->isVisible());
    QVERIFY(VideoPreviewLoader::decode(output, 0, 0, {}, nullptr));
  }

#ifdef Q_OS_WIN
  void menuWorkArea() {
    QSettings().setValue("clipboard/enabled", false);
    MainWindow window;
    auto* screen = QGuiApplication::primaryScreen();
    const auto area = screen->availableGeometry();
    AppMenu video(&window);
    window.populateVideoMenu(video);
    window.addPlaybackMenus(video);
    QLineEdit edit;
    QScopedPointer<QMenu> standard(edit.createStandardContextMenu());
    for (auto* display : QGuiApplication::screens()) {
      const auto work = display->availableGeometry();
      for (auto* menu : {static_cast<QMenu*>(&video), standard.data()}) {
        const auto height = menu->sizeHint().height();
        menu->popup({work.center().x(), work.bottom() - height + 16});
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QVERIFY(work.contains(menu->geometry()));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!menu->isVisible());
        QCoreApplication::processEvents();
      }
    }

    // The player owns the reusable speed submenu.
    AppMenu root(&window);
    auto* speed = window.playbackRateMenu_;
    root.addMenu(speed);
    root.popup({area.center().x(), area.bottom() - root.sizeHint().height() - 8});
    QVERIFY(QTest::qWaitForWindowExposed(&root));
    root.setActiveAction(speed->menuAction());
    QTest::keyClick(&root, Qt::Key_Right);
    QVERIFY(QTest::qWaitForWindowExposed(speed));
    QVERIFY(area.contains(speed->geometry()));
    // Simulate the notification without changing the user's display settings.
    emit screen->availableGeometryChanged(area.adjusted(0, 0, -100, -100));
    QTRY_VERIFY(!root.isVisible() && !speed->isVisible());
    QCoreApplication::processEvents();
    video.popup(area.center());
    QVERIFY(QTest::qWaitForWindowExposed(&video));
    emit screen->logicalDotsPerInchChanged(screen->logicalDotsPerInch() * 1.25);
    QTRY_VERIFY(!video.isVisible());
    QVERIFY(!window.isVisible());
  }
#endif

  void menuAppearance() {
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto media = qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA");
    if (!media.isEmpty()) {
      window.openMediaFiles({QDir(media).filePath("红色.mp4")});
      QTRY_VERIFY(window.canCaptureVideoFrame());
    }
    AppMenu context(&window);
    window.populateVideoMenu(context);
    auto* rates = window.playbackRateMenu_;
    if (media.isEmpty()) window.addPlaybackMenus(context);
    QVERIFY(context.actions().contains(rates->menuAction()));
    context.popup(window.mapToGlobal(QPoint(40, 60)));
    QVERIFY(QTest::qWaitForWindowExposed(&context));
    context.setActiveAction(rates->menuAction());
    QTest::keyClick(&context, Qt::Key_Right);
    QVERIFY(QTest::qWaitForWindowExposed(rates));

    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    const QRect bounds = context.geometry() | rates->geometry();
    QPixmap preview;
    if (!screenshots.isEmpty()) {
      preview = QPixmap(bounds.size() * context.devicePixelRatioF());
      preview.setDevicePixelRatio(context.devicePixelRatioF());
      preview.fill(Qt::transparent);
    }
    for (auto* menu : {&context, rates}) {
      const auto image = menu->grab().toImage();
      if (!preview.isNull()) {
        QPainter painter(&preview);
        painter.drawImage(menu->geometry().topLeft() - bounds.topLeft(), image);
      }
      QVERIFY(menu->testAttribute(Qt::WA_TranslucentBackground));
      QVERIFY(image.pixelColor(0, 0).alpha() < 10);
      QVERIFY(image.pixelColor(image.rect().bottomRight()).alpha() < 10);
      QVERIFY(image.pixelColor(image.rect().center()).alpha() > 245);

      // Inspect only the icon column, excluding labels and the rounded border.
      // A native low-resolution tick can be present but too small at high DPI.
      const qreal scale = image.devicePixelRatio();
      for (auto* action : menu->actions()) {
        if (!action->isCheckable()) continue;
        const QRect row = menu->actionGeometry(action);
        const QRect indicator(row.topLeft() * scale, QSize(20, row.height()) * scale);
        int brightColumns = 0;
        for (int x = indicator.left(); x <= indicator.right(); ++x) {
          for (int y = indicator.top(); y <= indicator.bottom(); ++y) {
            if (image.pixelColor(x, y).lightness() < 180) continue;
            ++brightColumns;
            break;
          }
        }
        if (action->isChecked()) QVERIFY(brightColumns >= qRound(9 * scale));
        else QCOMPARE(brightColumns, 0);
      }
    }
    if (!screenshots.isEmpty())
      QVERIFY(preview.save(QDir(screenshots).filePath("menu.png")));
    QTest::keyClick(rates, Qt::Key_Escape);
    QTRY_VERIFY(!rates->isVisible() && context.isVisible());
    QTest::keyClick(&context, Qt::Key_Escape);
    QTRY_VERIFY(!context.isVisible());
  }

  void playbackSettings() {
    QSettings prefs;
    prefs.setValue("player/nativeRenderer", true);
    prefs.setValue("player/showVideoInfo", true);
    MainWindow window;
    QVERIFY(window.nativeRenderer_ && window.showVideoInfo_ && window.showFps_ && !window.autoPlay_);
    AppSettingsDialog dialog(window.settings_, true);
    dialog.show();
    auto* tabs = dialog.findChild<QTabBar*>("settingsTabs");
    QVERIFY(tabs);
    tabs->setCurrentIndex(1);
    auto* playback = dialog.findChild<QWidget*>("playbackSettings");
    QVERIFY(playback && playback->isVisible());
    auto* automatic = playback->findChild<QCheckBox*>("autoPlay");
    auto* fps = playback->findChild<QCheckBox*>("showFps");
    auto* info = playback->findChild<QCheckBox*>("showVideoInfo");
    auto* gl = playback->findChild<QPushButton*>("rendererOpenGL");
    auto* vlc = playback->findChild<QPushButton*>("rendererNative");
    QVERIFY(automatic && fps && info && gl && vlc);
    QVERIFY(!automatic->isChecked() && fps->isChecked() && info->isChecked() && vlc->isChecked());
    dialog.findChild<QPushButton*>("resetSettings")->click();
    QVERIFY(automatic->isChecked() && fps->isChecked() && !info->isChecked() && gl->isChecked());
    fps->click();
    QVERIFY(window.showFps_ && window.nativeRenderer_);
    dialog.findChild<QPushButton*>("confirm")->click();
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QVERIFY(!window.nativeRenderer_ && !window.showVideoInfo_ && !window.showFps_ && window.autoPlay_);
    window.saveSettings();
    MainWindow restored;
    QVERIFY(!restored.nativeRenderer_ && !restored.showFps_ && !restored.showVideoInfo_ && restored.autoPlay_);
    AppSettingsDialog cancelled(restored.settings_, true);
    cancelled.findChild<QPushButton*>("rendererNative")->click();
    cancelled.reject();
    QVERIFY(!restored.nativeRenderer_);
    QVERIFY(!prefs.value("player/nativeRenderer").toBool());
  }

  void playerControls() {
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    QSettings().setValue("player/volume", 50);
    MainWindow window;
    window.resize(1000, 562);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openMediaFiles({media.filePath("红色.mp4"), media.filePath("蓝色.mp4")});
    QTRY_VERIFY(window.canCaptureVideoFrame() && window.positionSlider_->maximum() >= 19000);
    window.showControlsTemporarily();
    auto* bar = window.controls_;
    auto* speaker = window.muteButton_;
    auto* volume = window.volumeSlider_;
    auto* progress = window.positionSlider_;
    QCOMPARE(bar->findChildren<QPushButton*>().size(), 2);
    QCOMPARE(bar->findChildren<QSlider*>().size(), 1);
    QCOMPARE(volume->orientation(), Qt::Vertical);
    QVERIFY(!volume->isVisible());
    QVERIFY(progress->width() > bar->width() * .6);
    const auto move = [&](QWidget* widget) {
      QTest::mouseMove(window.windowHandle(), widget->mapTo(&window, widget->rect().center()));
    };
    const auto target = QPoint(progress->width() / 3, progress->height() / 2);
    QTest::mousePress(progress, Qt::LeftButton, {}, progress->rect().center());
    QVERIFY(window.playback_.isSeeking());
    QTest::mouseRelease(progress, Qt::LeftButton, {}, target);
    QVERIFY(!window.playback_.isSeeking() && !window.engine_.isPlaying());
    QTRY_VERIFY(window.canCaptureVideoFrame() && qAbs(progress->value() - 6667) < 250);
    move(window.timeLabel_);
    move(speaker);
    QTRY_VERIFY(volume->isVisible());
    QVERIFY(volume->geometry().bottom() < bar->y());
    QCOMPARE(volume->mapToGlobal(volume->rect().center()).x(), speaker->mapToGlobal(speaker->rect().center()).x());
    move(volume);
    QTest::qWait(280);
    QVERIFY(volume->isVisible());
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty()) {
      auto* surface = window.videoStack_;
      const QRect crop(0, surface->height() - 200, surface->width(), 200);
      QVERIFY(surface->grab(crop).save(QDir(screenshots).filePath("player-volume.png")));
    }
    const int x = volume->width() / 2;
    QTest::mousePress(volume, Qt::LeftButton, {}, {x, 3});
    QCOMPARE(window.engine_.volume(), 100);
    QVERIFY(volume->isSliderDown());
    QTest::mouseRelease(volume, Qt::LeftButton, {}, {x, volume->height() - 2});
    QCOMPARE(window.engine_.volume(), 0);
    QTest::mouseClick(volume, Qt::LeftButton, {}, {x, volume->height() / 2});
    QVERIFY(qAbs(window.engine_.volume() - 50) <= 1);
    const int level = volume->value();
    speaker->click();
    QCOMPARE(window.engine_.volume(), 0);
    speaker->click();
    QCOMPARE(window.engine_.volume(), level);
    QWheelEvent wheel(speaker->rect().center(), speaker->mapToGlobal(speaker->rect().center()),
                      QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(speaker, &wheel);
    QVERIFY(window.engine_.volume() > level);
    move(window.timeLabel_);
    QTRY_VERIFY_WITH_TIMEOUT(!volume->isVisible(), 900);
    QTest::mouseClick(progress, Qt::LeftButton, {}, progress->rect().center());
    QVERIFY(qAbs(progress->value() - 10000) <= 100);
    QVERIFY(!window.engine_.isPlaying());
    window.resize(748, 460);
    // The controls follow the video stack on the next layout pass.
    QTRY_VERIFY(window.videoStack_->rect().contains(bar->geometry()));
    move(speaker);
    QTRY_VERIFY(volume->isVisible());
    QCOMPARE(volume->mapToGlobal(volume->rect().center()).x(), speaker->mapToGlobal(speaker->rect().center()).x());
    move(progress);
    QTRY_VERIFY(!volume->isVisible());
    AppMenu context(&window);
    window.populateVideoMenu(context);
    QVERIFY(context.actions().contains(window.playbackRateMenu_->menuAction()));
    QVERIFY(context.actions().contains(window.openPreviewAction_));
    for (auto* action : context.actions()) {
      QVERIFY(action->text() != window.clipboardActionText());
      QVERIFY(action->text() != window.recordingActionText());
      QVERIFY(action->text() != MainWindow::tr("Application settings…"));
      QVERIFY(action->text() != MainWindow::tr("Auto play"));
      QVERIFY(action->text() != MainWindow::tr("Display"));
      QVERIFY(!action->text().startsWith(MainWindow::tr("Take screenshot\t%1").arg("")));
    }
    window.openPreviewAction_->trigger();
    QCOMPARE(window.previews_.size(), 1);
    auto* preview = qobject_cast<MainWindow*>(*window.previews_.begin());
    QVERIFY(preview);
    auto prefs = window.settings_->values();
    prefs.showFps = false;
    prefs.showVideoInfo = true;
    QVERIFY(window.settings_->save(prefs).isEmpty());
    QVERIFY(preview->showVideoInfo_ && !preview->showFps_);
    preview->volumeSlider_->setValue(12);
    QVERIFY(window.volumeSlider_->value() != 12);
    preview->close();
    QTRY_VERIFY(window.previews_.isEmpty());
    move(speaker);
    QTRY_VERIFY(volume->isVisible());
    QTest::mousePress(volume, Qt::LeftButton, {}, volume->rect().center());
    QVERIFY(volume->isSliderDown());
    QEvent deactivate(QEvent::WindowDeactivate);
    QCoreApplication::sendEvent(&window, &deactivate);
    QVERIFY(!volume->isSliderDown() && !volume->isVisible());
    QTest::mouseRelease(volume, Qt::LeftButton, {}, volume->rect().center());
    const auto previous = volume->value();
    QTest::keyClick(speaker, Qt::Key_Up);
    QCOMPARE(volume->value(), previous + 5);
    QVERIFY(volume->isVisible());
    window.showEmptyMediaState();
    QVERIFY(!volume->isVisible());
    window.close();
  }

  void playbackArrowFocus() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    MainWindow window;
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    window.togglePlaylistPanel();
    window.playlistPanel_->focusSearch();
    window.openMediaFiles({media.filePath("红色.mp4"), media.filePath("蓝色.mp4")});
    auto* progress = window.positionSlider_;
    QTRY_VERIFY(window.canCaptureVideoFrame() && progress->maximum() == 20000);
    auto* handle = window.windowHandle();
    QTest::keyClick(handle, Qt::Key_Right);
    QCOMPARE(progress->value(), 5000);
    progress->setFocus();
    QTest::keyClick(handle, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(progress->value(), 15000);
    QTest::keyClick(handle, Qt::Key_Left);
    QCOMPARE(progress->value(), 10000);
    QTest::keyClick(handle, Qt::Key_Up);
    QCOMPARE(window.engine_.volume(), 5);
    QVERIFY(window.volumeNotice_->isVisible());

    window.playlistPanel_->focusSearch();
    auto* search = window.playlistPanel_->findChild<QLineEdit*>("mediaSearch");
    QVERIFY(search && search->hasFocus());
    search->setText("mp4");
    QTest::keyClick(handle, Qt::Key_Left);
    QCOMPARE(search->cursorPosition(), 2);
    QTest::keyClick(handle, Qt::Key_Up);
    QCOMPARE(window.engine_.volume(), 5);
    QCOMPARE(progress->value(), 10000);

    auto* list = window.playlistPanel_->view();
    list->setFocus();
    QTest::keyClick(handle, Qt::Key_Down);
    QCOMPARE(list->currentIndex().row(), 1);
    QCOMPARE(window.engine_.volume(), 5);
    const auto point = list->visualRect(list->currentIndex()).center();
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, point);
    QTest::mouseDClick(list->viewport(), Qt::LeftButton, {}, point);
    QTRY_VERIFY(window.playback_.hasStarted() && window.engine_.isPlaying());
    window.toggleFullScreen();
    QTRY_VERIFY(window.isFullScreen());
    QTest::keyClick(handle, Qt::Key_Down);
    QCOMPARE(window.engine_.volume(), 0);
    window.volumeNotice_->hide();
    QTest::keyClick(handle, Qt::Key_Down);
    QVERIFY(window.volumeNotice_->isVisible());
    QTest::keyClick(handle, Qt::Key_Right);
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.time() >= 4900, 2500);
    QCOMPARE(window.playlistModel_->currentIndex(), 1);
  }

  void playbackTrackMenus() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto submenu = [](AppMenu& menu, const QString& title) -> QMenu* {
      for (auto* action : menu.actions())
        if (action->text() == title) return action->menu();
      return nullptr;
    };
    const QString audioTitle = MainWindow::tr("Audio track");
    const QString subtitleTitle = MainWindow::tr("Subtitles");
    const QString loadText = MainWindow::tr("Load subtitle file…");
    window.openMediaFiles({media.filePath("tracks.mkv")});
    QTRY_VERIFY(window.canCaptureVideoFrame());
    AppMenu paused;
    window.populateVideoMenu(paused);
    QVERIFY(!submenu(paused, audioTitle));
    auto* load = submenu(paused, subtitleTitle);
    QVERIFY(load && load->actions().size() == 1);
    QCOMPARE(load->actions().first()->text(), loadText);

    window.playCurrent();
    using Track = VideoEngine::TrackType;
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.isPlaying() &&
                             window.engine_.tracks(Track::Audio).size() >= 3 &&
                             window.engine_.tracks(Track::Subtitle).size() >= 2, 8000);
    AppMenu playing;
    window.populateVideoMenu(playing);
    auto* audio = submenu(playing, audioTitle);
    auto* subtitles = submenu(playing, subtitleTitle);
    QVERIFY(audio && subtitles);
    const auto choices = window.engine_.tracks(Track::Audio);
    QCOMPARE(audio->actions().size(), choices.size());
    QCOMPARE(subtitles->actions().last()->text(), loadText);
    audio->actions().last()->trigger();
    QTRY_COMPARE(window.engine_.selectedTrack(Track::Audio), choices.last().id);
    window.close();
  }

  void playbackRateControl() {
    if (qEnvironmentVariableIsEmpty("ASTERVIEWX_TEST_MEDIA"))
      QSKIP("Run tests/make_media.py for fixtures");
    const QDir fixtures(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.resize(window.minimumSize());
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* menu = window.playbackRateMenu_;
    QVERIFY(!window.controls_->isVisible());
    window.openMediaFiles({fixtures.absoluteFilePath("红色.mp4")});
    QTRY_VERIFY(window.canCaptureVideoFrame());
    window.showControlsTemporarily();
    QTRY_VERIFY(window.controls_->isVisible());
    QVERIFY(menu->actions().at(2)->isChecked());
    const QString screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    window.togglePlaylistPanel();
    window.resize(window.minimumSize());
    window.setVideoTimeline(7200000, 7325000);
    QTest::qWait(350);
    if (!screenshots.isEmpty())
      QVERIFY(window.grab().save(QDir(screenshots).filePath("speed-narrow.png")));
    QVERIFY(window.playlistPanel_->isVisible());
    QVERIFY(window.controls_->rect().contains(window.muteButton_->geometry()));
    QVERIFY(window.timeLabel_->width() >=
            window.timeLabel_->fontMetrics().horizontalAdvance(window.timeLabel_->text()));
    QVERIFY(window.timeLabel_->geometry().right() < window.positionSlider_->geometry().left());
    QVERIFY(window.positionSlider_->geometry().right() < window.muteButton_->geometry().left());
    window.updateTimelinePreview(window.positionSlider_->width());
    QTRY_VERIFY(window.timelinePreview_->isVisible());
    QVERIFY(window.timelinePreviewTime_->text().contains("02:02:05"));
    QVERIFY(window.timelinePreviewTime_->contentsRect().width() >=
            window.timelinePreviewTime_->fontMetrics().horizontalAdvance(window.timelinePreviewTime_->text()));
    window.hideTimelinePreview();
    AppMenu context(&window);
    window.populateVideoMenu(context);
    auto* full = context.actions().last();
    QCOMPARE(full->text(), MainWindow::tr("Full screen"));
    full->trigger();
    QTRY_VERIFY(window.isFullScreen());
    AppMenu fullContext(&window);
    window.populateVideoMenu(fullContext);
    QCOMPARE(fullContext.actions().last()->text(), MainWindow::tr("Exit full screen"));
    QTest::keyClick(&window, Qt::Key_Escape);
    QTRY_VERIFY(!window.isFullScreen());
    window.togglePlaylistPanel();
    QVERIFY(!window.playlistPanel_->isVisible());
    window.resize(window.minimumSize());
    window.setVideoTimeline(0, 20000);
    QCoreApplication::processEvents();

    const auto actions = menu->actions();
    const QList<float> rates{0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f};
    QCOMPARE(actions.size(), rates.size());
    const auto openMenu = [&] {
      context.popup(window.mapToGlobal(QPoint(24, 50)));
      context.setActiveAction(menu->menuAction());
      QTest::keyClick(&context, Qt::Key_Right);
    };
    const auto choose = [menu](QAction* action) {
      if (!QTest::qWaitForWindowExposed(menu, 2000)) return false;
      const auto center = menu->actionGeometry(action).center();
      QTest::mouseMove(menu->windowHandle(), center);
      QTest::mouseClick(menu->windowHandle(), Qt::LeftButton, {}, center);
      return !menu->isVisible() && action->isChecked();
    };
    for (int i = 0; i < rates.size(); ++i) {
      openMenu();
      QTRY_VERIFY(menu->isVisible());
      auto* action = actions.at(i);
      QCOMPARE(action->text(), QString("%1×").arg(rates.at(i)));
      QVERIFY(choose(action));
      QCOMPARE(window.engine_.playbackRate(), rates.at(i));
      QVERIFY(menu->title().contains(action->text()));
      for (auto* option : actions) QCOMPARE(option->isChecked(), option == action);
      QVERIFY(!window.engine_.isPlaying());
    }
    openMenu();
    QVERIFY(choose(actions.at(2)));
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.playback_.hasStarted() && window.engine_.isPlaying(), 8000);
    openMenu();
    QVERIFY(choose(actions.last()));
    QVERIFY(window.engine_.isPlaying());
    openMenu();
    QTRY_VERIFY(menu->isVisible());
    window.controlsIdleTimeMs_ = 3000;
    window.updateControlsVisibility();
    QCOMPARE(window.controlsIdleTimeMs_, 0);
    if (!screenshots.isEmpty()) {
      QVERIFY(window.grab().save(QDir(screenshots).filePath("speed-player.png")));
      QVERIFY(menu->grab().save(QDir(screenshots).filePath("speed-menu.png")));
    }
    QTest::keyClick(menu, Qt::Key_Escape);
    QTRY_VERIFY(!menu->isVisible());
    QTest::keyClick(&context, Qt::Key_Escape);
    QCOMPARE(window.engine_.playbackRate(), 2.0f);

    // Compare the VLC media clock against wall time on both sides of a live change.
    for (float rate : {2.0f, 0.5f}) {
      if (rate == 0.5f) {
        AppMenu context;
        window.addPlaybackMenus(context);
        QVERIFY(context.actions().contains(menu->menuAction()));
        context.popup(window.mapToGlobal(QPoint(24, 80)));
        context.setActiveAction(menu->menuAction());
        QTest::keyClick(&context, Qt::Key_Right);
        QTRY_VERIFY(menu->isVisible());
        QVERIFY(choose(actions.first()));
        QVERIFY(menu->title().contains("0.5×"));
      }
      QVERIFY(window.engine_.isPlaying());
      const qint64 settling = window.engine_.time();
      QTRY_VERIFY_WITH_TIMEOUT(window.engine_.time() > settling + 200, 3000);
      const qint64 start = window.engine_.time();
      QElapsedTimer clock;
      clock.start();
      QTRY_VERIFY_WITH_TIMEOUT(window.engine_.time() >= start + 1500 * rate, 3500);
      const double actual = double(window.engine_.time() - start) / clock.elapsed();
      qInfo() << "Playback rate requested" << rate << "measured" << actual;
      QVERIFY(qAbs(actual - rate) < rate * 0.20);
    }
    window.engine_.pause();
    QTRY_VERIFY(!window.engine_.isPlaying());
    window.showControlsTemporarily();
    openMenu();
    QTRY_VERIFY(menu->isVisible());
    QVERIFY(choose(actions.at(3)));
    QVERIFY(menu->title().contains("1.25×"));
    QVERIFY(!window.engine_.isPlaying());
    QTRY_COMPARE(QSettings().value("player/rate").toFloat(), 1.25f);
    window.close();
    MainWindow restored;
    QCOMPARE(restored.engine_.playbackRate(), 1.25f);
    QVERIFY(restored.playbackRateMenu_->actions().at(3)->isChecked());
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
    QVERIFY(window.playButton_->isVisible());
    QVERIFY(!window.fpsLabel_->isVisible());
    QVERIFY(window.controls_->rect().contains(window.playButton_->geometry()));
    if (!screenshots.isEmpty())
      QVERIFY(window.grab().save(QDir(screenshots).filePath("player.png")));
    window.playCurrent();
    QTRY_VERIFY_WITH_TIMEOUT(window.playback_.hasStarted(), 8000);
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.isPlaying(), 5000);
    QTRY_COMPARE(window.videoStack_->currentWidget(), static_cast<QWidget*>(window.yuvWidget_));
    QTRY_VERIFY(window.yuvWidget_->isValid());
    QTRY_VERIFY(solid(window.yuvWidget_->grabFramebuffer(), 0));
    QTRY_VERIFY(window.fpsLabel_->isVisible());
    window.seekBy(10000);
    QTRY_VERIFY(window.engine_.time() >= 9500);
    const auto position = window.positionSlider_->value();
    auto preferences = window.settings_->values();
    preferences.nativeRenderer = true;
    QVERIFY(window.settings_->save(preferences).isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.renderMode() == VideoEngine::RenderMode::NativeWindow &&
                                 window.playback_.hasStarted() && window.engine_.isPlaying(),
                             8000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(window.engine_.time() - position) <= 1800, 3000);
    QCOMPARE(window.videoStack_->currentWidget(), window.nativeWidget_);
    QVERIFY(!window.fpsLabel_->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(solid(window.currentVideoFrame(), 0), 5000);
    window.togglePlayback();
    QTRY_VERIFY(!window.engine_.isPlaying());
    const auto pausedAt = window.positionSlider_->value();
    preferences.nativeRenderer = false;
    QVERIFY(window.settings_->save(preferences).isEmpty());
    QTRY_VERIFY(window.canCaptureVideoFrame());
    QVERIFY(!window.engine_.isPlaying());
    QVERIFY(qAbs(window.positionSlider_->value() - pausedAt) < 350);
    window.togglePlayback();
    QTRY_VERIFY_WITH_TIMEOUT(window.engine_.renderMode() == VideoEngine::RenderMode::OpenGL &&
                                 window.playback_.hasStarted() && window.engine_.isPlaying(),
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

#ifdef Q_OS_MACOS
  void screenshotAcrossDisplays() {
    if (QGuiApplication::platformName() != "cocoa" ||
        !QCoreApplication::arguments().contains("screenshotAcrossDisplays"))
      QSKIP("Run screenshotAcrossDisplays explicitly on an extended macOS desktop");
    if (__builtin_available(macOS 10.15, *)) {
      if (!CGPreflightScreenCaptureAccess()) QSKIP("Requires existing screen recording permission");
    }
    auto* primary = QGuiApplication::primaryScreen();
    QVERIFY(primary);
    auto screens = primary->virtualSiblings();
    if (screens.size() != 2 && screens.size() != 3) QSKIP("Requires two or three extended displays");
    screens.removeAll(primary);
    screens.prepend(primary);
    // In the fractional-scale fixtures one auxiliary screen has a Qt
    // override. Measure its expected position relative to the shared
    // corner, or the start of its overlap with the main display.
    QVector<QRect> layout;
    for (auto* screen : screens) {
      auto rect = screen->geometry();
      const auto scale = macTestScale(screen);
      if (scale != 1) {
        const auto origin = rect.topLeft();
        QPoint anchor(qMax(0, origin.x()), qMax(0, origin.y()));
        if (screens.size() == 3) {
          QRect joint(origin, origin + QPoint(qRound(rect.width() * scale), qRound(rect.height() * scale)));
          for (auto* other : screens)
            if (other != screen) joint &= other->geometry().adjusted(0, 0, 1, 1);
          if (joint.size() == QSize(1, 1)) anchor = joint.topLeft();
        }
        rect.moveTopLeft(anchor + (origin - anchor) / scale);
      }
      layout.append(rect);
    }
    const auto screenIndex = [&](QPoint point) {
      for (int i = 0; i < layout.size(); ++i)
        if (layout[i].contains(point)) return i;
      return -1;
    };
    int rootIndex = 0;
    const auto globalPoint = [&](QPoint point) {
      int i = screenIndex(point);
      if (i < 0) i = rootIndex;
      return point - layout[i].topLeft() + screens[i]->geometry().topLeft();
    };
    bool rising = false;
    const auto area = screenshotTestArea(layout, rising);
    QVERIFY2(!area.isEmpty(), "No usable drag spanning every display");

    MainWindow window;
    TestCard cards[3];
    const QColor colors[] = {Qt::red, Qt::green, Qt::blue};
    const int channels[] = {0, screens.size() == 2 ? 2 : 1, 2};
    qreal scale = 1;
    for (int i = 0; i < screens.size(); ++i) {
      auto* screen = screens[i];
      scale = qMax(scale, screen->devicePixelRatio());
      qInfo() << "Display" << i << screen->geometry() << screen->devicePixelRatio();
      auto* card = &cards[i];
      card->color = colors[channels[i]];
      card->blueStrip = false;
      card->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
      disableTestWindowAnimation(card->winId());
      card->windowHandle()->setScreen(screen);
      const auto center = globalPoint(area.intersected(layout[i]).center());
      const QRect patch(center - QPoint(82, 70), QSize(164, 140));
      card->setGeometry(patch.intersected(screen->geometry()));
      card->show();
      card->raise();
      QVERIFY(QTest::qWaitForWindowExposed(card));
      QVERIFY(card->geometry().contains(center));
    }
    QTest::qWait(120);  // Allow WindowServer to composite the cards before the grab.
    const auto cleanup = qScopeGuard([&] { window.capture_.cancelSelection(); });
    // A failed native grab opens a modal warning inside the deferred capture.
    QTimer::singleShot(2000, &window, [] {
      if (auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
        qWarning() << warning->text();
        warning->reject();
      }
    });
    window.takeScreenShot();
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay(), 3000);
    auto* overlay = window.capture_.overlay();
    rootIndex = screens.indexOf(overlay->windowHandle()->screen());
    QVERIFY(rootIndex >= 0);
    // Observe the final image and global rectangle without pinning, saving or copying.
    QVERIFY(disconnect(overlay, nullptr, &window, nullptr));
    QSignalSpy pins(overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    auto views = overlay->findChildren<QWidget*>("screenshotSurface");
    views.prepend(overlay);
    auto* bar = overlay->findChild<ScreenshotToolbar*>();
    QVERIFY(bar);
    auto* grip = bar->findChild<QWidget*>("shotGrip");
    auto* mosaic = bar->findChild<QPushButton*>("shot-mosaic");
    auto* pin = bar->findChild<QPushButton*>("shot-pin");
    auto* label = overlay->findChild<QLabel*>("selectionSize");
    QVERIFY(grip && mosaic && pin && label);
    const auto center = [](QWidget* button) { return button->mapToGlobal(button->rect().center()); };
    const auto bounds = [](QWidget* widget) { return QRect(widget->mapToGlobal(QPoint()), widget->size()); };
    QCOMPARE(views.size(), screens.size());
    for (auto* view : views) {
      QTRY_VERIFY_WITH_TIMEOUT(screenshotCoversDock(view->winId()), 1000);
      QVERIFY(screenshotPanelMatchesDisplay(view->winId(), view->contentsMargins().top()));
    }
    qInfo() << "Selection" << area << "expected pixels" << area.size() * scale;
    for (const bool reverse : {false, true}) {
      auto start = globalPoint(rising ? area.bottomLeft() : area.topLeft());
      auto end = globalPoint(rising ? area.topRight() : area.bottomRight());
      if (reverse) qSwap(start, end);
      QWidget *origin = nullptr, *destination = nullptr;
      for (auto* view : views) {
        if (view->geometry().contains(start)) origin = view;
        if (view->geometry().contains(end)) destination = view;
      }
      QVERIFY(origin && destination && origin != destination);
      dragOnMac(origin->winId(), start, end);
      QTRY_COMPARE_WITH_TIMEOUT(overlay->selection().size(), area.size(), 1000);
      QVERIFY(bar->isVisible() && label->isVisible());
      QVERIFY(bar->window()->contentsRect().contains(bar->geometry()));
      QVERIFY(label->window()->contentsRect().contains(label->geometry()));
      QVERIFY(!bounds(bar).intersects(bounds(label)));
      if (!rising && screens.size() == 2)
        QVERIFY(bar->window()->geometry().contains(globalPoint(area.bottomRight())));
      if (!reverse) {
        // Exercise the controls at their new global positions after dragging
        // the grip through the seam into a window with a different scale.
        // Visit the initial host last to include a round trip.
        auto hosts = views;
        hosts.removeAll(bar->window());
        hosts.append(bar->window());
        for (auto* host : hosts) {
          QTest::keyClick(origin, Qt::Key_R);
          QCOMPARE(bar->tool(), ScreenshotEditor::Rectangle);
          const auto target = host->geometry().topLeft() + QPoint(48, 102);
          dragOnMac(bar->window()->winId(), center(grip), target);
          QTRY_COMPARE_WITH_TIMEOUT(bar->parentWidget(), host, 1000);
          QCOMPARE(center(grip), target);
          QCOMPARE(bar->devicePixelRatioF(), host->devicePixelRatioF());
          QTRY_COMPARE_WITH_TIMEOUT(QApplication::widgetAt(center(mosaic)), mosaic, 1000);
          dragOnMac(host->winId(), center(mosaic), center(mosaic));
          QTRY_COMPARE_WITH_TIMEOUT(bar->tool(), ScreenshotEditor::Mosaic, 1000);
          QCOMPARE(bar->parentWidget(), host);
          QCOMPARE(center(grip), target);
          QVERIFY(host->contentsRect().contains(bar->geometry()));
          QVERIFY(!bounds(bar).intersects(bounds(label)));
        }
        QTRY_COMPARE_WITH_TIMEOUT(QApplication::widgetAt(center(pin)), pin, 1000);
        dragOnMac(bar->window()->winId(), center(pin), center(pin));
      } else {
        QTest::keyClick(origin, Qt::Key_T, Qt::ControlModifier);
      }
      QTRY_COMPARE_WITH_TIMEOUT(pins.size(), 1, 1000);
      if (!reverse) QTest::keyClick(origin, Qt::Key_V);
      const auto result = pins.takeFirst();
      QCOMPARE(result.at(1).toRect(), QRect(globalPoint(area.topLeft()), area.size()));
      const auto image = result.first().value<QImage>();
      QCOMPARE(image.size(), area.size() * scale);
      for (auto point : {area.topLeft(), area.topRight(), area.bottomLeft(), area.bottomRight()}) {
        if (screenIndex(point) < 0)
          QCOMPARE(image.pixelColor((point - area.topLeft()) * scale), QColor(Qt::black));
      }
      for (int i = 0; i < screens.size(); ++i) {
        const auto center = area.intersected(layout[i]).center() - area.topLeft();
        QVERIFY(solid(image.pixelColor(center * scale), channels[i]));
      }
      QTest::mouseClick(origin, Qt::RightButton, {}, origin->mapFromGlobal(start));
      QVERIFY(overlay->selection().isEmpty());
    }
    QSignalSpy cancelled(overlay, &ScreenSelectionOverlay::cancelled);
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_DISPLAY_REMOVAL")) {
      QTRY_COMPARE_WITH_TIMEOUT(cancelled.size(), 1, 10000);
    } else {
      QTest::keyClick(views.last(), Qt::Key_Escape);
      QCOMPARE(cancelled.size(), 1);
    }
    for (auto* view : views) QVERIFY(!view->isVisible());
  }

  void screenshotKeepsOtherAppActive() {
    if (QGuiApplication::platformName() != "cocoa") QSKIP("Requires native macOS windows");
    const auto native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([native] {
      QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native);
    });
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QProcess target;
    target.start(QCoreApplication::applicationFilePath(), {"--hotkey-target", "Screenshot test"});
    const auto cleanup = qScopeGuard([&] {
      target.terminate();
      target.waitForFinished(2000);
    });
    QVERIFY(target.waitForStarted());
    QTRY_COMPARE(qApp->applicationState(), Qt::ApplicationInactive);
    QTRY_COMPARE(frontmostProcessId(), target.processId());
    QSignalSpy states(qApp, &QGuiApplication::applicationStateChanged);

    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size(), QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    const auto start = [&] {
      window.capture_.createOverlay();
      auto* overlay = window.capture_.overlay();
      overlay->beginScreenshot(screen, surface, false);
      return overlay;
    };
    auto* overlay = start();
    QVERIFY(QTest::qWaitForWindowExposed(overlay));
    QTRY_VERIFY(macWindowHasKeyboardFocus(overlay->winId()));
    // A hidden tool panel can be key and exposed in Qt without receiving clicks.
    QTRY_VERIFY_WITH_TIMEOUT(screenshotCoversDock(overlay->winId()), 1000);
    QCOMPARE(frontmostProcessId(), target.processId());
    drag(overlay, {40, 60}, {300, 240});
    QTest::keyClick(overlay, Qt::Key_Escape);
    QVERIFY(!window.capture_.overlay());
    QTest::qWait(150);  // Cocoa delivers process activation asynchronously.
    QVERIFY(window.isVisible());
    QVERIFY(states.isEmpty());
    QCOMPARE(qApp->applicationState(), Qt::ApplicationInactive);
    QCOMPARE(frontmostProcessId(), target.processId());

    for (const bool save : {true, false}) {
      if (!save) window.hide();
      const bool playerVisible = window.isVisible();
      overlay = start();
      QTRY_VERIFY_WITH_TIMEOUT(screenshotCoversDock(overlay->winId()), 1000);
      drag(overlay, {40, 60}, {300, 240});
      // Simulate the process activation caused by a physical mouse click.
      // QTest sends events directly to the widget, bypassing WindowServer.
      overlay->raise();
      QTRY_COMPARE(frontmostProcessId(), QCoreApplication::applicationPid());
      if (save) {
        const auto path = profile_.filePath("background-shot.png");
        answerFileDialog(path);
        QTest::keyClick(overlay, Qt::Key_S, Qt::ControlModifier);
        QVERIFY(!QImage(path).isNull());
      } else {
        QTest::keyClick(overlay, Qt::Key_Escape);
      }
      QVERIFY(!window.capture_.overlay());
      QTRY_COMPARE(frontmostProcessId(), target.processId());
      QCOMPARE(window.isVisible(), playerVisible);
    }
  }

  void screenshotDockCoverage() {
    if (QGuiApplication::platformName() != "cocoa") QSKIP("Requires native macOS windows");
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size(), QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    ScreenSelectionOverlay overlay;
    overlay.beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    QTRY_VERIFY_WITH_TIMEOUT(screenshotCoversDock(overlay.winId()), 500);
    const auto end = overlay.rect().bottomRight();
    drag(&overlay, end - QPoint(159, 99), end);
    QCOMPARE(overlay.selection(), QRect(end - QPoint(159, 99), QSize(160, 100)));
    QVERIFY(screenshotCoversDock(overlay.winId()));
    bool loweredForSave = false;
    connect(&overlay, &ScreenSelectionOverlay::screenshotSaveAsRequested, &overlay,
            [&] { loweredForSave = !screenshotCoversDock(overlay.winId()); });
    QTest::keyClick(&overlay, Qt::Key_S, Qt::ControlModifier);
    QVERIFY(loweredForSave);
    QVERIFY(screenshotCoversDock(overlay.winId()));
    QTest::keyClick(&overlay, Qt::Key_Escape);
    QVERIFY(!overlay.isVisible());
  }

  void screenshotAutoSelection() {
    if (QGuiApplication::platformName() != "cocoa") QSKIP("Requires native macOS windows");
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QPoint origin = screen->geometry().topLeft();
    QWidget first(nullptr, Qt::FramelessWindowHint);
    QWidget second(nullptr, Qt::FramelessWindowHint);
    first.setGeometry(QRect(80, 90, 360, 270).translated(origin));
    second.setGeometry(QRect(210, 160, 290, 220).translated(origin));
    // Snapshot stable window bounds, not a frame of the macOS opening animation.
    disableTestWindowAnimation(first.winId());
    disableTestWindowAnimation(second.winId());
    first.show();
    first.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&first));
    second.show();
    second.raise();
    second.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&second));

    // A transparent HUD covering the screen must not win every hit test.
    QWidget hud(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    hud.setAttribute(Qt::WA_TranslucentBackground);
    hud.setAttribute(Qt::WA_ShowWithoutActivating);
    hud.setGeometry(screen->geometry());
    disableTestWindowAnimation(hud.winId());
    hud.show();
    QVERIFY(QTest::qWaitForWindowExposed(&hud));

    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    ScreenSelectionOverlay overlay;
    overlay.beginScreenshot(screen, surface);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    auto* picker = overlay.findChild<ScreenshotPicker*>();
    QVERIFY(picker);
    // WindowServer can include a one-point border outside Qt's frame.
    const auto matchesFrame = [](QRect actual, QRect frame) {
      return actual.contains(frame.adjusted(1, 1, -1, -1)) &&
             frame.adjusted(-1, -1, 1, 1).contains(actual);
    };
    const QRect back = first.frameGeometry().translated(-origin);
    const QRect expectedFront = second.frameGeometry().translated(-origin);
    const QPoint overlap = back.intersected(expectedFront).center();
    QTest::mouseMove(overlay.windowHandle(), back.topLeft() + QPoint(20, 20));
    QVERIFY(matchesFrame(overlay.hoverRect_, back));
    QTest::mouseMove(overlay.windowHandle(), overlap);
    const QRect front = overlay.hoverRect_;
    QVERIFY(matchesFrame(front, expectedFront));
    const auto dimensions = QString("%1 × %2 pt").arg(front.width()).arg(front.height());
    QVERIFY(overlay.sizeLabel_->text().contains(dimensions));
    QVERIFY(picker->windowOnly());
    QVERIFY(!overlay.screenshotTools_->isVisible());
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, overlap);
    QCOMPARE(overlay.selection(), front);
    QCOMPARE(overlay.sizeLabel_->text(), dimensions);
    QCOMPARE(overlay.selectionPixels_, QRect(front.topLeft() * 2, front.size() * 2));
    QVERIFY(overlay.screenshotTools_->isVisible());
    QTest::mouseClick(&overlay, Qt::RightButton, {}, overlap);
    QCOMPARE(overlay.hoverRect_, front);
    QVERIFY(!overlay.screenshotTools_->isVisible());
    QTest::keyClick(&overlay, Qt::Key_Tab);
    QVERIFY(!picker->windowOnly());
    QTest::keyClick(&overlay, Qt::Key_Tab);
    QVERIFY(picker->windowOnly());
    drag(&overlay, overlap, overlap + QPoint(35, 25));
    QCOMPARE(overlay.selection(), QRect(overlap, QSize(36, 26)));
  }
#endif

#ifdef Q_OS_WIN
  void screenshotAcrossDisplays() {
    if (QGuiApplication::platformName() != "windows" ||
        !QCoreApplication::arguments().contains("screenshotAcrossDisplays"))
      QSKIP("Run screenshotAcrossDisplays explicitly on an extended Windows desktop");
    const auto screens = QGuiApplication::primaryScreen()->virtualSiblings();
    if (screens.size() < 2 || screens.size() > 3) QSKIP("Requires two or three extended displays");

    QSettings().setValue("clipboard/enabled", false);
    MainWindow window;
    ScrollCard cards[3];
    const QColor colors[] = {Qt::red, Qt::green, Qt::blue};
    QVector<QRect> monitors;
    const auto marker = [](QSize size) {
      return QRect(size.width() * 3 / 4, size.height() / 2, 9, 7);
    };
    for (int i = 0; i < screens.size(); ++i) {
      auto* screen = screens[i];
      auto& card = cards[i];
      card.winId();
      card.windowHandle()->setScreen(screen);
      // Clip the card in native coordinates so neither side paints over
      // the other's last row when the logical size has been rounded.
      card.setGeometry(screen->geometry().adjusted(0, 0, 1, 1));
      const auto pixels = screen->grabWindow(0).size();
      QVERIFY(!pixels.isEmpty());
      card.page = QImage(pixels, QImage::Format_RGB32);
      card.page.fill(colors[i]);
      QPainter(&card.page).fillRect(marker(pixels), Qt::white);
      monitors.append(QRect(screen->geometry().topLeft(), pixels));
      auto mask = CreateRectRgn(0, 0, pixels.width(), pixels.height());
      QVERIFY(mask);
      if (!SetWindowRgn(reinterpret_cast<HWND>(card.winId()), mask, FALSE)) {
        DeleteObject(mask);
        QFAIL("Could not clip the test card");
      }
      card.show();
      card.raise();
      QVERIFY(QTest::qWaitForWindowExposed(&card));
      qInfo() << "Monitor" << i << monitors.last() << "scale" << screen->devicePixelRatio();
    }
    QTest::qWait(120);
    const auto cleanup = qScopeGuard([&] { window.capture_.cancelSelection(); });
    QTimer::singleShot(3000, &window, [] {
      if (auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
        warning->reject();
    });
    window.takeScreenShot();
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay(), 3000);
    auto* overlay = window.capture_.overlay();
    // Inspect the copy signal in memory without writing to disk or the clipboard.
    QVERIFY(disconnect(overlay, nullptr, &window, nullptr));
    QSignalSpy copied(overlay, &ScreenSelectionOverlay::screenshotRequested);
    QCOMPARE(overlay->surfaces_.size(), screens.size());
    QTest::keyClick(overlay, Qt::Key_A, Qt::ControlModifier);
    QTest::qWait(80);

    // The display under the mouse comes first in the overlay, not necessarily
    // first in the OS enumeration.
    QVector<QRect> tiles(screens.size());
    QVector<QWidget*> views(screens.size());
    for (int i = 0; i < screens.size(); ++i) {
      const int id = screens.indexOf(overlay->surfaces_[i].screen);
      QVERIFY(id >= 0 && !views[id]);
      auto* view = overlay->surfaceWindow(i);
      views[id] = view;
      tiles[id] = overlay->desktop_.tile(i);
      QVERIFY(QTest::qWaitForWindowExposed(view));
      QCOMPARE(view->windowHandle()->screen(), screens[id]);
      const auto& frozen = overlay->desktop_.editor(i).image();
      const auto monitor = monitors[id];
      QCOMPARE(frozen.size(), monitor.size());
      QCOMPARE(frozen.pixelColor(frozen.rect().center()), colors[id]);
      const auto patch = marker(monitor.size()).adjusted(-2, -2, 2, 2);
      QCOMPARE(frozen.copy(patch), cards[id].page.copy(patch));
      auto shown = screens[id]->grabWindow(0).toImage().copy(patch);
      shown.setDevicePixelRatio(1);
      QCOMPARE(shown.convertToFormat(QImage::Format_RGB32), frozen.copy(patch));
      const auto hits = [view](QPoint p) {
        return WindowFromPoint({p.x(), p.y()}) == reinterpret_cast<HWND>(view->winId());
      };
      for (auto p : {monitor.topLeft(), monitor.topRight(), monitor.bottomLeft(), monitor.bottomRight()})
        QVERIFY(hits(p));
      QVERIFY(!hits({monitor.right() + 1, monitor.center().y()}));
      QVERIFY(!hits({monitor.center().x(), monitor.bottom() + 1}));
    }
    QTest::mouseClick(overlay, Qt::RightButton, {}, {32, 32});
    QVERIFY(overlay->selection().isEmpty());

    // Send messages only to the initiating HWND, just as for a captured
    // mouse. Let the Windows platform plugin convert native coordinates.
    const auto send = [](QWidget* view, UINT message, QPoint native) {
      const auto hwnd = reinterpret_cast<HWND>(view->winId());
      POINT point{native.x(), native.y()};
      QVERIFY(ScreenToClient(hwnd, &point));
      SendMessageW(hwnd, message, message == WM_LBUTTONUP ? 0 : MK_LBUTTON,
                   MAKELPARAM(point.x, point.y));
      QCoreApplication::processEvents();
    };
    const auto nativePoint = [&](int id, QPoint canvas) {
      return monitors[id].topLeft() + (canvas - tiles[id].topLeft()) * screens[id]->devicePixelRatio();
    };
    int seams = 0;
    for (int i = 0; i < screens.size(); ++i) {
      for (int j = 0; j < screens.size(); ++j) {
        if (i == j) continue;
        // Visit each native seam once, from its left or upper display.
        const bool horizontal = monitors[i].right() + 1 == monitors[j].left();
        const QPoint step = horizontal ? QPoint(1, 0) : QPoint(0, 1);
        if (!monitors[i].translated(step).intersects(monitors[j])) continue;
        const auto joint = tiles[i].adjusted(0, 0, 1, 1) & tiles[j].adjusted(0, 0, 1, 1);
        QVERIFY(!joint.isEmpty());
        QCOMPARE(horizontal ? joint.width() : joint.height(), 1);
        // Short seams leave empty corners. Choose the diagonal that starts
        // and ends on the screens and check black padding in the result.
        const QRect area(joint.center() - QPoint(64, 64), QSize(128, 128));
        auto from = area.topLeft(), to = area.bottomRight();
        if (!tiles[i].contains(from) || !tiles[j].contains(to)) {
          from = horizontal ? area.bottomLeft() : area.topRight();
          to = horizontal ? area.topRight() : area.bottomLeft();
        }
        QVERIFY(tiles[i].contains(from) && tiles[j].contains(to));
        qreal scale = 1;
        for (int k = 0; k < screens.size(); ++k)
          if (tiles[k].intersects(area)) scale = qMax(scale, screens[k]->devicePixelRatio());
        QImage expected(area.size() * scale, QImage::Format_RGB32);
        expected.fill(Qt::black);
        for (int k = 0; k < screens.size(); ++k) {
          const auto part = tiles[k].intersected(area).translated(-area.topLeft());
          if (part.isEmpty()) continue;
          const auto first = part.topLeft() * scale;
          const auto limit = (part.bottomRight() + QPoint(1, 1)) * scale;
          QPainter(&expected).fillRect(QRect(first, QSize(limit.x() - first.x(), limit.y() - first.y())),
                                       colors[k]);
        }
        const auto start = nativePoint(i, from);
        const auto end = nativePoint(j, to);
        for (bool reverse : {false, true}) {
          auto* origin = views[reverse ? j : i];
          send(origin, WM_LBUTTONDOWN, reverse ? end : start);
          if (reverse) {
            // On a scaled monitor this pixel can round into the logical gap.
            auto last = start;
            if (horizontal) last.setX(monitors[i].right());
            else last.setY(monitors[i].bottom());
            send(origin, WM_MOUSEMOVE, last);
            QCOMPARE(horizontal ? overlay->selection().left() : overlay->selection().top(),
                     horizontal ? tiles[i].right() : tiles[i].bottom());
          }
          send(origin, WM_MOUSEMOVE, reverse ? start : end);
          send(origin, WM_LBUTTONUP, reverse ? start : end);
          QCOMPARE(overlay->selection(), area);
          QTest::keyClick(origin, Qt::Key_Return);
          QCOMPARE(copied.size(), 1);
          QCOMPARE(copied.takeFirst().first().value<QImage>(), expected);
          QTest::mouseClick(origin, Qt::RightButton, {}, {32, 32});
          QVERIFY(overlay->selection().isEmpty());
        }
        ++seams;
      }
    }
    QVERIFY(seams >= screens.size() - 1);
    QTest::keyClick(views.last(), Qt::Key_Escape);
    for (auto* view : views) QVERIFY(!view->isVisible());
  }

  void screenshotNativeScale() {
    if (QGuiApplication::platformName() != "windows" ||
        !QCoreApplication::arguments().contains("screenshotNativeScale") ||
        QGuiApplication::screens().size() != 1)
      QSKIP("Run screenshotNativeScale explicitly on a single Windows display");
    QSettings().setValue("clipboard/enabled", false);
    MainWindow window;
    auto* screen = QGuiApplication::primaryScreen();
    const QSize pixels(GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    const QRect logical(QPoint(), pixels / screen->devicePixelRatio());
    ScrollCard card;
    card.page = QImage(pixels, QImage::Format_RGB32);
    card.page.fill(QColor("#314161"));
    QPainter painter(&card.page);
    QVector<QPoint> targets;
    for (int x : {1, 3, 5, 7}) {
      for (int y : {1, 3, 5, 7}) {
        const QPoint point(pixels.width() * x / 8, pixels.height() * y / 8);
        targets.append(point);
        painter.fillRect(QRect(point, QSize(13, 9)), QColor(45 + 20 * x, 75 + 20 * y, 120));
      }
    }
    painter.end();
    card.setGeometry(logical);
    card.show();
    card.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&card));
    QTest::qWait(100);
    emit window.settings_->screenshotRequested();
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay(), 1500);
    auto* overlay = window.capture_.overlay();
    QVERIFY(QTest::qWaitForWindowExposed(overlay));
    const auto frozen = overlay->editor_.image();
    QCOMPARE(frozen.size(), pixels);
    for (auto point : targets) QCOMPARE(frozen.pixelColor(point), card.page.pixelColor(point));
    for (bool stale : {false, true}) {
      if (stale) {
        // Reproduce a physical screen size reported as a logical window size.
        window.capture_.createOverlay();
        overlay = window.capture_.overlay();
        auto shot = frozen;
        shot.setDevicePixelRatio(screen->devicePixelRatio());
        overlay->beginDesktopScreenshot({{screen, QRect(QPoint(), pixels), shot}});
        QVERIFY(QTest::qWaitForWindowExposed(overlay));
      }
      auto* loupe = overlay->findChild<QWidget*>("screenshotLoupe");
      QVERIFY(loupe);
      loupe->hide();
      overlay->hoverRect_ = logical;
      overlay->repaint();
      QTest::qWait(60);
      RECT native{};
      QVERIFY(GetWindowRect(reinterpret_cast<HWND>(overlay->winId()), &native));
      QCOMPARE(QSize(native.right - native.left, native.bottom - native.top), pixels);
      QCOMPARE(overlay->geometry(), logical);
      const auto shown = screen->grabWindow(0).toImage();
      QCOMPARE(shown.size(), pixels);
      for (auto point : targets) {
        QCOMPARE(shown.pixelColor(point), frozen.pixelColor(point));
        QCOMPARE(shown.pixelColor(point - QPoint(1, 1)), frozen.pixelColor(point - QPoint(1, 1)));
      }
      const QRect area(logical.center(), QSize(160, 100));
      drag(overlay, area.topLeft(), area.bottomRight());
      const auto scale = screen->devicePixelRatio();
      QCOMPARE(overlay->selectedImage(), frozen.copy(QRect(area.topLeft() * scale, area.size() * scale)));
      QTest::keyClick(overlay, Qt::Key_Escape);
      QVERIFY(!window.capture_.overlay());
    }
  }

  void screenshotAutoSelection() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QProcess target;
    target.start(QCoreApplication::applicationFilePath(), QStringList{"--target-surface"});
    const auto close = qScopeGuard([&] {
      target.terminate();
      if (!target.waitForFinished(1500)) target.kill();
    });
    QVERIFY(target.waitForStarted());
    QVERIFY(target.waitForReadyRead(5000));
    const auto reply = target.readLine().trimmed();
    const auto parts = reply.split(' ');
    QCOMPARE(parts.size(), 4);
    const QRect frame(parts[0].toInt(), parts[1].toInt(), parts[2].toInt(), parts[3].toInt());
    const QRect button(frame.topLeft() + QPoint(58, 106), QSize(175, 44));
    QImage surface(screen->size() * screen->devicePixelRatio(), QImage::Format_RGB32);
    surface.setDevicePixelRatio(screen->devicePixelRatio());
    surface.fill(QColor("#cfd7e8"));
    QPainter painter(&surface);
    painter.fillRect(frame, QColor("#202635"));
    painter.fillRect(button, QColor("#485fdf"));
    painter.setPen(Qt::white);
    auto font = painter.font();
    font.setPixelSize(22);
    painter.setFont(font);
    painter.drawText(frame.adjusted(58, 38, -8, -8), Qt::AlignTop, "AsterViewX");
    font.setPixelSize(15);
    painter.setFont(font);
    painter.drawText(button, Qt::AlignCenter, "Open file");
    painter.end();
    ScreenSelectionOverlay overlay;
    QSignalSpy copies(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(screen, surface);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    auto* picker = overlay.findChild<ScreenshotPicker*>();
    auto* bar = overlay.findChild<ScreenshotToolbar*>();
    QVERIFY(picker && bar && !bar->isVisible());
    const QPoint at = button.center();
    QTest::mouseMove(overlay.windowHandle(), at);
    QTRY_VERIFY_WITH_TIMEOUT(picker->isControl(), 3000);
    const QRect hit = picker->canvasRect();
    qInfo() << "Button target" << hit << "expected" << button;
    QVERIFY((hit.topLeft() - button.topLeft()).manhattanLength() <= 3);
    QVERIFY((hit.bottomRight() - button.bottomRight()).manhattanLength() <= 3);
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty()) {
      QCoreApplication::processEvents();
      QVERIFY(overlay.grab(frame.adjusted(-20, -50, 20, 36))
                  .save(QDir(screenshots).filePath("hover-control.png")));
    }
    QTest::keyClick(&overlay, Qt::Key_Tab);
    QVERIFY(picker->windowOnly() && !picker->isControl());
    QVERIFY((picker->canvasRect().topLeft() - frame.topLeft()).manhattanLength() <= 2);
    QVERIFY((picker->canvasRect().bottomRight() - frame.bottomRight()).manhattanLength() <= 2);
    QTest::keyClick(&overlay, Qt::Key_Tab);
    QCOMPARE(picker->canvasRect(), hit);
    const auto pixels = picker->pixelRect();
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, at);
    QVERIFY(bar->isVisible());
    QCOMPARE(copies.count(), 0);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copies.count(), 1);
    const QImage copy = copies.first().first().value<QImage>();
    surface.setDevicePixelRatio(1);
    QCOMPARE(copy, surface.copy(pixels));
    QTest::mouseClick(&overlay, Qt::RightButton, {}, at);
    QVERIFY(!bar->isVisible());
    QCOMPARE(picker->canvasRect(), hit);
    drag(&overlay, at, at + QPoint(9, 6));
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copies.count(), 2);
    QVERIFY(copies.last().first().value<QImage>().width() < 25);
    QTest::keyClick(&overlay, Qt::Key_Escape);
    QCOMPARE(target.state(), QProcess::Running);
  }
#endif

  void scrollingScreenshotOutput() {
    if (QGuiApplication::platformName() != "offscreen")
      QSKIP("Requires the private offscreen clipboard");
    const auto native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([native] {
      QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native);
    });
    auto* screen = QGuiApplication::primaryScreen();
    auto* clipboard = QApplication::clipboard();
    MainWindow window;
    QImage page(1441, 9123, QImage::Format_RGB32);
    QPainter paint(&page);
    for (int y = 0; y < page.height(); y += 40) {
      paint.fillRect(0, y, page.width(), 40, QColor::fromHsv(y % 360, 160, 240));
      paint.drawText(20, y + 24, QString::number(y));
    }
    paint.end();
    const auto edit = [&] {
      window.capture_.createOverlay();
      auto* overlay = window.capture_.overlay();
      overlay->beginScreenshot(screen, page.copy(0, 0, 1441, 640), false);
      drag(overlay, {30, 45}, {570, 256});
      overlay->reviewScroll(page, ScreenshotOutput::Edit, false);
      return overlay;
    };
    auto* overlay = edit();
    QElapsedTimer clock;
    clock.start();
    QTest::keyClick(overlay, Qt::Key_Return);
    const auto dispatchMs = clock.elapsed();
    QVERIFY(!overlay->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!window.capture_.overlay(), 10000);
    qInfo() << "1441x9123 PNG dispatch ms" << dispatchMs << "completion ms" << clock.elapsed();
    QCOMPARE(clipboard->image().convertToFormat(page.format()), page);
    QDir folder(QSettings().value("paths/pictures").toString() + "/AsterViewX Screenshots");
    const auto files = folder.entryList({"*.png"}, QDir::Files);
    QCOMPARE(files.size(), 1);
    QCOMPARE(QImage(folder.filePath(files.first())).convertToFormat(page.format()), page);
    QCOMPARE(window.imageModel_->rowCount(), 1);

    clipboard->setText("keep");
    overlay = edit();
    answerFileDialog({});
    QTest::keyClick(overlay, Qt::Key_S, Qt::ControlModifier);
    QVERIFY(overlay->isVisible());
    QCOMPARE(overlay, window.capture_.overlay());
    const auto path = profile_.filePath("scroll-output.png");
    answerFileDialog(path);
    QTest::keyClick(overlay, Qt::Key_S, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(!window.capture_.overlay(), 10000);
    QCOMPARE(QImage(path).convertToFormat(page.format()), page);
    QCOMPARE(window.imageModel_->rowCount(), 2);
    QCOMPARE(clipboard->text(), QString("keep"));

    overlay = edit();
    QTimer closeWarning;
    connect(&closeWarning, &QTimer::timeout, this, [] {
      if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) dialog->accept();
    });
    closeWarning.start(40);
    window.capture_.saveLongScreenshot(page, profile_.filePath("missing/image.png"), true);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 3000);
    QCOMPARE(window.capture_.overlay(), overlay);
    QCOMPARE(clipboard->text(), QString("keep"));
    QCOMPARE(window.imageModel_->rowCount(), 2);
    QTest::keyClick(overlay, Qt::Key_Escape);
    QVERIFY(!window.capture_.overlay());
  }

  void scrollingScreenshotNative() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const auto logical = screen->geometry();
    if (logical.width() < 720 || logical.height() < 420) QSKIP("Larger display required");
    const auto cursor = QCursor::pos() - logical.topLeft();
    const QPoint base(qBound(24, cursor.x() - 240, logical.width() - 504) / 8 * 8,
                      qBound(24, cursor.y() - 160, logical.height() - 344) / 8 * 8);
    ScrollCard card;
    card.winId();
    card.windowHandle()->setScreen(screen);
    card.setGeometry(QRect(logical.topLeft() + base, QSize(480, 320)));
    const qreal scale = screen->devicePixelRatio();
    card.page = QImage(card.size() * scale + QSize(0, card.step * 5), QImage::Format_RGB32);
    QRandomGenerator rng(12);
    QPainter paint(&card.page);
    for (int y = 0; y < card.page.height(); y += 29) {
      paint.fillRect(0, y, card.page.width(), 29, QColor::fromHsv(rng.bounded(360), 170, 200));
      paint.drawText(64, y + 20, QStringLiteral("AsterViewX  %1").arg(y));
    }
    paint.end();
    card.show();
    card.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&card));
    QTest::qWait(160);
    QImage surface(screen->size() * scale, QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    const QPoint pixels = base * scale;
    QPainter(&surface).drawImage(pixels, card.page);
    const QRect area(base + QPoint(24, 24), QSize(402, 242));
    ScreenshotEditor reference;
    reference.reset(surface, logical.size());
    const QRect crop = reference.pixelRect(area).translated(-pixels);
    const auto dimensions = [&](int offset) {
      return QString("%1 × %2 px").arg(crop.width()).arg(crop.height() + offset);
    };
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(screen, surface, false, ScreenshotUnit::Pixels);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    drag(&overlay, area.topLeft(), area.bottomRight());
    QElapsedTimer timer;
    timer.start();
    QTest::keyClick(&overlay, Qt::Key_S);
    auto* panel = overlay.findChild<QWidget*>("scrollCapturePanel");
    QVERIFY(panel);
    auto* toggle = panel->findChild<QPushButton*>("scrollAuto");
    auto* size = panel->findChild<QLabel*>("scrollSize");
    auto* message = panel->findChild<QLabel*>("scrollMessage");
    QVERIFY(toggle && size && message);
    const auto starting = message->text();
    QTRY_VERIFY2_WITH_TIMEOUT(message->text() != starting && toggle->isEnabled(),
                             qPrintable(message->text() + message->toolTip()), 6500);
    QCOMPARE(size->text(), dimensions(0));
    qInfo() << "Native capture ready in ms" << timer.elapsed() << "DPR" << scale << crop.size();
    for (int offset : {101, 202, 101, 303}) {
      card.offset = offset;
      card.repaint();
      if (offset == 101 && size->text() == dimensions(202)) QTest::qWait(180);
      else QTRY_COMPARE_WITH_TIMEOUT(size->text(), dimensions(offset), 2200);
    }
#ifdef Q_OS_WIN
    POINT mouse{};
    // Never move the system pointer. Only exercise native wheel delivery if
    // the pointer is already over our own window through the overlay's hole.
    if (area.contains(QCursor::pos() - logical.topLeft()) && overlay.isActiveWindow() &&
        GetCursorPos(&mouse) && WindowFromPoint(mouse) == reinterpret_cast<HWND>(card.winId())) {
      QTest::keyClick(&overlay, Qt::Key_A);
      QTRY_COMPARE_WITH_TIMEOUT(size->text(), dimensions(505), 3000);
      QTRY_VERIFY_WITH_TIMEOUT(!toggle->isChecked(), 3000);
      qInfo() << "Automatic scrolling and bottom stop verified";
    } else {
      qInfo() << "Automatic scrolling omitted. Pointer or focus is outside the test page.";
    }
#endif
    timer.restart();
    QTest::keyClick(&overlay, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 3500);
    const auto image = saved.first().first().value<QImage>();
    qInfo() << "Native completion in ms" << timer.elapsed() << image.size();
    QCOMPARE(image, card.page.copy(crop.adjusted(0, 0, 0, card.offset)));
    QTest::keyClick(&overlay, Qt::Key_Escape);
  }

  void screenshotSizeUnits() {
    QWidget owner;
    AppSettings settings(&owner);
    QCOMPARE(settings.values().screenshotUnit, ScreenshotUnit::Points);
    AppSettingsDialog dialog(&settings, true);
    auto* pt = dialog.findChild<QPushButton*>("screenshotUnitPt");
    auto* px = dialog.findChild<QPushButton*>("screenshotUnitPx");
    QVERIFY(pt && px && pt->isChecked() && !px->isChecked());
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(screen, surface, false);
    drag(&overlay, {30, 50}, {329, 249});
    QCOMPARE(overlay.sizeLabel_->text(), QString("300 × 200 pt"));
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 1);
    QCOMPARE(saved.first().first().value<QImage>().size(), QSize(600, 400));
    QTest::keyClick(&overlay, Qt::Key_Escape);

    px->click();
    dialog.findChild<QPushButton*>("confirm")->click();
    QCOMPARE(settings.values().screenshotUnit, ScreenshotUnit::Pixels);
    QWidget other;
    AppSettings restored(&other);
    QCOMPARE(restored.values().screenshotUnit, ScreenshotUnit::Pixels);
    overlay.beginScreenshot(screen, surface, false, restored.values().screenshotUnit);
    drag(&overlay, {30, 50}, {329, 249});
    QCOMPARE(overlay.sizeLabel_->text(), QString("600 × 400 px"));
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 2);
    QCOMPARE(saved.last().first().value<QImage>(), saved.first().first().value<QImage>());
    overlay.updateSelection({30, 50, 300, 200}, {60, 100, 599, 399});
    QCOMPARE(overlay.sizeLabel_->text(), QString("599 × 399 px"));
    QTest::keyClick(&overlay, Qt::Key_Escape);

    AppSettingsDialog reset(&restored, true);
    QVERIFY(reset.findChild<QPushButton*>("screenshotUnitPx")->isChecked());
    reset.findChild<QPushButton*>("resetSettings")->click();
    QVERIFY(reset.findChild<QPushButton*>("screenshotUnitPt")->isChecked());
    reset.reject();
    QCOMPARE(restored.values().screenshotUnit, ScreenshotUnit::Pixels);
  }

  void screenshotToolbarDuringSelection() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size(), QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    ScreenSelectionOverlay overlay;
    overlay.beginScreenshot(screen, surface, false);
    auto* bar = overlay.findChild<ScreenshotToolbar*>();
    QVERIFY(bar && !bar->isVisible());
    struct Drag { QPoint start, end; QRect expected; };
    const Drag gestures[] = {
        {{50, 50}, {249, 149}, {50, 50, 200, 100}},    // New selection
        {{249, 100}, {279, 100}, {50, 50, 230, 100}},  // Edge
        {{279, 149}, {299, 189}, {50, 50, 250, 140}},  // Corner
        {{420, 260}, {340, 180}, {340, 180, 81, 81}},  // Select again in reverse
    };
    for (const auto& [start, end, expected] : gestures) {
      QTest::mousePress(&overlay, Qt::LeftButton, {}, start);
      QVERIFY(!bar->isVisible());
      QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(overlay.mapToGlobal(end)),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(&overlay, &move);
      QCOMPARE(overlay.selection(), expected);
      QVERIFY(!bar->isVisible());
      QTest::mouseRelease(&overlay, Qt::LeftButton, {}, end);
      QVERIFY(bar->isVisible());
      QCOMPARE(overlay.selection(), expected);
    }
  }

  void screenshotSelection() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(screen, surface, false);
    drag(&overlay, {30, 50}, {45, 58});
    // The center must move the whole selection, even for a 16 x 9 icon.
    drag(&overlay, {38, 54}, {58, 74});
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 1);
    QCOMPARE(saved.first().first().value<QImage>().size(), QSize(32, 18));
    drag(&overlay, {150, 150}, {355, 295});
    auto* window = toolbar(overlay);
    QVERIFY(window && window->isVisible());
    auto* arrow = window->findChild<QPushButton*>("shot-arrow");
    auto* undo = window->findChild<QPushButton*>("shot-undo");
    QVERIFY(arrow && undo);
    arrow->click();
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty())
      QVERIFY(window->grab().save(QDir(screenshots).filePath("screenshot-tools.png")));
    drag(&overlay, {170, 180}, {300, 220});
    QVERIFY(undo->isEnabled());
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 2);
    auto* copy = window->findChild<QPushButton*>("captureAction");
    QVERIFY(copy && copy->text().isEmpty() && !copy->icon().isNull());
    QVERIFY(!copy->toolTip().isEmpty() && !copy->accessibleName().isEmpty());
    QCOMPARE(copy->size(), arrow->size());
    undo->click();
    copy->click();
    QCOMPARE(saved.count(), 3);
    const auto marked = saved.at(1).first().value<QImage>();
    const auto clean = saved.at(2).first().value<QImage>();
    QCOMPARE(clean.size(), QSize(412, 292));
    QVERIFY(marked != clean);
    QCOMPARE(clean, surface.copy(300, 300, 412, 292));
    QTest::keyClick(&overlay, Qt::Key_Escape);
    QVERIFY(!overlay.isVisible() && !window->isVisible());
  }

  void screenshotToText_data() {
    QTest::addColumn<bool>("fromPin");
    QTest::newRow("direct") << false;
    QTest::newRow("pinned") << true;
  }

  void screenshotToText() {
    QFETCH(bool, fromPin);
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::white);
    QPainter painter(&surface);
    QFont font("Arial");
    font.setPixelSize(48);
    painter.setFont(font);
    painter.drawText(190, 305, "82937465");
    painter.end();
    MainWindow window;
    const int images = window.imageModel_->rowCount();
    window.capture_.createOverlay();
    auto* overlay = window.capture_.overlay();
    overlay->beginScreenshot(screen, surface, false);
    QSignalSpy saved(overlay, &ScreenSelectionOverlay::screenshotRequested);
    drag(overlay, {68, 80}, {327, 219});
    if (fromPin) {
      QTest::keyClick(overlay, Qt::Key_T, Qt::ControlModifier);
      QPointer<PinnedScreenshot> pin;
      for (auto* widget : QApplication::topLevelWidgets())
        if (auto* candidate = qobject_cast<PinnedScreenshot*>(widget)) pin = candidate;
      QVERIFY(pin && pin->isVisible());
      QTimer::singleShot(0, pin, [] {
        auto* menu = qobject_cast<AppMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        for (auto* action : menu->actions()) {
          if (action->text() != PinnedScreenshot::tr("Extract text (OCR)")) continue;
          menu->setActiveAction(action);
          QTest::keyClick(menu, Qt::Key_Return);
          return;
        }
        menu->close();
      });
      const auto pos = pin->rect().center();
      QContextMenuEvent menu(QContextMenuEvent::Mouse, pos, pin->mapToGlobal(pos));
      QApplication::sendEvent(pin, &menu);
      pin->close();
      QTRY_VERIFY(pin.isNull());
    } else {
      QTest::keyClick(overlay, Qt::Key_E);
    }
    QVERIFY(!window.capture_.overlay());
    QCOMPARE(saved.count(), 0);
    QCOMPARE(window.imageModel_->rowCount(), images);
    QCOMPARE(window.previews_.size(), 1);
    auto* preview = *window.previews_.cbegin();
    auto* viewer = preview->findChild<ImageViewerWindow*>();
    QVERIFY(viewer && viewer->currentFile().isEmpty());
    QCOMPARE(viewer->renderedImage().size(), QSize(520, 280));
    QVERIFY(viewer->findChild<QAction*>("extractText")->isChecked());
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR")) {
      auto* result = viewer->findChild<QPlainTextEdit*>("ocrText");
      QVERIFY(result);
      QTRY_COMPARE_WITH_TIMEOUT(result->toPlainText(), QString("82937465"), 15000);
    }
    if (QApplication::platformName() == "offscreen") {
      // Use a private clipboard so the desktop user's data stays untouched.
      auto highDpi = viewer->renderedImage();
      highDpi.setDevicePixelRatio(2.0);
      QApplication::clipboard()->setImage(highDpi);
      preview->activateWindow();
      QVERIFY(QTest::qWaitForWindowActive(preview));
      QTest::keySequence(viewer, QKeySequence::Paste);
      QCOMPARE(window.previews_.size(), 2);
      QCOMPARE(window.imageModel_->rowCount(), images);
      for (auto* other : window.previews_) {
        if (other == preview) continue;
        auto* pasted = other->findChild<ImageViewerWindow*>();
        QVERIFY(pasted);
        QCOMPARE(pasted->renderedImage().size(), highDpi.size());
        if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR")) {
          auto* result = pasted->findChild<QPlainTextEdit*>("ocrText");
          QVERIFY(result);
          QTRY_COMPARE_WITH_TIMEOUT(result->toPlainText(), QString("82937465"), 15000);
        }
      }
    }
  }

  void screenshotToolbarStacking() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size(), QImage::Format_RGB32);
    surface.fill(QColor("#e2e8f2"));
    ScreenSelectionOverlay overlay;
    overlay.beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    drag(&overlay, {60, 60}, {overlay.width() - 120, overlay.height() - 136});
    auto* bar = toolbar(overlay);
    QVERIFY(bar && bar->isVisible());
    auto* mosaic = bar->findChild<QPushButton*>("shot-mosaic");
    QVERIFY(mosaic);
    auto* copy = bar->findChild<QPushButton*>("captureAction");
    QVERIFY(copy);
    const auto hit = [](QPushButton* button) {
      return QApplication::widgetAt(button->mapToGlobal(button->rect().center()));
    };
    QTRY_VERIFY_WITH_TIMEOUT(hit(mosaic) == mosaic, 1000);
    // Simulate activation by a native mouse click, then return to the drawing canvas.
    bar->window()->activateWindow();
    QTest::mouseClick(mosaic, Qt::LeftButton);
    QVERIFY(mosaic->isChecked());
    overlay.raise();
    QCoreApplication::processEvents();
    QTRY_VERIFY_WITH_TIMEOUT(hit(copy) == copy, 1000);
    drag(&overlay, {110, 100}, {250, 180});
    QTRY_VERIFY_WITH_TIMEOUT(hit(copy) == copy, 1000);
    QVERIFY(overlay.rect().contains(bar->geometry()));
    QVERIFY(bar->findChild<QPushButton*>("mask0")->isChecked());
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty())
      QVERIFY(bar->grab().save(QDir(screenshots).filePath("mosaic.png")));
    QTest::keyClick(&overlay, Qt::Key_V);
    drag(&overlay, {15, overlay.height() - 120}, {overlay.width() - 16, overlay.height() - 4});
    QTest::keyClick(&overlay, Qt::Key_M);
    QVERIFY(overlay.rect().contains(bar->geometry()));
    QVERIFY(bar->geometry().bottom() < overlay.height() - 120);
    QTRY_VERIFY_WITH_TIMEOUT(hit(copy) == copy, 1000);
    QTest::keyClick(&overlay, Qt::Key_A, Qt::ControlModifier);
    QVERIFY(overlay.rect().contains(bar->geometry()));
    QTRY_VERIFY_WITH_TIMEOUT(hit(copy) == copy, 1000);
    auto* grip = bar->findChild<QWidget*>("shotGrip");
    QVERIFY(grip);
    const QPoint start = grip->mapTo(&overlay, grip->rect().center());
    const QPoint target = start - QPoint(0, 110);
    QTest::mousePress(overlay.windowHandle(), Qt::LeftButton, {}, start);
    QTest::mouseMove(overlay.windowHandle(), target);
    QTest::mouseRelease(overlay.windowHandle(), Qt::LeftButton, {}, target);
    QTRY_COMPARE_WITH_TIMEOUT(grip->mapTo(&overlay, grip->rect().center()), target, 1000);
    const QPoint moved = bar->pos();
    QTest::keyClick(&overlay, Qt::Key_P);
    QCOMPARE(bar->pos(), moved);
    QTRY_VERIFY_WITH_TIMEOUT(hit(copy) == copy, 1000);
    QTest::keyClick(&overlay, Qt::Key_Escape);
  }

  void screenshotMagnifier() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::white);
    QPainter painter(&surface);
    painter.fillRect(QRect(180, 184, 40, 21), QColor("#465FFF"));
    painter.end();
    ScreenSelectionOverlay overlay;
    QSignalSpy picked(&overlay, &ScreenSelectionOverlay::colorPicked);
    QSignalSpy copied(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    auto* loupe = overlay.findChild<QWidget*>("screenshotLoupe");
    QVERIFY(loupe);
    QTest::mouseMove(overlay.windowHandle(), {100, 101});
    QTRY_VERIFY(loupe->isVisible());
    QTest::keyClick(&overlay, Qt::Key_C);
    QCOMPARE(picked.count(), 1);
    QCOMPARE(picked.first().first().toString(), QString("#465FFF"));
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty())
      QVERIFY(loupe->grab().save(QDir(screenshots).filePath("loupe.png")));
    QTest::mouseMove(overlay.windowHandle(), overlay.rect().bottomRight() - QPoint(2, 2));
    QVERIFY(overlay.rect().contains(loupe->geometry()));
    drag(&overlay, {114, 110}, {100, 101});
    QVERIFY(!loupe->isVisible());
    QTest::keyClick(&overlay, Qt::Key_Left);
    QTest::keyClick(&overlay, Qt::Key_Down, Qt::ShiftModifier);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copied.count(), 1);
    QCOMPARE(copied.first().first().value<QImage>(), surface.copy(198, 202, 30, 22));
    QTest::keyClick(&overlay, Qt::Key_Escape);
  }

  void captureToolbars() {
    QWidget canvas;
    canvas.resize(480, 400);
    ScreenshotToolbar bar(&canvas);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    for (auto tool : {ScreenshotEditor::Select, ScreenshotEditor::Rectangle,
                      ScreenshotEditor::Highlighter, ScreenshotEditor::Mosaic}) {
      bar.selectTool(tool);
      bar.place(canvas.rect());
      QCoreApplication::processEvents();
      const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
      if (!screenshots.isEmpty() && tool == ScreenshotEditor::Rectangle)
        QVERIFY(bar.grab().save(QDir(screenshots).filePath("narrow-tools.png")));
      QVERIFY(canvas.rect().contains(bar.geometry()));
      for (auto* button : bar.findChildren<QPushButton*>()) {
        if (!button->isVisible()) continue;
        QVERIFY(bar.rect().contains(QRect(button->mapTo(&bar, QPoint()), button->size())));
      }
    }
    canvas.hide();

    // No capture is started. Exercise the real independent recording controls.
    ScreenSelectionOverlay overlay;
    ScreenRecordOptions options;
    options.fullScreen = true;
    overlay.begin(options);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    auto* controls = toolbar(overlay);
    QVERIFY(controls && controls->isWindow() && controls->isVisible());
    QVERIFY(!overlay.findChild<ScreenshotToolbar*>()->isVisible());
    auto* pause = controls->findChild<QPushButton*>("pauseRecording");
    auto* stop = controls->findChild<QPushButton*>("captureAction");
    QVERIFY(pause && stop);
    QSignalSpy paused(&overlay, &ScreenSelectionOverlay::pauseRequested);
    QSignalSpy stopped(&overlay, &ScreenSelectionOverlay::stopRequested);
    overlay.setStarting(true);
    overlay.setRecording(true);
    QVERIFY(pause->isVisible() && stop->isEnabled());
    QTest::mouseClick(pause, Qt::LeftButton);
    QCOMPARE(paused.count(), 1);
    overlay.setPaused(true);
    QTest::mouseClick(stop, Qt::LeftButton);
    QCOMPARE(stopped.count(), 1);
    overlay.setRecording(false);
    QVERIFY(!controls->isVisible() && !overlay.isVisible());
  }

  void screenshotEditing() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QSize size = screen->size();
    const auto dpr = screen->devicePixelRatio();
    QImage surface(size * dpr, QImage::Format_RGB32);
    surface.setDevicePixelRatio(dpr);
    surface.fill(QColor("#e1e6f1"));
    QPainter painter(&surface);
    painter.fillRect(QRect(48, 40, 636, 270), QColor("#ffffff"));
    painter.setPen(QColor("#202635"));
    QFont font = painter.font();
    font.setPixelSize(22);
    font.setBold(true);
    painter.setFont(font);
    painter.drawText(96, 107, "AsterViewX");
    font.setPixelSize(17);
    font.setBold(false);
    painter.setFont(font);
    painter.drawText(96, 165, "Project preview");
    painter.drawText(96, 228, "sample@example.com");
    painter.end();
    ScreenSelectionOverlay overlay;
    QSignalSpy copied(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    QSignalSpy saveAs(&overlay, &ScreenSelectionOverlay::screenshotSaveAsRequested);
    QSignalSpy pins(&overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    overlay.beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    const QRect crop(48, 40, qMin(size.width() - 60, 636), qMin(size.height() - 40, 270));
    drag(&overlay, crop.bottomRight(), crop.topLeft());
    auto* bar = toolbar(overlay);
    QVERIFY(bar && bar->isVisible());
    auto* text = overlay.findChild<QPlainTextEdit*>("annotationText");
    auto* redo = bar->findChild<QPushButton*>("shot-redo");
    auto* undo = bar->findChild<QPushButton*>("shot-undo");
    auto* big = bar->findChild<QPushButton*>("size2");
    auto* cover = bar->findChild<QPushButton*>("mask2");
    QVERIFY(text && redo && undo && big && cover);
    QVERIFY(!redo->isEnabled() && !undo->isEnabled());
    QTest::keyClick(&overlay, Qt::Key_R);
    drag(&overlay, {84, 76}, {240, 121});
    QTest::keyClick(&overlay, Qt::Key_A);
    drag(&overlay, {315, 98}, {252, 98});
    QTest::keyClick(&overlay, Qt::Key_H);
    drag(&overlay, {96, 159}, {223, 159});
    QTest::keyClick(&overlay, Qt::Key_N);
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, {69, 99});
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, {69, 160});
    QTest::keyClick(&overlay, Qt::Key_T);
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, {328, 84});
    QVERIFY(text->isVisible());
    text->setPlainText(QStringLiteral("标题"));
    QTest::keyClick(text, Qt::Key_Return);
    QVERIFY(!text->isVisible());
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, {328, 140});
    text->setPlainText("discard");
    QTest::keyClick(text, Qt::Key_Escape);
    QVERIFY(!text->isVisible() && overlay.isVisible());
    QTest::keyClick(&overlay, Qt::Key_M);
    QTest::keyClick(&overlay, Qt::Key_BracketRight);
    QVERIFY(big->isChecked());
    drag(&overlay, {92, 208}, {294, 237});
    const auto screenshots = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!screenshots.isEmpty() && size.width() >= 700)
      QVERIFY(overlay.grab(QRect(22, 0, 686, 424)).save(QDir(screenshots).filePath("annotate.png")));
    QTest::keyClick(&overlay, Qt::Key_S, Qt::ControlModifier);
    QCOMPARE(saveAs.count(), 1);
    const auto marked = saveAs.first().first().value<QImage>();
    // Fractional DPI rounds the screen dimensions to whole pixels. Project
    // both edges onto those actual dimensions, including the last row.
    const auto pixel = [&](QPoint p) {
      return QPoint(qRound(qreal(p.x()) * surface.width() / size.width()),
                    qRound(qreal(p.y()) * surface.height() / size.height()));
    };
    const auto first = pixel(crop.topLeft());
    const auto end = pixel(crop.bottomRight() + QPoint(1, 1));
    QCOMPARE(marked.size(), QSize(end.x() - first.x(), end.y() - first.y()));
    QVERIFY(marked != surface.copy(QRect(first, marked.size())));
    QVERIFY(undo->isEnabled() && !redo->isEnabled());
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier);
    QVERIFY(redo->isEnabled());
    QTest::keyClick(&overlay, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(copied.count(), 1);
    QVERIFY(copied.first().first().value<QImage>() != marked);
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::keyClick(&overlay, Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(pins.count(), 1);
    QCOMPARE(pins.first().first().value<QImage>(), marked);
    QCOMPARE(pins.first().at(1).toRect(), crop.translated(screen->geometry().topLeft()));
    QTest::mouseClick(cover, Qt::LeftButton);
    drag(&overlay, {105, 208}, {160, 237});
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copied.count(), 2);
    QCOMPARE(copied.last().first().value<QImage>().pixelColor((QPoint(160, 237) - crop.topLeft()) * dpr),
             QColor("#171b24"));
    QTest::mouseClick(&overlay, Qt::RightButton, {}, {210, 218});
    QVERIFY(bar->findChild<QPushButton*>("shot-select")->isChecked());
    QTest::mouseDClick(&overlay, Qt::LeftButton, {}, {126, 146});
    QCOMPARE(copied.count(), 3);
    QTest::keyClick(&overlay, Qt::Key_Escape);
  }

  void screenshotHoverColors() {
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size(), QImage::Format_RGB32);
    surface.fill(Qt::white);
    ScreenSelectionOverlay overlay;
    overlay.beginScreenshot(screen, surface, false);

    // Render the overlay without the cursor-dependent magnifier.
    QImage preview(surface.size(), QImage::Format_RGB32);
    const auto outsideColor = [&] {
      overlay.render(&preview, {}, {}, QWidget::DrawWindowBackground);
      return preview.pixelColor(20, 80);
    };
    const auto mask = outsideColor();
    QVERIFY(mask.lightness() < 200);
    const QRect area(40, 40, 120, 80);
    overlay.hoverRect_ = area;
    QCOMPARE(outsideColor(), mask);
    QCOMPARE(preview.pixelColor(100, 80), surface.pixelColor(100, 80));
    QCOMPARE(preview.pixelColor(41, 80), QColor("#6590ff"));

    QTest::mousePress(&overlay, Qt::LeftButton, {}, area.topLeft());
    QCOMPARE(outsideColor(), mask);
    const auto end = area.bottomRight();
    QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(overlay.mapToGlobal(end)),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&overlay, &move);
    QCOMPARE(overlay.selection(), area);
    QCOMPARE(outsideColor(), mask);
    QCOMPARE(preview.pixelColor(100, 80), surface.pixelColor(100, 80));
    QTest::mouseRelease(&overlay, Qt::LeftButton, {}, end);
    QCOMPARE(outsideColor(), mask);
  }

  void screenshotKeepsPlayerVisible() {
    if (QGuiApplication::platformName() != "offscreen") QSKIP("Uses a private virtual screen");
    MainWindow window;
    // A known patch of the player must be present in the frozen image.
    QLabel marker(&window);
    marker.setGeometry(50, 50, 80, 80);
    marker.setStyleSheet("background: #17c062;");
    marker.raise();
    window.showFullScreen();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto point = marker.mapToGlobal(marker.rect().center()) * window.devicePixelRatioF();
    const QColor expected("#17c062");
    // Force Qt to render the first frame on the offscreen backend.
    QCOMPARE(window.grab().toImage().pixelColor(point), expected);
    // The offscreen plugin has no OpenGL compositor. Publish the painted
    // player to the virtual display before exercising the screenshot action.
    window.backingStore()->flush(window.rect());
    QSignalSpy visibility(window.windowHandle(), &QWindow::visibleChanged);
    emit window.settings_->screenshotRequested();
    QVERIFY(window.isVisible() && window.isFullScreen());
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay(), 1500);
    auto* overlay = window.capture_.overlay();
    QCOMPARE(overlay->editor_.image().pixelColor(point), expected);
    QTest::keyClick(overlay, Qt::Key_Escape);
    QVERIFY(!window.capture_.overlay());
    QVERIFY(window.isVisible() && window.isFullScreen());
    QVERIFY(visibility.isEmpty());

    // Give the virtual display a capture surface while the player is away.
    QWidget desktop;
    desktop.showFullScreen();
    QVERIFY(QTest::qWaitForWindowExposed(&desktop));
    window.showMinimized();
    window.takeScreenShot();
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay(), 1500);
    QVERIFY(window.isMinimized());
    QTest::keyClick(window.capture_.overlay(), Qt::Key_Escape);
    QVERIFY(window.isMinimized());
    window.showNormal();
    window.hide();
    window.takeScreenShot();
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay(), 1500);
    QVERIFY(!window.isVisible());
    drag(window.capture_.overlay(), {40, 60}, {300, 240});
#ifdef Q_OS_MACOS
    emit qApp->applicationStateChanged(Qt::ApplicationActive);
#endif
    QTest::keyClick(window.capture_.overlay(), Qt::Key_Return);
    QCoreApplication::processEvents();
    QVERIFY(!window.capture_.overlay());
    QCOMPARE(window.imageModel_->rowCount(), 1);
    QVERIFY(!QApplication::clipboard()->image().isNull());
    QVERIFY(!window.isVisible());
  }

  void screenshotOutput() {
    // Keep the file chooser inside the test application and the file inside its profile.
    const auto native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([native] {
      QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native);
    });
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(QColor("#e1e6f1"));
    MainWindow window;
    window.capture_.createOverlay();
    auto* overlay = window.capture_.overlay();
    overlay->beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(overlay));
    drag(overlay, {68, 80}, {327, 219});
    QTest::keyClick(overlay, Qt::Key_A);
    drag(overlay, {120, 130}, {251, 186});
    QSignalSpy saved(overlay, &ScreenSelectionOverlay::screenshotSaveAsRequested);
    answerFileDialog({});
    QTest::keyClick(overlay, Qt::Key_S, Qt::ControlModifier);
    QCOMPARE(window.capture_.overlay(), overlay);
    QVERIFY(overlay->isVisible() && toolbar(*overlay)->isVisible());
    QCOMPARE(saved.count(), 1);
    const QImage pixels = saved.first().first().value<QImage>();
    QCOMPARE(pixels.size(), QSize(520, 280));
    QVERIFY(pixels != surface.copy(136, 160, 520, 280));
    const auto path = profile_.filePath("screenshot-output.png");
    answerFileDialog(path);
    QTest::keyClick(overlay, Qt::Key_S, Qt::ControlModifier);
    QVERIFY(!window.capture_.overlay());
    QVERIFY(!window.isVisible());
    QCOMPARE(QImage(path).convertToFormat(pixels.format()), pixels);
    window.showMaximized();
    QTRY_VERIFY(window.isMaximized());
    window.capture_.createOverlay();
    overlay = window.capture_.overlay();
    overlay->beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(overlay));
    drag(overlay, {68, 80}, {327, 219});
    const auto origin = overlay->mapToGlobal(QPoint(68, 80));
    QTest::keyClick(overlay, Qt::Key_A);
    drag(overlay, {120, 130}, {251, 186});
    QTest::keyClick(overlay, Qt::Key_T, Qt::ControlModifier);
    QVERIFY(!window.capture_.overlay());
    QVERIFY(window.isVisible() && window.isMaximized());
    QPointer<PinnedScreenshot> pin;
    for (auto* widget : QApplication::topLevelWidgets())
      if (auto* candidate = qobject_cast<PinnedScreenshot*>(widget)) pin = candidate;
    QVERIFY(pin && pin->isVisible() && pin->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    QCOMPARE(pin->size(), QSize(260, 140));
    QVERIFY((pin->pos() - origin).manhattanLength() <= 2);
    window.showMinimized();
    QTRY_VERIFY(window.isMinimized());
    QTest::qWait(150);
    QTRY_VERIFY_WITH_TIMEOUT(QApplication::widgetAt(pin->mapToGlobal(pin->rect().center())) == pin,
                             800);
    const QPoint shift(36, 25);
    const QPoint center = pin->rect().center();
    const auto previous = pin->pos();
    QTest::mousePress(pin->windowHandle(), Qt::LeftButton, {}, center);
    QTest::mouseMove(pin->windowHandle(), center + shift);
    QTest::mouseRelease(pin->windowHandle(), Qt::LeftButton, {}, center);
    QVERIFY((pin->pos() - previous - shift).manhattanLength() <= 2);
    const auto wheel = [&pin](int delta, Qt::KeyboardModifiers modifiers) {
      const QPoint anchor(82, 44);
      QWheelEvent event(QPointF(anchor), QPointF(pin->mapToGlobal(anchor)), QPoint(),
                        QPoint(0, delta), Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
      QCoreApplication::sendEvent(pin, &event);
    };
    wheel(120, Qt::NoModifier);
    QVERIFY(pin->width() > 260);
    wheel(-120, Qt::ControlModifier);
    QVERIFY(pin->windowOpacity() < 1);
    const auto savedPin = profile_.filePath("pin-original.png");
    answerFileDialog(savedPin);
    QTest::keyClick(pin, Qt::Key_S, Qt::ControlModifier);
    QCOMPARE(QImage(savedPin).convertToFormat(pixels.format()), pixels);
    QTest::keyClick(pin, Qt::Key_0);
    QCOMPARE(pin->size(), QSize(260, 140));
    QCOMPARE(pin->windowOpacity(), qreal(1));
    QTest::keyClick(pin, Qt::Key_Escape);
    QTRY_VERIFY(pin.isNull());
    window.close();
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
    QTRY_VERIFY_WITH_TIMEOUT(window.playback_.hasStarted(), 8000);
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
    window.capture_.saveScreenshot(shot);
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
    QVERIFY(!ImageExport::write(pixels, dest).isEmpty());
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
    QSettings().setValue("screenshot/global", false);  // Legacy profiles are global too.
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
    QVERIFY(window.settings_->registered(QKeySequence("Ctrl+Alt+Shift+J")));
    QVERIFY(!window.isActiveWindow());
    QCOMPARE(QProcess::execute("xdotool", {"key", "ctrl+alt+shift+j"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(window.capture_.overlay() != nullptr, 3500);
    auto* overlay = window.capture_.overlay();
    drag(overlay, {40, 40}, {53, 53});
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_VERIFY(window.capture_.overlay() == nullptr);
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
    QVERIFY2(window.capture_.overlay(), qPrintable(dialogError));
    auto* controls = toolbar(*window.capture_.overlay());
    QVERIFY(controls && controls->isVisible());
    auto* start = controls->findChild<QPushButton*>("captureAction");
    QVERIFY(start);
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(
        window.screenRecorder_.isRecording() || failed.count() || !dialogError.isEmpty(), 8000);
    QVERIFY2(window.screenRecorder_.isRecording(), qPrintable(dialogError));
    QVERIFY(!window.isVisible());
    QVERIFY(!window.capture_.overlay()->isVisible());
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
    QVERIFY(!window.capture_.overlay());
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
  const auto mode = app.arguments().value(1);
  if (mode == "--instance-launch" || mode == "--instance-candidate") {
    SingleInstance instance(app.arguments().value(2));
    const auto result = instance.start(app.arguments().mid(3));
    if (result == SingleInstance::Result::Primary && mode == "--instance-candidate") {
      QTimer::singleShot(12000, &app, &QCoreApplication::quit);
      return app.exec();
    }
    return result == SingleInstance::Result::Forwarded ? 0 : 2;
  }
  if (app.arguments().contains("--hotkey-target")) {
    QLabel target("AsterViewX global shortcut test\n\n" +
                  app.arguments().value(2, "Ctrl + Shift + A   /   R   /   R"));
    target.setWindowTitle("AsterViewX shortcut target");
    target.setMargin(28);
    target.show();
    QTimer::singleShot(140000, &app, &QCoreApplication::quit);
    return app.exec();
  }
  if (app.arguments().contains("--target-surface")) {
    auto* screen = QGuiApplication::primaryScreen();
    QWidget frame(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    frame.setGeometry(QRect(screen->geometry().topLeft() + QPoint(86, 88), QSize(530, 314)));
    QPushButton open("Open file", &frame);
    open.setGeometry(58, 106, 175, 44);
    QObject::connect(&open, &QPushButton::clicked, &app, &QCoreApplication::quit);
    frame.show();
    frame.raise();
    if (!QTest::qWaitForWindowExposed(&frame)) return 2;
    const auto bounds = frame.geometry().translated(-screen->geometry().topLeft());
    QTextStream output(stdout);
    output << bounds.x() << ' ' << bounds.y() << ' ' << bounds.width() << ' ' << bounds.height() << '\n';
    output.flush();
    QTimer::singleShot(15000, &app, &QCoreApplication::quit);
    return app.exec();
  }
  DesktopTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "DesktopTests.moc"
