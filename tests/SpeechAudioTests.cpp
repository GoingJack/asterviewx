#include "SpeechAudio.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QVector>

#include <chrono>
#include <future>

class SpeechAudioTests final : public QObject {
  Q_OBJECT

  QTemporaryDir dir_;
  QString wav_;

 private slots:
  void initTestCase() {
    QVERIFY(dir_.isValid());
    wav_ = dir_.filePath(QStringLiteral("测试 audio.wav"));
    QFile file(wav_);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    constexpr quint32 rate = 48000;
    constexpr quint32 bytes = rate * 4;
    out.writeRawData("RIFF", 4);
    out << quint32(36 + bytes);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(2) << rate << bytes << quint16(4) << quint16(16);
    out.writeRawData("data", 4);
    out << bytes;
    // First half left only, second half right only. Both must survive the downmix.
    for (quint32 i = 0; i < rate; ++i)
      out << qint16(i < rate / 2 ? 16384 : 0) << qint16(i < rate / 2 ? 0 : -16384);
    QCOMPARE(out.status(), QDataStream::Ok);
  }

  void resamplesStereoAndDrainsTail() {
    QVector<float> output;
    bool timingOk = true;
    std::atomic_bool cancel{false};
    const auto error = SpeechAudio::decode(wav_, cancel, [&](const float* data, int count,
                                                            qint64 start, qint64 duration) {
      timingOk &= count > 0 && start == output.size() / 16 && duration == 1000;
      for (int i = 0; i < count; ++i) output.append(data[i]);
      return true;
    });
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(timingOk);
    QCOMPARE(output.size(), 16000);
    QVERIFY(output[4000] > 0.2f && output[4000] < 0.4f);
    QVERIFY(output[12000] < -0.2f && output[12000] > -0.4f);
  }

  void cancellationAndEarlyStop() {
    std::atomic_bool cancel{true};
    int calls = 0;
    const auto stop = [&](const float*, int, qint64, qint64) {
      ++calls;
      return false;
    };
    QVERIFY(SpeechAudio::decode(wav_, cancel, stop).isEmpty());
    QCOMPARE(calls, 0);
    cancel = false;
    QVERIFY(SpeechAudio::decode(wav_, cancel, stop).isEmpty());
    QCOMPARE(calls, 1);
    QVERIFY(SpeechAudio::decode(wav_, cancel, [&](const float*, int, qint64, qint64) {
      ++calls;
      cancel = true;
      return true;
    }).isEmpty());
    QCOMPARE(calls, 2);
  }

  void rejectsMissingAndInvalidFiles() {
    std::atomic_bool cancel{false};
    bool called = false;
    const auto consume = [&](const float*, int, qint64, qint64) {
      called = true;
      return false;
    };
    QFile file(dir_.filePath("invalid.wav"));
    QVERIFY(!SpeechAudio::decode(file.fileName(), cancel, consume).isEmpty());
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("bad audio"), qint64(9));
    file.close();
    QVERIFY(!SpeechAudio::decode(file.fileName(), cancel, consume).isEmpty());
    QVERIFY(!called);
  }

  void refusesUrlsAndNestedRequests() {
    QTcpServer listener;
    listener.setProxy(QNetworkProxy::NoProxy);
    QVERIFY(listener.listen(QHostAddress::LocalHost));
    const QString url = QStringLiteral("http://127.0.0.1:%1/audio.ts").arg(listener.serverPort());
    QFile list(dir_.filePath("playlist.m3u8"));
    QVERIFY(list.open(QIODevice::WriteOnly));
    const QByteArray hls = "#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXTINF:1,\n" +
                           url.toUtf8() + "\n#EXT-X-ENDLIST\n";
    QCOMPARE(list.write(hls), qint64(hls.size()));
    list.close();

    // If I/O restrictions regress, immediately unblock a waiting HTTP client.
    std::atomic_bool cancel{false};
    bool connected = false;
    connect(&listener, &QTcpServer::newConnection, &listener, [&] {
      connected = true;
      cancel = true;
      listener.nextPendingConnection()->abort();
    });
    for (const QString& path : {url, list.fileName()}) {
      auto result = std::async(std::launch::async, [&] {
        return SpeechAudio::decode(path, cancel, [](const float*, int, qint64, qint64) {
          return false;
        });
      });
      while (result.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready)
        QCoreApplication::processEvents();
      QCoreApplication::processEvents();
      QVERIFY(!connected);
      QVERIFY(!result.get().isEmpty());
    }
  }
};

QTEST_GUILESS_MAIN(SpeechAudioTests)
#include "SpeechAudioTests.moc"
