#pragma once

#include <QImage>
#include <QVector>
#include <QWidget>

class AppMenu;
class OcrJob;
class OcrOverlay;
class QComboBox;
class QGraphicsView;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTimer;

class OcrPanel final : public QWidget {
  Q_OBJECT

 public:
  explicit OcrPanel(QGraphicsView* view, QWidget* parent);
  ~OcrPanel() override;
  void start(const QImage& image, int rotation, const QString& original);
  void stop();
  void engineChanged();
  void addActions(AppMenu& menu);
  bool cancelPicking();
  void focusSearch();
  void copy();
  void selectAll();
  void save();

 signals:
  void closeRequested();

 protected:
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

 private:
  void recognize();
  void runJob();
  void showResult(const OcrJob& job);
  void select(int anchor, int position);
  void find(int step);
  void updateHint();
  void editCopy();
  void saveText(QWidget* parent, const QString& text);

  QHBoxLayout* title_;
  QHBoxLayout* options_;
  QLabel* heading_;
#ifdef Q_OS_WIN
  QLabel* engine_;
#endif
  QPushButton* close_;
  QComboBox* language_;
  QPushButton* pick_;
  QLineEdit* search_;
  QLabel* count_;
  QPushButton* previous_;
  QPushButton* next_;
  QStackedWidget* pages_;
  QLabel* message_;
  QPlainTextEdit* text_;
  QLabel* hint_;
  QPushButton* edit_;
  QPushButton* copy_;
  QPushButton* save_;
  QTimer* feedback_;
  OcrOverlay* overlay_;

  QImage image_;
  int rotation_ = 0;
  QString original_;
  OcrJob* job_ = nullptr;
  bool pending_ = false;
  QVector<int> matches_;
  int match_ = -1;
};
