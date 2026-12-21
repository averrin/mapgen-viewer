#pragma once

#include <algorithm>
#include <cmath>

struct MapDensity {
  static constexpr int normal = 100;
  static constexpr int maximum = 500;

  int travelers = normal;
  int boats = normal;
  int vegetation = normal;
};

inline unsigned densityCount(unsigned count, int percent) {
  return (count * std::clamp(percent, 0, MapDensity::maximum) + MapDensity::normal / 2) / MapDensity::normal;
}

inline float landTrafficScale(int percent) {
  return std::clamp(percent, 0, MapDensity::maximum) * 1.2f / MapDensity::normal;
}

inline unsigned landTravelerCount(unsigned count, int percent) {
  return static_cast<unsigned>(std::lround(count * landTrafficScale(percent)));
}
