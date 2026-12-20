#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

#include <SFML/Graphics/Vertex.hpp>

enum class TerrainLayer : std::size_t {
  Water, Shore, Land, Forest, Lakes, StateAreas, Urban, Heights, Temperature, Humidity, Count
};
enum class TerrainTexture : std::size_t { None, Forest, Sand, Snow, Prairie, Outline, Count };

struct TerrainCell {
  std::vector<sf::Vector2f> boundary;
  sf::Color fill;
  sf::Color coastShade;
  sf::Color outlineColor;
  float outline = 0.f;
  TerrainTexture texture = TerrainTexture::None;
  float elevation = 0.f;
  bool land = false;
  bool lake = false;
  bool coast = false;
  std::optional<sf::Color> stateArea;
  std::optional<sf::Color> urbanArea;
  std::optional<sf::Color> heightOverlay;
  std::optional<sf::Color> temperatureOverlay;
  std::optional<sf::Color> humidityOverlay;
};

using TerrainBatches = std::array<
    std::array<std::vector<sf::Vertex>, static_cast<std::size_t>(TerrainTexture::Count)>,
    static_cast<std::size_t>(TerrainLayer::Count)>;

TerrainBatches buildTerrainMesh(const std::vector<TerrainCell>& cells,
                                bool softenCoasts, float shoreOffset);
