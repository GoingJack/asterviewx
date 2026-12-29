#include "ScrollCapture.h"

#include "capture/source/ScreenCaptureSource.h"

#include <QElapsedTimer>

ScrollCapture::ScrollCapture(std::unique_ptr<ScreenCaptureSource> source, QImage first)
    : source_(std::move(source)), first_(std::move(first)) {}

ScrollCapture::~ScrollCapture() {
  requestInterruption();
  wait();
}

ScrollCapture::Progress ScrollCapture::progress() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return progress_;
}

void ScrollCapture::edit(Edit action) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (progress_.state == State::Tracking && !finishing_) edits_.push_back(action);
}

void ScrollCapture::run() {
  ScrollStitcher stitch;
  try {
    capture(stitch);
  } catch (...) {
    // A display can disappear between two calls into a native capture API.
    std::lock_guard<std::mutex> lock(mutex_);
    progress_.state = State::Failed;
    progress_.error = QObject::tr("Unexpected screen capture failure.");
  }
  source_->close();
  source_.reset();
  if (isInterruptionRequested()) return;
  result_ = stitch.image();
  if (result_.isNull()) {
    std::lock_guard<std::mutex> lock(mutex_);
    progress_.state = State::Failed;
  }
}

void ScrollCapture::capture(ScrollStitcher& stitch) {
  Progress next;
  const auto publish = [&] {
    std::lock_guard<std::mutex> lock(mutex_);
    progress_ = next;
  };
  using Result = ScrollStitcher::Result;
  if (stitch.append(first_) != Result::Added) {
    next.state = State::Failed;
    publish();
    return;
  }
  first_ = {};
  next.size = stitch.size();
  next.movingHeight = stitch.movingHeight();
  next.preview = stitch.preview({300, 800});
  publish();
  if (isInterruptionRequested()) return;
  next.error = source_->open();
  QElapsedTimer clock;
  clock.start();
  qint64 finishAt = -1, movedAt = 0, previewAt = 0, updateAt = 0;
  bool received = false, dirty = false;
  std::vector<Edit> edits;
  while (next.error.isEmpty() && !isInterruptionRequested()) {
    const auto started = clock.elapsed();
    if (finishing_ && finishAt < 0) finishAt = clock.elapsed();
    // Apply ordered input on the worker before reading another frame. This
    // also handles a trim immediately followed by Enter on a quiet display.
    {
      std::lock_guard<std::mutex> lock(mutex_);
      edits.swap(edits_);
    }
    if (!edits.empty()) {
      if (next.state == State::Tracking) {
        for (const auto edit : edits) dirty |= stitch.edit(edit);
        next.size = stitch.size();
        next.position = stitch.position();
        next.canUndo = stitch.canUndo();
        next.recovered = false;
        previewAt = 0;
      }
      edits.clear();
    }
    QImage frame;
    std::vector<AudioBlock> audio;
    next.error = source_->poll(frame, audio);
    if (!next.error.isEmpty()) break;
    if (!frame.isNull()) {
      received = true;
      const auto revision = stitch.revision();
      const auto status = stitch.append(frame);
      if (status == Result::Limit) {
        next.state = State::Limit;
        break;
      }
      if (status == Result::Invalid) {
        next.error = QObject::tr("Unexpected screen capture failure.");
        break;
      }
      next.state = status == Result::NoMatch ? State::Lost : State::Tracking;
      next.pending = stitch.pending();
      if (next.pending) updateAt = clock.elapsed();
      dirty |= revision != stitch.revision();
      if (status == Result::Added || status == Result::Revisited) {
        next.position = stitch.position();
        next.size = stitch.size();
        next.direction = stitch.shift() > 0 ? 1 : -1;
        next.travel += qAbs(stitch.shift());
        next.movingHeight = stitch.movingHeight();
        next.trimmed = stitch.trim();
        next.recovered = stitch.recovered();
        next.obstructed = stitch.obstructed();
        next.canUndo = stitch.canUndo();
        ++next.moves;
        movedAt = clock.elapsed();
      }
      publish();
    } else if (next.pending && clock.elapsed() - updateAt >= 125) {
      dirty |= stitch.settle();
      next.pending = false;
      publish();
    } else if (!received && clock.elapsed() > 4000) {
      next.error = QObject::tr("No screen frames received. Check screen recording permission.");
      break;
    }
    if (dirty && clock.elapsed() >= previewAt) {
      next.preview = stitch.preview({300, 800});
      previewAt = clock.elapsed() + 80;
      dirty = false;
      publish();
    }
    // Drain the tail of smooth wheel motion before returning an image. A
    // constantly moving page must never prevent the finish button working.
    const auto now = clock.elapsed();
    if (finishAt >= 0 &&
        ((received && !next.pending && now - finishAt >= 60 && now - movedAt >= 100) ||
         now - finishAt >= 350))
      break;
    // Count capture and matching time in the frame budget. X11 throttles
    // its own reads at 30 fps, so polling just before 33 ms can skip a frame.
    msleep(static_cast<unsigned long>(qMax<qint64>(1, 34 - (clock.elapsed() - started))));
  }
  if (isInterruptionRequested()) return;
  if (!received || !next.error.isEmpty()) next.state = State::Failed;
  if (dirty) next.preview = stitch.preview({300, 800});
  publish();
}
