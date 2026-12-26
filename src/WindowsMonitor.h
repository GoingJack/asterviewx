#pragma once

#include <QGuiApplication>
#include <QScreen>
#include <windows.h>

inline HMONITOR monitorForScreen(QScreen* screen) {
  if (screen) {
    struct MonitorLookup {
      QString deviceName;
      HMONITOR result = nullptr;
    } lookup{screen->name(), nullptr};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
          auto* lookup = reinterpret_cast<MonitorLookup*>(data);
          MONITORINFOEXW info{};
          info.cbSize = sizeof(info);
          if (GetMonitorInfoW(monitor, &info) &&
              QString::fromWCharArray(info.szDevice)
                      .compare(lookup->deviceName, Qt::CaseInsensitive) == 0) {
            lookup->result = monitor;
            return FALSE;
          }
          return TRUE;
        },
        reinterpret_cast<LPARAM>(&lookup));
    if (lookup.result) return lookup.result;
  }
  const QRect geometry = screen ? screen->geometry() : QGuiApplication::primaryScreen()->geometry();
  const POINT center{geometry.x() + geometry.width() / 2, geometry.y() + geometry.height() / 2};
  return MonitorFromPoint(center, MONITOR_DEFAULTTONULL);
}
