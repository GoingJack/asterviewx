#include "AppStartup.h"
#include "AppSettings.h"
#include "AppToolTip.h"

#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QIcon>
#include <QSurfaceFormat>
#include <QTranslator>
#ifdef Q_OS_WIN
#include <QFontDatabase>
#include <windows.h>
#include <dwmapi.h>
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

void styleSettingsTitleBar(QDialog* dialog) {
#ifdef Q_OS_WIN
  // Only the Windows platform plugin supplies real HWNDs. Forcing native
  // widgets on an offscreen surface can also steal focus from a modal dialog.
  if (QGuiApplication::platformName() != QStringLiteral("windows")) return;
  // Older Windows SDKs lack the DWMWA_USE_IMMERSIVE_DARK_MODE constant.
  constexpr auto darkMode = static_cast<DWMWINDOWATTRIBUTE>(20);
  const BOOL enabled = TRUE;
  DwmSetWindowAttribute(reinterpret_cast<HWND>(dialog->winId()), darkMode, &enabled, sizeof(enabled));
#else
  Q_UNUSED(dialog);
#endif
}
