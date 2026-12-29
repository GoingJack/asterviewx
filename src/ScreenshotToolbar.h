#pragma once

#include "ScreenshotEditor.h"

#include <QWidget>
#include <array>

class QBoxLayout;
class QButtonGroup;
class QLabel;
class QPushButton;
class QVBoxLayout;

// Embedded in the screenshot canvas. The independent recording controls must
// stay clickable while the recording mask is click-through.
class ScreenshotToolbar final : public QWidget {
  Q_OBJECT

 public:
  using Tool = ScreenshotEditor::Tool;
  explicit ScreenshotToolbar(QWidget* parent);
  void reset();
  bool fitsOutside(const QRect& selection, const QRect& bounds) const;
  void place(const QRect& selection);
  void resetPosition() { userGrip_ = {}; }
  void dragTo(QPoint pointer);
  void setHistory(bool canUndo, bool canRedo);
  void setReview(bool review);
  Tool tool() const { return tool_; }
  const ScreenshotEditor::Style& styleForTool() const { return styles_[tool_]; }
  void selectTool(Tool tool);
  bool handleToolKey(int key);
  void changeSize(int delta);

 signals:
  void dragRequested(QPoint globalPointer);
  void toolChanged();
  void styleChanged();
  void undoRequested();
  void redoRequested();
  void scrollRequested();
  void pinRequested();
  void ocrRequested();
  void saveAsRequested();
  void copyRequested();
  void cancelRequested();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  bool compactLayout(int width) const;
  void placeGrip(QPoint anchor);
  void moveInsideCanvas(QPoint position);
  void refreshOptions();
  void setSize(int size);

  Tool tool_ = ScreenshotEditor::Select;
  std::array<ScreenshotEditor::Style, ScreenshotEditor::Number + 1> styles_;
  QVBoxLayout* stack_ = nullptr;
  QBoxLayout* row_ = nullptr;
  QWidget* drawing_ = nullptr;
  QWidget* grip_ = nullptr;
  QPoint dragOffset_;
  QPoint userGrip_;
  QWidget* actions_ = nullptr;
  QWidget* divider_ = nullptr;
  QWidget* options_ = nullptr;
  QWidget* palette_ = nullptr;
  QWidget* masks_ = nullptr;
  QWidget* sizes_ = nullptr;
  QLabel* title_ = nullptr;
  QButtonGroup* tools_ = nullptr;
  QButtonGroup* colors_ = nullptr;
  QButtonGroup* weights_ = nullptr;
  QButtonGroup* effects_ = nullptr;
  QPushButton* fill_ = nullptr;
  QPushButton* undo_ = nullptr;
  QPushButton* redo_ = nullptr;
  QPushButton* scroll_ = nullptr;
  bool review_ = false;
};
