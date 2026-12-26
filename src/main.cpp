#include "AppStartup.h"
#include "MainWindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QStringList>

int main(int argc, char* argv[]) {
  configureDesktop();
  QApplication app(argc, argv);
  configureInterface();
  QCoreApplication::setApplicationName("AsterViewX");
  QCoreApplication::setOrganizationName("AsterViewX");

  MainWindow window;
  window.show();
  QStringList mediaFiles;
  const auto arguments = QCoreApplication::arguments();
  for (const QString& path : arguments.mid(1)) {
    if (QFileInfo::exists(path)) mediaFiles.push_back(QFileInfo(path).absoluteFilePath());
  }
  if (!mediaFiles.isEmpty()) window.openMediaFiles(mediaFiles);
  return app.exec();
}
