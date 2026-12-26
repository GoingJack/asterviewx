#include "AppStartup.h"
#include "MainWindow.h"
#include "SingleInstance.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QStringList>

int main(int argc, char* argv[]) {
  configureDesktop();
  QApplication app(argc, argv);
  QCoreApplication::setApplicationName("AsterViewX");
  QCoreApplication::setOrganizationName("AsterViewX");

  QStringList mediaFiles;
  for (const auto& path : QCoreApplication::arguments().mid(1)) {
    const QFileInfo info(path);
    if (info.exists()) mediaFiles.push_back(info.absoluteFilePath());
  }
  SingleInstance instance;
  const auto result = instance.start(mediaFiles);
  if (result == SingleInstance::Result::Forwarded) return 0;

  configureInterface();
  if (result == SingleInstance::Result::Failed) {
    QMessageBox::warning(nullptr, QCoreApplication::applicationName(),
                         SingleInstance::tr("Could not contact AsterViewX. Please try again."));
    return 1;
  }

  MainWindow window;
  QObject::connect(&instance, &SingleInstance::launchRequested,
                   &window, &MainWindow::handleLaunchRequest);
  // Closing an independent screenshot, pin or dialog must not terminate a
  // player that is intentionally hidden in the tray.
  app.setQuitOnLastWindowClosed(false);
  QObject::connect(&window, &MainWindow::exitRequested, &app, &QCoreApplication::quit,
                   Qt::QueuedConnection);
  window.enableSystemTray();
  window.show();
  if (!mediaFiles.isEmpty()) window.openMediaFiles(mediaFiles);
  return app.exec();
}
