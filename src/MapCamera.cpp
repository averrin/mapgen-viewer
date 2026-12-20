#include "mapgen/MapCamera.hpp"

#include <algorithm>
#include <cmath>

void MapCamera::reset(sf::Vector2u worldSize) {
  world = sf::Vector2f(worldSize);
  zoomFactor = 1.f;
  camera.setCenter(world / 2.f);
  constrain();
}

void MapCamera::resize(sf::Vector2u viewportSize) {
  viewport = {static_cast<float>(std::max(viewportSize.x, 1u)),
              static_cast<float>(std::max(viewportSize.y, 1u))};
  constrain();
}

bool MapCamera::pan(sf::Vector2f pixels) {
  const auto previous = camera.getCenter();
  const auto size = camera.getSize();
  camera.move({pixels.x * size.x / viewport.x, pixels.y * size.y / viewport.y});
  constrain();
  return camera.getCenter() != previous;
}

bool MapCamera::zoomAt(float steps, sf::Vector2f pixel) {
  return setZoom(zoomFactor * std::pow(1.3f, steps), pixel);
}

bool MapCamera::setDetail(MapDetail detail) {
  constexpr float factors[] = {0.77f, 1.3f, 4.5f};
  return setZoom(factors[static_cast<unsigned>(detail)], viewport / 2.f);
}

bool MapCamera::setZoom(float factor, sf::Vector2f pixel) {
  const float next = std::clamp(factor, 0.62f, 9.f);
  if (next == zoomFactor) {
    return false;
  }

  const auto anchor = positionAt(pixel);
  zoomFactor = next;
  constrain();
  camera.move(anchor - positionAt(pixel));
  constrain();
  return true;
}

bool MapCamera::resetView() {
  const bool changed = zoomFactor != 1.f || camera.getCenter() != world / 2.f;
  zoomFactor = 1.f;
  camera.setCenter(world / 2.f);
  constrain();
  return changed;
}

MapDetail MapCamera::detail() const {
  if (zoomFactor < 0.9f) return MapDetail::World;
  if (zoomFactor >= 2.4f) return MapDetail::Local;
  return MapDetail::Regional;
}

void MapCamera::constrain() {
  const float fit = std::max(world.x / viewport.x, world.y / viewport.y);
  const auto size = viewport * (fit / zoomFactor);
  camera.setSize(size);
  const sf::Vector2f margin{std::min(size.x, world.x) / 2.f,
                            std::min(size.y, world.y) / 2.f};
  const auto center = camera.getCenter();
  camera.setCenter({std::clamp(center.x, margin.x, std::max(margin.x, world.x - margin.x)),
                    std::clamp(center.y, margin.y, std::max(margin.y, world.y - margin.y))});
}

sf::Vector2f MapCamera::positionAt(sf::Vector2f pixel) const {
  const auto size = camera.getSize();
  return camera.getCenter() + sf::Vector2f(
      (pixel.x / viewport.x - 0.5f) * size.x,
      (pixel.y / viewport.y - 0.5f) * size.y);
}
