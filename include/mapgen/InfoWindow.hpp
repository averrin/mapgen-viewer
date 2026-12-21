#pragma once
#include "mapgen/MapCamera.hpp"
#include <SFML/Graphics/RenderWindow.hpp>
#include "mapgen/Region.hpp"
#include "mapgen/LocalDetail.hpp"

struct Province;

class InfoWindow {
public:
  InfoWindow(sf::RenderWindow *w);
  void draw(Region* currentRegion, MapDetail level, const std::vector<Region*>& regions,
            const Province* province, const LocalFeature* feature, unsigned routeDemand);
  sf::RenderWindow *window;
};
