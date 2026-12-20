#include "mapgen/SimulationWindow.hpp"
#include <imgui.h>

#include <cfloat>

SimulationWindow::SimulationWindow(sf::RenderWindow *w, MapGenerator *m)
    : window(w), mapgen(m) {}

void SimulationWindow::draw() {

  ImGui::Text("Total cities count: %zu", mapgen->map->cities.size());
  ImGui::Text("Ports count: %zu",
              std::count_if(mapgen->map->cities.begin(),
                            mapgen->map->cities.end(),
                            [](City *c) { return c->type == PORT; }));
  ImGui::Text("Mines count: %zu",
              std::count_if(mapgen->map->cities.begin(),
                            mapgen->map->cities.end(),
                            [](City *c) { return c->type == MINE; }));
  ImGui::Text("Agro count: %zu",
              std::count_if(mapgen->map->cities.begin(),
                            mapgen->map->cities.end(),
                            [](City *c) { return c->type == AGRO; }));
  ImGui::Text("Forts count: %zu",
              std::count_if(mapgen->map->cities.begin(),
                            mapgen->map->cities.end(),
                            [](City *c) { return c->type == FORT; }));
  const auto locationsOfType = [&](LocationType type) {
    const auto& locations = mapgen->map->roadsideLocations;
    return std::count_if(locations.begin(), locations.end(),
                         [type](const auto& location) { return location->type == type; });
  };
  ImGui::Text("Fishing villages: %zu", std::count_if(mapgen->map->cities.begin(),
      mapgen->map->cities.end(), [](const City* city) { return city->type == FISHERY; }));
  ImGui::Text("Farmsteads: %zu", locationsOfType(FARMSTEAD));
  ImGui::Text("Roadside inns: %zu", locationsOfType(INN));
  ImGui::Text("\n");

  if (ImGui::TreeNode("Economy variables")) {
    if (ImGui::BeginTable("Economy values", 2, ImGuiTableFlags_RowBg)) {
      ImGui::TableSetupColumn("Variable", ImGuiTableColumnFlags_WidthStretch, 2.f);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.f);
      ImGui::TableHeadersRow();
      const auto drawVariable = [](const char* label, float& value, float step,
                                   float low, float high) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushTextWrapPos();
        ImGui::TextUnformatted(label);
        ImGui::PopTextWrapPos();
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::DragFloat("##value", &value, step, low, high);
        ImGui::PopID();
      };
      auto& vars = *mapgen->simulator->vars;
      drawVariable("POPULATION_GROWS", vars.POPULATION_GROWS, 0.01f, 0.01f, 0.5f);
      drawVariable("POPULATION_GROWS_WEALTH_MODIFIER", vars.POPULATION_GROWS_WEALTH_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("PACKAGES_PER_NICE", vars.PACKAGES_PER_NICE, 1.f, 1.f, 1000.f);
      drawVariable("PACKAGES_AGRO_POPULATION_MODIFIER", vars.PACKAGES_AGRO_POPULATION_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("PACKAGES_PER_MINERALS", vars.PACKAGES_PER_MINERALS, 1.f, 1.f, 1000.f);
      drawVariable("PACKAGES_MINERALS_POPULATION_MODIFIER", vars.PACKAGES_MINERALS_POPULATION_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("CONSUME_AGRO_POPULATION_MODIFIER", vars.CONSUME_AGRO_POPULATION_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("CONSUME_MINERALS_POPULATION_MODIFIER", vars.CONSUME_MINERALS_POPULATION_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("CONSUME_AGRO_WEALTH_MODIFIER", vars.CONSUME_AGRO_WEALTH_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("CONSUME_MINERALS_WEALTH_MODIFIER", vars.CONSUME_MINERALS_WEALTH_MODIFIER, 0.01f, 0.01f, 1.f);
      drawVariable("CANT_BUY_AGRO", vars.CANT_BUY_AGRO, 0.01f, 0.01f, 1.f);
      drawVariable("CANT_BUY_MINERALS", vars.CANT_BUY_MINERALS, 0.01f, 0.01f, 1.f);
      drawVariable("MINERALS_POPULATION_PRODUCE", vars.MINERALS_POPULATION_PRODUCE, 0.01f, 0.01f, 1.f);
      drawVariable("AGRO_POPULATION_PRODUCE", vars.AGRO_POPULATION_PRODUCE, 0.01f, 0.01f, 1.f);
      drawVariable("PORT_FEE", vars.PORT_FEE, 0.01f, 0.01f, 1.f);
      drawVariable("PRICE_CORRECTION", vars.PRICE_CORRECTION, 0.01f, 0.01f, 1.f);
      ImGui::EndTable();
    }
    ImGui::TreePop();
  }
  ImGui::Text("\n");

  if (mapgen->simulator->report != nullptr) {
    ImGui::Text("Last simulation report");
    auto report = mapgen->simulator->report;
    auto pop = &report->population;
    if (!pop->empty() && !mapgen->map->cities.empty()) {
      unsigned countriesWithLargeCity = 0;
      ImGui::TextUnformatted("Largest city by country");
      for (const auto* state : mapgen->map->states) {
        const City* largest = nullptr;
        for (const auto* city : mapgen->map->cities) {
          if (city->region->state == state && (!largest || city->population > largest->population)) {
            largest = city;
          }
        }
        if (largest) {
          ImGui::TextWrapped("%s: %s (%d)", state->name.c_str(), largest->name.c_str(),
                             largest->population);
          if (largest->population >= 20000) ++countriesWithLargeCity;
        }
      }
      ImGui::TextWrapped("Cities with 20,000+ residents in %u of %zu countries",
                         countriesWithLargeCity, mapgen->map->states.size());

      char t[1000];
      sprintf(t, "Total: %f\nAvg: %f\nMax: %d\nMin: %d", pop->back(),
              pop->back() / mapgen->map->cities.size(), report->maxPopulation,
              report->minPopulation);
      ImGui::PlotLines(t,
                       [](void *data, int idx) {
                         return ((std::vector<float> *)data)->at(idx) / 1000.f;
                       },
                       (void *)pop, pop->size(), 0.f, "Total Population (k)",
                       pop->front() / 1000.f, pop->back() / 1000.f,
                       ImVec2(0, 100));
    }

    auto w = &mapgen->simulator->report->wealth;
    if (!w->empty() && !mapgen->map->cities.empty()) {
      char tw[1000];
      sprintf(tw, "Total: %f\nAvg: %f\nMax: %f\nMin: %f", w->back(), w->back() / mapgen->map->cities.size(), report->maxWealth, report->minWealth);
      ImGui::PlotLines(tw,
                       [](void *data, int idx) {
                         return ((std::vector<float> *)data)->at(idx);
                       },
                       (void *)w, pop->size(), 0.f, "Total Wealth", w->front(),
                       w->back(), ImVec2(0, 100));
    }
    ImGui::Text("\n");
  }
}
