#pragma once

#include <memory>
#include <string>
#include <vector>

#include <SFML/Graphics.hpp>

class Layer {
public:
  explicit Layer(std::string name);
  bool enabled = true;
  std::string name;
  sf::Shader* shader = nullptr;
  Layer* mask = nullptr;
  sf::Shader* maskShader = nullptr;

  void clear();
  void addMesh(std::vector<sf::Vertex> vertices, const sf::Texture* texture = nullptr,
               sf::PrimitiveType primitive = sf::PrimitiveType::Triangles);

private:
  friend class LayersManager;

  struct Batch {
    const sf::Texture* texture = nullptr;
    sf::PrimitiveType primitive = sf::PrimitiveType::Triangles;
    std::vector<sf::Vertex> vertices;
    std::unique_ptr<sf::VertexBuffer> buffer;
  };

  void drawGeometry(sf::RenderTarget& target) const;
  std::vector<Batch> batches;
  sf::RenderTexture filtered;
};

class LayersManager {
public:
  void clear();
  Layer* getLayer(const std::string& name);
  bool prepareEffects(sf::Vector2u size, const sf::View& view);
  void draw(sf::RenderTarget& target, const sf::Transform* effectPosition = nullptr) const;

private:
  std::vector<std::unique_ptr<Layer>> layers;
  sf::RenderTexture scratch;
  sf::RenderTexture maskTexture;
};
