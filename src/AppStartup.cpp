#include "AppStartup.h"

#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QIcon>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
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
  const bool chinese = QLocale::system().language() == QLocale::Chinese;
#ifdef ASTER_TRANSLATIONS
  Q_INIT_RESOURCE(aster_translations);
  if (chinese) {
    auto* translator = new QTranslator(qApp);
    if (translator->load(QStringLiteral(":/i18n/asterviewx_zh_CN.qm")))
      qApp->installTranslator(translator);
  }
#endif
  // The original macOS artwork includes an opaque matte outside its corners.
  const QPixmap mark(QStringLiteral(":/player-icons/app-mark.png"));
  if (!mark.isNull()) {
    QPixmap icon(mark.size());
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath outline;
    outline.addRoundedRect(icon.rect(), 44, 44, Qt::RelativeSize);
    painter.setClipPath(outline);
    painter.drawPixmap(0, 0, mark);
    painter.end();
    QApplication::setWindowIcon(QIcon(icon));
  }
#ifdef Q_OS_WIN
  // Some Chinese Windows installations still return the bitmap SimSun
  // family for dialog text. Use an installed scalable UI font at the
  // user's preferred size so labels stay legible at fractional DPI.
  if (chinese) {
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
      font.setHintingPreference(QFont::PreferNoHinting);
      font.setStyleStrategy(QFont::PreferAntialias);
      QApplication::setFont(font);
      break;
    }
  }
#endif
  QFile styles(QStringLiteral(":/player-icons/interface.qss"));
  if (styles.open(QIODevice::ReadOnly)) qApp->setStyleSheet(QString::fromUtf8(styles.readAll()));
}

void styleSettingsTitleBar(QDialog* dialog) {
#ifdef Q_OS_WIN
  // Older Windows SDKs lack the DWMWA_USE_IMMERSIVE_DARK_MODE constant.
  constexpr auto darkMode = static_cast<DWMWINDOWATTRIBUTE>(20);
  const BOOL enabled = TRUE;
  DwmSetWindowAttribute(reinterpret_cast<HWND>(dialog->winId()), darkMode, &enabled, sizeof(enabled));
#else
  Q_UNUSED(dialog);
#endif
}
