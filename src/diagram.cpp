#include <huxerui/diagram.h>

#include "scene.h"

#include <huxerui/huxerui.h>
#include <huxerui/gesture.h>
#include <huxerui/modifier.h>
#include <huxerui/scroll.h>
#include <huxerui/semantics.h>

namespace huxerui::diagram {
namespace detail {

struct DiagramConfig {
  std::variant<std::string, DiagramDocument, DiagramLayout> source;
  std::optional<DiagramStyle> style{};
  std::optional<float> font_size{}, node_spacing{}, rank_spacing{};
  std::optional<DiagramOverflow> overflow{};
  HorizontalAlignment align = HorizontalAlignment::Center;
  bool zoomable = false;
  std::optional<DiagramErrorMode> error_mode{};
  DiagramParseOptions parse{};
  std::optional<std::shared_ptr<DiagramCache>> cache{};
  std::function<void(const DiagramElement&)> click{};
};

namespace {

struct Presentation {
  Size intrinsic;
  DiagramOverflow overflow;
  HorizontalAlignment align;
  bool operator==(const Presentation&) const = default;
};

struct PresentationKey {
  using Value = Presentation;
};

float Fit(Size actual, Size natural) {
  return std::min({1.F, actual.width / natural.width, actual.height / natural.height});
}

class DiagramContainer final : public Layout<DiagramContainer> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& ctx, ViewNode& node, Constraints constraints) {
    LayoutResult result;
    if (!node.ChildCount()) return result.SetSize(constraints.Constrain({}));
    const auto p = node.LayoutValueOr<PresentationKey>({});
    Size target = p.intrinsic;
    if (p.overflow == DiagramOverflow::ScaleDown) {
      const float scale = Fit({constraints.max_width, constraints.max_height}, target);
      target = {target.width * scale, target.height * scale};
    } else {
      target.width = std::min(target.width, constraints.max_width);
      target.height = std::min(target.height, constraints.max_height);
    }
    ViewNode& child = node.ChildAt(0);
    const auto size = ctx.Measure(child, {target.width, target.width, target.height, target.height});
    auto outer = constraints.Constrain(size);
    if (constraints.HasBoundedWidth()) outer.width = constraints.max_width;
    const float space = std::max(0.F, outer.width - size.width);
    float dx = p.align == HorizontalAlignment::Center ? space / 2 : p.align == HorizontalAlignment::End ? space : 0;
    result.Place(child, {dx, 0});
    return result.SetSize(outer);
  }
};

struct Navigation {
  float zoom = 1;
  Point pan{};
  bool operator==(const Navigation&) const = default;
};

struct Transform {
  float scale;
  Point offset;
};

Transform Viewport(const Presentation& p, Size size, Navigation nav) {
  float scale = nav.zoom * (p.overflow == DiagramOverflow::ScaleDown ? Fit(size, p.intrinsic) : 1.F);
  const float dx = std::max(0.F, p.intrinsic.width * scale - size.width);
  const float dy = std::max(0.F, p.intrinsic.height * scale - size.height);
  return {scale,
          {std::clamp(nav.pan.x - size.width * (nav.zoom - 1) / 2, -dx, 0.F),
           std::clamp(nav.pan.y - size.height * (nav.zoom - 1) / 2, -dy, 0.F)}};
}

struct Input {
  class Extension;
  DiagramLayout layout;
  Presentation presentation;
  Navigation navigation;
  std::shared_ptr<Size> viewport;
  std::function<void(const DiagramElement&)> click;
};

class Input::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const Input& value) : input_(value) {}

  void Update(ViewNode&, const Input& value) {
    if (input_.layout != value.layout || input_.navigation != value.navigation) down_.reset();
    input_ = value;
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer&) override {
    *input_.viewport = node.LayoutSize();
    return PaintInvalidation::None;
  }

  bool HitTest(ViewNode&, Point) const override { return static_cast<bool>(input_.click); }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& e) override {
    if (!node.IsEnabled() || !input_.click || e.type == PointerEventType::Cancel) {
      down_.reset();
      return PointerResult::Ignored;
    }
    if (e.type == PointerEventType::Down) {
      down_.reset();
      if (e.changed_button != PointerButton::Primary || e.pressed_buttons != PointerButton::Primary)
        return PointerResult::Ignored;
      down_ = e.position;
      pointer_ = e.pointer_id;
      return PointerResult::Observe;
    }
    if (!down_ || pointer_ != e.pointer_id) return PointerResult::Ignored;
    const Point delta = e.position - *down_;
    if (std::hypot(delta.x, delta.y) > 8.F) {
      down_.reset();
      return PointerResult::Ignored;
    }
    if (e.type != PointerEventType::Up) return PointerResult::Observe;
    const auto from = *down_;
    down_.reset();
    if (e.changed_button != PointerButton::Primary || e.pressed_buttons != PointerButton::None)
      return PointerResult::Ignored;
    const auto t = Viewport(input_.presentation, node.LayoutSize(), input_.navigation);
    if (t.scale <= 0) return PointerResult::Ignored;
    auto hit = input_.layout.HitTest((e.position - t.offset) / t.scale);
    auto initial = input_.layout.HitTest((from - t.offset) / t.scale);
    if (!hit || !initial || hit->kind != initial->kind || hit->id != initial->id) return PointerResult::Ignored;
    input_.click(*hit);
    return PointerResult::Handled;
  }

private:
  Input input_;
  std::optional<Point> down_;
  std::int64_t pointer_ = 0;
};

View Interactive(View canvas, const Presentation& p, const State<Navigation>& nav, std::shared_ptr<Size> viewport) {
  auto update = [nav, p, viewport](float by, Point pan, std::optional<Point> focus) {
    const Size size = *viewport;
    const Point center{size.width / 2, size.height / 2};
    const auto old = Viewport(p, size, nav);
    const float zoom = std::clamp(nav->zoom * by, 1.F, 12.F);
    const auto pivot = focus.value_or(center);
    const auto offset = pivot - (pivot - pan - old.offset) * (zoom / nav->zoom);
    const auto next = Viewport(p, size, {zoom, offset + center * (zoom - 1)});
    const Navigation value{zoom, next.offset + center * (zoom - 1)};
    if (value == static_cast<Navigation>(nav)) return false;
    nav = value;
    return true;
  };
  // Leave single-finger drags to an enclosing scroll view until there is content to pan.
  if (nav->zoom > 1.F || p.overflow == DiagramOverflow::Clip) {
    canvas = std::move(canvas).With(DragGesture{}).On<DragEvents::Changed>([update](const DragEvent& e) {
      update(1.F, e.delta, {});
    });
  }
  return std::move(canvas)
      .With(TransformGesture{})
      .On<TransformEvents::Changed>([update](const TransformEvent& e) { update(e.scale, e.pan, e.centroid); })
      .On<ViewEvents::ScrollInput>([update](const ScrollInputEvent& e) {
        return e.delta_y != 0 && update(std::exp(std::clamp(-e.delta_y * .0025F, -1.F, 1.F)), {}, {});
      });
}

[[huxerui::composable]] View BuildDiagramView(std::shared_ptr<const DiagramConfig> config) {
  const auto& theme = UseTheme();
  const auto style = config->style.value_or(UseEnvironment<DiagramStyle>());
  const auto local = UseState(std::make_shared<DiagramCache>(1));
  const auto nav = UseState(Navigation{});
  const auto metrics = UseState(std::make_shared<Size>());
  DiagramLayout layout;
  if (const auto* ready = std::get_if<DiagramLayout>(&config->source)) {
    layout = *ready;
  } else {
    auto cache = config->cache.value_or(style.cache);
    if (!cache) cache = local;
    const auto* source = std::get_if<std::string>(&config->source);
    auto doc = source ? cache->Parse(*source, config->parse) : std::get<DiagramDocument>(config->source);
    DiagramLayoutOptions options{
        .font_size = config->font_size.value_or(style.font_size.value_or(theme.typography.body_medium)),
        .node_spacing = config->node_spacing.value_or(style.node_spacing),
        .rank_spacing = config->rank_spacing.value_or(style.rank_spacing),
        .edge_spacing = style.edge_spacing,
        .font_family = style.font_family.value_or(theme.typography.family),
        .palette = style.palette.value_or(DiagramPalette::FromTheme(theme)),
        .locale = std::string(UseEnvironment<Locale>().LanguageTag())};
    auto placed = cache->Layout(doc, options, &UseTextMeasurer());
    if (!placed.Succeeded()) {
      const auto mode = config->error_mode.value_or(style.error_mode);
      if (mode == DiagramErrorMode::Empty) return {};
      const auto& error = placed.Error();
      if (mode == DiagramErrorMode::FallbackSource && error.code != DiagramErrorCode::InvalidUtf8 &&
          error.code != DiagramErrorCode::InputTooLarge)
        return Text(std::string(doc.Source()));
      return Text(error.message).With(Foreground(theme.colors.error));
    }
    layout = placed.Value();
  }
  if (layout.Empty()) return {};
  const auto size = layout.MeasuredSize();
  const Presentation p{size, config->overflow.value_or(style.overflow), config->align};
  const Navigation current = config->zoomable ? static_cast<Navigation>(nav) : Navigation{};
  View canvas = Canvas([layout, p, current](PaintContext& paint, Size actual) {
    auto t = Viewport(p, actual, current);
    if (t.scale <= 0) return;
    paint.PushClip({0, 0, actual.width, actual.height});
    paint.PushTransform({.m11 = t.scale, .m22 = t.scale, .translate_x = t.offset.x, .translate_y = t.offset.y});
    layout.Paint(paint);
    paint.PopTransform();
    paint.PopClip();
  });
  if (config->click || config->zoomable)
    canvas = std::move(canvas).With(Input{layout, p, current, metrics, config->click});
  if (config->zoomable) canvas = Interactive(std::move(canvas), p, nav, metrics);
  if (p.overflow == DiagramOverflow::HorizontalScroll)
    canvas = ScrollView(std::move(canvas).With(Frame{.width = size.width, .height = size.height}))
                 .ScrollAxis(Axis::Horizontal);
  return DiagramContainer {std::move(canvas)}
    .LayoutValue<PresentationKey>(p)
    .With(Semantics{.role = SemanticRole::Image, .label = std::string(layout.Document().Source())});
}
}  // namespace
}  // namespace detail

DiagramStyle DiagramStyle::Default() {
  return {};
}

DiagramStyle DiagramStyle::FromTheme(const ThemeSpec& theme) {
  return {.palette = DiagramPalette::FromTheme(theme),
          .font_family = theme.typography.family,
          .font_size = theme.typography.body_medium};
}

Diagram::Diagram(std::shared_ptr<const detail::DiagramConfig> config)
    : View(detail::BuildDiagramView(config)), config_(std::move(config)) {}

Diagram::Diagram(std::string_view source)
    : Diagram(std::make_shared<detail::DiagramConfig>(detail::DiagramConfig{.source = std::string(source)})) {}

Diagram::Diagram(DiagramDocument document)
    : Diagram(std::make_shared<detail::DiagramConfig>(detail::DiagramConfig{.source = std::move(document)})) {}

Diagram::Diagram(DiagramLayout layout)
    : Diagram(std::make_shared<detail::DiagramConfig>(detail::DiagramConfig{.source = std::move(layout)})) {}

template <class F>
Diagram Diagram::Change(F&& update) {
  auto next = std::make_shared<detail::DiagramConfig>(*config_);
  update(*next);
  config_ = next;
  View::operator=(detail::BuildDiagramView(next));
  return std::move(*this);
}

Diagram Diagram::Style(DiagramStyle style) && {
  detail::Validate({.font_size = style.font_size.value_or(14.F),
                    .node_spacing = style.node_spacing,
                    .rank_spacing = style.rank_spacing,
                    .edge_spacing = style.edge_spacing,
                    .palette = style.palette});
  return Change([&](auto& c) { c.style = std::move(style); });
}

Diagram Diagram::FontSize(float size) && {
  detail::Validate({.font_size = size});
  return Change([&](auto& c) { c.font_size = size; });
}

Diagram Diagram::NodeSpacing(float spacing) && {
  detail::Validate({.node_spacing = spacing});
  return Change([&](auto& c) { c.node_spacing = spacing; });
}

Diagram Diagram::RankSpacing(float spacing) && {
  detail::Validate({.rank_spacing = spacing});
  return Change([&](auto& c) { c.rank_spacing = spacing; });
}

Diagram Diagram::Overflow(DiagramOverflow overflow) && {
  return Change([&](auto& c) { c.overflow = overflow; });
}

Diagram Diagram::Align(HorizontalAlignment alignment) && {
  return Change([&](auto& c) { c.align = alignment; });
}

Diagram Diagram::Zoomable(bool enabled) && {
  return Change([&](auto& c) { c.zoomable = enabled; });
}

Diagram Diagram::ErrorMode(DiagramErrorMode mode) && {
  return Change([&](auto& c) { c.error_mode = mode; });
}

Diagram Diagram::ParseWith(DiagramParseOptions options) && {
  return Change([&](auto& c) { c.parse = options; });
}

Diagram Diagram::Cache(std::shared_ptr<DiagramCache> cache) && {
  return Change([&](auto& c) { c.cache = std::move(cache); });
}

Diagram Diagram::OnElementClick(std::function<void(const DiagramElement&)> callback) && {
  return Change([&](auto& c) { c.click = std::move(callback); });
}
}  // namespace huxerui::diagram
