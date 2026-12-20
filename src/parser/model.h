// Adapted from imgui_rich_md. Copyright (c) 2022-2026 Pascal Thomet. MIT, see THIRD_PARTY_NOTICES.md.
#pragma once

#include <huxerui/color.h>
#include <huxerui/diagram/document.h>

#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace huxerui::diagram::detail {

enum class NodeShape {
  Rect,
  Rounded,
  Stadium,
  Subroutine,
  Cylinder,
  Circle,
  DoubleCircle,
  Diamond,
  Hexagon,
  Parallelogram,
  ParallelogramAlt,
  Trapezoid,
  TrapezoidAlt,
  Asymmetric,
  Note,
  Initial,
  Final,
  Choice,
  Bar,
  Entity,
  Actor,
  UseCase,
  Requirement,
  RequirementElement,
  Component,
  Interface,
  Port,
  PortIn,
  PortOut,
  Plain
};

inline bool IsPort(NodeShape shape) {
  return shape == NodeShape::Port || shape == NodeShape::PortIn || shape == NodeShape::PortOut;
}

enum class LineStyle { Solid, Dotted, Thick, Invisible };
enum class EdgeEnd { None, Arrow, Open, Triangle, Circle, Cross, ZeroOrOne, One, ZeroOrMany, OneOrMany };
enum class Marker { None, Triangle, Diamond, DiamondFilled, Arrow, Lollipop };
enum class SequenceArrow { None, Filled, Open, Cross };

struct ClassLine {
  std::string text;
  bool isStatic = false, isAbstract = false;
};

struct Attribute {
  std::string type, name, keys, comment;
  DiagramSourceRange range;
  bool separator = false;
};

struct StateNote {
  std::string text;
  bool left;
  DiagramSourceRange range;
};

struct RequirementFields {
  std::string category, identifier, text, risk, method, type, reference;
};

struct Node {
  std::string id, label;
  NodeShape shape = NodeShape::Rect;
  int subgraph = -1;
  std::vector<std::vector<ClassLine>> compartments;
  std::vector<Attribute> attributes;
  std::vector<StateNote> notes;
  DiagramSourceRange range;
  std::optional<RequirementFields> requirement{};
};

enum class Direction { Auto, Up, Down, Left, Right };

struct Edge {
  int src = 0, dst = 0;
  std::string label;
  EdgeEnd start = EdgeEnd::None, end = EdgeEnd::Arrow;
  LineStyle style = LineStyle::Solid;
  int srcBox = -1, dstBox = -1;
  DiagramSourceRange range;
  Direction direction = Direction::Auto;
};

struct Subgraph {
  std::string id, title;
  int parent = -1;
  bool hasDirection = false, vertical = true, reversed = false;
  bool region = false;
  bool component = false;
  DiagramSourceRange range;
};

struct NodeStyle {
  std::optional<Color> fill, stroke, text;
  std::optional<float> width;
  void Merge(const NodeStyle& other);
};

struct Graph {
  bool vertical = true, reversed = false;
  bool lanes = false;
  std::vector<Node> nodes;
  std::vector<Edge> edges;
  std::vector<Subgraph> subgraphs;
  std::map<std::string, NodeStyle> definitions, styles;
  std::map<std::string, std::vector<std::string>> classes;
  DiagramSourceRange current;
  DiagramParseOptions limits;
  NodeStyle Style(const std::string& id) const;
};

struct Relation {
  Marker markerSrc = Marker::None, markerDst = Marker::None;
  bool dashed = false;
  std::string cardinalitySrc, cardinalityDst;
};

enum class SequenceBreak { None, Divider, Delay };

struct SequenceRow {
  bool isNote = false;
  SequenceBreak pause = SequenceBreak::None;
  int src = 0, dst = 0;
  bool dashed = false;
  SequenceArrow arrowStart = SequenceArrow::None, arrowEnd = SequenceArrow::Filled;
  int number = 0;
  std::vector<int> over;
  int notePlacement = 0;
  std::string text;
  DiagramSourceRange range;
};

struct SequenceFrame {
  std::string kind, label;

  std::optional<Color> color;
  int depth = 0;
  DiagramSourceRange range;
};

struct FrameEvent {
  enum class Kind { Begin, Section, End };
  Kind kind;
  std::size_t row;
  int frame;
  std::string label;
};

struct SequenceActivation {
  int participant = 0;
  int startRow = -1, endRow = -1;
};

enum class Lifeline { Participant, Actor, Database, Boundary, Control, Collections, Entity, Queue };

struct Lifetime {
  int birth = -1, death = -1;
  DiagramSourceRange destruction;
};

struct ParticipantBox {
  std::string label;
  std::optional<Color> color;
  std::size_t first, last;
  DiagramSourceRange range;
};

struct Sequence {
  std::size_t maxParticipants = 0;
  std::vector<std::string> participantIds, participantLabels;
  std::vector<DiagramSourceRange> ranges;
  std::vector<Lifeline> roles;
  std::vector<Lifetime> lifetimes;
  std::vector<std::optional<Color>> colors;
  std::vector<ParticipantBox> boxes;
  std::vector<SequenceRow> rows;
  std::vector<SequenceFrame> frames;
  std::vector<FrameEvent> events;
  std::vector<SequenceActivation> activations;
  DiagramSourceRange current;
};

enum class Icon { Server, Internet, Database, Disk, Cloud, Junction };

struct Service {
  std::string id, label;
  Icon icon = Icon::Server;
  int parent = -1;
  DiagramSourceRange range;
};

struct Connection {
  int from = -1, to = -1;
  char start = 0, end = 0;
  bool arrow_start = false, arrow_end = false;
  DiagramSourceRange range;
};

struct Architecture {
  std::vector<Service> groups, services;
  std::vector<Connection> links;
};

struct ScheduledTask {
  std::string id, label;
  int section = -1;
  int start = 0, finish = 0;
  bool done = false, active = false, critical = false, milestone = false;
  int progress = -1;
  DiagramSourceRange range;
};

struct Schedule {
  struct Dependency {
    std::size_t from, to;
    bool at_start, implicit;
    DiagramSourceRange range;
  };
  struct Section {
    std::string label;
    DiagramSourceRange range;
  };
  std::string title, axis = "%Y-%m-%d";
  bool relative = false;
  std::vector<Section> sections;
  std::vector<ScheduledTask> tasks;
  std::vector<Dependency> dependencies;
};

struct Caption {
  std::string text;
  DiagramSourceRange range;
};

struct Model {
  std::string source;
  DiagramLanguage language = DiagramLanguage::Auto;
  DiagramType kind = DiagramType::Unknown;
  Graph graph;
  std::vector<Relation> relations;
  Sequence sequence;
  Architecture architecture;
  Schedule schedule;
  Caption title, header, footer, legend;
  std::vector<DiagramDiagnostic> diagnostics;

  bool Empty() const noexcept {
    if (kind == DiagramType::Component && !graph.subgraphs.empty()) return false;
    return graph.nodes.empty() && sequence.participantIds.empty() && architecture.services.empty() &&
           schedule.tasks.empty();
  }
};

struct DocumentAccess {
  static const Model& Get(const DiagramDocument& doc) { return *doc.data_; }

  static DiagramDocument Make(std::shared_ptr<const Model> data) { return DiagramDocument(std::move(data)); }
};

void ReadStyle(Model& model, std::string_view statement);
std::optional<Color> ParseColor(std::string_view text);

}  // namespace huxerui::diagram::detail
