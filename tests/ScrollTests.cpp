#include "app/AppStartup.h"
#include "capture/source/ScreenCaptureSource.h"
#include "capture/ScreenSelectionOverlay.h"
#include "capture/screenshot/ScreenshotToolbar.h"
#include "capture/scroll/ScrollCapture.h"
#include "capture/scroll/ScrollCapturePanel.h"
#include "capture/scroll/ScrollWheel.h"
#include "capture/scroll/ScrollStitcher.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <stdexcept>

namespace {
using Result = ScrollStitcher::Result;

class Frames final : public ScreenCaptureSource {
 public:
  explicit Frames(QList<QImage> frames, bool fail = false)
      : frames_(std::move(frames)), fail_(fail) {}
  QString open() override { return {}; }
  QString poll(QImage& image, std::vector<AudioBlock>&) override {
    if (!frames_.isEmpty())
      image = frames_.takeFirst();
    else if (fail_)
      return "Disconnected";
    return {};
  }
  void close() override {}

 private:
  QList<QImage> frames_;
  bool fail_;
};

void drag(QWidget* widget, QPoint from, QPoint to) {
  QTest::mousePress(widget, Qt::LeftButton, {}, from);
  QTest::mouseRelease(widget, Qt::LeftButton, {}, to);
}

void example(QWidget* widget, const QString& name) {
  const auto path = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
  if (!path.isEmpty()) QVERIFY(widget->grab().save(QDir(path).filePath(name + ".png")));
}

QImage document(int width, int height, int seed = 17) {
  QImage page(width, height, QImage::Format_RGB32);
  QRandomGenerator rng(seed);
  QPainter p(&page);
  p.fillRect(page.rect(), QColor("#f8f9fc"));
  QFont font("Arial");
  font.setPixelSize(16);
  p.setFont(font);
  for (int y = 0; y < height; y += 39) {
    p.fillRect(0, y, width, 1, QColor("#d6ddea"));
    p.fillRect(8, y + 6, 26, 26, QColor::fromHsv(rng.bounded(360), 120, 190));
    p.setPen(QColor("#222c41"));
    p.drawText(42, y + 24, QStringLiteral("Message %1   # %2").arg(y / 39).arg(rng.generate()));
  }
  return page;
}

QImage noise(int width, int height, quint32 seed = 7) {
  QImage image(width, height, QImage::Format_RGB32);
  QRandomGenerator rng(seed);
  for (int y = 0; y < height; ++y) {
    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < width; ++x) row[x] = rng.generate() | 0xff000000;
  }
  return image;
}

// Three similar sections exercise repeated times, typography and separators.
// Render the guide from the same synthetic page as the pixel comparison.
QImage program() {
  const bool en = qEnvironmentVariable("ASTERVIEWX_TEST_LANGUAGE") == "en";
  const QStringList titles =
      en ? QStringList{"Opening the festival",    "A walk at dusk",
                       "An outdoor darkroom",     "See the stars",
                       "Short films by the lake", "Morning in the pines",
                       "Field recording",         "Location scouting",
                       "Meet the filmmakers",     "Forest Film Night",
                       "Riverside photography",   "Light and shadow",
                       "Editing workshop",        "Film club",
                       "Closing screening"}
         : QStringList{"开幕分享会",   "黄昏徒步",     "山间暗房体验", "星图讲解",
                       "湖边短片展映", "松林晨间漫步", "自然声音采集", "户外取景工作坊",
                       "导演交流会",   "山野放映会",   "河谷摄影",     "光影实验室",
                       "剪辑工作坊",   "影迷读书会",   "闭幕展映"};
  const QStringList places =
      en ? QStringList{"Meet at the north gate", "Lakeside trail", "Studio 2", "Gallery hall",
                       "Pine Theater"}
         : QStringList{"北门集合", "湖畔栈道", "二号工作室", "美术馆中庭", "林间剧场"};
  const QStringList times{"08:30", "10:00", "13:30", "16:00", "19:30"};
  QImage page(532, 3 * 552, QImage::Format_RGB32);
  page.fill(QColor("#fbfcff"));
  QPainter p(&page);
  p.setRenderHint(QPainter::Antialiasing);
  const auto text = [&](int x, int y, const QString& label, int size, bool bold, QColor color) {
    auto font = p.font();
    font.setPixelSize(size);
    font.setBold(bold);
    p.setFont(font);
    p.setPen(color);
    p.drawText(x, y, label);
  };
  const QColor colors[]{QColor("#355991"), QColor("#126b66"), QColor("#734b75")};
  for (int day = 0; day < 3; ++day) {
    p.fillRect(0, 0, 532, 92, colors[day]);
    text(28, 36, en ? "FOREST FILM FESTIVAL" : "山野影像节", 15, false, QColor("#b4efde"));
    text(28, 69, en ? "Daily program" : "活动日程", 24, true, Qt::white);
    text(420, 65, QString("08 / %1").arg(15 + day), 24, true, Qt::white);
    for (int i = 0; i < 5; ++i) {
      const int y = 92 + 92 * i;
      if (i) p.fillRect(145, y, 360, 1, QColor("#e0e6ed"));
      p.fillRect(111, y, 2, 92, QColor("#dfe8ed"));
      p.setPen(Qt::NoPen);
      p.setBrush(colors[day]);
      p.drawEllipse(QPoint(112, y + 34), 6, 6);
      text(28, y + 40, times[i], 17, true, colors[day]);
      text(145, y + 41, titles[day * 5 + i], 19, true, QColor("#17293a"));
      text(145, y + 66, places[i], 15, false, QColor("#5d7086"));
    }
    p.translate(0, 552);
  }
  return page;
}

void decorate(QImage& image) {
  QPainter p(&image);
  p.fillRect(0, 0, image.width(), 65, QColor("#202635"));
  p.fillRect(0, image.height() - 39, image.width(), 39, QColor("#a1b0c4"));
  p.setPen(Qt::white);
  p.drawText(14, 30, "Inbox");
  p.drawText(14, image.height() - 15, "Reply");
}
}  // namespace

class ScrollTests final : public QObject {
  Q_OBJECT
 private slots:
#ifdef Q_OS_MACOS
  void nativeScrollHitTest() {
    if (QGuiApplication::platformName() != "cocoa") QSKIP("Requires macOS window hit testing");
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect area(95, 110, 360, 280);
    QScrollArea page;
    page.setWindowFlags(Qt::FramelessWindowHint);
    auto* content = new QWidget;
    content->setAttribute(Qt::WA_TransparentForMouseEvents);  // Deliver directly to the viewport.
    content->resize(300, 1400);
    page.setWidget(content);
    page.setGeometry(area.translated(screen->geometry().topLeft()));
    page.show();
    page.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&page));
    const auto frame = document(area.width(), area.height());
    QImage surface(screen->size(), QImage::Format_RGB32);
    surface.fill(Qt::darkGray);
    QPainter(&surface).drawImage(area.topLeft(), frame);
    ScreenSelectionOverlay overlay;
    overlay.beginScreenshot(screen, surface, false);
    QVERIFY(QTest::qWaitForWindowExposed(&overlay));
    overlay.updateSelection(area);
    const auto hit = [&](QPoint point) {
      return QGuiApplication::topLevelAt(screen->geometry().topLeft() + point);
    };
    QTRY_COMPARE(hit(area.center()), overlay.windowHandle());
    overlay.beginScrolling(std::make_unique<Frames>(QList<QImage>{frame}), true);
    auto* panel = overlay.scrollPanel_;
    QVERIFY(panel && panel->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(panel->isActiveWindow(), 1000);
    QVERIFY(!overlay.geometry().intersects(page.geometry()));
    QRegion covered(overlay.geometry());
    for (auto* shade : overlay.scrollShades_) {
      QVERIFY(!shade->geometry().intersects(page.geometry()));
      covered += shade->geometry();
    }
    const auto bounds = screen->geometry();
    QVERIFY(covered.contains(QPoint(bounds.center().x(), bounds.bottom() - 12)));
    QVERIFY(covered.contains(QPoint(bounds.left() + 12, bounds.center().y())));
    QVERIFY(covered.contains(QPoint(bounds.right() - 12, bounds.center().y())));
    QTRY_COMPARE_WITH_TIMEOUT(hit(area.center()), page.windowHandle(), 1000);
    // Deliver test wheel input only to the native hit-test result, without
    // posting a system-wide event or moving the user's pointer.
    const auto pos = screen->geometry().topLeft() + area.center();
    auto* target = hit(area.center());
    QWheelEvent wheel(target->mapFromGlobal(pos), pos, QPoint(0, -50), QPoint(0, -120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(target, &wheel);
    QVERIFY(page.verticalScrollBar()->value() > 0);
    const auto* button = panel->findChild<QPushButton*>("scrollAuto");
    QVERIFY(button);
    QTRY_COMPARE(QGuiApplication::topLevelAt(button->mapToGlobal(button->rect().center())),
                 overlay.windowHandle());
    if (!macAutoScrollAllowed()) {
      QTest::keyClick(&overlay, Qt::Key_A);
      const auto* message = panel->findChild<QLabel*>("scrollMessage");
      QVERIFY(message);
      QTRY_COMPARE(message->accessibleName(),
                   ScrollCapturePanel::tr("Allow Accessibility in System Settings"));
      QVERIFY(!button->isChecked());
    }
    QTest::keyClick(&overlay, Qt::Key_Return);
    QTRY_VERIFY(overlay.isLongScreenshot());
    QCOMPARE(overlay.geometry(), screen->geometry());
    QVERIFY(overlay.scrollShades_.isEmpty());
    QTRY_COMPARE(hit(area.center()), overlay.windowHandle());
    QTest::keyClick(&overlay, Qt::Key_Escape);
  }
#endif

  void captureErrorKeepsResult() {
    const auto page = document(550, 800);
    QList<QImage> frames{page.copy(0, 100, 550, 500), page.copy(0, 300, 550, 500)};
    ScrollCapture job(std::make_unique<Frames>(frames, true), page.copy(0, 0, 550, 500));
    job.start();
    QVERIFY(job.wait(3000));
    QCOMPARE(job.progress().state, ScrollCapture::State::Failed);
    QCOMPARE(job.result(), page);
  }

  void deviceException() {
    class Disconnected final : public ScreenCaptureSource {
     public:
      QString open() override { return {}; }
      QString poll(QImage&, std::vector<AudioBlock>&) override {
        throw std::runtime_error("Device lost");
      }
      void close() override {}
    };
    const auto first = document(600, 450);
    ScrollCapture job(std::make_unique<Disconnected>(), first);
    job.start();
    QVERIFY(job.wait(2500));
    QCOMPARE(job.progress().state, ScrollCapture::State::Failed);
    QCOMPARE(job.result(), first);
  }

  void reviewBeforeSavingGap() {
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    const auto page = noise(501, 1650);
    overlay.beginScreenshot(QGuiApplication::primaryScreen(), page, false);
    overlay.updateSelection({20, 35, 250, 210}, {0, 0, 501, 425});
    QList<QImage> frames{page.copy(0, 160, 501, 425), page.copy(0, 1060, 501, 425)};
    overlay.beginScrolling(std::make_unique<Frames>(frames), true);
    auto* toggle = overlay.scrollPanel_->findChild<QPushButton*>("scrollAuto");
    QTRY_VERIFY_WITH_TIMEOUT(!toggle->isEnabled(), 2000);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(overlay.isLongScreenshot(), 2500);
    QVERIFY(overlay.reviewIncomplete_);
    QCOMPARE(saved.count(), 0);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.count(), 1);
    QCOMPARE(saved.first().first().value<QImage>(), page.copy(0, 0, 501, 585));
  }

  void cancelDuringCapture() {
    auto* screen = QGuiApplication::primaryScreen();
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    QSignalSpy cancelled(&overlay, &ScreenSelectionOverlay::cancelled);
    const QImage page = document(326, 830);
    for (int i = 0; i < 6; ++i) {
      overlay.beginScreenshot(screen, page, false);
      overlay.updateSelection({10, 10, 220, 200}, {0, 0, 300, 250});
      overlay.beginScrolling(std::make_unique<Frames>(QList<QImage>{page.copy(0, 83, 300, 250)}),
                             true);
      QVERIFY(overlay.scrollPanel_);
      if (i % 2) QTest::keyClick(&overlay, Qt::Key_Return);
      QTest::keyClick(&overlay, Qt::Key_Escape);
      QVERIFY(!overlay.isVisible());
      QVERIFY(overlay.mask().isEmpty());
    }
    QTest::qWait(250);
    QCOMPARE(cancelled.count(), 6);
    QCOMPARE(saved.count(), 0);
  }

  void output_data() {
    QTest::addColumn<int>("key");
    QTest::addColumn<int>("modifiers");
    QTest::newRow("enter") << int(Qt::Key_Return) << 0;
    QTest::newRow("copy") << int(Qt::Key_C) << int(Qt::ControlModifier);
    QTest::newRow("save-as") << int(Qt::Key_S) << int(Qt::ControlModifier);
    QTest::newRow("pin") << int(Qt::Key_T) << int(Qt::ControlModifier);
    QTest::newRow("ocr") << int(Qt::Key_E) << 0;
  }

  void output() {
    QFETCH(int, key);
    QFETCH(int, modifiers);
    auto* screen = QGuiApplication::primaryScreen();
    ScreenSelectionOverlay overlay;
    QSignalSpy copied(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotSaveAsRequested);
    QSignalSpy pinned(&overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    QSignalSpy ocr(&overlay, &ScreenSelectionOverlay::screenshotOcrRequested);
    const auto page = document(501, 1265);
    overlay.beginScreenshot(screen, page, false, ScreenshotUnit::Pixels);
    overlay.updateSelection({20, 35, 250, 210}, {0, 0, 501, 425});
    QList<QImage> frames;
    for (int y = 0; y <= 840; y += 168) frames << page.copy(0, y, 501, 425);
    overlay.beginScrolling(std::make_unique<Frames>(frames), true);
    QVERIFY(overlay.scrollPanel_);
    QVERIFY(!overlay.mask().contains(overlay.selection_.center()));
    const auto* size = overlay.scrollPanel_->findChild<QLabel*>("scrollSize");
    QVERIFY(size);
    QTRY_COMPARE_WITH_TIMEOUT(size->text(), QString("501 × 1265 px"), 2500);
    QTest::keyClick(&overlay, Qt::Key(key), Qt::KeyboardModifiers(modifiers));
    QTRY_COMPARE_WITH_TIMEOUT(copied.size() + saved.size() + pinned.size() + ocr.size(), 1, 2500);
    const auto& signal = key == Qt::Key_S   ? saved
                         : key == Qt::Key_T ? pinned
                         : key == Qt::Key_E ? ocr
                                            : copied;
    QCOMPARE(signal.size(), 1);
    QCOMPARE(signal.first().first().value<QImage>(), page);
    if (key == Qt::Key_T) QVERIFY(overlay.geometry().contains(signal.first().at(1).toRect()));
    QVERIFY(overlay.mask().isEmpty());
    QVERIFY(overlay.isLongScreenshot());
  }

  void reviewAndCrop() {
    auto* screen = QGuiApplication::primaryScreen();
    ScreenSelectionOverlay overlay;
    QSignalSpy copied(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    const auto page = document(600, 3200);
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::black);
    QPainter(&surface).drawImage(40, 60, page);
    overlay.beginScreenshot(screen, surface, false);
    overlay.updateSelection({20, 30, 300, 220});
    const auto* start = overlay.findChild<QPushButton*>("shot-scroll");
    QVERIFY(start && start->isVisible() && !start->icon().isNull());
    QVERIFY(start->text().isEmpty());
    QVERIFY(!start->accessibleName().isEmpty() && start->toolTip().contains("(S)"));
    QCOMPARE(start->width(), start->height());
    QList<QImage> frames;
    for (int y = 0; y <= 2760; y += 230) frames << page.copy(0, y, 600, 440);
    overlay.beginScrolling(std::make_unique<Frames>(frames), true);
    auto* panel = overlay.scrollPanel_;
    QVERIFY(panel);
    QTRY_COMPARE_WITH_TIMEOUT(panel->findChild<QLabel*>("scrollSize")->text(),
                              QString("300 × 1600 pt"), 3000);
    example(panel, "scroll-panel");
    panel->findChild<QPushButton*>("scrollEdit")->click();
    QTRY_VERIFY_WITH_TIMEOUT(overlay.isLongScreenshot(), 2500);
    QVERIFY(!start->isVisible());
    QCOMPARE(copied.count(), 0);
    QCOMPARE(overlay.reviewSize_, QSize(300, 1600));
    QVERIFY(overlay.sizeLabel_->text().startsWith("300 × 1600 pt"));
    auto* bar = overlay.reviewScroll_;
    QVERIFY(bar->isVisible());
    bar->setValue(550);
    const QPoint from = overlay.canvasOrigin() + QPoint(20, bar->value() + 30);
    const QPoint to = from + QPoint(135, 45);
    QTest::keyClick(&overlay, Qt::Key_A);
    drag(&overlay, from, to);
    example(&overlay, "scroll-review");
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copied.count(), 1);
    const auto marked = copied.first().first().value<QImage>();
    QVERIFY(marked != page);
    QCOMPARE(marked.copy(0, 0, 600, 400), page.copy(0, 0, 600, 400));
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier);
    QTest::keyClick(&overlay, Qt::Key_T);
    QTest::mouseClick(&overlay, Qt::LeftButton, {}, from);
    QVERIFY(overlay.textEdit_->isVisible());
    QTest::keyClicks(overlay.textEdit_, "Here");
    const int beforeText = bar->value();
    bar->setValue(beforeText + 90);
    QVERIFY(!overlay.textEdit_->isVisible());
    const auto& written = overlay.editor_.image();
    const QRect textArea(20, 2 * (beforeText + 20), 400, 100);
    QVERIFY(written.copy(textArea) != page.copy(textArea));
    QCOMPARE(written.copy(0, 0, 600, 600), page.copy(0, 0, 600, 600));
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier);
    bar->setValue(beforeText);
    QTest::keyClick(&overlay, Qt::Key_V);
    drag(&overlay, from, to);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copied.at(1).first().value<QImage>(), page.copy(40, (bar->value() + 30) * 2, 272, 92));
    QTest::keyClick(&overlay, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copied.at(2).first().value<QImage>(), page);
  }

  void panelLayout() {
    for (const int width : {372, 400, 480, 540, 616, 620, 700, 780, 1280}) {
      QWidget canvas;
      canvas.resize(width, 650);
      canvas.show();
      ScrollCapturePanel panel(&canvas);
      const QRect region(20, 10, width - (width > 700 ? 256 : 40), 470);
      QVERIFY(panel.place(region, false));
      auto page = document(region.width(), 710);
      panel.start(std::make_unique<Frames>(QList<QImage>{page.copy(0, 240, region.width(), 470)}),
                  page.copy(0, 0, region.width(), 470));
      QTRY_COMPARE_WITH_TIMEOUT(panel.findChild<QLabel*>("scrollSize")->text(),
                                QString("%1 × 710 pt").arg(region.width()), 2000);
      QCoreApplication::processEvents();
      QVERIFY(!region.intersects(panel.geometry()));
      QVERIFY(canvas.rect().contains(panel.geometry()));
      auto* copy = panel.findChild<QPushButton*>("scrollCopy");
      QVERIFY(copy && copy->text().isEmpty() && !copy->icon().isNull());
      QVERIFY(!copy->toolTip().isEmpty() && !copy->accessibleName().isEmpty());
      QCOMPARE(copy->width(), copy->height());
      const auto buttons = panel.findChildren<QPushButton*>();
      for (const auto* button : buttons) {
        QVERIFY2(panel.rect().contains(button->geometry()), qPrintable(button->objectName()));
        for (const auto* other : buttons)
          if (button != other) QVERIFY(!button->geometry().intersects(other->geometry()));
        QVERIFY2(button->text().isEmpty() ||
                     button->fontMetrics().horizontalAdvance(button->text()) + 20 < button->width(),
                 qPrintable(button->text()));
      }
      auto* message = panel.findChild<QLabel*>("scrollMessage");
      QVERIFY(!message->accessibleName().isEmpty());
      QVERIFY2(message->heightForWidth(message->width()) <= message->height(),
               qPrintable(message->text()));
      if (width == 700) example(&panel, "scroll-compact");
      if (width == 1280) example(&panel, "scroll-dock");
      if (width == 400) example(&panel, "scroll-small");
      const auto pos = copy->rect().center();
      QHelpEvent hover(QEvent::ToolTip, pos, copy->mapToGlobal(pos));
      QApplication::sendEvent(copy, &hover);
      auto* tip = panel.findChild<QWidget*>("appToolTip");
      QVERIFY(tip && tip->isVisible() && !tip->isWindow());
      QVERIFY(panel.rect().contains(tip->geometry()));
      QVERIFY(!tip->geometry().intersects(copy->geometry()));
    }
  }

  void scaledReviewSize() {
    auto* screen = QGuiApplication::primaryScreen();
    ScreenSelectionOverlay overlay;
    QImage surface(screen->size() * 2, QImage::Format_RGB32);
    surface.fill(Qt::black);
    overlay.beginScreenshot(screen, surface, false);
    overlay.updateSelection(overlay.rect());
    const auto page = document(surface.width(), 1801);
    overlay.reviewScroll(page, ScreenshotOutput::Edit, false);
    QVERIFY(overlay.reviewSize_.width() < screen->size().width());
    const auto expected = QString("%1 × 900.5 pt").arg(screen->size().width());
    QVERIFY(overlay.sizeLabel_->text().startsWith(expected));
  }

  void cropAcrossScreens() {
    ScreenSelectionOverlay overlay;
    const auto page = document(560, 4600);
    overlay.beginScreenshot(QGuiApplication::primaryScreen(), page, false);
    overlay.updateSelection({20, 35, 280, 210});
    overlay.reviewScroll(page, ScreenshotOutput::Edit, false);
    const QPoint top = overlay.canvasOrigin() + QPoint(140, 1);
    drag(&overlay, top, top + QPoint(0, 30));
    QCOMPARE(overlay.selection_, QRect(0, 30, 280, 2270));
    QTest::keyClick(&overlay, Qt::Key_End);
    QCOMPARE(overlay.reviewScroll_->value(), overlay.reviewScroll_->maximum());
    const auto bottom = overlay.canvasOrigin() + QPoint(140, 2298);
    drag(&overlay, bottom, bottom - QPoint(0, 27));
    QCOMPARE(overlay.selection_, QRect(0, 30, 280, 2243));
    QTest::keyClick(&overlay, Qt::Key_Home);
    QCOMPARE(overlay.reviewScroll_->value(), 0);
    QTest::keyClick(&overlay, Qt::Key_A, Qt::ControlModifier);
    const auto start = overlay.canvasOrigin() + QPoint(30, 40);
    const auto edge = QPoint(start.x() + 190, overlay.reviewViewport().bottom() + 20);
    QTest::mousePress(&overlay, Qt::LeftButton, {}, start);
    QMouseEvent move(QEvent::MouseMove, QPointF(edge), QPointF(overlay.mapToGlobal(edge)),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&overlay, &move);
    QTRY_VERIFY_WITH_TIMEOUT(overlay.reviewScroll_->value() > 130, 1200);
    QVERIFY(!overlay.screenshotTools_->isVisible());
    QTest::mouseRelease(&overlay, Qt::LeftButton, {}, edge);
    QVERIFY(overlay.screenshotTools_->isVisible());
    QVERIFY(!overlay.reviewPan_->isActive());
    QCOMPARE(overlay.selection_.top(), 40);
    QCOMPARE(overlay.selection_.width(), 191);
    QVERIFY(overlay.selection_.height() > overlay.reviewViewport().height());
  }

  void schedulePreview() {
    const auto page = program();
    const QRect area(24, 24, 532, 552);
    QLabel desktop;
    desktop.setFixedSize(800, 600);
    QImage surface(desktop.size(), QImage::Format_RGB32);
    surface.fill(QColor("#43516c"));
    QPainter(&surface).drawImage(area.topLeft(), page.copy(0, 552, 532, 552));
    desktop.setPixmap(QPixmap::fromImage(surface));
    desktop.show();
    ScreenSelectionOverlay overlay(&desktop);
    overlay.setWindowFlags(Qt::Widget);
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(QGuiApplication::primaryScreen(), page, false);
    overlay.setGeometry(desktop.rect());
    overlay.updateSelection(area, {0, 0, 532, 552});
    QList<QImage> frames;
    for (int y : {184, 368, 552, 736, 920, 1104, 920, 736, 552})
      frames << page.copy(0, y, 532, 552);
    overlay.beginScrolling(std::make_unique<Frames>(frames), false);
    auto* panel = overlay.scrollPanel_;
    QVERIFY(panel);
    auto* job = static_cast<ScrollCapture*>(panel->findChild<QThread*>());
    QVERIFY(job);
    QTRY_COMPARE_WITH_TIMEOUT(job->progress().moves, frames.size(), 3000);
    QCOMPARE(job->progress().position, 552);
    QCOMPARE(job->progress().direction, -1);
    QTest::qWait(100);
    example(&desktop, "scroll-schedule");
    panel->findChild<QPushButton*>("scrollCopy")->click();
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 3000);
    QCOMPARE(saved.first().first().value<QImage>(), page);
  }

  void recoverAndTrimInPanel() {
    const auto page = document(520, 2250);
    const auto view = [&](int y) { return page.copy(0, y, 520, 450); };
    QList<QImage> frames;
    for (int y = 150; y <= 1800; y += 150) frames << view(y);
    // Lost jump followed by a view well away from the most recent screen.
    frames << noise(520, 450) << view(709);
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginScreenshot(QGuiApplication::primaryScreen(), page, false);
    overlay.updateSelection({10, 10, 260, 225}, {0, 0, 520, 450});
    overlay.beginScrolling(std::make_unique<Frames>(frames), true);
    auto* panel = overlay.scrollPanel_;
    QVERIFY(panel);
    auto* job = static_cast<ScrollCapture*>(panel->findChild<QThread*>());
    QVERIFY(job);
    auto* above = panel->findChild<QPushButton*>("scrollTrimAbove");
    auto* below = panel->findChild<QPushButton*>("scrollTrimBelow");
    auto* undo = panel->findChild<QPushButton*>("scrollUndoTrim");
    QVERIFY(above && below && undo);
    QTRY_VERIFY_WITH_TIMEOUT(job->progress().recovered && above->isEnabled() && below->isEnabled(),
                             2500);
    QCOMPARE(job->progress().position, 709);
    QCOMPARE(job->progress().direction, -1);
    QCOMPARE(job->progress().travel, qint64(2891));
    QVERIFY(!undo->isEnabled());
    above->click();
    QTRY_VERIFY_WITH_TIMEOUT(undo->isEnabled() && !above->isEnabled(), 1200);
    QCOMPARE(job->progress().size, QSize(520, 1541));
    QCOMPARE(job->progress().position, 0);
    below->click();
    QTRY_VERIFY_WITH_TIMEOUT(!below->isEnabled(), 1200);
    QCOMPARE(job->progress().size, QSize(520, 450));
    ScrollStitcher expected;
    expected.append(view(709));
    QCOMPARE(job->progress().preview, expected.preview({300, 800}));
    undo->click();
    QTRY_VERIFY_WITH_TIMEOUT(below->isEnabled(), 1200);
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(!undo->isEnabled(), 1200);
    QCOMPARE(job->progress().size, page.size());
    // Deliver the queued commands in order, even with no new capture frames.
    QTest::keyClick(&overlay, Qt::Key_J);
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier);
    QTest::keyClick(&overlay, Qt::Key_K);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 2500);
    QCOMPARE(saved.first().first().value<QImage>(), page.copy(0, 0, 520, 1159));
  }

  void trimThenExtend() {
    using Edit = ScrollStitcher::Edit;
    const auto page = noise(361, 2740);
    const auto view = [&](int y) { return page.copy(0, y, 361, 540); };
    ScrollStitcher stitch;
    QVERIFY(!stitch.edit(Edit::TrimAbove));
    for (int y = 2000; y >= 0; y -= 200) QCOMPARE(stitch.append(view(y)), Result::Added);
    QVERIFY(!stitch.edit(Edit::TrimAbove));
    QCOMPARE(stitch.append(view(988)), Result::Revisited);
    QVERIFY(stitch.edit(Edit::TrimAbove));
    QVERIFY(stitch.edit(Edit::TrimBelow));
    QCOMPARE(stitch.image(), view(988));
    QCOMPARE(stitch.append(view(1788)), Result::Revisited);
    QVERIFY(stitch.recovered());
    QCOMPARE(stitch.position(), 800);
    QCOMPARE(stitch.image(), page.copy(0, 988, 361, 1340));
    QCOMPARE(stitch.append(view(2000)), Result::Revisited);
    QCOMPARE(stitch.append(view(2200)), Result::Added);
    QVERIFY(stitch.edit(Edit::Undo));
    QCOMPARE(stitch.image(), page);
    QVERIFY(!stitch.canUndo());
    QVERIFY(!stitch.edit(Edit::Undo));
  }

  void reversals() {
    const QImage page = noise(351, 2400);
    ScrollStitcher stitch;
    for (int y : {742, 743, 932, 1098, 1110, 1062, 789,  510,  302,  85,
                  0,   102, 404, 703,  1001, 1103, 1300, 1597, 1803, 1983}) {
      QImage view = page.copy(0, y, 351, 417);
      view.setDevicePixelRatio(1.5);
      const auto r = stitch.append(view);
      QVERIFY2(r == Result::Added || r == Result::Revisited, qPrintable(QString::number(y)));
      QCOMPARE(stitch.append(view), Result::Unchanged);
    }
    QCOMPARE(stitch.position(), 1983);
    QCOMPARE(stitch.size(), page.size());
    QCOMPARE(stitch.image(), page);
    QCOMPARE(stitch.preview({200, 600}).size(), page.size().scaled(200, 600, Qt::KeepAspectRatio));
  }

  void stickyBars() {
    const auto page = document(665, 4511);
    ScrollStitcher stitch;
    for (int y :
         {360,  460,  310,  195,  0,    245,  487,  697,  700,  888,  1123, 1300, 1555, 1701,
          1986, 2206, 2269, 2390, 2617, 2681, 2900, 3180, 3383, 3559, 3668, 3802, 3982}) {
      auto view = page.copy(0, y, page.width(), 529);
      decorate(view);
      const auto r = stitch.append(view);
      QVERIFY2(r == Result::Added || r == Result::Revisited, qPrintable(QString::number(y)));
    }
    QImage expected = page;
    decorate(expected);
    QCOMPARE(stitch.image(), expected);
  }

  void motionAndScrollbar() {
    const auto page = document(783, 4126);
    ScrollStitcher stitch;
    for (int i = 0; i <= 20; ++i) {
      const int y = i * 176;
      auto view = page.copy(0, y, page.width(), 606);
      QPainter p(&view);
      p.fillRect(773, i * 24, 10, 102, Qt::gray);
      p.fillRect(600, 344, 65, 65, QColor::fromHsv(i * 17, 200, 200));
      p.end();
      QCOMPARE(stitch.append(view), Result::Added);
    }
    QCOMPARE(stitch.image().copy(0, 0, 580, page.height()), page.copy(0, 0, 580, page.height()));
  }

  void stationaryPage() {
    const auto page = document(760, 980);
    const auto box = noise(90, 64);
    auto view = [&](int y, int top) {
      QImage image = page.copy(0, y, 760, 600);
      QPainter p(&image);
      if (top > 0) p.drawImage(400, top, box);
      p.fillRect(751, top, 9, 85, QColor("#455bbd"));
      return image;
    };
    ScrollStitcher stitch;
    auto first = view(0, 245);
    QCOMPARE(stitch.append(first), Result::Added);
    for (int t : {244, 239, 232, 228, 190, 0})
      QCOMPARE(stitch.append(view(0, t)), Result::Unchanged);
    auto hovered = first;
    QPainter(&hovered).fillRect(35, 52, 110, 16, QColor("#999999"));
    QCOMPARE(stitch.append(hovered), Result::Unchanged);
    QCOMPARE(stitch.image(), first);
    QCOMPARE(stitch.append(view(94, 112)), Result::Added);
    QCOMPARE(stitch.size(), QSize(760, 694));
    QImage white(760, 600, QImage::Format_RGB32);
    white.fill(Qt::white);
    auto spinner = [&](int y) {
      auto idle = white;
      QPainter(&idle).drawImage(302, y, box);
      return idle;
    };
    ScrollStitcher idle;
    QCOMPARE(idle.append(spinner(263)), Result::Added);
    QCOMPARE(idle.append(spinner(238)), Result::Unchanged);
    QCOMPARE(idle.size(), white.size());
  }

  void sparseAndRepeatedRows() {
    for (int width : {217, 845, 1920}) {
      QImage page(width, 2320, QImage::Format_RGB32);
      page.fill(Qt::white);
      QPainter p(&page);
      QFont font("Arial");
      font.setPixelSize(16);
      p.setFont(font);
      for (int y = 0; y < page.height(); y += 40) {
        p.fillRect(0, y, width, 1, QColor("#aab5bc"));
        p.drawText(52, y + 24, QString::number(1110 + y / 40));
        p.drawText(123, y + 24, "AsterViewX");
      }
      p.end();
      ScrollStitcher stitch;
      for (int y : {0, 1, 2, 42, 122, 242, 282, 480, 532, 722, 980, 1270, 1503, 1720}) {
        const auto result = stitch.append(page.copy(0, y, width, 600));
        QVERIFY2(
            result == Result::Added,
            qPrintable(QString("%1 px, offset %2, result %3").arg(width).arg(y).arg(int(result))));
      }
      QCOMPARE(stitch.image(), page);
    }
  }

  void colorRounding() {
    auto page = document(640, 930);
    auto second = page.copy(0, 150, 640, 780);
    for (int y = 0; y < second.height(); ++y) {
      auto* row = reinterpret_cast<QRgb*>(second.scanLine(y));
      for (int x = 0; x < second.width(); ++x) {
        const auto c = row[x];
        row[x] = qRgb(qRed(c), qGreen(c), qMax(0, qBlue(c) - 1));
      }
    }
    ScrollStitcher stitch;
    QCOMPARE(stitch.append(page.copy(0, 0, 640, 780)), Result::Added);
    QCOMPARE(stitch.append(second), Result::Added);
    QCOMPARE(stitch.size(), page.size());
    QCOMPARE(stitch.image().copy(0, 780, 640, 150), second.copy(0, 630, 640, 150));
  }

  void spreadsheetGutter() {
    QImage page(3840, 1400, QImage::Format_RGB32);
    page.fill(Qt::white);
    QPainter p(&page);
    QFont font("Arial");
    font.setPixelSize(18);
    p.setFont(font);
    for (int y = 0; y < page.height(); y += 40) {
      p.fillRect(0, y, page.width(), 1, Qt::lightGray);
      p.drawText(6, y + 24, QString::number(1000 + y / 40));
      for (int x = 76; x < page.width(); x += 96) p.drawText(x, y + 24, "0.00");
    }
    p.end();
    ScrollStitcher stitch;
    for (int y : {0, 40, 120, 200, 320, 480, 560, 680})
      QCOMPARE(stitch.append(page.copy(0, y, page.width(), 720)), Result::Added);
    QCOMPARE(stitch.image(), page);
  }

  void horizontalJitter() {
    const auto page = document(660, 1520);
    ScrollStitcher stitch;
    QCOMPARE(stitch.append(page.copy(6, 0, 640, 480)), Result::Added);
    QCOMPARE(stitch.append(page.copy(9, 130, 640, 480)), Result::Added);
    QCOMPARE(stitch.append(page.copy(5, 260, 640, 480)), Result::Added);
    QCOMPARE(stitch.trim(), 4);
    QCOMPARE(stitch.image(), page.copy(9, 0, 636, 740));
    // A gradual sideways pan must not keep narrowing the image.
    QCOMPARE(stitch.append(page.copy(4, 390, 640, 480)), Result::NoMatch);
    QCOMPARE(stitch.image(), page.copy(9, 0, 636, 740));
    QCOMPARE(stitch.append(page.copy(6, 520, 640, 480)), Result::Added);
    QCOMPARE(stitch.image(), page.copy(9, 0, 636, 1000));
  }

  void recoverFromHistory() {
    auto page = document(612, 3000);
    for (bool sticky : {false, true}) {
      auto frame = [&](int y) {
        auto f = page.copy(0, y, 612, 480);
        if (sticky) decorate(f);
        return f;
      };
      ScrollStitcher stitch;
      for (int y = 0; y <= 2100; y += 140) QCOMPARE(stitch.append(frame(y)), Result::Added);
      const auto previous = stitch.image();
      QCOMPARE(stitch.append(noise(612, 480)), Result::NoMatch);
      QCOMPARE(stitch.position(), 2100);
      QCOMPARE(stitch.append(frame(0)), Result::Revisited);
      QVERIFY(stitch.recovered());
      QCOMPARE(stitch.position(), 0);
      QCOMPARE(stitch.append(frame(1307)),
               Result::Revisited);  // Never captured this exact viewport.
      QCOMPARE(stitch.position(), 1307);
      QCOMPARE(stitch.append(frame(2087)), Result::Revisited);
      QCOMPARE(stitch.image(), previous);
      QCOMPARE(stitch.append(frame(2280)), Result::Added);
      auto expected = page.copy(0, 0, 612, 2760);
      if (sticky) decorate(expected);
      QCOMPARE(stitch.image(), expected);
    }
  }

  void recoverAboveFirstFrame() {
    auto page = noise(530, 2550);
    ScrollStitcher stitch;
    for (int y = 1950; y >= 150; y -= 150)
      QCOMPARE(stitch.append(page.copy(0, y, 530, 600)), Result::Added);
    QCOMPARE(stitch.append(page.copy(0, 1823, 530, 600)), Result::Revisited);
    QCOMPARE(stitch.position(), 1673);
    QVERIFY(stitch.recovered());
    QCOMPARE(stitch.append(page.copy(0, 211, 530, 600)), Result::Revisited);
    QCOMPARE(stitch.append(page.copy(0, 0, 530, 600)), Result::Added);
    QCOMPARE(stitch.image(), page);
  }

  void refuseSimilarTemplates() {
    auto sheet = [](int base) {
      QImage page(900, 2000, QImage::Format_RGB32);
      page.fill(Qt::white);
      QPainter p(&page);
      QFont font("Arial");
      font.setPixelSize(17);
      p.setFont(font);
      for (int y = 0; y < page.height(); y += 40) {
        p.fillRect(0, y, 900, 1, Qt::lightGray);
        p.drawText(8, y + 24, QString::number(base + y / 40));
        for (int x = 85; x < 900; x += 85) p.drawText(x, y + 24, "0.00");
      }
      return page;
    };
    const auto a = sheet(4538), b = sheet(7914);
    for (int offset : {43, 112, 165, 218, 251, 313}) {
      ScrollStitcher stitch;
      auto first = a.copy(0, 0, 900, 540);
      QCOMPARE(stitch.append(first), Result::Added);
      QCOMPARE(stitch.append(b.copy(0, offset, 900, 540)), Result::NoMatch);
      QCOMPARE(stitch.image(), first);
      QCOMPARE(stitch.append(a.copy(0, offset, 900, 540)), Result::Added);
      QCOMPARE(stitch.image(), a.copy(0, 0, 900, 540 + offset));
    }
  }

  void rejectDistantRowsOnWideSheet_data() {
    QTest::addColumn<QString>("family");
    QTest::addColumn<int>("stretch");
    QTest::newRow("default") << QStringLiteral("Microsoft YaHei") << 100;
    QTest::newRow("sans") << QStringLiteral("DejaVu Sans") << 100;
    QTest::newRow("narrow") << QStringLiteral("Arial") << 65;
  }

  void rejectDistantRowsOnWideSheet() {
    QFETCH(QString, family);
    QFETCH(int, stretch);
    // Only the left two digits change. The rest of the row is identical,
    // including the last digits of the row number at some candidate shifts.
    for (int w : {1920, 3840}) {
      QImage page(w, 4600, QImage::Format_RGB32);
      page.fill(QColor("#f7f9fd"));
      QPainter p(&page);
      QFont font(family);
      font.setPixelSize(18);
      font.setStretch(stretch);
      p.setFont(font);
      p.setPen(QColor("#142539"));
      for (int y = 0; y < page.height(); y += 36) {
        p.fillRect(0, y, w, 1, QColor("#c9d2dd"));
        p.drawText(5, y + 22, QString::number(4825 + y / 36));
        for (int x = 85; x < w; x += 94) p.drawText(x, y + 22, "00.00");
      }
      p.end();
      const auto view = [&](int y) {
        auto frame = page.copy(0, y, w, 1080);
        QPainter painter(&frame);
        painter.fillRect(0, 0, w, 108, QColor("#2a72b9"));
        painter.fillRect(0, 1003, w, 77, QColor("#a4b581"));
        painter.end();
        return frame;
      };
      for (int i : {0, 1, 2, 4, 6, 8}) {
        ScrollStitcher stitch;
        const int start = 2173 + i * 13;
        const auto first = view(start);
        QCOMPARE(stitch.append(first), Result::Added);
        QCOMPARE(stitch.append(view(start + (i % 2 ? 1 : -1) * (1110 + i * 11))), Result::NoMatch);
        QCOMPARE(stitch.image(), first);
        QCOMPARE(stitch.append(view(start + 120)), Result::Added);
        QCOMPARE(stitch.shift(), 120);
      }
    }
  }

  void oneRowOfCaptions() {
    QImage page(370, 990, QImage::Format_RGB32);
    page.fill(QColor("#f7f9fd"));
    QPainter p(&page);
    QFont font("Arial");
    font.setPixelSize(15);
    p.setFont(font);
    for (int y = 0; y < page.height(); y += 165) {
      for (int x : {24, 180}) {
        p.fillRect(x, y + 10, 132, 143, QColor::fromHsv((x * 9 + y) % 360, 128, 194));
        p.setPen(Qt::white);
        p.drawText(x + 14, y + 74, QStringLiteral("Pic %1").arg(x * 16 + y * 5));
      }
    }
    p.end();
    ScrollStitcher stitch;
    QCOMPARE(stitch.append(page.copy(0, 0, 328, 330)), Result::Added);
    for (int i = 1; i <= 4; ++i)
      QCOMPARE(stitch.append(page.copy(i, 165 * i, 328, 330)), Result::Added);
    QCOMPARE(stitch.image(), page.copy(4, 0, 324, 990));
  }

  void restoreFloatingControls() {
    const auto page = noise(512, 1120);
    for (int step : {8, 40, 120})
      for (bool reverse : {false, true}) {
        ScrollStitcher stitch;
        for (int offset = 0; offset <= 720; offset += step) {
          auto view = page.copy(0, reverse ? 720 - offset : offset, 512, 400);
          QPainter p(&view);
          p.setPen(Qt::NoPen);
          p.setBrush(QColor("#1966a2"));
          p.drawEllipse(QRect(382, 160, 64, 64));
          p.fillRect(410, 174, 8, 36, Qt::white);
          p.fillRect(396, 188, 36, 8, Qt::white);
          p.end();
          QCOMPARE(stitch.append(view), Result::Added);
        }
        QVERIFY(!stitch.obstructed());
        QCOMPARE(stitch.image(), page);
      }
  }

  void keepUnseenContent() {
    auto page = document(650, 1420);
    ScrollStitcher stitch;
    for (int y = 0; y <= 900; y += 100) {
      auto view = page.copy(0, y, 650, 520);
      QPainter(&view).fillRect(510, 380, 56, 56, QColor("#dc12a1"));
      QCOMPARE(stitch.append(view), Result::Added);
    }
    QVERIFY(stitch.obstructed());
    // 16 rows of the last button were never visible in any frame.
    QPainter(&page).fillRect(510, 1320, 56, 16, QColor("#dc12a1"));
    QCOMPARE(stitch.image(), page);
  }

  void translucentButton() {
    const auto page = noise(560, 990);
    for (int step : {10, 50, 125}) {
      ScrollStitcher stitch;
      for (int y = 0; y <= 500; y += step) {
        auto f = page.copy(0, y, 560, 490);
        QPainter p(&f);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(40, 90, 245, 112));
        p.drawEllipse(QRect(365, 195, 80, 80));
        p.end();
        QCOMPARE(stitch.append(f), Result::Added);
      }
      QCOMPARE(stitch.image(), page);
    }
  }

  void lazyImageAndTransientChanges() {
    const auto page = document(665, 1360);
    const auto first = page.copy(0, 0, 665, 560);
    auto loading = first;
    QPainter(&loading).fillRect(70, 39, 260, 105, QColor("#cfd0d1"));
    ScrollStitcher stitch;
    QCOMPARE(stitch.append(loading), Result::Added);
    const auto revision = stitch.revision();
    QCOMPARE(stitch.append(first), Result::Unchanged);
    QVERIFY(stitch.pending());
    QCOMPARE(stitch.image(), loading);
    QCOMPARE(stitch.append(loading), Result::Unchanged);
    QVERIFY(!stitch.pending());
    for (int i = 0; i < 5; ++i) {
      auto movie = loading;
      QPainter(&movie).drawImage(70, 39, noise(260, 105, 75 + i));
      QCOMPARE(stitch.append(movie), Result::Unchanged);
    }
    QCOMPARE(stitch.image(), loading);
    for (int i = 0; i < 3; ++i) QCOMPARE(stitch.append(first), Result::Unchanged);
    QVERIFY(!stitch.pending());
    QVERIFY(stitch.revision() > revision);
    QCOMPARE(stitch.image(), first);
    for (int y = 160; y <= 800; y += 160)
      QCOMPARE(stitch.append(page.copy(0, y, 665, 560)), Result::Added);
    QCOMPARE(stitch.image(), page);
  }

  void imageLoadsDuringScroll() {
    const QRect photo(260, 240, 165, 90);
    auto page = document(640, 1360);
    QPainter(&page).drawImage(photo.topLeft(), noise(photo.width(), photo.height()));
    for (bool paused : {false, true})
      for (bool floating : {false, true}) {
        auto view = [&](int y) {
          auto frame = page.copy(0, y, 640, 560);
          if (floating) QPainter(&frame).fillRect(534, 330, 54, 54, QColor("#f22085"));
          return frame;
        };
        auto loading = view(0);
        QPainter(&loading).fillRect(photo, QColor("#d5d7db"));
        ScrollStitcher stitch;
        QCOMPARE(stitch.append(loading), Result::Added);
        if (paused) {
          QCOMPARE(stitch.append(view(0)), Result::Unchanged);
          QVERIFY(stitch.pending());
        }
        for (int y = 100; y <= 800; y += 100) QCOMPARE(stitch.append(view(y)), Result::Added);
        QCOMPARE(stitch.image(), page);
      }
  }

  void quietPageFinishesWithLoadedImage() {
    auto loaded = document(521, 498);
    auto loading = loaded;
    QPainter(&loading).fillRect(26, 20, 280, 110, QColor("#cfd0d1"));
    ScrollCapture job(std::make_unique<Frames>(QList<QImage>{loaded}), loading);
    job.start();
    QTRY_COMPARE_WITH_TIMEOUT(job.progress().state, ScrollCapture::State::Tracking, 1500);
    job.finish();
    QVERIFY(job.wait(1800));
    QCOMPARE(job.progress().moves, 0);
    QCOMPARE(job.result(), loaded);
    ScrollStitcher expected;
    expected.append(loaded);
    QCOMPARE(job.progress().preview, expected.preview({300, 800}));
  }

  void wheelFeedback() {
    using Action = ScrollPacer::Action;
    ScrollPacer pacer;
    QCOMPARE(pacer.advance(0, 0, 1, 600, false), Action::Send);
    QCOMPARE(pacer.units(), 120);
    // A slow response and successive frames of smooth scrolling.
    QCOMPARE(pacer.advance(345, 0, 1, 600, false), Action::Wait);
    QCOMPARE(pacer.advance(390, 35, 1, 600, false), Action::Wait);
    QCOMPARE(pacer.advance(440, 100, 1, 600, false), Action::Wait);
    QCOMPARE(pacer.advance(520, 290, 1, 600, false), Action::Wait);
    QCOMPARE(pacer.advance(610, 290, 1, 600, false), Action::Wait);
    QCOMPARE(pacer.advance(690, 290, 1, 600, false), Action::Send);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QVERIFY(pacer.units() < 120);
#endif
    QCOMPARE(pacer.advance(740, 320, -1, 600, false), Action::Reversed);

    ScrollPacer large;
    QCOMPARE(large.advance(0, 0, -1, 340, false), Action::Send);
    QCOMPARE(large.advance(50, 230, -1, 340, false), Action::Wait);
    QCOMPARE(large.advance(250, 230, -1, 340, false), Action::TooLarge);

    ScrollPacer bottom;
    QCOMPARE(bottom.advance(0, 55, 1, 580, true), Action::Wait);
    QCOMPARE(bottom.advance(150, 55, 1, 580, false), Action::Send);
    QCOMPARE(bottom.advance(550, 55, 1, 580, false), Action::Wait);
    QCOMPARE(bottom.advance(700, 55, 1, 580, false), Action::Send);
    QVERIFY(bottom.waiting(720));
    QCOMPARE(bottom.advance(1300, 55, 1, 580, false), Action::Stopped);

    ScrollPacer changing;
    QCOMPARE(changing.advance(0, 0, 1, 540, true), Action::Wait);
    QCOMPARE(changing.advance(900, 0, 1, 540, true), Action::Unstable);
    ScrollPacer delayed;
    QCOMPARE(delayed.advance(0, 0, 1, 540, false), Action::Send);
    QCOMPARE(delayed.advance(100, 65, 1, 540, true), Action::Wait);
    QCOMPARE(delayed.advance(800, 65, 1, 540, true), Action::Wait);
    QCOMPARE(delayed.advance(880, 65, 1, 540, false), Action::Send);
  }

  void lostOverlap() {
    const auto page = noise(400, 1200);
    ScrollStitcher stitch;
    QCOMPARE(stitch.append({}), Result::Invalid);
    QCOMPARE(stitch.append(page.copy(0, 0, 50, 300)), Result::Invalid);
    QCOMPARE(stitch.append(page.copy(0, 0, 400, 300)), Result::Added);
    QCOMPARE(stitch.append(page.copy(0, 80, 400, 300)), Result::Added);
    QCOMPARE(stitch.append(page.copy(0, 870, 400, 300)), Result::NoMatch);
    QCOMPARE(stitch.append(page.copy(0, 200, 399, 300)), Result::Invalid);
    QCOMPARE(stitch.image(), page.copy(0, 0, 400, 380));
    QCOMPARE(stitch.append(page.copy(0, 140, 400, 300)), Result::Added);
    QCOMPARE(stitch.image(), page.copy(0, 0, 400, 440));
  }

  void smallViewportDelayedWheel() {
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    QSKIP("This backend only supports whole wheel ticks.");
#endif
    using Action = ScrollPacer::Action;
    ScrollPacer pacer;
    QCOMPARE(pacer.advance(0, 0, -1, 270, false), Action::Send);
    QCOMPARE(pacer.units(), 60);
    // A sticky toolbar leaves only 186 moving pixels. After a 75 px step
    // the page will stall, then replay all input collected over 1370 ms.
    QCOMPARE(pacer.advance(50, 75, -1, 186, false), Action::Wait);
    QCOMPARE(pacer.advance(200, 75, -1, 186, false), Action::Send);
    QCOMPARE(pacer.units(), 30);
    int queued = 30;
    for (int t = 250; t < 1570; t += 50) {
      const auto action = pacer.advance(t, 75, -1, 186, false);
      if (action == Action::Send)
        queued += pacer.units();
      else
        QCOMPARE(action, Action::Wait);
    }
    QCOMPARE(queued, 60);
    QCOMPARE(pacer.advance(1600, 150, -1, 186, false), Action::Wait);
    QCOMPARE(pacer.advance(1800, 150, -1, 186, false), Action::Send);
    QCOMPARE(pacer.units(), 30);
    QCOMPARE(pacer.advance(1850, 187, -1, 186, false), Action::Wait);
    QCOMPARE(pacer.advance(2000, 187, -1, 186, false), Action::Send);
    QCOMPARE(pacer.units(), 30);
    QCOMPARE(pacer.advance(2600, 187, -1, 186, false), Action::Send);
    QCOMPARE(pacer.advance(3600, 187, -1, 186, false), Action::Stopped);
  }

  void ambiguity() {
    const auto strip = noise(200, 30);
    QImage repeats(200, 800, QImage::Format_RGB32);
    QPainter p(&repeats);
    for (int y = 0; y < 800; y += 30) p.drawImage(0, y, strip);
    p.end();
    ScrollStitcher stitch;
    QCOMPARE(stitch.append(repeats.copy(0, 0, 200, 410)), Result::Added);
    QCOMPARE(stitch.append(repeats.copy(0, 52, 200, 410)), Result::NoMatch);
    QCOMPARE(stitch.size(), QSize(200, 410));
  }

  void limit() {
    QVERIFY(ScrollStitcher::fits(4096, 12288));
    QVERIFY(!ScrollStitcher::fits(4096, 12289));
    const int maximum = ScrollStitcher::maxHeight;
    const auto page = noise(97, maximum + 99);
    ScrollStitcher stitch;
    for (int y = 0; y <= maximum - 1000; y += 500)
      QCOMPARE(stitch.append(page.copy(0, y, 97, 1000)), Result::Added);
    QCOMPARE(stitch.append(page.copy(0, maximum - 901, 97, 1000)), Result::Limit);
    QCOMPARE(stitch.image(), page.copy(0, 0, 97, maximum));
  }

  void throughput_data() {
    QTest::addColumn<QSize>("viewport");
    QTest::addColumn<int>("step");
    QTest::newRow("1080p") << QSize(1920, 1080) << 120;
    if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_SCROLL_4K"))
      QTest::newRow("2160p") << QSize(3840, 2160) << 64;
  }

  void throughput() {
    QFETCH(QSize, viewport);
    QFETCH(int, step);
    const auto page = document(viewport.width(), viewport.height() + step * 100);
    ScrollStitcher stitch;
    QVector<qint64> samples, matching, thumbnail;
    QElapsedTimer timer;
    for (int i = 0; i <= 100; ++i) {
      const auto view = page.copy(QRect(QPoint(0, i * step), viewport));
      timer.start();
      const auto result = stitch.append(view);
      const auto elapsed = timer.nsecsElapsed();
      matching << elapsed;
      if (i % 3 == 0) {
        stitch.preview({300, 800});
        thumbnail << timer.nsecsElapsed() - elapsed;
      }
      samples << timer.nsecsElapsed();
      QCOMPARE(result, Result::Added);
    }
    std::sort(samples.begin(), samples.end());
    std::sort(matching.begin(), matching.end());
    std::sort(thumbnail.begin(), thumbnail.end());
    timer.start();
    const auto output = stitch.image();
    const auto assembly = timer.nsecsElapsed();
    qInfo() << viewport << "ms/frame median" << samples[50] / 1e6 << "p95" << samples[95] / 1e6
            << "match+write median" << matching[50] / 1e6 << "preview median"
            << thumbnail[thumbnail.size() / 2] / 1e6 << "assemble ms" << assembly / 1e6;
    QCOMPARE(output, page);
  }
};

int main(int argc, char** argv) {
  configureDesktop();
  QApplication app(argc, argv);
  QTemporaryDir temp;
  if (!temp.isValid()) return 1;
  QCoreApplication::setOrganizationName("AsterViewXTests");
  QCoreApplication::setApplicationName("ScrollTests");
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
  QSettings().setValue("application/language",
                       qEnvironmentVariable("ASTERVIEWX_TEST_LANGUAGE", "zh_CN"));
  configureInterface();
  QApplication::setQuitOnLastWindowClosed(false);
  ScrollTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "ScrollTests.moc"
