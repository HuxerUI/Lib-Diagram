#include "scene.h"

#include <list>
#include <stdexcept>

namespace huxerui::diagram {
namespace {

bool SupportsOrthogonal(DiagramType type) {
  return type == DiagramType::Flowchart || type == DiagramType::Component || type == DiagramType::Class ||
         type == DiagramType::State || type == DiagramType::Activity || type == DiagramType::EntityRelationship ||
         type == DiagramType::Requirement || type == DiagramType::UseCase || type == DiagramType::Swimlane ||
         type == DiagramType::Architecture;
}

bool CanDisplay(const DiagramDocument& document) {
  return !document.Empty() && !document.HasErrors();
}

}  // namespace

bool SupportsLayoutMode(DiagramType type, DiagramLayoutMode mode) noexcept {
  if (mode == DiagramLayoutMode::Classic) return type != DiagramType::Unknown;
  if (mode == DiagramLayoutMode::Adaptive) return type == DiagramType::Gantt;
  return mode == DiagramLayoutMode::Orthogonal && SupportsOrthogonal(type);
}

bool SupportsLayoutMode(const DiagramDocument& document, DiagramLayoutMode mode) noexcept {
  return CanDisplay(document) && SupportsLayoutMode(document.Type(), mode);
}

bool SupportsAppearance(DiagramType type, DiagramAppearance appearance) noexcept {
  if (appearance == DiagramAppearance::Classic) return type != DiagramType::Unknown;
  return appearance == DiagramAppearance::Layered && type != DiagramType::Unknown &&
         type != DiagramType::Sequence && type != DiagramType::MindMap;
}

bool SupportsAppearance(const DiagramDocument& document, DiagramAppearance appearance) noexcept {
  return CanDisplay(document) && SupportsAppearance(document.Type(), appearance);
}

DiagramPalette DiagramPalette::Light() {
  return {{},
          Color::Rgb(26, 42, 66),
          Color::Rgb(238, 244, 255),
          Color::Rgb(83, 116, 191),
          Color::Rgb(75, 94, 128),
          Color::Rgb(42, 60, 92),
          Color::Rgb(235, 240, 249, 0.56F),
          Color::Rgb(157, 175, 202),
          Color::Rgb(51, 87, 185),
          Color::Rgb(255, 245, 201),
          Color::Rgb(203, 160, 73)};
}

DiagramPalette DiagramPalette::Dark() {
  return {{},
          Color::Rgb(232, 239, 255),
          Color::Rgb(32, 52, 87),
          Color::Rgb(124, 160, 242),
          Color::Rgb(167, 187, 223),
          Color::Rgb(211, 222, 244),
          Color::Rgb(44, 57, 81, 0.56F),
          Color::Rgb(97, 119, 158),
          Color::Rgb(147, 184, 255),
          Color::Rgb(82, 63, 22),
          Color::Rgb(221, 185, 100)};
}

DiagramPalette DiagramPalette::FromTheme(const ThemeSpec& theme) {
  const auto& c = theme.colors;
  auto group = c.surface_container_highest;
  group.alpha = 0.48F;
  return {{},        c.on_surface, c.primary_container,   c.primary,  c.outline, c.on_surface_variant, group,
          c.outline, c.primary,    c.secondary_container, c.secondary};
}

DiagramLayout::DiagramLayout() : scene_(std::make_shared<detail::Scene>()) {}

DiagramLayout::DiagramLayout(std::shared_ptr<const detail::Scene> scene) : scene_(std::move(scene)) {}

bool DiagramLayout::Empty() const noexcept {
  return scene_->commands.empty();
}

Size DiagramLayout::MeasuredSize() const noexcept {
  return scene_->size;
}

const DiagramDocument& DiagramLayout::Document() const noexcept {
  return scene_->document;
}

std::span<const DiagramElement> DiagramLayout::Elements() const noexcept {
  return scene_->elements;
}

Result<DiagramLayout, DiagramDiagnostic> LayoutDiagram(const DiagramDocument& document,
                                                       const DiagramLayoutOptions& options,
                                                       TextMeasurer* measurer) {
  using Output = Result<DiagramLayout, DiagramDiagnostic>;
  detail::Validate(options);
  for (const auto& issue : document.Diagnostics())
    if (issue.severity == DiagramDiagnosticSeverity::Error) return Output::Failure(issue);
  if (document.Empty())
    return Output::Failure({DiagramErrorCode::EmptyDiagram, DiagramDiagnosticSeverity::Error, {}, "Empty diagram"});
  try {
    auto owned = measurer ? nullptr : TextMeasurer::Create();
    if (!measurer) measurer = owned.get();
    if (!measurer) throw std::runtime_error("Text measurement is unavailable");
    const auto& model = detail::DocumentAccess::Get(document);
    auto scene = std::make_shared<detail::Scene>();
    scene->document = document;
    detail::Builder builder(*scene, *measurer, options);
    if (document.Type() == DiagramType::Sequence)
      builder.DrawSequence(model.sequence);
    else if (document.Type() == DiagramType::MindMap)
      builder.DrawMindMap(model.graph);
    else if (document.Type() == DiagramType::Architecture)
      builder.DrawArchitecture(model.architecture);
    else if (document.Type() == DiagramType::Gantt)
      builder.DrawGantt(model.schedule);
    else
      builder.DrawGraph(model);
    builder.Finish();
    return Output::Success(DiagramLayout(std::move(scene)));
  } catch (const std::exception& ex) {
    return Output::Failure({DiagramErrorCode::LayoutFailed, DiagramDiagnosticSeverity::Error, {}, ex.what()});
  }
}

void DiagramLayout::Paint(PaintContext& context, Point origin) const {
  scene_->Paint(context, origin, {});
}

Drawing DiagramLayout::ToDrawing(std::optional<Color> background) const {
  if (background) detail::Validate(*background);
  Drawing result;
  if (!Empty()) {
    PaintContext paint(result, {0, 0, scene_->size.width, scene_->size.height});
    scene_->Paint(paint, {}, background);
    paint.Finish();
  }
  return result;
}

Result<Bitmap, SnapshotError> DiagramLayout::RenderBitmap(float scale, std::optional<Color> background) const {
  if (!std::isfinite(scale) || scale <= 0) throw std::invalid_argument("Invalid image scale");
  if (Empty()) return Result<Bitmap, SnapshotError>::Failure(SnapshotError::Unavailable);
  return ToDrawing(background).RenderBitmap(MeasuredSize(), scale);
}

std::optional<DiagramElement> DiagramLayout::HitTest(Point p) const {
  for (auto i = scene_->elements.size(); i > 0; --i) {
    const auto& element = scene_->elements[i - 1];
    const auto& hit = scene_->hits[i - 1];
    if (!hit.label.IsEmpty() && hit.label.Contains(p)) return element;
    for (const auto& box : hit.multiplicity)
      if (!box.IsEmpty() && box.Contains(p)) return element;
    if (!element.bounds.Contains(p)) continue;
    if (hit.line.empty()) return element;
    for (std::size_t j = 1; j < hit.line.size(); ++j) {
      Point a = hit.line[j - 1], v = hit.line[j] - a, q = p - a;
      const float len = v.x * v.x + v.y * v.y;
      const float t = len ? std::clamp((v.x * q.x + v.y * q.y) / len, 0.0F, 1.0F) : 0;
      Point delta = q - v * t;
      if (delta.x * delta.x + delta.y * delta.y <= hit.line_radius * hit.line_radius) return element;
    }
  }
  return {};
}

struct DiagramCache::Impl {
  struct Parsed {
    DiagramParseOptions options;
    DiagramDocument document;
  };

  struct Placed {
    DiagramLayoutOptions options;
    TextMeasurer* measurer;
    DiagramLayout layout;
  };

  std::size_t capacity;
  std::list<Parsed> parsed;
  std::list<Placed> placed;
};

DiagramCache::DiagramCache(std::size_t capacity) : impl_(std::make_unique<Impl>()) {
  if (!capacity) throw std::invalid_argument("Empty diagram cache");
  impl_->capacity = capacity;
}

DiagramCache::~DiagramCache() = default;

DiagramDocument DiagramCache::Parse(std::string_view source, const DiagramParseOptions& options) {
  auto& list = impl_->parsed;
  for (auto it = list.begin(); it != list.end(); ++it)
    if (it->document.Source() == source && it->options == options) {
      list.splice(list.begin(), list, it);
      return list.front().document;
    }
  auto doc = ParseDiagram(source, options);
  if (source.size() <= options.max_input_bytes) {
    list.push_front({options, doc});
    if (list.size() > impl_->capacity) list.pop_back();
  }
  return doc;
}

Result<DiagramLayout, DiagramDiagnostic> DiagramCache::Layout(const DiagramDocument& document,
                                                              const DiagramLayoutOptions& options,
                                                              TextMeasurer* measurer) {
  auto& list = impl_->placed;
  for (auto it = list.begin(); it != list.end(); ++it)
    if (it->layout.Document() == document && it->options == options && it->measurer == measurer) {
      list.splice(list.begin(), list, it);
      return Result<DiagramLayout, DiagramDiagnostic>::Success(list.front().layout);
    }
  auto result = LayoutDiagram(document, options, measurer);
  if (result.Succeeded()) {
    list.push_front({options, measurer, result.Value()});
    if (list.size() > impl_->capacity) list.pop_back();
  }
  return result;
}

void DiagramCache::Clear() {
  impl_->parsed.clear();
  impl_->placed.clear();
}
}  // namespace huxerui::diagram
