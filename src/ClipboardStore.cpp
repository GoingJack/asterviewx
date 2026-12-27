#include "ClipboardStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>

namespace {
constexpr qint64 MiB = 1024 * 1024;
constexpr auto indexName = "history.json";

bool validId(const QString& id) {
  const QUuid uuid(id);
  return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}

bool writeFile(const QString& path, const char* data, qint64 size) {
  QSaveFile file(path);
  return file.open(QIODevice::WriteOnly) &&
#ifndef Q_OS_WIN
         file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
#endif
         file.write(data, size) == size && file.commit();
}

bool readItem(const QDir& dir, const QJsonObject& row, ClipboardEntry& entry, qint64& imageBudget,
              int& textBudget) {
  QFile file(dir.filePath(entry.id + ".clip"));
  if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly)) return false;
  const auto kind = row.value("kind").toString();
  if (kind == "image") {
    const int width = row.value("w").toInt(), height = row.value("h").toInt();
    const double scale = row.value("scale").toDouble(1);
    if (width <= 0 || height <= 0 || width > 131072 || height > 131072 || scale <= 0 || scale > 32)
      return false;
    const qint64 bytes = qint64(width) * height * 4;
    if (bytes > imageBudget || file.size() != bytes) return false;
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull() || file.read(reinterpret_cast<char*>(image.bits()), bytes) != bytes)
      return false;
    image.setDevicePixelRatio(scale);
    entry.image = image;
    imageBudget -= bytes;
    return true;
  }

  if (file.size() <= 0 || file.size() > 7 * MiB) return false;
  const auto data = file.read(7 * MiB);
  if (data.size() != file.size()) return false;
  if (kind == "text") {
    entry.text = QString::fromUtf8(data);
    if (entry.text.trimmed().isEmpty()) return false;
  } else if (kind == "files") {
    const auto paths = QJsonDocument::fromJson(data).array();
    if (paths.isEmpty() || paths.size() > ClipboardStore::maxFiles) return false;
    for (const auto& value : paths) {
      const auto path = value.toString();
      if (path.isEmpty() || !QDir::isAbsolutePath(path)) return false;
      entry.files << path;
    }
  } else {
    return false;
  }
  const int count = entry.characters();
  if (count > ClipboardStore::maxCharacters || count > textBudget) return false;
  textBudget -= count;
  return true;
}
}  // namespace

void ClipboardStore::trim(QVector<ClipboardEntry>& entries, const ClipboardOptions& options) {
  const auto cutoff = QDateTime::currentDateTimeUtc().addDays(-options.days);
  int remaining = options.limit;
  qint64 images = options.imageMiB * MiB;
  int characters = maxTotalCharacters;
  const auto reserve = [&](const ClipboardEntry& e) {
    --remaining;
    images -= e.image.sizeInBytes();
    characters -= e.characters();
  };
  for (const auto& e : qAsConst(entries))
    if (e.pinned) reserve(e);
  entries.erase(std::remove_if(entries.begin(), entries.end(),
                               [&](const ClipboardEntry& e) {
                                 if (e.pinned) return false;
                                 if (remaining <= 0 || (options.persistent && e.copied < cutoff) ||
                                     (!e.image.isNull() && e.image.sizeInBytes() > images) ||
                                     (e.characters() && e.characters() > characters))
                                   return true;
                                 reserve(e);
                                 return false;
                               }),
                entries.end());
}

bool ClipboardStore::load(const QString& directory, const ClipboardOptions& options,
                          QVector<ClipboardEntry>& entries) {
  if (directory.isEmpty()) return false;
  const QDir dir(directory);
  QFile index(dir.filePath(indexName));
  if (!index.exists()) return true;
  if (QFileInfo(directory).isSymLink() || QFileInfo(index).isSymLink() ||
      !index.open(QIODevice::ReadOnly) || index.size() > MiB)
    return false;
  const auto manifest = QJsonDocument::fromJson(index.read(MiB)).object();
  const auto items = manifest.value("items").toArray();
  if (manifest.value("version").toInt() != 1 || !manifest.value("items").isArray() ||
      items.size() > 500)
    return false;

  // Never use an untrusted length from disk to allocate an unbounded image.
  // Previously pinned images survive a subsequent reduction of the cache limit.
  qint64 images = 512 * MiB;
  int characters = maxTotalCharacters;
  bool complete = true;
  QSet<QString> seen;
  const auto cutoff = QDateTime::currentDateTimeUtc().addDays(-options.days);
  for (const auto& value : items) {
    const auto row = value.toObject();
    ClipboardEntry e;
    e.id = row.value("id").toString();
    e.copied = QDateTime::fromString(row.value("utc").toString(), Qt::ISODateWithMs);
    e.pinned = row.value("pin").toBool();
    if (!validId(e.id) || seen.contains(e.id) || !e.copied.isValid()) {
      complete = false;
      continue;
    }
    if (!e.pinned && e.copied < cutoff) continue;
    seen.insert(e.id);
    if (readItem(dir, row, e, images, characters))
      entries.append(e);
    else
      complete = false;
  }
  trim(entries, options);
  return complete;
}

bool ClipboardStore::save(const QString& directory, const QVector<ClipboardEntry>& entries) {
  if (directory.isEmpty() || QFileInfo(directory).isSymLink()) return false;
  const QDir dir(directory);
  if (!dir.exists()) {
    if (entries.isEmpty()) return true;
    if (!QDir().mkpath(directory)) return false;
#ifndef Q_OS_WIN
    if (!QFile::setPermissions(directory, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
      return false;
#endif
  }

  // Payloads are immutable. Moving an entry or pinning a UHD screenshot only
  // rewrites the small manifest. Retire old files after the atomic commit.
  QSet<QString> keep;
  QJsonArray items;
  for (const auto& e : entries) {
    const auto name = e.id + ".clip";
    const auto path = dir.filePath(name);
    const QFileInfo existing(path);
    if (!validId(e.id) || existing.isSymLink()) return false;
    keep.insert(name);
    QJsonObject row{
        {"id", e.id}, {"utc", e.copied.toUTC().toString(Qt::ISODateWithMs)}, {"pin", e.pinned}};
    if (!e.image.isNull()) {
      row.insert("kind", "image");
      row.insert("w", e.image.width());
      row.insert("h", e.image.height());
      row.insert("scale", e.image.devicePixelRatio());
      if (!existing.isFile() && !writeFile(path, reinterpret_cast<const char*>(e.image.constBits()),
                                           e.image.sizeInBytes()))
        return false;
    } else {
      row.insert("kind", e.files.isEmpty() ? "text" : "files");
      if (!existing.isFile()) {
        const auto bytes =
            e.files.isEmpty()
                ? e.text.toUtf8()
                : QJsonDocument(QJsonArray::fromStringList(e.files)).toJson(QJsonDocument::Compact);
        if (!writeFile(path, bytes.constData(), bytes.size())) return false;
      }
    }
    items.append(row);
  }
  const auto index = dir.filePath(indexName);
  bool ok = true;
  if (entries.isEmpty()) {
    if (QFileInfo::exists(index)) ok = QFile::remove(index);
  } else {
    const QJsonObject manifest{{"version", 1}, {"items", items}};
    const auto data = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    if (!writeFile(index, data.constData(), data.size())) return false;
  }
  for (const auto& name : dir.entryList({"*.clip"}, QDir::Files | QDir::NoSymLinks)) {
    if (!keep.contains(name) && validId(name.chopped(5)) && !QFile::remove(dir.filePath(name)))
      ok = false;
  }
  return ok;
}
