#include "ocr/OcrOverlay.h"

#include <QApplication>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>

namespace {
struct Viewer {
  QGraphicsScene scene{0, 0, 240, 160};
  QGraphicsView view{&scene};
  OcrOverlay overlay{&view};
  QPair<int, int> selection{-1, -1};

  explicit Viewer(int rotation = 0, int zoom = 1) {
    view.setAttribute(Qt::WA_DontShowOnScreen);
    view.setDragMode(QGraphicsView::ScrollHandDrag);
    view.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view.resize(560, 540);
    view.scale(zoom, zoom);
    view.rotate(rotation);
    overlay.setPage({240, 160}, rotation);
    overlay.setLayout(Ocr::Layout({Ocr::Line{{"Alpha", {20, 12, 50, 18}}},
                                   Ocr::Line{{"Beta", {20, 50, 40, 18}}}}));
    QObject::connect(&overlay, &OcrOverlay::selectionChanged, &view,
                     [this](int anchor, int end) { selection = {anchor, end}; });
    view.show();
  }

  // Derive the displayed image corner independently of the overlay transform.
  QPoint origin() const { return view.mapFromScene(scene.sceneRect()).boundingRect().topLeft(); }

  void mouse(QEvent::Type type, QPoint pos) {
    auto* viewport = view.viewport();
    QMouseEvent event(type, pos, viewport->mapToGlobal(pos),
                      type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(viewport, &event);
  }

  void drag(QPoint from, QPoint to) {
    mouse(QEvent::MouseButtonPress, from);
    mouse(QEvent::MouseMove, to);
    mouse(QEvent::MouseButtonRelease, to);
  }
};
}  // namespace

class OcrOverlayTests final : public QObject {
  Q_OBJECT

 private slots:
  void rotatedSelection() {
    for (int rotation : {0, 90, 180, 270}) {
      Viewer v(rotation, 2);
      const auto first = v.origin() + QPoint(30, 20) * 2;
      const auto second = v.origin() + QPoint(50, 60) * 2;
      v.drag(first, second);
      QCOMPARE(v.selection, qMakePair(1, 9));
      v.drag(second, first);
      QCOMPARE(v.selection, qMakePair(9, 1));
      v.mouse(QEvent::MouseButtonDblClick, second);
      v.mouse(QEvent::MouseButtonRelease, second);
      QCOMPARE(v.selection, qMakePair(6, 10));
    }
  }

  void panAndReveal() {
    Viewer v;
    v.view.resize(120, 100);
    v.view.centerOn(120, 80);
    const int before = v.view.horizontalScrollBar()->value();
    v.drag({90, 70}, {40, 70});
    QCOMPARE(v.selection, qMakePair(0, 0));
    QVERIFY(v.view.horizontalScrollBar()->value() > before);
    v.overlay.select(0, 5, true);
    QVERIFY(v.view.viewport()->rect().contains(v.view.mapFromScene(20, 12)));
    v.drag(v.origin() + QPoint(20, 15), v.origin() + QPoint(70, 15));
    QCOMPARE(v.selection, qMakePair(0, 5));
  }

  void regionAndPageReset() {
    Viewer v(90, 2);
    const auto corner = v.origin();
    QSignalSpy picked(&v.overlay, &OcrOverlay::regionPicked);
    v.overlay.setPicking(true);
    v.drag(corner + QPoint(40, 40), corner + QPoint(42, 42));
    QCOMPARE(picked.count(), 0);
    v.drag(corner + QPoint(240, 260), corner + QPoint(-16, 80));
    QCOMPARE(picked.count(), 1);
    QCOMPARE(v.overlay.region(), QRect(0, 40, 120, 90));
    v.overlay.resetRegion();
    QCOMPARE(v.overlay.region(), QRect(0, 0, 160, 240));

    v.mouse(QEvent::MouseButtonPress, corner + QPoint(20, 20));
    v.overlay.setPage({240, 160}, 90);
    v.mouse(QEvent::MouseButtonRelease, corner + QPoint(240, 260));
    QCOMPARE(picked.count(), 1);
    v.drag(corner + QPoint(60, 40), corner + QPoint(100, 120));
    QCOMPARE(v.selection, qMakePair(0, 0));
    v.overlay.setPage({0, 0}, 0);
    QVERIFY(!v.overlay.isVisible());
  }
};

QTEST_MAIN(OcrOverlayTests)
#include "OcrOverlayTests.moc"
