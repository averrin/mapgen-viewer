#include "mapgen/TerrainMesh.hpp"

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <thread>

#include <SFML/System/Vector3.hpp>

namespace {
auto& vertices(TerrainBatches& mesh, TerrainLayer layer,
               TerrainTexture texture = TerrainTexture::None) {
  return mesh[static_cast<std::size_t>(layer)][static_cast<std::size_t>(texture)];
}

struct EdgeColors {
  sf::Color corner;
  sf::Color middle;
};

using BoundaryColors = std::vector<EdgeColors>;

struct ColorAverage {
  unsigned red = 0, green = 0, blue = 0, count = 0;

  void add(sf::Color color) {
    red += color.r;
    green += color.g;
    blue += color.b;
    ++count;
  }

  sf::Color color() const { return sf::Color(red / count, green / count, blue / count); }
};

std::vector<BoundaryColors> biomeTransitions(const std::vector<TerrainCell>& cells) {
  using PointKey = std::pair<float, float>;
  using EdgeKey = std::pair<PointKey, PointKey>;
  const auto point = [](sf::Vector2f p) -> PointKey { return {p.x, p.y}; };
  const auto edge = [&](sf::Vector2f a, sf::Vector2f b) -> EdgeKey {
    const auto first = point(a), second = point(b);
    return std::minmax(first, second);
  };

  std::map<PointKey, ColorAverage> corners;
  std::map<EdgeKey, ColorAverage> edges;
  for (const auto& cell : cells) {
    if (!cell.land || cell.lake || cell.boundary.size() < 3) continue;
    for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
      const auto a = cell.boundary[i];
      const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
      corners[point(a)].add(cell.fill);
      edges[edge(a, b)].add(cell.fill);
    }
  }

  std::vector<BoundaryColors> result(cells.size());
  for (std::size_t index = 0; index < cells.size(); ++index) {
    const auto& cell = cells[index];
    if (!cell.land || cell.lake || cell.boundary.size() < 3) continue;
    auto& colors = result[index];
    colors.reserve(cell.boundary.size());
    bool blended = false;
    for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
      const auto a = cell.boundary[i];
      const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
      const auto corner = corners.at(point(a)).color();
      const auto middle = edges.at(edge(a, b)).color();
      blended |= corner != cell.fill || middle != cell.fill;
      colors.push_back({corner, middle});
    }
    if (!blended) colors.clear();
  }
  return result;
}

void appendPolygon(std::vector<sf::Vertex>& out, const std::vector<sf::Vector2f>& points,
                   sf::Color fill, float shift, bool textured,
                   sf::Color stroke = sf::Color::Transparent, float width = 0.f,
                   std::vector<sf::Vertex>* outlines = nullptr,
                   std::optional<sf::Vector2f> fanCenter = std::nullopt,
                   const BoundaryColors* colors = nullptr) {
  if (points.size() < 3) return;

  sf::Vector2f min = points.front(), max = points.front(), center;
  if (textured || width > 0 || colors) {
    for (const auto point : points) {
      min = {std::min(min.x, point.x), std::min(min.y, point.y)};
      max = {std::max(max.x, point.x), std::max(max.y, point.y)};
      center += point;
    }
    center /= static_cast<float>(points.size());
  }

  const auto span = max - min;
  const auto vertex = [&](sf::Vector2f point, sf::Color color) {
    const auto offset = point - min;
    const sf::Vector2f uv{
        span.x > 0.f ? offset.x / span.x : 0.f,
        span.y > 0.f ? offset.y / span.y : 0.f};
    return sf::Vertex{{point.x, point.y + shift}, color, uv};
  };
  if (colors) {
    const auto anchor = fanCenter.value_or(center);
    const auto core = vertex(anchor, fill);
    const auto inset = [&](sf::Vector2f point) { return vertex(point + (anchor - point) * 0.44f, fill); };
    auto innerA = inset(points.front());
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto next = (i + 1) % points.size();
      const auto a = vertex(points[i], (*colors)[i].corner);
      const auto b = vertex(points[next], (*colors)[next].corner);
      const auto middle = vertex((points[i] + points[next]) / 2.f, (*colors)[i].middle);
      const auto innerB = inset(points[next]);
      out.insert(out.end(), {core, innerA, innerB, innerA, a, middle,
                             innerA, middle, innerB, innerB, middle, b});
      innerA = innerB;
    }
  } else if (fanCenter) {
    const auto first = vertex(*fanCenter, fill);
    for (std::size_t i = 0; i < points.size(); ++i) {
      out.insert(out.end(), {first, vertex(points[i], fill), vertex(points[(i + 1) % points.size()], fill)});
    }
  } else {
    const auto first = vertex(points.front(), fill);
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
      out.insert(out.end(), {first, vertex(points[i], fill), vertex(points[i + 1], fill)});
    }
  }
  if (width <= 0.f) return;
  auto& edgeVertices = outlines ? *outlines : out;

  const auto edgeNormal = [&](sf::Vector2f from, sf::Vector2f to) {
    const auto edge = to - from;
    const auto length = edge.length();
    if (length == 0.f) return sf::Vector2f{};
    sf::Vector2f normal{edge.y / length, -edge.x / length};
    return normal.dot(center - from) > 0.f ? -normal : normal;
  };
  const auto outer = [&](std::size_t i) {
    const auto n = points.size();
    const auto point = points[i];
    const auto before = edgeNormal(points[(i + n - 1) % n], point);
    const auto after = edgeNormal(point, points[(i + 1) % n]);
    return point + (before + after) * (width / std::max(0.25f, 1.f + before.dot(after)));
  };
  auto outerPoint = outer(0);
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto next = (i + 1) % points.size();
    const auto nextOuter = outer(next);
    const auto a = vertex(points[i], stroke);
    const auto b = vertex(points[next], stroke);
    const auto c = vertex(nextOuter, stroke);
    const auto d = vertex(outerPoint, stroke);
    edgeVertices.insert(edgeVertices.end(), {a, b, c, a, c, d});
    outerPoint = nextOuter;
  }
}

void appendCell(TerrainBatches& mesh, const TerrainCell& cell, bool softenCoasts,
                float shoreOffset, sf::Vector2f reliefWorldSize, std::uint8_t reliefOpacity,
                const BoundaryColors* colors) {
  const bool textured = cell.texture != TerrainTexture::None;
  const auto polygon = [&](TerrainLayer layer, sf::Color fill, float shift,
                           sf::Color stroke, float width, const BoundaryColors* edgeColors = nullptr) {
    auto* outlines = textured ? &vertices(mesh, layer, TerrainTexture::Outline) : nullptr;
    appendPolygon(vertices(mesh, layer, cell.texture), cell.boundary, fill, shift,
                  textured, stroke, width, outlines, cell.shorelineCenter, edgeColors);
  };
  const auto base = [&](TerrainLayer layer) {
    polygon(layer, cell.fill, cell.elevation, cell.outlineColor, cell.outline, colors);
  };
  if (cell.land && !cell.lake) {
    base(TerrainLayer::Land);
    if (reliefOpacity) {
      auto& relief = vertices(mesh, TerrainLayer::Relief);
      const auto begin = relief.size();
      const auto shade = [&](sf::Color color) {
        const float luminance = (0.2126f * color.r + 0.7152f * color.g + 0.0722f * color.b) / 255.f;
        const auto opacity = static_cast<std::uint8_t>(std::lround(reliefOpacity * (0.76f + 0.24f * luminance)));
        return sf::Color(255, 255, 255, opacity);
      };
      BoundaryColors edgeShades;
      if (colors) {
        edgeShades.reserve(colors->size());
        for (const auto& [corner, middle] : *colors) edgeShades.push_back({shade(corner), shade(middle)});
      }
      appendPolygon(relief, cell.boundary, shade(cell.fill), 0.f, false, sf::Color::Transparent, 0.f,
                    nullptr, cell.shorelineCenter, colors ? &edgeShades : nullptr);
      for (auto i = begin; i < relief.size(); ++i) {
        const auto point = relief[i].position;
        relief[i].texCoords = {point.x / reliefWorldSize.x, point.y / reliefWorldSize.y};
      }
    }
    if (cell.texture == TerrainTexture::Forest) base(TerrainLayer::Forest);
    if (softenCoasts) {
      polygon(TerrainLayer::Shore, cell.coastShade, cell.elevation + shoreOffset,
              cell.coast ? sf::Color(54, 29, 13) : cell.outlineColor,
              cell.coast ? 1.5f : cell.outline);
      if (cell.coast) base(TerrainLayer::Water);
    }
  } else if (!cell.lake) {
    base(TerrainLayer::Water);
  }
  const auto overlay = [&](TerrainLayer layer, std::optional<sf::Color> color) {
    if (color) appendPolygon(vertices(mesh, layer), cell.boundary, *color, 0.f, false,
                             sf::Color::Transparent, 0.f, nullptr, cell.shorelineCenter);
  };
  overlay(TerrainLayer::StateAreas, cell.stateArea);
  overlay(TerrainLayer::Urban, cell.urbanArea);
  overlay(TerrainLayer::Heights, cell.heightOverlay);
  overlay(TerrainLayer::Temperature, cell.temperatureOverlay);
  overlay(TerrainLayer::Humidity, cell.humidityOverlay);
}
}

TerrainBatches buildTerrainMesh(const std::vector<TerrainCell>& cells,
                                bool softenCoasts, float shoreOffset,
                                sf::Vector2f reliefWorldSize, std::uint8_t reliefOpacity,
                                bool blendBiomes) {
  const auto transitions = blendBiomes ? biomeTransitions(cells) : std::vector<BoundaryColors>{};
  const auto build = [&](std::size_t begin, std::size_t end) {
    TerrainBatches result;
    for (auto index = begin; index < end; ++index) {
      const auto* colors = blendBiomes && !transitions[index].empty() ? &transitions[index] : nullptr;
      appendCell(result, cells[index], softenCoasts, shoreOffset, reliefWorldSize, reliefOpacity, colors);
    }
    return result;
  };

  const auto available = std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
  const auto workers = std::min<std::size_t>(available, (cells.size() + 1023) / 1024);
  if (workers < 2) return build(0, cells.size());

  std::vector<std::future<TerrainBatches>> tasks;
  for (std::size_t worker = 1; worker < workers; ++worker) {
    tasks.push_back(std::async(std::launch::async, build, cells.size() * worker / workers,
                                  cells.size() * (worker + 1) / workers));
  }
  auto merged = build(0, cells.size() / workers);
  for (auto& task : tasks) {
    auto part = task.get();
    for (std::size_t layer = 0; layer < merged.size(); ++layer) {
      for (std::size_t material = 0; material < merged[layer].size(); ++material) {
        auto& dst = merged[layer][material];
        auto& src = part[layer][material];
        dst.insert(dst.end(), src.begin(), src.end());
      }
    }
  }
  return merged;
}

sf::Image buildTerrainRelief(sf::Vector2i size, const float* heights, std::size_t stride) {
  constexpr float maxTextureSide = 1024.f;
  const auto scale = std::min(1.f, maxTextureSide / std::max(size.x, size.y));
  const sf::Vector2u pixels{std::max(1u, static_cast<unsigned>(std::lround(size.x * scale))),
                            std::max(1u, static_cast<unsigned>(std::lround(size.y * scale)))};
  std::vector<std::uint8_t> image(static_cast<std::size_t>(pixels.x) * pixels.y * 4);
  const auto height = [&](int x, int y) {
    return heights[std::clamp(y, 0, size.y - 1) * stride + std::clamp(x, 0, size.x - 1)];
  };
  const auto smooth = [](float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
  };

  const auto span = std::min(size.x, size.y);
  const auto fine = std::max(1, static_cast<int>(std::lround(span * 0.0035f)));
  const auto broad = std::max(2, static_cast<int>(std::lround(span * 0.014f)));
  const auto gradient = [&](int x, int y, int radius) {
    return sf::Vector2f{height(x + radius, y) - height(x - radius, y),
                       height(x, y + radius) - height(x, y - radius)} / (2.f * radius);
  };
  constexpr sf::Vector3f sun{-0.57f, -0.57f, 0.592f};
  for (unsigned y = 0; y < pixels.y; ++y) {
    const auto sampleY = static_cast<int>((y + 0.5f) * size.y / pixels.y);
    for (unsigned x = 0; x < pixels.x; ++x) {
      const auto sampleX = static_cast<int>((x + 0.5f) * size.x / pixels.x);
      const auto grade = (gradient(sampleX, sampleY, fine) * 0.58f +
                          gradient(sampleX, sampleY, broad) * 0.42f) * (span * 0.23f);
      const float elevation = height(sampleX, sampleY);
      const float upland = smooth((elevation - 0.24f) / 0.57f);
      const sf::Vector3f normal{-grade.x, -grade.y, 1.f};
      const float light = std::max(0.f, normal.dot(sun) / normal.length()) - sun.z;
      const float shade = std::clamp(0.104f - light * 0.57f - upland * 0.066f, 0.f, 0.37f);
      const float coast = 0.58f + 0.42f * smooth((elevation - 0.045f) / 0.19f);
      const auto offset = (static_cast<std::size_t>(y) * pixels.x + x) * 4;
      // Black with variable alpha multiplies the underlying color without tinting it.
      image[offset + 3] = static_cast<std::uint8_t>(std::lround(shade * coast * 255.f));
    }
  }
  return sf::Image(pixels, image.data());
}
