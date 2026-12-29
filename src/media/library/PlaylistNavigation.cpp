#include "PlaylistNavigation.h"

#include <QRandomGenerator>

namespace PlaylistNavigation {
int adjacent(int current, int count, Order order, bool forward, bool automatic) {
  if (count <= 0) return -1;
  if (current < 0 || current >= count) return forward ? 0 : count - 1;
  if (automatic && order == Order::RepeatOne) return current;
  if (order == Order::Shuffle && count > 1) {
    const int candidate = QRandomGenerator::global()->bounded(count - 1);
    return candidate >= current ? candidate + 1 : candidate;
  }
  const int candidate = current + (forward ? 1 : -1);
  if (automatic && order == Order::Sequential && candidate >= count) return -1;
  if (candidate >= count) return 0;
  return candidate < 0 ? count - 1 : candidate;
}
}  // namespace PlaylistNavigation
