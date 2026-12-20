#include "mapgen/TerrainMesh.hpp"

#include <algorithm>
#include <future>
#include <thread>

namespace {
auto& vertices(TerrainBatches& mesh, TerrainLayer layer,
               TerrainTexture texture = TerrainTexture::None) {
  return mesh[static_cast<std::size_t>(layer)][static_cast<std::size_t>(texture)];
}

void appendPolygon(std::vector<sf::Vertex>& out, const std::vector<sf::Vector2f>& points,
                   sf::Color fill, float shift, bool textured,
                   sf::Color stroke = sf::Color::Transparent, float width = 0.f,
                   std::vector<sf::Vertex>* outlines = nullptr) {
  if (points.size() < 3) return;

  sf::Vector2f min = points.front(), max = points.front(), center;
  if (textured || width > 0) {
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
  const auto first = vertex(points.front(), fill);
  for (std::size_t i = 1; i + 1 < points.size(); ++i) {
    out.push_back(first);
    out.push_back(vertex(points[i], fill));
    out.push_back(vertex(points[i + 1], fill));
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
                float shoreOffset) {
  const bool textured = cell.texture != TerrainTexture::None;
  const auto polygon = [&](TerrainLayer layer, sf::Color fill, float shift,
                           sf::Color stroke, float width) {
    auto* outlines = textured ? &vertices(mesh, layer, TerrainTexture::Outline) : nullptr;
    appendPolygon(vertices(mesh, layer, cell.texture), cell.boundary, fill, shift,
                  textured, stroke, width, outlines);
  };
  const auto base = [&](TerrainLayer layer) {
    polygon(layer, cell.fill, cell.elevation, cell.outlineColor, cell.outline);
  };
  if (cell.lake) {
    base(TerrainLayer::Lakes);
  } else if (cell.land) {
    base(TerrainLayer::Land);
    if (cell.texture == TerrainTexture::Forest) base(TerrainLayer::Forest);
    if (softenCoasts) {
      polygon(TerrainLayer::Shore, cell.coastShade, cell.elevation + shoreOffset,
              cell.coast ? sf::Color(54, 29, 13) : cell.outlineColor,
              cell.coast ? 1.5f : cell.outline);
      if (cell.coast) base(TerrainLayer::Water);
    }
  } else {
    base(TerrainLayer::Water);
  }
  const auto overlay = [&](TerrainLayer layer, std::optional<sf::Color> color) {
    if (color) appendPolygon(vertices(mesh, layer), cell.boundary, *color, 0.f, false);
  };
  overlay(TerrainLayer::StateAreas, cell.stateArea);
  overlay(TerrainLayer::Urban, cell.urbanArea);
  overlay(TerrainLayer::Heights, cell.heightOverlay);
  overlay(TerrainLayer::Temperature, cell.temperatureOverlay);
  overlay(TerrainLayer::Humidity, cell.humidityOverlay);
}
}

TerrainBatches buildTerrainMesh(const std::vector<TerrainCell>& cells,
                                bool softenCoasts, float shoreOffset) {
  const auto build = [&](std::size_t begin, std::size_t end) {
    TerrainBatches result;
    for (auto index = begin; index < end; ++index) {
      appendCell(result, cells[index], softenCoasts, shoreOffset);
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
