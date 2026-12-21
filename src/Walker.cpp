#include "mapgen/Walker.hpp"

#include <algorithm>
#include <cmath>

Walker::Walker(const std::vector<sf::Vector2f>& route, bool reverse, bool bySea) : bySea(bySea) {
  path.reserve(route.size());
  for (const auto position : route) {
    const float distance = path.empty() ? 0.f :
        path.back().distance + (position - path.back().position).length();
    if (path.empty() || distance > path.back().distance) {
      path.push_back({position, distance});
    }
  }

  shape.setOrigin({shape.getRadius(), shape.getRadius()});
  shape.setFillColor(sf::Color(225, 225, 190));
  shape.setOutlineColor(sf::Color(40, 32, 24));
  shape.setOutlineThickness(0.85f);
  if (!path.empty()) {
    progress = path.back().distance * (reverse ? 1.65f : 0.35f);
    advance(0.f);
  }
}

void Walker::advance(float seconds, float speed) {
  if (path.size() < 2) {
    if (!path.empty()) {
      shape.setPosition(path.front().position);
    }
    return;
  }

  const float length = path.back().distance;
  progress = std::fmod(progress + speed * seconds, 2.f * length);
  const float distance = progress > length ? 2.f * length - progress : progress;
  const auto end = std::lower_bound(path.begin() + 1, path.end(), distance,
      [](const Waypoint& point, float value) { return point.distance < value; });
  if (end == path.end()) {
    shape.setPosition(path.back().position);
    return;
  }
  const auto& start = *(end - 1);
  const float amount = (distance - start.distance) / (end->distance - start.distance);
  shape.setPosition(start.position + (end->position - start.position) * amount);
}
