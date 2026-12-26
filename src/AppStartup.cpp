#include "AppStartup.h"

#include <QApplication>
#include <QSurfaceFormat>
#ifdef Q_OS_WIN
#include <QFontDatabase>
#include <QLocale>
#include <windows.h>
#endif
#ifdef ASTER_X11
#include <X11/Xlib.h>
#endif

void configureDesktop() {
#ifdef ASTER_X11
  // VLC uses a separate Xlib connection for its native video output.
  XInitThreads();
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
  QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
      Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
  QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#ifdef Q_OS_WIN
  // The Qt 5 Windows package ships ANGLE. Qt 6 uses desktop OpenGL.
  QCoreApplication::setAttribute(Qt::AA_UseOpenGLES);
  QSurfaceFormat format;
  format.setRenderableType(QSurfaceFormat::OpenGLES);
  format.setVersion(3, 0);
  format.setSwapInterval(1);
  QSurfaceFormat::setDefaultFormat(format);
#endif
#endif
#ifdef Q_OS_WIN
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
}

void configureInterface() {
#ifdef Q_OS_WIN
  // Some Chinese Windows installations still return the bitmap SimSun
  // family for dialog text. Use an installed scalable UI font at the
  // user's preferred size so labels stay legible at fractional DPI.
  if (QLocale::system().language() != QLocale::Chinese) return;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  const auto families = QFontDatabase().families();
#else
  const auto families = QFontDatabase::families();
#endif
  for (const auto& family : {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("微软雅黑 UI"),
                             QStringLiteral("Microsoft YaHei"), QStringLiteral("微软雅黑")}) {
    if (!families.contains(family, Qt::CaseInsensitive)) continue;
    QFont font = QApplication::font();
    font.setFamily(family);
    QApplication::setFont(font);
    break;
  }
#endif
}
