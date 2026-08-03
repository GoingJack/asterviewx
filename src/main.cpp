#include "MainWindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QStringList>

int main(int argc, char* argv[]) {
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
