#include "app/AppStartup.h"
#include "ui/window/CommonWindow.h"
#include "media/viewer/ImageViewerWindow.h"
#include "media/MediaFiles.h"
#include "ocr/OcrJob.h"
#include "ocr/OcrPanel.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsView>
#include <QLineEdit>
#include <QMovie>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStyleOptionComboBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

namespace {
QImage sample() {
  QImage image(960, 420, QImage::Format_RGB32);
  image.fill(Qt::white);
  QPainter p(&image);
  QFont font("Arial");
  font.setPixelSize(48);
  p.setFont(font);
  p.drawText(70, 110, "AsterViewX 2026");
  p.drawText(70, 220, "82937465");
  p.drawText(70, 330, "AsterViewX 2026");
  return image;
}
}  // namespace

class OcrViewerTests final : public QObject {
  Q_OBJECT
  QTemporaryDir dir_;

  static void chooseTextFile(const QString& path) {
    QTimer::singleShot(80, qApp, [path] {
      auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
      if (!dialog) return;
      QTimer::singleShot(3000, dialog, &QDialog::reject);
      dialog->setDirectory(QFileInfo(path).absolutePath());
      auto* name = dialog->findChild<QLineEdit*>("fileNameEdit");
      if (!name) return dialog->reject();
      name->setText(QFileInfo(path).fileName());
      static_cast<QDialog*>(dialog)->accept();
    });
  }

 private slots:
  void initTestCase() {
    QVERIFY(dir_.isValid());
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir_.path());
    QSettings().setValue("application/language", qEnvironmentVariable("ASTERVIEWX_TEST_LANGUAGE", "zh_CN"));
    QSettings().setValue("ocr/engine", qEnvironmentVariable("ASTERVIEWX_TEST_OCR_ENGINE", "auto"));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    configureInterface();
  }

  void safeTextExport() {
    const auto path = dir_.filePath("文字.txt");
    const auto text = QStringLiteral("本地文字\nSecond line 100% · \U0001F680");
    QVERIFY(MediaFiles::writeText(text, path).isEmpty());
    QVERIFY(!MediaFiles::writeText("replace", path, path).isEmpty());
    QVERIFY(!MediaFiles::writeText("replace", dir_.filePath("image.png")).isEmpty());
    QVERIFY(!MediaFiles::writeText("replace", dir_.filePath("missing/out.txt")).isEmpty());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), text.toUtf8());
  }

  void switchWhileRunning() {
    const auto path = dir_.filePath("source.png");
    QVERIFY(sample().save(path));
    ImageViewerWindow viewer;
    viewer.resize(900, 560);
    viewer.show();
    auto* action = viewer.findChild<QAction*>("extractText");
    auto* panel = viewer.findChild<OcrPanel*>();
    QVERIFY(action && panel && !action->isEnabled() && !panel->isVisible());
    viewer.showImage(path, 0, 1);
    QVERIFY(action->isEnabled());
    action->trigger();
    QVERIFY(panel->isVisible());
    viewer.rotateRight();
    viewer.rotateLeft();
    viewer.clearImage();
    QVERIFY(!panel->isVisible() && !action->isChecked() && !action->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(qApp->findChildren<QThread*>("ocrJob", Qt::FindDirectChildrenOnly).isEmpty(), 10000);
    QVERIFY(panel->findChild<QPlainTextEdit*>("ocrText")->toPlainText().isEmpty());
  }

  void gifFrame() {
    const auto path = dir_.filePath("frame.gif");
    QFile output(path);
    QVERIFY(output.open(QIODevice::WriteOnly));
    QVERIFY(output.write(QByteArray::fromBase64(
        "R0lGODlhAQABAIAAAAAAAP///yH/C05FVFNDQVBFMi4wAwEAAAAh+QQACgAAACwAAAAAAQABAAACAkQBACH5BAAKAAAALAAAAAABAAEAAAICRAEAOw==")) > 0);
    output.close();
    ImageViewerWindow viewer;
    viewer.showImage(path, 0, 1);
    auto* movie = viewer.findChild<QMovie*>();
    QVERIFY(movie);
    QCOMPARE(movie->state(), QMovie::Running);
    viewer.findChild<QAction*>("extractText")->trigger();
    QCOMPARE(movie->state(), QMovie::Paused);
    QVERIFY(viewer.dismissOcr());
    QCOMPARE(movie->state(), QMovie::Running);
  }

  void closeRestoresFit() {
    const auto path = dir_.filePath("fit.png");
    QVERIFY(sample().save(path));
    ImageViewerWindow viewer;
    viewer.resize(1000, 600);
    viewer.show();
    viewer.showImage(path, 0, 1);
    auto* view = viewer.findChild<QGraphicsView*>();
    QVERIFY(view);
    const auto width = view->viewport()->width();
    const auto before = view->transform();
    viewer.extractText();
    QTRY_VERIFY_WITH_TIMEOUT(view->viewport()->width() < width, 500);
    QVERIFY(view->transform().m11() < before.m11());
    QVERIFY(viewer.dismissOcr());
    QTRY_COMPARE_WITH_TIMEOUT(view->viewport()->width(), width, 500);
    QCOMPARE(view->transform(), before);
  }

  void fitWhileRotating() {
    ImageViewerWindow viewer;
    viewer.resize(990, 490);
    viewer.show();
    viewer.showSnapshot(sample(), "Rotation");
    auto* view = viewer.findChild<QGraphicsView*>();
    QVERIFY(view);
    viewer.rotateRight();
    QCOMPARE(view->verticalScrollBar()->maximum(), view->verticalScrollBar()->minimum());
    viewer.actualSize();
    viewer.rotateLeft();
    QCOMPARE(view->transform().m11(), 1.0);
  }

  void fitTallScreenshot() {
    ImageViewerWindow viewer;
    viewer.resize(900, 500);
    viewer.show();
    QImage image(520, 10000, QImage::Format_RGB32);
    image.fill(Qt::white);
    viewer.showSnapshot(image, "Screenshot");
    auto* view = viewer.findChild<QGraphicsView*>();
    QVERIFY(view);
    viewer.fitImage();
    QCOMPARE(view->verticalScrollBar()->maximum(), view->verticalScrollBar()->minimum());
    const auto fitted = view->transform().m11();
    viewer.zoomOut();
    QVERIFY(view->transform().m11() <= fitted);
    viewer.zoomIn();
    QVERIFY(view->transform().m11() > fitted);
  }

  void keepManualZoom() {
    ImageViewerWindow viewer;
    viewer.resize(920, 490);
    viewer.show();
    viewer.showSnapshot(sample(), "Manual zoom");
    auto* view = viewer.findChild<QGraphicsView*>();
    QVERIFY(view);
    viewer.actualSize();
    viewer.zoomIn();
    const auto zoomed = view->transform();
    QVERIFY(viewer.dismissOcr());
    QCoreApplication::processEvents();
    QCOMPARE(view->transform(), zoomed);
    viewer.extractText();
    QCoreApplication::processEvents();
    QCOMPARE(view->transform(), zoomed);
  }

  void compactLanguageChooser() {
    ImageViewerWindow viewer(nullptr, nullptr, ImageViewerWindow::Mode::Standalone);
    viewer.resize(560, 310);
    viewer.show();
    viewer.showSnapshot(sample(), "Compact");
    auto* combo = viewer.findChild<QComboBox*>("ocrLanguage");
    auto* panel = viewer.findChild<OcrPanel*>();
    QVERIFY(combo && panel);
    QCoreApplication::processEvents();
    QStyleOptionComboBox option;
    option.initFrom(combo);
    const auto field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                       QStyle::SC_ComboBoxEditField, combo);
    QVERIFY(field.width() >= combo->fontMetrics().horizontalAdvance(combo->currentText()));
    for (auto* button : panel->findChildren<QPushButton*>()) {
      if (!button->isVisible()) continue;
      QVERIFY(panel->rect().contains(button->geometry()));
    }
  }

  void recognizeLongScreenshot() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR"))
      QSKIP("Set ASTERVIEWX_TEST_OCR=1 to recognize a long screenshot");
    const QVector<int> baselines{60, 1798, 5400, 9000, 12760};
    QImage image(800, 12800, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    QFont font("Arial");
    font.setPixelSize(28);
    painter.setFont(font);
    for (const int y : baselines) painter.drawText(55, y, "82937465");
    painter.end();
    OcrJob job(image, 0, image.rect(), {});
    job.start();
    QVERIFY(job.wait(30000));
    QVERIFY2(job.error.isEmpty(), qPrintable(job.error));
    const auto& result = job.layout.text();
    QVERIFY2(result.count("82937465") == baselines.size(), qPrintable(result));
    int offset = 0;
    for (const int y : baselines) {
      offset = result.indexOf("82937465", offset);
      const auto boxes = job.layout.rectangles(offset, 8);
      QVERIFY(!boxes.isEmpty());
      for (const auto& box : boxes) QVERIFY(qAbs(box.center().y() - (y - 10)) < 12);
      offset += 8;
    }
  }

  void localRecognition() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR"))
      QSKIP("Set ASTERVIEWX_TEST_OCR=1 with English or Chinese OCR data installed");
    const auto image = sample();
    for (int angle : {0, 90, 180, 270}) {
      const auto input = image.transformed(QTransform().rotate(-angle));
      const QRect crop(20, 145, 540, 110);
      OcrJob job(input, angle, crop, {});
      job.start();
      QVERIFY(job.wait(20000));
      QVERIFY2(job.error.isEmpty(), qPrintable(job.error));
      QVERIFY2(job.layout.text().contains("82937465"), qPrintable(job.layout.text()));
      QVERIFY(!job.layout.text().contains("2026"));
      const auto boxes = job.layout.rectangles(0, job.layout.text().size());
      QVERIFY(!boxes.isEmpty());
      for (const auto& rect : boxes) QVERIFY(QRectF(crop).contains(rect));
    }
    QImage transparent(image.size(), QImage::Format_ARGB32_Premultiplied);
    transparent.fill(Qt::transparent);
    QPainter painter(&transparent);
    painter.setPen(Qt::white);
    QFont font("Arial");
    font.setPixelSize(44);
    painter.setFont(font);
    painter.drawText(50, 120, "82937465");
    painter.end();
    OcrJob job(transparent, 0, transparent.rect(), {});
    job.start();
    QVERIFY(job.wait(20000));
    QVERIFY2(job.layout.text().contains("82937465"), qPrintable(job.layout.text()));
  }

  void simplifiedChinese() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR") || QApplication::platformName() != "offscreen")
      QSKIP("Opt-in OCR test runs only with an isolated offscreen clipboard");
    QImage image(750, 180, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    QFont font("Microsoft YaHei");
    font.setPixelSize(42);
    painter.setFont(font);
    const QString phrase = QStringLiteral("请确认收货地址和联系电话");
    if (!painter.fontMetrics().inFont(phrase.front()))
      QSKIP("Install a Simplified Chinese font for this test");
    painter.drawText(55, 105, phrase);
    painter.end();
    ImageViewerWindow viewer;
    viewer.show();
    viewer.showSnapshot(image, "Chinese");
    auto* languages = viewer.findChild<QComboBox*>("ocrLanguage");
    auto* text = viewer.findChild<QPlainTextEdit*>("ocrText");
    QVERIFY(languages && text);
    QTRY_VERIFY_WITH_TIMEOUT(qApp->findChildren<QThread*>("ocrJob", Qt::FindDirectChildrenOnly).isEmpty(), 15000);
    const int index = languages->findData("zh-Hans", Qt::UserRole, Qt::MatchStartsWith);
    if (index < 0) QSKIP("Install a Simplified Chinese recognizer for this test");
    languages->setCurrentIndex(index);
    emit languages->activated(index);
    QTRY_VERIFY_WITH_TIMEOUT(text->isVisible(), 15000);
    const auto result = text->toPlainText();
    QVERIFY2(result.contains(QStringLiteral("收货地址")) && result.contains(QStringLiteral("联系电话")),
             qPrintable(result));
    QCOMPARE(languages->currentIndex(), index);
    viewer.findChild<QPushButton*>("ocrCopy")->click();
    QCOMPARE(QApplication::clipboard()->text(), result);
  }

  void concurrentPreviews() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR"))
      QSKIP("Set ASTERVIEWX_TEST_OCR=1 to exercise concurrent OCR workers");
    const auto image = sample().copy(20, 145, 540, 110);
    for (int i = 0; i < 3; ++i) {
      OcrJob first(image, 0, image.rect(), {});
      OcrJob second(image, 0, image.rect(), {});
      first.start();
      second.start();
      QVERIFY(first.wait(20000));
      QVERIFY(second.wait(20000));
      QCOMPARE(first.layout.text(), QString("82937465"));
      QCOMPARE(second.layout.text(), first.layout.text());
    }
  }

  void copyMatchWithKeyboard() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR") || QApplication::platformName() != "offscreen")
      QSKIP("Opt-in OCR test runs only with an isolated offscreen clipboard");
    ImageViewerWindow viewer(nullptr, nullptr, ImageViewerWindow::Mode::Standalone);
    viewer.resize(900, 560);
    viewer.show();
    viewer.showSnapshot(sample(), "Search");
    viewer.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&viewer));
    auto* search = viewer.findChild<QLineEdit*>("ocrSearch");
    auto* text = viewer.findChild<QPlainTextEdit*>("ocrText");
    QVERIFY(text && search);
    QTest::keySequence(&viewer, QKeySequence::Find);
    QTRY_VERIFY(search->hasFocus());
    QTest::keyClicks(search, "9374");
    QTRY_VERIFY_WITH_TIMEOUT(text->isVisible(), 15000);
    QCOMPARE(text->textCursor().selectedText(), QString("9374"));
    QApplication::clipboard()->setText("old clipboard");
    QTest::keySequence(search, QKeySequence::Copy);
    QCOMPARE(QApplication::clipboard()->text(), QString("9374"));
    search->setSelection(1, 2);
    QTest::keySequence(search, QKeySequence::Copy);
    QCOMPARE(QApplication::clipboard()->text(), QString("37"));
    QApplication::clipboard()->setText("99");
    QTest::keySequence(search, QKeySequence::Paste);
    QCOMPARE(search->text(), QString("9994"));
    QVERIFY(!text->textCursor().hasSelection());
    search->setText("2026");
    auto* next = viewer.findChild<QPushButton*>("ocrNext");
    QVERIFY(next && next->isEnabled());
    next->setFocus();
    QTest::keyClick(next, Qt::Key_Space);
    QCOMPARE(text->textCursor().selectionStart(), text->toPlainText().lastIndexOf("2026"));
    QTest::keySequence(next, QKeySequence::Copy);
    QCOMPARE(QApplication::clipboard()->text(), QString("2026"));
    search->setFocus();
    QTest::keyClick(search, Qt::Key_Escape);
    QVERIFY(!text->isVisible());
  }

  void dragAndSaveEditedCopy() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR") || QApplication::platformName() != "offscreen")
      QSKIP("Opt-in OCR test runs only with an isolated offscreen clipboard");
    ImageViewerWindow viewer;
    viewer.resize(950, 550);
    viewer.show();
    viewer.showSnapshot(sample(), "Clipboard");
    viewer.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&viewer));
    auto* view = viewer.findChild<QGraphicsView*>();
    auto* text = viewer.findChild<QPlainTextEdit*>("ocrText");
    QVERIFY(view && text);
    QTRY_VERIFY_WITH_TIMEOUT(text->isVisible(), 15000);
    const auto original = text->toPlainText();
    QFont font("Arial");
    font.setPixelSize(48);
    const QFontMetrics metrics(font);
    const auto start = view->mapFromScene(70 + metrics.horizontalAdvance("82"), 205);
    const auto end = view->mapFromScene(70 + metrics.horizontalAdvance("829374"), 205);
    for (bool reverse : {false, true}) {
      QTest::mousePress(view->viewport(), Qt::LeftButton, {}, reverse ? end : start);
      QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, reverse ? start : end);
      QCOMPARE(text->textCursor().selectedText(), QString("9374"));
      QTest::keySequence(view, QKeySequence::Copy);
      QCOMPARE(QApplication::clipboard()->text(), QString("9374"));
    }
    const auto path = dir_.filePath("OCR 校对副本.txt");
    bool framed = false;
    QTimer::singleShot(80, &viewer, [path, &framed] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!dialog) return;
      auto* copy = qobject_cast<CommonDialog*>(dialog);
      framed = copy && copy->titleBar() && copy->minimumSize() != copy->maximumSize();
      auto* editor = dialog->findChild<QPlainTextEdit*>();
      if (!editor) return dialog->reject();
      QTest::keySequence(editor, QKeySequence::SelectAll);
      QTest::keySequence(editor, QKeySequence::Paste);
      editor->appendPlainText("校对完成");
      chooseTextFile(path);
      QTest::keySequence(editor, QKeySequence::Save);
      dialog->reject();
    });
    viewer.findChild<QPushButton*>("ocrEdit")->click();
    QVERIFY(framed);
    QFile saved(path);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.readAll(), QStringLiteral("9374\n校对完成").toUtf8());
    QCOMPARE(text->toPlainText(), original);
  }

  void rapidSwitchAndClose() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR"))
      QSKIP("Set ASTERVIEWX_TEST_OCR=1 to exercise switching and cancellation");
    const auto first = dir_.filePath("first.png");
    const auto last = dir_.filePath("last.png");
    QVERIFY(sample().save(first));
    QVERIFY(sample().copy(20, 145, 540, 110).save(last));
    QStringList published;
    ImageViewerWindow viewer;
    viewer.show();
    viewer.showImage(first, 0, 2);
    viewer.extractText();
    auto* text = viewer.findChild<QPlainTextEdit*>("ocrText");
    auto* copy = viewer.findChild<QPushButton*>("ocrCopy");
    QVERIFY(text && copy);
    connect(text, &QPlainTextEdit::textChanged, &viewer, [&published, text] {
      if (!text->document()->isEmpty()) published.append(text->toPlainText());
    });
    for (int i = 0; i < 10; ++i) {
      viewer.showImage(first, 0, 2);
      viewer.rotateRight();
      viewer.dismissOcr();
      viewer.extractText();
      viewer.showImage(last, 1, 2);
      QVERIFY(!copy->isEnabled() && text->toPlainText().isEmpty());
    }
    QTRY_COMPARE_WITH_TIMEOUT(text->toPlainText(), QString("82937465"), 15000);
    QVERIFY(copy->isEnabled());
    QCOMPARE(published, QStringList{"82937465"});
    for (int i = 0; i < 4; ++i) {
      ImageViewerWindow closing;
      closing.showSnapshot(sample(), "Closing");
    }
    QTRY_VERIFY_WITH_TIMEOUT(qApp->findChildren<QThread*>("ocrJob", Qt::FindDirectChildrenOnly).isEmpty(), 15000);
    QCOMPARE(text->toPlainText(), QString("82937465"));
  }

  void selectSearchCopyAndSave() {
    if (!qEnvironmentVariableIsSet("ASTERVIEWX_TEST_OCR") || QApplication::platformName() != "offscreen")
      QSKIP("Opt-in OCR test runs only with an isolated offscreen clipboard");
    ImageViewerWindow viewer(nullptr, nullptr, ImageViewerWindow::Mode::Standalone);
    viewer.resize(1000, 560);
    viewer.show();
    const auto image = sample();
    viewer.showSnapshot(image, "Test");
    auto* text = viewer.findChild<QPlainTextEdit*>("ocrText");
    auto* view = viewer.findChild<QGraphicsView*>();
    auto* search = viewer.findChild<QLineEdit*>("ocrSearch");
    auto* pick = viewer.findChild<QPushButton*>("ocrPick");
    QVERIFY(text && view && search && pick);
    QVERIFY(viewer.focusOcrSearch());
    search->setText("2026");
    QTRY_VERIFY_WITH_TIMEOUT(text->isVisible(), 15000);
    QCOMPARE(text->textCursor().selectedText(), QString("2026"));
    search->clear();
    const auto full = text->toPlainText();
    QVERIFY2(full.contains("82937465"), qPrintable(full));
    QCOMPARE(viewer.renderedImage(), image);

    QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(140, 200));
    QCOMPARE(text->textCursor().selectedText(), QString("82937465"));
    QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QApplication::clipboard()->text(), QString("82937465"));
    QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QApplication::clipboard()->text(), full);
    search->setText("2026");
    QCOMPARE(text->textCursor().selectedText(), QString("2026"));
    const int first = text->textCursor().selectionStart();
    QTest::keyClick(search, Qt::Key_Return);
    QVERIFY(text->textCursor().selectionStart() > first);
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(text->textCursor().selectionStart(), first);
    search->setText("missing");
    QVERIFY(!text->textCursor().hasSelection());

    const QString path = dir_.filePath("保存.txt");
    chooseTextFile(path);
    QTest::keySequence(view, QKeySequence::Save);
    QFile saved(path);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.readAll(), full.toUtf8());

    QTimer::singleShot(100, this, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!dialog) return;
      auto* editor = dialog->findChild<QPlainTextEdit*>();
      if (editor) {
        QApplication::clipboard()->setText("已校对");
        editor->selectAll();
        editor->paste();
        editor->appendPlainText("new line");
        dialog->findChild<QPushButton*>("ocrCopy")->click();
      }
      dialog->reject();
    });
    viewer.findChild<QPushButton*>("ocrEdit")->click();
    QCOMPARE(QApplication::clipboard()->text(), QString("已校对\nnew line"));
    QCOMPARE(text->toPlainText(), full);

    pick->click();
    QTest::mousePress(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(20, 145));
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(560, 255));
    QTRY_COMPARE_WITH_TIMEOUT(text->toPlainText(), QString("82937465"), 15000);
    viewer.findChild<QPushButton*>("ocrFull")->click();
    QTRY_COMPARE_WITH_TIMEOUT(text->toPlainText(), full, 15000);
    pick->click();
    QVERIFY(viewer.dismissOcr());
    QVERIFY(text->isVisible() && !pick->isChecked());
    QVERIFY(viewer.dismissOcr());
    QVERIFY(!text->isVisible());
    viewer.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&viewer));
    QTest::keyClick(view, Qt::Key_T, Qt::ControlModifier);
    QVERIFY(viewer.findChild<OcrPanel*>()->isVisible());
    QImage blank(image.size(), QImage::Format_RGB32);
    blank.fill(Qt::white);
    const QString path2 = dir_.filePath("blank.png");
    QVERIFY(blank.save(path2));
    viewer.showImage(path2, 1, 2);
    QTRY_VERIFY_WITH_TIMEOUT(qApp->findChildren<QThread*>("ocrJob", Qt::FindDirectChildrenOnly).isEmpty(), 15000);
    QVERIFY(text->toPlainText().isEmpty());
    QVERIFY(!viewer.findChild<QPushButton*>("ocrCopy")->isEnabled());
  }
};

QTEST_MAIN(OcrViewerTests)
#include "OcrViewerTests.moc"
