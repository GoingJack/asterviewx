#include "PlayerSession.h"

#include "MediaTypes.h"
#include "media/library/PlaylistModel.h"

#include <QSettings>

#include <algorithm>

namespace {
void loadList(QSettings& settings, PlaylistModel& model, bool images) {
  settings.beginGroup(images ? "images" : "playlist");
  const int count = settings.beginReadArray("items");
  QVector<PlaylistModel::Item> items;
  items.reserve(count);
  for (int i = 0; i < count; ++i) {
    settings.setArrayIndex(i);
    const QString path = settings.value("path").toString();
    if (!(images ? MediaTypes::isImage(path) : MediaTypes::isVideo(path))) continue;
    const auto duration = images ? 0 : settings.value("duration", 0).toLongLong();
    items.push_back({path, duration, settings.value("favorite", false).toBool()});
  }
  settings.endArray();
  model.setItems(items);
  model.setCurrentIndex(settings.value("currentIndex", 0).toInt());
  settings.endGroup();
}

void saveList(QSettings& settings, const PlaylistModel& model, bool images) {
  settings.beginGroup(images ? "images" : "playlist");
  const auto items = model.items();
  settings.beginWriteArray("items", int(items.size()));
  for (int i = 0; i < items.size(); ++i) {
    settings.setArrayIndex(i);
    settings.setValue("path", items[i].filePath);
    if (!images) settings.setValue("duration", items[i].durationMs);
    settings.setValue("favorite", items[i].favorite);
  }
  settings.endArray();
  settings.setValue("currentIndex", model.currentIndex());
  settings.endGroup();
}
}  // namespace

PlayerSession PlayerSession::load(QSettings& settings, PlaylistModel& videos, PlaylistModel& images) {
  PlayerSession session;
  loadList(settings, videos, false);
  loadList(settings, images, true);
  using PlaylistNavigation::Order;
  session.order = static_cast<Order>(std::clamp(settings.value("playlist/playMode", 0).toInt(),
                                                0, int(Order::Shuffle)));
  session.imagesActive = settings.value("mediaList/imagesActive", false).toBool();
  session.currentIsImage = settings.value("media/currentIsImage", false).toBool();
  session.playlistVisible = settings.value("playlist/visible", false).toBool();
  session.volume = std::clamp(settings.value("player/volume", 90).toInt(), 0, 100);
  session.rate = settings.value("player/rate", 1.0).toFloat();

  const int count = settings.beginReadArray("playlist/resumePositions");
  for (int i = 0; i < count; ++i) {
    settings.setArrayIndex(i);
    const QString path = settings.value("path").toString();
    if (!path.isEmpty()) session.positions.insert(path, settings.value("time", 0).toLongLong());
  }
  settings.endArray();
  return session;
}

void PlayerSession::save(QSettings& settings, const PlaylistModel& videos,
                         const PlaylistModel& images) const {
  saveList(settings, videos, false);
  saveList(settings, images, true);
  settings.setValue("playlist/playMode", int(order));
  settings.setValue("mediaList/imagesActive", imagesActive);
  settings.setValue("media/currentIsImage", currentIsImage);
  settings.setValue("playlist/visible", playlistVisible);
  settings.setValue("player/volume", volume);
  settings.setValue("player/rate", rate);

  settings.beginWriteArray("playlist/resumePositions", int(positions.size()));
  int index = 0;
  for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
    settings.setArrayIndex(index++);
    settings.setValue("path", it.key());
    settings.setValue("time", it.value());
  }
  settings.endArray();
  settings.sync();
}
