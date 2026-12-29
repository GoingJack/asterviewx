#pragma once

#include <QDialog>
#include <QMainWindow>

class QPushButton;
class QVBoxLayout;
class WindowFrame;

#ifdef Q_OS_WIN
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
using WindowEventResult = qintptr;
#else
using WindowEventResult = long;
#endif
#endif

// Both hosts use the same frame. Keep Qt's main-window and dialog semantics
// (including exec(), default buttons, Escape and virtual reject()) intact.
class CommonWindow : public QMainWindow {
  Q_OBJECT

 public:
  explicit CommonWindow(QWidget* parent = nullptr);
  void setWindowContent(QWidget* content);
  QWidget* titleBar() const;
  void showAndActivate();

 protected:
  void addTitleBarButton(QPushButton* button);
#ifdef Q_OS_WIN
  bool nativeEvent(const QByteArray& type, void* message, WindowEventResult* result) override;
#endif

 private:
  WindowFrame* frame_ = nullptr;
  QWidget* content_ = nullptr;
};

class CommonDialog : public QDialog {
  Q_OBJECT

 public:
  enum class Mode {
    Window,     // Standalone window with minimize, maximize and close.
    Resizable,  // Dialog with maximize and close.
    Fixed,      // Dialog sized to its content, close only.
    QuickPopup  // Anchored tool with its own focus and dismissal behavior.
  };

  explicit CommonDialog(Mode mode, QWidget* parent = nullptr);
  QVBoxLayout* contentLayout() const { return contentLayout_; }
  QWidget* titleBar() const;
  void showAndActivate();

 protected:
  // Returns false when a native title bar or popup needs an in-content action.
  bool addTitleBarButton(QPushButton* button);
#ifdef Q_OS_WIN
  bool nativeEvent(const QByteArray& type, void* message, WindowEventResult* result) override;
#endif

 private:
  WindowFrame* frame_ = nullptr;
  QVBoxLayout* contentLayout_ = nullptr;
};
