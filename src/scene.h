#pragma once

#include "parser/model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <variant>

#include <huxerui/diagram/layout.h>

namespace huxerui::diagram::detail {

struct Box {
  Rect bounds;
  Color fill, stroke;
  float radius, width;
};

struct Line {
  std::vector<Point> points;
  Color stroke;
  float width;
  bool dashed;
  std::optional<Color> fill;
};

struct Label {
  Rect bounds;
  Point baseline;
  std::string text;
  TextStyle style;
};

struct GraphRoute {
  std::vector<Point> points;
  Point label;
  bool orthogonal = false;
  bool returning = false;
  bool detached = false;
  std::array<Rect, 2> multiplicity{};
};

class Builder;
void RouteGraph(Builder& builder, const Model& model, std::span<const Rect> nodes,
                std::span<GraphRoute> routes, std::vector<Rect>& obstacles);
void FinishGraphRoutes(Builder& builder, const Model& model, std::span<GraphRoute> routes,
                       std::vector<Rect>& obstacles);
std::vector<Point> FinishConnector(std::vector<Point> points, const DiagramLayoutOptions& options,
                                   float marker = 0);

struct HitRegion {
  std::vector<Point> line;
  Rect label;
  // Endpoints borrow identifiers from the document retained by the scene.
  std::string_view from{}, to{};
  std::size_t command_end = 0;
  std::array<Rect, 2> multiplicity{};
  float line_radius = 5.F;
};

enum class Emphasis { Normal, Muted, Related, Selected };

struct HighlightStyle {
  std::vector<Emphasis> elements;
  Color accent;
};

struct Scene {
  DiagramDocument document;
  Size size;
  std::string locale;
  std::optional<Color> background;
  std::vector<std::variant<Box, Line, Label>> commands;
  std::vector<DiagramElement> elements;
  std::vector<HitRegion> hits;
  // Commands before this offset belong to the chart background, outside selectable elements.
  std::size_t first_element_command = 0;
  HighlightStyle Highlight(const std::optional<DiagramElementKey>& key, bool related, Color accent) const;
  void Paint(PaintContext& paint, Point origin, std::optional<Color> backdrop,
             const HighlightStyle& highlight = {}) const;
};

struct LayoutAccess {
  static const Scene& Get(const DiagramLayout& layout) { return *layout.scene_; }
};

inline Color LabelInk(Color fill) {
  const float brightness = fill.red * .299F + fill.green * .587F + fill.blue * .114F;
  return brightness > .53F ? Color::Rgb(22, 30, 44) : Color::Rgb(255, 255, 255);
}

inline Color MixColor(Color a, Color b, float t) {
  return {a.red + (b.red - a.red) * t, a.green + (b.green - a.green) * t,
          a.blue + (b.blue - a.blue) * t, a.alpha + (b.alpha - a.alpha) * t};
}

inline Rect Centered(Point p, Size size) {
  return {p.x - size.width / 2, p.y - size.height / 2, size.width, size.height};
}

inline Point Center(Rect r) {
  return {r.x + r.width / 2, r.y + r.height / 2};
}

inline Point Unit(Point delta) {
  const float len = std::hypot(delta.x, delta.y);
  return len > 0.001F ? delta / len : Point{1, 0};
}

inline Point Normal(Point p) {
  return {-p.y, p.x};
}

inline Rect Pad(Rect r, float d) {
  return {r.x - d, r.y - d, r.width + 2 * d, r.height + 2 * d};
}

Rect Bounds(const std::vector<Point>& path);
std::vector<Point> Ellipse(Rect r);

enum class Tip { None, Filled, Open, Triangle, Diamond, SolidDiamond, Circle, Cross, Lollipop };

class Builder {
public:
  Builder(Scene& scene, TextMeasurer& measurer, const DiagramLayoutOptions& options);
  Size Measure(std::string_view text, bool bold = false, bool italic = false) const;
  void Text(std::string_view text, Point center, Color color, bool bold = false, bool italic = false,
            bool underline = false, bool left = false);
  void RectBox(Rect rect, Color fill, Color stroke, float radius = 0, float width = 1.4F);
  void Header(Rect frame, float height, float radius, float border, Color fill);
  void PathLine(std::vector<Point> points, Color color, float width = 1.5F, bool dashed = false,
                std::optional<Color> fill = {});
  void Arrow(Point tip, Point inside, Tip kind, Color color, float width = 1.6F);
  void Element(DiagramElement item, HitRegion hit = {});
  void Finish();
  Size MeasureRequirement(const Node& node);
  void DrawRequirement(const Node& node, Rect bounds, bool verifier);
  Size MeasureEntity(const Node& entity);
  void DrawEntity(const Node& entity, Rect bounds, const NodeStyle& style);
  float CardinalityLength() const;
  void Cardinality(Point tip, Point inside, EdgeEnd end, Color color, float width);
  void DrawGraph(const Model& model);
  void PlaceSwimlanes(const Graph& graph, std::span<Rect> nodes, std::span<GraphRoute> routes);
  Color SeriesColor(std::size_t index) const;
  Color LaneColor(std::size_t index) const;
  void DrawActor(Point head, std::optional<Color> color = {});
  void DrawMindMap(const Graph& graph);
  void DrawArchitecture(const Architecture& diagram);
  void DrawGantt(const Schedule& schedule);
  void DrawSequence(const Sequence& seq);

  Scene& scene;
  TextMeasurer& measurer;
  const DiagramLayoutOptions& options;
  const DiagramPalette palette;
  const bool graph_style;
  const float em;
  const float line_height;

private:
  Font FontFor(bool bold, bool italic) const;
  Rect extent_{};
  bool has_extent_ = false;
  void Include(Rect r);
};

void Validate(const DiagramLayoutOptions& options);
void Validate(Color color);

}  // namespace huxerui::diagram::detail
