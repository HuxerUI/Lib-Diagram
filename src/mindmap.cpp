#include "scene.h"

#include <stdexcept>

namespace huxerui::diagram::detail {
namespace {

struct TopicBox {
  std::vector<int> children;
  Rect bounds;
  float height = 0, width = 0;
  int side = 0;
  Color color;
  bool plain = false, primary = false;
  std::string wrapped;
};

// Use the platform's paragraph breaks, keeping the original text on the selectable topic.
std::string WrapTopic(Builder& b, const std::string& text, const Font& font, float width) {
  std::string result;
  try {
    const AttributedText source(text);
    const TextLayoutOptions options{.shaping = {.locale = b.scene.locale}};
    const auto layout = b.measurer.CreateTextLayout(source, {.font = font}, width, options);
    for (const auto& line : layout.Lines()) {
      if (line.range.start) result += '\n';
      result += source.TextInRange(line.range);
    }
  } catch (const std::logic_error&) {
    // A run-only measurer cannot supply safe breaks for unspaced text.
    return {};
  }
  return result;
}

struct BranchSizes {
  std::array<float, 2> heights{}, widths{};

  int Add(const TopicBox& box, float gap) {
    const int side = box.side ? box.side : heights[0] <= heights[1] ? -1 : 1;
    const int index = side > 0 ? 1 : 0;
    heights[index] += box.height + gap;
    widths[index] = std::max(widths[index], box.width);
    return side;
  }

  auto Score() const {
    return std::pair{std::abs(heights[0] - heights[1]), widths[0] + widths[1]};
  }
};

// Try the tallest free branches first, then restore declaration order for painting and colors.
std::array<float, 2> SplitBranches(std::vector<TopicBox>& boxes, float gap, bool adaptive) {
  const auto& roots = boxes.front().children;
  BranchSizes original, balanced;
  std::vector<int> unassigned, sides;
  for (const int id : roots) {
    const auto& box = boxes[id];
    sides.push_back(original.Add(box, gap));
    if (box.side) balanced.Add(box, gap);
    else unassigned.push_back(id);
  }
  if (adaptive && !unassigned.empty()) {
    std::stable_sort(unassigned.begin(), unassigned.end(), [&](int a, int b) {
      return boxes[a].height > boxes[b].height;
    });
    for (const int id : unassigned) boxes[id].side = balanced.Add(boxes[id], gap);
    if (balanced.Score() < original.Score()) return balanced.heights;
  }
  for (size_t i = 0; i < roots.size(); ++i) boxes[roots[i]].side = sides[i];
  return original.heights;
}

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
  const bool adaptive = options.layout_mode == DiagramLayoutMode::Adaptive;
  const bool layered = options.appearance == DiagramAppearance::Layered;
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
    const float width = em * (box.plain ? 12.F : 14.F);
    if (adaptive && size.width > width) {
      box.wrapped = WrapTopic(*this, node.label, FontFor(!box.plain, false), width);
      if (!box.wrapped.empty()) size = Measure(box.wrapped, !box.plain);
    }
    size.width += box.plain ? em * 1.55F : em * 2.2F;
    size.height += box.plain ? em * .35F : em * 1.35F;
    if (node.shape == NodeShape::Circle)
      size.height = size.width = std::hypot(size.width, size.height);
    box.bounds = Centered({}, size);
    float height = -gap;
    box.width = size.width;
    for (const int child : box.children) {
      height += boxes[child].height + gap;
      box.width = std::max(box.width, size.width + stride + boxes[child].width);
    }
    box.height = std::max(size.height, height);
  }

  const auto totals = SplitBranches(boxes, gap, adaptive);
  size_t next = 0;
  for (const int id : boxes.front().children) {
    boxes[id].primary = true;
    boxes[id].color = SeriesColor(next++);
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
      if (adaptive && parent.children.size() > 1) {
        const float r = parent.bounds.height / 2;
        const float dy = std::clamp((to.y - center.y) * .18F, -.42F * r, .42F * r);
        from.y += dy;
        if (graph.nodes[&parent - boxes.data()].shape == NodeShape::Circle)
          from.x = center.x + side * std::sqrt(r * r - dy * dy);
      }
      child.bounds.x = side > 0 ? to.x : to.x - child.bounds.width;
      child.bounds.y = to.y - child.bounds.height / 2;
      y += child.height + gap;

      auto path = BranchCurve(from, to);
      const auto color = layered && parent.side ? MixColor(child.color, palette.node_fill, .24F) : child.color;
      const float width = adaptive ? options.edge_width * (parent.side ? 1.F : 1.85F) : parent.side ? 1.7F : 3.F;
      PathLine(path, color, width);
      if (child.plain) PathLine(Ellipse(Centered(to, {em * .33F, em * .33F})), child.color, 1.F, false, child.color);
      const float radius = std::max(5.F, width / 2);
      const auto hit = Pad(Bounds(path), radius);
      Element({DiagramElementKind::Edge, "edge:" + std::to_string(id - 1), {}, hit, graph.nodes[id].range},
              {std::move(path), {}, graph.nodes[&parent - boxes.data()].id, graph.nodes[id].id, 0, {}, radius});
    }
  }
  for (size_t i = 0; i < boxes.size(); ++i) {
    const auto& box = boxes[i];
    const auto& node = graph.nodes[i];
    const auto bounds = box.bounds;
    const auto stroke = i ? box.color : layered ? palette.accent : palette.text;
    const auto style = graph.Style(node.id);
    const auto tint = layered ? (box.primary ? .24F : .08F) : .13F;
    const auto fill = style.fill.value_or(i ? MixColor(palette.node_fill, stroke, tint) : stroke);
    const bool contrast = (style.fill && !box.plain) || (!i && layered);
    const auto ink = contrast ? LabelInk(fill) : i ? palette.text : palette.node_fill;
    if (node.shape == NodeShape::Circle)
      PathLine(Ellipse(bounds), stroke, adaptive ? options.node_border_width : 1.5F, false, fill);
    else if (!box.plain)
      RectBox(bounds, fill, stroke, node.shape == NodeShape::Rect ? 0.F : em * .8F,
              adaptive ? options.node_border_width : 1.4F);
    Text(box.wrapped.empty() ? node.label : box.wrapped, Center(bounds), ink, !box.plain);
    Element({DiagramElementKind::Node, node.id, node.label, bounds, node.range});
  }
}

}  // namespace huxerui::diagram::detail
