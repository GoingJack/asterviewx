#pragma once

#include <QMenu>

class AppMenu final : public QMenu {
  Q_OBJECT

 public:
  explicit AppMenu(QWidget* parent = nullptr) : QMenu(parent) {
    // Each submenu is a separate popup. Let the video show through its corners
    // and avoid a rectangular native shadow behind the rounded frame.
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
  }

  AppMenu* addSubmenu(const QString& title) {
    auto* submenu = new AppMenu(this);
    submenu->setTitle(title);
    addMenu(submenu);
    return submenu;
  }
};
