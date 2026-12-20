#pragma once

#include <SFML/Graphics/View.hpp>

enum class MapDetail { World, Regional, Local };

class MapCamera {
public:
  void reset(sf::Vector2u worldSize);
  void resize(sf::Vector2u viewportSize);
  bool pan(sf::Vector2f pixels);
  bool zoomAt(float steps, sf::Vector2f pixel);
  bool setDetail(MapDetail detail);
  bool resetView();

  const sf::View& view() const { return camera; }
  float zoom() const { return zoomFactor; }
  MapDetail detail() const;
  bool showsProvinces() const { return zoomFactor >= 2.f; }
  bool showsLocalDetail() const { return zoomFactor >= 4.f; }

private:
  void constrain();
  bool setZoom(float factor, sf::Vector2f pixel);
  sf::Vector2f positionAt(sf::Vector2f pixel) const;

  sf::View camera;
  sf::Vector2f world{1.f, 1.f};
  sf::Vector2f viewport{1.f, 1.f};
  float zoomFactor = 1.f;
};
