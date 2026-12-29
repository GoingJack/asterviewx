#include "base/FileUtils.h"
#include "base/Format.h"
#include "media/ImageExport.h"
#include "media/MediaTypes.h"
#include "media/PlayerSession.h"
#include "media/library/LibraryController.h"
#include "media/library/PlaylistModel.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class MediaCommonTests final : public QObject {
  Q_OBJECT

 private slots:
  void filtersMatchSupportedPaths() {
    const auto check = [](const QString& patterns, bool (*matches)(const QString&)) {
      for (const auto& pattern : patterns.split(' ')) {
        QVERIFY(pattern.startsWith("*."));
        const auto path = QStringLiteral("folder/clip.demo") + pattern.mid(1).toUpper();
        QVERIFY2(matches(path), qPrintable(path));
        QVERIFY(!matches(path + ".part"));
      }
    };
    check(MediaTypes::videoPatterns(), MediaTypes::isVideo);
    check(MediaTypes::imagePatterns(), MediaTypes::isImage);
    check(MediaTypes::audioPatterns(), MediaTypes::isAudio);
    check(MediaTypes::subtitlePatterns(), MediaTypes::isSubtitle);
    QVERIFY(MediaTypes::isVideo("movie.MTS"));
    QVERIFY(MediaTypes::isImage("photo.HeIc"));
    QVERIFY(MediaTypes::isAudio("voice.opus"));
    QVERIFY(MediaTypes::isSubtitle("subtitle.srt"));
    QVERIFY(!MediaTypes::isVideo("animated.gif"));
    QVERIFY(!MediaTypes::isImage("photo.png/unknown"));
  }

  void mediaLabels() {
    QCOMPARE(Format::time(-1), QString("00:00"));
    QCOMPARE(Format::duration(0), QString("--:--"));
    QCOMPARE(Format::duration(61009), QString("01:01"));
    QCOMPARE(Format::duration(3661000), QString("01:01:01"));
    QCOMPARE(Format::time(61009, 360000000), QString("000:01:01"));
    QCOMPARE(Format::fileSize(1024), QString("1.00 KB"));
  }

  void playbackOrder() {
    using namespace PlaylistNavigation;
    QCOMPARE(adjacent(-1, 0, Order::RepeatAll, true, true), -1);
    QCOMPARE(adjacent(-1, 4, Order::Sequential, false, false), 3);
    QCOMPARE(adjacent(3, 4, Order::Sequential, true, true), -1);
    QCOMPARE(adjacent(3, 4, Order::Sequential, true, false), 0);
    QCOMPARE(adjacent(3, 4, Order::RepeatAll, true, true), 0);
    QCOMPARE(adjacent(1, 4, Order::RepeatOne, true, true), 1);
    QCOMPARE(adjacent(1, 4, Order::RepeatOne, false, false), 0);
    QCOMPARE(adjacent(0, 1, Order::Shuffle, true, true), 0);
    for (int i = 0; i < 8; ++i) {
      const int next = adjacent(i, 8, Order::Shuffle, true, true);
      QVERIFY(next >= 0 && next < 8 && next != i);
    }
  }

  void restoreExistingSession() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings settings(dir.filePath("session.ini"), QSettings::IniFormat);
    settings.setValue("playlist/items/size", 3);
    settings.setValue("playlist/items/1/path", "first.mp4");
    settings.setValue("playlist/items/2/path", "skip.jpg");
    settings.setValue("playlist/items/3/path", "second.mkv");
    settings.setValue("playlist/items/3/duration", 2500);
    settings.setValue("playlist/items/3/favorite", true);
    settings.setValue("playlist/currentIndex", 1);
    settings.setValue("playlist/playMode", 2);
    settings.setValue("playlist/resumePositions/size", 1);
    settings.setValue("playlist/resumePositions/1/path", "second.mkv");
    settings.setValue("playlist/resumePositions/1/time", 1222);
    settings.setValue("images/items/size", 1);
    settings.setValue("images/items/1/path", "first.png");
    settings.setValue("mediaList/imagesActive", true);
    settings.setValue("player/volume", 160);
    settings.setValue("player/rate", 1.5);
    PlaylistModel videos, images;
    auto session = PlayerSession::load(settings, videos, images);
    QCOMPARE(videos.rowCount(), 2);
    QCOMPARE(videos.currentIndex(), 1);
    QVERIFY(videos.isFavorite(1));
    QCOMPARE(videos.durationAt(1), 2500);
    QCOMPARE(session.positions.value("second.mkv"), 1222);
    QCOMPARE(session.order, PlaylistNavigation::Order::RepeatAll);
    QCOMPARE(session.volume, 100);
    QCOMPARE(session.rate, 1.5f);
    QVERIFY(session.imagesActive);
    QCOMPARE(images.fileAt(0), QString("first.png"));

    images.setFavorite(0, true);
    session.positions.clear();
    session.currentIsImage = true;
    session.save(settings, videos, images);
    QCOMPARE(settings.value("playlist/items/size").toInt(), 2);
    QCOMPARE(settings.value("playlist/resumePositions/size").toInt(), 0);
    QVERIFY(settings.value("images/items/1/favorite").toBool());
    const auto restored = PlayerSession::load(settings, videos, images);
    QVERIFY(restored.positions.isEmpty());
    QVERIFY(restored.currentIsImage);
    QVERIFY(images.isFavorite(0));
  }

  void libraryImport() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QStringList paths = {dir.path(), dir.path(), "movie.mp4", "first.SRT", "other.ass",
                               "voice.mp3", "picture.gif"};
    const auto input = LibraryController::classify(paths, true);
    QCOMPARE(input.directories.size(), 1);
    QCOMPARE(input.videos, QStringList{"movie.mp4"});
    QCOMPARE(input.images, QStringList{"picture.gif"});
    QCOMPARE(input.audio, QStringList{"voice.mp3"});
    QCOMPARE(input.subtitle, QString("other.ass"));
    QVERIFY(LibraryController::classify(paths, false).audio.isEmpty());

    PlaylistModel videos, images;
    LibraryController library(videos, images);
    const QString movie = dir.filePath("movie.mp4");
    const QString gif = dir.filePath("AsterViewX Recording test.gif");
    QVERIFY(QFile(movie).open(QIODevice::WriteOnly));
    QVERIFY(QFile(gif).open(QIODevice::WriteOnly));
    library.restoreCaptures({}, {}, {dir.path()});
    QCOMPARE(images.rowCount(), 1);
    QCOMPARE(videos.rowCount(), 0);
    QSignalSpy batches(&library, &LibraryController::batchAdded);
    library.scanFolder(dir.path(), false, true);
    QTRY_VERIFY(!library.isScanning());
    QCOMPARE(batches.count(), 1);
    QVERIFY(batches.first().at(2).toBool());
    QCOMPARE(library.addFiles({movie}, false), 0);
    QCOMPARE(videos.rowCount(), 1);

    videos.clear();
    library.scanFolder(dir.path(), false, true);
    library.stopScanning();
    QCoreApplication::processEvents();
    QCOMPARE(videos.rowCount(), 0);
  }

  void appendAndPrepend() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto first = dir.filePath("one.png");
    const auto next = dir.filePath("two.png");
    QImage image(8, 6, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(ImageExport::write(image, first).isEmpty());
    QVERIFY(FileUtils::copyOriginal(first, next).isEmpty());
    QVERIFY(!ImageExport::write(image, next, next).isEmpty());
    PlaylistModel images;
    QCOMPARE(images.addFiles({first, first, dir.filePath("missing.jpg")}, false, true), 0);
    QCOMPARE(images.prependFiles({next, first, next}, false, true), 0);
    QCOMPARE(images.rowCount(), 2);
    QCOMPARE(images.currentIndex(), 1);
    QCOMPARE(images.indexOf(first), 1);
    QCOMPARE(images.indexOf(next), 0);
  }
};

QTEST_GUILESS_MAIN(MediaCommonTests)
#include "MediaCommonTests.moc"
