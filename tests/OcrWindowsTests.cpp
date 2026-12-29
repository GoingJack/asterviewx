#include "app/settings/AppSettingsDialog.h"
#include "app/AppStartup.h"
#include "media/viewer/ImageViewerWindow.h"
#include "ocr/OcrJob.h"

#include <QComboBox>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {
using Ocr::Engine;
using Ocr::Result;

QImage sample() {
  QImage image(640, 160, QImage::Format_RGB32);
  image.fill(Qt::white);
  QPainter painter(&image);
  QFont font("Arial");
  font.setPixelSize(48);
  painter.setFont(font);
  painter.drawText(50, 96, "82937465");
  return image;
}

QStringList noLanguages() { return {}; }
QStringList windowsLanguages() { return {"zh-Hans-CN", "en-US", "fr-FR"}; }
QStringList localLanguages() { return {"zh-Hans", "en", "ja"}; }
Result failed(const QImage&, const QString&) { return {{}, "simulated Windows failure"}; }
}  // namespace

class OcrWindowsTests final : public QObject {
  Q_OBJECT
  QTemporaryDir profile_;

 private slots:
  void initTestCase() {
    QVERIFY(profile_.isValid());
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile_.path());
    QVERIFY(QSettings().fileName().startsWith(profile_.path()));
    QSettings().setValue("application/language", qEnvironmentVariable("ASTERVIEWX_TEST_LANGUAGE", "zh_CN"));
    configureInterface();
  }

  void init() {
    QSettings settings;
    settings.remove("ocr");
    settings.setValue("screenshot/key", "Ctrl+Alt+Shift+F7");
    settings.setValue("screenRecord/key", "Ctrl+Alt+Shift+F8");
  }

  void routing() {
    Ocr::WindowsOcr engines;
    engines.system.languages = windowsLanguages;
    engines.portable.languages = localLanguages;
    QStringList calls;
    bool fail = false;
    const auto read = [&](Ocr::Recognizer fn, const QString& tag) -> Result {
      const bool windows = fn == Ocr::recognize;
      calls.append((windows ? "Windows/" : "Tesseract/") + tag);
      if (windows && fail) return failed({}, {});
      return {};  // No text is still a successful scan.
    };
    QVERIFY(engines.run(Engine::Automatic, {}, read).error.isEmpty());
    QCOMPARE(engines.languages, QStringList({"zh-Hans-CN", "en-US", "fr-FR", "ja"}));
    QCOMPARE(calls, QStringList({"Windows/"}));
    QCOMPARE(engines.used, Engine::Windows);
    QVERIFY(engines.fallbackReason.isEmpty());

    calls.clear();
    QVERIFY(engines.run(Engine::Automatic, "ja", read).error.isEmpty());
    QCOMPARE(calls, QStringList({"Tesseract/ja"}));
    QCOMPARE(engines.used, Engine::Tesseract);
    QVERIFY(!engines.fallbackReason.isEmpty());
    calls.clear();
    QVERIFY(!engines.run(Engine::Automatic, "zh-Hant", read).error.isEmpty());
    QVERIFY(calls.isEmpty());

    fail = true;
    QVERIFY(engines.run(Engine::Automatic, "zh-Hans-CN", read).error.isEmpty());
    QCOMPARE(calls, QStringList({"Windows/zh-Hans-CN", "Tesseract/zh-Hans"}));
    QCOMPARE(engines.fallbackReason, QString("simulated Windows failure"));
    calls.clear();
    QVERIFY(engines.run(Engine::Automatic, "en", read).error.isEmpty());
    QCOMPARE(calls, QStringList({"Windows/en-US", "Tesseract/en"}));

    calls.clear();
    QVERIFY(!engines.run(Engine::Windows, {}, read).error.isEmpty());
    QCOMPARE(calls, QStringList({"Windows/"}));
    QCOMPARE(engines.languages, windowsLanguages());
    QVERIFY(engines.fallbackReason.isEmpty());
    calls.clear();
    QVERIFY(engines.run(Engine::Tesseract, {}, read).error.isEmpty());
    QCOMPARE(calls, QStringList({"Tesseract/"}));
    QCOMPARE(engines.languages, localLanguages());
    QVERIFY(engines.fallbackReason.isEmpty());

    calls.clear();
    engines.portable.languages = noLanguages;
    const auto error = engines.run(Engine::Automatic, {}, read).error;
    QVERIFY(error.contains("simulated Windows failure") && error.contains("Tesseract"));
    QCOMPARE(calls, QStringList({"Windows/"}));
    calls.clear();
    engines.system.languages = noLanguages;
    QVERIFY(!engines.run(Engine::Automatic, {}, read).error.isEmpty());
    QVERIFY(calls.isEmpty());
  }

  void cancelledJobDoesNotRetry() {
    const auto image = sample();
    OcrJob job(image, 0, image.rect(), {});
    job.engines.system = {windowsLanguages, [](const QImage&, const QString&) -> Result {
      QThread::currentThread()->requestInterruption();
      return failed({}, {});
    }};
    job.engines.portable.languages = localLanguages;
    job.start();
    QVERIFY(job.wait(10000));
    QCOMPARE(job.engines.used, Engine::Windows);
    QVERIFY(job.engines.fallbackReason.isEmpty());
    QVERIFY(job.layout.text().isEmpty());
  }

  void longPageRestartsOnFailure() {
    QImage image(640, 5000, QImage::Format_RGB32);
    image.fill(Qt::white);
    OcrJob job(image, 0, image.rect(), {});
    job.engines.system = {windowsLanguages, [](const QImage&, const QString&) -> Result {
      thread_local int strip = 0;
      if (++strip == 2) return failed({}, {});
      return {{{{"old", QRectF(80, 400, 120, 60)}}}, {}};
    }};
    job.engines.portable = {localLanguages, [](const QImage&, const QString&) -> Result {
      return {{{{"new", QRectF(80, 400, 120, 60)}}}, {}};
    }};
    job.start();
    QVERIFY(job.wait(10000));
    QCOMPARE(job.engines.used, Engine::Tesseract);
    QCOMPARE(job.engines.fallbackReason, QString("simulated Windows failure"));
    QCOMPARE(job.layout.text(), QString("new\nnew\nnew"));
  }

  void settings() {
    QCOMPARE(AppSettings::savedOcrEngine(), Engine::Automatic);
    QSettings().setValue("ocr/engine", "unsupported");
    QWidget owner;
    AppSettings settings(&owner);
    QSignalSpy changes(&settings, &AppSettings::ocrEngineChanged);
    QCOMPARE(settings.values().ocrEngine, Engine::Automatic);
    for (const auto choice : {Engine::Tesseract, Engine::Windows, Engine::Automatic}) {
      const auto previous = settings.values().ocrEngine;
      AppSettingsDialog dialog(&settings, true);
      auto* combo = dialog.findChild<QComboBox*>("ocrEngine");
      auto* confirm = dialog.findChild<QPushButton*>("confirm");
      QVERIFY(combo && confirm);
      QCOMPARE(combo->count(), 3);
      QCOMPARE(combo->currentData().toInt(), int(previous));
      dialog.show();
      QCoreApplication::processEvents();
      combo->setCurrentIndex(combo->findData(int(choice)));
      QVERIFY(combo->isVisible());
      QVERIFY(dialog.findChild<QPushButton*>("saveAndRestart")->isHidden());
      QCOMPARE(AppSettings::savedOcrEngine(), previous);
      if (qEnvironmentVariableIsSet("ASTERVIEWX_TEST_UI") && choice == Engine::Automatic)
        QVERIFY(dialog.grab().save(qEnvironmentVariable("ASTERVIEWX_TEST_UI") + "/ocr-settings.png"));
      confirm->click();
      QCOMPARE(dialog.result(), int(QDialog::Accepted));
      QCOMPARE(settings.values().ocrEngine, choice);
      QCOMPARE(AppSettings::savedOcrEngine(), choice);
      QWidget second;
      AppSettings restored(&second);
      QCOMPARE(restored.values().ocrEngine, choice);
    }
    QCOMPARE(changes.count(), 3);
    auto invalid = settings.values();
    invalid.recording = invalid.screenshot;
    invalid.ocrEngine = Engine::Windows;
    QVERIFY(!settings.save(invalid).isEmpty());
    AppSettingsDialog cancel(&settings, true);
    auto* combo = cancel.findChild<QComboBox*>("ocrEngine");
    auto* reset = cancel.findChild<QPushButton*>("resetSettings");
    QVERIFY(combo && reset);
    combo->setCurrentIndex(combo->findData(int(Engine::Windows)));
    reset->click();
    QCOMPARE(combo->currentData().toInt(), int(Engine::Automatic));
    combo->setCurrentIndex(combo->findData(int(Engine::Tesseract)));
    cancel.reject();
    QCOMPARE(changes.count(), 3);
    QCOMPARE(AppSettings::savedOcrEngine(), Engine::Automatic);
  }

  void bundledFallback() {
    if (!Ocr::Tesseract::isBundled()) QSKIP("Build the Windows OCR component first");
    const auto image = sample();
    for (int i = 0; i < 3; ++i) {
      OcrJob job(image, 0, image.rect(), i == 0 ? QString() : QString("en-US"));
      if (i == 0) job.engines.system.languages = noLanguages;
      if (i == 1) job.engines.system.languages = []() -> QStringList { return {"zh-Hans"}; };
      if (i == 2) job.engines.system = {windowsLanguages, failed};
      job.start();
      QVERIFY(job.wait(20000));
      QVERIFY2(job.error.isEmpty(), qPrintable(job.error));
      QCOMPARE(job.engines.used, Engine::Tesseract);
      QVERIFY(!job.engines.fallbackReason.isEmpty());
      QCOMPARE(job.layout.text(), QString("82937465"));
      QVERIFY(!job.layout.rectangles(0, 8).isEmpty());
    }
  }

  void liveSwitch() {
    if (!Ocr::Tesseract::isBundled()) QSKIP("Build the Windows OCR component first");
    QWidget owner;
    AppSettings settings(&owner);
    ImageViewerWindow viewer(nullptr, nullptr, ImageViewerWindow::Mode::Standalone);
    viewer.bindOcrSettings(&settings);
    viewer.resize(940, 480);
    viewer.show();
    viewer.showSnapshot(sample(), "Switch");
    auto* engine = viewer.findChild<QLabel*>("ocrEngineLabel");
    auto* text = viewer.findChild<QPlainTextEdit*>("ocrText");
    QVERIFY(engine && text);
    const auto running = [] {
      return !qApp->findChildren<QThread*>("ocrJob", Qt::FindDirectChildrenOnly).isEmpty();
    };
    QTRY_VERIFY_WITH_TIMEOUT(!running(), 20000);
    QVERIFY(engine->isVisible());
    const auto initial = engine->text();
    QVERIFY(initial == "Windows OCR" || initial == "Tesseract");
    auto values = settings.values();
    values.ocrEngine = Engine::Windows;
    QCOMPARE(settings.save(values), QString());
    QTRY_VERIFY_WITH_TIMEOUT(!running(), 20000);
    if (initial == "Windows OCR") QCOMPARE(engine->text(), initial);
    else QVERIFY(engine->text().isEmpty());
    values.ocrEngine = Engine::Tesseract;
    QCOMPARE(settings.save(values), QString());
    QTRY_COMPARE_WITH_TIMEOUT(engine->text(), QString("Tesseract"), 20000);
    QCOMPARE(text->toPlainText(), QString("82937465"));
    QCOMPARE(engine->toolTip(), QString("Tesseract"));
    values.ocrEngine = Engine::Automatic;
    QCOMPARE(settings.save(values), QString());
    QTRY_COMPARE_WITH_TIMEOUT(engine->text(), initial, 20000);
    QVERIFY(viewer.dismissOcr());
    values.ocrEngine = Engine::Tesseract;
    QCOMPARE(settings.save(values), QString());
    QVERIFY(!running());
    QVERIFY(!text->isVisible());
  }
};

QTEST_MAIN(OcrWindowsTests)
#include "OcrWindowsTests.moc"
