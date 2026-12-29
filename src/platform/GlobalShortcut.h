#pragma once

#include <QKeySequence>
#include <QObject>
#include <memory>

class QKeyEvent;

// One explicitly registered shortcut, released with its owner. Never listen
// to arbitrary keystrokes. A local shortcut is used if registration fails.
class GlobalShortcut final : public QObject {
  Q_OBJECT
 public:
  explicit GlobalShortcut(QObject* parent = nullptr);
  ~GlobalShortcut() override;
  bool setSequence(const QKeySequence& shortcut, bool* occupied = nullptr);
  QKeySequence sequence() const { return sequence_; }
  static int baseKey(const QKeyEvent& event);
  static bool supported(const QKeySequence& shortcut);

 signals:
  void triggered();

 private:
  class Registration;
  std::unique_ptr<Registration> registration_;
  QKeySequence sequence_;
};
