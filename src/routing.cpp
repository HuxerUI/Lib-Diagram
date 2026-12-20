#include "scene.h"

#include <limits>

namespace huxerui::diagram::detail {
namespace {

constexpr float kTolerance = .01F;

bool Overlap(Rect a, Rect b) {
  return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

Rect Segment(Point a, Point b) {
  return {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x), std::abs(a.y - b.y)};
}

float Distance(Point a, Point b) {
  return std::abs(a.x - b.x) + std::abs(a.y - b.y);
}

// Use center axes unless a flat face offers a straight connection.
Point Anchor(Rect box, Point toward) {
  const auto c = Center(box);
  if (std::abs(c.x - toward.x) < kTolerance)
    return {c.x, toward.y < c.y ? box.y : box.y + box.height};
  return {toward.x < c.x ? box.x : box.x + box.width, c.y};
}

struct Corridor {
  Rect segment;
  bool horizontal;
};

struct Search {
  Rect from, to;
  const std::vector<Rect>& obstacles;
  const std::vector<Corridor>& used;
  float gap;
  Point exit, entry;
  float marker = 0;
  std::optional<Rect> scope{};
  float best = std::numeric_limits<float>::infinity();
  std::vector<Point> path{};

  void Try(std::initializer_list<Point> bends, float penalty = 0, std::optional<Point> start = {},
           std::optional<Point> finish = {}) {
    std::vector<Point> points{Center(from)};
    for (Point p : bends)
      if (Distance(points.back(), p) > kTolerance) points.push_back(p);
    if (Distance(points.back(), Center(to)) > kTolerance) points.push_back(Center(to));
    if (points.size() < 2) return;
    const auto first = start.value_or(Anchor(from, points.size() == 2 ? finish.value_or(points[1]) : points[1]));
    const auto last = finish.value_or(Anchor(to, points.size() == 2 ? start.value_or(points[0]) :
                                            points[points.size() - 2]));
    auto accepts = [](Point side, Point d) {
      return side == Point{} || side.x * d.x + side.y * d.y > 0;
    };
    if (!accepts(exit, first - Center(from)) || !accepts(entry, last - Center(to))) return;
    points.front() = first;
    points.back() = last;
    if (scope)
      for (Point p : points)
        if (!scope->Contains(p)) return;
    // Count the distances inside the endpoints too. Otherwise a wide shape
    // can make a long detour from its side appear cheaper than a single bend.
    float cost = penalty + (points.size() - 2) * gap +
                 Distance(first, Center(from)) + Distance(last, Center(to));
    for (std::size_t i = 1; i < points.size(); ++i) {
      const Rect line = Segment(points[i - 1], points[i]);
      if (line.width > kTolerance && line.height > kTolerance) return;
      const float length = line.width + line.height;
      if (length < kTolerance || ((i == 1 || i + 1 == points.size()) && length < gap * .6F)) return;
      if (length < (i == 1 ? marker : 0) + (i + 1 == points.size() ? marker : 0)) return;
      if (Overlap(line, Pad(from, -kTolerance)) || Overlap(line, Pad(to, -kTolerance))) return;
      cost += length;
      if (cost >= best) return;
      for (const Rect r : obstacles)
        if (Overlap(line, r)) return;
      for (const auto& other : used) {
        if (!Overlap(Pad(line, 1.F), other.segment)) continue;
        cost += (line.width > kTolerance) == other.horizontal ? 16 * gap : 3 * gap;
      }
    }
    if (cost < best) {
      best = cost;
      path = std::move(points);
    }
  }

  // An actor's shoulder and leg provide separate exits without crossing its name.
  void ActorLink(bool source) {
    const auto actor = source ? from : to;
    const auto peer = source ? to : from;
    const auto a = Center(actor), z = Center(peer);
    const float sign = z.x > a.x ? 1.F : -1.F;
    const bool above = z.y < actor.y + gap * 1.85F;
    const Point anchor{a.x + sign * gap * (above ? .7F : .3F), actor.y + gap * (above ? 1.4F : 2.35F)};
    const float side = z.x - sign * peer.width / 2;
    if ((side - anchor.x) * sign < gap * 1.3F) return;
    const float x = (side + anchor.x) / 2;
    if (source) Try({{x, anchor.y}, {x, z.y}}, -2 * gap, anchor);
    else Try({{x, z.y}, {x, anchor.y}}, -2 * gap, {}, anchor);
  }

  void Connect(bool returning, bool loop, float offset, bool flatStart, bool flatEnd, bool acrossFirst) {
    const Point a = Center(from), z = Center(to);
    const float left = std::min(from.x, to.x) - offset;
    const float right = std::max(from.x + from.width, to.x + to.width) + offset;
    const float top = std::min(from.y, to.y) - offset;
    const float bottom = std::max(from.y + from.height, to.y + to.height) + offset;
    if (loop) {
      for (float x : {right, left})
        for (float y : {bottom, top}) Try({{x, a.y}, {x, y}, {a.x, y}});
      return;
    }
    const float penalty = returning ? 12 * gap : 0;
    // Facing boxes can share a straight track even when their center axes miss each other.
    if (flatStart && flatEnd) {
      const float x = std::max(from.x, to.x), y = std::max(from.y, to.y);
      const float w = std::min(from.x + from.width, to.x + to.width) - x;
      const float h = std::min(from.y + from.height, to.y + to.height) - y;
      if (w >= 2 * gap) {
        const float axis = x + w / 2;
        Try({}, penalty, Point{axis, a.y < z.y ? from.y + from.height : from.y},
            Point{axis, a.y < z.y ? to.y : to.y + to.height});
      }
      if (h >= 2 * gap) {
        const float axis = y + h / 2;
        Try({}, penalty, Point{a.x < z.x ? from.x + from.width : from.x, axis},
            Point{a.x < z.x ? to.x : to.x + to.width, axis});
      }
    }
    if (flatStart && std::abs(a.x - z.x) < from.width / 2 - gap * .4F)
      Try({}, penalty, Point{z.x, a.y < z.y ? from.y + from.height : from.y});
    if (flatStart && std::abs(a.y - z.y) < from.height / 2 - gap * .4F)
      Try({}, penalty, Point{a.x < z.x ? from.x + from.width : from.x, z.y});
    if (flatEnd && std::abs(a.x - z.x) < to.width / 2 - gap * .4F)
      Try({}, penalty, {}, Point{a.x, a.y < z.y ? to.y : to.y + to.height});
    if (flatEnd && std::abs(a.y - z.y) < to.height / 2 - gap * .4F)
      Try({}, penalty, {}, Point{a.x < z.x ? to.x : to.x + to.width, a.y});
    if (std::abs(a.x - z.x) < kTolerance || std::abs(a.y - z.y) < kTolerance) Try({}, penalty);
    const Point across{z.x, a.y}, along{a.x, z.y};
    Try({acrossFirst ? across : along}, penalty);
    Try({acrossFirst ? along : across}, penalty);
    const float midX = (a.x + z.x) / 2, midY = (a.y + z.y) / 2;
    Try({{midX, a.y}, {midX, z.y}}, penalty);
    Try({{a.x, midY}, {z.x, midY}}, penalty);
    for (float y : {bottom, top}) Try({{a.x, y}, {z.x, y}});
    for (float x : {right, left}) Try({{x, a.y}, {x, z.y}});
  }
};

bool Within(const Graph& graph, int node, int group) {
  const int count = static_cast<int>(graph.nodes.size());
  int parent = node < count ? graph.nodes[node].subgraph : node - count;
  for (; parent >= 0; parent = graph.subgraphs[parent].parent)
    if (parent == group) return true;
  return false;
}

// Sample each bend once so all paint backends and hit testing use exactly the same path.
std::vector<Point> Rounded(std::vector<Point> points, float radius, float marker) {
  if (radius == 0 || points.size() < 3) return points;
  std::vector<Point> result{points.front()};
  for (std::size_t i = 1; i + 1 < points.size(); ++i) {
    const auto p = points[i];
    const float a = Distance(points[i - 1], p), b = Distance(points[i + 1], p);
    float r = std::min({radius, a * .5F, b * .5F});
    if (i == 1) r = std::min(r, a - marker);
    if (i + 2 == points.size()) r = std::min(r, b - marker);
    if (r <= kTolerance) {
      result.push_back(p);
      continue;
    }
    const Point u = Unit(points[i - 1] - p) * r, v = Unit(points[i + 1] - p) * r;
    for (int j = 0; j <= 6; ++j) {
      const float t = j / 6.F;
      result.push_back(p + u * ((1 - t) * (1 - t)) + v * (t * t));
    }
  }
  result.push_back(points.back());
  return result;
}

// Reserve endpoints before placing captions. A relationship name can use a
// different segment, but a multiplicity must remain next to its own marker.
void PlaceLabels(Builder& b, const Model& model, std::span<GraphRoute> routes, std::vector<Rect>& occupied) {
  auto fits = [&](Rect box) {
    return std::none_of(occupied.begin(), occupied.end(), [&](Rect r) { return Overlap(box, r); });
  };
  for (std::size_t i = 0; i < routes.size(); ++i) {
    const auto& route = routes[i];
    if (model.graph.edges[i].style == LineStyle::Invisible) continue;
    if (!route.orthogonal) {
      const auto& text = model.graph.edges[i].label;
      if (!text.empty()) occupied.push_back(Pad(Centered(route.label, b.Measure(text)), 3));
      continue;
    }
    const auto& line = route.points;
    for (std::size_t j = 1; j < line.size(); ++j)
      occupied.push_back(Pad(Segment(line[j - 1], line[j]), b.options.edge_width / 2));
    const float extent = model.kind == DiagramType::EntityRelationship ? 2 * b.CardinalityLength() : b.em;
    for (auto p : {line.front(), line.back()}) occupied.push_back(Centered(p, {extent, extent}));
  }
  if (model.kind == DiagramType::Class) {
    for (std::size_t i = 0; i < routes.size(); ++i) {
      auto& route = routes[i];
      if (!route.orthogonal) continue;
      const auto& rel = model.relations.at(i);
      const auto& line = route.points;
      for (int end = 0; end < 2; ++end) {
        const auto& text = end ? rel.cardinalityDst : rel.cardinalitySrc;
        if (text.empty()) continue;
        const auto tip = end ? line.back() : line.front();
        const auto d = Unit((end ? line[line.size() - 2] : line[1]) - tip);
        const bool vertical = std::abs(d.y) > .5F;
        const auto size = b.Measure(text);
        const auto side = vertical ? Point{-size.width / 2 - b.em * .65F, 0} : Point{0, size.height / 2 + b.em * .55F};
        const auto mid = tip + d * (b.em + (vertical ? size.height : size.width) / 2);
        auto box = Pad(Centered(mid + side, size), 2);
        if (!fits(box)) box = Pad(Centered(mid - side, size), 2);
        route.multiplicity[end] = box;
        occupied.push_back(box);
      }
    }
  }
  for (std::size_t i = 0; i < routes.size(); ++i) {
    auto& route = routes[i];
    const auto& text = model.graph.edges[i].label;
    if (!route.orthogonal || text.empty()) continue;
    const auto size = b.Measure(text);
    float best = 0;
    for (std::size_t j = 1; j < route.points.size(); ++j) {
      const auto segment = Segment(route.points[j - 1], route.points[j]);
      const bool horizontal = segment.width > segment.height;
      const float span = horizontal ? segment.width - size.width : segment.height - size.height;
      if (span <= best) continue;
      const float gap = std::max(6.F, 4.F + b.options.edge_width);
      const Point side = horizontal ? Point{0, -size.height / 2 - gap} : Point{size.width / 2 + gap, 0};
      for (auto offset : {side, side * -1.F}) {
        const Point p = Center(segment) + offset;
        if (!fits(Pad(Centered(p, size), 3))) continue;
        best = span;
        route.label = p;
        route.detached = true;
        break;
      }
    }
    occupied.push_back(Pad(Centered(route.label, size), 3));
  }
}

}  // namespace

void RouteGraph(Builder& builder, const Model& model, std::span<const Rect> nodes,
                std::span<GraphRoute> routes, std::vector<Rect>& obstacles) {
  const auto& graph = model.graph;
  const auto& options = builder.options;
  const auto count = static_cast<int>(graph.nodes.size());
  const float gap = std::max(options.font_size, options.edge_spacing);
  const bool entity = model.kind == DiagramType::EntityRelationship;
  const bool flat = entity || model.kind == DiagramType::Requirement;
  const float marker = entity ? builder.CardinalityLength() : 0;
  const auto fixed = obstacles.size();
  auto portSide = [&](int id, int other) -> Point {
    if (id >= count || !IsPort(graph.nodes[id].shape)) return {};
    const int group = graph.nodes[id].subgraph;
    if (group < 0) return {};
    const auto p = Center(nodes[id]);
    const Rect frame = nodes[count + group];
    const float sign = Within(graph, other, group) ? -1.F : 1.F;
    if (std::abs(p.x - frame.x) < kTolerance) return {-sign, 0};
    if (std::abs(p.x - frame.x - frame.width) < kTolerance) return {sign, 0};
    return {0, p.y < Center(frame).y ? -sign : sign};
  };
  std::vector<Corridor> used;
  std::map<std::pair<int, int>, int> parallel;
  for (std::size_t i = 0; i < routes.size(); ++i) {
    const auto& edge = graph.edges[i];
    if (edge.style == LineStyle::Invisible) continue;
    const int a = edge.srcBox >= 0 ? count + edge.srcBox : edge.src;
    const int z = edge.dstBox >= 0 ? count + edge.dstBox : edge.dst;
    obstacles.resize(fixed);
    for (int j = 0; j < static_cast<int>(nodes.size()); ++j) {
      if (j == a || j == z) continue;
      if (j >= count && (Within(graph, a, j - count) || Within(graph, z, j - count))) continue;
      const float clearance = std::max(options.font_size * .2F, (options.edge_width + options.node_border_width) / 2);
      obstacles.push_back(Pad(nodes[j], clearance));
    }
    auto& route = routes[i];
    const float offset = std::max(1.6F * gap, marker + builder.em * .5F) + gap * parallel[std::minmax(a, z)]++;
    Search search{nodes[a], nodes[z], obstacles, used, options.font_size, portSide(a, z), portSide(z, a)};
    search.marker = marker;
    const auto shape = a < count ? graph.nodes[a].shape : NodeShape::Rect;
    const auto target = z < count ? graph.nodes[z].shape : NodeShape::Rect;
    bool acrossFirst = model.kind == DiagramType::Activity && shape == NodeShape::Diamond;
    if (model.kind == DiagramType::UseCase) {
      acrossFirst = !graph.vertical;
      auto torso = [&](Rect& box) {
        const auto name = Rect{box.x, box.y + builder.em * 2.85F, box.width, box.height - builder.em * 2.85F};
        obstacles.push_back(name);
        box.x = Center(box).x - builder.em * .3F;
        box.width = builder.em * .6F;
        box.height = builder.em * 2.7F;
      };
      if (!graph.vertical) {
        if (shape == NodeShape::Actor) torso(search.from);
        if (target == NodeShape::Actor) torso(search.to);
        if (shape == NodeShape::Actor && target != NodeShape::Actor) search.ActorLink(true);
        if (target == NodeShape::Actor && shape != NodeShape::Actor) search.ActorLink(false);
      }
    }
    if (model.kind == DiagramType::State) {
      const int parent = a < count ? graph.nodes[a].subgraph : graph.subgraphs[a - count].parent;
      if (parent >= 0) {
        // State transitions stay in their own composite or concurrent region.
        auto frame = nodes[count + parent];
        const auto& group = graph.subgraphs[parent];
        if (!group.region) {
          const float header = builder.Measure(group.title, true).height + builder.em * 1.5F;
          frame.y += header;
          frame.height -= header;
        }
        search.scope = Pad(frame, kTolerance);
      }
      const bool vertical = parent >= 0 && graph.subgraphs[parent].hasDirection ?
                            graph.subgraphs[parent].vertical : graph.vertical;
      acrossFirst = vertical ? shape == NodeShape::Choice :
                              z < count && graph.nodes[z].shape == NodeShape::Final;
    }
    search.Connect(route.returning, a == z, offset, flat || shape == NodeShape::Component || shape == NodeShape::Bar,
                   flat || target == NodeShape::Bar, acrossFirst);
    if (search.path.empty()) continue;
    route.orthogonal = true;
    float longest = 0;
    for (std::size_t j = 1; j < search.path.size(); ++j) {
      const auto segment = Segment(search.path[j - 1], search.path[j]);
      used.push_back({segment, segment.width > kTolerance});
      if (segment.width + segment.height > longest) {
        longest = segment.width + segment.height;
        route.label = Center(segment);
      }
    }
    route.points = std::move(search.path);
  }
  obstacles.resize(fixed);
}

std::vector<Point> FinishConnector(std::vector<Point> points, const DiagramLayoutOptions& options, float marker) {
  // Coalesce straight runs before rounding. Preserve any change of direction, including reversals.
  std::size_t count = 0;
  for (const auto p : points) {
    if (count && points[count - 1] == p) continue;
    if (count >= 2) {
      const auto a = points[count - 1] - points[count - 2], b = p - points[count - 1];
      if ((a.x == 0 && b.x == 0 && a.y * b.y > 0) || (a.y == 0 && b.y == 0 && a.x * b.x > 0)) --count;
    }
    points[count++] = p;
  }
  points.resize(count);
  if (marker == 0) marker = std::clamp(options.font_size * .68F, 6.F, 16.F) * 1.52F;
  return Rounded(std::move(points), options.edge_corner_radius, marker);
}

void FinishGraphRoutes(Builder& builder, const Model& model, std::span<GraphRoute> routes,
                       std::vector<Rect>& obstacles) {
  PlaceLabels(builder, model, routes, obstacles);
  const float marker = model.kind == DiagramType::EntityRelationship ? builder.CardinalityLength() : 0;
  for (auto& route : routes) {
    if (!route.orthogonal) continue;
    route.points = FinishConnector(std::move(route.points), builder.options, marker);
  }
}

}  // namespace huxerui::diagram::detail
