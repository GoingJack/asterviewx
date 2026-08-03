#include "MainWindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

int main(int argc, char* argv[]) {
#ifdef Q_OS_WIN
  // Keep Qt's screen coordinates aligned with the Win32/WGC pixel coordinates
  // used by the recorder, including on mixed-DPI monitor setups.
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
  QApplication app(argc, argv);
  QCoreApplication::setApplicationName("AsterViewX");
  QCoreApplication::setOrganizationName("AsterViewX");

  MainWindow window;
  window.show();
  QStringList mediaFiles;
  for (int i = 1; i < argc; ++i) {
    const QString path = QString::fromLocal8Bit(argv[i]);
    if (QFileInfo::exists(path)) mediaFiles.push_back(QFileInfo(path).absoluteFilePath());
  }
  if (!mediaFiles.isEmpty()) window.openMediaFiles(mediaFiles);
  return app.exec();
}
