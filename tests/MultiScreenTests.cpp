#include "app/AppStartup.h"
#include "ui/feedback/AppToolTip.h"
#include "capture/ScreenSelectionOverlay.h"
#include "capture/screenshot/ScreenshotDesktop.h"

#include <QApplication>
#include <QDir>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>
#include <algorithm>

namespace {
const QColor blue("#294977");
const QColor green("#20685e");

// Once the drag starts, the original window keeps receiving events. With
// different scale factors, its local position can differ from global - origin.
void drag(QWidget* window, QPoint start, QPoint end) {
  QTest::mousePress(window, Qt::LeftButton, {}, window->mapFromGlobal(start));
  const QPointF local = window->mapFromGlobal(end);
  QMouseEvent move(QEvent::MouseMove, local, end, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(window, &move);
  QMouseEvent release(QEvent::MouseButtonRelease, local, end, Qt::LeftButton, {}, Qt::NoModifier);
  QApplication::sendEvent(window, &release);
}
}  // namespace

class MultiScreenTests final : public QObject {
  Q_OBJECT
  QVector<ScreenshotDesktop::Frame> frames_;
  QRect a_, b_;
  qreal scale_ = 1;
  bool vertical_ = false;

 private slots:
  void initTestCase() {
    QCOMPARE(QGuiApplication::platformName(), QString("offscreen"));
    auto screens = QGuiApplication::screens();
    QCOMPARE(screens.size(), 2);
    if (screens.first()->name() != "A") screens.swapItemsAt(0, 1);
    a_ = screens[0]->geometry();
    b_ = screens[1]->geometry();
    vertical_ = a_.top() < 0;
    scale_ = vertical_ ? 1.5 : 2.0;
    QCOMPARE(a_, vertical_ ? QRect(0, -600, 800, 600) : QRect(-800, 0, 800, 600));
    QCOMPARE(b_, vertical_ ? QRect(-96, 0, 720, 640) : QRect(0, -80, 720, 640));
    QCOMPARE(screens[0]->virtualSiblings().size(), 2);

    // The offscreen plugin reads the same desktop origin for grabWindow(0)
    // on both screens. Grab each screen's own full-size, native-DPI card.
    for (auto* screen : screens) {
      const bool first = screen == screens.first();
      const qreal ratio = first ? 1.0 : scale_;
      QLabel card(nullptr, Qt::FramelessWindowHint);
      card.setStyleSheet(QString("background: %1; color: white; font-size: 28px;")
                             .arg((first ? blue : green).name()));
      card.setText(QString("Display %1   ·   %2%").arg(screen->name()).arg(qRound(100 * ratio)));
      card.setAlignment(Qt::AlignCenter);
      card.winId();
      card.windowHandle()->setScreen(screen);
      card.setGeometry(screen->geometry());
      card.show();
      QVERIFY(QTest::qWaitForWindowExposed(&card));
      QCOMPARE(card.devicePixelRatioF(), ratio);
      const auto image = card.grab().toImage();
      QCOMPARE(image.size(), screen->size() * ratio);
      frames_.append(ScreenshotDesktop::Frame{screen, screen->geometry(), image});
    }
  }

  void crossBoundary_data() {
    QTest::addColumn<bool>("reverse");
    QTest::newRow("A-to-B") << false;
    QTest::newRow("B-to-A") << true;
  }

  void crossBoundary() {
    QFETCH(bool, reverse);
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    QSignalSpy pinned(&overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    QSignalSpy cancelled(&overlay, &ScreenSelectionOverlay::cancelled);
    overlay.beginDesktopScreenshot(frames_, false, ScreenshotUnit::Pixels);
    QPointer<QWidget> other = overlay.findChild<QWidget*>("screenshotSurface");
    QVERIFY(other && other->isWindow() && other->isVisible());
    QCOMPARE(overlay.geometry(), a_);
    QCOMPARE(other->geometry(), b_);
    const QRect area = vertical_ ? QRect(84, -100, 320, 260) : QRect(-100, 144, 260, 210);
    QWidget* origin = reverse ? other.data() : &overlay;
    drag(origin, reverse ? area.bottomRight() : area.topLeft(),
         reverse ? area.topLeft() : area.bottomRight());
    auto* bar = other->findChild<QWidget*>("screenshotToolbar");
    QVERIFY(bar && bar->isVisible() && other->rect().contains(bar->geometry()));
    auto* label = overlay.findChild<QLabel*>("selectionSize");
    QVERIFY(label && label->isVisible());
    const auto pixels = area.size() * scale_;
    QCOMPARE(label->text(), QString("%1 × %2 px").arg(pixels.width()).arg(pixels.height()));
    // A border at the edge of either window would cut the live preview in two.
    for (auto* view : {static_cast<QWidget*>(&overlay), other.data()}) {
      QImage preview(view->size(), QImage::Format_RGB32);
      preview.fill(Qt::black);
      view->render(&preview, {}, {}, QWidget::DrawWindowBackground);
      const auto edge = view == &overlay ? -1 : 0;
      const auto point = vertical_ ? QPoint(area.center().x(), edge) : QPoint(edge, area.center().y());
      QCOMPARE(preview.pixelColor(point - view->pos()), view == &overlay ? blue : green);
    }
    QTest::keyClick(origin, Qt::Key_S);
    QVERIFY(!overlay.findChild<QWidget*>("scrollCapturePanel"));
    QVERIFY(overlay.isVisible() && other->isVisible());
    QTest::keyClick(origin, Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(pinned.size(), 1);
    QCOMPARE(pinned.first().at(1).toRect(), area);
    QImage expected(area.size() * scale_, QImage::Format_RGB32);
    expected.fill(green);
    QPainter(&expected).fillRect(QRect(QPoint(), area.intersected(a_).size() * scale_), blue);
    QCOMPARE(pinned.first().first().value<QImage>().convertToFormat(QImage::Format_RGB32), expected);

    QTest::keyClick(&overlay, Qt::Key_L);
    const QPoint inset(20, 20);
    drag(origin, reverse ? area.bottomRight() - inset : area.topLeft() + inset,
         reverse ? area.topLeft() + inset : area.bottomRight() - inset);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.size(), 1);
    const auto marked = saved.first().first().value<QImage>().convertToFormat(QImage::Format_RGB32);
    for (const auto& screen : {a_, b_}) {
      const auto part = area.intersected(screen).translated(-area.topLeft());
      const QRect pixels(part.topLeft() * scale_, part.size() * scale_);
      QVERIFY(marked.copy(pixels) != expected.copy(pixels));
    }
    QTest::keyClick(&overlay, Qt::Key_Z, Qt::ControlModifier);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.size(), 2);
    QCOMPARE(saved.last().first().value<QImage>().convertToFormat(QImage::Format_RGB32), expected);
    QTest::keyClick(other, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::keyClick(other, Qt::Key_Return);
    QCOMPARE(saved.size(), 3);
    QCOMPARE(saved.last().first().value<QImage>(), marked);
    QTest::keyClick(origin, Qt::Key_Escape);
    QCOMPARE(cancelled.size(), 1);
    QVERIFY(!overlay.isVisible() && (!other || !other->isVisible()));
  }

  void startOnSecondDisplay() {
    QCursor::setPos(b_.topLeft() + QPoint(110, 90));
    ScreenSelectionOverlay overlay;
    QSignalSpy color(&overlay, &ScreenSelectionOverlay::colorPicked);
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotSaveAsRequested);
    QSignalSpy ocr(&overlay, &ScreenSelectionOverlay::screenshotOcrRequested);
    overlay.beginDesktopScreenshot({frames_[1], frames_[0]}, false);
    QCOMPARE(overlay.geometry(), b_);
    auto* other = overlay.findChild<QWidget*>("screenshotSurface");
    QVERIFY(other);
    QCOMPARE(other->geometry(), a_);
    QTest::keyClick(&overlay, Qt::Key_C);
    QCOMPARE(color.size(), 1);
    QCOMPARE(color.takeFirst().first().toString(), green.name().toUpper());
    const QPoint sample(82, 76);
    QMouseEvent move(QEvent::MouseMove, sample, a_.topLeft() + sample, Qt::NoButton, {}, {});
    QApplication::sendEvent(other, &move);
    QTest::keyClick(other, Qt::Key_C);
    QCOMPARE(color.size(), 1);
    QCOMPARE(color.takeFirst().first().toString(), blue.name().toUpper());
    QTest::keyClick(other, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(other, Qt::Key_S, Qt::ControlModifier);
    QCOMPARE(saved.size(), 1);
    const auto original = saved.first().first().value<QImage>();
    QCOMPARE(original.size(), a_.united(b_).size() * scale_);
    QTest::keyClick(other, Qt::Key_T);
    QTest::mouseClick(other, Qt::LeftButton, {}, sample);
    auto* text = other->findChild<QPlainTextEdit*>("annotationText");
    QVERIFY(text && text->isVisible());
    QTest::keyClicks(text, "A");
    QTest::keyClick(text, Qt::Key_Return);
    QTest::keyClick(other, Qt::Key_E);
    QCOMPARE(ocr.size(), 1);
    const auto annotated = ocr.first().first().value<QImage>();
    QVERIFY(annotated != original);
    const QRect bPixels((b_.topLeft() - a_.united(b_).topLeft()) * scale_, b_.size() * scale_);
    QCOMPARE(annotated.copy(bPixels), original.copy(bPixels));
    QTest::keyClick(other, Qt::Key_Escape);
    QVERIFY(!overlay.isVisible() && !other->isVisible());
  }

  void moveToolbarAcrossDisplays() {
    ScreenSelectionOverlay overlay;
    overlay.beginDesktopScreenshot(frames_, false, ScreenshotUnit::Pixels);
    auto* other = overlay.findChild<QWidget*>("screenshotSurface");
    QVERIFY(other);
    const QRect area = vertical_ ? QRect(84, -100, 320, 260) : QRect(-100, 144, 260, 210);
    drag(&overlay, area.topLeft(), area.bottomRight());
    auto* bar = other->findChild<QWidget*>("screenshotToolbar");
    QVERIFY(bar && bar->isVisible());
    auto* grip = bar->findChild<QWidget*>("shotGrip");
    QVERIFY(grip);
    const auto center = [grip] { return grip->mapToGlobal(grip->rect().center()); };
    // An expanded options row may flip above the tools at the seam. The
    // grip should stay under the pointer across the flip and tool changes.
    QTest::keyClick(other, Qt::Key_M);
    for (auto* view : {static_cast<QWidget*>(&overlay), other}) {
      const QPoint target = view->geometry().topLeft() + QPoint(42, 96);
      drag(grip, center(), target);
      QCOMPARE(bar->parentWidget(), view);
      QCOMPARE(center(), target);
      QTest::keyClick(view, Qt::Key_R);
      QCOMPARE(center(), target);
      QCOMPARE(bar->parentWidget(), view);
      QCOMPARE(bar->devicePixelRatioF(), view->devicePixelRatioF());
      QVERIFY(view->rect().contains(bar->geometry()));
      for (auto* button : bar->findChildren<QPushButton*>()) {
        if (button->isVisible())
          QVERIFY(bar->rect().contains(QRect(button->mapTo(bar, QPoint()), button->size())));
      }
      QTest::keyClick(view, Qt::Key_V);
      QCOMPARE(center(), target);
      const QPoint bottom = view->geometry().bottomLeft() + QPoint(42, -40);
      drag(grip, center(), bottom);
      QTest::keyClick(view, Qt::Key_M);
      QCOMPARE(center(), bottom);
      QVERIFY(view->rect().contains(bar->geometry()));
    }
    QTest::keyClick(other, Qt::Key_V);
    // Moving the selection restores automatic placement and the native size.
    const auto inside = area.topLeft() + QPoint(20, 20);
    drag(&overlay, inside, a_.topLeft() + QPoint(160, 150));
    QCOMPARE(bar->parentWidget(), &overlay);
    auto* label = overlay.findChild<QLabel*>("selectionSize");
    QVERIFY(label && label->isVisible());
    QCOMPARE(label->text(), QString("%1 × %2 px").arg(area.width()).arg(area.height()));
  }

  void controlsAtDisplayEdges() {
    ScreenSelectionOverlay overlay;
    overlay.beginDesktopScreenshot(frames_, false, ScreenshotUnit::Pixels);
    auto* other = overlay.findChild<QWidget*>("screenshotSurface");
    auto* label = overlay.findChild<QLabel*>("selectionSize");
    auto* bar = overlay.findChild<QWidget*>("screenshotToolbar");
    QVERIFY(other && label && bar);
    for (auto* view : {static_cast<QWidget*>(&overlay), other}) {
      // Simulate a camera housing on one screen only.
      view->setContentsMargins(0, view == other ? 38 : 0, 0, 0);
      for (const int y : {view->height() - 151, 4}) {
        const QRect region(184, y, 310, 132);
        drag(view, view->mapToGlobal(region.topLeft()), view->mapToGlobal(region.bottomRight()));
        for (auto key : {Qt::Key_V, Qt::Key_M, Qt::Key_R, Qt::Key_V}) {
          QTest::keyClick(view, key);
          for (auto* widget : {bar, static_cast<QWidget*>(label)}) {
            QCOMPARE(widget->parentWidget(), view);
            QVERIFY(widget->isVisible());
            QVERIFY(view->contentsRect().contains(widget->geometry()));
            QVERIFY(!region.intersects(widget->geometry()));
          }
          QVERIFY(!bar->geometry().intersects(label->geometry()));
        }
      }
    }
  }

  void offsetDisplays_data() { crossBoundary_data(); }

  void offsetDisplays() {
    QFETCH(bool, reverse);
    ScreenSelectionOverlay overlay;
    QSignalSpy pinned(&overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    overlay.beginDesktopScreenshot(frames_, false, ScreenshotUnit::Pixels);
    auto* other = overlay.findChild<QWidget*>("screenshotSurface");
    QVERIFY(other);
    // Both the default toolbar corner and the default size-label corner
    // fall into gaps. Only the ascending diagonal is on the desktop.
    const QRect area = vertical_ ? QRect(-52, -240, 770, 472) : QRect(-260, -48, 480, 634);
    QVERIFY(!QGuiApplication::screenAt(area.topLeft()));
    QVERIFY(!QGuiApplication::screenAt(area.bottomRight()));
    const auto first = vertical_ ? area.topRight() : area.bottomLeft();
    const auto last = vertical_ ? area.bottomLeft() : area.topRight();
    drag(reverse ? other : &overlay, reverse ? last : first, reverse ? first : last);
    auto* bar = overlay.findChild<QWidget*>("screenshotToolbar");
    auto* label = overlay.findChild<QLabel*>("selectionSize");
    QVERIFY(bar && label);
    QTest::keyClick(other, Qt::Key_M);
    for (auto* widget : {bar, static_cast<QWidget*>(label)}) {
      QVERIFY(widget->isVisible());
      QVERIFY(widget->window()->contentsRect().contains(widget->geometry()));
      QVERIFY(widget->window()->geometry().intersects(area));
    }
    if (bar->window() == label->window()) QVERIFY(!bar->geometry().intersects(label->geometry()));

    QImage expected(area.size() * scale_, QImage::Format_RGB32);
    expected.fill(Qt::black);
    for (auto* view : {static_cast<QWidget*>(&overlay), other}) {
      const QRect part = area.intersected(view->geometry());
      const QRect pixels((part.topLeft() - area.topLeft()) * scale_, part.size() * scale_);
      QPainter(&expected).fillRect(pixels, view == other ? green : blue);
      // The resize handle belongs in the middle of the visible edge.
      QImage preview(view->size(), QImage::Format_RGB32);
      view->render(&preview, {}, {}, QWidget::DrawWindowBackground);
      const int y = part.top() == area.top() ? area.top() : area.bottom();
      const int x = part.left() == area.left() ? area.left() : area.right();
      // Check just inside the handle, away from the two-point outline.
      for (const auto& point : {QPoint(part.center().x(), y + (y == area.top() ? 3 : -3)),
                                QPoint(x + (x == area.left() ? 3 : -3), part.center().y())})
        QCOMPARE(preview.pixelColor(point - view->pos()), QColor("#5b73ff"));
    }
    QTest::keyClick(&overlay, Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(pinned.size(), 1);
    QCOMPARE(pinned.first().at(1).toRect(), area);
    QCOMPARE(pinned.first().first().value<QImage>().convertToFormat(QImage::Format_RGB32), expected);
  }

  void toolbarUsesFreeSpaceOnOtherDisplay() {
    ScreenSelectionOverlay overlay;
    overlay.beginDesktopScreenshot(frames_, false);
    auto* other = overlay.findChild<QWidget*>("screenshotSurface");
    auto* bar = overlay.findChild<QWidget*>("screenshotToolbar");
    QVERIFY(other && bar);
    const QRect area = vertical_ ? QRect(70, -180, 358, 812) : QRect(-360, 40, 580, 545);
    drag(&overlay, vertical_ ? area.topLeft() : area.bottomLeft(),
         vertical_ ? area.bottomRight() : area.topRight());
    for (auto key : {Qt::Key_V, Qt::Key_M}) {
      QTest::keyClick(&overlay, key);
      QVERIFY(bar->isVisible());
      QCOMPARE(bar->parentWidget(), vertical_ ? &overlay : other);
      QVERIFY(!QRect(bar->mapToGlobal(QPoint()), bar->size()).intersects(area));
    }
  }

  void keyboardAvoidsGaps() {
    ScreenSelectionOverlay overlay;
    QSignalSpy pinned(&overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    overlay.beginDesktopScreenshot(frames_, false, ScreenshotUnit::Pixels);
    const QRect area = vertical_ ? QRect(0, -202, 10, 12) : QRect(-202, 0, 12, 10);
    drag(&overlay, area.topLeft(), area.bottomRight());
    for (int n = 0; n < 12; ++n)
      QTest::keyClick(&overlay, vertical_ ? Qt::Key_Left : Qt::Key_Up);
    QTest::keyClick(&overlay, Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(pinned.size(), 1);
    QCOMPARE(pinned.first().at(1).toRect(), area.translated(vertical_ ? QPoint(-9, 0) : QPoint(0, -9)));
  }

  void roundedDisplayEdge() {
    // The last physical column/row on a scaled display can arrive as the
    // first logical point beyond it. The other screen extends farther.
    const QPoint start = vertical_ ? QPoint(550, -40) : QPoint(-40, 480);
    const QPoint end = vertical_ ? QPoint(b_.right(), 52) : QPoint(52, b_.bottom());
    const QPoint past = end + (vertical_ ? QPoint(1, 0) : QPoint(0, 1));
    ScreenSelectionOverlay overlay;
    QSignalSpy copied(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginDesktopScreenshot(frames_, false);
    drag(&overlay, start, past);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(copied.size(), 1);
    const auto image = copied.first().first().value<QImage>();
    QCOMPARE(image.size(), QRect(start, end).size() * scale_);
    QCOMPARE(image.pixelColor(image.rect().bottomRight()), green);
  }

  void roundedLogicalSize() {
    // A 1280 x 720 Windows display at 175% has 731 x 411 logical points.
    // Inferring its scale as 720 / 411 adds pixels to a wide selection.
    QImage a(1280, 720, QImage::Format_RGB32), b(800, 600, QImage::Format_RGB32);
    a.setDevicePixelRatio(1.75);
    a.fill(blue);
    b.fill(green);
    ScreenshotDesktop desktop;
    const QPoint next = vertical_ ? QPoint(0, 720) : QPoint(1280, 0);
    QVERIFY(desktop.reset({{nullptr, QRect(QPoint(), QSize(731, 411)), a},
                           {nullptr, QRect(next, b.size()), b}}, {a.size(), b.size()}));
    const QRect area = vertical_ ? QRect(32, 211, 600, 400) : QRect(331, 48, 800, 320);
    const auto size = area.size() * 1.75;
    QCOMPARE(desktop.pixelSize(area), size);
    QImage expected(size, QImage::Format_RGB32);
    expected.fill(green);
    QPainter(&expected).fillRect(vertical_ ? QRect(0, 0, 1050, 350) : QRect(0, 0, 700, 560), blue);
    QCOMPARE(desktop.selection(area), expected);
    QCOMPARE(desktop.selection(desktop.tile(0)).size(), a.size());
  }

  void nativeOriginsAndFractionalSeam() {
    QImage a(150, 120, QImage::Format_RGB32), b(100, 80, QImage::Format_RGB32);
    a.fill(blue);
    b.fill(green);
    ScreenshotDesktop desktop;
    // A 150% screen precedes a 100% screen. The OS reports the latter's
    // position in physical pixels. Frame order follows the pointer.
    const QPoint next = vertical_ ? QPoint(0, 120) : QPoint(150, 0);
    QVERIFY(desktop.reset({{nullptr, QRect(next, b.size()), b}, {nullptr, b.rect(), a}},
                          {b.size(), a.size()}));
    QCOMPARE(desktop.tile(1), b.rect());
    QCOMPARE(desktop.tile(0).topLeft(), vertical_ ? QPoint(0, 80) : QPoint(100, 0));
    const QRect seam = vertical_ ? QRect(4, 77, 20, 6) : QRect(97, 4, 6, 20);
    QImage expected(seam.size() * 1.5, QImage::Format_RGB32);
    expected.fill(green);
    QPainter(&expected).fillRect(vertical_ ? QRect(0, 0, 30, 5) : QRect(0, 0, 5, 30), blue);
    QCOMPARE(desktop.selection(seam), expected);
  }

  void singleScreenAndSelectAll() {
    ScreenSelectionOverlay overlay;
    QSignalSpy saved(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginDesktopScreenshot(frames_, false, ScreenshotUnit::Pixels);
    auto* other = overlay.findChild<QWidget*>("screenshotSurface");
    QVERIFY(other);
    for (auto* window : {static_cast<QWidget*>(&overlay), other}) {
      const QRect area(window->geometry().topLeft() + QPoint(40, 50), QSize(200, 120));
      drag(window, area.topLeft(), area.bottomRight());
      QTest::keyClick(&overlay, Qt::Key_Return);
      QCOMPARE(saved.size(), 1);
      const auto shot = saved.takeFirst().first().value<QImage>();
      QCOMPARE(shot.size(), area.size() * (window == other ? scale_ : 1.0));
      QCOMPARE(shot.pixelColor(shot.rect().center()), window == other ? green : blue);
    }
    QTest::keyClick(&overlay, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(&overlay, Qt::Key_Return);
    QCOMPARE(saved.size(), 1);
    const auto all = saved.first().first().value<QImage>();
    QCOMPARE(all.size(), a_.united(b_).size() * scale_);
    QCOMPARE(all.pixelColor(0, 0), QColor(Qt::black));
    QCOMPARE(all.pixelColor(all.width() - 1, all.height() - 1), QColor(Qt::black));
    const auto path = qEnvironmentVariable("ASTERVIEWX_TEST_UI");
    if (!path.isEmpty())
      QVERIFY(all.save(QDir(path).filePath(vertical_ ? "desktop-vertical.png" : "desktop-horizontal.png")));
  }
};

class ThreeScreenTests final : public QObject {
  Q_OBJECT

 private slots:
  void fractionalOrigins() {
    // The 1.5x screen has a negative system origin. On macOS the Retina
    // screen has twice as many pixels as AppKit points. All three have a
    // 100 x 80 Qt canvas. Preserve the real offsets along each shared edge.
    QImage first(150, 120, QImage::Format_RGB32);
    QImage middle(200, 160, QImage::Format_RGB32);
    QImage last(100, 80, QImage::Format_RGB32);
    first.fill(blue);
    middle.fill(green);
    last.fill(Qt::yellow);
    const QSize size(100, 80);
    for (bool vertical : {false, true}) {
      const QPoint negative = vertical ? QPoint(12, -120) : QPoint(-150, 12);
      const QPoint positive = vertical ? QPoint(20, 80) : QPoint(100, 20);
      ScreenshotDesktop desktop;
      QVERIFY(desktop.reset({{nullptr, QRect(positive, size), last},
                             {nullptr, QRect(negative, size), first},
                             {nullptr, QRect(QPoint(), size), middle}},
                            {size, first.size(), size}));
      const auto bounds = vertical ? QSize(120, 240) : QSize(300, 100);
      QCOMPARE(desktop.bounds().size(), bounds);
      QImage expected(bounds * 2, QImage::Format_RGB32);
      expected.fill(Qt::black);
      QPainter p(&expected);
      p.fillRect(QRect(vertical ? QPoint(24, 0) : QPoint(0, 24), size * 2), blue);
      p.fillRect(QRect(vertical ? QPoint(0, 160) : QPoint(200, 0), size * 2), green);
      p.fillRect(QRect(vertical ? QPoint(40, 320) : QPoint(400, 40), size * 2), Qt::yellow);
      p.end();
      QCOMPARE(desktop.selection(desktop.bounds()), expected);
    }
  }

  void threeWayJunction() {
    // Two auxiliary screens share a side of the main display. The screen
    // preceding their joint is at 150%. Keep the joint on all three edges.
    const QSize size(100, 80);
    QImage scaled(size * 1.5, QImage::Format_RGB32);
    QImage main(size * 2, QImage::Format_RGB32);
    QImage other(size, QImage::Format_RGB32);
    scaled.fill(blue);
    main.fill(green);
    other.fill(Qt::yellow);
    for (bool above : {false, true}) {
      const QPoint a = above ? QPoint(-100, -120) : QPoint(100, -80);
      const QPoint b = above ? QPoint(50, -80) : QPoint(100, 40);
      ScreenshotDesktop desktop;
      QVERIFY(desktop.reset({{nullptr, QRect(a, size), scaled},
                             {nullptr, QRect(b, size), other},
                             {nullptr, QRect(QPoint(), size), main}},
                            {scaled.size(), size, size}));
      const auto joint = desktop.tile(2).topLeft() + (above ? QPoint(50, 0) : QPoint(100, 40));
      QImage expected(40, 40, QImage::Format_RGB32);
      expected.fill(green);
      QPainter p(&expected);
      p.fillRect(above ? 0 : 20, 0, 20, 20, blue);
      p.fillRect(20, above ? 0 : 20, 20, 20, Qt::yellow);
      p.end();
      QCOMPARE(desktop.selection(QRect(joint - QPoint(10, 10), QSize(20, 20))), expected);
    }
  }

  void staggeredScreens_data() {
    QTest::addColumn<int>("first");
    QTest::addColumn<bool>("reverse");
    QTest::newRow("start-left") << 0 << false;
    QTest::newRow("start-middle") << 1 << true;
    QTest::newRow("start-right") << 2 << true;
  }

  void staggeredScreens() {
    QFETCH(int, first);
    QFETCH(bool, reverse);
    QCOMPARE(QGuiApplication::platformName(), QString("offscreen"));
    auto screens = QGuiApplication::screens();
    QCOMPARE(screens.size(), 3);
    std::sort(screens.begin(), screens.end(), [](QScreen* a, QScreen* b) {
      return a->geometry().left() < b->geometry().left();
    });
    const QColor colors[] = {blue, green, QColor("#8d542e")};
    const qreal scales[] = {1, 2, 1.5};
    const QPoint left(-229, 736), right(1030, -64);
    const QRect area(QPoint(left.x(), right.y()), QPoint(right.x(), left.y()));
    QImage expected(area.size() * 2, QImage::Format_RGB32);
    expected.fill(Qt::black);
    QVector<ScreenshotDesktop::Frame> frames;
    for (int i = 0; i < 3; ++i) {
      auto* screen = screens[i];
      QCOMPARE(screen->devicePixelRatio(), scales[i]);
      const auto bounds = screen->geometry();
      QImage card(bounds.size() * scales[i], QImage::Format_RGB32);
      card.fill(colors[i]);
      frames.append({screen, bounds, card});
      const auto part = bounds.intersected(area).translated(-area.topLeft());
      QVERIFY(!part.isEmpty());
      QPainter(&expected).fillRect(QRect(part.topLeft() * 2, part.size() * 2), colors[i]);
    }
    // The window hosting the overlay depends on where the hotkey was pressed.
    frames.swapItemsAt(0, first);
    ScreenSelectionOverlay overlay;
    QSignalSpy pinned(&overlay, &ScreenSelectionOverlay::screenshotPinRequested);
    QSignalSpy copied(&overlay, &ScreenSelectionOverlay::screenshotRequested);
    overlay.beginDesktopScreenshot(frames, false, ScreenshotUnit::Pixels);
    auto views = overlay.findChildren<QWidget*>("screenshotSurface");
    views.prepend(&overlay);
    QCOMPARE(views.size(), 3);
    QCOMPARE(overlay.geometry(), screens[first]->geometry());
    std::sort(views.begin(), views.end(), [](QWidget* a, QWidget* b) { return a->x() < b->x(); });
    for (int i = 0; i < 3; ++i) {
      QCOMPARE(views[i]->geometry(), screens[i]->geometry());
      QCOMPARE(views[i]->devicePixelRatioF(), scales[i]);
    }
    auto* origin = reverse ? views.last() : views.first();
    drag(origin, reverse ? right : left, reverse ? left : right);
    auto* bar = overlay.findChild<QWidget*>("screenshotToolbar");
    auto* label = overlay.findChild<QLabel*>("selectionSize");
    QVERIFY(bar && bar->isVisible() && label && label->isVisible());
    QCOMPARE(label->text(), QString("2520 × 1602 px"));
    QVERIFY(!QRect(bar->mapToGlobal(QPoint()), bar->size()).intersects(area));
    QTest::keyClick(origin, Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(pinned.size(), 1);
    QCOMPARE(pinned.first().at(1).toRect(), area);
    QCOMPARE(pinned.first().at(0).value<QImage>().convertToFormat(QImage::Format_RGB32), expected);

    // The right-hand screen needs a compact toolbar. Move all the way back
    // across the middle display while the options row is expanded.
    auto* grip = bar->findChild<QWidget*>("shotGrip");
    auto* copy = bar->findChild<QPushButton*>("captureAction");
    QVERIFY(grip && copy);
    const auto center = [grip] { return grip->mapToGlobal(grip->rect().center()); };
    QTest::keyClick(origin, Qt::Key_M);
    for (int i : {0, 1, 2, 0}) {
      auto* host = views[i];
      const auto target = host->geometry().topLeft() + QPoint(52, 92);
      drag(grip, center(), target);
      QCOMPARE(bar->parentWidget(), host);
      QCOMPARE(center(), target);
      QCOMPARE(bar->devicePixelRatioF(), scales[i]);
      QVERIFY(host->contentsRect().contains(bar->geometry()));
      if (label->parentWidget() == host) QVERIFY(!label->geometry().intersects(bar->geometry()));
      const auto pos = copy->rect().center();
      QHelpEvent hover(QEvent::ToolTip, pos, copy->mapToGlobal(pos));
      QApplication::sendEvent(copy, &hover);
      QWidget* tip = nullptr;
      for (auto* child : host->findChildren<QWidget*>("appToolTip", Qt::FindDirectChildrenOnly))
        if (child->isVisible()) tip = child;
      QVERIFY(tip && !tip->isWindow());
      QCOMPARE(tip->devicePixelRatioF(), scales[i]);
      QVERIFY(host->contentsRect().contains(tip->geometry()));
      QVERIFY(!tip->geometry().intersects(QRect(copy->mapTo(host, QPoint()), copy->size())));
      AppToolTip::hideText();
    }
    QTest::keyClick(origin, Qt::Key_L);
    drag(origin, reverse ? right : left, reverse ? left : right);
    QTest::keyClick(origin, Qt::Key_Return);
    QCOMPARE(copied.size(), 1);
    const auto marked = copied.takeFirst().first().value<QImage>().convertToFormat(QImage::Format_RGB32);
    for (auto* view : views) {
      const auto part = view->geometry().intersected(area).translated(-area.topLeft());
      const QRect pixels(part.topLeft() * 2, part.size() * 2);
      QVERIFY(marked.copy(pixels) != expected.copy(pixels));
    }
    QTest::keyClick(views[1], Qt::Key_Z, Qt::ControlModifier);
    QTest::keyClick(views[2], Qt::Key_Return);
    QCOMPARE(copied.size(), 1);
    QCOMPARE(copied.first().first().value<QImage>().convertToFormat(QImage::Format_RGB32), expected);
    QTest::keyClick(views[2], Qt::Key_Escape);
    for (auto* view : views) QVERIFY(!view->isVisible());
  }
};

int main(int argc, char** argv) {
  configureDesktop();
  QApplication app(argc, argv);
  QTemporaryDir profile;
  if (!profile.isValid()) return 1;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile.path());
  configureInterface();
  if (QGuiApplication::screens().size() == 3) {
    ThreeScreenTests tests;
    return QTest::qExec(&tests, argc, argv);
  }
  MultiScreenTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "MultiScreenTests.moc"
