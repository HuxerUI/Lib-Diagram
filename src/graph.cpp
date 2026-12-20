#include "scene.h"
#include "dagre/dagre.h"

#include <stdexcept>

namespace huxerui::diagram::detail {
namespace {

namespace dagre = engine::dagre;

Size NodeSize(Builder& b, const Node& n) {
  const float em = b.em;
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
  s.width = std::max(s.width + em * 2.2F, em * 4);
  s.height += em * 1.35F;
  switch (n.shape) {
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

struct Route {
  std::vector<Point> points;
  Point label;
};

// Each group is solved in its own coordinates, then placed as a rectangular node
// in the surrounding graph. An edge is routed at its nearest common scope.
class Placement {
public:
  Placement(Builder& builder, const Graph& graph)
      : b(builder), g(graph), nodes(graph.nodes.size() + graph.subgraphs.size()), routes(graph.edges.size()) {
    for (std::size_t i = 0; i < g.nodes.size(); ++i) {
      Size s = NodeSize(b, g.nodes[i]);
      nodes[i] = {0, 0, s.width, s.height};
    }
    Place(-1);
  }

  int End(const Edge& edge, bool start) const {
    const int box = start ? edge.srcBox : edge.dstBox;
    return box < 0 ? (start ? edge.src : edge.dst) : Group(box);
  }

  Builder& b;
  const Graph& g;
  std::vector<Rect> nodes;
  std::vector<Route> routes;

private:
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

  void Place(int group) {
    dagre::Input input;
    const auto* box = group < 0 ? nullptr : &g.subgraphs[group];
    const bool local = box && box->hasDirection;
    const bool vertical = local ? box->vertical : g.vertical;
    const bool reverse = local ? box->reversed : g.reversed;
    using Dir = dagre::RankDir;
    input.options.rankdir = vertical ? (reverse ? Dir::BT : Dir::TB) : (reverse ? Dir::RL : Dir::LR);
    input.options.nodesep = b.options.node_spacing;
    input.options.ranksep = b.options.rank_spacing;
    input.options.edgesep = b.options.edge_spacing;
    std::vector<int> children;
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
      if (Parent(i) != group) continue;
      if (i >= Group(0)) Place(i - Group(0));
      children.push_back(i);
      input.nodes.push_back({std::to_string(i), nodes[i].width, nodes[i].height, {}});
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
    Point inset{};
    if (box) {
      auto title = b.Measure(box->title, true);
      auto& frame = nodes[Group(group)];
      const float pad = b.em * 1.3F;
      frame.width = std::max(static_cast<float>(out.width), title.width) + pad * 2;
      frame.height = static_cast<float>(out.height) + title.height + pad * 2.5F;
      inset = {(frame.width - static_cast<float>(out.width)) / 2, title.height + pad * 1.5F};
    }
    auto point = [inset](engine::Point p) {
      return inset + Point{static_cast<float>(p.x), static_cast<float>(p.y)};
    };
    for (std::size_t i = 0; i < children.size(); ++i) {
      auto pos = point({out.nodes[i].x, out.nodes[i].y});
      const int id = children[i];
      Translate(id, pos - Center(nodes[id]));
    }
    for (std::size_t i = 0; i < arcs.size(); ++i) {
      auto& route = routes[arcs[i]];
      for (auto p : out.edges[i].points) route.points.push_back(point(p));
      if (route.points.size() < 2) throw std::runtime_error("Edge routing failed");
      route.label = out.edges[i].has_label ? point(out.edges[i].label) : route.points[route.points.size() / 2];
    }
  }

  std::vector<int> owners = std::vector<int>(g.edges.size(), -2);
};

Point Boundary(Rect r, Point port, NodeShape shape) {
  const Point c = Center(r), d = port - c;
  float x = std::abs(d.x) * 2 / r.width, y = std::abs(d.y) * 2 / r.height;
  float factor = std::max(x, y);
  if (shape == NodeShape::Circle || shape == NodeShape::DoubleCircle) factor = std::hypot(x, y);
  if (shape == NodeShape::Diamond) factor = x + y;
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
  auto connect = [&](bool start) {
    int id = layout.End(edge, start);
    auto shape = id < static_cast<int>(model.graph.nodes.size()) ? model.graph.nodes[id].shape : NodeShape::Rect;
    const auto box = layout.nodes[id];
    auto& port = start ? path.front() : path.back();
    const Point anchor = Boundary(box, port, shape);
    if (!Pad(box, 1).Contains(port)) {
      if (start)
        path.insert(path.begin(), anchor);
      else
        path.push_back(anchor);
    } else
      port = anchor;
  };
  connect(true);
  connect(false);
  const auto& palette = b.palette;
  b.PathLine(path, palette.edge, edge.style == LineStyle::Thick ? 3.2F : 1.6F, edge.style == LineStyle::Dotted);
  const Relation* rel = model.kind == DiagramType::Class ? &model.relations.at(index) : nullptr;
  auto end = [&](bool start) {
    auto tip = start ? path.front() : path.back();
    auto inside = start ? path[1] : path[path.size() - 2];
    b.Arrow(tip, inside,
            rel ? MarkerTip(start ? rel->markerSrc : rel->markerDst) : ArrowTip(start ? edge.start : edge.end),
            palette.edge);
    if (rel) {
      const auto& card = start ? rel->cardinalitySrc : rel->cardinalityDst;
      if (!card.empty()) {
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
    b.RectBox(label, palette.background.value_or(palette.node_fill), {}, 4, 0);
    b.Text(edge.label, route.label, palette.edge_label);
  }
  const auto hitBounds = Pad(Bounds(path), 5);
  b.Element({DiagramElementKind::Edge, "edge:" + std::to_string(index), edge.label, hitBounds, edge.range},
            {std::move(path), label});
}

void DrawNode(Builder& b, const Graph& graph, const Node& node, Rect r) {
  const auto style = graph.Style(node.id);
  const auto& palette = b.palette;
  const bool note = node.shape == NodeShape::Note;
  const auto fill = style.fill.value_or(note ? palette.note_fill : palette.node_fill);
  const auto stroke = style.stroke.value_or(note ? palette.note_border : palette.node_border);
  const auto text = style.text.value_or(palette.text);
  const auto width = style.width.value_or(1.5F);
  const Point c = Center(r);
  const float l = r.x, t = r.y, right = l + r.width, bottom = t + r.height, e = b.em * 0.8F;
  auto poly = [&](std::vector<Point> points) { b.PathLine(std::move(points), stroke, width, false, fill); };
  switch (node.shape) {
    case NodeShape::Circle:
    case NodeShape::DoubleCircle:
      poly(Ellipse(r));
      if (node.shape == NodeShape::DoubleCircle) poly(Ellipse(Pad(r, -b.em * 0.3F)));
      break;
    case NodeShape::Diamond:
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
    for (const auto& part : node.compartments) {
      const bool heading = &part == &node.compartments.front();
      if (!heading) b.PathLine({{l, y}, {right, y}}, stroke, width * 0.8F);
      y += b.em * 0.45F;
      for (const auto& member : part) {
        const float h = b.Measure(member.text, heading, member.isAbstract).height;
        b.Text(member.text, {heading ? c.x : l + b.em, y + h / 2}, text, heading, member.isAbstract,
               member.isStatic, !heading);
        y += h;
      }
      y += b.em * 0.45F;
    }
  } else
    b.Text(node.label, c, text);
  const auto kind = note                        ? DiagramElementKind::Note
                    : node.compartments.empty() ? DiagramElementKind::Node
                                                : DiagramElementKind::Class;
  b.Element({kind, node.id, node.label, r, node.range});
}

}  // namespace

void Builder::DrawGraph(const Model& model) {
  const auto& graph = model.graph;
  Placement layout(*this, graph);
  for (std::size_t i = 0; i < graph.subgraphs.size(); ++i) {
    const auto& group = graph.subgraphs[i];
    auto r = layout.nodes[graph.nodes.size() + i];
    auto style = graph.Style(group.id);
    RectBox(r, style.fill.value_or(palette.group_fill), style.stroke.value_or(palette.group_border), em * 0.6F,
            style.width.value_or(1.2F));
    Text(group.title, {Center(r).x, r.y + em * 0.75F + Measure(group.title, true).height / 2},
         style.text.value_or(palette.text), true);
    Element({DiagramElementKind::Group, group.id, group.title, r, group.range});
  }
  for (std::size_t i = 0; i < graph.edges.size(); ++i) DrawEdge(*this, model, layout, i);
  for (std::size_t i = 0; i < graph.nodes.size(); ++i) DrawNode(*this, graph, graph.nodes[i], layout.nodes[i]);
}
}  // namespace huxerui::diagram::detail
