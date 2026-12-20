#include "scene.h"

#include <limits>
#include <map>
#include <set>

namespace huxerui::diagram::detail {
namespace {

struct Cell {
  int x = 0, y = 0;
  auto operator<=>(const Cell&) const = default;
};

Cell Direction(char port) {
  if (port == 'L') return {-1, 0};
  if (port == 'R') return {1, 0};
  if (port == 'T') return {0, -1};
  return {0, 1};
}

// Opposite ports prefer a common row or column. Perpendicular ports add a
// turn. Keep prior placements on cycles and spread competing ports sideways.
std::vector<Cell> Arrange(const Architecture& diagram) {
  struct Neighbor {
    int id;
    Cell step;
  };
  std::vector<std::vector<Neighbor>> adjacent(diagram.services.size());
  for (const auto& link : diagram.links) {
    auto a = Direction(link.start), b = Direction(link.end);
    Cell step{std::clamp(a.x - b.x, -1, 1), std::clamp(a.y - b.y, -1, 1)};
    if (!step.x && !step.y) step = {a.y, a.x};
    adjacent[link.from].push_back({link.to, step});
    adjacent[link.to].push_back({link.from, {-step.x, -step.y}});
  }
  std::vector<Cell> cells(adjacent.size());
  std::vector<bool> seen(cells.size());
  int next = 0;
  for (size_t i = 0; i < cells.size(); ++i) {
    if (seen[i]) continue;
    std::vector<int> queue{static_cast<int>(i)};
    std::set<Cell> occupied{Cell{}};
    seen[i] = true;
    int left = 0, right = 0;
    for (size_t j = 0; j < queue.size(); ++j) {
      const auto id = queue[j];
      const auto pos = cells[id];
      for (auto [target, step] : adjacent[id]) {
        if (seen[target]) continue;
        Cell cell{pos.x + step.x, pos.y + step.y};
        while (occupied.contains(cell)) {
          if (step.x)
            ++cell.y;
          else
            ++cell.x;
        }
        occupied.insert(cell);
        left = std::min(left, cell.x);
        right = std::max(right, cell.x);
        cells[target] = cell;
        seen[target] = true;
        queue.push_back(target);
      }
    }
    for (const int index : queue) cells[index].x += next - left;
    next += right - left + 1;
  }
  return cells;
}

struct Track {
  float size = 0, center = 0;
};

void Space(std::map<int, Track>& tracks, float gap) {
  float pos = 0;
  for (auto& [index, track] : tracks) {
    track.center = pos + track.size / 2;
    pos += track.size + gap;
  }
}

struct Placed {
  Rect bounds;
  Point icon;
  Rect lane;
  float reach = 0, gap = 0;
};

Point Port(const Placed& node, char port) {
  const auto r = node.bounds;
  if (port == 'L') return {node.icon.x - node.reach, node.icon.y};
  if (port == 'R') return {node.icon.x + node.reach, node.icon.y};
  return {node.icon.x, port == 'T' ? node.icon.y - node.reach : r.y + r.height + node.gap};
}

std::vector<Point> Route(const Connection& link, const std::vector<Placed>& nodes) {
  const auto& src = nodes[link.from];
  const auto& dst = nodes[link.to];
  const auto from = Port(src, link.start), to = Port(dst, link.end);
  const auto a = Direction(link.start), b = Direction(link.end);
  const bool sameRow = from.y == to.y, sameCol = from.x == to.x;
  if ((sameRow && a.x == -b.x && a.x * (to.x - from.x) > 0) ||
      (sameCol && a.y == -b.y && a.y * (to.y - from.y) > 0)) {
    const auto segment = Bounds({from, to});
    const bool clear = std::none_of(nodes.begin(), nodes.end(), [&](const Placed& item) {
      return &item != &src && &item != &dst && Pad(segment, 1).Contains(item.icon);
    });
    if (clear) return {from, to};
  }
  auto lane = [](const Placed& node, Cell d) {
    const auto center = Center(node.lane);
    return Point{d.x ? center.x + d.x * node.lane.width / 2 : node.icon.x,
                 d.y ? center.y + d.y * node.lane.height / 2 : node.icon.y};
  };
  const auto u = lane(src, a), v = lane(dst, b);
  std::vector<Point> points{from, u};
  if (link.from == link.to && link.start == link.end) {
    const Point offset{a.y * src.reach, a.x * src.reach};
    points.push_back(u + offset);
    points.push_back(to + offset);
    points.push_back(to);
    return points;
  }
  if (a.x && b.x) {
    const float y = Center(src.lane).y + (dst.icon.y < src.icon.y ? -1 : 1) * src.lane.height / 2;
    if (u.x != v.x || u.y == v.y) {
      points.push_back({u.x, y});
      points.push_back({v.x, y});
    }
  } else if (a.y && b.y) {
    const float x = src.icon.x + (dst.icon.x < src.icon.x ? -1 : 1) * src.lane.width / 2;
    if (u.y != v.y || u.x == v.x) {
      points.push_back({x, u.y});
      points.push_back({x, v.y});
    }
  } else {
    points.push_back(a.x ? Point{u.x, v.y} : Point{v.x, u.y});
  }
  points.push_back(v);
  points.push_back(to);
  points.erase(std::unique(points.begin(), points.end()), points.end());
  return points;
}

struct Ports {
  Point from, to;
};

// Sort each side by the position of the peer. Equal positions keep declaration order.
std::vector<Ports> AssignPorts(const Architecture& diagram, const std::vector<Placed>& nodes, float em) {
  struct Endpoint {
    float axis;
    Point* tip;
  };
  std::vector<Ports> ports(diagram.links.size());
  std::map<std::pair<int, char>, std::vector<Endpoint>> sides;
  auto add = [&](int id, int other, char side, Point& tip) {
    tip = Port(nodes[id], side);
    if (diagram.services[id].icon == Icon::Junction) return;
    const auto peer = nodes[other].icon;
    sides[{id, side}].push_back({Direction(side).x ? peer.y : peer.x, &tip});
  };
  for (std::size_t i = 0; i < ports.size(); ++i) {
    const auto& edge = diagram.links[i];
    add(edge.from, edge.to, edge.start, ports[i].from);
    add(edge.to, edge.from, edge.end, ports[i].to);
  }
  for (auto& [side, ends] : sides) {
    if (ends.size() < 2) continue;
    std::stable_sort(ends.begin(), ends.end(), [](auto a, auto b) { return a.axis < b.axis; });
    const auto center = nodes[side.first].icon;
    const float axis = Direction(side.second).x ? center.y : center.x;
    const auto aligned = std::find_if(ends.begin(), ends.end(), [axis](auto p) { return p.axis == axis; });
    const float span = static_cast<float>(ends.size() - 1);
    // Keep one straight connection centered, even when a second service shares the port.
    const float pivot = aligned == ends.end() ? span / 2 : static_cast<float>(aligned - ends.begin());
    const float step = std::min(em * .85F, em * .9F / std::max(pivot, span - pivot));
    for (std::size_t i = 0; i < ends.size(); ++i) {
      auto& tip = *ends[i].tip;
      (Direction(side.second).x ? tip.y : tip.x) += (static_cast<float>(i) - pivot) * step;
    }
  }
  return ports;
}

Rect StrokeBox(Point a, Point b, float pad) {
  return Pad({std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x), std::abs(a.y - b.y)}, pad);
}

// Candidate tracks are limited to the two endpoint cells and their shared axes.
std::vector<Point> RoutePorts(const Connection& edge, Ports ports, const std::vector<Placed>& nodes,
                              std::span<const Rect> obstacles, std::vector<Rect>& used,
                              const DiagramLayoutOptions& options) {
  const auto [a, z] = ports;
  const float em = options.font_size, pad = options.edge_width / 2;
  const auto start = Direction(edge.start), end = Direction(edge.end);
  const auto delta = [](Cell side) { return Point{static_cast<float>(side.x), static_cast<float>(side.y)}; };
  const Point out = delta(start), in = delta(end);
  const auto dot = [](Point u, Point v) { return u.x * v.x + u.y * v.y; };
  float best = std::numeric_limits<float>::infinity();
  std::vector<Point> path;
  auto consider = [&](std::vector<Point> points) {
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 2 || dot(points[1] - a, out) <= 0 || dot(points[points.size() - 2] - z, in) <= 0)
      return;
    float cost = (points.size() - 2) * em;
    for (std::size_t i = 1; i < points.size(); ++i) {
      const auto u = points[i - 1], v = points[i], d = v - u;
      if ((d.x != 0 && d.y != 0) || (i > 1 && dot(d, u - points[i - 2]) < 0)) return;
      const float length = std::abs(d.x) + std::abs(d.y);
      if (((i == 1 && edge.arrow_start) || (i + 1 == points.size() && edge.arrow_end)) &&
          length < std::clamp(em * .68F, 6.F, 16.F)) return;
      cost += length;
      if (cost >= best) return;
      const Rect stroke = StrokeBox(u, v, pad);
      for (const auto& box : obstacles)
        if (stroke.Intersects(box)) return;
      for (const auto& prior : used)
        if (stroke.Intersects(prior))
          cost += (stroke.width > stroke.height) == (prior.width > prior.height) ? 12 * em : 2 * em;
    }
    if (cost < best) {
      best = cost;
      path = std::move(points);
    }
  };
  consider({a, z});
  if (path.empty() || best > std::abs(a.x - z.x) + std::abs(a.y - z.y)) {
    consider({a, {a.x, z.y}, z});
    consider({a, {z.x, a.y}, z});
    const auto& src = nodes[edge.from].lane;
    const auto& dst = nodes[edge.to].lane;
    const auto lead = std::max(em * 1.25F, 10.F);
    const auto u = a + out * lead, v = z + in * lead;
    consider({a, u, {u.x, v.y}, v, z});
    consider({a, u, {v.x, u.y}, v, z});
    for (float x : {(u.x + v.x) / 2, src.x, src.x + src.width, dst.x, dst.x + dst.width}) {
      consider({a, {x, a.y}, {x, z.y}, z});
      consider({a, u, {x, u.y}, {x, v.y}, v, z});
    }
    for (float y : {(u.y + v.y) / 2, src.y, src.y + src.height, dst.y, dst.y + dst.height}) {
      consider({a, {a.x, y}, {z.x, y}, z});
      consider({a, u, {u.x, y}, {v.x, y}, v, z});
    }
  }
  if (path.empty()) path = Route(edge, nodes);
  for (std::size_t i = 1; i < path.size(); ++i)
    used.push_back(StrokeBox(path[i - 1], path[i], pad + em * .15F));
  return FinishConnector(std::move(path), options);
}

void DrawIcon(Builder& b, Icon icon, Point c, float size) {
  const auto color = b.SeriesColor(icon == Icon::Database || icon == Icon::Disk ? 2
                                   : icon == Icon::Internet                     ? 3
                                                                                : 0);
  const bool layered = b.options.appearance == DiagramAppearance::Layered;
  const auto fill = MixColor(b.palette.node_fill, color, layered ? .24F : .12F);
  const auto stroke = b.options.node_border_width;
  auto line = [&](std::vector<Point> p, bool solid = false) {
    for (auto& pt : p) pt = c + pt * size;
    b.PathLine(std::move(p), color, stroke, false, solid ? std::optional(fill) : std::nullopt);
  };
  auto ring = [&](float y, float width, float height, bool solid) {
    const auto rect = Centered(c + Point{0, y * size}, {size * width, size * height});
    b.PathLine(Ellipse(rect), color, stroke, false, solid ? std::optional(fill) : std::nullopt);
  };
  switch (icon) {
    case Icon::Junction:
      ring(0, 1, 1, true);
      break;
    case Icon::Internet:
      ring(0, .95F, .95F, true);
      ring(0, .44F, .95F, false);
      line({{-.47F, 0}, {.47F, 0}});
      for (float y : {-.25F, .25F}) line({{-.4F, y}, {0, y * .8F}, {.4F, y}});
      break;
    case Icon::Database:
      for (float y : {.33F, .11F, -.11F}) {
        auto arc = Ellipse(Centered(c + Point{0, size * y}, {size * .86F, size * .32F}));
        arc.resize(33);
        arc.push_back(arc.back() - Point{0, size * .22F});
        arc.push_back(arc.front() - Point{0, size * .22F});
        b.PathLine(std::move(arc), color, 1.5F, false, fill);
      }
      ring(-.33F, .86F, .32F, true);
      break;
    case Icon::Disk:
      b.RectBox(Centered(c, {size, size * .8F}), fill, color, size * .12F);
      line({{-.48F, .1F}, {.48F, .1F}});
      line({{.2F, .25F}, {.31F, .25F}});
      break;
    case Icon::Cloud:
      line({{-.32F, .31F},
            {-.44F, .27F},
            {-.5F, .14F},
            {-.47F, 0},
            {-.38F, -.08F},
            {-.29F, -.09F},
            {-.25F, -.23F},
            {-.12F, -.34F},
            {.05F, -.36F},
            {.19F, -.3F},
            {.28F, -.16F},
            {.4F, -.12F},
            {.49F, 0},
            {.49F, .18F},
            {.4F, .29F},
            {.31F, .31F},
            {-.32F, .31F}},
           true);
      break;
    case Icon::Server:
      for (float y : {.12F, -.25F}) {
        line({{-.5F, y},
              {-.12F, y - .18F},
              {.5F, y - .04F},
              {.5F, y + .2F},
              {.12F, y + .38F},
              {-.5F, y + .24F},
              {-.5F, y}},
             true);
        line({{-.5F, y}, {.12F, y + .14F}, {.5F, y - .04F}});
        line({{.12F, y + .14F}, {.12F, y + .38F}});
        line({{-.39F, y + .14F}, {-.3F, y + .16F}});
      }
      break;
  }
}

}  // namespace

void Builder::DrawArchitecture(const Architecture& diagram) {
  const auto& services = diagram.services;
  const bool optimize = options.layout_mode == DiagramLayoutMode::Orthogonal;
  const bool layered = options.appearance == DiagramAppearance::Layered;
  auto cells = Arrange(diagram);
  std::vector<std::vector<int>> members(diagram.groups.size());
  std::vector<int> order;
  int depth = 0;
  for (size_t i = 0; i < services.size(); ++i) {
    int level = 0;
    for (int g = services[i].parent; g >= 0; g = diagram.groups[g].parent) {
      members[g].push_back(static_cast<int>(i));
      ++level;
    }
    depth = std::max(depth, level);
  }
  for (size_t i = 0; i < members.size(); ++i)
    if (!members[i].empty()) order.push_back(static_cast<int>(i));
  std::sort(order.begin(), order.end(), [&](int a, int b) { return members[a].size() > members[b].size(); });

  // Split interleaved columns so each group has a contiguous region. Preserve
  // columns when a group already occupies its own range of rows.
  for (const int g : order) {
    const auto& ids = members[g];
    auto lo = cells[ids.front()], hi = lo;
    for (int id : ids) {
      lo.x = std::min(lo.x, cells[id].x);
      lo.y = std::min(lo.y, cells[id].y);
      hi.x = std::max(hi.x, cells[id].x);
      hi.y = std::max(hi.y, cells[id].y);
    }
    bool intruder = false;
    for (size_t i = 0; i < cells.size(); ++i) {
      const auto p = cells[i];
      if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y &&
          !std::binary_search(ids.begin(), ids.end(), static_cast<int>(i)))
        intruder = true;
    }
    if (intruder) {
      for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].x >= lo.x && !std::binary_search(ids.begin(), ids.end(), static_cast<int>(i)))
          cells[i].x += hi.x - lo.x + 1;
      // Renumber columns after a split to bound coordinates by the service count.
      std::map<int, int> column;
      for (const auto& cell : cells) column[cell.x] = 0;
      int rank = 0;
      for (auto& entry : column) entry.second = rank++;
      for (auto& cell : cells) cell.x = column.at(cell.x);
    }
  }
  std::map<int, Track> columns, rows;
  std::vector<Placed> placed(services.size());
  const float icon = em * 3.F;
  for (size_t i = 0; i < services.size(); ++i) {
    const auto& service = services[i];
    const auto label = Measure(service.label);
    auto& box = placed[i].bounds;
    box = service.icon == Icon::Junction
              ? Rect{0, 0, em * .65F, em * .65F}
              : Rect{0, 0, std::max(icon, label.width), icon + em * .55F + label.height};
    auto& w = columns[cells[i].x].size;
    auto& h = rows[cells[i].y].size;
    w = std::max(w, box.width);
    h = std::max(h, box.height);
  }
  for (int g : order) {
    const float title = Measure(diagram.groups[g].label, true).width + em * 1.7F;
    auto& width = columns[cells[members[g].front()].x].size;
    width = std::max(width, title);
  }
  const float pad = em * 1.1F, title = line_height + em * .45F;
  const float dx = std::max(options.rank_spacing, (2 * depth + (optimize ? 2 : 4)) * pad);
  const float dy = std::max(options.node_spacing, optimize && order.size() == 1 ? 4 * pad :
                                                 2 * pad + depth * (2 * pad + title));
  Space(columns, dx);
  Space(rows, dy);
  for (size_t i = 0; i < services.size(); ++i) {
    auto& p = placed[i];
    const auto col = columns.at(cells[i].x), row = rows.at(cells[i].y);
    p.icon = {col.center, row.center - (row.size - icon) / 2};
    const bool point = services[i].icon == Icon::Junction;
    p.bounds.x = p.icon.x - p.bounds.width / 2;
    p.bounds.y = p.icon.y - (point ? p.bounds.height : icon) / 2;
    p.gap = point ? 0 : em * .45F;
    p.reach = (point ? p.bounds.width : icon) / 2 + p.gap;
    p.lane = Centered({col.center, row.center}, {col.size + dx, row.size + dy});
  }

  std::vector<Rect> frames(diagram.groups.size());
  std::vector<Rect> obstacles, used;
  std::vector<bool> top(services.size());
  if (optimize) {
    for (const auto& link : diagram.links) {
      if (link.start == 'T') top[link.from] = true;
      if (link.end == 'T') top[link.to] = true;
    }
    for (const auto& node : placed) {
      // Leave the side ports accessible even when a service has a very wide caption.
      if (node.gap == 0) {
        obstacles.push_back(Pad(node.bounds, -options.edge_width / 2));
        continue;
      }
      obstacles.push_back(Pad(Centered(node.icon, {icon, icon}), em * .2F));
      const float height = node.bounds.height - icon - em * .55F;
      obstacles.push_back(Pad({node.bounds.x, node.bounds.y + node.bounds.height - height,
                               node.bounds.width, height}, em * .2F));
    }
  }
  // Frame sizes include nested headers even when a parent has just one child.
  for (size_t i = 0; i < placed.size(); ++i) {
    auto r = placed[i].bounds;
    if (top[i]) {
      r.y -= em * 1.8F;
      r.height += em * 1.8F;
    }
    for (int g = services[i].parent; g >= 0; g = diagram.groups[g].parent) {
      const auto heading = Measure(diagram.groups[g].label, true);
      const float extra = std::max(0.F, heading.width + em * 1.7F - r.width);
      r.x -= extra / 2;
      r.width += extra;
      r = Pad(r, pad);
      r.y -= title;
      r.height += title;
      auto& frame = frames[g];
      if (frame.IsEmpty())
        frame = r;
      else
        frame = Bounds({{frame.x, frame.y},
                        {frame.x + frame.width, frame.y + frame.height},
                        {r.x, r.y},
                        {r.x + r.width, r.y + r.height}});
    }
  }
  std::sort(order.begin(), order.end(), [&](int a, int b) { return frames[a].width > frames[b].width; });
  for (int g : order) {
    const auto& group = diagram.groups[g];
    const auto r = frames[g];
    RectBox(r, palette.group_fill, palette.group_border, em * .7F);
    if (layered) Header(r, title + pad * .7F, em * .7F, 1.4F, MixColor(palette.node_fill, palette.accent, .13F));
    const Point pos{r.x + pad, r.y + pad * .6F + title / 2};
    if (optimize)
      obstacles.push_back({pos.x - em * .2F, pos.y - title / 2, Measure(group.label, true).width + 2 * em, title});
    DrawIcon(*this, group.icon, pos + Point{em * .5F, 0}, em);
    Text(group.label, pos + Point{em * 1.55F, 0}, palette.text, true, false, false, true);
    Element({DiagramElementKind::Group, group.id, group.label, r, group.range});
  }
  const auto ports = optimize ? AssignPorts(diagram, placed, em) : std::vector<Ports>{};
  const float width = options.edge_width;
  const float stroke = !optimize && width == DiagramLayoutOptions{}.edge_width ? 1.5F : width;
  const float radius = std::max(5.F, width / 2);
  for (size_t i = 0; i < diagram.links.size(); ++i) {
    const auto& link = diagram.links[i];
    auto path = optimize ? RoutePorts(link, ports[i], placed, obstacles, used, options) : Route(link, placed);
    PathLine(path, palette.edge, stroke);
    if (link.arrow_start) Arrow(path.front(), path[1], Tip::Open, palette.edge, width);
    if (link.arrow_end) Arrow(path.back(), path[path.size() - 2], Tip::Open, palette.edge, width);
    const auto bounds = Pad(Bounds(path), radius);
    Element({DiagramElementKind::Edge, "edge:" + std::to_string(i), {}, bounds, link.range},
            {std::move(path), {}, services[link.from].id, services[link.to].id, 0, {}, radius});
  }
  for (size_t i = 0; i < services.size(); ++i) {
    const auto& node = services[i];
    const auto& p = placed[i];
    const bool point = node.icon == Icon::Junction;
    DrawIcon(*this, node.icon, p.icon, point ? p.bounds.width : icon);
    if (!point)
      Text(node.label, {p.icon.x, p.bounds.y + icon + em * .55F + Measure(node.label).height / 2}, palette.text);
    Element({point ? DiagramElementKind::Junction : DiagramElementKind::Service, node.id, node.label, p.bounds,
             node.range});
  }
}
}  // namespace huxerui::diagram::detail
