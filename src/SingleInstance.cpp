#include "SingleInstance.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
constexpr int kTimeoutMs = 6000;
constexpr int kRequestLimit = 1024 * 1024;

QString instanceName(const QString& profile) {
  // Use the same identity across installs and working directories, but do
  // not redirect requests to another user's desktop or terminal session.
  QByteArray identity = profile.toUtf8();
#ifdef Q_OS_WIN
  DWORD session = 0;
  ProcessIdToSessionId(GetCurrentProcessId(), &session);
  identity += '/' + QByteArray::number(static_cast<quint32>(session));
#elif defined(Q_OS_LINUX)
  identity += '/' + qgetenv("XDG_SESSION_ID") + '/' + qgetenv("WAYLAND_DISPLAY") +
              '/' + qgetenv("DISPLAY");
#endif
  return QStringLiteral("asterviewx-") + QString::fromLatin1(
      QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(24));
}

QString lockPath(const QString& profile, const QString& name) {
  QDir dir(profile);
  if (!dir.mkpath(".")) dir = QDir::temp();
  return dir.filePath(name + ".lock");
}
}  // namespace

SingleInstance::SingleInstance()
    : SingleInstance(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)) {}

SingleInstance::SingleInstance(const QString& profile)
    : name_(instanceName(profile)), lock_(lockPath(profile, name_)) {
  lock_.setStaleLockTime(0);  // A long-running player is not a stale lock.
  server_.setSocketOptions(QLocalServer::UserAccessOption);
  connect(&server_, &QLocalServer::newConnection, this, &SingleInstance::acceptConnections);
}

SingleInstance::Result SingleInstance::start(const QStringList& files) {
  QElapsedTimer elapsed;
  elapsed.start();
  do {
    if (lock_.tryLock()) {
#ifdef Q_OS_UNIX
      // An unclean exit may have left the Unix socket behind. Only the lock
      // owner can unlink it, never a concurrent launcher.
      QLocalServer::removeServer(name_);
#endif
      return server_.listen(name_) ? Result::Primary : Result::Failed;
    }
    if (lock_.error() != QLockFile::LockFailedError) return Result::Failed;

    QLocalSocket socket;
    socket.connectToServer(name_);
    if (!socket.waitForConnected(250)) {
      // The owner may be between acquiring the lock and listening, or
      // shutting down. Retry the election before sending anything.
      QThread::msleep(40);
      continue;
    }
#ifdef Q_OS_WIN
    qint64 pid = 0;
    QString host, application;
    if (lock_.getLockInfo(&pid, &host, &application) && pid > 0)
      AllowSetForegroundWindow(static_cast<DWORD>(pid));
#endif
    const auto request = QJsonDocument(QJsonArray::fromStringList(files))
                             .toJson(QJsonDocument::Compact) + '\n';
    if (request.size() > kRequestLimit || socket.write(request) != request.size())
      return Result::Failed;
    socket.flush();
    if (!socket.bytesAvailable()) socket.waitForReadyRead(kTimeoutMs);
    return socket.read(1) == "1" ? Result::Forwarded : Result::Failed;
  } while (elapsed.elapsed() < kTimeoutMs);
  return Result::Failed;
}

void SingleInstance::acceptConnections() {
  while (auto* socket = server_.nextPendingConnection()) {
    socket->setReadBufferSize(kRequestLimit + 1);
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(kTimeoutMs, socket, &QObject::deleteLater);
    auto receive = [this, socket] {
      if (socket->bytesAvailable() > kRequestLimit) return socket->abort();
      if (!socket->canReadLine()) return;
      const auto request = QJsonDocument::fromJson(socket->readLine());
      if (!request.isArray()) return socket->abort();
      QStringList files;
      for (const auto& item : request.array()) {
        if (!item.isString() || !QDir::isAbsolutePath(item.toString())) return socket->abort();
        files.append(item.toString());
      }
      socket->write("1", 1);
      socket->disconnectFromServer();
      emit launchRequested(files);
    };
    connect(socket, &QLocalSocket::readyRead, this, receive);
    receive();  // A local client may have written before newConnection.
  }
}
