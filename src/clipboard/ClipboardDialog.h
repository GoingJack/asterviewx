#pragma once

#include "ClipboardPlatform.h"
#include "ui/window/CommonWindow.h"

#include <functional>

class ClipboardHistory;
class QBoxLayout;
class QButtonGroup;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class ImagePreview;

class ClipboardDialog final : public CommonDialog {
  Q_OBJECT
 public:
  explicit ClipboardDialog(ClipboardHistory* history, bool popup = false);
  bool isQuickPopup() const { return popup_; }
  void present(std::unique_ptr<ClipboardPlatform::PasteTarget> target = {});
  void reject() override;

 signals:
  void enableRequested();
  void settingsRequested();
  void previewRequested(const QImage& image, bool extractText);
  void pinImageRequested(const QImage& image);
  void pasteFailed();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void changeEvent(QEvent* event) override;

 private:
  void refresh(bool keepSelection = true);
  void updatePreview();
  void updateLayout();
  void updateStatus();
  void dismissIfUnfocused();
  QString currentId() const;
  void copy(bool paste);
  void imageMenu();

  ClipboardHistory* history_;
  const bool popup_;
  std::function<void()> restoreFocus_;
  std::unique_ptr<ClipboardPlatform::PasteTarget> target_;
  quint64 presentation_ = 0;
  QString previewId_;
  bool compact_ = false;
  QLineEdit* search_;
  QButtonGroup* filters_;
  QWidget *tabs_, *panel_, *empty_, *detail_, *preview_;
  QBoxLayout* columns_;
  QListWidget* list_;
  QPlainTextEdit* text_;
  ImagePreview* image_;
  QLabel *metadata_, *stamp_, *status_, *hint_, *message_, *emptyTitle_, *description_;
  QPushButton *layoutButton_ = nullptr, *clear_ = nullptr;
  QPushButton *pause_, *enable_, *expand_, *pin_, *ocr_, *more_, *paste_;
};
