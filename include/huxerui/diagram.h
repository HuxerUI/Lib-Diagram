#pragma once

/// @file
/// @brief Native diagram views, parsing, layout and export.
///
/// Include this header and link HuxerUI::Diagram to use the complete API.

#include <functional>
#include <source_location>
#include <huxerui/diagram/layout.h>
#include <huxerui/environment.h>
#include <huxerui/view.h>

namespace huxerui::diagram {

/// @brief Controls how a diagram fits within the available viewport.
enum class DiagramOverflow {
  /// Shrinks uniformly to fit both dimensions without enlarging smaller diagrams.
  ScaleDown,
  /// Preserves the natural scale and allows horizontal scrolling.
  HorizontalScroll,
  /// Preserves the natural scale and clips content outside the viewport.
  Clip
};

/// @brief Selects the content displayed when parsing or layout fails.
enum class DiagramErrorMode {
  /// Shows the source, falling back to the diagnostic for invalid UTF-8 or oversized input.
  FallbackSource,
  /// Shows the first error message in the theme's error color.
  ShowDiagnostics,
  /// Returns an empty view.
  Empty
};

/// @brief Environment defaults for Diagram views.
///
/// Use ProvideEnvironment() to share a style across a subtree. Unset colors and typography
/// follow the active theme. A view constructed from a DiagramLayout keeps its measured appearance.
struct DiagramStyle {
  /// Scene colors. Defaults to DiagramPalette::FromTheme() for the active theme.
  std::optional<DiagramPalette> palette{};
  /// Text family. Defaults to the theme's typography family.
  std::optional<FontFamily> font_family{};
  /// Positive text size in DIPs. Defaults to the theme's medium body size.
  std::optional<float> font_size{};
  /// Minimum gap in DIPs between peers or adjacent sequence participants.
  float node_spacing = 32.0F;
  /// Gap in DIPs between successive graph layers.
  float rank_spacing = 56.0F;
  /// Spacing in DIPs for graph edges or sequence rows.
  float edge_spacing = 16.0F;
  /// Viewport behavior before interactive zoom is applied.
  DiagramOverflow overflow = DiagramOverflow::ScaleDown;
  /// Fallback for a parse or layout error.
  DiagramErrorMode error_mode = DiagramErrorMode::FallbackSource;
  /// Optional shared cache. Without one, each view keeps its most recent document and layout.
  std::shared_ptr<DiagramCache> cache{};
  /// Preferred layout policy. Unsupported modes keep the diagram's classic geometry.
  DiagramLayoutMode layout_mode = DiagramLayoutMode::Classic;
  /// Color treatment for supported graphs.
  DiagramAppearance appearance = DiagramAppearance::Classic;
  /// Maximum radius of orthogonal bends in DIPs. Use zero for sharp corners.
  float edge_corner_radius = 8.F;
  /// Positive connector width in DIPs for supported graphs.
  float edge_width = 1.6F;
  /// Positive node border width in DIPs for supported graphs.
  float node_border_width = 1.5F;

  /// @brief Supplies the environment default when no DiagramStyle is provided.
  /// @return A style that resolves typography and colors during composition.
  static DiagramStyle Default();

  /// @brief Captures typography and semantic colors from a theme.
  /// @param theme Theme whose palette, font family and medium body size should be used.
  /// @return A style with the captured values and default spacing and presentation.
  static DiagramStyle FromTheme(const ThemeSpec& theme);

  bool operator==(const DiagramStyle&) const = default;
};

namespace detail {
struct DiagramConfig;
struct DiagramBinding;
}

/// @brief App-thread handle for the navigation state of one zoomable Diagram.
/// Copies share a binding. Commands return false before measurement, after detachment,
/// or when zooming is disabled. They never change the scene or exported image.
class DiagramController final {
public:
  /// Creates a disconnected handle. Use UseDiagramController() to create a live handle.
  DiagramController() = default;

  /// @return Observable scale relative to the initial presentation, from 1 to 12.
  float Zoom() const;

  /// @brief Zooms around the visible viewport center, clamping to the gesture limits.
  /// @param factor Positive finite multiplier applied to the current zoom.
  /// @return True for an accepted command, even when the zoom is already at a limit.
  bool ZoomBy(float factor) const;

  /// @brief Restores the initial scale, pan and horizontal scroll position.
  /// @return True when the view accepted the command.
  bool ResetView() const;

  /// @brief Frames an element and its label within the available viewport.
  /// @param key Element kind and identifier in the currently displayed layout.
  /// @return True when the element was found in a measured zoomable view.
  bool FocusElement(const DiagramElementKey& key) const;

  bool operator==(const DiagramController&) const = default;

private:
  std::shared_ptr<detail::DiagramBinding> binding_;
  friend class Diagram;
  friend DiagramController UseDiagramController(const std::source_location&);
};

/// @brief Remembers a diagram controller in the current composition scope.
/// @param location Call site identifying this controller across recompositions.
/// @return A handle to bind to one Diagram using Controller().
/// @code{.cpp}
/// auto controller = UseDiagramController();
/// return Column {
///   Button("Reset").OnClick([controller] { controller.ResetView(); }),
///   Diagram(layout).Zoomable().Controller(controller),
/// };
/// @endcode
DiagramController UseDiagramController(const std::source_location& location = std::source_location::current());

/// @brief Displays a diagram on a native HuxerUI canvas.
///
/// Apply diagram options before View::With() or View::Key(). Explicit options override
/// the corresponding DiagramStyle fields. Zoom and alignment affect only the viewport.
/// @code{.cpp}
/// return huxerui::diagram::Diagram("flowchart LR\nA --> B")
///   .FontSize(16.F)
///   .Zoomable()
///   .Key("overview");
/// @endcode
class Diagram final : public View {
public:
  /// @brief Creates a view that parses and lays out its own copy of the source.
  /// @param source UTF-8 diagram text without a surrounding Markdown fence.
  explicit Diagram(std::string_view source);

  /// @brief Reuses a parsed document and resolves its appearance during composition.
  /// @param document Snapshot returned by ParseDiagram() or DiagramCache::Parse().
  explicit Diagram(DiagramDocument document);

  /// @brief Displays an existing scene without parsing or measuring it again.
  /// @param layout Measured snapshot with fixed geometry and colors. An empty layout draws nothing.
  explicit Diagram(DiagramLayout layout);

  /// @brief Replaces the environment style for this view.
  /// @param style Defaults used for options that have no explicit view override.
  /// @throws std::invalid_argument If a dimension or color channel is invalid.
  Diagram Style(DiagramStyle style) &&;

  /// @brief Sets the font size used for measurement and drawing.
  /// @param size Base text size in DIPs.
  /// @throws std::invalid_argument If the size is nonpositive or nonfinite.
  Diagram FontSize(float size) &&;

  /// @brief Overrides the style's font family during measurement and painting.
  /// @param family Font family to use for the diagram.
  Diagram FontFamily(huxerui::FontFamily family) &&;

  /// @brief Overrides the style's palette for this diagram.
  /// @param palette Colors used where the document supplies no explicit style.
  /// @throws std::invalid_argument If a color channel is invalid.
  Diagram Palette(DiagramPalette palette) &&;

  /// @brief Sets the minimum gap between peers or adjacent sequence participants.
  /// @param spacing Gap in DIPs.
  /// @throws std::invalid_argument If the spacing is negative or nonfinite.
  Diagram NodeSpacing(float spacing) &&;

  /// @brief Sets the gap between layers in a flowchart or class diagram.
  /// @param spacing Gap in DIPs along the graph direction.
  /// @throws std::invalid_argument If the spacing is negative or nonfinite.
  Diagram RankSpacing(float spacing) &&;

  /// @brief Sets the spacing between connectors or sequence rows.
  /// @param spacing Finite, nonnegative gap in DIPs.
  /// @throws std::invalid_argument If the gap is negative or nonfinite.
  Diagram EdgeSpacing(float spacing) &&;

  /// @brief Overrides the layout policy inherited from the style.
  /// @param mode Preferred layout for the document's diagram family.
  Diagram LayoutMode(DiagramLayoutMode mode) &&;

  /// @brief Overrides the visual treatment without changing the layout policy.
  /// @param appearance Preset for supported graphs.
  Diagram Appearance(DiagramAppearance appearance) &&;

  /// @brief Sets the maximum radius for bends in orthogonal connections.
  /// @param radius Radius in DIPs, or zero for sharp corners.
  /// @throws std::invalid_argument If the radius is negative or nonfinite.
  Diagram EdgeCornerRadius(float radius) &&;

  /// @brief Overrides the base connector width on supported graphs.
  /// @param width Width in DIPs, doubled for thick connections.
  /// @throws std::invalid_argument If the width is nonpositive or nonfinite.
  Diagram EdgeWidth(float width) &&;

  /// @brief Overrides the default node border width on supported graphs.
  /// @param width Width in DIPs for nodes without an explicit width.
  /// @throws std::invalid_argument If the width is nonpositive or nonfinite.
  Diagram NodeBorderWidth(float width) &&;

  /// @brief Overrides how the diagram fits its parent.
  /// @param overflow Scaling, scrolling or clipping policy.
  Diagram Overflow(DiagramOverflow overflow) &&;

  /// @brief Positions the diagram when the parent provides extra width.
  /// @param alignment Horizontal placement. Defaults to HorizontalAlignment::Center.
  Diagram Align(HorizontalAlignment alignment) &&;

  /// @brief Enables wheel and pinch zoom from 1x to 12x relative to the fitted scale.
  /// @param enabled Enables zoom and drag navigation. Disabled by default.
  Diagram Zoomable(bool enabled = true) &&;

  /// @brief Shares the view's zoom and pan state with a composition-retained controller.
  /// @param controller Handle returned by UseDiagramController(). Enable Zoomable() to accept commands.
  Diagram Controller(DiagramController controller) &&;

  /// @brief Overrides the fallback for a failed parse or layout.
  /// @param mode Content to display when no usable scene can be produced.
  Diagram ErrorMode(DiagramErrorMode mode) &&;

  /// @brief Supplies parsing limits for views constructed from source text.
  /// @param options Language and limits passed to ParseDiagram() during composition.
  Diagram ParseWith(DiagramParseOptions options) &&;

  /// @brief Selects a cache for repeated parsing and layout on the same UI thread.
  /// @param cache Shared cache, or nullptr to use the view's own cache.
  Diagram Cache(std::shared_ptr<DiagramCache> cache) &&;

  /// @brief Displays the application-owned selection without sending a change request.
  /// @param selected Key in the current layout, or std::nullopt to clear. Missing keys draw no highlight.
  Diagram Selection(std::optional<DiagramElementKey> selected) &&;

  /// @brief Emphasizes direct neighbors of a selected node or both endpoints of a selected connector.
  /// @param enabled Enables one-hop highlighting. Off by default. Isolated elements retain only their outline.
  Diagram HighlightRelated(bool enabled = true) &&;

  /// @brief Requests a controlled selection change on a primary click or tap.
  /// @param callback Receives the element key or std::nullopt for empty canvas. Supply the accepted
  /// key to Selection() to display it. An empty callback disables requests.
  Diagram OnSelectionRequested(std::function<void(std::optional<DiagramElementKey>)> callback) &&;

  /// @brief Handles a click or tap on a diagram element.
  /// @param callback Receives the hit element in natural diagram coordinates. Copy the
  /// element to retain it after the callback returns. An empty callback disables delivery.
  Diagram OnElementClick(std::function<void(const DiagramElement&)> callback) &&;

private:
  explicit Diagram(std::shared_ptr<const detail::DiagramConfig> config);
  template <class F>
  Diagram Change(F&& update);
  std::shared_ptr<const detail::DiagramConfig> config_;
};

}  // namespace huxerui::diagram
