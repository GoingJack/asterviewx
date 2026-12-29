#include "app/AppStartup.h"
#include "app/MainWindow.h"
#include "media/library/PlaylistPanel.h"
#include "speech/SpeechDialog.h"
#include "speech/SpeechFocus.h"
#include "speech/SpeechJob.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <cmath>

class SpeechTests final : public QObject {
  Q_OBJECT
  QTemporaryDir dir_;

 private slots:
  void initTestCase() {
    QVERIFY(dir_.isValid());
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir_.path());
    QSettings().setValue("application/language", qEnvironmentVariable("ASTERVIEWX_TEST_LANGUAGE", "zh_CN"));
    QSettings().setValue("paths/movies", dir_.path());
    QSettings().setValue("paths/pictures", dir_.path());
    configureInterface();
  }

  void transcription_data() {
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("delay");
    QTest::newRow("wav") << QStringLiteral(SPEECH_SAMPLE) << 0;
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    if (media.exists("语音.mp4")) QTest::newRow("mp4") << media.filePath("语音.mp4") << 1900;
  }

  void transcription() {
    QFETCH(QString, file);
    QFETCH(int, delay);
    SpeechJob job(file, "en", false, nullptr, SPEECH_MODELS);
    QSignalSpy results(&job, &SpeechJob::segment);
    QSignalSpy done(&job, &SpeechJob::completed);
    job.start();
    QVERIFY(job.wait(30000));
    QCOMPARE(done.count(), 1);
    QVERIFY2(done.first().first().toString().isEmpty(), qPrintable(done.first().first().toString()));
    QString full;
    qint64 last = delay;
    for (const auto& row : results) {
      QVERIFY(row[0].toLongLong() >= last);
      last = row[1].toLongLong();
      QVERIFY(last > row[0].toLongLong());
      QVERIFY(last <= delay + 11300);
      full += row[2].toString() + " ";
    }
    QVERIFY2(full.contains("country", Qt::CaseInsensitive), qPrintable(full));
  }

  void cancelAndBadModel() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile bad(dir.filePath("ggml-silero-v6.2.0.bin"));
    QVERIFY(bad.open(QIODevice::WriteOnly));
    bad.write("bad model");
    bad.close();
    for (bool cancel : {false, true}) {
      SpeechJob job(SPEECH_SAMPLE, "en", false, nullptr, dir.path());
      QSignalSpy done(&job, &SpeechJob::completed);
      if (cancel) job.cancel();
      job.start();
      QVERIFY(job.wait(5000));
      QCOMPARE(done.count(), 1);
      QCOMPARE(done.first().at(1).toBool(), cancel);
      QCOMPARE(done.first().first().toString().isEmpty(), cancel);
    }
  }

  void noTrackAndSilence() {
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    if (!media.exists("tracks.mkv")) QSKIP("Run tests/make_media.py for media fixtures");
    for (const auto* name : {"蓝色.mp4", "tracks.mkv"}) {
      SpeechJob job(media.filePath(name), "auto", false, nullptr, SPEECH_MODELS);
      QSignalSpy results(&job, &SpeechJob::segment);
      QSignalSpy done(&job, &SpeechJob::completed);
      job.start();
      QVERIFY(job.wait(10000));
      QCOMPARE(done.count(), 1);
      QCOMPARE(results.count(), 0);
      const QString expected = QString::fromUtf8(name).endsWith("mkv")
          ? SpeechJob::tr("No speech detected.")
          : QCoreApplication::translate("SpeechAudio", "This file has no audio track.");
      QCOMPARE(done.first().first().toString(), expected);
    }
  }

  void multipleWindows() {
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto path = media.filePath("two-clips.flac");
    if (!QFile::exists(path)) QSKIP("Run tests/make_media.py for media fixtures");
    for (const bool stop : {false, true}) {
      SpeechJob job(path, "en", false, nullptr, SPEECH_MODELS);
      QSignalSpy results(&job, &SpeechJob::segment);
      QSignalSpy done(&job, &SpeechJob::completed);
      if (stop) connect(&job, &SpeechJob::segment, &job, [&job] { job.cancel(); }, Qt::DirectConnection);
      job.start();
      QVERIFY(job.wait(30000));
      QCOMPARE(done.count(), 1);
      QCOMPARE(done.first().at(1).toBool(), stop);
      QVERIFY(!results.isEmpty());
      if (stop) {
        QCOMPARE(results.size(), 1);
      } else {
        QVERIFY(results.first()[0].toLongLong() < 1000);
        QVERIFY(results.last()[0].toLongLong() >= 31000);
        QVERIFY(results.last()[1].toLongLong() <= 44000);
      }
    }
  }

  void suppressBackground() {
    std::atomic_bool cancel{false};
    std::vector<float> signal(32007), output;
    for (int i = 0; i < int(signal.size()); ++i)
      signal[i] = 0.4f * std::sin(2 * 3.14159265f * i / 32);
    signal[14913] += 1;
    QVERIFY(SpeechFocus::enhance(signal, output, cancel));
    QCOMPARE(output.size(), signal.size());
    double power = 0;
    for (auto x : output) power += x * x;
    QVERIFY(power < 0.04 * signal.size());
    QCOMPARE(int(std::max_element(output.begin(), output.end()) - output.begin()), 14913);
    for (int count : {0, 1, 255, 256, 257, 8192}) {
      QVERIFY(SpeechFocus::enhance(std::vector<float>(count), output, cancel));
      QCOMPARE(int(output.size()), count);
      for (auto x : output) QCOMPARE(x, 0.0f);
    }
    cancel = true;
    QVERIFY(!SpeechFocus::enhance(signal, output, cancel));
    QVERIFY(SpeechFocus::hasLoop(QStringLiteral("再说，").repeated(15)));
    QVERIFY(SpeechFocus::hasLoop(QStringLiteral("Welcome! ").repeated(7)));
    QVERIFY(!SpeechFocus::hasLoop(QStringLiteral("好好好，我们下周三开会，再见，再见。")));
    QVERIFY(!SpeechFocus::hasLoop(QStringLiteral("The first stop is on the right. The next is on the left.")));
  }

  void chooseVoiceTrack() {
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto path = media.filePath("voice-track.mka");
    if (!QFile::exists(path)) QSKIP("Run tests/make_media.py for media fixtures");
    SpeechDialog dialog(path);
    dialog.show();
    dialog.setSource(media.filePath("tracks.mkv"));
    dialog.setSource(path);
    QTRY_COMPARE_WITH_TIMEOUT(dialog.track_->count(), 3, 5000);
    QVERIFY(dialog.track_->isVisible());
    QCOMPARE(dialog.track_->currentData().toInt(), -1);
    QVERIFY(dialog.track_->itemText(2).contains("Speech"));
    dialog.track_->setCurrentIndex(2);
    QCOMPARE(dialog.track_->currentData().toInt(), 1);
    dialog.language_->setCurrentIndex(dialog.language_->findData("en"));
    QVERIFY(!dialog.focus_->isChecked());
    dialog.focus_->click();
    dialog.start_->click();
    QVERIFY(!dialog.focus_->isEnabled() && !dialog.track_->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(!dialog.busy(), 30000);
    const QString text = dialog.transcript(false);
    QVERIFY2(text.contains("country", Qt::CaseInsensitive), qPrintable(text + dialog.status_->text()));
    QVERIFY(dialog.focus_->isEnabled() && dialog.track_->isEnabled());
    SpeechDialog next(SPEECH_SAMPLE);
    QVERIFY(next.focus_->isChecked());
    QCOMPARE(next.track_->currentData().toInt(), -1);
    next.focus_->click();
    dialog.setSource(SPEECH_SAMPLE);
    QVERIFY(dialog.track_->isHidden());
  }

  void playerEntryPoints() {
    MainWindow window;
    auto* action = window.findChild<QAction*>("transcribeMedia");
    auto* welcome = window.findChild<QPushButton*>("welcomeSpeech");
    auto* panel = window.findChild<PlaylistPanel*>();
    QVERIFY(action && welcome && panel);
    QCOMPARE(action->shortcut(), QKeySequence("Ctrl+Shift+T"));
    welcome->click();
    auto* empty = window.findChild<SpeechDialog*>();
    QVERIFY(empty && empty->source().isEmpty() && !empty->start_->isEnabled());
    empty->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window.openMediaFiles({SPEECH_SAMPLE});
    auto* audio = window.findChild<SpeechDialog*>();
    QVERIFY(audio && audio->start_->isEnabled());
    QCOMPARE(audio->source(), QStringLiteral(SPEECH_SAMPLE));
    audio->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    emit panel->transcribeRequested("another.mp4");
    auto* video = window.findChild<SpeechDialog*>();
    QVERIFY(video && video->source() == "another.mp4");
    video->close();
  }

  void closeEditedTranscript() {
    SpeechDialog dialog({});
    dialog.show();
    dialog.appendSegment(100, 200, "Original");
    dialog.table_->item(0, 1)->setText("Edited");
    QVERIFY(dialog.edited_);
    auto* close = dialog.titleBar()->findChild<QPushButton*>("closeWindowButton");
#ifndef Q_OS_MACOS
    QVERIFY(close);
#endif
    for (const auto answer : {QMessageBox::Cancel, QMessageBox::Discard}) {
      bool asked = false;
      QTimer::singleShot(0, &dialog, [&] {
        auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!question) return;
        asked = true;
        question->button(answer)->click();
      });
      if (close) close->click();
      else dialog.close();
      QVERIFY(asked);
      QCOMPARE(dialog.isVisible(), answer == QMessageBox::Cancel);
    }
  }

  void sortedTranscript() {
    SpeechDialog dialog({});
    dialog.show();
    dialog.appendSegment(110, 200, "Zulu");
    dialog.appendSegment(330, 500, "Alpha");
    auto* table = dialog.table_;
    auto* header = table->horizontalHeader();
    QTRY_VERIFY(table->isVisible());
    QVERIFY(table->isSortingEnabled());
    QCOMPARE(table->selectionBehavior(), QAbstractItemView::SelectRows);
    QCOMPARE(header->sectionResizeMode(0), QHeaderView::Interactive);
    QCOMPARE(header->sectionResizeMode(1), QHeaderView::Interactive);
    const auto click = [header](int col) {
      QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                        {header->sectionViewportPosition(col) + 14, header->height() / 2});
    };
    click(1);
    QCOMPARE(table->item(0, 1)->text(), QString("Alpha"));
    dialog.appendSegment(610, 800, "Beta");
    QCOMPARE(table->item(1, 1)->text(), QString("Beta"));
    QCOMPARE(table->item(1, 0)->data(Qt::UserRole).toLongLong(), qint64(610));
    QVERIFY(!dialog.edited_);
    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                      table->visualItemRect(table->item(0, 1)).center());
    QVERIFY(table->selectionModel()->isRowSelected(0));
    QVERIFY(table->item(0, 0)->isSelected());
    const auto image = table->viewport()->grab().toImage();
    const auto scale = image.devicePixelRatio();
    for (int x = 2; x < table->viewport()->width() - 1; x += 4)
      QCOMPARE(image.pixelColor(qRound(x * scale), qRound(3 * scale)), QColor("#364b94"));
    QCOMPARE(dialog.transcript(false), QString("Zulu\nAlpha\nBeta"));
    table->item(0, 0)->setCheckState(Qt::Unchecked);
    QCOMPARE(dialog.transcript(false), QString("Zulu\nBeta"));
    click(0);
    click(0);
    QCOMPARE(table->item(0, 1)->text(), QString("Beta"));
    QCOMPARE(table->item(1, 0)->checkState(), Qt::Unchecked);
    dialog.appendSegment(900, 990, "Last");
    QCOMPARE(table->item(0, 1)->text(), QString("Last"));
    QCOMPARE(dialog.transcript(true), QString("1\n00:00:00,110 --> 00:00:00,200\nZulu\n\n"
                                             "2\n00:00:00,610 --> 00:00:00,800\nBeta\n\n"
                                             "3\n00:00:00,900 --> 00:00:00,990\nLast\n"));
    dialog.appendSegment(900, 1100, "Gamma");
    click(1);
    auto* text = table->item(1, 1);
    QCOMPARE(text->text(), QString("Beta"));
    text->setText("Zoom");
    QCOMPARE(table->item(text->row(), 0)->data(Qt::UserRole).toLongLong(), qint64(610));
    QCOMPARE(dialog.transcript(false), QString("Zulu\nZoom\nLast\nGamma"));
  }

  void editAndExport() {
    SpeechDialog dialog(SPEECH_SAMPLE);
    dialog.appendSegment(20, 5330, "原文");
    dialog.appendSegment(6000, 8000, "discard");
    dialog.appendSegment(90000000, 90003040, "Hello!");
    dialog.table_->item(0, 1)->setText("校对🎧");
    for (int i = 0; i < 3; ++i) dialog.table_->item(i, 0)->setCheckState(Qt::Unchecked);
    QVERIFY(dialog.transcript(false).isEmpty());
    QVERIFY(!dialog.copy_->isEnabled() && !dialog.txt_->isEnabled() && !dialog.srt_->isEnabled());
    dialog.table_->item(0, 0)->setCheckState(Qt::Checked);
    dialog.table_->item(2, 0)->setCheckState(Qt::Checked);
    QVERIFY(dialog.copy_->isEnabled() && dialog.txt_->isEnabled() && dialog.srt_->isEnabled());
    QVERIFY(!dialog.transcript(true).contains("discard"));
    dialog.table_->item(1, 0)->setCheckState(Qt::Checked);
    QVERIFY(dialog.transcript(false).contains("discard"));
    dialog.table_->item(1, 1)->setText("  ");
    const QString text = QStringLiteral("校对🎧\nHello!");
    const QString srt = QStringLiteral("1\n00:00:00,020 --> 00:00:05,330\n校对🎧\n\n"
                                       "2\n25:00:00,000 --> 25:00:03,040\nHello!\n");
    for (bool subtitles : {false, true}) {
      QFile file(dir_.filePath(subtitles ? "校对.srt" : "校对.txt"));
      QVERIFY(dialog.writeTranscript(file.fileName(), subtitles).isEmpty());
      QVERIFY(file.open(QIODevice::ReadOnly));
      QCOMPARE(file.readAll(), (subtitles ? srt : text).toUtf8());
      QVERIFY(!dialog.writeTranscript(file.fileName(), !subtitles).isEmpty());
    }
    dialog.setSource(dir_.filePath("校对.srt"));
    dialog.appendSegment(0, 2000, "overwrite");
    QVERIFY(!dialog.writeTranscript(dialog.source(), true).isEmpty());
  }

  void dialogWorkflow() {
    const QString path = qEnvironmentVariable("ASTERVIEWX_SPEECH_FILE", SPEECH_SAMPLE);
    SpeechDialog dialog(path);
    dialog.show();
    QVERIFY(dialog.start_->isEnabled());
    QVERIFY(!dialog.copy_->isEnabled());
    dialog.start_->click();
    QVERIFY(dialog.busy());
    QVERIFY(!dialog.browse_->isEnabled());
    dialog.start_->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog.busy(), 5000);
    QVERIFY(dialog.browse_->isEnabled());
    if (qgetenv("ASTERVIEWX_SPEECH_LANG") == "zh") dialog.language_->setCurrentIndex(1);
    if (qEnvironmentVariableIsSet("ASTERVIEWX_SPEECH_FOCUS")) dialog.focus_->setChecked(true);
    if (qEnvironmentVariableIsSet("ASTERVIEWX_SPEECH_BASE") && dialog.model_->count() > 1)
      dialog.model_->setCurrentIndex(1);
    dialog.start_->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog.busy(), 30000);
    QVERIFY2(dialog.table_->rowCount() > 0, qPrintable(dialog.status_->text()));
    QVERIFY(dialog.copy_->isEnabled() && dialog.txt_->isEnabled() && dialog.srt_->isEnabled());
    QCoreApplication::processEvents();
    QVERIFY(dialog.start_->width() >= dialog.start_->sizeHint().width());
    if (path == SPEECH_SAMPLE) QVERIFY(dialog.transcript(false).contains("country", Qt::CaseInsensitive));
    const auto screenshot = qEnvironmentVariable("ASTERVIEWX_SPEECH_PREVIEW");
    if (!screenshot.isEmpty()) QVERIFY(dialog.grab().save(screenshot));
    if (QApplication::platformName() == "offscreen") {
      dialog.copy_->click();
      QCOMPARE(QApplication::clipboard()->text(), dialog.transcript(false));
    }
  }

  // Optional local benchmark. No user audio or output is logged in normal CI.
  void benchmarkFile() {
    const auto path = qEnvironmentVariable("ASTERVIEWX_SPEECH_FILE");
    if (path.isEmpty()) QSKIP("Set ASTERVIEWX_SPEECH_FILE for a local measurement");
    SpeechJob job(path, qgetenv("ASTERVIEWX_SPEECH_LANG"),
                  qEnvironmentVariableIsSet("ASTERVIEWX_SPEECH_BASE"), nullptr, SPEECH_MODELS,
                  qEnvironmentVariableIsSet("ASTERVIEWX_SPEECH_FOCUS"));
    QSignalSpy results(&job, &SpeechJob::segment);
    QSignalSpy done(&job, &SpeechJob::completed);
    QElapsedTimer timer;
    timer.start();
    job.start();
    QVERIFY(job.wait(300000));
    QCOMPARE(done.count(), 1);
    qInfo() << "elapsed ms" << timer.elapsed();
    for (const auto& row : results)
      qInfo().noquote() << row[0].toLongLong() << row[1].toLongLong() << row[2].toString();
    QVERIFY2(done.first().first().toString().isEmpty(), qPrintable(done.first().first().toString()));
    QVERIFY(!results.isEmpty());
  }
};

QTEST_MAIN(SpeechTests)
#include "SpeechTests.moc"
