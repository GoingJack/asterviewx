#include "app/AppStartup.h"
#include "filesearch/FileSearchDialog.h"

#include <QAccessible>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest>

#include <algorithm>
#include <numeric>

#ifdef Q_OS_WIN
#include "filesearch/Scanner_win.h"
#include <windows.h>
#include <winioctl.h>
#include <cstring>
#endif

using namespace FileSearch;
namespace {
bool touch(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
}

QString canonical(const QString& path) { return QFileInfo(path).canonicalFilePath(); }

QMenu* columnMenu(QTableView* table, int section) {
  auto* header = table->horizontalHeader();
  const QPoint at(header->sectionViewportPosition(section) + 12, header->height() / 2);
  QContextMenuEvent context(QContextMenuEvent::Mouse, at, header->viewport()->mapToGlobal(at));
  QApplication::sendEvent(header->viewport(), &context);
  return qobject_cast<QMenu*>(QApplication::activePopupWidget());
}

void clickHeader(QTableView* table, Column column) {
  auto* header = table->horizontalHeader();
  const QPoint at(header->sectionViewportPosition(int(column)) + 16, header->height() / 2);
  QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier, at);
}

void dragDivider(QTableView* table, Column column, int delta) {
  auto* header = table->horizontalHeader();
  auto* viewport = header->viewport();
  const int edge = header->sectionViewportPosition(int(column)) + header->sectionSize(int(column));
  const QPoint start(edge - 2, header->height() / 2), end(start.x() + delta, start.y());
  QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, start);
  QMouseEvent move(QEvent::MouseMove, end, viewport->mapToGlobal(end), Qt::NoButton,
                   Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &move);
  QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, end);
  QApplication::processEvents();
}

QString indexFile(const QString& path) {
  QDir dir(path);
  const auto files = dir.entryList({"avx-*.idx"}, QDir::Files, QDir::Name | QDir::Reversed);
  return files.isEmpty() ? QString() : dir.filePath(files.first());
}

QStringList matches(const Catalogs& tables, const QString& text, Kind kind = Kind::All) {
  std::atomic_bool cancel{false};
  const auto result = search(tables, Query(text, kind), cancel);
  QStringList paths;
  for (size_t i = 0; i < result.count; ++i) paths << displayPath(result.item(i).path);
  return paths;
}
}  // namespace

class FileSearchTests final : public QObject {
  Q_OBJECT
  QTemporaryDir profile_;

 private slots:
  void initTestCase() {
    QVERIFY(profile_.isValid());
    QCoreApplication::setOrganizationName("AsterViewXTests");
    QCoreApplication::setApplicationName("FileSearchTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile_.path());
    QVERIFY(QSettings().fileName().startsWith(profile_.path()));
    QSettings().setValue("application/language", qEnvironmentVariable("ASTER_TEST_LANGUAGE", "en"));
    configureInterface();
  }

  void cleanup() {
    QSettings().remove("itemViews/fileResults");
  }

  void sortAcrossCatalogs() {
    auto first = std::make_shared<Index>("/B");
    auto second = std::make_shared<Index>("/A");
    first->append({{0, 0, "clip10.mp4"}, {0, 0, "other-clip.txt"}, {0, 14, "clip2"}});
    second->append({{0, 0, "Clip1.jpg"}, {0, 0, "clip"}, {0, 0, "clip11.mov"}});
    first->finish();
    second->finish();
    std::atomic_bool cancel{false};
    for (const auto& term : {"", "clip"}) {
      auto result = search({first, second}, Query(term), cancel);
      const auto original = result.key(0);
      QCOMPARE(result.count, size_t(6));
      sortResults(result, {Column::Name}, cancel);
      QCOMPARE(displayPath(result.item(0).path), QString("/A/clip"));
      QCOMPARE(displayPath(result.item(1).path), QString("/A/Clip1.jpg"));
      QCOMPARE(displayPath(result.item(2).path), QString("/B/clip2"));
      QCOMPARE(displayPath(result.item(3).path), QString("/B/clip10.mp4"));
      for (size_t row = 0; row < result.count; ++row)
        QCOMPARE(result.position(result.key(row)), row);
      QVERIFY(!result.key(result.count).catalog);
      sortResults(result, {Column::Location}, cancel);
      for (size_t row = 0; row < result.count; ++row)
        QVERIFY(displayPath(result.item(row).path).startsWith(row < 3 ? "/A/" : "/B/"));
      sortResults(result, {Column::Extension, Qt::DescendingOrder}, cancel);
      QCOMPARE(displayPath(result.item(0).path), QString("/B/other-clip.txt"));
      QCOMPARE(displayPath(result.item(1).path), QString("/B/clip10.mp4"));
      sortResults(result, {Column::Type}, cancel);
      for (size_t row = 1; row < result.count; ++row)
        QVERIFY(typeName(result.item(row - 1).kind) <= typeName(result.item(row).kind));
      sortResults(result, {}, cancel);
      QCOMPARE(result.position(original), size_t(0));
      QVERIFY(result.order.empty());
    }
  }

  void metadataOrder() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = canonical(temp.path());
    const auto root = path.toUtf8().toStdString();
    auto table = std::make_shared<Index>(root);
    const auto now = QDateTime::currentDateTimeUtc().addDays(-2);
    const int sizes[] = {1024, 5, 100000};
    for (int i = 0; i < 3; ++i) {
      const auto name = QString("file%1.txt").arg(i);
      QFile file(temp.filePath(name));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(QByteArray(sizes[i], 'a')), qint64(sizes[i]));
      QVERIFY(file.flush());
      QVERIFY(file.setFileTime(now.addSecs(-i * 60), QFileDevice::FileModificationTime));
      file.close();
      table->append({{0, 0, name.toStdString()}});
    }
    QVERIFY(QDir(path).mkdir("folder.part"));
    table->append({{0, 1, "folder.part"}, {0, 0, "vanished.txt"}});
    table->finish();
    std::atomic_bool cancel{false};
    auto result = search({table}, Query(""), cancel);
    const auto name = [&](size_t row) { return displayPath(result.item(row, PathPart::Name).path); };
    sortResults(result, {Column::Size}, cancel);
    QCOMPARE(name(0), QString("file1.txt"));
    QCOMPARE(name(1), QString("file0.txt"));
    QCOMPARE(name(2), QString("file2.txt"));
    sortResults(result, {Column::Size, Qt::DescendingOrder}, cancel);
    QCOMPARE(name(0), QString("file2.txt"));
    QCOMPARE(name(2), QString("file1.txt"));
    sortResults(result, {Column::Modified}, cancel);
    QCOMPARE(name(0), QString("file2.txt"));
    QCOMPARE(name(1), QString("file1.txt"));
    QCOMPARE(name(2), QString("file0.txt"));
    QCOMPARE(name(4), QString("vanished.txt"));
    for (const auto col : {Column::Created, Column::Accessed}) {
      sortResults(result, {col}, cancel);
      for (size_t i = 0; i < 4; ++i) {
        const auto value = readDetails(result.item(i).path).value(col);
        QVERIFY(value != Details::unknown);
        if (i > 0) QVERIFY(readDetails(result.item(i - 1).path).value(col) <= value);
      }
    }
    QVERIFY(readDetails(root + "/folder.part").attributes.contains('D'));
    sortResults(result, {Column::Attributes}, cancel);
    for (size_t i = 1; i < result.count; ++i)
      QVERIFY(readDetails(result.item(i - 1).path).attributes <= readDetails(result.item(i).path).attributes);
  }

  void liveSizeOrder() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = canonical(temp.path()).toUtf8().toStdString();
    QVERIFY(QDir(temp.path()).mkdir("keep"));
    for (int bytes : {10, 20, 30, 40}) {
      QFile file(temp.filePath(QString::number(bytes)));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(QByteArray(bytes, 'x')), qint64(bytes));
    }
    // Synthetic children exercise the large-catalog path without creating
    // thousands of real folders. A shallow refresh keeps these IDs intact.
    Batch folders{{0, 1, "keep"}};
    for (uint64_t i = 2; i <= 4100; ++i) folders.push_back({1, i, std::to_string(i)});
    auto table = std::make_shared<Index>(root);
    table->append({{0, 0, "30"}, {0, 0, "10"}, {0, 0, "20"}, {0, 0, "40"}});
    table->append(folders);
    table->finish();
    std::atomic_bool cancel{false};
    SortCache cache;
    const auto sorted = [&] {
      auto result = search({table}, Query(""), cancel);
      sortResults(result, {Column::Size}, cancel, &cache);
      QStringList names;
      for (size_t i = 0; i < 4; ++i) names << displayPath(result.item(i, PathPart::Name).path);
      return names;
    };
    QCOMPARE(sorted(), QStringList({"10", "20", "30", "40"}));
    QVERIFY(!cache.catalogs.empty());
    QVERIFY(QFile::rename(temp.filePath("10"), temp.filePath("renamed")));
    QVERIFY(table->refresh(root, cancel));
    QCOMPARE(sorted(), QStringList({"renamed", "20", "30", "40"}));
    table->reset();
    table->append({{0, 0, "20"}, {0, 0, "40"}, {0, 0, "renamed"}, {0, 0, "30"}});
    table->append(folders);
    table->finish();
    QCOMPARE(sorted(), QStringList({"renamed", "20", "30", "40"}));
  }

  void filteredMetadataOrder() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = canonical(temp.path()).toUtf8().toStdString();
    auto table = std::make_shared<Index>(root);
    QVERIFY(QDir(temp.path()).mkdir("源码"));
    QVERIFY(QDir(temp.path()).mkdir("other"));
    // High, sparse IDs, multiple batches, ties, a folder and a missing file.
    Batch batch{{0, 1, "源码"}, {0, 2, "folder.cpp"}, {0, 3, "other"}, {0, 0, "missing.cpp"}};
    QVERIFY(QDir(temp.path()).mkdir("folder.cpp"));
    const auto now = QDateTime::currentDateTimeUtc().addDays(-1);
    for (int i = 0; i < 1050; ++i) {
      for (int j = 0; j < 5; ++j)
        batch.push_back({0, 0, std::to_string(i * 5 + j) + ".h"});
      const auto name = QString("文件%1.cpp").arg(i);
      QFile file(temp.filePath((i < 550 ? "源码/" : "other/") + name));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(QByteArray(i % 17 + 1, 'a')), qint64(i % 17 + 1));
      QVERIFY(file.flush());
      QVERIFY(file.setFileTime(now.addSecs(-(i % 13) * 60), QFileDevice::FileModificationTime));
      batch.push_back({i < 550 ? 1u : 3u, 0, name.toUtf8().toStdString()});
    }
    table->append(batch);
    table->finish();
    std::atomic_bool cancel{false};
    const Query query("*.cpp");
    SortCache cache;
    auto result = search({table}, query, cancel);
    QCOMPARE(result.count, size_t(1052));
    const auto check = [&](Column col, Qt::SortOrder direction) {
      std::vector<qint64> expected;
      Result previous;
      previous.order = std::move(result.order);
      result.order.clear();
      for (size_t i = 0; i < result.count; ++i)
        expected.push_back(readDetails(result.item(i).path).value(col));
      IndexBuffer<size_t> order(result.count);
      std::iota(order.begin(), order.end(), size_t(0));
      std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (expected[a] == Details::unknown) return false;
        if (expected[b] == Details::unknown) return true;
        return direction == Qt::AscendingOrder ? expected[a] < expected[b] : expected[a] > expected[b];
      });
      sortResults(result, {col, direction}, cancel, &cache, &previous);
      QVERIFY(result.order == order);
      QCOMPARE(cache.values.size(), result.count);
      QVERIFY(std::equal(expected.begin(), expected.end(), cache.values.begin()));
    };
    check(Column::Modified, Qt::AscendingOrder);
    check(Column::Modified, Qt::DescendingOrder);
    check(Column::Attributes, Qt::AscendingOrder);
    check(Column::Created, Qt::DescendingOrder);
    check(Column::Size, Qt::AscendingOrder);
    // In-place edits don't change index IDs. A direction change must
    // notice a write even if the user clicks again immediately.
    QVERIFY(QFile::resize(temp.filePath("源码/文件0.cpp"), 500));
    check(Column::Size, Qt::DescendingOrder);
    QCOMPARE(displayPath(result.item(0, PathPart::Name).path), QString("文件0.cpp"));
    QVERIFY(QFile::rename(temp.filePath("源码/文件0.cpp"), temp.filePath("源码/new.cpp")));
    QVERIFY(table->refresh(root + "/源码", cancel));
    result = search({table}, query, cancel);
    check(Column::Size, Qt::DescendingOrder);
    QCOMPARE(displayPath(result.item(0, PathPart::Name).path), QString("new.cpp"));
    sortResults(result, {Column::Name}, cancel, &cache);
    QVERIFY(cache.values.empty());
  }

#ifdef Q_OS_WIN
  void driveNumericOrder() {
    // Include two drives, gaps, ties across block boundaries, pre-1970
    // times and unknown values. The synthetic paths must never be probed.
    std::atomic_bool cancel{false};
    Catalogs tables;
    std::vector<FileStats> stats;
    for (int drive = 0; drive < 2; ++drive) {
      auto table = std::make_shared<Index>(drive ? "Y:/" : "Z:/", true);
      Batch batch;
      for (int i = 0; i < 150000; ++i) {
        Record row{0, 0, std::to_string(i) + (i % 5 ? ".cpp" : ".h")};
        row.stats.modified = i % 17 ? (i * 127LL % 8003) - 4000 : Details::unknown;
        if (i == 1) row.stats.modified = INT64_MIN + 1;
        if (i == 2) row.stats.modified = INT64_MAX - 1;
        row.stats.bytes = i % 11 ? (i % 1023) * 987654321LL : Details::unknown;
        if (!(i % 359)) row.parent = 123;
        else stats.push_back(row.stats);
        batch.push_back(std::move(row));
      }
      table->append(batch);
      table->finish();
      tables.push_back(table);
    }
    auto result = search(tables, Query(""), cancel);
    QCOMPARE(result.count, stats.size());
    QVERIFY(result.ranks.back().front().runs.size() > 100);
    const auto plain = result;
    SortCache cache;
    for (const auto column : {Column::Modified, Column::Size}) {
      const auto value = [&](size_t i) {
        return column == Column::Modified ? stats[i].modified : stats[i].bytes;
      };
      for (const auto direction : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        std::vector<size_t> order(result.count);
        std::iota(order.begin(), order.end(), size_t(0));
        std::stable_sort(order.begin(), order.end(), [&](size_t i, size_t j) {
          const auto a = value(i), b = value(j);
          if (a == Details::unknown) return false;
          if (b == Details::unknown) return true;
          return direction == Qt::AscendingOrder ? a < b : a > b;
        });
        sortResults(result, {column, direction}, cancel, &cache);
        QVERIFY(result.order.empty());
        QVERIFY(cache.values.empty());
        QCOMPARE(result.compactOrder.size(), order.size());
        QVERIFY(std::equal(order.begin(), order.end(), result.compactOrder.begin()));
        for (const size_t offset : {0u, 511u, 512u, 65535u}) {
          const auto key = plain.key(order[offset]);
          QCOMPARE(result.key(offset).catalog, key.catalog);
          QCOMPARE(result.key(offset).id, key.id);
          QCOMPARE(result.position(key), offset);
        }
      }
    }
    sortResults(result, {}, cancel, &cache);
    QVERIFY(result.compactOrder.empty());
    QCOMPARE(result.key(512).id, plain.key(512).id);
  }

  void driveStatsSnapshot() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const Root root{"Z:/", true};
    const auto storage = temp.filePath("index");
    ChangePoint point;
    point.identity = "drive-probe";
    std::atomic_bool cancel{false};
    auto table = std::make_shared<Index>(root.path, true);
    Batch rows;
    for (int i = 0; i < 4100; ++i)
      rows.push_back({0, 0, std::to_string(i) + ".cpp", true, {i - 400LL, i * 4096LL}});
    table->append(rows);
    table->finish();
    Cache cache(storage, root, Method::Automatic, point);
    QVERIFY(cache.save(*table, point, Method::Directory, 0, cancel));
    const auto file = indexFile(storage);
    const auto stats = file + ".stats";
    QVERIFY(QFileInfo(stats).size() > 4100 * 16);
    QCOMPARE(Cache::diskBytes(storage), QFileInfo(file).size() + QFileInfo(stats).size());
    const auto check = [&] {
      auto result = search({table}, Query("*.cpp"), cancel);
      sortResults(result, {Column::Modified}, cancel);
      QCOMPARE(result.key(0).id, 1u);
      sortResults(result, {Column::Size, Qt::DescendingOrder}, cancel);
      QCOMPARE(result.key(0).id, 4100u);
    };
    check();
    table->reset();
    QVERIFY(cache.load(*table, cancel));
    check();
    table->reset();
    QVERIFY(QFile::resize(stats, 128));
    // Losing the optional columns never invalidates a valid name index.
    QVERIFY(cache.load(*table, cancel));
    auto result = search({table}, Query(""), cancel);
    QCOMPARE(result.count, size_t(4100));
    std::vector<qint64> keys(result.count, FileStats::unread);
    QCOMPARE(SortCache::indexedKeys(result.ranks.back().front(), Column::Modified,
                                    keys.data(), cancel), size_t(0));
    table->reset();
    QVERIFY(Cache::clear(storage));
    QCOMPARE(Cache::diskBytes(storage), qint64(0));
    QVERIFY(!QFileInfo::exists(stats));
  }

  void driveMetadataChanges() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = canonical(temp.path()).toUtf8().toStdString();
    const auto file = temp.filePath("file.bin");
    QVERIFY(touch(file));
    QVERIFY(touch(temp.filePath("second.bin")));
    QVERIFY(QFile::resize(temp.filePath("second.bin"), 50));
    std::atomic_bool cancel{false}, edited{false};
    auto watcher = monitor({root, true}, [&](const std::string& path, Change change) {
      if (change == Change::Entry && path == root + "/file.bin") edited = true;
    });
    QVERIFY(watcher);
    auto table = std::make_shared<Index>(root, true);
    const auto report = scan({root, false}, Method::Directory, 1, cancel,
                             [&](const Batch& b) { table->append(b); }, [] {});
    QCOMPARE(report.error, 0);
    table->finish();
    auto result = search({table}, Query(""), cancel);
    sortResults(result, {Column::Size}, cancel);
    QCOMPARE(result.item(0).path, root + "/file.bin");
    const auto revision = table->statsRevision();
    QVERIFY(QFile::resize(file, 128));
    QTRY_VERIFY_WITH_TIMEOUT(edited.load(), 5000);
    const Names only{"file.bin"};
    QVERIFY(!table->refresh(root, cancel, false, nullptr, &only));
    QVERIFY(table->statsRevision() > revision);
    sortResults(result, {Column::Size}, cancel);
    QCOMPARE(result.item(1).path, root + "/file.bin");
    std::vector<qint64> keys(2, FileStats::unread);
    const auto& group = result.ranks.back().front();
    QCOMPARE(SortCache::indexedKeys(group, Column::Modified, keys.data(), cancel), size_t(2));
    QCOMPARE(keys[result.key(1).id - 1], readDetails(root + "/file.bin").modified);
  }
#endif

  void sortedQuerySuperseded() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    for (int i = 0; i < 530; ++i)
      QVERIFY(touch(temp.filePath(QString("unit%1.cpp").arg(i))));
    QVERIFY(touch(temp.filePath("header.h")));
    FileSearchEngine engine(nullptr, profile_.filePath("sort-session"));
    engine.start(temp.path(), false, FileSearchEngine::Mode::MemoryOnly);
    engine.find("*.cpp", Kind::All);
    QTRY_VERIFY(!engine.building() && engine.result().count == 530);
    engine.sort(Column::Modified, Qt::AscendingOrder);
    engine.sort(Column::Size, Qt::DescendingOrder);
    QTRY_VERIFY(!engine.sorting());
    QCOMPARE(engine.result().count, size_t(530));
    QVERIFY(QFile::resize(temp.filePath("unit27.cpp"), 100));
    engine.find("*.cpp", Kind::All);
    QTRY_VERIFY(!engine.sorting());
    QCOMPARE(displayPath(engine.result().item(0, PathPart::Name).path), QString("unit27.cpp"));
    // Don't reuse the old matches when a header click overtakes a query.
    engine.find("*.h", Kind::All);
    engine.sort(Column::Size, Qt::AscendingOrder);
    QTRY_VERIFY(!engine.sorting());
    QCOMPARE(engine.result().count, size_t(1));
    QCOMPARE(displayPath(engine.result().item(0, PathPart::Name).path), QString("header.h"));
    engine.setActive(false);
    engine.find("*.cpp", Kind::All);
    engine.sort(Column::Size, Qt::DescendingOrder);
    engine.setActive(true);
    QTRY_VERIFY(!engine.sorting());
    QCOMPARE(engine.result().count, size_t(530));
    QCOMPARE(displayPath(engine.result().item(0, PathPart::Name).path), QString("unit27.cpp"));
  }

  void parentsAndNames() {
    auto first = std::make_shared<Index>("/A");
    auto second = std::make_shared<Index>("/B");
    Catalogs tables{first, second};
    const uint64_t nested = 0xABCDEF0012003456ULL;
    first->append({{nested, 0, "Project final.MP4"}, {8, nested, "Clips"},
                   {99, 0, "missing_parent.mov"}, {8, 0, "a project.txt"}});
    QVERIFY(matches(tables, "project").isEmpty());
    first->append({{0, 8, "素材"}, {8, 0, "Äpfel.jpg"}, {8, 0, "Cafe\xcc\x81.png"},
                   {8, 0, ".note"}, {0, 0, "project"}, {8, 0, "test-a.mp4"}});
    second->append({{0, 8, "other"}, {8, 0, "Project.pdf"}});
    const auto count = first->finish();
    second->finish();
    QCOMPARE(count.folders, uint64_t(2));
    QCOMPARE(count.files, uint64_t(7));
    QCOMPARE(count.missing, uint64_t(1));
    QCOMPARE(matches(tables, "PROject").front(), QString("/A/project"));
    QCOMPARE(matches(tables, "project FINAL"), QStringList{"/A/素材/Clips/Project final.MP4"});
    QCOMPARE(matches(tables, "\"Project final\""), QStringList{"/A/素材/Clips/Project final.MP4"});
    QCOMPARE(matches(tables, "project -final", Kind::Document).size(), 2);
    QCOMPARE(matches(tables, "ext:mp4;PDF").size(), 3);
    QCOMPARE(matches(tables, "test-?.MP4").size(), 1);
    QCOMPARE(matches(tables, "path:素材 *.MP4").size(), 2);
    QCOMPARE(matches(tables, "path:素材 -path:Clips *.MP4").size(), 1);
    QCOMPARE(matches(tables, "path:Clips").size(), 2);
    QCOMPARE(matches(tables, "*.MP4").size(), 2);
    QCOMPARE(matches(tables, "*Project*").size(), 4);
    QCOMPARE(matches(tables, "ext:.mP4,pdf").size(), 3);
    QCOMPARE(matches(tables, "path:other *.pdf").size(), 1);
    QCOMPARE(matches(tables, "Clips\\Project").size(), 1);
    QCOMPARE(matches(tables, "材/CLI").size(), 2);
    QCOMPARE(matches(tables, "/A/素材/").size(), 7);
    QCOMPARE(matches(tables, "/A/素材/Clips/proj").size(), 1);
    QCOMPARE(matches(tables, "/b/other").size(), 2);
    QCOMPARE(matches(tables, "äpfel").size(), 1);
    QCOMPARE(matches(tables, "Café").size(), 1);
    QCOMPARE(matches(tables, "素材", Kind::Folder).size(), 1);
    QCOMPARE(matches(tables, "note").size(), 1);
    QVERIFY(matches(tables, "missing").isEmpty());
    QVERIFY(matches(tables, "not here").isEmpty());
    QVERIFY(matches(tables, "project", Kind::Image).isEmpty());
  }

  void missingParentsAndFallback() {
    auto idx = std::make_shared<Index>("/scope");
    idx->append({{0, 0, "first"}, {99, 0, "orphan"}, {0, 0, "last"},
                 {4, 3, "cycle-a"}, {3, 4, "cycle-b"}, {4, 0, "bad-child"}});
    QCOMPARE(matches({idx}, "cycle").size(), 0);
    QCOMPARE(idx->finish().total(), uint64_t(2));
    std::atomic_bool stop{false};
    const auto old = search({idx}, Query(""), stop);
    QCOMPARE(old.count, size_t(2));
    QCOMPARE(displayPath(old.item(0).path), QString("/scope/first"));
    QCOMPARE(displayPath(old.item(1).path), QString("/scope/last"));
    QVERIFY(old.item(2).path.empty());
    QCOMPARE(old.position(old.key(1)), size_t(1));
    idx->reset();
    idx->append({{0, 0, "replacement"}});
    idx->finish();
    const auto current = search({idx}, Query(""), stop);
    QVERIFY(old.item(0).path.empty());
    QCOMPARE(current.position(old.key(0)), current.count);
    QCOMPARE(displayPath(current.item(0).path), QString("/scope/replacement"));
  }

  void parallelWalkAndReconcile() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = canonical(dir.path());
    QDir folder(root);
    QVERIFY(folder.mkpath("a/b/c"));
    QVERIFY(touch(folder.filePath("a/b/c/示例.PNG")));
    QVERIFY(touch(folder.filePath("a/b/c/.hidden")));
    QVERIFY(touch(folder.filePath("a/b/c/other.mp4")));
    QVERIFY(touch(folder.filePath("a/同名.png")));
    QVERIFY(touch(folder.filePath("同名.png")));
#ifdef Q_OS_MACOS
    QVERIFY(QFile::link(root, folder.filePath("a/b/c/link-to-root")));
#endif
    const auto path = root.toUtf8().toStdString();
    std::atomic_bool stop{false};
    auto idx = std::make_shared<Index>(path);
    auto report = scan({path, false}, Method::Volume, 8, stop,
                       [&](const Batch& b) { idx->append(b); }, [&] { idx->reset(); });
    QCOMPARE(report.method, Method::Directory);
    QCOMPARE(report.error, 0);
    QCOMPARE(report.skipped, uint64_t(0));
    // An unsupported mount request must discard partial native rows and
    // rebuild using an ordinary, non-elevated folder scan.
    bool reset = false;
    size_t fallbackRows = 0;
    std::mutex fallbackLock;
    const auto fallback = scan({path, true}, Method::Automatic, 3, stop, [&](const Batch& b) {
      std::lock_guard<std::mutex> lock(fallbackLock);
      fallbackRows += b.size();
    }, [&] { reset = true; });
    QVERIFY(reset);
    QCOMPARE(fallback.method, Method::Directory);
    QCOMPARE(fallbackRows, size_t(idx->counts().total()));
    auto count = idx->finish();
    QCOMPARE(count.folders, uint64_t(3));
    QCOMPARE(matches({idx}, "同名").size(), 2);
    QCOMPARE(matches({idx}, ".hidden").size(), 1);
    QCOMPARE(matches({idx}, "示例"), QStringList{folder.filePath("a/b/c/示例.PNG")});
    QVERIFY(folder.rename("a", "renamed"));
    QVERIFY(idx->refresh(path, stop));
    QVERIFY(!idx->refresh(path + "-other", stop));
    QCOMPARE(matches({idx}, "示例"), QStringList{folder.filePath("renamed/b/c/示例.PNG")});
    QVERIFY(QFile::remove(folder.filePath("renamed/b/c/示例.PNG")));
    QVERIFY(idx->refresh(path + "/renamed/b/c", stop));
    QVERIFY(matches({idx}, "示例").isEmpty());
    QVERIFY(!idx->refresh(path, stop));
    const auto all = search({idx}, Query(""), stop);
    QCOMPARE(all.count, size_t(idx->counts().total()));
    for (size_t i = 0; i < all.count; ++i) {
      QCOMPARE(all.position(all.key(i)), i);
      QVERIFY(!all.item(i).path.empty());
    }
    stop = true;
    bool called = false;
    scan({path, false}, Method::Directory, 4, stop, [&](const Batch&) { called = true; }, [] {});
    QVERIFY(!called);
  }

#ifdef Q_OS_WIN
  void ntfsHistoryPage() {
#ifdef __MINGW32__
    using RecordV2 = USN_RECORD;
#else
    using RecordV2 = USN_RECORD_V2;
#endif
    std::vector<unsigned char> buffer(sizeof(uint64_t));
    uint64_t cursor = 100, next = 730;
    std::memcpy(buffer.data(), &next, sizeof(next));
    auto record = [&](uint64_t parent, uint64_t id, DWORD reason, DWORD attributes) {
      RecordV2 item{};
      item.MajorVersion = 2;
      item.RecordLength = (sizeof(item) + 7) & ~7u;
      item.ParentFileReferenceNumber = parent;
      item.FileReferenceNumber = id;
      item.Reason = reason;
      item.FileAttributes = attributes;
      const auto offset = buffer.size();
      buffer.resize(offset + item.RecordLength);
      std::memcpy(buffer.data() + offset, &item, sizeof(item));
    };
    record(14, 20, USN_REASON_DATA_EXTEND, 0);
    record(100, 31, USN_REASON_RENAME_OLD_NAME, 0);
    record(200, 31, USN_REASON_RENAME_NEW_NAME, 0);
    record(200, 41, USN_REASON_FILE_DELETE, 0);
    record(200, 300, USN_REASON_FILE_CREATE, FILE_ATTRIBUTE_DIRECTORY);
    std::map<uint64_t, bool> dirs;
    QVERIFY(Win::decodeChanges(buffer.data(), buffer.size(), cursor, dirs));
    QCOMPARE(cursor, next);
    QCOMPARE(dirs.size(), size_t(3));
    QVERIFY(!dirs.at(100) && !dirs.at(200) && dirs.at(300));
    QVERIFY(!Win::decodeChanges(buffer.data(), buffer.size(), cursor, dirs));
    cursor = 100;
    QVERIFY(!Win::decodeChanges(buffer.data(), buffer.size() - 1, cursor, dirs));
    buffer[sizeof(next) + offsetof(RecordV2, MajorVersion)] = 3;
    QVERIFY(!Win::decodeChanges(buffer.data(), buffer.size(), cursor, dirs));
    QCOMPARE(cursor, uint64_t(100));
  }

  void ntfsPage() {
#ifdef __MINGW32__
    using RecordV2 = USN_RECORD;
#else
    using RecordV2 = USN_RECORD_V2;
#endif
    constexpr uint64_t root = 0x5000000000005ULL, folder = 0x1000000000060ULL;
    uint64_t cursor = 0, next = 400;
    std::vector<unsigned char> buffer(sizeof(next));
    std::memcpy(buffer.data(), &next, sizeof(next));
    auto add = [&](uint64_t id, uint64_t parent, DWORD flags, const std::wstring& name) {
      RecordV2 r{};
      r.MajorVersion = 2;
      r.FileReferenceNumber = id;
      r.ParentFileReferenceNumber = parent;
      r.FileAttributes = flags;
      r.FileNameOffset = offsetof(RecordV2, FileName);
      r.FileNameLength = WORD(name.size() * sizeof(wchar_t));
      r.RecordLength = (r.FileNameOffset + r.FileNameLength + 7) & ~7u;
      const size_t offset = buffer.size();
      buffer.resize(offset + r.RecordLength);
      std::memcpy(buffer.data() + offset, &r, r.FileNameOffset);
      std::memcpy(buffer.data() + offset + r.FileNameOffset, name.data(), r.FileNameLength);
    };
    add(root, root, FILE_ATTRIBUTE_DIRECTORY, L".");
    add(1, root, 0, L"$MFT");
    add(123, folder, 0, L"样片-2026.mp4");
    add(folder, root, FILE_ATTRIBUTE_DIRECTORY, L"Clips");
    add(300, root, FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT, L"junction");
    Batch records;
    QVERIFY(Win::decodePage(buffer.data(), buffer.size(), root, cursor, records));
    QCOMPARE(cursor, next);
    QCOMPARE(records.size(), size_t(3));
    QVERIFY(!records.back().descend);
    auto index = std::make_shared<Index>("C:/");
    index->append(records);
    QCOMPARE(index->finish().total(), uint64_t(3));
    QCOMPARE(matches({index}, "样片"), QStringList{"C:/Clips/样片-2026.mp4"});
    QVERIFY(!Win::decodePage(buffer.data(), buffer.size(), root, cursor, records));
    cursor = 0;
    QVERIFY(!Win::decodePage(buffer.data(), buffer.size() - 1, root, cursor, records));
    buffer[sizeof(next) + offsetof(RecordV2, MajorVersion)] = 3;
    QVERIFY(!Win::decodePage(buffer.data(), buffer.size(), root, cursor, records));
    QCOMPARE(cursor, uint64_t(0));
    QVERIFY(Win::extendedPath("C:/Video") == L"\\\\?\\C:\\Video");
    QVERIFY(Win::extendedPath("//host/share") == L"\\\\?\\UNC\\host\\share");
  }
#endif

  void journalCoverage() {
    ChangePoint before;
    before.identity = "volume:folder";
    before.journal[0] = 23;
    before.position = 200;
    auto after = before;
    after.position = 203;
    after.first = 200;
    QVERIFY(after.covers(before));
    after.first = 201;
    QVERIFY(!after.covers(before));
    after = before;
    --after.position;
    QVERIFY(!after.covers(before));
    after = before;
    ++after.journal[0];
    QVERIFY(!after.covers(before));
    after = before;
    after.identity = "replacement";
    QVERIFY(!after.covers(before));
    after = before;
    after.journal = {};
    QVERIFY(!after.covers(before));
  }

  void namedChangesOnly() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = canonical(temp.path()).toUtf8().toStdString();
    QVERIFY(QDir(temp.path()).mkpath("新增"));
    QVERIFY(touch(temp.filePath("新增/one.png")));
    QVERIFY(touch(temp.filePath("now.txt")));
    QVERIFY(touch(temp.filePath("unreported.txt")));
    Names targets{"now.txt", "removed.txt", "新增"};
    Batch changes;
    std::atomic_bool cancel{false};
    QVERIFY(lookupNames(root, targets, changes, cancel));
    QCOMPARE(changes.size(), size_t(2));
    auto table = std::make_shared<Index>(root);
    table->append({{0, 0, "removed.txt"}, {0, 0, "untouched.txt"}});
    table->finish();
    QVERIFY(table->refresh(root, cancel, false, nullptr, &targets));
    QCOMPARE(matches({table}, "now.txt").size(), 1);
    QCOMPARE(matches({table}, "one.png").size(), 1);
    QCOMPARE(matches({table}, "untouched.txt").size(), 1);
    QVERIFY(matches({table}, "removed.txt").isEmpty());
    QVERIFY(matches({table}, "unreported.txt").isEmpty());
    QVERIFY(!lookupNames(root, {".."}, changes, cancel));
    QVERIFY(table->refresh(root, cancel));
    QCOMPARE(matches({table}, "unreported.txt").size(), 1);
    QVERIFY(matches({table}, "untouched.txt").isEmpty());
  }

  void mappedIndexAndSidecar() {
    QTemporaryDir temp;
    const auto storage = temp.filePath("store");
    QVERIFY(QDir(temp.path()).mkpath("source/edits"));
    QVERIFY(QDir(temp.path()).mkpath("source/stable"));
    const auto folder = canonical(temp.filePath("source"));
    const Root root{folder.toUtf8().toStdString(), false};
    std::atomic_bool cancel{false};
    ChangePoint point;
    point.identity = "disk1";
    point.position = 123;
    point.journal[0] = 98;
    Cache cache(storage, root, Method::Directory, point);
    auto table = std::make_shared<Index>(root.path);
    table->append({{0, 1, "stable"}, {0, 2, "edits"}, {2, 3, "gone"}, {3, 0, "old.mp4"}});
    Batch rows;
    for (int i = 0; i < 16377; ++i) rows.push_back({1, 0, "track-" + std::to_string(i) + ".wav"});
    table->append(rows);
    table->finish();
    QVERIFY(cache.save(*table, point, Method::Directory, 7, cancel));
    const auto path = indexFile(storage);
    const auto delta = path + ".delta";
    const auto size = QFileInfo(path).size();
    QVERIFY(size > 16377 * 24);
    QCOMPARE(Cache::diskBytes(storage), size);
#ifdef Q_OS_MACOS
    QVERIFY(!(QFile::permissions(path) & (QFile::ReadGroup | QFile::ReadOther)));
    QVERIFY(!(QFile::permissions(storage) & (QFile::ExeGroup | QFile::ExeOther)));
#endif
    // One old view remains alive during the next private edits.
    auto old = std::make_shared<Index>(root.path);
    Cache other(storage, root, Method::Directory, point);
    QVERIFY(other.load(*old, cancel));
    QCOMPARE(other.saved().position, uint64_t(123));
    QCOMPARE(other.skipped(), uint64_t(7));
    QVERIFY(!Cache(storage, root, Method::Automatic, point).load(*old, cancel));
    auto wrong = point;
    wrong.identity = "disk2";
    QVERIFY(!Cache(storage, root, Method::Directory, wrong).load(*old, cancel));
    QVERIFY(!Cache(storage, {root.path + "/edits", false}, Method::Directory, point).load(*old, cancel));
    QVERIFY(QDir(folder).mkpath("edits/新增"));
    for (int i = 0; i < 5; ++i)
      QVERIFY(touch(folder + QString("/edits/新增/片段-%1.mov").arg(i)));
    QVERIFY(table->refresh(root.path + "/edits", cancel));
    QVERIFY(matches({table}, "old.mp4").isEmpty());
    QCOMPARE(matches({old}, "old.mp4").size(), 1);
    QCOMPARE(matches({table}, "片段").size(), 5);
    point.position = 138;
    QVERIFY(cache.checkpoint(*table, point, cancel, {root.path + "/retry"}));
    QCOMPARE(QFileInfo(path).size(), size);
    QVERIFY(QFileInfo(delta).size() > 0 && QFileInfo(delta).size() < 2048);
    QCOMPARE(Cache::diskBytes(storage), size + QFileInfo(delta).size());
    auto reloaded = std::make_shared<Index>(root.path);
    QVERIFY(other.load(*reloaded, cancel));
    QCOMPARE(other.saved().position, uint64_t(138));
    QCOMPARE(other.retry().size(), size_t(1));
    QCOMPARE(other.retry().front(), root.path + "/retry");
    QCOMPARE(matches({reloaded}, "片段").size(), 5);
    QCOMPARE(matches({reloaded}, "track-16376.wav").size(), 1);
    QCOMPARE(reloaded->counts().total(), table->counts().total());
    QVERIFY(matches({reloaded}, "old.mp4").isEmpty());

    // Cancellation must leave the last checkpoint usable.
    cancel = true;
    ++point.position;
    QVERIFY(!cache.checkpoint(*table, point, cancel));
    QVERIFY(!cache.save(*table, point, Method::Directory, 0, cancel));
    cancel = false;
    QVERIFY(other.load(*reloaded, cancel));
    QCOMPARE(other.saved().position, uint64_t(138));
    // Read and write the sidecar as an independent file, never truncate a map.
    QFile patch(delta);
    QVERIFY(patch.open(QIODevice::ReadWrite));
    QVERIFY(patch.seek(24));
    char byte;
    QVERIFY(patch.getChar(&byte) && patch.seek(24) && patch.putChar(byte ^ 1));
    patch.close();
    QVERIFY(!other.load(*reloaded, cancel));
    QCOMPARE(matches({reloaded}, "片段").size(), 5);
    QVERIFY(touch(QDir(storage).filePath("unrelated.txt")));
    table.reset();
    reloaded.reset();
    old.reset();
    QVERIFY(Cache::clear(storage));
    QCOMPARE(Cache::diskBytes(storage), qint64(0));
    QVERIFY(!QFileInfo::exists(path) && !QFileInfo::exists(delta));
    QVERIFY(QFileInfo::exists(QDir(storage).filePath("unrelated.txt")));
  }

  void interruptedIndexWrite() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto storage = temp.filePath("store");
    const Root root{canonical(temp.path()).toUtf8().toStdString(), false};
    const std::atomic_bool cancel{false};
    ChangePoint point;
    point.identity = "fixture";
    point.position = 10;
    point.journal[0] = 1;
    QString base;
    {
      Cache cache(storage, root, Method::Directory, point);
      Index index(root.path);
      index.append({{0, 0, "valid.txt"}});
      index.finish();
      QVERIFY(cache.save(index, point, Method::Directory, 0, cancel));
      base = indexFile(storage);
      ++point.position;
      QVERIFY(cache.checkpoint(index, point, cancel));
    }
    // Simulate a kill before QSaveFile::commit. A suffix alone does not
    // give us ownership of someone else's file.
    const auto delta = base + ".delta";
    const auto unfinished = base + ".AZxkTc";
    const auto partialDelta = delta + ".xkNrFj";
    const auto unrelated = base + ".backup";
    QVERIFY(touch(unrelated));
    const auto expected = QFileInfo(base).size() + QFileInfo(delta).size();
    QVERIFY(QFile::copy(base, unfinished));
    QVERIFY(QFile::resize(unfinished, 40));
    QVERIFY(QFile::copy(delta, partialDelta));
    QVERIFY(QFile::resize(partialDelta, 24));
    QCOMPARE(Cache::diskBytes(storage), expected + 64);
    {
      Cache cache(storage, root, Method::Directory, point);
      Index index(root.path);
      QVERIFY(cache.load(index, cancel));
      QCOMPARE(index.counts().total(), uint64_t(1));
      QCOMPARE(cache.saved().position, point.position);
    }
    QVERIFY(!QFileInfo::exists(unfinished));
    QVERIFY(!QFileInfo::exists(partialDelta));
    QVERIFY(QFileInfo::exists(unrelated));
    QCOMPARE(Cache::diskBytes(storage), expected);
    QVERIFY(QFile::copy(base, unfinished));
    QVERIFY(QFile::copy(delta, partialDelta));
    QVERIFY(Cache::clear(storage));
    QCOMPARE(Cache::diskBytes(storage), qint64(0));
    QVERIFY(!QFileInfo::exists(unfinished));
    QVERIFY(!QFileInfo::exists(partialDelta));
    QVERIFY(QFileInfo::exists(unrelated));
  }

  void checkpointCompactsWithoutRescan() {
    QTemporaryDir temp;
    QVERIFY(QDir(temp.path()).mkpath("source/keep"));
    const auto folder = canonical(temp.filePath("source"));
    const Root root{folder.toUtf8().toStdString(), false};
    ChangePoint point;
    point.identity = "local";
    Cache cache(temp.filePath("store"), root, Method::Directory, point);
    auto table = std::make_shared<Index>(root.path);
    table->append({{0, 1, "deleted"}, {0, 2, "keep"}, {2, 0, "unchanged.txt"}});
    Batch rows;
    for (int i = 0; i < 65536; ++i) rows.push_back({1, 0, "removed-" + std::to_string(i)});
    table->append(rows);
    table->finish();
    std::atomic_bool cancel{false};
    QVERIFY(cache.save(*table, point, Method::Directory, 0, cancel));
    const auto previous = search({table}, Query("unchanged"), cancel);
    QVERIFY(table->refresh(root.path, cancel));
    QVERIFY(cache.checkpoint(*table, point, cancel));
    QVERIFY(previous.item(0).path.empty());
    QCOMPARE(matches({table}, "unchanged").size(), 1);
    QVERIFY(cache.load(*table, cancel));
    QCOMPARE(table->counts().total(), uint64_t(2));
    QCOMPARE(matches({table}, "unchanged"), QStringList{folder + "/keep/unchanged.txt"});
    const auto file = indexFile(temp.filePath("store"));
    QVERIFY(!file.isEmpty() && QFileInfo(file).size() < 1024);
  }

  void offlineChanges() {
    QTemporaryDir temp;
    QVERIFY(QDir(temp.path()).mkpath("source/before/inner"));
    QVERIFY(QDir(temp.path()).mkpath("source/replaced"));
    const auto root = canonical(temp.filePath("source"));
    const auto storage = temp.filePath("store");
    QString base;
    QVERIFY(touch(root + "/before/inner/name-one.txt"));
    QVERIFY(touch(root + "/name-delete.txt"));
    QVERIFY(touch(root + "/replaced/name-old.txt"));
    {
      FileSearchEngine first(nullptr, storage);
      first.start(root);
      QTRY_VERIFY(!first.building());
      QVERIFY(first.scanned() && !first.restored() && !first.cacheFailed());
      QCOMPARE(first.indexed(), uint64_t(6));
      base = indexFile(storage);
      QVERIFY(QFileInfo::exists(base));
    }
    // All changes happen with no engine, no monitor and no file handles open.
    QVERIFY(QDir(root).rename("before", "after"));
    QVERIFY(QFile::rename(root + "/after/inner/name-one.txt", root + "/after/inner/name-two.txt"));
    QVERIFY(QFile::remove(root + "/name-delete.txt"));
    QVERIFY(QDir(root).rename("replaced", "../outside"));
    QVERIFY(QDir(root).mkdir("replaced"));
    QVERIFY(touch(root + "/replaced/name-new.txt"));
    QVERIFY(touch(root + "/name-added.txt"));
    QTest::qWait(350);
    for (int pass = 0; pass < 2; ++pass) {
      FileSearchEngine again(nullptr, storage);
      again.start(root);
      again.find("name-", Kind::All);
      QTRY_VERIFY(!again.building());
      QVERIFY(again.restored() && !again.scanned() && !again.cacheFailed());
      QTRY_COMPARE(again.result().count, size_t(3));
      QStringList paths;
      for (int i = 0; i < 3; ++i) paths << displayPath(again.result().item(i).path);
      QVERIFY(paths.contains(root + "/name-added.txt"));
      QVERIFY(paths.contains(root + "/replaced/name-new.txt"));
      QVERIFY(paths.contains(root + "/after/inner/name-two.txt"));
#ifdef Q_OS_MACOS
      if (changePoint({root.toUtf8().toStdString(), false}).available()) {
        QVERIFY(!again.verifiedTree());
        if (!pass) QVERIFY(again.replayedDirectories() > 0);
      }
#endif
      QVERIFY(QFileInfo(base + ".delta").size() > 0);
    }
    {
      FileSearchEngine engine(nullptr, storage);
      engine.start(root, false, FileSearchEngine::Mode::Rebuild);
      QTRY_VERIFY(!engine.building());
      QVERIFY(!engine.restored() && engine.scanned() && !engine.cacheFailed());
      QVERIFY(!QFileInfo::exists(base + ".delta"));
    }
    QSaveFile truncated(indexFile(storage));
    QVERIFY(truncated.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(truncated.write("broken"), qint64(6));
    QVERIFY(truncated.commit());
    FileSearchEngine engine(nullptr, storage);
    engine.start(root);
    QTRY_VERIFY(!engine.building());
    QVERIFY(engine.scanned() && !engine.restored() && !engine.cacheFailed());
    QCOMPARE(engine.indexed(), uint64_t(6));
    QVERIFY(engine.clearIndex());
    QVERIFY(indexFile(storage).isEmpty());
    engine.start(root, false, FileSearchEngine::Mode::MemoryOnly);
    QTRY_VERIFY(!engine.building());
    QCOMPARE(engine.indexed(), uint64_t(6));
    QVERIFY(indexFile(storage).isEmpty());
  }

  void historyGapAndUnavailableStorage() {
    QTemporaryDir temp;
    const auto storage = temp.filePath("store");
    QVERIFY(QDir(temp.path()).mkpath("source/child"));
    const auto folder = canonical(temp.filePath("source"));
    const Root root{folder.toUtf8().toStdString(), false};
    auto point = changePoint(root);
    QVERIFY(!point.identity.empty());
    point.journal[0] ^= 0x7f;
#ifdef Q_OS_MACOS
    const auto method = Method::Directory;
#else
    const auto method = Method::Automatic;
#endif
    std::atomic_bool cancel{false};
    {
      Cache cache(storage, root, method, point);
      Index index(root.path);
      index.append({{0, 1, "child"}, {1, 0, "gone.txt"}});
      index.finish();
      QVERIFY(cache.save(index, point, Method::Directory, 0, cancel));
    }
    QVERIFY(touch(folder + "/child/new.txt"));
    FileSearchEngine engine(nullptr, storage);
    engine.start(folder);
    engine.find("new.txt", Kind::All);
    QTRY_VERIFY(!engine.building());
    QVERIFY(engine.restored() && engine.verifiedTree() && !engine.scanned());
    QVERIFY(!engine.cacheFailed());
    QTRY_COMPARE(engine.result().count, size_t(1));
    QCOMPARE(displayPath(engine.result().item(0).path), folder + "/child/new.txt");
    QCOMPARE(engine.indexed(), uint64_t(2));
    engine.stop();
    const auto blocked = temp.filePath("ordinary-file");
    QVERIFY(touch(blocked));
    FileSearchEngine fallback(nullptr, blocked + "/store");
    fallback.start(folder);
    QTRY_VERIFY(!fallback.building());
    QVERIFY(fallback.cacheFailed());
    QCOMPARE(fallback.indexed(), uint64_t(2));
    QCOMPARE(QFileInfo(blocked).size(), qint64(0));
  }

  void rapidQueriesAndCancellation() {
    auto table = std::make_shared<Index>("/test");
    Batch batch;
    for (int i = 0; i < 40000; ++i) batch.push_back({0, 0, "clip-" + std::to_string(i) + ".mov"});
    table->append(batch);
    table->finish();
    std::atomic_bool stop{false};
    const auto all = search({table}, Query("clip"), stop);
    QCOMPARE(all.count, size_t(40000));
    QCOMPARE(displayPath(all.item(39999).path), QString("/test/clip-39999.mov"));
    const auto plain = search({table}, Query(""), stop);
    QCOMPARE(plain.count, all.count);
    QCOMPARE(plain.position(all.key(16385)), size_t(16385));
    QCOMPARE(plain.ranks.back().front().runs.size(), size_t(1));
    stop = true;
    QCOMPARE(search({table}, Query("clip"), stop).count, size_t(0));
    QTemporaryDir dir;
    FileSearchEngine engine(nullptr, profile_.filePath("rapid-index"));
    for (int i = 0; i < 5; ++i) {
      engine.start(dir.path());
      engine.find("q", Kind::All);
      engine.stop();
    }
    engine.start(dir.filePath("absent"));
    QCOMPARE(engine.failures(), 1);
    QVERIFY(touch(dir.filePath("second.txt")));
    engine.start(dir.path());
    engine.find("first", Kind::All);
    engine.find("second", Kind::All);
    QTRY_COMPARE(engine.result().count, size_t(1));
    QCOMPARE(displayPath(engine.result().item(0).path), canonical(dir.filePath("second.txt")));
    engine.stop();
    QVERIFY(!engine.isRunning());
    QCOMPARE(engine.result().count, size_t(0));
  }

  void checkLiveCheckpoint() {
    QTemporaryDir temp;
    const auto storage = temp.filePath("store");
    QVERIFY(QDir(temp.path()).mkdir("source"));
    const auto folder = canonical(temp.filePath("source"));
    const Root root{folder.toUtf8().toStdString(), false};
    FileSearchEngine engine(nullptr, storage);
    engine.start(folder);
    QTRY_VERIFY(!engine.building());
    const auto file = indexFile(storage);
    QVERIFY(!file.isEmpty());
    QVERIFY(touch(folder + "/during-session.txt"));
    QTRY_COMPARE_WITH_TIMEOUT(engine.indexed(), uint64_t(1), 8000);
    // Inspect the saved view directly so history replay cannot conceal a
    // missing live checkpoint.
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(file + ".delta").size() > 0, 15000);
#ifdef Q_OS_MACOS
    const auto method = Method::Directory;
#else
    const auto method = Method::Automatic;
#endif
    Cache cache(storage, root, method, changePoint(root));
    std::atomic_bool cancel{false};
    auto view = std::make_shared<Index>(root.path);
    QVERIFY(cache.load(*view, cancel));
    QCOMPARE(matches({view}, "during-session.txt"), QStringList{folder + "/during-session.txt"});
    view.reset();
    engine.find("during-session", Kind::All);
    QVERIFY(engine.clearIndex());
    QVERIFY(indexFile(storage).isEmpty());
  }

  void liveUpdates() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileSearchEngine engine(nullptr, profile_.filePath("live-index"));
    engine.start(dir.path());
    engine.find("live", Kind::All);
    QTRY_VERIFY(!engine.building());
    QVERIFY(engine.usedDirectory());
    QVERIFY(!engine.usedVolume());
    QVERIFY(!engine.stale());
    QVERIFY(touch(dir.filePath("live.txt")));
    QTRY_COMPARE_WITH_TIMEOUT(engine.result().count, size_t(1), 10000);
    QVERIFY(QFile::rename(dir.filePath("live.txt"), dir.filePath("renamed.txt")));
    QTRY_COMPARE_WITH_TIMEOUT(engine.result().count, size_t(0), 10000);
    QVERIFY(QDir(dir.path()).mkpath("nested/dir"));
    QVERIFY(touch(dir.filePath("nested/dir/live.txt")));
    QTRY_COMPARE_WITH_TIMEOUT(engine.result().count, size_t(1), 10000);
    QVERIFY(QFile::remove(dir.filePath("nested/dir/live.txt")));
    QTRY_COMPARE_WITH_TIMEOUT(engine.result().count, size_t(0), 10000);
    engine.setActive(false);
    const auto last = engine.indexed();
    QVERIFY(touch(dir.filePath("live-new.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(engine.indexed() > last, 10000);
    QCOMPARE(engine.result().count, size_t(0));
    engine.setActive(true);
    QTRY_COMPARE(engine.result().count, size_t(1));
  }

#ifdef Q_OS_MACOS
  void dataVolumeEvents() {
    QTemporaryDir dir;
    const auto path = canonical(dir.path());
    const auto physical = QString::fromUtf8(dataVolume) + path;
    if (!QFileInfo(physical).isDir() || displayPath(physical.toUtf8().toStdString()) != path)
      QSKIP("The temporary folder is not on the paired Data volume");
    std::atomic_bool seen{false};
    const auto root = physical.toUtf8().toStdString();
    auto stream = monitor({root, false}, [&](const std::string& path, Change kind) {
      if (path == root + "/test-firmlink.txt" && kind == Change::Entry) seen = true;
    });
    QVERIFY(stream);
    QVERIFY(touch(dir.filePath("test-firmlink.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(seen.load(), 10000);
  }
#endif

  void persistenceMenu() {
    QTemporaryDir temp;
    const auto storage = temp.filePath("index");
    QVERIFY(QDir(temp.path()).mkdir("source"));
    const auto folder = canonical(temp.filePath("source"));
    QVERIFY(touch(folder + "/example.txt"));
    {
      FileSearchDialog first(storage);
      first.setFolder(folder);
      QTRY_VERIFY(!indexFile(storage).isEmpty());
    }
    FileSearchDialog window(storage);
    window.present();
    auto* table = window.findChild<QTableView*>("fileResults");
    auto* scope = window.findChild<QPushButton*>("fileScope");
    QVERIFY(table && scope && scope->menu());
    QTRY_COMPARE(table->model()->rowCount(), 1);
    QCOMPARE(table->currentIndex().data(Qt::UserRole + 1).toString(), folder + "/example.txt");
    auto* menu = scope->menu();
    QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow"));
    auto* save = menu->findChild<QAction*>("saveFileIndex");
    auto* clear = menu->findChild<QAction*>("clearFileIndex");
    QVERIFY(save && clear && save->isChecked());
    save->trigger();
    QTRY_COMPARE(table->model()->rowCount(), 1);
    QVERIFY(indexFile(storage).isEmpty());
    QVERIFY(!QSettings().value("fileSearch/persist").toBool());
    QVERIFY(!QSettings().contains("fileSearch/folder"));
    save->trigger();
    QTRY_VERIFY(!indexFile(storage).isEmpty());
    QTRY_COMPARE(table->model()->rowCount(), 1);
    clear->trigger();
    QTRY_VERIFY(!window.isVisible());
    QVERIFY(indexFile(storage).isEmpty());
    QVERIFY(!QSettings().contains("fileSearch/folder"));
  }

  void resultColumns() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = canonical(temp.path());
    for (const auto& file : {"clip2.mp4", "clip10.mov", "report.txt", "cover.png"})
      QVERIFY(touch(temp.filePath(file)));
    const int location = int(Column::Location), size = int(Column::Size);
    const int modified = int(Column::Modified), extension = int(Column::Extension);
    const auto storage = profile_.filePath("column-index");
    int width = 0;
    {
      FileSearchDialog window(storage);
      window.setFolder(root);
      window.resize(980, 550);
      window.present();
      auto* table = window.findChild<QTableView*>("fileResults");
      QVERIFY(table);
      auto* model = table->model();
      auto* header = table->horizontalHeader();
      QTRY_COMPARE(model->rowCount(), 4);
      QCOMPARE(table->selectionBehavior(), QAbstractItemView::SelectRows);
      QVERIFY(table->isSortingEnabled());
      QCOMPARE(header->sortIndicatorSection(), -1);
      QCOMPARE(model->columnCount(), int(Column::Count));
      for (int i = 0; i < model->columnCount(); ++i)
        QCOMPARE(header->sectionResizeMode(i), QHeaderView::Interactive);
      QVERIFY(table->isColumnHidden(extension));
      QVERIFY(!table->isColumnHidden(size) && !table->isColumnHidden(modified));
      QTRY_VERIFY(model->index(0, modified).data().toString().contains(':'));
      QTRY_VERIFY(model->index(0, size).data().toString().contains('0'));

      auto* viewport = table->viewport();
      const auto checkRow = [table, viewport](int row) {
        QApplication::processEvents();
        QCOMPARE(table->currentIndex().row(), row);
        QVERIFY(table->selectionModel()->isRowSelected(row));
        QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
        // The name delegate, Qt cells and unused area must all paint the
        // exact same selection, including after focus returns to the query.
        const auto image = viewport->grab().toImage();
        const auto scale = image.devicePixelRatio();
        const int y = qRound((table->rowViewportPosition(row) + 3) * scale);
        for (int x = 2; x < viewport->width() - 1; x += 3)
          QCOMPARE(image.pixelColor(qRound(x * scale), y), QColor("#2b3c68"));
      };
      checkRow(0);
      QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, table->visualRect(model->index(2, size)).center());
      checkRow(2);
      auto* input = window.findChild<QLineEdit*>("fileQuery");
      input->setFocus();
      QTest::keyClick(input, Qt::Key_Up);
      checkRow(1);

      const int old = table->columnWidth(0);
      dragDivider(table, Column::Name, -65);
      width = table->columnWidth(0);
      QVERIFY(qAbs(width - old + 65) <= 2);
      const int previous = table->columnWidth(modified);
      const int left = header->sectionViewportPosition(modified);
      dragDivider(table, Column::Modified, -20);
      QVERIFY(qAbs(table->columnWidth(modified) - previous + 20) <= 2);
      QCOMPARE(header->sectionViewportPosition(modified), left);
      QCOMPARE(header->sortIndicatorSection(), -1);
      auto* menu = columnMenu(table, location);
      QVERIFY(menu && menu->objectName() == "columnMenu");
      const auto* name = menu->findChild<QAction*>("name");
      auto* show = menu->findChild<QAction*>("extension");
      QVERIFY(name && name->isChecked() && !name->isEnabled());
      QVERIFY(show && show->isEnabled() && !show->isChecked());
      show->trigger();
      menu->close();
      QVERIFY(!table->isColumnHidden(extension));
      QCOMPARE(table->columnWidth(0), width);
      checkRow(1);
      menu = columnMenu(table, 0);
      QVERIFY(menu);
      auto* hide = menu->findChild<QAction*>("location");
      QVERIFY(hide && hide->isChecked());
      hide->trigger();
      menu->close();
      QVERIFY(table->isColumnHidden(location));
      QVERIFY(header->length() < viewport->width() - 16);
      const QPoint end(viewport->width() - 8, table->rowViewportPosition(3) + 15);
      QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, end);
      checkRow(3);
      const auto selected = table->currentIndex().data(Qt::UserRole + 1);
      clickHeader(table, Column::Name);
      QTRY_COMPARE(model->index(0, 0).data().toString(), QString("clip2.mp4"));
      QTRY_COMPARE(model->index(1, 0).data().toString(), QString("clip10.mov"));
      QCOMPARE(table->currentIndex().data(Qt::UserRole + 1), selected);
      QCOMPARE(header->sortIndicatorOrder(), Qt::AscendingOrder);
      clickHeader(table, Column::Name);
      QTRY_COMPARE(model->index(0, 0).data().toString(), QString("report.txt"));
      QCOMPARE(header->sortIndicatorOrder(), Qt::DescendingOrder);
      QCOMPARE(table->currentIndex().data(Qt::UserRole + 1), selected);
      checkRow(table->currentIndex().row());
      QTRY_VERIFY(model->index(0, modified).data().toString().contains(':'));
      menu = columnMenu(table, 0);
      QVERIFY(menu);
      QSignalSpy restored(model, &QAbstractItemModel::modelReset);
      menu->actions().at(menu->actions().size() - 2)->trigger();
      menu->close();
      QTRY_VERIFY(!restored.isEmpty());
      QCOMPARE(header->sortIndicatorSection(), -1);
      QCOMPARE(table->currentIndex().data(Qt::UserRole + 1), selected);
      QCOMPARE(table->columnWidth(0), width);
      input->setText("absent");
      QTRY_COMPARE(model->rowCount(), 0);
      QVERIFY(header->isVisible());
    }
    FileSearchDialog reopened(storage);
    reopened.setFolder(root);
    reopened.present();
    auto* table = reopened.findChild<QTableView*>("fileResults");
    QTRY_COMPARE(table->model()->rowCount(), 4);
    QCOMPARE(table->columnWidth(0), width);
    QVERIFY(!table->isColumnHidden(extension) && table->isColumnHidden(location));
    auto* menu = columnMenu(table, 0);
    QVERIFY(menu);
    menu->actions().last()->trigger();
    menu->close();
    QVERIFY(table->isColumnHidden(extension) && !table->isColumnHidden(location));
    QCOMPARE(table->horizontalHeader()->length(), table->viewport()->width());
    // Fit one column through a real menu activation. It must leave space
    // for the custom name icon as well as the full file name.
    const int original = table->columnWidth(0);
    menu = columnMenu(table, 0);
    QVERIFY(menu);
    auto* fit = menu->actions().first();
    QSignalSpy activated(fit, &QAction::triggered);
    const auto point = menu->actionGeometry(fit).center();
    // QMenu ignores clicks until the pointer has moved after popup. Keep the
    // motion local to the widget so this test never moves the system cursor.
    for (int x = 10; x >= 0; --x) {
      const auto pos = point - QPoint(x, 0);
      QMouseEvent move(QEvent::MouseMove, pos, menu->mapToGlobal(pos), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(menu, &move);
    }
    QCOMPARE(menu->activeAction(), fit);
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(activated.count(), 1);
    QVERIFY(table->columnWidth(0) < original);
    QVERIFY(table->columnWidth(0) >= table->fontMetrics().horizontalAdvance("clip10.mov") + 54);
    const int fitted = table->columnWidth(0);
    table->setColumnWidth(0, original);
    table->setColumnWidth(size, 222);
    menu = columnMenu(table, 0);
    QVERIFY(menu);
    menu->actions().at(1)->trigger();
    menu->close();
    QCOMPARE(table->columnWidth(0), fitted);
    QVERIFY(table->columnWidth(size) < 222);
    QVERIFY(table->isColumnHidden(extension));
    table->setColumnWidth(0, original);
    auto* header = table->horizontalHeader();
    QTest::mouseDClick(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                       {original - 1, header->height() / 2});
    QCOMPARE(table->columnWidth(0), fitted);
    QCOMPARE(header->sortIndicatorSection(), -1);
    table->setColumnWidth(0, original);
    auto* input = reopened.findChild<QLineEdit*>("fileQuery");
    // The offscreen platform has no window manager to return focus after the menu closes.
    reopened.activateWindow();
    input->setFocus();
    QTRY_VERIFY(input->hasFocus());
    QTest::keyClick(input, Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier);
    QCOMPARE(table->columnWidth(0), fitted);
    QVERIFY(input->text().isEmpty());
  }

  void horizontalSorting() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QVERIFY(touch(temp.filePath("two.mp4")));
    QVERIFY(touch(temp.filePath("one.pdf")));
    FileSearchDialog window(profile_.filePath("wide-index"));
    window.resize(710, 402);
    window.setFolder(temp.path());
    window.present();
    auto* table = window.findChild<QTableView*>("fileResults");
    auto* model = table->model();
    auto* header = table->horizontalHeader();
    auto* bar = table->horizontalScrollBar();
    QTRY_COMPARE(model->rowCount(), 2);
    for (const auto id : {"extension", "type", "created", "accessed", "attributes"}) {
      auto* menu = columnMenu(table, 0);
      QVERIFY(menu);
      auto* action = menu->findChild<QAction*>(id);
      QVERIFY(action && !action->isChecked());
      action->trigger();
      menu->close();
    }
    QTRY_VERIFY(bar->maximum() > 0);
    for (int col = 0; col < model->columnCount(); ++col) {
      bar->setValue(header->sectionPosition(col));
      const int offset = bar->value();
      QVERIFY(header->sectionViewportPosition(col) >= 0);
      for (auto direction : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        QSignalSpy published(model, &QAbstractItemModel::modelReset);
        clickHeader(table, Column(col));
        QTRY_VERIFY(!published.isEmpty());
        QCOMPARE(bar->value(), offset);
        QCOMPARE(header->sortIndicatorSection(), col);
        QCOMPARE(header->sortIndicatorOrder(), direction);
        QVERIFY(table->selectionModel()->isRowSelected(table->currentIndex().row()));
      }
    }
    const int offset = bar->value();
    QCOMPARE(offset, bar->maximum());
    auto* input = window.findChild<QLineEdit*>("fileQuery");
    input->setFocus();
    const int row = table->currentIndex().row();
    QTest::keyClick(input, row == 0 ? Qt::Key_Down : Qt::Key_Up);
    QCOMPARE(table->currentIndex().row(), 1 - row);
    QCOMPARE(bar->value(), offset);
    const auto cell = model->index(1 - row, int(Column::Attributes));
    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, table->visualRect(cell).center());
    QCOMPARE(table->currentIndex(), cell);
    const auto selected = cell.data(Qt::UserRole + 1);
    auto* menu = columnMenu(table, int(Column::Attributes));
    QVERIFY(menu);
    auto* action = menu->findChild<QAction*>("attributes");
    QVERIFY(action);
    action->trigger();
    menu->close();
    QVERIFY(table->isColumnHidden(int(Column::Attributes)));
    QVERIFY(!table->isColumnHidden(table->currentIndex().column()));
    QCOMPARE(table->currentIndex().data(Qt::UserRole + 1), selected);
    QCOMPARE(header->sortIndicatorSection(), -1);
    QTRY_COMPARE(bar->value(), bar->maximum());
  }

  void sortedPagesAndLiveUpdates() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    for (int i = 1; i <= 530; ++i)
      QVERIFY(touch(temp.filePath(QString("image%1.png").arg(i))));
    FileSearchDialog window(profile_.filePath("pages-index"));
    window.resize(window.minimumSize());
    window.setFolder(temp.path());
    window.present();
    auto* table = window.findChild<QTableView*>("fileResults");
    auto* input = window.findChild<QLineEdit*>("fileQuery");
    auto* model = table->model();
    const auto at = [model](int row) { return model->index(row, 0).data().toString(); };
    QTRY_COMPARE(model->rowCount(), 512);
    QVERIFY(model->canFetchMore({}));
    QTRY_VERIFY(table->verticalScrollBar()->isVisible());
    QVERIFY(table->columnWidth(0) > window.width() / 3);
    QVERIFY(table->columnWidth(1) > window.width() / 3);
    QCOMPARE(table->horizontalScrollBar()->maximum(), 0);
    clickHeader(table, Column::Name);
    clickHeader(table, Column::Name);
    QTRY_COMPARE(at(0), QString("image530.png"));
    QCOMPARE(table->currentIndex().row(), 0);
    QCOMPARE(table->verticalScrollBar()->value(), 0);
    QCOMPARE(at(511), QString("image19.png"));
    model->fetchMore({});
    QCOMPARE(at(529), QString("image1.png"));
    // Explicitly choosing that same first row changes the expected behavior:
    // follow it across the page boundary, even if the query regains focus.
    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                      table->visualRect(model->index(0, 0)).center());
    clickHeader(table, Column::Name);
    input->setFocus();
    QTRY_COMPARE(at(0), QString("image1.png"));
    QCOMPARE(table->currentIndex().row(), 529);
    QVERIFY(table->viewport()->rect().intersects(table->visualRect(model->index(529, 0))));
    clickHeader(table, Column::Name);
    QTRY_COMPARE(at(0), QString("image530.png"));
    QCOMPARE(table->currentIndex().row(), 0);
    QCOMPARE(table->verticalScrollBar()->value(), 0);
    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                      table->visualRect(model->index(2, int(Column::Location))).center());
    const auto selection = table->currentIndex().data(Qt::UserRole + 1);
    QVERIFY(touch(temp.filePath("image900.png")));
    QTRY_COMPARE_WITH_TIMEOUT(at(0), QString("image900.png"), 8000);
    QCOMPARE(table->currentIndex().row(), 3);
    QCOMPARE(table->currentIndex().data(Qt::UserRole + 1), selection);
    clickHeader(table, Column::Size);
    clickHeader(table, Column::Modified);
    clickHeader(table, Column::Name);
    input->setText("image52");
    QTRY_COMPARE(model->rowCount(), 11);
    QCOMPARE(at(0), QString("image52.png"));
    QCOMPARE(at(10), QString("image529.png"));
    QVERIFY(table->selectionModel()->isRowSelected(0));
  }

  void virtualResultsFollowSelection() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    constexpr int count = 1600;
    for (int i = 1; i <= count; ++i)
      QVERIFY(touch(temp.filePath(QString("tile%1.png").arg(i))));
    QFile sample(temp.filePath("tile850.png"));
    QVERIFY(sample.open(QIODevice::WriteOnly));
    QCOMPARE(sample.write("1234567"), qint64(7));
    sample.close();
    FileSearchDialog window(profile_.filePath("window-index"));
    window.setFolder(temp.path());
    window.present();
    auto* table = window.findChild<QTableView*>("fileResults");
    auto* bar = window.findChild<QScrollBar*>("fileScroll");
    auto* input = window.findChild<QLineEdit*>("fileQuery");
    auto* model = table->model();
    QVERIFY(bar);
    QTRY_VERIFY(bar->isVisible());
    QTRY_COMPARE(bar->maximum() + bar->pageStep(), count);
    QCOMPARE(model->rowCount(), 512);
    QVERIFY(!model->canFetchMore({}));
    const auto current = [table] { return table->currentIndex().data().toString(); };
    const auto top = [table] { return table->indexAt({3, 1}).data().toString(); };
    clickHeader(table, Column::Name);
    QTRY_COMPARE(top(), QString("tile1.png"));
    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                      table->visualRect(model->index(0, 0)).center());
    const auto path = table->currentIndex().data(Qt::UserRole + 1);
    clickHeader(table, Column::Name);
    QTRY_COMPARE(bar->value(), bar->maximum());
    QCOMPARE(model->rowCount(), 512);
    QCOMPARE(table->currentIndex().data(Qt::UserRole + 1), path);
    QVERIFY(table->viewport()->rect().intersects(table->visualRect(table->currentIndex())));
#if QT_CONFIG(accessibility)
    if (auto* accessible = QAccessible::queryAccessibleInterface(table))
      QVERIFY(accessible->childCount() <= 513 * (model->columnCount() + 1));
#endif
    bar->setValue(750);
    QCOMPARE(top(), QString("tile850.png"));
    const auto first = table->indexAt({3, 1});
    const auto size = model->index(first.row(), int(Column::Size));
    QTRY_VERIFY(size.data().toString().startsWith('7'));
    const std::unique_ptr<QMimeData> drag(model->mimeData({first}));
    QCOMPARE(drag->urls().size(), 1);
    QCOMPARE(drag->urls().first().toLocalFile(), canonical(sample.fileName()));
    QWheelEvent wheel(QPointF(10, 10), table->viewport()->mapToGlobal(QPoint(10, 10)), {},
                      QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(table->viewport(), &wheel);
    QVERIFY(bar->value() > 750);
    QCOMPARE(top(), QString("tile%1.png").arg(count - bar->value()));
    bar->setValue(750);
    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, {10, 10});
    QCOMPARE(current(), QString("tile850.png"));
    QCOMPARE(QFileInfo(table->currentIndex().data(Qt::UserRole + 1).toString()).fileName(), current());
    QTest::keyClick(input, Qt::Key_Down);
    QCOMPARE(current(), QString("tile849.png"));
    QTest::keyClick(table, Qt::Key_Home);
    QCOMPARE(current(), QString("tile1600.png"));
    QCOMPARE(bar->value(), 0);
    QTest::keyClick(table, Qt::Key_End);
    QCOMPARE(current(), QString("tile1.png"));
    QCOMPARE(bar->value(), bar->maximum());
    QTest::keyClick(table, Qt::Key_PageUp);
    QCOMPARE(current(), QString("tile%1.png").arg(1 + bar->pageStep()));
    clickHeader(table, Column::Name);
    QTRY_COMPARE(bar->value(), bar->pageStep());
    QCOMPARE(current(), QString("tile%1.png").arg(1 + bar->pageStep()));
    const auto selected = current();
    QVERIFY(touch(temp.filePath("tile0.png")));
    QTRY_COMPARE_WITH_TIMEOUT(bar->maximum() + bar->pageStep(), count + 1, 8000);
    QCOMPARE(current(), selected);
    QCOMPARE(top(), selected);
    QCOMPARE(model->rowCount(), 512);
    input->setText("tile1599");
    QTRY_COMPARE(model->rowCount(), 1);
    QVERIFY(!bar->isVisible());
    QCOMPARE(current(), QString("tile1599.png"));
  }

  void dialog() {
    QTemporaryDir temp;
    const QString root = canonical(temp.path());
    QVERIFY(QDir(root).mkdir("工作区"));
    QVERIFY(touch(temp.filePath("工作区/Project 2026.mp4")));
    QVERIFY(touch(temp.filePath("Project 2026.pdf")));
    QVERIFY(touch(temp.filePath("Project.jpg")));
    QVERIFY(touch(temp.filePath("Second.mp4")));
    FileSearchDialog window(profile_.filePath("dialog-index"));
    window.setFolder(root);
    window.present();
    auto* table = window.findChild<QTableView*>("fileResults");
    auto* input = window.findChild<QLineEdit*>("fileQuery");
    auto* open = window.findChild<QPushButton*>("fileOpen");
    QVERIFY(table && input && open);
    auto* model = table->model();
    QTRY_COMPARE(model->rowCount(), 5);
    QVERIFY(table->columnWidth(0) > window.width() / 3);
    QVERIFY(table->columnWidth(1) > window.width() / 3);
    input->setText("project");
    QVERIFY(!open->isEnabled());
    QTRY_COMPARE(model->rowCount(), 3);
    QVERIFY(open->isEnabled());
    QTest::keyClick(input, Qt::Key_Down);
    QCOMPARE(table->currentIndex().row(), 1);
    QTest::keyClick(input, Qt::Key_Up);
    QCOMPARE(table->currentIndex().row(), 0);
    input->setText("not-found-for-test");
    QTRY_COMPARE(model->rowCount(), 0);
    QVERIFY(!open->isEnabled());
    input->setText("project");
    window.findChildren<QPushButton*>("fileFilter").at(2)->click();
    QTRY_COMPARE(model->rowCount(), 1);
    const auto path = root + "/工作区/Project 2026.mp4";
    QCOMPARE(table->currentIndex().data(Qt::UserRole + 1).toString(), path);
    const std::unique_ptr<QMimeData> mime(model->mimeData({model->index(0, 0)}));
    QCOMPARE(mime->urls().front().toLocalFile(), path);
    if (QGuiApplication::platformName() == "offscreen") {
      window.findChild<QPushButton*>("fileCopy")->click();
      QCOMPARE(QApplication::clipboard()->text(), QDir::toNativeSeparators(path));
    }
    QSignalSpy opened(&window, &FileSearchDialog::openMedia);
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.takeFirst().front().toString(), path);
    QVERIFY(!window.isVisible());
    // Flush the hide before reusing this top-level window. The offscreen
    // platform has no window manager to transfer focus for us.
    QApplication::processEvents();
    window.present();
    if (QGuiApplication::platformName() == "offscreen") {
      QApplication::processEvents();
      QT_WARNING_PUSH
      QT_WARNING_DISABLE_DEPRECATED
      QApplication::setActiveWindow(&window);
      QT_WARNING_POP
    }
    QTRY_VERIFY(input->hasFocus());
    input->setText("Second.mp4");
    QTest::keyClick(input, Qt::Key_Return);
    QTRY_COMPARE(opened.count(), 1);
    QCOMPARE(opened.takeFirst().front().toString(), root + "/Second.mp4");
    window.present();
    QTest::keyClick(input, Qt::Key_Escape);
    QVERIFY(!window.isVisible());
  }
};
QTEST_MAIN(FileSearchTests)
#include "FileSearchTests.moc"
