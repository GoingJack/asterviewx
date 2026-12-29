#pragma once

#include <QCheckBox>

// Make the entire settings row clickable, including the gap after its text.
class AppCheckBox final : public QCheckBox {
  Q_OBJECT

 public:
  explicit AppCheckBox(const QString& text, QWidget* parent = nullptr);

 protected:
  bool hitButton(const QPoint& position) const override;
};
