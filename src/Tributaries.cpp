#include "mapgen/Tributaries.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <queue>

namespace {
constexpr auto noCell = std::numeric_limits<std::size_t>::max();
using Point = sf::Vector2f;

struct Drain {
  float distance = std::numeric_limits<float>::max();
  std::size_t next = noCell;
  std::size_t outlet = noCell;
  float supply = 0.f;
  unsigned steps = 0;
  bool channel = false;
  bool feedsRiver = false;
};
}

std::vector<SmallStream> buildTributaries(const std::vector<DrainageCell>& cells,
                                         const std::vector<StreamOutlet>& outlets) {
  std::vector<Drain> drains(cells.size());
  float length = 0.f;
  unsigned count = 0;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (!cells[i].land) continue;
    for (const auto adjacent : cells[i].neighbors) {
      if (adjacent <= i || adjacent >= cells.size() || !cells[adjacent].land) continue;
      length += (cells[i].center - cells[adjacent].center).length();
      ++count;
    }
  }
  if (!count || outlets.empty()) return {};
  const float scale = std::max(1.f, length / count);
  using Step = std::pair<float, std::size_t>;
  std::priority_queue<Step, std::vector<Step>, std::greater<Step>> queue;
  for (std::size_t i = 0; i < outlets.size(); ++i) {
    const auto& outlet = outlets[i];
    if (outlet.cell >= cells.size() || !cells[outlet.cell].land) continue;
    auto& drain = drains[outlet.cell];
    const float cost = outlet.river ? 0.f : scale * 1.4f;
    if (cost >= drain.distance) continue;
    drain.distance = cost;
    drain.outlet = i;
    drain.channel = outlet.river;
    drain.feedsRiver = outlet.river;
    queue.emplace(cost, outlet.cell);
  }

  std::vector<std::size_t> order;
  while (!queue.empty()) {
    const auto [cost, from] = queue.top();
    queue.pop();
    if (cost != drains[from].distance) continue;
    order.push_back(from);
    for (const auto to : cells[from].neighbors) {
      if (to >= cells.size() || !cells[to].land || drains[to].outlet != noCell) continue;
      // Route upstream from each mouth. A small elevation tolerance covers noisy cell samples.
      const auto rise = cells[to].height - cells[from].height;
      if (rise < -0.024f) continue;
      const auto distance = (cells[to].center - cells[from].center).length();
      const auto uphillPenalty = 1.f + 36.f * std::max(0.f, -rise);
      const auto next = cost + distance * uphillPenalty;
      if (next >= drains[to].distance) continue;
      drains[to].distance = next;
      drains[to].next = from;
      drains[to].steps = drains[from].steps + 1;
      drains[to].feedsRiver = drains[from].feedsRiver;
      queue.emplace(next, to);
    }
  }

  std::vector<Step> heads;
  for (auto i = order.rbegin(); i != order.rend(); ++i) {
    auto& drain = drains[*i];
    const auto& cell = cells[*i];
    const float moisture = std::clamp(cell.moisture, 0.f, 1.f);
    drain.supply += 0.20f + moisture;
    if (drain.next == noCell) continue;
    const auto rootHeight = cells[drain.next].height;
    drains[drain.next].supply += drain.supply;
    if (drain.steps < 3 || drain.steps > 13 || moisture < 0.12f) continue;
    const float score = std::log1p(drain.supply) + moisture * 1.2f +
                        std::min(5u, drain.steps) * 0.17f +
                        std::max(0.f, cell.height - rootHeight) + (drain.feedsRiver ? 0.6f : 0.f);
    heads.emplace_back(score, *i);
  }
  std::sort(heads.begin(), heads.end(), std::greater<Step>());

  const auto spacing = scale * 1.60f;
  const auto limit = std::max<std::size_t>(1, order.size() / 42);
  std::vector<SmallStream> result;
  std::vector<Point> sources;
  for (const auto& head : heads) {
    const auto source = head.second;
    if (drains[source].channel || std::any_of(sources.begin(), sources.end(), [&](Point point) {
          return (point - cells[source].center).lengthSquared() < spacing * spacing;
        })) continue;
    std::vector<std::size_t> course;
    auto next = source;
    while (!drains[next].channel && drains[next].next != noCell) {
      course.push_back(next);
      next = drains[next].next;
    }
    if (course.size() < 3 || cells[source].height < cells[next].height + 0.014f) continue;
    auto& stream = result.emplace_back();
    stream.width = std::clamp(0.74f + 0.22f * std::log1p(drains[source].supply) +
                              0.055f * course.size(), 0.85f, 2.15f);
    const bool joinsChannel = drains[next].channel;
    stream.tributary = joinsChannel;
    for (const auto cell : course) {
      stream.path.push_back(cells[cell].center);
      drains[cell].channel = true;
    }
    stream.path.push_back(cells[next].center);
    if (!joinsChannel) {
      const auto mouth = outlets[drains[next].outlet].position;
      if ((mouth - stream.path.back()).lengthSquared() > 0.0001f) stream.path.push_back(mouth);
      drains[next].channel = true;
    }
    sources.push_back(cells[source].center);
    if (result.size() >= limit) break;
  }
  return result;
}

std::vector<std::vector<float>> riverChannelWidths(const std::vector<RiverChannel>& channels) {
  using ChannelPoint = std::pair<std::size_t, std::size_t>;
  std::map<std::pair<float, float>, ChannelPoint> downstream;
  std::vector<std::optional<ChannelPoint>> outlets(channels.size());
  std::vector<std::vector<float>> widths(channels.size());
  for (std::size_t i = 0; i < channels.size(); ++i) {
    const auto& path = channels[i].path;
    widths[i].resize(path.size());
    if (path.empty()) continue;
    const auto outlet = downstream.find({path.back().x, path.back().y});
    if (outlet != downstream.end()) outlets[i] = outlet->second;
    for (std::size_t j = 0; j + 1 < path.size(); ++j) {
      downstream.try_emplace({path[j].x, path[j].y}, i, j);
    }
  }

  for (std::size_t i = channels.size(); i-- > 0;) {
    const auto& channel = channels[i];
    auto& profile = widths[i];
    float joinedFlow = 0.f;
    for (std::size_t j = 0; j < profile.size(); ++j) {
      joinedFlow += profile[j];
      const float width = channel.sourceWidth + channel.widening * j / profile.size();
      profile[j] = std::sqrt(width * width + joinedFlow);
    }
    if (outlets[i]) {
      const auto [receiver, point] = *outlets[i];
      widths[receiver][point] += profile.back() * profile.back();
    }
  }
  return widths;
}
