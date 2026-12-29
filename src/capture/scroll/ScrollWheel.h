#pragma once

#include <QtGlobal>

#ifdef Q_OS_MACOS
bool macAutoScrollAllowed();
#endif

// 120 units = one notch. Never activate, click or move the pointer.
// A change of target window ends the automatic run.
bool scrollUnderPointer(int direction, quintptr& target, int units = 120);

// Pure timing policy. One outstanding step at a time, using actual movement
// (including a return through already captured content) as acknowledgement.
class ScrollPacer final {
 public:
  enum class Action { Wait, Send, Stopped, TooLarge, Reversed, Unstable };
  Action advance(qint64 now, qint64 travel, int direction, int height, bool pending);
  int units() const { return units_; }
  bool waiting(qint64 now) const {
    return sent_ >= 0 && distance_ == 0 && now - stepStarted_ >= 300;
  }

 private:
  qint64 sent_ = -1, lastChange_ = 0, observed_ = 0, distance_ = 0;
  qint64 pendingSince_ = -1;
  qint64 stepStarted_ = 0;
  int units_ = 120, direction_ = 1, sentUnits_ = 0;
  int silentLimit_ = 0;
};
