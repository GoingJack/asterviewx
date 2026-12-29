#include "AppStyle.h"

#include "AppIcons.h"
#include "ui/feedback/AppToolTip.h"

#include <QApplication>
#include <QFile>
#ifdef Q_OS_WIN
#include <QFontDatabase>
#endif

void applyAppStyle(bool chinese) {
  AppIcons::initialize();
#ifndef Q_OS_WIN
  Q_UNUSED(chinese);
#endif
#ifndef Q_OS_MACOS
  // Let the Dock use the native, inset ICNS bundled with the application.
  QApplication::setWindowIcon(QIcon(QStringLiteral(":/player-icons/app-mark.png")));
#endif
#ifdef Q_OS_WIN
  // Qt 5 on Chinese Windows can return bitmap SimSun even in English.
  // Keep a scalable fallback for Chinese file names and the language picker.
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  const auto families = QFontDatabase().families();
#else
  const auto families = QFontDatabase::families();
#endif
  QFont font = QApplication::font();
  const auto latin = QStringLiteral("Segoe UI");
  if (!chinese && families.contains(latin, Qt::CaseInsensitive)) font.setFamily(latin);
  for (const auto& family : {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("微软雅黑 UI"),
                             QStringLiteral("Microsoft YaHei"), QStringLiteral("微软雅黑")}) {
    if (!families.contains(family, Qt::CaseInsensitive)) continue;
    if (chinese) font.setFamily(family);
#if QT_VERSION >= QT_VERSION_CHECK(5, 13, 0)
    else font.setFamilies({font.family(), family});
#endif
    break;
  }
  font.setHintingPreference(QFont::PreferNoHinting);
  font.setStyleStrategy(QFont::PreferAntialias);
  QApplication::setFont(font);
#endif
  QFile styles(QStringLiteral(":/player-icons/interface.qss"));
  if (styles.open(QIODevice::ReadOnly)) qApp->setStyleSheet(QString::fromUtf8(styles.readAll()));
  AppToolTip::install();
}
