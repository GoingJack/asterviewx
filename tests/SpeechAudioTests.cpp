#include "speech/SpeechAudio.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QVector>

#include <chrono>
#include <future>
#include <utility>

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

  void explicitAudioStream() {
    std::atomic_bool cancel{false};
    const auto tracks = SpeechAudio::tracks(wav_, cancel);
    QCOMPARE(tracks.size(), 1);
    QCOMPARE(tracks.first().index, 0);
    QCOMPARE(tracks.first().channels, 2);
    QVERIFY(tracks.first().language.isEmpty());
    QVERIFY(tracks.first().title.isEmpty());
    int calls = 0;
    const auto callback = [&](const float*, int, qint64, qint64) {
      ++calls;
      return false;
    };
    QVERIFY(SpeechAudio::decode(wav_, cancel, callback, 0).isEmpty());
    QCOMPARE(calls, 1);
    for (int index : {-2, 1, 99})
      QVERIFY(!SpeechAudio::decode(wav_, cancel, callback, index).isEmpty());
    QCOMPARE(calls, 1);
    cancel = true;
    QVERIFY(SpeechAudio::tracks(wav_, cancel).isEmpty());
  }

  void multiTrackVideo() {
    const QDir media(qEnvironmentVariable("ASTERVIEWX_TEST_MEDIA"));
    const auto path = media.filePath("tracks.mkv");
    if (!QFile::exists(path)) QSKIP("Run tests/make_media.py for media fixtures");
    std::atomic_bool cancel{false};
    const auto tracks = SpeechAudio::tracks(path, cancel);
    QCOMPARE(tracks.size(), 2);
    QCOMPARE(tracks[0].index, 1);
    QCOMPARE(tracks[0].language, QStringLiteral("eng"));
    QCOMPARE(tracks[1].index, 2);
    QCOMPARE(tracks[1].language, QStringLiteral("fra"));
    int calls = 0;
    const auto callback = [&](const float*, int, qint64, qint64) {
      ++calls;
      return false;
    };
    for (const auto& track : tracks) {
      QCOMPARE(track.channels, 2);
      QVERIFY(SpeechAudio::decode(path, cancel, callback, track.index).isEmpty());
    }
    // A video or subtitle index must not fall back to the default soundtrack.
    for (int index : {0, 3})
      QVERIFY(!SpeechAudio::decode(path, cancel, callback, index).isEmpty());
    QCOMPARE(calls, 2);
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
    QVERIFY(SpeechAudio::tracks(file.fileName(), cancel).isEmpty());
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
        auto tracks = SpeechAudio::tracks(path, cancel);
        auto error = SpeechAudio::decode(path, cancel, [](const float*, int, qint64, qint64) {
          return false;
        });
        return std::make_pair(tracks, error);
      });
      while (result.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready)
        QCoreApplication::processEvents();
      QCoreApplication::processEvents();
      QVERIFY(!connected);
      const auto outcome = result.get();
      QVERIFY(outcome.first.isEmpty());
      QVERIFY(!outcome.second.isEmpty());
    }
  }
};

QTEST_GUILESS_MAIN(SpeechAudioTests)
#include "SpeechAudioTests.moc"
