#pragma once

#include <QDialog>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;
class SpeechJob;

class SpeechDialog final : public QDialog {
  Q_OBJECT

 public:
  explicit SpeechDialog(const QString& path, QWidget* parent = nullptr);
  static bool isAudioFile(const QString& path);
  static QString audioPatterns();
  static QString actionText();
  bool busy() const { return job_ != nullptr; }
  QString source() const { return source_; }

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void reject() override;

 private:
  friend class SpeechTests;
  void setSource(const QString& path);
  bool canReplace();
  void start();
  void appendSegment(qint64 startMs, qint64 endMs, const QString& text);
  void setBusy(bool busy);
  QString transcript(bool subtitles) const;
  QString writeTranscript(const QString& path, bool subtitles) const;
  void save(bool subtitles);

  QString source_;
  bool edited_ = false;
  SpeechJob* job_ = nullptr;
  QLabel* name_;
  QLabel* status_;
  QPushButton* browse_;
  QComboBox* language_;
  QComboBox* model_;
  QPushButton* start_;
  QProgressBar* progress_;
  QLabel* placeholder_;
  QTableWidget* table_;
  QPushButton* copy_;
  QPushButton* txt_;
  QPushButton* srt_;
};
