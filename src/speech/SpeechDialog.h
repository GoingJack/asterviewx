#pragma once

#include "ui/window/CommonWindow.h"

#include <atomic>
#include <memory>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;
class SpeechJob;

class SpeechDialog final : public CommonDialog {
  Q_OBJECT

 public:
  explicit SpeechDialog(const QString& path, QWidget* parent = nullptr);
  ~SpeechDialog() override;
  static bool isAudioFile(const QString& path);
  static QString audioPatterns();
  static QString actionText();
  bool busy() const { return job_ != nullptr; }
  QString source() const { return source_; }

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void reject() override;

 private:
  friend class SpeechTests;
  void setSource(const QString& path);
  void probeTracks();
  bool canReplace();
  void start();
  void appendSegment(qint64 startMs, qint64 endMs, const QString& text);
  void setBusy(bool busy);
  void updateExportControls(bool showCount = false);
  QString transcript(bool subtitles) const;
  QString writeTranscript(const QString& path, bool subtitles) const;
  void save(bool subtitles);

  QString source_;
  bool edited_ = false;
  std::shared_ptr<std::atomic_bool> probeCancel_;
  SpeechJob* job_ = nullptr;
  QLabel* name_;
  QLabel* status_;
  QPushButton* browse_;
  QBoxLayout* options_ = nullptr;
  QComboBox* language_;
  QComboBox* model_;
  QComboBox* track_;
  QCheckBox* focus_;
  QPushButton* start_;
  QProgressBar* progress_;
  QLabel* placeholder_;
  QTableWidget* table_;
  QPushButton* copy_;
  QPushButton* txt_;
  QPushButton* srt_;
};
