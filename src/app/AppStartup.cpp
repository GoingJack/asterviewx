#include "AppStartup.h"
#include "app/settings/AppSettings.h"
#include "ui/AppStyle.h"

#include <QApplication>
#include <QSurfaceFormat>
#include <QTranslator>
#ifdef Q_OS_WIN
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
  const bool chinese = AppSettings::activeLanguage() == AppSettings::Language::SimplifiedChinese;
#ifdef ASTER_TRANSLATIONS
  Q_INIT_RESOURCE(aster_translations);
  if (chinese) {
    auto* translator = new QTranslator(qApp);
    if (translator->load(QStringLiteral(":/i18n/asterviewx_zh_CN.qm")))
      qApp->installTranslator(translator);
  }
#endif
  applyAppStyle(chinese);
}
