#pragma once

/// @file
/// @brief Diagram parsing, source ranges and diagnostics independent of the UI runtime.

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace huxerui::diagram {

/// @brief Input grammar, independent of the family drawn by DiagramType.
enum class DiagramLanguage {
  /// Recognize a PlantUML start directive, otherwise use Mermaid.
  Auto,
  /// Parse a Mermaid diagram with its family header.
  Mermaid,
  /// Parse a PlantUML block or an explicitly selected PlantUML body.
  PlantUml
};

/// @brief Diagram family inferred from the source.
enum class DiagramType {
  /// The document is empty or its header could not be classified.
  Unknown,
  /// A flowchart or directed graph.
  Flowchart,
  /// A sequence of messages between participants.
  Sequence,
  /// A UML class diagram with members and relationships.
  Class,
  /// A state machine with transitions and optional composite states.
  State,
  /// An entity-relationship diagram with attributes and cardinalities.
  EntityRelationship,
  /// A UML use case diagram with actors and optional system boundaries.
  UseCase,
  /// A hierarchy of topics derived from indentation or explicit level markers.
  MindMap,
  /// Groups, services and junctions connected through directional ports.
  Architecture,
  /// A project schedule with task dependencies and milestones.
  Gantt,
  /// A set of requirements, external elements and traceability relationships.
  Requirement,
  /// A process organized by responsible party in rows or columns.
  Swimlane,
  /// A UML activity flow with decisions, loops, parallel branches and optional lanes.
  Activity,
  /// A UML component diagram showing interfaces, dependencies and containers.
  Component
};

/// @brief Machine-readable reason for a parser or layout diagnostic.
enum class DiagramErrorCode {
  /// The source contains invalid UTF-8 or a character that cannot be represented in XML.
  InvalidUtf8,
  /// The original source exceeds DiagramParseOptions::max_input_bytes.
  InputTooLarge,
  /// A node, edge or nesting limit was exceeded.
  LimitExceeded,
  /// The input does not describe a supported diagram family.
  UnsupportedDiagram,
  /// A recognized feature, such as an unsupported style property, was ignored.
  UnsupportedFeature,
  /// A statement is malformed or a block is unbalanced.
  InvalidSyntax,
  /// The document contains no drawable nodes or participants.
  EmptyDiagram,
  /// Text measurement or geometry generation failed.
  LayoutFailed
};

/// @brief Indicates whether layout can proceed after a diagnostic.
enum class DiagramDiagnosticSeverity {
  /// Rendering may continue with the supported content.
  Warning,
  /// Layout stops and returns the error to the caller.
  Error
};

/// @brief Half-open byte range in DiagramDocument::Source().
///
/// Offsets count UTF-8 bytes, including any original line endings. An empty range
/// can indicate a diagnostic with no associated source statement.
struct DiagramSourceRange {
  /// Byte offset of the first included byte.
  std::size_t begin = 0;
  /// Byte offset immediately after the range.
  std::size_t end = 0;

  bool operator==(const DiagramSourceRange&) const = default;
};

/// @brief Describes a problem encountered while parsing or laying out a diagram.
struct DiagramDiagnostic {
  /// Stable category for programmatic handling.
  DiagramErrorCode code;
  /// Determines whether the problem prevents rendering.
  DiagramDiagnosticSeverity severity;
  /// Affected bytes in the original source, if available.
  DiagramSourceRange range;
  /// Human-readable explanation suitable for an editor or fallback view.
  std::string message;

  bool operator==(const DiagramDiagnostic&) const = default;
};

/// @brief Input language and per-document resource limits. Each limit must be greater than zero.
struct DiagramParseOptions {
  /// Maximum input size in bytes before comment removal or other processing.
  std::size_t max_input_bytes = 128 * 1024;
  /// Maximum combined count of nodes, groups and notes, number of sequence participants,
  /// or combined count of Gantt tasks and sections.
  std::size_t max_nodes = 256;
  /// Maximum edge count after expanding grouped links, or number of task dependencies.
  /// Sequence diagrams count messages and notes, frames and activations separately.
  std::size_t max_edges = 512;
  /// Maximum depth of nested groups, sequence blocks or branches below a mind map root.
  std::size_t max_nesting = 16;
  /// Grammar used by ParseDiagram(), DiagramCache::Parse() and source-based views.
  DiagramLanguage language = DiagramLanguage::Auto;

  bool operator==(const DiagramParseOptions&) const = default;
};

namespace detail {
struct Model;
struct DocumentAccess;
}  // namespace detail

/// @brief Immutable result of parsing one diagram source.
///
/// Copies share the source, parsed model and diagnostics. The document may be
/// parsed on a worker thread and passed to the UI thread for measurement.
class DiagramDocument final {
public:
  /// Creates an empty document with type DiagramType::Unknown and no diagnostics.
  DiagramDocument();

  /// @return The resolved language, or Auto for an empty snapshot or before detection.
  DiagramLanguage Language() const noexcept;

  /// @return The detected family, even if a later statement failed to parse.
  DiagramType Type() const noexcept;

  /// @return The original input, valid while a copy of this snapshot is alive.
  std::string_view Source() const noexcept;

  /// @return True if no drawable nodes or participants were parsed.
  /// @see HasErrors() to check whether a nonempty document can be laid out.
  bool Empty() const noexcept;

  /// @return True if at least one diagnostic has severity DiagramDiagnosticSeverity::Error.
  bool HasErrors() const noexcept;

  /// @return Parser warnings and errors, valid while a copy of this snapshot is alive.
  std::span<const DiagramDiagnostic> Diagnostics() const noexcept;

  bool operator==(const DiagramDocument&) const noexcept = default;

private:
  explicit DiagramDocument(std::shared_ptr<const detail::Model> data);
  std::shared_ptr<const detail::Model> data_;
  friend struct detail::DocumentAccess;
};

/// @brief Parses one diagram without measuring text or creating a view.
/// @param source UTF-8 text without Markdown fences. The document owns a copy.
/// @param options Language selection and limits on input size, complexity and nesting.
/// @return An immutable snapshot with original source ranges and diagnostics.
/// @throws std::invalid_argument If any limit is zero.
/// @code{.cpp}
/// auto document = huxerui::diagram::ParseDiagram("flowchart LR\nA --> B");
/// @endcode
DiagramDocument ParseDiagram(std::string_view source, const DiagramParseOptions& options = {});

/// @brief Parses one PlantUML diagram, overriding options.language.
/// @param source UTF-8 text with optional `@startuml` delimiters, or a complete `@startmindmap` or `@startgantt` block.
/// @param options Resource limits as in ParseDiagram().
/// @return A document retaining the original input even on failure.
/// @throws std::invalid_argument If any limit is zero.
DiagramDocument ParsePlantUml(std::string_view source, const DiagramParseOptions& options = {});

/// @brief Parses one Mermaid diagram, overriding options.language.
/// @param source UTF-8 Mermaid text without a surrounding Markdown fence. The document owns a copy.
/// @param options Limits on input size, graph complexity and nesting.
/// @return A document that retains the input and diagnostics even when parsing fails.
/// @throws std::invalid_argument If any limit is zero.
/// @code{.cpp}
/// auto document = huxerui::diagram::ParseMermaid("sequenceDiagram\nClient->>Server: Ping");
/// for (const auto& issue : document.Diagnostics()) {
///   std::cerr << issue.range.begin << " - " << issue.range.end << "  " << issue.message << '\n';
/// }
/// @endcode
DiagramDocument ParseMermaid(std::string_view source, const DiagramParseOptions& options = {});

}  // namespace huxerui::diagram
