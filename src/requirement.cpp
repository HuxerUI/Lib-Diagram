#include "scene.h"

namespace huxerui::diagram::detail {
namespace {

// Split on a word boundary where possible. Limit each measurement to a short UTF-8
// run so a long unbroken identifier does not repeatedly reshape the remaining text.
std::string Wrap(Builder& b, std::string_view text, bool bold) {
  const auto boundary = [text](std::size_t i) {
    return i == text.size() || (static_cast<unsigned char>(text[i]) & 0xc0) != 0x80;
  };
  std::string result;
  for (std::size_t start = 0; start < text.size();) {
    auto end = std::min(start + 128, text.size());
    while (!boundary(end)) --end;
    if (const auto br = text.substr(start, end - start).find('\n'); br != text.npos) end = start + br;
    const auto fits = [&](std::size_t at) { return b.Measure(text.substr(start, at - start), bold).width <= b.em * 18; };
    if (!fits(end)) {
      auto lo = start, hi = end;
      while (lo + 1 < hi) {
        auto mid = (lo + hi) / 2;
        while (mid > lo && !boundary(mid)) --mid;
        if (mid == lo) break;
        if (fits(mid)) lo = mid;
        else hi = mid;
      }
      end = lo;
      if (end == start) {
        do { ++end; } while (!boundary(end));
      } else if (text[end] != ' ') {
        auto space = text.substr(start, end - start).rfind(' ');
        if (space != text.npos && space > 0) end = start + space;
      }
    }
    result.append(text.substr(start, end - start));
    if (end == text.size()) break;
    result += '\n';
    start = end + (text[end] == ' ' || text[end] == '\n');
  }
  return result;
}

struct Card {
  std::string title, class_label, body, metadata;
  Size size;
  float heading;
};

Card MeasureCard(Builder& b, const Node& node) {
  const auto& fields = *node.requirement;
  const bool external = node.shape == NodeShape::RequirementElement;
  Card card;
  card.title = Wrap(b, node.label + (fields.identifier.empty() ? "" : "   ·   " + fields.identifier), true);
  card.class_label = external ? fields.type : fields.category;
  if (!external) {
    for (std::size_t i = 1; i < card.class_label.size(); ++i) {
      if (card.class_label[i] >= 'A' && card.class_label[i] <= 'Z') {
        card.class_label[i] += 'a' - 'A';
        card.class_label.insert(i, 1, ' ');
      }
    }
    if (card.class_label.front() >= 'a' && card.class_label.front() <= 'z') card.class_label.front() -= 'a' - 'A';
  }
  card.class_label = Wrap(b, card.class_label, false);
  card.body = Wrap(b, external ? fields.reference : fields.text, false);
  if (!fields.risk.empty()) card.metadata = "Risk " + fields.risk;
  if (!fields.method.empty()) {
    if (!card.metadata.empty()) card.metadata += "   ·   ";
    card.metadata += fields.method;
  }
  card.metadata = Wrap(b, card.metadata, false);

  card.size = b.Measure(card.title, true);
  card.size.width = std::max(card.size.width, b.em * (external ? 7.F : 12.F));
  card.size.height += b.em;
  card.heading = card.size.height;
  for (const auto* line : {&card.class_label, &card.body, &card.metadata}) {
    if (line->empty()) continue;
    const auto size = b.Measure(*line);
    card.size.width = std::max(card.size.width, size.width);
    card.size.height += size.height + b.em * .42F;
  }
  card.size.width += b.em * 3.5F;
  card.size.height += b.em * .5F;
  return card;
}

}  // namespace

Size Builder::MeasureRequirement(const Node& node) {
  return MeasureCard(*this, node).size;
}

void Builder::DrawRequirement(const Node& node, Rect bounds, bool verifier) {
  const auto card = MeasureCard(*this, node);
  const bool external = node.shape == NodeShape::RequirementElement;
  const bool layered = options.appearance == DiagramAppearance::Layered;
  const auto accent = external ? SeriesColor(layered && verifier ? 3 : 2) : palette.node_border;
  const auto ink = MixColor(accent, palette.text, .45F);
  const auto fill = layered ? MixColor(palette.node_fill, LabelInk(palette.text), .7F) :
                              palette.background.value_or(palette.node_fill);
  const auto radius = em * .58F;
  const auto x = bounds.x + em;
  // Keep the original card outline at the default graph stroke setting.
  const float width = options.node_border_width == DiagramLayoutOptions{}.node_border_width ?
                      1.4F : options.node_border_width;
  RectBox(bounds, MixColor(fill, accent, .04F), accent, radius, width);
  const auto header = Rect{bounds.x + 1, bounds.y + 1, bounds.width - 2, card.heading - 1};
  const auto custom = external ? palette.element_header_fill : palette.requirement_header_fill;
  const auto heading = custom.value_or(MixColor(fill, accent, layered ? .21F : .15F));
  if (layered || custom)
    Header(bounds, card.heading, radius, width, heading);
  else
    RectBox(header, heading, {}, radius, 0);
  Text(card.title, {x, Center(header).y}, custom ? LabelInk(heading) : ink, true, false, false, true);
  float y = bounds.y + card.heading;
  auto row = [&](std::string_view label, Color color) {
    if (label.empty()) return;
    const auto height = Measure(label).height;
    y += em * .42F;
    Text(label, {x, y + height / 2}, color, false, false, false, true);
    y += height;
  };
  row(card.class_label, ink);
  row(card.body, palette.text);
  const auto& risk = node.requirement->risk;
  if (layered && !risk.empty()) {
    Color color = SeriesColor(2);
    if (risk.front() == 'H' || risk.front() == 'h') color = MixColor(Color::Rgb(227, 76, 74), palette.text, .12F);
    if (risk.front() == 'M' || risk.front() == 'm') color = SeriesColor(1);
    const Point center{x - em * .5F, y + em * .42F + line_height / 2};
    const float size = em * .38F;
    RectBox(Centered(center, {size, size}), color, {}, size / 2, 0);
  }
  row(card.metadata, MixColor(palette.text, palette.edge, .45F));
  Element({external ? DiagramElementKind::RequirementElement : DiagramElementKind::Requirement,
           node.id, node.label, bounds, node.range});
}

}  // namespace huxerui::diagram::detail
