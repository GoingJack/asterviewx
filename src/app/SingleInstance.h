#pragma once

#include <QLocalServer>
#include <QLockFile>
#include <QStringList>

// Only the process owning the session lock may create a player, tray or
// global shortcuts. Preview windows live inside that same process.
class SingleInstance final : public QObject {
  Q_OBJECT

 public:
  enum class Result { Primary, Forwarded, Failed };
  SingleInstance();
  explicit SingleInstance(const QString& profile);
  Result start(const QStringList& files);

 signals:
  void launchRequested(const QStringList& files);

 private:
  void acceptConnections();

  const QString name_;
  QLockFile lock_;
  QLocalServer server_;  // Close the endpoint before releasing the lock.
};
