#include "ui/AppIcons.h"
#include "ui/AppStyle.h"
#include "ui/controls/AppCheckBox.h"
#include "ui/controls/AppControls.h"
#include "ui/controls/AppRadioButton.h"
#include "ui/controls/AppSlider.h"
#include "ui/feedback/AppToolTip.h"
#include "ui/views/AppItemView.h"
#include "ui/window/CommonWindow.h"
#ifdef Q_OS_WIN
#include "ui/menu/MenuPosition.h"
#endif

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QHelpEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>

class UiTests final : public QObject {
  Q_OBJECT

 private slots:
  void initTestCase() {
    // A consumer can request icons without installing the application theme.
    QVERIFY(!AppIcons::get("search").pixmap(16, 16).isNull());
    applyAppStyle(false);
    QVERIFY(!qApp->styleSheet().isEmpty());
    QVERIFY(QFile::exists(":/player-icons/app-mark.png"));
    QApplication::setQuitOnLastWindowClosed(false);
  }

  void sliderPointerInput() {
    for (auto orientation : {Qt::Horizontal, Qt::Vertical}) {
      AppSlider slider(orientation);
      slider.setRange(0, 1000);
      slider.resize(orientation == Qt::Horizontal ? QSize(300, 28) : QSize(28, 300));
      QSignalSpy pressed(&slider, &QSlider::sliderPressed);
      QSignalSpy released(&slider, &AppSlider::pointerReleased);
      const QPoint start(10, 10);
      const QPoint end = orientation == Qt::Horizontal ? QPoint(250, 10) : QPoint(10, 250);
      QTest::mousePress(&slider, Qt::LeftButton, {}, start);
      QVERIFY(slider.isSliderDown());
      QCOMPARE(slider.value(), slider.valueAt(10));
      QTest::mouseRelease(&slider, Qt::LeftButton, {}, end);
      QVERIFY(!slider.isSliderDown());
      QCOMPARE(slider.value(), slider.valueAt(250));
      QCOMPARE(released.count(), 1);
      QCOMPARE(released.first().first().toInt(), 250);
      QVERIFY(released.first().last().toBool());
      slider.setEnabled(false);
      QTest::mouseClick(&slider, Qt::LeftButton, {}, start);
      QCOMPARE(pressed.count(), 1);
      QCOMPARE(slider.value(), slider.valueAt(250));
    }
  }

  void sharedWindowAndViews() {
    CommonWindow window;
    auto* list = new QListWidget;
    AppItemView::setupRows(list);
    window.setWindowContent(list);
    QCOMPARE(list->selectionBehavior(), QAbstractItemView::SelectRows);
    CommonDialog dialog(CommonDialog::Mode::Fixed, &window);
    AppRadioButton first("One", &dialog);
    AppRadioButton second("Two", &dialog);
    first.click();
    second.click();
    QVERIFY(second.isChecked());
    QVERIFY(!first.isChecked());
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
};

QTEST_MAIN(UiTests)
#include "UiTests.moc"
