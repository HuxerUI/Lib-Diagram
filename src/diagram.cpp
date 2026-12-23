#include <huxerui/diagram.h>

#include "scene.h"

#include <huxerui/huxerui.h>
#include <huxerui/gesture.h>
#include <huxerui/modifier.h>
#include <huxerui/scroll.h>
#include <huxerui/semantics.h>

namespace huxerui::diagram {
namespace detail {

using SelectionRequest = std::function<void(std::optional<DiagramElementKey>)>;

struct DiagramConfig {
  std::variant<std::string, DiagramDocument, DiagramLayout> source;
  std::optional<DiagramStyle> style{};
  std::optional<float> font_size{}, node_spacing{}, rank_spacing{}, edge_spacing{}, edge_corner_radius{};
  std::optional<DiagramLayoutMode> layout_mode{};
  std::optional<DiagramAppearance> appearance{};
  std::optional<float> edge_width{}, node_border_width{};
  std::optional<FontFamily> font_family{};
  std::optional<DiagramPalette> palette{};
  std::optional<DiagramOverflow> overflow{};
  HorizontalAlignment align = HorizontalAlignment::Center;
  bool zoomable = false;
  std::shared_ptr<DiagramBinding> controller{};
  std::optional<DiagramErrorMode> error_mode{};
  DiagramParseOptions parse{};
  std::optional<std::shared_ptr<DiagramCache>> cache{};
  std::function<void(const DiagramElement&)> click{};
  std::optional<DiagramElementKey> selected{};
  bool related = false;
  SelectionRequest request{};
};

struct Presentation {
  Size intrinsic;
  DiagramOverflow overflow;
  HorizontalAlignment align;
  bool operator==(const Presentation&) const = default;
};

struct Navigation {
  float zoom = 1;
  Point pan{};
  bool operator==(const Navigation&) const = default;
};

struct Input {
  class Extension;
  DiagramLayout layout;
  Presentation presentation;
  Navigation navigation;
  std::shared_ptr<Size> viewport;
  std::function<void(const DiagramElement&)> click;
  std::shared_ptr<DiagramBinding> controller;
  ScrollController scroll;
  SelectionRequest request;
};

// The mounted extension owns its input. Keeping only a weak reference lets handles
// outlive the view without retaining callbacks, layouts or app resources.
struct DiagramBinding {
  State<Navigation> navigation{Navigation{}};
  std::weak_ptr<Input> mounted;
};

namespace {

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

std::shared_ptr<Input> Mounted(const std::shared_ptr<DiagramBinding>& binding) {
  auto input = binding ? binding->mounted.lock() : nullptr;
  if (!input || input->controller != binding || input->viewport->width <= 0 || input->viewport->height <= 0)
    return {};
  return input;
}

}  // namespace

class Input::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const Input& value) : input_(std::make_shared<Input>(value)) {}

  void Update(ViewNode&, const Input& value) {
    if (input_->layout != value.layout || input_->navigation != value.navigation) down_.reset();
    *input_ = value;
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer&) override {
    *input_->viewport = node.LayoutSize();
    if (input_->controller) input_->controller->mounted = input_;
    return PaintInvalidation::None;
  }

  bool HitTest(ViewNode&, Point) const override { return input_->click || input_->request; }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& e) override {
    if (!node.IsEnabled() || (!input_->click && !input_->request) || e.type == PointerEventType::Cancel) {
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
    const auto t = Viewport(input_->presentation, node.LayoutSize(), input_->navigation);
    if (t.scale <= 0) return PointerResult::Ignored;
    auto hit = input_->layout.HitTest((e.position - t.offset) / t.scale);
    auto initial = input_->layout.HitTest((from - t.offset) / t.scale);
    if (!hit && !initial && input_->request) {
      input_->request(std::nullopt);
      return PointerResult::Handled;
    }
    if (!hit || !initial || hit->kind != initial->kind || hit->id != initial->id) return PointerResult::Ignored;
    if (input_->request) input_->request(DiagramElementKey{hit->kind, hit->id});
    if (input_->click) input_->click(*hit);
    return PointerResult::Handled;
  }

private:
  std::shared_ptr<Input> input_;
  std::optional<Point> down_;
  std::int64_t pointer_ = 0;
};

namespace {

Point VisibleCenter(const Presentation& p, Size size, const ScrollController& scroll) {
  Point center{size.width / 2, size.height / 2};
  if (p.overflow == DiagramOverflow::HorizontalScroll) {
    const auto metrics = scroll.Metrics();
    if (metrics.viewport_extent > 0) center.x = metrics.offset + metrics.viewport_extent / 2;
  }
  return center;
}

Navigation Place(const Presentation& p, Size size, float zoom, Point offset) {
  const Point shift = Point{size.width / 2, size.height / 2} * (zoom - 1);
  return {zoom, Viewport(p, size, {zoom, offset + shift}).offset + shift};
}

bool Navigate(const State<Navigation>& nav, const Presentation& p, Size size, float by, Point pan, Point pivot) {
  const auto old = Viewport(p, size, nav);
  const float zoom = std::clamp(nav->zoom * by, 1.F, 12.F);
  const auto offset = pivot - (pivot - pan - old.offset) * (zoom / nav->zoom);
  const auto value = Place(p, size, zoom, offset);
  if (value == static_cast<Navigation>(nav)) return false;
  nav = value;
  return true;
}

View Interactive(View canvas, const Presentation& p, const State<Navigation>& nav, std::shared_ptr<Size> viewport,
                 ScrollController scroll) {
  auto update = [nav, p, viewport, scroll](float by, Point pan, std::optional<Point> focus) {
    return Navigate(nav, p, *viewport, by, pan, focus ? *focus : VisibleCenter(p, *viewport, scroll));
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
        return e.phase != ScrollPhase::Cancel && e.delta_y != 0 &&
               update(std::exp(std::clamp(-e.delta_y * .0025F, -1.F, 1.F)), {}, {});
      });
}

[[huxerui::composable]] View BuildDiagramView(std::shared_ptr<const DiagramConfig> config) {
  const auto& theme = UseTheme();
  const auto style = config->style.value_or(UseEnvironment<DiagramStyle>());
  const auto local = UseState(std::make_shared<DiagramCache>(1));
  const auto local_nav = UseState(Navigation{});
  const auto controller = config->zoomable ? config->controller : nullptr;
  const auto nav = controller ? controller->navigation : local_nav;
  const auto scroll = UseScrollController();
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
        .edge_spacing = config->edge_spacing.value_or(style.edge_spacing),
        .font_family = config->font_family.value_or(style.font_family.value_or(theme.typography.family)),
        .palette = config->palette.value_or(style.palette.value_or(DiagramPalette::FromTheme(theme))),
        .locale = std::string(UseEnvironment<Locale>().LanguageTag()),
        .layout_mode = config->layout_mode.value_or(style.layout_mode),
        .appearance = config->appearance.value_or(style.appearance),
        .edge_corner_radius = config->edge_corner_radius.value_or(style.edge_corner_radius),
        .edge_width = config->edge_width.value_or(style.edge_width),
        .node_border_width = config->node_border_width.value_or(style.node_border_width)};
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
  const auto highlight = LayoutAccess::Get(layout).Highlight(config->selected, config->related, theme.colors.primary);
  View canvas = Canvas([layout, p, current, highlight](PaintContext& paint, Size actual) {
    auto t = Viewport(p, actual, current);
    if (t.scale <= 0) return;
    paint.PushClip({0, 0, actual.width, actual.height});
    paint.PushTransform({.m11 = t.scale, .m22 = t.scale, .translate_x = t.offset.x, .translate_y = t.offset.y});
    LayoutAccess::Get(layout).Paint(paint, {}, {}, highlight);
    paint.PopTransform();
    paint.PopClip();
  });
  if (config->click || config->request || config->zoomable)
    canvas = std::move(canvas).With(Input{layout, p, current, metrics, config->click, controller, scroll,
                                         config->request});
  if (config->zoomable) canvas = Interactive(std::move(canvas), p, nav, metrics, scroll);
  if (p.overflow == DiagramOverflow::HorizontalScroll)
    canvas = ScrollView(std::move(canvas).With(Frame{.width = size.width, .height = size.height}))
                 .ScrollAxis(Axis::Horizontal)
                 .Controller(scroll);
  return DiagramContainer {std::move(canvas)}
    .LayoutValue<PresentationKey>(p)
    .With(Semantics{.role = SemanticRole::Image, .label = std::string(layout.Document().Source())});
}
}  // namespace
}  // namespace detail

DiagramController UseDiagramController(const std::source_location& location) {
  DiagramController result;
  result.binding_ = UseState(std::make_shared<detail::DiagramBinding>(), location);
  return result;
}

float DiagramController::Zoom() const {
  return binding_ ? binding_->navigation->zoom : 1.F;
}

bool DiagramController::ZoomBy(float factor) const {
  const auto input = detail::Mounted(binding_);
  if (!input || !std::isfinite(factor) || factor <= 0) return false;
  const auto& p = input->presentation;
  const auto size = *input->viewport;
  detail::Navigate(binding_->navigation, p, size, factor, {}, detail::VisibleCenter(p, size, input->scroll));
  return true;
}

bool DiagramController::ResetView() const {
  const auto input = detail::Mounted(binding_);
  if (!input) return false;
  binding_->navigation = detail::Navigation{};
  if (input->presentation.overflow == DiagramOverflow::HorizontalScroll) input->scroll.ScrollTo(0);
  return true;
}

bool DiagramController::FocusElement(const DiagramElementKey& key) const {
  const auto input = detail::Mounted(binding_);
  if (!input) return false;
  const auto& scene = detail::LayoutAccess::Get(input->layout);
  const auto& p = input->presentation;
  const auto size = *input->viewport;
  for (std::size_t i = 0; i < scene.elements.size(); ++i) {
    const auto& element = scene.elements[i];
    if (element.kind != key.kind || element.id != key.id) continue;
    auto rect = element.bounds;
    const auto& hit = scene.hits[i];
    for (const auto& label : {hit.label, hit.multiplicity[0], hit.multiplicity[1]})
      if (!label.IsEmpty())
        rect = detail::Bounds({{rect.x, rect.y}, {rect.x + rect.width, rect.y + rect.height},
                               {label.x, label.y}, {label.x + label.width, label.y + label.height}});
    const auto center = detail::Center(rect);
    float width = size.width;
    if (p.overflow == DiagramOverflow::HorizontalScroll) {
      const auto metrics = input->scroll.Metrics();
      if (metrics.viewport_extent > 0) width = std::min(width, metrics.viewport_extent);
      input->scroll.ScrollTo(std::max(0.F, center.x - width / 2));
    }
    const float base = detail::Viewport(p, size, {}).scale;
    const float fit = std::min(width / (rect.width + 32.F), size.height / (rect.height + 32.F));
    const float zoom = std::clamp(fit / base, 1.F, 12.F);
    const auto pivot = detail::VisibleCenter(p, size, input->scroll);
    binding_->navigation = detail::Place(p, size, zoom, pivot - center * (zoom * base));
    return true;
  }
  return false;
}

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
                    .palette = style.palette,
                    .edge_corner_radius = style.edge_corner_radius,
                    .edge_width = style.edge_width,
                    .node_border_width = style.node_border_width});
  return Change([&](auto& c) { c.style = std::move(style); });
}

Diagram Diagram::FontSize(float size) && {
  detail::Validate({.font_size = size});
  return Change([&](auto& c) { c.font_size = size; });
}

Diagram Diagram::FontFamily(huxerui::FontFamily family) && {
  return Change([&](auto& c) { c.font_family = std::move(family); });
}

Diagram Diagram::Palette(DiagramPalette palette) && {
  detail::Validate({.palette = palette});
  return Change([&](auto& c) { c.palette = std::move(palette); });
}

Diagram Diagram::NodeSpacing(float spacing) && {
  detail::Validate({.node_spacing = spacing});
  return Change([&](auto& c) { c.node_spacing = spacing; });
}

Diagram Diagram::RankSpacing(float spacing) && {
  detail::Validate({.rank_spacing = spacing});
  return Change([&](auto& c) { c.rank_spacing = spacing; });
}

Diagram Diagram::EdgeSpacing(float spacing) && {
  detail::Validate({.edge_spacing = spacing});
  return Change([&](auto& c) { c.edge_spacing = spacing; });
}

Diagram Diagram::LayoutMode(DiagramLayoutMode mode) && {
  return Change([&](auto& c) { c.layout_mode = mode; });
}

Diagram Diagram::Appearance(DiagramAppearance appearance) && {
  return Change([&](auto& c) { c.appearance = appearance; });
}

Diagram Diagram::EdgeCornerRadius(float radius) && {
  detail::Validate({.edge_corner_radius = radius});
  return Change([&](auto& c) { c.edge_corner_radius = radius; });
}

Diagram Diagram::EdgeWidth(float width) && {
  detail::Validate({.edge_width = width});
  return Change([&](auto& c) { c.edge_width = width; });
}

Diagram Diagram::NodeBorderWidth(float width) && {
  detail::Validate({.node_border_width = width});
  return Change([&](auto& c) { c.node_border_width = width; });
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

Diagram Diagram::Controller(DiagramController controller) && {
  return Change([&](auto& c) { c.controller = std::move(controller.binding_); });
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

Diagram Diagram::Selection(std::optional<DiagramElementKey> selected) && {
  return Change([&](auto& c) { c.selected = std::move(selected); });
}

Diagram Diagram::HighlightRelated(bool enabled) && {
  return Change([&](auto& c) { c.related = enabled; });
}

Diagram Diagram::OnSelectionRequested(std::function<void(std::optional<DiagramElementKey>)> callback) && {
  return Change([&](auto& c) { c.request = std::move(callback); });
}

Diagram Diagram::OnElementClick(std::function<void(const DiagramElement&)> callback) && {
  return Change([&](auto& c) { c.click = std::move(callback); });
}
}  // namespace huxerui::diagram
