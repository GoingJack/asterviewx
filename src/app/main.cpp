#include "AppStartup.h"
#include "MainWindow.h"
#include "SingleInstance.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QStringList>

namespace {
int runPlayer(QApplication& app, bool& restart) {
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
  const int resultCode = app.exec();
  restart = window.restartRequested();
  return resultCode;
}
}  // namespace

int main(int argc, char* argv[]) {
  configureDesktop();
  QApplication app(argc, argv);
#ifdef ASTER_MACOS_DEV
  // Keep the single-instance socket, settings and local data separate.
  QCoreApplication::setApplicationName("AsterViewX Dev");
#else
  QCoreApplication::setApplicationName("AsterViewX");
#endif
  QCoreApplication::setOrganizationName("AsterViewX");

  bool restart = false;
  const int result = runPlayer(app, restart);
  // The window, shortcut registrations and single-instance lock must all be
  // gone before the replacement process starts. Restore media from settings.
  if (restart && !QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{})) {
    QMessageBox::warning(nullptr, QCoreApplication::applicationName(),
                         QObject::tr("Settings saved. Please reopen AsterViewX to change the language."));
    return 1;
  }
  return result;
}
