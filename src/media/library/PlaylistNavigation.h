#pragma once

namespace PlaylistNavigation {
enum class Order { Sequential, RepeatOne, RepeatAll, Shuffle };

// Positions refer to the visible group, independent of source model rows.
int adjacent(int current, int count, Order order, bool forward, bool automatic);
}  // namespace PlaylistNavigation
