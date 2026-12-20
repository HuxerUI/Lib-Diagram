#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

std::string QuotedLabel(Scanner& sc, int line) {
  std::string label;
  if (!ScanQuoted(sc, &label) || Trim(label).empty()) LineError(line, "Expected a quoted label");
  return CleanLabel(label);
}

std::string Label(Scanner& sc, int line, char close) {
  sc.SkipSpaces();
  std::string result;
  if (sc.Peek() == '"') {
    result = QuotedLabel(sc, line);
    sc.SkipSpaces();
  } else {
    const auto begin = sc.i;
    while (!sc.AtEnd() && sc.Peek() != close) ++sc.i;
    result = CleanLabel(sc.s.substr(begin, sc.i - begin));
  }
  if (result.empty() || sc.Peek() != close) LineError(line, "Missing or unclosed label");
  ++sc.i;
  return result;
}

int Reference(Graph& graph, string_view id, int number) {
  if (id.empty()) LineError(number, "Expected an actor or use case ID");
  if (FindSubgraph(graph, id) >= 0) LineError(number, "A boundary cannot be a relationship endpoint");
  const auto count = graph.nodes.size();
  const int index = AddNode(graph, id, -1);
  if (graph.nodes.size() > count) graph.nodes[index].shape = NodeShape::UseCase;
  return index;
}

void Association(Scanner& sc, Graph& graph, int src, int number) {
  CheckLimit(graph.edges.size() >= graph.limits.max_edges, graph.current);
  Edge edge;
  edge.range = graph.current;
  edge.src = src;
  edge.end = EdgeEnd::None;
  if (sc.Eat("..>")) {
    sc.SkipSpaces();
    if (!sc.Eat(":")) LineError(number, "Expected ': include' or ': extend'");
    sc.SkipSpaces();
    const auto kind = sc.Word();
    if (kind != "include" && kind != "extend") LineError(number, "Unknown use case dependency");
    edge.style = LineStyle::Dotted;
    edge.end = EdgeEnd::Open;
    edge.label = "«" + std::string(kind) + "»";
  } else if (sc.Eat("--|>")) {
    edge.end = EdgeEnd::Triangle;
  } else if (sc.Eat("<--")) {
    edge.start = EdgeEnd::Open;
  } else if (sc.Eat("--")) {
    sc.SkipSpaces();
    if (sc.Peek() == '"') {
      edge.label = QuotedLabel(sc, number);
      sc.SkipSpaces();
      if (!sc.Eat("--")) LineError(number, "Missing end of labeled association");
    }
    if (sc.Eat(">")) edge.end = EdgeEnd::Open;
  } else {
    LineError(number, "Expected a use case association");
  }
  sc.SkipSpaces();
  edge.dst = Reference(graph, sc.Word(), number);
  if (!Trim(sc.Rest()).empty()) LineError(number, "Unexpected text after relationship");
  graph.edges.push_back(std::move(edge));
}

}  // namespace

void ParseUseCase(const std::vector<SourceLine>& lines, Model& model) {
  auto& graph = model.graph;
  graph.current = lines.front().range;
  if (!AfterFirstWord(lines.front().text).empty()) LineError(lines.front().number, "Invalid use case header");
  int group = -1;
  std::vector<bool> declared;
  for (size_t i = 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto word = FirstWord(line.text);
    if (word == "direction" && group < 0) {
      SetDirection(graph, -1, line);
      continue;
    }
    if (word == "systemBoundary") {
      if (group >= 0) LineError(line.number, "Nested system boundaries are not supported");
      Scanner sc{AfterFirstWord(line.text)};
      const auto id = sc.Word();
      sc.SkipSpaces();
      std::string title(id);
      if (sc.Eat("[")) title = Label(sc, line.number, ']');
      else if (sc.Peek() == '"') title = QuotedLabel(sc, line.number);
      if (title.empty() || !Trim(sc.Rest()).empty()) LineError(line.number, "Invalid system boundary");
      const auto key = id.empty() ? "system:" + std::to_string(i) : std::string(id);
      if (FindSubgraph(graph, key) >= 0 || FindNode(graph, key) >= 0)
        LineError(line.number, "Duplicate boundary ID");
      group = AddSubgraph(graph, key, title);
      continue;
    }
    if (line.text == "end") {
      if (group < 0) LineError(line.number, "Unexpected end of system boundary");
      group = -1;
      continue;
    }
    const bool actor = word == "actor";
    Scanner sc{actor ? AfterFirstWord(line.text) : line.text};
    std::string id(sc.Word());
    std::string label;
    if (!actor && id.empty() && sc.Peek() == '"') {
      id = "usecase:" + std::to_string(i);
      label = QuotedLabel(sc, line.number);
    }
    const int index = Reference(graph, id, line.number);
    sc.SkipSpaces();
    auto shape = actor ? NodeShape::Actor : NodeShape::UseCase;
    if (sc.Eat("(")) {
      label = Label(sc, line.number, ')');
    } else if (!actor && sc.Eat("[")) {
      shape = NodeShape::Rect;
      label = Label(sc, line.number, ']');
    } else if (!actor && label.empty() && !sc.AtEnd() && group < 0) {
      Association(sc, graph, index, line.number);
      continue;
    }
    if (!Trim(sc.Rest()).empty()) LineError(line.number, "Unexpected text after declaration");
    declared.resize(graph.nodes.size());
    if (declared[index]) LineError(line.number, "Duplicate element ID");
    declared[index] = true;
    auto& node = graph.nodes[index];
    node.shape = shape;
    node.range = line.range;
    node.subgraph = group;
    if (!label.empty()) node.label = label;
  }
  if (group >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            graph.subgraphs[group].range, "Unclosed system boundary"};

  // An endpoint can be declared as an actor after its first relationship.
  for (const auto& edge : graph.edges) {
    const bool a = graph.nodes[edge.src].shape == NodeShape::Actor;
    const bool b = graph.nodes[edge.dst].shape == NodeShape::Actor;
    if ((edge.style == LineStyle::Dotted && (a || b)) || (edge.end == EdgeEnd::Triangle && a != b))
      throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, edge.range,
                              "Invalid endpoint types for the use case relationship"};
  }
}

}  // namespace huxerui::diagram::detail::syntax
