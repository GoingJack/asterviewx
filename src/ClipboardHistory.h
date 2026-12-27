#pragma once

#include "ClipboardOptions.h"

#include <QDateTime>
#include <QImage>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVector>

class QThread;

struct ClipboardEntry {
  enum class Kind { Text, Image, Files };
  QString id;
  QDateTime copied;
  bool pinned = false;
  QString text;
  QStringList files;
  QImage image;

  Kind kind() const {
    if (!image.isNull()) return Kind::Image;
    return files.isEmpty() ? Kind::Text : Kind::Files;
  }
  bool isLink() const;
  bool matches(const QString& query) const;
  int characters() const;
};

// One recorder per player, independent of the history window and media previews.
class ClipboardHistory final : public QObject {
  Q_OBJECT
 public:
  explicit ClipboardHistory(const QString& directory, QObject* parent = nullptr);
  ~ClipboardHistory() override;
  void configure(const ClipboardOptions& options);
  const ClipboardOptions& options() const { return options_; }
  const QVector<ClipboardEntry>& entries() const { return entries_; }
  const ClipboardEntry* find(const QString& id) const;
  bool paused() const { return paused_; }
  void setPaused(bool paused);
  void setPinned(const QString& id, bool pinned);
  void remove(const QString& id);
  void clearUnpinned();
  void expire();
  bool copy(const QString& id);
  bool ownsCopy() const;
  QString warning() const { return warning_; }

 signals:
  void changed();
  void warningChanged();

 private:
  void watch();
  void capture();
  void commit();
  void write();
  void finishWrite();
  void warn(const QString& message);

  const QString directory_;
  ClipboardOptions options_;
  QVector<ClipboardEntry> entries_;
  bool paused_ = false;
  QByteArray copyToken_;
  QTimer expiry_, saveTimer_, poll_;
  QMetaObject::Connection listener_;
  QThread* writer_ = nullptr;
  bool saved_ = true;
  QString warning_;
};
