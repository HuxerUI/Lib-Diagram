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

// All candidates leave and enter a shape along one of its center axes.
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
  float best = std::numeric_limits<float>::infinity();
  std::vector<Point> path{};

  void Try(std::initializer_list<Point> bends, float penalty = 0) {
    std::vector<Point> points{Center(from)};
    for (Point p : bends)
      if (Distance(points.back(), p) > kTolerance) points.push_back(p);
    if (Distance(points.back(), Center(to)) > kTolerance) points.push_back(Center(to));
    if (points.size() < 2) return;
    const auto first = Anchor(from, points[1]);
    const auto last = Anchor(to, points[points.size() - 2]);
    auto accepts = [](Point side, Point d) {
      return side == Point{} || side.x * d.x + side.y * d.y > 0;
    };
    if (!accepts(exit, first - Center(from)) || !accepts(entry, last - Center(to))) return;
    points.front() = first;
    points.back() = last;
    float cost = penalty + (points.size() - 2) * gap;
    for (std::size_t i = 1; i < points.size(); ++i) {
      const Rect line = Segment(points[i - 1], points[i]);
      if (line.width > kTolerance && line.height > kTolerance) return;
      const float length = line.width + line.height;
      if (length < kTolerance || ((i == 1 || i + 1 == points.size()) && length < gap * .6F)) return;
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

  void Connect(bool returning, bool loop, float offset) {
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
    const float penalty = returning ? 8 * gap : 0;
    if (std::abs(a.x - z.x) < kTolerance || std::abs(a.y - z.y) < kTolerance) Try({}, penalty);
    Try({{a.x, z.y}}, penalty);
    Try({{z.x, a.y}}, penalty);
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

}  // namespace

void RouteGraph(const Graph& graph, std::span<const Rect> nodes, std::span<GraphRoute> routes,
                std::vector<Rect> obstacles, const DiagramLayoutOptions& options) {
  const auto count = static_cast<int>(graph.nodes.size());
  const float gap = std::max(options.font_size, options.edge_spacing);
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
      obstacles.push_back(Pad(nodes[j], options.font_size * .2F));
    }
    auto& route = routes[i];
    const float offset = gap * (1.6F + parallel[std::minmax(a, z)]++);
    Search search{nodes[a], nodes[z], obstacles, used, options.font_size, portSide(a, z), portSide(z, a)};
    search.Connect(route.returning, a == z, offset);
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
    route.points = Rounded(std::move(search.path), options.edge_corner_radius, options.font_size);
  }
}

}  // namespace huxerui::diagram::detail
