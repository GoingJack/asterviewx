#pragma once

#include "library/PlaylistNavigation.h"

#include <QHash>
#include <QString>

class PlaylistModel;
class QSettings;

// The persisted player profile. Detached previews never load or save it.
struct PlayerSession {
  PlaylistNavigation::Order order = PlaylistNavigation::Order::Sequential;
  bool imagesActive = false;
  bool currentIsImage = false;
  bool playlistVisible = false;
  int volume = 90;
  float rate = 1.0f;
  QHash<QString, qint64> positions;

  static PlayerSession load(QSettings& settings, PlaylistModel& videos, PlaylistModel& images);
  void save(QSettings& settings, const PlaylistModel& videos, const PlaylistModel& images) const;
};
