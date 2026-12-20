#include "scene.h"
#include "dagre/dagre.h"

#include <stdexcept>

namespace huxerui::diagram::detail {
namespace {

namespace dagre = engine::dagre;

bool UsesLanes(const Model& model) {
  return model.kind == DiagramType::Swimlane || model.graph.lanes;
}

bool Vertical(const Graph& graph, int scope) {
  if (scope >= 0 && graph.subgraphs[scope].hasDirection) return graph.subgraphs[scope].vertical;
  return graph.vertical;
}

Size NodeSize(Builder& b, const Graph& graph, const Node& n) {
  const float em = b.em;
  if (n.requirement) return b.MeasureRequirement(n);
  if (n.shape == NodeShape::Entity) return b.MeasureEntity(n);
  if (n.shape == NodeShape::Initial) return {em * 1.15F, em * 1.15F};
  if (n.shape == NodeShape::Final) return {em * 1.6F, em * 1.6F};
  if (n.shape == NodeShape::Choice) return {em * 2.F, em * 2.F};
  if (n.shape == NodeShape::Bar)
    return Vertical(graph, n.subgraph) ? Size{em * 5, em * 0.55F} : Size{em * 0.55F, em * 5};
  if (!n.compartments.empty()) {
    Size s{em * 6, 0};
    for (const auto& part : n.compartments) {
      s.height += em * 0.9F;
      const bool heading = &part == &n.compartments.front();
      for (const auto& line : part) {
        const Size text = b.Measure(line.text, heading, line.isAbstract);
        s.width = std::max(s.width, text.width + em * 2);
        s.height += text.height;
      }
    }
    return s;
  }
  auto s = b.Measure(n.label);
  if (IsPort(n.shape)) return {s.width + 1.3F * em, s.height + .55F * em};
  s.width = std::max(s.width + em * 2.2F, em * 4);
  s.height += em * 1.35F;
  switch (n.shape) {
    case NodeShape::Component:
      return {s.width + em * 1.9F, std::max(s.height, em * 3.F)};
    case NodeShape::Interface: {
      const float diameter = std::max(s.width, s.height);
      return {diameter, diameter};
    }
    case NodeShape::Actor:
      return {s.width - em, s.height + em * 2.1F};
    case NodeShape::UseCase:
      return {s.width * 1.24F, s.height * 1.2F};
    case NodeShape::DoubleCircle:
    case NodeShape::Circle: {
      const float d = std::max(s.width, s.height) + em * 0.45F;
      return {d, d};
    }
    case NodeShape::Diamond:
      return {s.width * 1.42F, s.height * 1.8F};
    case NodeShape::Cylinder:
      s.height += em;
      break;
    case NodeShape::Subroutine:
    case NodeShape::Hexagon:
    case NodeShape::Stadium:
    case NodeShape::Trapezoid:
    case NodeShape::TrapezoidAlt:
    case NodeShape::Parallelogram:
    case NodeShape::ParallelogramAlt:
    case NodeShape::Asymmetric:
      s.width += em;
      break;
    default:
      break;
  }
  return s;
}

// Each group is solved in its own coordinates, then placed as a rectangular node
// in the surrounding graph. An edge is routed at its nearest common scope.
class Placement {
public:
  Placement(Builder& builder, const Model& model)
      : b(builder), g(model.graph), nodes(g.nodes.size() + g.subgraphs.size()), routes(g.edges.size()),
        align_tables(b.options.layout_mode == DiagramLayoutMode::Orthogonal &&
                     (model.kind == DiagramType::Class || model.kind == DiagramType::EntityRelationship)) {
    noteBoxes.resize(g.nodes.size());
    overhang.resize(g.subgraphs.size());
    for (std::size_t i = 0; i < g.nodes.size(); ++i) {
      Size s = NodeSize(b, g, g.nodes[i]);
      nodes[i] = {0, 0, s.width, s.height};
    }
    if (align_tables) AlignTables();
    if (UsesLanes(model)) {
      // Reserve the note columns for lane placement, then restore the actual node boundaries.
      for (std::size_t i = 0; i < g.nodes.size(); ++i) {
        if (g.nodes[i].notes.empty()) continue;
        const auto id = static_cast<int>(i);
        const bool beside = g.vertical && b.options.layout_mode == DiagramLayoutMode::Orthogonal &&
                            CanPlaceBeside(id);
        const auto size = Footprint(id, beside);
        nodes[i] = {0, 0, size.width, size.height};
      }
      b.PlaceSwimlanes(g, nodes, routes);
      for (std::size_t i = 0; i < g.nodes.size(); ++i)
        if (!g.nodes[i].notes.empty()) nodes[i] = Centered(Center(nodes[i]), NodeSize(b, g, g.nodes[i]));
    } else {
      Place(-1);
      if (b.options.layout_mode == DiagramLayoutMode::Orthogonal) {
        if (model.kind == DiagramType::Flowchart || model.kind == DiagramType::State ||
            model.kind == DiagramType::Activity)
          AlignReturns();
        if (model.kind == DiagramType::Activity) SpanBars();
        if (model.kind == DiagramType::UseCase) AlignActors();
      }
    }
  }

  int End(const Edge& edge, bool start) const {
    const int box = start ? edge.srcBox : edge.dstBox;
    return box < 0 ? (start ? edge.src : edge.dst) : Group(box);
  }

  Builder& b;
  const Graph& g;
  std::vector<Rect> nodes;
  std::vector<GraphRoute> routes;
  std::vector<std::vector<Rect>> noteBoxes;

private:
  // Center notes beside an action only when its incoming and outgoing handoffs leave that side clear.
  bool CanPlaceBeside(int id) const {
    const auto& node = g.nodes[id];
    for (const auto& edge : g.edges) {
      const int other = edge.src == id ? edge.dst : edge.dst == id ? edge.src : -1;
      if (other < 0 || node.subgraph == g.nodes[other].subgraph) continue;
      const bool left = g.nodes[other].subgraph < node.subgraph;
      for (const auto& note : node.notes)
        if (note.left == left) return false;
    }
    return true;
  }

  bool ClearsPeers(int id, Rect area) const {
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
      if (i == id || Parent(i) != Parent(id)) continue;
      if (area.Intersects(nodes[i])) return false;
      if (i >= Group(0)) continue;
      for (auto note : noteBoxes[i]) {
        note.x += Center(nodes[i]).x;
        note.y += Center(nodes[i]).y;
        if (area.Intersects(note)) return false;
      }
    }
    return true;
  }

  // Center an outside actor on its associated cases without moving the system boundary.
  void AlignActors() {
    for (int id = 0; id < Group(0); ++id) {
      const auto& actor = g.nodes[id];
      if (actor.shape != NodeShape::Actor || actor.subgraph >= 0 || !actor.notes.empty()) continue;
      float low = 0, high = 0;
      int count = 0;
      for (const auto& edge : g.edges) {
        const int other = edge.src == id ? edge.dst : edge.dst == id ? edge.src : -1;
        if (other < 0 || edge.style == LineStyle::Invisible) continue;
        const auto shape = g.nodes[other].shape;
        if ((shape != NodeShape::UseCase && shape != NodeShape::Rect) || edge.direction != Direction::Auto) {
          count = 0;
          break;
        }
        const auto center = Center(nodes[other]);
        const float axis = g.vertical ? center.x : center.y;
        low = count ? std::min(low, axis) : axis;
        high = count ? std::max(high, axis) : axis;
        ++count;
      }
      if (count < 2) continue;
      auto box = nodes[id];
      const float mid = (low + high) / 2;
      if (g.vertical) box.x = mid - box.width / 2;
      else box.y = mid - b.em * 1.85F;
      if (ClearsPeers(id, Pad(box, b.em * .5F))) nodes[id] = box;
    }
  }

  // Equalize short class and entity chains before ranking so wider boxes cannot collide with peers.
  void AlignTables() {
    std::vector<std::vector<int>> peers(g.nodes.size());
    for (const auto& edge : g.edges) {
      if (edge.srcBox >= 0 || edge.dstBox >= 0) continue;
      peers[edge.src].push_back(edge.dst);
      peers[edge.dst].push_back(edge.src);
    }
    std::vector<bool> seen(g.nodes.size());
    for (int start = 0; start < static_cast<int>(peers.size()); ++start) {
      if (seen[start] || peers[start].size() != 1) continue;
      std::vector<int> chain{start};
      float narrow = nodes[start].width, wide = narrow;
      seen[start] = true;
      bool align = Vertical(g, g.nodes[start].subgraph);
      for (std::size_t i = 0; i < chain.size(); ++i) {
        const int id = chain[i];
        const auto& node = g.nodes[id];
        if (peers[id].size() > 2 || (node.compartments.empty() && node.shape != NodeShape::Entity) ||
            node.subgraph != g.nodes[start].subgraph)
          align = false;
        wide = std::max(wide, nodes[id].width);
        narrow = std::min(narrow, nodes[id].width);
        for (int next : peers[id]) {
          if (seen[next]) continue;
          seen[next] = true;
          chain.push_back(next);
        }
      }
      if (align && chain.size() <= 5 && wide <= 2 * narrow)
        for (int id : chain) nodes[id].width = wide;
    }
  }

  int Group(int i) const { return static_cast<int>(g.nodes.size()) + i; }

  int Parent(int i) const { return i < Group(0) ? g.nodes[i].subgraph : g.subgraphs[i - Group(0)].parent; }

  int Branch(int i, int group) const {
    int parent = Parent(i);
    while (parent != group) {
      if (parent < 0) return -1;
      i = Group(parent);
      parent = Parent(i);
    }
    return i;
  }

  void Translate(int id, Point offset) {
    auto& node = nodes[id];
    node.x += offset.x;
    node.y += offset.y;
    if (id < Group(0)) return;
    const int group = id - Group(0);
    for (std::size_t i = 0; i < nodes.size(); ++i)
      if (Parent(static_cast<int>(i)) == group) Translate(static_cast<int>(i), offset);
    for (std::size_t i = 0; i < routes.size(); ++i)
      if (owners[i] == group) {
        for (auto& p : routes[i].points) p += offset;
        routes[i].label += offset;
      }
  }

  // Reserve symmetric space for side notes so the layout engine keeps edge
  // anchors on the actual state. Store note offsets relative to its center.
  Size Footprint(int id, bool vertical) {
    const auto& box = nodes[id];
    Size size{box.width, box.height};
    if (id >= Group(0)) {
      const auto extra = overhang[id - Group(0)];
      return {size.width + extra.width, size.height + extra.height};
    }
    if (g.nodes[id].notes.empty()) return size;
    float left = vertical ? 0.F : box.height / 2 + b.em;
    float right = left;
    for (const auto& note : g.nodes[id].notes) {
      auto text = b.Measure(note.text);
      const float w = text.width + b.em * 2, h = text.height + b.em;
      auto& column = note.left ? left : right;
      const float offset = box.width / 2 + b.em;
      noteBoxes[id].push_back({note.left ? -offset - w : offset, column, w, h});
      column += h + b.em * 0.5F;
      size.width = std::max(size.width, (offset + w) * 2);
    }
    const float height = std::max(left, right) - b.em * 0.5F;
    size.height = std::max(size.height, vertical ? height : height * 2);
    if (vertical) {
      for (auto& note : noteBoxes[id]) note.y -= ((note.x < 0 ? left : right) - b.em * 0.5F) / 2;
    }
    return size;
  }

  // Put implementation and verification elements beyond their requirements. Only the
  // ranking direction changes. Restore the original endpoint order before drawing.
  bool ReverseForRanking(const Edge& edge) const {
    if (edge.direction != Direction::Auto)
      return edge.direction == Direction::Left || edge.direction == Direction::Up;
    return edge.srcBox < 0 && edge.dstBox < 0 && g.nodes[edge.src].shape == NodeShape::RequirementElement &&
           g.nodes[edge.dst].shape == NodeShape::Requirement;
  }

  // Generic ports follow their first incident link. A message into the component
  // enters at an input, while a message from an internal child exits at an output.
  bool IsOutput(int id, int group) const {
    const auto shape = g.nodes[id].shape;
    if (shape != NodeShape::Port) return shape == NodeShape::PortOut;
    for (const auto& edge : g.edges) {
      if (End(edge, true) == id) return Branch(End(edge, false), group) < 0;
      if (End(edge, false) == id) return Branch(End(edge, true), group) >= 0;
    }
    return false;
  }

  int PortPeer(int id, int group) const {
    for (const auto& edge : g.edges) {
      const int a = End(edge, true), z = End(edge, false);
      if (a != id && z != id) continue;
      const int peer = Branch(a == id ? z : a, group);
      if (peer >= 0 && (peer >= Group(0) || !IsPort(g.nodes[peer].shape))) return peer;
    }
    return id;
  }

  // A service between two boundary ports can share their axis. Reclaim the
  // rank occupied by the input port without moving nested groups or notes.
  Point AlignService(int group, const std::vector<int>& children, int service, bool vertical, float header, float depth) {
    auto& frame = nodes[Group(group)];
    const auto center = Center(nodes[service]);
    const float margin = b.em * 1.3F;
    float first = vertical ? frame.height : frame.width;
    for (int id : children) {
      if (id >= Group(0) || !g.nodes[id].notes.empty()) return {};
      if (!IsPort(g.nodes[id].shape)) first = std::min(first, vertical ? nodes[id].y : nodes[id].x);
    }
    Point shift{};
    if (vertical) {
      const float title = b.Measure(g.subgraphs[group].title, true).width;
      const float half = std::max({center.x, frame.width - center.x, title + 3 * b.em});
      shift = {half - center.x, std::min(0.F, std::max(header, depth / 2) + margin - first)};
      frame.width = 2 * half;
      frame.height += shift.y;
    } else {
      const float half = std::max(center.y - header, frame.height - center.y);
      shift = {std::min(0.F, depth / 2 + margin + b.options.rank_spacing / 2 - first), header + half - center.y};
      frame.height = header + 2 * half;
      frame.width += shift.x;
    }
    for (int id : children) Translate(id, shift);
    return shift;
  }

  // The parent reserves space for the protruding halves of the ports.
  Point PinPorts(int group, const std::vector<int>& children, bool vertical) {
    auto& frame = nodes[Group(group)];
    const auto heading = b.Measure(g.subgraphs[group].title, true);
    const float gap = b.em * .8F;
    std::array<std::vector<int>, 2> sides;
    std::array<float, 2> spans{};
    float depth = 0;
    for (int id : children) {
      if (id >= Group(0) || !IsPort(g.nodes[id].shape)) continue;
      const int side = IsOutput(id, group) ? 1 : 0;
      const auto& port = nodes[id];
      sides[side].push_back(id);
      spans[side] += (vertical ? port.width : port.height) + gap;
      depth = std::max(depth, vertical ? port.height : port.width);
    }
    if (!depth) return {};
    const float required = std::max(spans[0], spans[1]) + gap;
    const float header = heading.height + 2 * b.em;
    if (vertical) {
      frame.width = std::max(frame.width, required);
      overhang[group].height = depth;
    } else {
      frame.height = std::max(frame.height, required + header);
      overhang[group].width = depth;
    }
    const bool align = b.options.layout_mode == DiagramLayoutMode::Orthogonal;
    Point shift{};
    if (align && sides[0].size() == 1 && sides[1].size() == 1) {
      const int peer = PortPeer(sides[0].front(), group);
      if (peer == PortPeer(sides[1].front(), group))
        shift = AlignService(group, children, peer, vertical, header, depth);
    }
    auto position = [&](int id) {
      const auto c = Center(nodes[align ? PortPeer(id, group) : id]);
      return vertical ? c.x : c.y;
    };
    for (int side = 0; side < 2; ++side) {
      auto& ports = sides[side];
      std::stable_sort(ports.begin(), ports.end(), [&](int a, int z) {
        return position(a) < position(z);
      });
      float cursor = ((vertical ? frame.width : frame.height + header) - spans[side] + gap) / 2;
      float remaining = spans[side];
      if (align && ports.size() > 1) cursor = (vertical ? 0.F : header) + gap;
      for (int id : ports) {
        auto& port = nodes[id];
        const float span = vertical ? port.width : port.height;
        if (align && ports.size() > 1) {
          const float limit = (vertical ? frame.width : frame.height) - remaining;
          cursor = std::max(cursor, std::min(position(id) - span / 2, limit));
          remaining -= span + gap;
        }
        if (vertical) {
          port.x = cursor;
          port.y = (side ? frame.height : 0) - port.height / 2;
          cursor += port.width + gap;
        } else {
          port.x = (side ? frame.width : 0) - port.width / 2;
          port.y = cursor;
          cursor += port.height + gap;
        }
      }
    }
    return shift;
  }

  // The ranker reserves a separate track for each direction of a cycle.
  // Span parallel actions only when the longer bar clears its neighbors and their notes.
  void SpanBars() {
    for (int id = 0; id < Group(0); ++id) {
      if (g.nodes[id].shape != NodeShape::Bar || !noteBoxes[id].empty()) continue;
      const bool fork = g.nodes[id].label == "fork";
      Rect bar = nodes[id];
      const bool horizontal = bar.width > bar.height;
      float& start = horizontal ? bar.x : bar.y;
      float& length = horizontal ? bar.width : bar.height;
      float end = start + length;
      for (const auto& edge : g.edges) {
        if ((fork ? edge.src : edge.dst) != id) continue;
        const int peer = fork ? edge.dst : edge.src;
        if (Parent(peer) != Parent(id)) continue;
        const auto p = Center(nodes[peer]);
        const float axis = horizontal ? p.x : p.y;
        start = std::min(start, axis - b.em);
        end = std::max(end, axis + b.em);
      }
      length = end - start;
      if (ClearsPeers(id, Pad(bar, b.em * .5F))) nodes[id] = bar;
    }
  }

  // Align nearby ranks as a unit before assigning the outside return track.
  void AlignReturns() {
    if (!g.subgraphs.empty()) return;
    auto rank = [&](Point p) { return g.vertical ? p.y : p.x; };
    for (std::size_t i = 0; i < routes.size(); ++i) {
      if (!routes[i].returning) continue;
      const auto& back = g.edges[i];
      const bool pair = std::any_of(g.edges.begin(), g.edges.end(), [&](const Edge& edge) {
        return edge.src == back.dst && edge.dst == back.src;
      });
      if (!pair) continue;
      const auto a = Center(nodes[back.src]), z = Center(nodes[back.dst]);
      const Point shift = g.vertical ? Point{z.x - a.x, 0} : Point{0, z.y - a.y};
      if (std::abs(shift.x + shift.y) > 1.5F * b.em) continue;
      for (auto& r : nodes) {
        if (std::abs(rank(Center(r)) - rank(a)) > .01F) continue;
        r.x += shift.x;
        r.y += shift.y;
      }
    }
  }

  // The ranker has already reserved its largest depth. Align comparable cards within that space.
  void AlignCards(const dagre::Result& layout, const std::vector<int>& children, bool vertical) {
    std::map<std::pair<double, NodeShape>, float> depths;
    auto depth = [vertical](Rect& box) -> float& { return vertical ? box.height : box.width; };
    auto rank = [&](std::size_t i) {
      const auto& pos = layout.nodes[i];
      return std::pair{vertical ? pos.y : pos.x, g.nodes[children[i]].shape};
    };
    for (std::size_t i = 0; i < children.size(); ++i) {
      auto& maximum = depths[rank(i)];
      maximum = std::max(maximum, depth(nodes[children[i]]));
    }
    for (std::size_t i = 0; i < children.size(); ++i) {
      auto& size = depth(nodes[children[i]]);
      const float maximum = depths.at(rank(i));
      if (maximum - size <= 3 * b.em) size = maximum;
    }
  }

  void Place(int group) {
    dagre::Input input;
    const auto* box = group < 0 ? nullptr : &g.subgraphs[group];
    const bool local = box && box->hasDirection;
    bool vertical = Vertical(g, group);
    bool reverse = local ? box->reversed : g.reversed;
    // A ranker has one axis per scope. Use its first explicit orientation as a hint.
    for (const auto& edge : g.edges) {
      if (edge.direction == Direction::Auto) continue;
      const int a = Branch(End(edge, true), group), z = Branch(End(edge, false), group);
      if (a < 0 || z < 0 || a == z) continue;
      vertical = edge.direction == Direction::Down || edge.direction == Direction::Up;
      reverse = false;
      break;
    }
    using Dir = dagre::RankDir;
    input.options.rankdir = vertical ? (reverse ? Dir::BT : Dir::TB) : (reverse ? Dir::RL : Dir::LR);
    input.options.nodesep = b.options.node_spacing;
    input.options.ranksep = b.options.rank_spacing;
    if (align_tables) {
      const auto minimum = b.scene.document.Type() == DiagramType::EntityRelationship ?
                           2 * b.CardinalityLength() + b.em : b.em * 5.F;
      input.options.ranksep = std::max(b.options.rank_spacing, minimum);
    }
    input.options.edgesep = b.options.edge_spacing;
    std::vector<int> children;
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
      if (Parent(i) != group) continue;
      if (i >= Group(0)) Place(i - Group(0));
      children.push_back(i);
      const auto size = Footprint(i, vertical);
      input.nodes.push_back({std::to_string(i), size.width, size.height, {}});
    }

    std::vector<std::size_t> arcs;
    for (std::size_t i = 0; i < g.edges.size(); ++i) {
      const auto& e = g.edges[i];
      const int a = Branch(End(e, true), group), z = Branch(End(e, false), group);
      if (a < 0 || z < 0 || owners[i] != -2) continue;
      owners[i] = group;
      arcs.push_back(i);
      dagre::Edge edge;
      edge.v = std::to_string(a);
      edge.w = std::to_string(z);
      if (ReverseForRanking(e)) std::swap(edge.v, edge.w);
      edge.name = std::to_string(i);
      if (!e.label.empty()) {
        auto s = b.Measure(e.label);
        edge.width = s.width + 14;
        edge.height = s.height + 8;
        edge.labelpos = dagre::LabelPos::Center;
      }
      input.edges.push_back(std::move(edge));
    }
    const auto out = children.empty() ? dagre::Result{} : dagre::layout(input);
    if (b.scene.document.Type() == DiagramType::Requirement && b.options.layout_mode == DiagramLayoutMode::Orthogonal)
      AlignCards(out, children, vertical);
    Point inset{};
    if (box && box->region) {
      nodes[Group(group)] = {0, 0, static_cast<float>(out.width), static_cast<float>(out.height)};
    } else if (box) {
      auto title = b.Measure(box->title, true);
      auto& frame = nodes[Group(group)];
      const float pad = b.em * 1.3F;
      frame.width = std::max(static_cast<float>(out.width), title.width + (box->component ? 2 * b.em : 0)) + pad * 2;
      frame.height = static_cast<float>(out.height) + title.height + pad * 2.5F;
      inset = {(frame.width - static_cast<float>(out.width)) / 2, title.height + pad * 1.5F};
    }
    auto point = [&inset](engine::Point p) {
      return inset + Point{static_cast<float>(p.x), static_cast<float>(p.y)};
    };
    for (std::size_t i = 0; i < children.size(); ++i) {
      auto pos = point({out.nodes[i].x, out.nodes[i].y});
      const int id = children[i];
      Translate(id, pos - Center(nodes[id]));
    }
    if (box && box->component) inset += PinPorts(group, children, vertical);
    for (std::size_t i = 0; i < arcs.size(); ++i) {
      auto& route = routes[arcs[i]];
      for (auto p : out.edges[i].points) route.points.push_back(point(p));
      const bool flipped = ReverseForRanking(g.edges[arcs[i]]);
      if (flipped) std::reverse(route.points.begin(), route.points.end());
      if (route.points.size() < 2) throw std::runtime_error("Edge routing failed");
      const auto delta = Center(nodes[End(g.edges[arcs[i]], false)]) - Center(nodes[End(g.edges[arcs[i]], true)]);
      float advance = vertical ? delta.y : delta.x;
      // A trace from an external element back to its requirement is a forward rank connection.
      if (flipped && b.scene.document.Type() == DiagramType::Requirement) advance = -advance;
      route.returning = reverse ? advance > 0 : advance < 0;
      route.label = out.edges[i].has_label ? point(out.edges[i].label) : route.points[route.points.size() / 2];
    }
  }

  const bool align_tables;
  std::vector<Size> overhang;
  std::vector<int> owners = std::vector<int>(g.edges.size(), -2);
};

Point Boundary(Rect r, Point port, NodeShape shape) {
  const Point c = Center(r), d = port - c;
  float x = std::abs(d.x) * 2 / r.width, y = std::abs(d.y) * 2 / r.height;
  float factor = std::max(x, y);
  if (shape == NodeShape::UseCase || shape == NodeShape::Interface ||
      shape == NodeShape::Circle || shape == NodeShape::DoubleCircle ||
      shape == NodeShape::Initial || shape == NodeShape::Final)
    factor = std::hypot(x, y);
  if (shape == NodeShape::Diamond || shape == NodeShape::Choice) factor = x + y;
  return factor > 0.001F ? c + d / factor : c;
}

Tip MarkerTip(Marker marker) {
  switch (marker) {
    case Marker::Triangle:
      return Tip::Triangle;
    case Marker::Diamond:
      return Tip::Diamond;
    case Marker::DiamondFilled:
      return Tip::SolidDiamond;
    case Marker::Arrow:
      return Tip::Open;
    case Marker::Lollipop:
      return Tip::Lollipop;
    default:
      return Tip::None;
  }
}

Tip ArrowTip(EdgeEnd end) {
  switch (end) {
    case EdgeEnd::Open:
      return Tip::Open;
    case EdgeEnd::Triangle:
      return Tip::Triangle;
    case EdgeEnd::Arrow:
      return Tip::Filled;
    case EdgeEnd::Cross:
      return Tip::Cross;
    case EdgeEnd::Circle:
      return Tip::Circle;
    default:
      return Tip::None;
  }
}

void DrawEdge(Builder& b, const Model& model, const Placement& layout, std::size_t index) {
  const auto& edge = model.graph.edges[index];
  if (edge.style == LineStyle::Invisible) return;
  const auto& route = layout.routes.at(index);
  if (route.points.size() < 2) throw std::runtime_error("Missing edge path");
  auto path = route.points;
  // Dagre routes inter-group edges to the group itself. For a direct
  // association use the actor's torso and the actual use case as endpoints.
  if (!route.orthogonal && model.kind == DiagramType::UseCase && edge.label.empty() && edge.src != edge.dst &&
      model.graph.nodes[edge.src].subgraph != model.graph.nodes[edge.dst].subgraph) {
    // Each port is projected onto its own shape toward the opposite center.
    path = {Center(layout.nodes[edge.dst]), Center(layout.nodes[edge.src])};
  }
  auto connect = [&](bool start) {
    int id = layout.End(edge, start);
    auto shape = id < static_cast<int>(model.graph.nodes.size()) ? model.graph.nodes[id].shape : NodeShape::Rect;
    auto box = layout.nodes[id];
    if (shape == NodeShape::Actor) {
      box = Centered({Center(box).x, box.y + b.em * 1.48F}, {b.em * 1.85F, b.em * 2.94F});
    }
    auto& port = start ? path.front() : path.back();
    if (IsPort(shape)) {
      port = Boundary(box, start ? path[1] : path[path.size() - 2], shape);
      return;
    }
    const Point anchor = Boundary(box, port, shape);
    if (model.kind != DiagramType::UseCase && !Pad(box, 1).Contains(port)) {
      if (start)
        path.insert(path.begin(), anchor);
      else
        path.push_back(anchor);
    } else
      port = anchor;
  };
  if (!route.orthogonal) {
    connect(true);
    connect(false);
  }
  const auto& palette = b.palette;
  const bool styled = b.graph_style;
  const float width = styled ? b.options.edge_width : 1.6F;
  auto color = palette.edge;
  if (model.kind == DiagramType::Requirement && b.options.appearance == DiagramAppearance::Layered) {
    if (edge.label == "verifies") color = b.SeriesColor(3);
    if (edge.label == "satisfies") color = b.SeriesColor(2);
  }
  if (styled && route.returning)
    color = palette.return_edge.value_or(b.options.appearance == DiagramAppearance::Layered ? b.SeriesColor(1) : color);
  const float stroke = edge.style == LineStyle::Thick ? 2 * width : width;
  b.PathLine(path, color, stroke, edge.style == LineStyle::Dotted);
  const Relation* rel = model.kind == DiagramType::Class ? &model.relations.at(index) : nullptr;
  auto end = [&](bool start) {
    auto tip = start ? path.front() : path.back();
    auto inside = start ? path[1] : path[path.size() - 2];
    if (model.kind == DiagramType::EntityRelationship) {
      b.Cardinality(tip, inside, start ? edge.start : edge.end, color, width);
      return;
    }
    b.Arrow(tip, inside,
            rel ? MarkerTip(start ? rel->markerSrc : rel->markerDst) : ArrowTip(start ? edge.start : edge.end),
            color, width);
    if (rel) {
      const auto& card = start ? rel->cardinalitySrc : rel->cardinalityDst;
      if (!card.empty()) {
        const auto box = route.multiplicity[start ? 0 : 1];
        if (!box.IsEmpty()) {
          b.Text(card, Center(box), palette.edge_label);
          return;
        }
        auto d = Unit(inside - tip);
        auto s = b.Measure(card);
        b.Text(card,
               tip + d * (b.em * 1.6F + std::abs(d.x) * s.width / 2) +
                   Normal(d) * ((start ? 1 : -1) * (b.line_height + std::abs(d.y) * s.width) * 0.55F),
               palette.edge_label);
      }
    }
  };
  end(true);
  end(false);
  Rect label{};
  if (!edge.label.empty()) {
    label = Pad(Centered(route.label, b.Measure(edge.label)), 3);
    if (!route.detached || UsesLanes(model))
      b.RectBox(label, palette.background.value_or(palette.node_fill), {}, 4, 0);
    b.Text(edge.label, route.label, palette.edge_label);
  }
  const float radius = std::max(5.F, stroke / 2);
  const auto hitBounds = Pad(Bounds(path), radius);
  b.Element({DiagramElementKind::Edge, "edge:" + std::to_string(index), edge.label, hitBounds, edge.range},
            {std::move(path), label,
             edge.srcBox < 0 ? model.graph.nodes[edge.src].id : model.graph.subgraphs[edge.srcBox].id,
             edge.dstBox < 0 ? model.graph.nodes[edge.dst].id : model.graph.subgraphs[edge.dstBox].id,
             0, route.multiplicity, radius});
}

void ComponentSymbol(Builder& b, Point center, Color fill, Color stroke, float width) {
  const float unit = b.em * .8F;
  const float x = center.x - unit * .6F;
  b.RectBox({x, center.y - unit * .85F, unit * 1.25F, unit * 1.7F}, fill, stroke, 0, width);
  for (float offset : {-.42F, .42F})
    b.RectBox({x - unit * .36F, center.y + (offset - .16F) * unit, unit * .72F, unit * .32F},
              fill, stroke, 0, width);
}

void DrawNode(Builder& b, const Model& model, const Node& node, Rect r) {
  const auto& graph = model.graph;
  if (node.requirement) {
    const bool verifier = node.shape == NodeShape::RequirementElement &&
                          std::any_of(graph.edges.begin(), graph.edges.end(), [&](const Edge& edge) {
                            return &graph.nodes[edge.src] == &node && edge.label == "verifies";
                          });
    b.DrawRequirement(node, r, verifier);
    return;
  }
  auto style = graph.Style(node.id);
  if (model.language == DiagramLanguage::PlantUml && style.fill) style.text = LabelInk(*style.fill);
  const bool layered = b.graph_style && b.options.appearance == DiagramAppearance::Layered;
  const bool decision = node.shape == NodeShape::Diamond || node.shape == NodeShape::Choice;
  const bool control = node.shape == NodeShape::Initial || node.shape == NodeShape::Final ||
                       node.shape == NodeShape::Bar;
  const bool roleFill = (decision && (layered || (b.graph_style && b.palette.decision_fill))) ||
                        (layered && (node.shape == NodeShape::Note || control));
  if (UsesLanes(model) && !roleFill) {
    const auto accent = b.LaneColor(node.subgraph);
    if (!style.stroke) style.stroke = accent;
    if (!style.fill) style.fill = MixColor(layered ? LabelInk(b.palette.text) : b.palette.node_fill, accent, .08F);
  }
  if (model.kind == DiagramType::UseCase &&
      (node.shape == NodeShape::UseCase || (layered && node.shape == NodeShape::Rect))) {
    const auto id = static_cast<int>(&node - graph.nodes.data());
    int owner = -1;
    for (const auto& edge : graph.edges) {
      const int other = edge.src == id ? edge.dst : edge.dst == id ? edge.src : -1;
      if (other >= 0 && graph.nodes[other].shape == NodeShape::Actor) {
        if (owner >= 0 && owner != other) {
          owner = -1;
          break;
        }
        owner = other;
        if (!layered) break;
      }
    }
    const auto color = owner < 0 ? 3 : std::count_if(graph.nodes.begin(), graph.nodes.begin() + owner,
                                                     [](const Node& n) { return n.shape == NodeShape::Actor; });
    if (!layered || !style.stroke) style.stroke = b.SeriesColor(color);
    if (!style.fill) {
      const auto base = layered ? LabelInk(b.palette.text) : b.palette.node_fill;
      style.fill = MixColor(base, *style.stroke, layered && owner < 0 ? .18F : .1F);
    }
  }
  if (node.shape == NodeShape::Actor) {
    if (layered && !style.stroke) {
      const auto index = std::count_if(graph.nodes.data(), &node,
                                       [](const Node& n) { return n.shape == NodeShape::Actor; });
      style.stroke = b.SeriesColor(index);
    }
    b.DrawActor({Center(r).x, r.y + b.em * .5F}, layered ? style.stroke : std::nullopt);
    b.Text(node.label, {Center(r).x, r.y + r.height - b.Measure(node.label).height / 2}, b.palette.text);
    b.Element({DiagramElementKind::Actor, node.id, node.label, r, node.range});
    return;
  }
  if (node.shape == NodeShape::Entity) {
    b.DrawEntity(node, r, style);
    return;
  }
  const auto& palette = b.palette;
  const bool note = node.shape == NodeShape::Note;
  const bool styled = b.graph_style;
  const bool port = IsPort(node.shape);
  const bool terminal = node.shape == NodeShape::Stadium || node.shape == NodeShape::Interface;
  auto surface = palette.node_fill;
  auto outline = palette.node_border;
  if (layered && !terminal) {
    const auto paper = LabelInk(palette.text);
    surface = MixColor(palette.node_fill, paper, .7F);
    outline = MixColor(palette.edge, surface, .28F);
    if (decision || port) {
      outline = b.SeriesColor(1);
      surface = MixColor(paper, outline, .16F);
    }
  }
  if (styled && decision && palette.decision_fill) surface = *palette.decision_fill;
  if (styled && port && palette.port_fill) surface = *palette.port_fill;
  const auto fill = style.fill.value_or(note ? palette.note_fill : surface);
  const auto stroke = style.stroke.value_or(note ? palette.note_border : outline);
  const auto text = style.text.value_or(palette.text);
  const auto width = style.width.value_or(styled ? b.options.node_border_width : 1.5F);
  const Point c = Center(r);
  const float l = r.x, t = r.y, right = l + r.width, bottom = t + r.height, e = b.em * 0.8F;
  auto poly = [&](std::vector<Point> points) { b.PathLine(std::move(points), stroke, width, false, fill); };
  const auto symbol = UsesLanes(model) && !layered ? b.LaneColor(node.subgraph) :
                                                    style.fill.value_or(layered ? palette.accent : palette.edge);
  bool showLabel = true;
  switch (node.shape) {
    case NodeShape::Initial:
      b.PathLine(Ellipse(r), symbol, 1.F, false, symbol);
      showLabel = false;
      break;
    case NodeShape::Final:
      b.PathLine(Ellipse(r), symbol, 1.8F, false, palette.background.value_or(palette.node_fill));
      b.PathLine(Ellipse(Pad(r, -b.em * 0.33F)), symbol, 1.F, false, symbol);
      showLabel = false;
      break;
    case NodeShape::Bar:
      b.RectBox(r, symbol, symbol, b.em * 0.15F, 0.F);
      showLabel = false;
      break;
    case NodeShape::Port:
    case NodeShape::PortIn:
    case NodeShape::PortOut:
      b.RectBox(r, fill, stroke, e * .22F, width);
      break;
    case NodeShape::Component: {
      b.RectBox(r, fill, stroke, e * .36F, width);
      ComponentSymbol(b, {right - e * 1.5F, c.y}, fill, stroke, width);
      b.Text(node.label, {c.x - b.em * .95F, c.y}, text);
      showLabel = false;
      break;
    }
    case NodeShape::Interface:
    case NodeShape::UseCase:
    case NodeShape::Circle:
    case NodeShape::DoubleCircle:
      poly(Ellipse(r));
      if (node.shape == NodeShape::DoubleCircle) poly(Ellipse(Pad(r, -b.em * 0.3F)));
      break;
    case NodeShape::Choice:
    case NodeShape::Diamond:
      showLabel = node.shape != NodeShape::Choice;
      poly({{c.x, t}, {right, c.y}, {c.x, bottom}, {l, c.y}});
      break;
    case NodeShape::Hexagon:
      poly({{l + e, t}, {right - e, t}, {right, c.y}, {right - e, bottom}, {l + e, bottom}, {l, c.y}});
      break;
    case NodeShape::Asymmetric:
      poly({{l, t}, {right, t}, {right, bottom}, {l, bottom}, {l + e, c.y}});
      break;
    case NodeShape::Parallelogram:
      poly({{l + e, t}, {right, t}, {right - e, bottom}, {l, bottom}});
      break;
    case NodeShape::ParallelogramAlt:
      poly({{l, t}, {right - e, t}, {right, bottom}, {l + e, bottom}});
      break;
    case NodeShape::Trapezoid:
      poly({{l + e, t}, {right - e, t}, {right, bottom}, {l, bottom}});
      break;
    case NodeShape::TrapezoidAlt:
      poly({{l, t}, {right, t}, {right - e, bottom}, {l + e, bottom}});
      break;
    case NodeShape::Subroutine:
      b.RectBox(r, fill, stroke, 0, width);
      for (float x : {l + e * 0.55F, right - e * 0.55F}) b.PathLine({{x, t}, {x, bottom}}, stroke, width);
      break;
    case NodeShape::Cylinder: {
      const auto lid = Ellipse({l, t, r.width, e});
      auto base = Ellipse({l, bottom - e, r.width, e});
      base.resize(33);
      base.insert(base.end(), lid.begin() + 32, lid.end());
      base.push_back(lid.front());
      poly(std::move(base));
      poly(lid);
      break;
    }
    case NodeShape::Note:
      poly({{l, t}, {right - e, t}, {right, t + e}, {right, bottom}, {l, bottom}});
      b.PathLine({{right - e, t}, {right - e, t + e}, {right, t + e}}, stroke, width);
      break;
    default:
      b.RectBox(r, fill, stroke,
                node.shape == NodeShape::Stadium   ? r.height / 2
                : node.shape == NodeShape::Rounded ? e
                                                   : 0,
                width);
  }
  if (!node.compartments.empty()) {
    float y = t;
    const bool state = model.kind == DiagramType::State;
    const bool customHeader = !state && palette.class_header_fill.has_value();
    for (const auto& part : node.compartments) {
      const bool heading = &part == &node.compartments.front();
      if (heading && !style.fill && (layered || customHeader)) {
        float height = b.em * .9F;
        for (const auto& line : part) height += b.Measure(line.text, true, line.isAbstract).height;
        const auto header = customHeader ? *palette.class_header_fill :
                                           MixColor(palette.node_fill, palette.accent, .08F);
        b.Header(r, height, state ? e : 0, width, header);
      }
      if (!heading)
        b.PathLine({{l, y}, {right, y}}, layered ? MixColor(stroke, fill, .5F) : stroke, width * 0.8F);
      y += b.em * 0.45F;
      for (const auto& member : part) {
        const float h = b.Measure(member.text, heading, member.isAbstract).height;
        b.Text(member.text, {heading ? c.x : l + b.em, y + h / 2}, text, heading, member.isAbstract,
               member.isStatic, !heading);
        y += h;
      }
      y += b.em * 0.45F;
    }
  } else if (showLabel)
    b.Text(node.label, c, text);
  auto kind = DiagramElementKind::Node;
  if (note) kind = DiagramElementKind::Note;
  else if (IsPort(node.shape)) kind = DiagramElementKind::Port;
  else if (node.shape == NodeShape::Interface) kind = DiagramElementKind::Interface;
  else if (model.kind == DiagramType::Component) kind = DiagramElementKind::Component;
  else if (model.kind == DiagramType::UseCase) kind = DiagramElementKind::UseCase;
  else if (model.kind == DiagramType::State) kind = DiagramElementKind::State;
  else if (!node.compartments.empty()) kind = DiagramElementKind::Class;
  b.Element({kind, node.id, node.label, r, node.range});
}

}  // namespace

void Builder::DrawGraph(const Model& model) {
  const auto& graph = model.graph;
  Placement layout(*this, model);
  const bool route = options.layout_mode == DiagramLayoutMode::Orthogonal &&
                     SupportsLayoutMode(scene.document, options.layout_mode);
  std::vector<Rect> obstacles;
  for (std::size_t i = 0; i < graph.subgraphs.size(); ++i) {
    const auto& group = graph.subgraphs[i];
    if (group.region || UsesLanes(model)) continue;
    auto r = layout.nodes[graph.nodes.size() + i];
    auto style = graph.Style(group.id);
    if (model.language == DiagramLanguage::PlantUml && style.fill) style.text = LabelInk(*style.fill);
    const bool band = (model.kind == DiagramType::State || model.kind == DiagramType::Activity ||
                       model.kind == DiagramType::UseCase) &&
                      options.appearance == DiagramAppearance::Layered;
    const auto border = style.stroke.value_or(palette.group_border);
    const float width = style.width.value_or(1.2F);
    RectBox(r, style.fill.value_or(palette.group_fill), border, em * .6F, width);
    const auto heading = Measure(group.title, true);
    if (band) {
      const float height = heading.height + em * 1.5F;
      if (!style.fill) Header(r, height, em * .6F, width, MixColor(palette.node_fill, palette.accent, .12F));
      // The frame already includes the divider stroke. Remeasuring it can round the right edge outwards.
      scene.commands.emplace_back(Line{{{r.x, r.y + height}, {r.x + r.width, r.y + height}},
                                       border, width, false, {}});
    }
    // Component links often enter through the center of the top border.
    const bool inset = model.kind == DiagramType::Component || model.kind == DiagramType::Activity;
    const float titleX = inset ? r.x + em + heading.width / 2 : Center(r).x;
    const float titleY = r.y + em * (group.component ? 1.35F : .75F) + heading.height / 2;
    Text(group.title, {titleX, titleY}, style.text.value_or(palette.text), true);
    if (route) obstacles.push_back(Pad(Centered({titleX, titleY}, heading), em * .35F));
    if (route && group.component)
      obstacles.push_back(Centered({r.x + r.width - em * 1.35F, titleY}, {2 * em, 2 * em}));
    if (group.component)
      ComponentSymbol(*this, {r.x + r.width - em * 1.35F, titleY}, style.fill.value_or(palette.group_fill),
                      style.text.value_or(palette.node_border), 1.4F);
    const auto kind = group.component ? DiagramElementKind::Component : DiagramElementKind::Group;
    Element({kind, group.id, group.title, r, group.range});
    if (model.kind != DiagramType::State) continue;
    std::vector<Rect> regions;
    for (std::size_t j = 0; j < graph.subgraphs.size(); ++j) {
      const auto& child = graph.subgraphs[j];
      if (child.region && child.parent == static_cast<int>(i)) regions.push_back(layout.nodes[graph.nodes.size() + j]);
    }
    const bool vertical = Vertical(graph, static_cast<int>(i));
    std::sort(regions.begin(), regions.end(), [vertical](Rect a, Rect b) {
      return vertical ? a.x < b.x : a.y < b.y;
    });
    for (std::size_t j = 1; j < regions.size(); ++j) {
      const auto& prev = regions[j - 1];
      if (vertical) {
        const float x = (prev.x + prev.width + regions[j].x) / 2;
        const float top = r.y + Measure(group.title, true).height + em * 1.5F;
        PathLine({{x, top}, {x, r.y + r.height}}, palette.group_border, 1.5F, true);
      } else {
        const float y = (prev.y + prev.height + regions[j].y) / 2;
        PathLine({{r.x, y}, {r.x + r.width, y}}, palette.group_border, 1.5F, true);
      }
    }
  }
  if (route) {
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
      const auto center = Center(layout.nodes[i]);
      for (auto box : layout.noteBoxes[i]) {
        box.x += center.x;
        box.y += center.y;
        obstacles.push_back(Pad(box, em * .35F));
      }
    }
    // Lane placement owns its tracks. Only the final label and corner pass is shared.
    if (UsesLanes(model)) {
      for (std::size_t i = 0; i < graph.subgraphs.size(); ++i)
        obstacles.push_back(layout.nodes[graph.nodes.size() + i]);
      for (std::size_t i = 0; i < graph.edges.size(); ++i) {
        auto& path = layout.routes[i];
        if (path.points.size() < 2) continue;
        const auto& edge = graph.edges[i];
        // Lane slots include side notes. Clip both ends against the restored action shapes.
        auto& line = path.points;
        line.front() = Boundary(layout.nodes[edge.src], line[1], graph.nodes[edge.src].shape);
        line.back() = Boundary(layout.nodes[edge.dst], line[line.size() - 2], graph.nodes[edge.dst].shape);
        path.orthogonal = true;
      }
    } else {
      RouteGraph(*this, model, layout.nodes, layout.routes, obstacles);
    }
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) obstacles.push_back(Pad(layout.nodes[i], 2));
    FinishGraphRoutes(*this, model, layout.routes, obstacles);
  }
  for (std::size_t i = 0; i < graph.edges.size(); ++i) DrawEdge(*this, model, layout, i);
  for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
    const auto& node = graph.nodes[i];
    const auto bounds = layout.nodes[i];
    DrawNode(*this, model, node, bounds);
    for (std::size_t j = 0; j < node.notes.size(); ++j) {
      const auto& source = node.notes[j];
      auto r = layout.noteBoxes[i][j];
      r.x += Center(bounds).x;
      r.y += Center(bounds).y;
      const auto from = Boundary(bounds, Center(r), node.shape);
      const auto to = Boundary(r, Center(bounds), NodeShape::Rect);
      PathLine({from, to}, palette.note_border, 1.2F, true);
      Node note;
      note.shape = NodeShape::Note;
      note.range = source.range;
      note.id = "note:" + std::to_string(source.range.begin);
      note.label = source.text;
      DrawNode(*this, model, note, r);
    }
  }
}
}  // namespace huxerui::diagram::detail
