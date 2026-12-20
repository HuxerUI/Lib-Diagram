#include "scene.h"

#include <map>
#include <set>

namespace huxerui::diagram::detail {
namespace {

// Rank in process order. Adjacent lanes can hand off work at the same depth, but
// each lane reserves a separate slot for every activity assigned to it.
std::vector<int> Ranks(const Graph& graph) {
  const auto n = graph.nodes.size();
  std::vector<int> ranks(n), next(graph.subgraphs.size()), incoming(n);
  std::vector<std::vector<int>> outgoing(n);
  for (const auto& e : graph.edges) {
    ++incoming[e.dst];
    outgoing[e.src].push_back(e.dst);
  }
  std::set<int> ready;
  for (std::size_t i = 0; i < n; ++i)
    if (!incoming[i]) ready.insert(static_cast<int>(i));
  for (std::size_t step = 0; step < n; ++step) {
    // Break a cycle at its earliest remaining declaration. Edges to an already
    // placed activity use a return track outside the lanes.
    if (ready.empty()) {
      auto first = std::find_if(incoming.begin(), incoming.end(), [](int value) { return value > 0; });
      ready.insert(static_cast<int>(first - incoming.begin()));
    }
    const int u = *ready.begin();
    ready.erase(ready.begin());
    incoming[u] = -1;
    const int lane = graph.nodes[u].subgraph;
    ranks[u] = std::max(ranks[u], next[lane]);
    next[lane] = ranks[u] + 1;
    for (int v : outgoing[u]) {
      if (incoming[v] < 0) continue;
      const bool neighbor = std::abs(graph.nodes[v].subgraph - lane) == 1;
      ranks[v] = std::max(ranks[v], ranks[u] + (neighbor ? 0 : 1));
      if (--incoming[v] == 0) ready.insert(v);
    }
  }
  return ranks;
}

enum class Run { Across, Forward, Handoff, Merge, Outside };

struct Track {
  Run run = Run::Forward;
  float exit = 0, entry = 0, outside = 0;
};

struct ReturnSpan {
  int first, last;
  float width;
  std::size_t edge;
};

// A track can be reused after its last occupied gap. The widest caption determines its width.
void AssignTracks(std::vector<ReturnSpan>& spans, std::vector<Track>& tracks) {
  std::stable_sort(spans.begin(), spans.end(), [](auto a, auto b) { return a.first < b.first; });
  std::multimap<int, std::size_t> ends;
  std::vector<float> widths;
  std::vector<std::size_t> slots;
  for (const auto& span : spans) {
    auto slot = widths.size();
    if (!ends.empty() && ends.begin()->first < span.first) {
      slot = ends.begin()->second;
      ends.erase(ends.begin());
    } else {
      widths.push_back(0);
    }
    ends.emplace(span.last, slot);
    widths[slot] = std::max(widths[slot], span.width);
    slots.push_back(slot);
  }
  float offset = 0;
  for (auto& width : widths) {
    const float center = offset + width / 2;
    offset += width;
    width = center;
  }
  for (std::size_t i = 0; i < spans.size(); ++i) tracks[spans[i].edge].outside = widths[slots[i]];
}

}  // namespace

Color Builder::LaneColor(std::size_t index) const {
  constexpr std::size_t order[] = {0, 3, 2, 1};
  return SeriesColor(order[index % 4]);
}

void Builder::PlaceSwimlanes(const Graph& graph, std::span<Rect> nodes, std::span<GraphRoute> routes) {
  const bool optimize = options.layout_mode == DiagramLayoutMode::Orthogonal &&
                        SupportsLayoutMode(scene.document, options.layout_mode);
  const bool layered = graph_style && options.appearance == DiagramAppearance::Layered;
  const auto ranks = Ranks(graph);
  const auto count = graph.subgraphs.size();
  const int rows = *std::max_element(ranks.begin(), ranks.end()) + 1;
  const float pad = em * 1.1F;
  const float gutter = std::max(em * .55F, options.node_spacing * .24F);
  const float spacing = std::max(em * .65F, options.edge_spacing);
  const auto axes = [&](float x, float y) { return graph.vertical ? Point{x, y} : Point{y, x}; };
  auto measure = [&](std::string_view text, bool bold = false) {
    const auto size = Measure(text, bold);
    return axes(size.width, size.height);
  };

  float header = 0;
  std::vector<float> span(count), depth(rows);
  for (std::size_t i = 0; i < count; ++i) {
    const auto s = measure(graph.subgraphs[i].title, true);
    span[i] = s.x + 2 * pad;
    header = std::max(header, s.y + 1.35F * em);
  }
  std::vector<Point> extent;
  for (std::size_t i = 0; i < ranks.size(); ++i) {
    const auto lane = graph.nodes[i].subgraph;
    const auto size = axes(nodes[i].width, nodes[i].height);
    extent.push_back(size);
    span[lane] = std::max(span[lane], size.x + 2 * pad);
    depth[ranks[i]] = std::max(depth[ranks[i]], size.y);
  }

  // Reserve space before positioning the nodes. The first and last gaps also
  // accept return paths, keeping every connector out of the heading strip.
  std::vector<float> gaps(rows + 1, 0.F);
  const auto reserve = [&](int gap, float height) {
    const float band = std::max(spacing, height + spacing * .5F);
    gaps[gap] += band;
    return gaps[gap] - band / 2;
  };
  std::vector<Track> tracks(graph.edges.size());
  std::vector<ReturnSpan> returns;
  std::set<std::pair<int, int>> direct;
  std::set<std::pair<int, int>> occupied;
  if (optimize && graph.lanes)
    for (std::size_t i = 0; i < ranks.size(); ++i) occupied.emplace(graph.nodes[i].subgraph, ranks[i]);
  float outside = 0;
  for (std::size_t i = 0; i < graph.edges.size(); ++i) {
    const auto& edge = graph.edges[i];
    if (edge.style == LineStyle::Invisible) continue;
    const int a = edge.src, b = edge.dst;
    const int u = graph.nodes[a].subgraph, v = graph.nodes[b].subgraph;
    const int start = ranks[a], finish = ranks[b];
    const auto label = edge.label.empty() ? Point{} : measure(edge.label);
    auto& track = tracks[i];
    const bool first = direct.insert(std::minmax(a, b)).second;
    if (first && start == finish && std::abs(u - v) == 1) {
      track.run = Run::Across;
      const float need = label.x + 2 * pad + spacing;
      const float available = (span[u] - extent[a].x + span[v] - extent[b].x) / 2 + gutter;
      const float extra = std::max(0.F, need - available);
      span[u] += extra;
      span[v] += extra;
      depth[start] = std::max(depth[start], label.y + spacing);
    } else if (first && finish == start + 1 && u == v) {
      track.run = Run::Forward;
      track.exit = reserve(finish, label.y + 6);
      span[u] = std::max(span[u], label.x + 2 * pad);
    } else if (optimize && graph.lanes && first && finish == start + 1 && std::abs(u - v) == 1 &&
               (graph.nodes[b].shape == NodeShape::Choice || graph.nodes[b].shape == NodeShape::Bar) &&
               !occupied.contains({u, finish}) && edge.label.empty()) {
      // Enter a merge from the branch's own side when the adjacent lane slot is free.
      track.run = Run::Merge;
    } else if (first && finish == start + 1 && u != v) {
      track.run = Run::Handoff;
      track.exit = reserve(finish, label.y + 6);
      const auto extra = std::max(0.F, label.x + 2 * pad - (span[u] + span[v]) / 2);
      span[u] += extra;
      span[v] += extra;
    } else {
      track.run = Run::Outside;
      track.exit = reserve(start + 1, 0);
      track.entry = reserve(finish, 0);
      const float band = label.x + 2 * spacing;
      if (optimize) {
        returns.push_back({std::min(start + 1, finish), std::max(start + 1, finish), band, i});
      } else {
        track.outside = outside + band / 2;
        outside += band;
      }
    }
  }
  AssignTracks(returns, tracks);

  std::vector<float> centers(count), levels(rows), channels(rows + 1);
  float width = 0, length = header;
  for (std::size_t lane = 0; lane < count; ++lane) {
    centers[lane] = width + span[lane] / 2;
    width += span[lane] + gutter;
  }
  width -= gutter;
  for (int i = 0; i <= rows; ++i) {
    const auto gap = i == 0 || i == rows ? pad + gaps[i] : std::max(options.rank_spacing, gaps[i] + 2 * pad);
    channels[i] = length + (gap - gaps[i]) / 2;
    length += gap;
    if (i < rows) {
      levels[i] = length + depth[i] / 2;
      length += depth[i];
    }
  }
  const auto position = [&](float cross, float along) {
    return axes(cross, graph.reversed ? header + length - along : along);
  };
  for (std::size_t lane = 0; lane < count; ++lane) {
    const auto& group = graph.subgraphs[lane];
    const auto tint = LaneColor(lane);
    const auto base = palette.background.value_or(layered ? LabelInk(palette.text) : palette.node_fill);
    const auto frame = axes(span[lane], length), title = axes(span[lane], header);
    const Rect box = Centered(axes(centers[lane], length / 2), {frame.x, frame.y});
    const Rect heading = Centered(axes(centers[lane], header / 2), {title.x, title.y});
    nodes[graph.nodes.size() + lane] = heading;
    RectBox(box, MixColor(base, tint, .04F), MixColor(base, tint, layered ? .3F : .46F), em * .55F, 1.F);
    RectBox(heading, MixColor(base, tint, layered ? .2F : .16F), MixColor(base, tint, .46F), em * .55F, 1.F);
    Text(group.title, Center(heading), MixColor(tint, palette.text, .48F), true);
    Element({DiagramElementKind::Group, group.id, group.title, heading, group.range});
  }
  std::vector<Point> center;
  for (std::size_t i = 0; i < ranks.size(); ++i) {
    const auto x = centers[graph.nodes[i].subgraph], y = levels[ranks[i]];
    center.push_back({x, y});
    nodes[i] = Centered(position(x, y), {nodes[i].width, nodes[i].height});
  }

  for (std::size_t i = 0; i < graph.edges.size(); ++i) {
    const auto& edge = graph.edges[i];
    if (edge.style == LineStyle::Invisible) continue;
    const int a = edge.src, b = edge.dst;
    const auto u = center[a], v = center[b];
    const auto track = tracks[i];
    auto& route = routes[i];
    route.returning = ranks[b] < ranks[a] || a == b;
    if (track.run == Run::Across) {
      const float sign = u.x < v.x ? 1.F : -1.F;
      const float left = u.x + sign * extent[a].x / 2, right = v.x - sign * extent[b].x / 2;
      route.points = {position(left, u.y), position(right, v.y)};
      route.label = position((left + right) / 2, u.y);
      continue;
    }
    const float exit = channels[ranks[a] + 1] + track.exit;
    const auto start = position(u.x, u.y + extent[a].y / 2);
    const auto finish = position(v.x, v.y - extent[b].y / 2);
    if (track.run == Run::Forward) {
      route.points = {start, finish};
      route.label = position(u.x, exit);
    } else if (track.run == Run::Merge) {
      const float side = v.x + (u.x < v.x ? -1.F : 1.F) * extent[b].x / 2;
      route.points = {start, position(u.x, v.y), position(side, v.y)};
    } else if (track.run == Run::Handoff) {
      route.points = {start, position(u.x, exit), position(v.x, exit), finish};
      route.label = position((u.x + v.x) / 2, exit);
    } else {
      const float entry = channels[ranks[b]] + track.entry, side = width + track.outside;
      route.points = {start, position(u.x, exit), position(side, exit), position(side, entry),
                      position(v.x, entry), finish};
      route.label = position(side, (exit + entry) / 2);
    }
  }
}

}  // namespace huxerui::diagram::detail
