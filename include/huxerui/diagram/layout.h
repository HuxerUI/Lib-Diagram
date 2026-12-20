#pragma once

/// @file
/// @brief Diagram measurement, native drawing, hit testing and image export.

#include <optional>

#include <huxerui/bitmap.h>
#include <huxerui/diagram/document.h>
#include <huxerui/paint.h>
#include <huxerui/theme.h>

namespace huxerui::diagram {

/// @brief Colors shared by native painting, SVG export and bitmap rendering.
///
/// Start with Light(), Dark() or FromTheme() and override individual colors as needed.
/// All channels, including alpha, must be finite and in the range [0, 1].
struct DiagramPalette {
  /// Scene background. Leave unset to preserve transparency.
  std::optional<Color> background;
  /// Text in nodes, class members, groups, participant headers and notes.
  Color text;
  /// Fill for nodes, classes, participant headers and activation bars.
  Color node_fill;
  /// Outline of nodes, classes and participant headers.
  Color node_border;
  /// Stroke for connectors, message lines and arrowheads.
  Color edge;
  /// Text for edge labels, relationship multiplicities and sequence messages.
  Color edge_label;
  /// Fill for subgraphs, namespaces and sequence frames.
  Color group_fill;
  /// Stroke for group outlines, sequence lifelines and branch separators.
  Color group_border;
  /// Text for sequence block keywords such as alt and loop.
  Color accent;
  /// Background of sequence and class notes.
  Color note_fill;
  /// Outline of sequence and class notes.
  Color note_border;
  /// Optional fill for decision diamonds and state choices.
  std::optional<Color> decision_fill{};
  /// Optional fill for named component ports.
  std::optional<Color> port_fill{};
  /// Optional fill for the class name compartment.
  std::optional<Color> class_header_fill{};
  /// Optional color for connections going against the rank direction.
  std::optional<Color> return_edge{};
  /// Optional fill for entity names above their attribute rows.
  std::optional<Color> entity_header_fill{};
  /// Optional fill for requirement names and identifiers.
  std::optional<Color> requirement_header_fill{};
  /// Optional fill for external element names in requirement diagrams.
  std::optional<Color> element_header_fill{};

  /// @return The default palette for layout on a light surface.
  static DiagramPalette Light();

  /// @return A palette for layout on a dark surface.
  static DiagramPalette Dark();

  /// @brief Resolves diagram colors from HuxerUI semantic colors.
  /// @param theme Theme to sample when creating this palette.
  /// @return A palette with no explicit background, suitable for drawing over the theme's surface.
  static DiagramPalette FromTheme(const ThemeSpec& theme);

  bool operator==(const DiagramPalette&) const = default;
};

/// @brief Placement and routing policy for a diagram.
enum class DiagramLayoutMode {
  /// Keep the original layout and label positions.
  Classic,
  /// Prefer horizontal and vertical segments, falling back to the original path when blocked.
  Orthogonal,
  /// Fit Gantt charts, sequence diagrams and mind maps to their content, independent of view size and zoom.
  Adaptive
};

/// @brief Visual treatment of supported graph elements.
enum class DiagramAppearance {
  /// Use the original node and edge colors.
  Classic,
  /// Emphasize roles such as branch roots, interaction frames, task states and compartment headers.
  Layered
};

/// @brief Checks the layout modes available to a diagram family.
/// @param type Diagram family to inspect before parsing a document.
/// @param mode Layout policy to check.
/// @return True when the family supports the policy. Unknown has no supported modes.
bool SupportsLayoutMode(DiagramType type, DiagramLayoutMode mode) noexcept;

/// @brief Checks the layout policy for a specific parsed document.
/// @param document Parsed diagram, including any layout constraints in the source.
/// @param mode Layout policy to check.
/// @return False for empty or invalid documents and unsupported policies.
bool SupportsLayoutMode(const DiagramDocument& document, DiagramLayoutMode mode) noexcept;

/// @brief Checks the visual presets available to a diagram family.
/// @param type Diagram family to inspect before parsing a document.
/// @param appearance Visual preset to check.
/// @return True when the family supports the preset. Unknown has no supported presets.
bool SupportsAppearance(DiagramType type, DiagramAppearance appearance) noexcept;

/// @brief Checks a visual preset for a specific parsed document.
/// @param document Parsed diagram, including any presentation constraints in the source.
/// @param appearance Visual preset to check.
/// @return False for empty or invalid documents and unsupported presets.
bool SupportsAppearance(const DiagramDocument& document, DiagramAppearance appearance) noexcept;

/// @brief Text, geometry and colors used to measure a document.
///
/// Distances are in device-independent pixels (DIPs). Spacing and padding must
/// be finite and nonnegative. These defaults are independent of the view environment.
struct DiagramLayoutOptions {
  /// Positive, finite text size used for both measurement and drawing.
  float font_size = 14.0F;
  /// Minimum gap between peers or neighboring sequence participant headers.
  float node_spacing = 32.0F;
  /// Distance between graph layers along the flow direction.
  float rank_spacing = 56.0F;
  /// Spacing used to route graph edges or separate sequence rows.
  float edge_spacing = 16.0F;
  /// Space added around the complete scene, included in DiagramLayout::MeasuredSize().
  EdgeInsets padding = EdgeInsets::All(16.0F);
  /// Font family for labels and members. An unset value selects the system font.
  std::optional<FontFamily> font_family{};
  /// Scene colors. An unset value selects DiagramPalette::Light().
  std::optional<DiagramPalette> palette{};
  /// Locale tag passed to the text shaper. Leave empty for the platform default.
  std::string locale{};
  /// Layout policy. Unsupported modes keep the diagram's classic geometry.
  DiagramLayoutMode layout_mode = DiagramLayoutMode::Classic;
  /// Color treatment, independent of layout.
  DiagramAppearance appearance = DiagramAppearance::Classic;
  /// Maximum radius of orthogonal bends in DIPs. Use zero for sharp corners.
  float edge_corner_radius = 8.F;
  /// Positive connector width in DIPs. Thick connections use twice this width.
  float edge_width = 1.6F;
  /// Positive node border width in DIPs unless overridden by the document.
  float node_border_width = 1.5F;

  bool operator==(const DiagramLayoutOptions&) const = default;
};

/// @brief Output settings for DiagramLayout::ToSvg().
struct DiagramSvgOptions {
  /// Replaces the scene background for this export only. An unset value preserves it.
  std::optional<Color> background{};
  /// Positive, finite multiplier for SVG width and height. The logical viewBox stays unchanged.
  float scale = 1.0F;
};

/// @brief Identifies the object returned by hit testing or a click callback.
enum class DiagramElementKind {
  /// A flowchart node, activity step or mind map topic.
  Node,
  /// A graph connector, state transition, relationship or explicit Gantt dependency.
  Edge,
  /// A subgraph, namespace, composite state, system boundary, service group, schedule section or frame.
  Group,
  /// A sequence participant or actor header.
  Participant,
  /// A sequence message, including a self message.
  Message,
  /// A diagram caption or a note attached to an element.
  Note,
  /// A class box with its member compartments.
  Class,
  /// A simple state or a start, stop, choice, fork or join symbol.
  State,
  /// An entity header and its attribute table.
  Entity,
  /// One entity attribute row, identified by the entity ID and attribute name.
  Attribute,
  /// A UML actor and its display name.
  Actor,
  /// An elliptical or rectangular use case.
  UseCase,
  /// A service icon and its label in an architecture diagram.
  Service,
  /// A connection point shared by multiple architecture links.
  Junction,
  /// A task interval on the Gantt time axis.
  Task,
  /// A single event on the Gantt time axis.
  Milestone,
  /// A named requirement or constraint, identified by its declaration name.
  Requirement,
  /// An external element referenced by a requirement diagram.
  RequirementElement,
  /// A software component or data store in a component diagram.
  Component,
  /// A named interface in a component diagram.
  Interface,
  /// A named connection point on a component boundary.
  Port
};

/// @brief An object in the measured scene and its location in the original source.
struct DiagramElement {
  /// Category used to distinguish objects with similar labels.
  DiagramElementKind kind;
  /// Source identifier or a generated ordinal ID that may change after edits.
  std::string id;
  /// Display label or message text. Unlabeled connectors have an empty string.
  std::string label;
  /// Hit bounds in unscaled DIPs. A connector's label may extend beyond these bounds.
  Rect bounds;
  /// Byte range of the source statement associated with this object.
  DiagramSourceRange source_range;
};

/// @brief Identifies one element within a diagram, independently of its measured position.
/// Generated ordinal IDs are local to a source revision. Clear them after editing the source.
struct DiagramElementKey {
  /// Category of the element returned by DiagramLayout::Elements().
  DiagramElementKind kind;
  /// Source identifier or generated identifier from DiagramElement::id.
  std::string id;

  bool operator==(const DiagramElementKey&) const = default;
};

namespace detail {
struct Scene;
struct LayoutAccess;
}

/// @brief Immutable measured scene shared by views, hit testing and export.
///
/// Copies share the scene and its source document. Use and release the layout on the
/// measuring thread. Android and Web require the application thread and a live platform
/// host for platform measurement and rasterization.
class DiagramLayout final {
public:
  /// Creates an empty layout with a zero natural size.
  DiagramLayout();

  /// @return True when the scene has no drawing commands.
  bool Empty() const noexcept;

  /// @return A reference to the source document, valid while the scene is retained.
  const DiagramDocument& Document() const noexcept;

  /// @return The full size in DIPs including padding, independent of view zoom and clipping.
  Size MeasuredSize() const noexcept;

  /// @brief Replays the scene into an active paint context.
  /// @param context Drawing destination borrowed for the duration of the call.
  /// @param origin Position of the padded scene's top-left corner in local DIPs.
  void Paint(PaintContext& context, Point origin = {}) const;

  /// @brief Records the full scene for reuse in a HuxerUI drawing.
  /// @param background Optional replacement for the scene background.
  /// @return Drawing commands in natural diagram coordinates, empty for an empty layout.
  /// @throws std::invalid_argument If a supplied background channel is outside [0, 1] or nonfinite.
  Drawing ToDrawing(std::optional<Color> background = {}) const;

  /// @brief Serializes the full scene as standalone SVG with selectable text.
  /// @param options Output scale and optional background override.
  /// @return UTF-8 SVG markup, or an empty string for an empty layout.
  /// @throws std::invalid_argument If the scale, scaled dimensions or background channels are invalid.
  std::string ToSvg(const DiagramSvgOptions& options = {}) const;

  /// @brief Rasterizes the full scene for Bitmap::EncodeAsync() or Bitmap::SaveAsync().
  /// @param scale Physical pixels per DIP. Use 2.F for twice the natural width and height.
  /// @param background Optional replacement for the scene background.
  /// @return The bitmap, SnapshotError::Unavailable for an empty layout, or a renderer error.
  /// @throws std::invalid_argument If the scale is nonpositive or nonfinite, or a color channel is invalid.
  /// @code{.cpp}
  /// huxerui::Task<bool> SavePng(huxerui::diagram::DiagramLayout layout, huxerui::File file) {
  ///   auto image = layout.RenderBitmap(2.F);
  ///   if (!image.Succeeded()) co_return false;
  ///   co_return co_await image->SaveAsync(file, {.format = huxerui::ImageFormat::Png});
  /// }
  /// @endcode
  Result<Bitmap, SnapshotError> RenderBitmap(float scale = 1.0F, std::optional<Color> background = {}) const;

  /// @return Visible elements in drawing order, valid while the scene is retained.
  std::span<const DiagramElement> Elements() const noexcept;

  /// @brief Tests elements from front to back, including connector labels and paths.
  /// @param point Position in unscaled DIPs relative to the padded scene's top-left corner.
  /// @return A copy of the first matching element, or std::nullopt if the point misses every element.
  std::optional<DiagramElement> HitTest(Point point) const;

  bool operator==(const DiagramLayout&) const noexcept = default;

private:
  explicit DiagramLayout(std::shared_ptr<const detail::Scene> scene);
  std::shared_ptr<const detail::Scene> scene_;
  friend struct detail::LayoutAccess;
  friend Result<DiagramLayout, DiagramDiagnostic> LayoutDiagram(const DiagramDocument&, const DiagramLayoutOptions&,
                                                                TextMeasurer*);
};

/// @brief Measures text and places all elements of a parsed diagram.
/// @param document Snapshot returned by ParseDiagram() or DiagramCache::Parse().
/// @param options Typography, spacing, padding and colors used to build the scene.
/// @param measurer Borrowed for this call. Passing nullptr requests a platform text measurer.
/// @return A measured scene, the first parse error, or a diagnostic for an empty document or layout failure.
/// @throws std::invalid_argument If a dimension or color channel is invalid.
/// @code{.cpp}
/// auto document = huxerui::diagram::ParseMermaid("flowchart LR\nA --> B");
/// auto result = huxerui::diagram::LayoutDiagram(document, {.font_size = 16.F});
/// if (result.Succeeded()) {
///   auto svg = result->ToSvg({.scale = 2.F});
/// }
/// @endcode
Result<DiagramLayout, DiagramDiagnostic> LayoutDiagram(const DiagramDocument& document,
                                                       const DiagramLayoutOptions& options = {},
                                                       TextMeasurer* measurer = nullptr);

/// @brief Keeps separate least-recently-used caches for parsed documents and measured scenes.
///
/// Use one cache per UI thread. Eviction releases the cache's references. Copies already
/// held by views or callers remain usable.
class DiagramCache final {
public:
  /// @brief Creates an empty cache.
  /// @param capacity Maximum entries in each of the two caches.
  /// @throws std::invalid_argument If capacity is zero.
  explicit DiagramCache(std::size_t capacity = 32);
  /// Releases the cached documents and layouts.
  ~DiagramCache();

  DiagramCache(const DiagramCache&) = delete;
  DiagramCache& operator=(const DiagramCache&) = delete;

  /// @brief Reuses a document when both its source and parsing limits match.
  /// @param source UTF-8 diagram text without Markdown fences.
  /// @param options Language and limits passed to ParseDiagram() on a cache miss.
  /// @return A shared document snapshot. Oversized input is diagnosed without being cached.
  /// @throws std::invalid_argument If any parsing limit is zero.
  DiagramDocument Parse(std::string_view source, const DiagramParseOptions& options = {});

  /// @brief Reuses a successful layout for the same document, options and measuring service.
  /// @param document Parsed snapshot. Copies of one document share a cache key.
  /// @param options Resolved layout options, including locale and palette.
  /// @param measurer Text measurer identified by its address, or nullptr for platform measurement.
  /// @return A cached scene or the result of LayoutDiagram(). Failures are not cached.
  /// @throws std::invalid_argument If a dimension or color channel is invalid.
  Result<DiagramLayout, DiagramDiagnostic> Layout(const DiagramDocument& document,
                                                  const DiagramLayoutOptions& options = {},
                                                  TextMeasurer* measurer = nullptr);

  /// Clears both caches. Call after changing installed fonts or replacing a text measurement service.
  void Clear();

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace huxerui::diagram
