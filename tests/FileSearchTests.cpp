#include "AppStartup.h"
#include "filesearch/FileSearchDialog.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>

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
