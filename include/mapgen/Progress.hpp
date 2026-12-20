#pragma once

#include <cstddef>
#include <functional>

struct MapProgress {
  const char* stage = "Preparing";
  std::size_t completedPhases = 0;
  std::size_t totalPhases = 1;
  std::size_t completedItems = 0;
  std::size_t totalItems = 0;
};

using MapProgressSink = std::function<void(MapProgress)>;
