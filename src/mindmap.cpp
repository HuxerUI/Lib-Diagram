#include "scene.h"

namespace huxerui::diagram::detail {
namespace {

struct TopicBox {
  std::vector<int> children;
  Rect bounds;
  float height = 0;
  int side = 0;
  Color color;
  bool plain = false;
};

// Sample the same connector for painting, export and pointer hit testing.
std::vector<Point> BranchCurve(Point a, Point b) {
  const int steps = static_cast<int>(std::clamp(std::ceil(std::sqrt(std::abs(b.y - a.y) * 3.F)), 8.F, 128.F));
  std::vector<Point> path;
  for (int i = 0; i <= steps; ++i) {
    const float t = static_cast<float>(i) / steps;
    const float y = t * t * (3 - 2 * t);
    path.push_back({a.x + (b.x - a.x) * (1.5F * t - 0.5F * y), a.y + (b.y - a.y) * y});
  }
  return path;
}

}  // namespace

void Builder::DrawMindMap(const Graph& graph) {
  const float gap = std::max(options.node_spacing, em * .75F);
  const float stride = std::max(options.rank_spacing, em * 1.8F);
  std::vector<TopicBox> boxes(graph.nodes.size());
  for (const auto& edge : graph.edges) {
    boxes[edge.src].children.push_back(edge.dst);
    if (edge.direction == Direction::Left) boxes[edge.dst].side = -1;
    if (edge.direction == Direction::Right) boxes[edge.dst].side = 1;
  }

  // Parents precede children in the source, so reversing that order measures
  // every subtree before its parent without recursive layout calls.
  for (size_t i = boxes.size(); i > 0; --i) {
    const auto& node = graph.nodes[i - 1];
    auto& box = boxes[i - 1];
    box.plain = i > 1 && node.shape == NodeShape::Plain && box.children.empty();
    auto size = Measure(node.label, !box.plain);
    size.width += box.plain ? em * 1.55F : em * 2.2F;
    size.height += box.plain ? em * .35F : em * 1.35F;
    if (node.shape == NodeShape::Circle)
      size.height = size.width = std::hypot(size.width, size.height);
    box.bounds = Centered({}, size);
    float height = -gap;
    for (const int child : box.children) height += boxes[child].height + gap;
    box.height = std::max(size.height, height);
  }

  std::array<float, 2> totals{};
  size_t next = 0;
  for (const int id : boxes.front().children) {
    if (!boxes[id].side) boxes[id].side = totals[0] <= totals[1] ? -1 : 1;
    const int side = boxes[id].side > 0 ? 1 : 0;
    boxes[id].color = SeriesColor(next++);
    totals[side] += boxes[id].height + gap;
  }
  for (const auto& parent : boxes) {
    if (parent.children.empty()) continue;
    float block = -gap;
    for (const int id : parent.children) block += boxes[id].height + gap;
    const auto center = Center(parent.bounds);
    std::array<float, 2> cursors{(gap - totals[0]) / 2, (gap - totals[1]) / 2};
    if (parent.side) cursors.fill(center.y - block / 2);
    for (const int id : parent.children) {
      auto& child = boxes[id];
      if (parent.side) {
        child.side = parent.side;
        child.color = parent.color;
      }
      auto& y = cursors[child.side > 0 ? 1 : 0];
      const float side = static_cast<float>(child.side);
      Point from{center.x + side * parent.bounds.width / 2, center.y};
      Point to{from.x + side * stride, y + child.height / 2};
      child.bounds.x = side > 0 ? to.x : to.x - child.bounds.width;
      child.bounds.y = to.y - child.bounds.height / 2;
      y += child.height + gap;

      auto path = BranchCurve(from, to);
      PathLine(path, child.color, parent.side ? 1.7F : 3.F);
      if (child.plain) PathLine(Ellipse(Centered(to, {em * .33F, em * .33F})), child.color, 1.F, false, child.color);
      const auto hit = Pad(Bounds(path), 5);
      Element({DiagramElementKind::Edge, "edge:" + std::to_string(id - 1), {}, hit, graph.nodes[id].range},
              {std::move(path), {}, graph.nodes[&parent - boxes.data()].id, graph.nodes[id].id});
    }
  }
  for (size_t i = 0; i < boxes.size(); ++i) {
    const auto& box = boxes[i];
    const auto& node = graph.nodes[i];
    const auto bounds = box.bounds;
    const auto stroke = i ? box.color : palette.text;
    const auto style = graph.Style(node.id);
    const auto fill = style.fill.value_or(i ? MixColor(palette.node_fill, stroke, .13F) : palette.text);
    const auto ink = style.fill && !box.plain ? LabelInk(fill) : i ? palette.text : palette.node_fill;
    if (node.shape == NodeShape::Circle)
      PathLine(Ellipse(bounds), stroke, 1.5F, false, fill);
    else if (!box.plain)
      RectBox(bounds, fill, stroke, node.shape == NodeShape::Rect ? 0.F : em * .8F);
    Text(node.label, Center(bounds), ink, !box.plain);
    Element({DiagramElementKind::Node, node.id, node.label, bounds, node.range});
  }
}

}  // namespace huxerui::diagram::detail
