#include "Format.h"

#include <algorithm>

namespace Format {

QString time(qint64 milliseconds, qint64 durationMs) {
  const qint64 seconds = std::max<qint64>(0, milliseconds) / 1000;
  const qint64 hours = seconds / 3600;
  const qint64 minutes = (seconds % 3600) / 60;
  const qint64 remainder = seconds % 60;
  const qint64 totalHours = durationMs / 3600000;
  const int hourDigits = totalHours >= 100 ? QString::number(totalHours).size() : 2;
  return hours > 0 || totalHours > 0
      ? QString("%1:%2:%3").arg(hours, hourDigits, 10, QLatin1Char('0'))
            .arg(minutes, 2, 10, QLatin1Char('0')).arg(remainder, 2, 10, QLatin1Char('0'))
      : QString("%1:%2").arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainder, 2, 10, QLatin1Char('0'));
}

QString duration(qint64 milliseconds) {
  return milliseconds > 0 ? time(milliseconds) : QStringLiteral("--:--");
}

QString fileSize(qint64 bytes) {
  static const char* units[] = {"B", "KB", "MB", "GB", "TB"};
  double value = std::max<qint64>(0, bytes);
  int unit = 0;
  while (value >= 1024.0 && unit < 4) {
    value /= 1024.0;
    ++unit;
  }
  const int precision = unit == 0 ? 0 : (value < 10.0 ? 2 : 1);
  return QStringLiteral("%1 %2").arg(value, 0, 'f', precision)
      .arg(QString::fromLatin1(units[unit]));
}

}  // namespace Format
