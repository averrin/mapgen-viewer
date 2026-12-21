#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/Vertex.hpp>

enum class TerrainLayer : std::size_t {
  Water, Shore, Land, Forest, Lakes, StateAreas, Urban, Relief, Heights, Temperature, Humidity, Count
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
  std::optional<sf::Vector2f> shorelineCenter;
};

using TerrainBatches = std::array<
    std::array<std::vector<sf::Vertex>, static_cast<std::size_t>(TerrainTexture::Count)>,
    static_cast<std::size_t>(TerrainLayer::Count)>;

TerrainBatches buildTerrainMesh(const std::vector<TerrainCell>& cells,
                                bool softenCoasts, float shoreOffset,
                                sf::Vector2f reliefWorldSize, std::uint8_t reliefOpacity,
                                bool blendBiomes = false);
sf::Image buildTerrainRelief(sf::Vector2i size, const float* heights, std::size_t stride);
