#include "mapgen/Layers.hpp"

#include <algorithm>
#include <utility>

namespace {
const sf::BlendMode premultiplied{sf::BlendMode::Factor::One,
                                  sf::BlendMode::Factor::OneMinusSrcAlpha};
}

Layer::Layer(std::string name) : name(std::move(name)) {}

void Layer::clear() { batches.clear(); }

void Layer::addMesh(std::vector<sf::Vertex> vertices, const sf::Texture* texture,
                    sf::PrimitiveType primitive) {
  if (vertices.empty()) return;

  Batch batch;
  batch.texture = texture;
  batch.primitive = primitive;
  if (sf::VertexBuffer::isAvailable()) {
    auto buffer = std::make_unique<sf::VertexBuffer>(primitive, sf::VertexBuffer::Usage::Static);
    if (buffer->create(vertices.size()) && buffer->update(vertices.data())) {
      batch.buffer = std::move(buffer);
    }
  }
  if (!batch.buffer) batch.vertices = std::move(vertices);
  batches.push_back(std::move(batch));
}

void Layer::drawGeometry(sf::RenderTarget& target) const {
  for (const auto& batch : batches) {
    sf::RenderStates states(batch.texture);
    states.coordinateType = sf::CoordinateType::Normalized;
    if (batch.buffer) {
      target.draw(*batch.buffer, states);
    } else {
      target.draw(batch.vertices.data(), batch.vertices.size(), batch.primitive, states);
    }
  }
}

void LayersManager::clear() {
  for (auto& layer : layers) layer->clear();
}

bool LayersManager::prepareEffects(sf::Vector2u size, const sf::View& view) {
  const auto needsEffect = [](const auto& layer) {
    return layer->enabled && !layer->batches.empty() && (layer->shader || layer->mask);
  };
  if (std::none_of(layers.begin(), layers.end(), needsEffect)) return true;

  if (scratch.getSize() != size) {
    sf::ContextSettings settings;
    settings.antiAliasingLevel = std::min(4u, sf::RenderTexture::getMaximumAntiAliasingLevel());
    if (!scratch.resize(size, settings) && !scratch.resize(size)) return false;
  }
  scratch.setView(view);

  const Layer* preparedMask = nullptr;
  for (const auto& layer : layers) {
    if (!needsEffect(layer)) continue;

    if (layer->mask && layer->mask != preparedMask) {
      if (maskTexture.getSize() != size && !maskTexture.resize(size)) return false;
      scratch.clear(sf::Color::Transparent);
      layer->mask->drawGeometry(scratch);
      scratch.display();
      maskTexture.draw(sf::Sprite(scratch.getTexture()), sf::BlendNone);
      maskTexture.display();
      preparedMask = layer->mask;
    }

    auto& filtered = layer->filtered;
    if (filtered.getSize() != size && !filtered.resize(size)) return false;
    filtered.setSmooth(true);
    scratch.clear(sf::Color::Transparent);
    layer->drawGeometry(scratch);
    scratch.display();

    sf::RenderStates states(sf::BlendNone);
    if (layer->mask) {
      layer->maskShader->setUniform("mask", maskTexture.getTexture());
      states.shader = layer->maskShader;
    } else {
      states.shader = layer->shader;
    }
    filtered.draw(sf::Sprite(scratch.getTexture()), states);
    filtered.display();
  }
  return true;
}

void LayersManager::draw(sf::RenderTarget& target, const sf::Transform* effectPosition) const {
  for (const auto& layer : layers) {
    if (!layer->enabled || layer->batches.empty()) continue;
    if (effectPosition && (layer->shader || layer->mask) && layer->filtered.getSize().x > 0) {
      sf::RenderStates states(*effectPosition);
      states.blendMode = premultiplied;
      target.draw(sf::Sprite(layer->filtered.getTexture()), states);
    } else {
      layer->drawGeometry(target);
    }
  }
}

Layer* LayersManager::getLayer(const std::string& name) {
  const auto layer = std::find_if(layers.begin(), layers.end(), [&](const auto& item) {
    return item->name == name;
  });
  if (layer != layers.end()) return layer->get();
  return layers.emplace_back(std::make_unique<Layer>(name)).get();
}
