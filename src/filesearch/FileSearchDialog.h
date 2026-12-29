#pragma once

#include "ui/window/CommonWindow.h"
#include "Engine.h"

class FileResults;
class QButtonGroup;
class QHideEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollBar;
class QShowEvent;
class QTableView;

class FileSearchDialog final : public CommonDialog {
  Q_OBJECT
 public:
  explicit FileSearchDialog(QString cacheDirectory = FileSearch::Cache::defaultDirectory());
  void present();
  void setFolder(const QString& path);

 signals:
  void openMedia(const QString& path);

 protected:
  bool eventFilter(QObject* object, QEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  void rebuild();
  void startSearch(bool forceScan = false);
  void updateScopeLabel();
  void chooseScope();
  void search();
  void updateResults();
  int pageRows() const;
  void showWindow(int top);
  void selectLocalRow();
  void updateActions();
  void status();
  void selectionChanged();
  void contextMenu(const QPoint& pos);
  QString selectedPath() const;
  void openSelection();
  void reveal();
  void copy();
  void notice(const QString& text);

  FileSearchEngine engine_;
  FileSearch::Result::Key selection_;
  QTimer debounce_, release_, noticeTimer_, returnTimer_;
  QString folder_;
  bool persist_ = true;
  bool volume_ = false;
  bool resumeOnShow_ = false;
  bool resetSelection_ = false;
  bool explicitSelection_ = false;
  bool updatingView_ = false;
  int selectedRow_ = -1;
  bool pending_ = false;
  bool showingProgress_ = false;
  QLineEdit* search_;
  QButtonGroup* filters_;
  FileResults* results_;
  QTableView* table_ = nullptr;
  QScrollBar* fullScroll_;
  QWidget* empty_;
  QLabel *summary_, *message_, *hint_, *progress_;
  QPushButton *scope_, *refresh_, *open_, *reveal_, *copy_;
};
