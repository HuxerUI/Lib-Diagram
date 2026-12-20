#include "scene.h"

#include <numbers>
#include <stdexcept>
#include <unordered_set>

namespace huxerui::diagram::detail {

Rect Bounds(const std::vector<Point>& path) {
  auto lo = path.front(), hi = lo;
  for (auto p : path) {
    lo.x = std::min(lo.x, p.x);
    lo.y = std::min(lo.y, p.y);
    hi.x = std::max(hi.x, p.x);
    hi.y = std::max(hi.y, p.y);
  }
  return {lo.x, lo.y, hi.x - lo.x, hi.y - lo.y};
}

std::vector<Point> Ellipse(Rect r) {
  std::vector<Point> path;
  for (int i = 0; i < 64; ++i) {
    float t = std::numbers::pi_v<float> * i / 32;
    path.push_back(Center(r) + Point{std::cos(t) * r.width / 2, std::sin(t) * r.height / 2});
  }
  return path;
}

void Validate(Color c) {
  for (float v : {c.red, c.green, c.blue, c.alpha})
    if (!(v >= 0 && v <= 1)) throw std::invalid_argument("Invalid diagram color channel");
}

void Validate(const DiagramLayoutOptions& o) {
  if (!std::isfinite(o.font_size) || o.font_size <= 0) throw std::invalid_argument("Invalid diagram font size");
  for (float width : {o.edge_width, o.node_border_width})
    if (!std::isfinite(width) || width <= 0) throw std::invalid_argument("Invalid diagram stroke width");
  for (float v : {o.node_spacing, o.edge_spacing, o.rank_spacing, o.padding.top, o.padding.left, o.padding.bottom,
                  o.padding.right, o.edge_corner_radius})
    if (!std::isfinite(v) || v < 0) throw std::invalid_argument("Invalid diagram spacing");
  if (o.palette) {
    const auto& p = *o.palette;
    if (p.background) Validate(*p.background);
    for (auto color : {p.decision_fill, p.port_fill, p.class_header_fill, p.return_edge, p.entity_header_fill,
                       p.requirement_header_fill, p.element_header_fill})
      if (color) Validate(*color);
    for (auto c : {p.text, p.node_fill, p.node_border, p.edge, p.edge_label, p.group_fill, p.group_border, p.accent,
                   p.note_fill, p.note_border})
      Validate(c);
  }
}

Builder::Builder(Scene& target, TextMeasurer& measure, const DiagramLayoutOptions& opts)
    : scene(target),
      measurer(measure),
      options(opts),
      palette(opts.palette.value_or(DiagramPalette::Light())),
      graph_style(SupportsAppearance(target.document, DiagramAppearance::Layered)),
      em(opts.font_size),
      line_height(std::max(em * 1.35F, measure.Metrics(FontFor(false, false)).LineHeight())) {
  scene.locale = opts.locale;
  scene.background = palette.background;
}

Font Builder::FontFor(bool bold, bool italic) const {
  auto font = options.font_family ? Font::FromFamily(*options.font_family, em) : Font::System(em);
  if (bold) font = font.WithWeight(FontWeight::SemiBold);
  if (italic) font = font.WithSlant(FontSlant::Italic);
  return font;
}

namespace {
template <class F>
void Lines(std::string_view text, F callback) {
  for (;;) {
    auto pos = text.find('\n');
    callback(text.substr(0, pos));
    if (pos == text.npos) break;
    text.remove_prefix(pos + 1);
  }
}
}  // namespace

Size Builder::Measure(std::string_view text, bool bold, bool italic) const {
  const TextStyle style{.font = FontFor(bold, italic)};
  Size size{};
  Lines(text, [&](std::string_view line) {
    if (!line.empty())
      size.width = std::max(size.width, measurer.MeasureRun(line, style, {.locale = scene.locale}).advance);
    size.height += line_height;
  });
  return size;
}

void Builder::Text(std::string_view text, Point center, Color color, bool bold, bool italic, bool underline,
                   bool left) {
  const TextStyle style{.font = FontFor(bold, italic),
                        .foreground = color,
                        .decoration = underline ? TextDecoration::Underline : TextDecoration::None};
  float y = center.y - line_height * static_cast<float>(std::count(text.begin(), text.end(), '\n') + 1) / 2;
  Lines(text, [&](std::string_view line) {
    if (!line.empty()) {
      auto metrics = measurer.MeasureRun(line, style, {.locale = scene.locale});
      float x = left ? center.x : center.x - metrics.advance / 2;
      float baseline = y + (line_height + metrics.font_metrics.ascent - metrics.font_metrics.descent) / 2;
      const Rect box{x, y, metrics.advance, line_height};
      Include(box);
      scene.commands.emplace_back(Label{box, {x, baseline}, std::string(line), style});
    }
    y += line_height;
  });
}

void Builder::Include(Rect r) {
  if (!has_extent_) {
    extent_ = r;
    has_extent_ = true;
    return;
  }
  const float x = std::min(extent_.x, r.x), y = std::min(extent_.y, r.y);
  extent_ = {x, y, std::max(extent_.x + extent_.width, r.x + r.width) - x,
             std::max(extent_.y + extent_.height, r.y + r.height) - y};
}

void Builder::RectBox(Rect r, Color fill, Color stroke, float radius, float width) {
  Include(Pad(r, width / 2));
  scene.commands.emplace_back(Box{r, fill, stroke, std::min({radius, r.width / 2, r.height / 2}), width});
}

void Builder::Header(Rect frame, float height, float radius, float border, Color fill) {
  if (frame.width <= border || height <= border) return;
  const float inset = border / 2;
  const Rect bounds{frame.x + inset, frame.y + inset, frame.width - border, height - inset};
  RectBox(bounds, fill, {}, std::max(0.F, radius - inset), 0);
}

void Builder::PathLine(std::vector<Point> points, Color color, float width, bool dashed,
                       std::optional<Color> fill) {
  if (points.size() < 2) return;
  Include(Pad(Bounds(points), width / 2));
  scene.commands.emplace_back(Line{std::move(points), color, width, dashed, fill});
}

void Builder::Arrow(Point tip, Point inside, Tip kind, Color color, float width) {
  if (kind == Tip::None) return;
  const Point d = Unit(inside - tip) * std::clamp(em * 0.68F, 6.0F, 16.0F), n = Normal(d) * 0.48F;
  const auto clear = scene.background.value_or(palette.node_fill);
  switch (kind) {
    case Tip::Filled:
    case Tip::Triangle:
      PathLine({tip, tip + d + n, tip + d - n}, color, width * .875F, false, kind == Tip::Filled ? color : clear);
      break;
    case Tip::Open:
      PathLine({tip + d + n, tip, tip + d - n}, color, width);
      break;
    case Tip::Diamond:
    case Tip::SolidDiamond:
      PathLine({tip, tip + d * 0.76F + n, tip + d * 1.52F, tip + d * 0.76F - n}, color, width * .875F, false,
               kind == Tip::SolidDiamond ? color : clear);
      break;
    case Tip::Circle:
    case Tip::Lollipop: {
      const float diameter = std::hypot(d.x, d.y);
      PathLine(Ellipse(Centered(tip + d / 2, {diameter, diameter})), color, width * .9375F, false, clear);
      break;
    }
    case Tip::Cross:
      PathLine({tip + n, tip + d - n}, color, width);
      PathLine({tip - n, tip + d + n}, color, width);
      break;
    default:
      break;
  }
}

Color Builder::SeriesColor(std::size_t index) const {
  switch (index % 4) {
    case 0:
      return palette.accent;
    case 1:
      return MixColor(Color::Rgb(234, 133, 56), palette.text, .12F);
    case 2:
      return MixColor(Color::Rgb(37, 169, 152), palette.text, .12F);
    default:
      return MixColor(Color::Rgb(153, 116, 232), palette.text, .12F);
  }
}

void Builder::DrawActor(Point p, std::optional<Color> color) {
  const float u = em;
  const auto ink = color.value_or(palette.node_border);
  PathLine(Ellipse(Centered(p, {u, u})), ink, 1.6F, false, palette.node_fill);
  PathLine({p + Point{0, u * .5F}, p + Point{0, u * 1.5F}}, ink);
  PathLine({p + Point{-u * .7F, u * .9F}, p + Point{u * .7F, u * .9F}}, ink);
  PathLine({p + Point{-u * .6F, u * 2.2F}, p + Point{0, u * 1.5F}, p + Point{u * .6F, u * 2.2F}}, ink);
}

void Builder::Element(DiagramElement item, HitRegion hit) {
  hit.command_end = scene.commands.size();
  scene.elements.push_back(std::move(item));
  scene.hits.push_back(std::move(hit));
}

void Builder::Finish() {
  const auto& document = DocumentAccess::Get(scene.document);
  const float center = Center(extent_).x;
  auto caption = [&](const Caption& item, const char* id, bool above, bool bold, bool boxed) {
    if (item.text.empty()) return;
    auto size = Measure(item.text, bold);
    if (boxed) {
      size.width += 2 * em;
      size.height += em;
    }
    const float y = above ? extent_.y - em - size.height / 2 : extent_.y + extent_.height + em + size.height / 2;
    const auto bounds = Centered({center, y}, size);
    if (boxed) RectBox(bounds, palette.group_fill, palette.group_border, .4F * em, 1.F);
    Text(item.text, Center(bounds), palette.text, bold);
    Element({DiagramElementKind::Note, id, item.text, bounds, item.range});
  };
  caption(document.title, "caption:title", true, true, false);
  caption(document.header, "caption:header", true, false, false);
  caption(document.legend, "caption:legend", false, false, true);
  caption(document.footer, "caption:footer", false, false, false);
  const auto p = options.padding;
  const Point shift{p.left - extent_.x, p.top - extent_.y};
  const auto move = [shift](Rect& r) {
    r.x += shift.x;
    r.y += shift.y;
  };
  scene.size = {extent_.width + p.left + p.right, extent_.height + p.top + p.bottom};
  if (!std::isfinite(scene.size.width) || !std::isfinite(scene.size.height) || scene.size.width <= 0 ||
      scene.size.height <= 0)
    throw std::runtime_error("Invalid diagram extent");
  for (auto& command : scene.commands) {
    if (auto* box = std::get_if<Box>(&command))
      move(box->bounds);
    else if (auto* text = std::get_if<Label>(&command)) {
      move(text->bounds);
      text->baseline += shift;
    } else
      for (auto& point : std::get<Line>(command).points) point += shift;
  }
  for (auto& item : scene.elements) move(item.bounds);
  for (auto& hit : scene.hits) {
    if (!hit.label.IsEmpty()) move(hit.label);
    for (auto& box : hit.multiplicity)
      if (!box.IsEmpty()) move(box);
    for (auto& point : hit.line) point += shift;
  }
}

HighlightStyle Scene::Highlight(const std::optional<DiagramElementKey>& key, bool related, Color accent) const {
  if (!key) return {};
  const auto selected = std::find_if(elements.begin(), elements.end(), [&](const DiagramElement& e) {
    return e.kind == key->kind && e.id == key->id;
  });
  if (selected == elements.end()) return {};
  const std::size_t index = selected - elements.begin();
  HighlightStyle result{std::vector<Emphasis>(elements.size(), Emphasis::Normal), accent};
  result.elements[index] = Emphasis::Selected;
  if (!related || key->kind == DiagramElementKind::Group || key->kind == DiagramElementKind::Note ||
      key->kind == DiagramElementKind::Attribute)
    return result;

  const bool connector = !hits[index].from.empty();
  std::unordered_set<std::string_view> neighbors;
  for (std::size_t i = 0; i < hits.size(); ++i) {
    const auto& hit = hits[i];
    if (hit.from.empty()) continue;
    if (connector ? i != index : hit.from != key->id && hit.to != key->id) continue;
    neighbors.insert(hit.from);
    neighbors.insert(hit.to);
    if (i != index) result.elements[i] = Emphasis::Related;
  }
  if (neighbors.empty()) return result;
  for (std::size_t i = 0; i < elements.size(); ++i) {
    if (result.elements[i] != Emphasis::Normal || elements[i].kind == DiagramElementKind::Group) continue;
    result.elements[i] = hits[i].from.empty() && neighbors.contains(elements[i].id)
                             ? Emphasis::Related : Emphasis::Muted;
  }
  return result;
}

void Scene::Paint(PaintContext& paint, Point origin, std::optional<Color> backdrop,
                  const HighlightStyle& highlight) const {
  paint.PushTransform({.translate_x = origin.x, .translate_y = origin.y});
  if (auto c = backdrop ? backdrop : background) paint.DrawRect({0, 0, size.width, size.height}, *c);
  std::size_t owner = 0;
  bool outlined = false;
  float radius = 3.F;
  for (std::size_t i = 0; i < commands.size(); ++i) {
    const auto& command = commands[i];
    while (owner < highlight.elements.size() && hits[owner].command_end <= i) {
      ++owner;
      outlined = false;
      radius = 3.F;
    }
    const auto state = i >= first_element_command && owner < highlight.elements.size()
                         ? highlight.elements[owner] : Emphasis::Normal;
    const bool selected = state == Emphasis::Selected;
    const bool link = (selected || state == Emphasis::Related) && !hits[owner].line.empty();
    const auto tint = [&](Color c) {
      if (state == Emphasis::Muted) c.alpha *= .46F;
      return c;
    };
    if (const auto* box = std::get_if<Box>(&command)) {
      if (selected && box->bounds == elements[owner].bounds) radius = box->radius;
      paint.DrawRect(box->bounds, tint(box->fill), CornerRadii{box->radius});
      if (box->width > 0)
        paint.DrawBorder(box->bounds, tint(box->stroke), StrokeStyle{.width = box->width}, CornerRadii{box->radius});
    } else if (const auto* label = std::get_if<Label>(&command)) {
      auto style = label->style;
      style.foreground = link ? highlight.accent : tint(style.foreground);
      paint.DrawTextRun(label->bounds, label->baseline, label->text, style, {.locale = locale});
    } else {
      const auto& line = std::get<Line>(command);
      Path path;
      path.MoveTo(line.points.front());
      for (std::size_t j = 1; j < line.points.size(); ++j) path.LineTo(line.points[j]);
      if (line.fill) {
        path.Close();
        paint.FillPath(path, link ? highlight.accent : tint(*line.fill));
      }
      StrokeStyle stroke{.width = line.width, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
      if (line.dashed) stroke.dash_pattern = {5, 5};
      bool border = false;
      if (selected && !link && line.fill) {
        // Translating the vertices and recomputing the extent can round differently
        // from translating the original box. Compare in subpixel units.
        const Rect r = Bounds(line.points), target = elements[owner].bounds;
        border = std::abs(r.x - target.x) < .25F && std::abs(r.y - target.y) < .25F &&
                 std::abs(r.width - target.width) < .25F && std::abs(r.height - target.height) < .25F;
        outlined |= border;
      }
      if (link || border) stroke.width += selected ? 2.5F : 1.F;
      if (stroke.width > 0)
        paint.StrokePath(std::move(path), link || border ? highlight.accent : tint(line.stroke), stroke);
    }
    if (selected && !link && !outlined && i + 1 == hits[owner].command_end)
      paint.DrawBorder(elements[owner].bounds, highlight.accent, StrokeStyle{.width = 3.F}, CornerRadii{radius});
  }
  paint.PopTransform();
}

}  // namespace huxerui::diagram::detail
