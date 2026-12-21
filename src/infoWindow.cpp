#include "mapgen/Administration.hpp"
#include "mapgen/MapGenerator.hpp"
#include "mapgen/Region.hpp"
#include "mapgen/InfoWindow.hpp"
#include "mapgen/Settlements.hpp"
#include <SFML/Graphics/RenderWindow.hpp>
#include <imgui.h>
#include <cstdint>

InfoWindow::InfoWindow(sf::RenderWindow *w) : window(w) {
  
}

void InfoWindow::draw(Region* currentRegion, MapDetail level, const std::vector<Region*>& regions,
                      const Province* province, const LocalFeature* feature) {
  if (!ImGui::Begin("Region info")) {
    ImGui::End();
    return;
  }
  if (!currentRegion) {
    ImGui::TextUnformatted("Hover over the map to inspect it.");
    ImGui::End();
    return;
  }

  if (feature) {
    ImGui::TextUnformatted(feature->name.empty() ? localSiteName(feature->kind) : feature->name.c_str());
    if (!feature->name.empty()) ImGui::TextUnformatted(localSiteName(feature->kind));
    ImGui::TextDisabled("Cell %zu · Feature %zu", feature->parent + 1, feature->ordinal + 1);
    ImGui::Separator();
  }

  const auto* city = level == MapDetail::World ? nullptr : currentRegion->urbanCity;
  const auto* location = currentRegion->location;
  if (city) {
    ImGui::TextUnformatted(city->name.c_str());
    ImGui::Text("%s · %d residents", city->typeName.c_str(), city->population);
    ImGui::Text("Urban cells: %zu", city->builtUp.size());
    if (level == MapDetail::Regional) {
      if (province) ImGui::Text("Province: %s", province->name.c_str());
      ImGui::End();
      return;
    }
  } else if (level != MapDetail::World && location &&
             (location->type == FARMSTEAD || location->type == INN)) {
    ImGui::TextUnformatted(location->name.c_str());
    ImGui::TextUnformatted(location->typeName.c_str());
  }

  Cluster* cluster = currentRegion->cluster;
  if (level != MapDetail::Local) {
    const auto* area = level == MapDetail::World ? currentRegion->megaCluster : cluster;
    const auto* state = currentRegion->state;
    ImGui::TextUnformatted(level == MapDetail::World && state ? "State" :
                           level == MapDetail::World ? "Land or sea area" :
                           province ? "Province" : "Terrain cluster");
    const auto& name = level == MapDetail::World && state ? state->name :
        province ? province->name : area && !area->name.empty() ? area->name : currentRegion->biom.name;
    ImGui::TextUnformatted(name.c_str());
    if (province) ImGui::Text("Country: %s", province->state->name.c_str());
    ImGui::Separator();

    std::size_t settlements = 0;
    std::int64_t population = 0;
    double temperature = 0.;
    double humidity = 0.;
    for (const auto* region : regions) {
      temperature += region->temperature;
      humidity += region->humidity;
      if (region->city) {
        ++settlements;
        population += region->city->population;
      }
    }
    ImGui::Text("Cells: %zu", regions.size());
    ImGui::Text("Settlements: %zu", settlements);
    ImGui::Text("Population: %lld", static_cast<long long>(population));
    if (level == MapDetail::Regional && !regions.empty()) {
      ImGui::Text("Mean humidity: %.2f", humidity / regions.size());
      ImGui::Text("Mean temperature: %.2f", temperature / regions.size());
    }
    ImGui::End();
    return;
  }

  if (!cluster || !currentRegion->megaCluster) {
    ImGui::End();
    return;
  }
  ImGui::Text("Cell: %s", currentRegion->biom.name.c_str());
  if (province) ImGui::Text("Province: %s", province->name.c_str());

  if (ImGui::TreeNode("Region")) {
    ImGui::Text("Is Land: %s", currentRegion->megaCluster->isLand ? "true" : "false");
    ImGui::Text("Biom: %s", currentRegion->biom.name.c_str());
    ImGui::Text("Humidity: %f", currentRegion->humidity);
    ImGui::Text("Temperature: %f", currentRegion->temperature);
    ImGui::Text("\n");
    ImGui::Text("Cluster size: %zu", cluster->regions.size());
    ImGui::Text("Mega Cluster: %s", currentRegion->megaCluster->name.c_str());
    ImGui::Text("State Cluster: %p", currentRegion->stateCluster);
    if (currentRegion->stateCluster != nullptr) {
      auto sc = currentRegion->stateCluster;
      ImGui::Text("State Cluster regions: %zu", sc->regions.size());
      ImGui::Text("Mega Cluster: %s", sc->megaCluster->name.c_str());
      ImGui::Text("State megaCluster regions: %zu", sc->megaCluster->regions.size());
      ImGui::Text("State 4x regions: %zu", 4*sc->regions.size());
      // sc->regions[0]->megaCluster->regions.size() > 4 * sc->regions.size()
    }
    ImGui::Text("State border: %s", currentRegion->stateBorder ? "true" : "false");
    ImGui::Text("Has river: %s", currentRegion->hasRiver ? "true" : "false");
    ImGui::Text("Is border: %s", currentRegion->border ? "true" : "false");
    ImGui::Text("\n");

    ImGui::Text("Site: x:%f y:%f z:%f", currentRegion->site->x,
                currentRegion->site->y,
                currentRegion->getHeight(currentRegion->site));

    if (ImGui::BeginTable("Region points", 3, ImGuiTableFlags_RowBg)) {
      ImGui::TableSetupColumn("X");
      ImGui::TableSetupColumn("Y");
      ImGui::TableSetupColumn("Height");
      ImGui::TableHeadersRow();

      for (auto point : currentRegion->getPoints()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", point->x);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", point->y);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", currentRegion->getHeight(point));
      }
      ImGui::EndTable();
    }
    ImGui::TreePop();
  }

  if (ImGui::TreeNode("Economy")) {
    ImGui::Text("Traffic: %d", currentRegion->traffic);
    ImGui::Text("Minerals: %f", currentRegion->minerals);
    ImGui::Text("Goodness: %f", currentRegion->nice);
    if (currentRegion->fishery > 0.f) ImGui::Text("Fishing: %.0f%%", currentRegion->fishery * 100.f);
    const auto [pasture, game] = ruralResources(*currentRegion);
    if (pasture > 0.f) ImGui::Text("Grazing potential: %.0f%%", pasture * 100.f);
    if (game > 0.f) ImGui::Text("Game habitat: %.0f%%", game * 100.f);

    if (city) ImGui::Text("City wealth: %.2f", city->wealth);
    if (currentRegion->state != nullptr) {
      ImGui::Text("State: %s", currentRegion->state->name.c_str());
      ImGui::Text("State border: %s", currentRegion->stateBorder ? "true" : "false");
    }
    ImGui::TreePop();
  }

  if (ImGui::TreeNode("Location")) {
    if (currentRegion->location != nullptr) {

      ImGui::Text("Name: %s", currentRegion->location->name.c_str());
      ImGui::Text("Type: %s", currentRegion->location->typeName.c_str());

      if (currentRegion->city != nullptr) {
        ImGui::Text("Trade: %d", currentRegion->city->region->traffic);
        ImGui::Text("Population: %d", currentRegion->city->population);
        ImGui::Text("Wealth: %f", currentRegion->city->wealth);
      }
    } else {
      ImGui::Text("No location");
    }

    ImGui::TreePop();
  }

  ImGui::End();
}
