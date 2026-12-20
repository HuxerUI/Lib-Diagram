#include "scene.h"

#include <array>

namespace huxerui::diagram::detail {
namespace {

using Cells = std::array<std::string_view, 4>;

Cells Values(const Attribute& field) {
  return {field.type, field.name, field.keys, field.comment};
}

struct Table {
  std::array<float, 4> widths{};
  float heading = 0, row = 0;
  Size size;
};

Table MeasureTable(Builder& builder, const Node& entity) {
  Table table;
  const float padding = builder.em * 1.3F;
  const auto title = builder.Measure(entity.label, true);
  table.heading = title.height + builder.em;
  table.row = builder.line_height + builder.em * 0.72F;
  for (const auto& field : entity.attributes) {
    const auto values = Values(field);
    for (size_t i = 0; i < values.size(); ++i) {
      if (values[i].empty()) continue;
      const auto text = builder.Measure(values[i], i == 2);
      table.widths[i] = std::max(table.widths[i], text.width + padding);
    }
  }
  float width = 0;
  for (const auto column : table.widths)
    width += column;
  table.size.width = std::max({width, title.width + padding, builder.em * 6});
  table.size.height = table.heading + table.row * static_cast<float>(entity.attributes.size());
  table.widths[1] += table.size.width - width;
  return table;
}

float MarkerUnit(float em) {
  return std::clamp(em * .42F, 4.F, 8.F);
}

}  // namespace

Size Builder::MeasureEntity(const Node& entity) {
  return MeasureTable(*this, entity).size;
}

void Builder::DrawEntity(const Node& entity, Rect r, const NodeStyle& style) {
  auto table = MeasureTable(*this, entity);
  table.widths[1] += r.width - table.size.width;
  const bool layered = options.appearance == DiagramAppearance::Layered;
  const auto paper = MixColor(palette.node_fill, LabelInk(palette.text), .7F);
  const auto border = style.stroke.value_or(layered ? MixColor(palette.edge, paper, .28F) : palette.node_border);
  const auto ink = style.text.value_or(palette.text);
  const float width = style.width.value_or(options.node_border_width);
  const float radius = em * 0.48F;
  const float left = r.x, right = r.x + r.width, bottom = r.y + r.height;
  float y = r.y + table.heading;
  auto rule = border;
  rule.alpha *= layered ? .3F : .42F;
  RectBox(r, style.fill.value_or(layered ? paper : palette.node_fill), border, radius, width);
  if (!style.fill && (layered || palette.entity_header_fill)) {
    const auto header = palette.entity_header_fill.value_or(MixColor(palette.node_fill, palette.accent, .12F));
    Header(r, table.heading, radius, width, header);
  }
  Text(entity.label, {Center(r).x, r.y + table.heading / 2}, ink, true);
  Element({DiagramElementKind::Entity, entity.id, entity.label, r, entity.range});
  if (entity.attributes.empty()) return;

  PathLine({{left, y}, {right, y}}, border, width);
  float x = left;
  for (size_t i = 0; i < table.widths.size(); ++i) {
    if (table.widths[i] <= 0) continue;
    if (i > 0) PathLine({{x, y}, {x, bottom}}, rule, 1.F);
    x += table.widths[i];
  }
  for (const auto& field : entity.attributes) {
    if (&field != &entity.attributes.front())
      PathLine({{left, y}, {right, y}}, field.separator ? border : rule, field.separator ? width : 1.F);
    x = left;
    const auto values = Values(field);
    for (size_t i = 0; i < values.size(); ++i) {
      if (!values[i].empty()) {
        auto color = i == 2 ? style.text.value_or(palette.accent) : ink;
        if (layered && i == 2 && !style.text) {
          auto key = std::string_view(field.keys);
          if (key.starts_with("* ")) key.remove_prefix(2);
          if (key == "FK" || key == "UK") color = MixColor(SeriesColor(key == "FK" ? 2 : 3), ink, .35F);
        }
        Text(values[i], {x + em * 0.65F, y + table.row / 2}, color, i == 2, false, false, true);
      }
      x += table.widths[i];
    }
    Element({DiagramElementKind::Attribute,
             entity.id + "." + field.name,
             field.name,
             {left, y, r.width, table.row},
             field.range});
    y += table.row;
  }
}

// The optional circle reaches farther than the mandatory bar.
float Builder::CardinalityLength() const {
  return MarkerUnit(em) * (2.45F + 1.45F / 2) + options.edge_width;
}

// Measure each symbol along the incoming segment so the optional circle,
// mandatory bar and crow's foot rotate with the routed line.
void Builder::Cardinality(Point tip, Point inside, EdgeEnd end, Color color, float width) {
  const Point axis = Unit(inside - tip);
  const float unit = MarkerUnit(em);
  const Point side = Normal(axis) * unit;
  auto bar = [&](Point p) { PathLine({p - side, p + side}, color, width); };
  const auto outer = tip + axis * (unit * 1.45F);
  if (end == EdgeEnd::ZeroOrMany || end == EdgeEnd::OneOrMany)
    PathLine({tip + side, outer, tip - side}, color, width);
  else
    bar(tip + axis * unit);
  const auto inner = tip + axis * (unit * 2.45F);
  if (end == EdgeEnd::ZeroOrOne || end == EdgeEnd::ZeroOrMany) {
    const float size = unit * 1.45F;
    PathLine(Ellipse(Centered(inner, {size, size})), color, width * .9375F, false,
             palette.background.value_or(palette.node_fill));
  } else {
    bar(inner);
  }
}

}  // namespace huxerui::diagram::detail
