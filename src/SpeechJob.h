#pragma once

#include <QThread>

#include <atomic>

// A job owns its decoder, models and inference state until the worker exits.
// Only completed segments cross the thread boundary.
class SpeechJob final : public QThread {
  Q_OBJECT

 public:
  static QString modelDirectory();
  static bool hasBaseModel();
  SpeechJob(QString path, QByteArray language, bool useBase, QObject* parent = nullptr,
            QString directory = modelDirectory(), bool focus = false, int streamIndex = -1);
  ~SpeechJob() override;
  void cancel() { cancelled_ = true; }

 signals:
  void segment(qint64 startMs, qint64 endMs, const QString& text);
  void progress(qint64 processedMs, qint64 durationMs);
  void completed(const QString& error, bool cancelled);

 private:
  void run() override;
  QString transcribe();
  const QString path_;
  const QByteArray language_;
  const bool useBase_;
  const QString directory_;
  const bool focus_;
  const int streamIndex_;
  std::atomic_bool cancelled_{false};
};
