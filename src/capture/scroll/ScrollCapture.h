#pragma once

#include "ScrollStitcher.h"

#include <QImage>
#include <QThread>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class ScreenCaptureSource;

// The worker owns the source, current viewport and document. The UI polls
// one latest, bounded-size preview instead of queueing screenshots.
class ScrollCapture final : public QThread {
 public:
  enum class State { Starting, Tracking, Lost, Limit, Failed };
  using Edit = ScrollStitcher::Edit;
  struct Progress {
    State state = State::Starting;
    QSize size;
    int position = 0;
    int direction = 1;
    int moves = 0;
    qint64 travel = 0;
    int movingHeight = 0;
    int trimmed = 0;
    bool pending = false;
    bool recovered = false;
    bool obstructed = false;
    bool canUndo = false;
    QImage preview;
    QString error;
  };

  ScrollCapture(std::unique_ptr<ScreenCaptureSource> source, QImage first);
  ~ScrollCapture() override;
  Progress progress() const;
  void edit(Edit action);
  void finish() { finishing_ = true; }
  const QImage& result() const { return result_; }  // After finished().

 private:
  void run() override;
  void capture(ScrollStitcher& stitch);

  std::unique_ptr<ScreenCaptureSource> source_;
  QImage first_, result_;
  std::atomic_bool finishing_{false};
  mutable std::mutex mutex_;
  std::vector<Edit> edits_;
  Progress progress_;
};
