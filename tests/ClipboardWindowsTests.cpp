#include "clipboard/ClipboardHistory.h"

#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>

#include <cstring>
#include <windows.h>

namespace {
// Never allow this test to run against the user's interactive window station.
// A new desktop alone would still share the Windows clipboard.
bool isolated() {
  USEROBJECTFLAGS flags{};
  return GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags),
                                   nullptr) &&
         !(flags.dwFlags & WSF_VISIBLE);
}

bool publish(HWND owner, const QString& text, const wchar_t* marker = nullptr, DWORD flag = 0) {
  if (!isolated() || !OpenClipboard(owner)) return false;
  const auto put = [](UINT type, const void* data, size_t length) {
    const auto block = GlobalAlloc(GMEM_MOVEABLE, length);
    if (!block) return false;
    void* p = GlobalLock(block);
    if (p) {
      std::memcpy(p, data, length);
      GlobalUnlock(block);
      if (SetClipboardData(type, block)) return true;
    }
    GlobalFree(block);
    return false;
  };
  const bool ok = EmptyClipboard() &&
                  put(CF_UNICODETEXT, text.utf16(), (text.size() + 1) * sizeof(wchar_t)) &&
                  (!marker || put(RegisterClipboardFormatW(marker), &flag, sizeof(flag)));
  CloseClipboard();
  return ok;
}
}  // namespace

class ClipboardWindowsTests final : public QObject {
  Q_OBJECT
 private slots:
  void nativeFormats() {
    QVERIFY(isolated());
    QWidget source;
    const auto owner = reinterpret_cast<HWND>(source.winId());
    QTemporaryDir dir;
    ClipboardHistory history(dir.path());
    ClipboardOptions options;
    options.enabled = true;
    history.configure(options);
    QSignalSpy changes(QApplication::clipboard(), &QClipboard::dataChanged);
    QVERIFY(publish(owner, "常规复制"));
    QTRY_COMPARE(history.entries().size(), 1);
    QCOMPARE(history.entries().first().text, QString("常规复制"));
    const auto id = history.entries().first().id;
    for (const auto* format :
         {L"CanIncludeInClipboardHistory", L"ExcludeClipboardContentFromMonitorProcessing"}) {
      changes.clear();
      QVERIFY(publish(owner, "private", format));
      QTRY_VERIFY(!changes.isEmpty());
      QCOMPARE(history.entries().size(), 1);
    }
    QVERIFY(publish(owner, "available", L"CanIncludeInClipboardHistory", 1));
    QTRY_COMPARE(history.entries().size(), 2);
    QVERIFY(history.copy(id));
    QCOMPARE(QApplication::clipboard()->text(), QString("常规复制"));
    QVERIFY(history.ownsCopy());
    QImage image(120, 80, QImage::Format_ARGB32);
    image.fill(Qt::green);
    QApplication::clipboard()->setImage(image);
    QTRY_COMPARE(history.entries().size(), 3);
    const auto imageId = history.entries().first().id;
    QCOMPARE(history.entries().first().image, image);
    QVERIFY(publish(owner, "next"));
    QTRY_COMPARE(history.entries().size(), 4);
    QVERIFY(history.copy(imageId));
    QTest::qWait(60);
    QCOMPARE(history.entries().size(), 4);
    QCOMPARE(QApplication::clipboard()->image(), image);
  }
};

int main(int argc, char** argv) {
  const auto unavailable = [](const char* step) {
    const auto code = GetLastError();
    fprintf(stderr, "No private window station at %s (Windows error %lu).\n", step, code);
    return 77;
  };
  auto station = CreateWindowStationW(nullptr, CWF_CREATE_ONLY, GENERIC_ALL, nullptr);
  if (!station && GetLastError() == ERROR_ALREADY_EXISTS) {
    const auto name = "AsterViewXTest-" + QString::number(GetCurrentProcessId());
    station =
        CreateWindowStationW(name.toStdWString().c_str(), CWF_CREATE_ONLY, GENERIC_ALL, nullptr);
  }
  if (!station) return unavailable("CreateWindowStation");
  if (!SetProcessWindowStation(station)) return unavailable("SetProcessWindowStation");
  if (!isolated()) return unavailable("Check station");
  const auto desktop = CreateDesktopW(L"ClipboardTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
  if (!desktop) return unavailable("CreateDesktop");
  if (!SetThreadDesktop(desktop)) return unavailable("SetThreadDesktop");
  qputenv("QT_QPA_PLATFORM", "windows");
  QApplication app(argc, argv);
  if (app.platformName() != "windows" || !isolated()) return unavailable("Qt platform");
  ClipboardWindowsTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "ClipboardWindowsTests.moc"
