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

struct UmlEndpoint {
  UmlName name;
  NodeShape shape;
};

string_view DelimitedName(Scanner& sc, char close, int number) {
  const auto end = sc.s.find(close, sc.i);
  if (end == sc.s.npos) LineError(number, "Unclosed actor or use case");
  const auto label = Trim(sc.s.substr(sc.i, end - sc.i));
  if (label.empty()) LineError(number, "Empty actor or use case");
  sc.i = end + 1;
  sc.SkipSpaces();
  return label;
}

UmlEndpoint ReadEndpoint(Scanner& sc, int number, NodeShape shape = NodeShape::Plain) {
  sc.SkipSpaces();
  if (sc.Peek() != ':' && sc.Peek() != '(') return {UmlDeclaration(sc, number), shape};
  const bool actor = sc.s[sc.i++] == ':';
  const auto kind = actor ? NodeShape::Actor : NodeShape::UseCase;
  if (shape != NodeShape::Plain && shape != kind) LineError(number, "Conflicting declaration type");
  const auto label = DelimitedName(sc, actor ? ':' : ')', number);
  auto id = label;
  if (FirstWord(sc.Rest()) == "as") {
    sc.Eat("as");
    sc.SkipSpaces();
    id = sc.Eat("(") ? DelimitedName(sc, ')', number) : UmlToken(sc, number);
  }
  return {{id, label}, kind};
}

Edge UmlAssociation(Scanner& sc, int number) {
  Edge edge;
  edge.end = EdgeEnd::None;
  if (sc.Eat("<|"))
    edge.start = EdgeEnd::Triangle;
  else if (sc.Eat("<"))
    edge.start = EdgeEnd::Open;
  if (sc.Eat(".")) {
    edge.style = LineStyle::Dotted;
    edge.direction = UmlDirection(sc, '.');
    while (sc.Eat(".")) {}
  } else if (sc.Eat("-")) {
    edge.direction = UmlDirection(sc, '-');
    while (sc.Eat("-")) {}
  } else {
    LineError(number, "Expected a use case relationship");
  }
  if (sc.Eat("|>"))
    edge.end = EdgeEnd::Triangle;
  else if (sc.Eat(">"))
    edge.end = EdgeEnd::Open;
  if (edge.start != EdgeEnd::None && edge.end != EdgeEnd::None)
    LineError(number, "Expected a single relationship direction");
  return edge;
}

void UmlUseCases(const std::vector<SourceLine>& lines, Graph& graph) {
  int group = -1;
  std::vector<bool> declared;
  size_t notes = 0;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto word = FirstWord(line.text);
    if (word == "rectangle" || word == "package") {
      Scanner sc{AfterFirstWord(line.text)};
      const auto name = UmlDeclaration(sc, line.number);
      if (sc.Rest() != "{" || FindSubgraph(graph, name.id) >= 0 || FindNode(graph, name.id) >= 0)
        LineError(line.number, "Invalid or repeated system boundary");
      group = AddSubgraph(graph, name.id, UmlText(name.label), group);
      continue;
    }
    if (line.text == "}") {
      if (group < 0) LineError(line.number, "Unexpected end of system boundary");
      group = graph.subgraphs[group].parent;
      continue;
    }

    // An untyped endpoint may acquire its shape and owner from a later declaration.
    const auto resolve = [&](const UmlEndpoint& item, bool declaration) {
      const auto id = item.name.id;
      if (FindSubgraph(graph, id) >= 0) LineError(line.number, "A boundary cannot be an endpoint");
      const auto index = AddNode(graph, id, -1);
      auto& node = graph.nodes[index];
      declared.resize(graph.nodes.size());
      if (declaration && declared[index]) LineError(line.number, "Repeated actor or use case ID");
      if (item.shape != NodeShape::Plain) {
        if (node.shape != NodeShape::Rect && node.shape != item.shape)
          LineError(line.number, "Conflicting actor and use case IDs");
        node.shape = item.shape;
      }
      if (declaration || node.range == line.range) {
        node.label = UmlText(item.name.label);
        node.range = line.range;
        node.subgraph = group;
      }
      if (declaration) declared[index] = true;
      return index;
    };
    if (word == "note") {
      Scanner sc{AfterFirstWord(line.text)};
      const auto side = sc.Word();
      sc.SkipSpaces();
      if ((side != "left" && side != "right") || sc.Word() != "of")
        LineError(line.number, "Expected note left or right of an actor or use case");
      const int target = resolve(ReadEndpoint(sc, line.number), false);
      UmlNote(lines, i, sc, side == "left", graph.nodes[target]);
      CheckLimit(graph.nodes.size() + graph.subgraphs.size() + ++notes > graph.limits.max_nodes, line.range);
      continue;
    }
    const bool keyword = word == "actor" || word == "usecase";
    const auto kind = word == "actor" ? NodeShape::Actor
                      : word == "usecase" ? NodeShape::UseCase
                                          : NodeShape::Plain;
    Scanner sc{keyword ? AfterFirstWord(line.text) : line.text};
    const auto first = ReadEndpoint(sc, line.number, kind);
    if (auto fill = UmlColor(sc, line.number)) graph.styles[std::string(first.name.id)].fill = fill;
    if (sc.AtEnd()) {
      if (first.shape == NodeShape::Plain) LineError(line.number, "Expected an actor or use case");
      resolve(first, true);
      continue;
    }
    CheckLimit(graph.edges.size() >= graph.limits.max_edges, line.range);
    auto edge = UmlAssociation(sc, line.number);
    edge.src = resolve(first, keyword);
    edge.dst = resolve(ReadEndpoint(sc, line.number), false);
    if (sc.Eat(":")) {
      edge.label = UmlText(sc.Rest());
      if (edge.label.empty()) LineError(line.number, "Empty relationship label");
      if (edge.label == "<<include>>" || edge.label == "<<extend>>")
        edge.label = "«" + edge.label.substr(2, edge.label.size() - 4) + "»";
    } else if (!sc.AtEnd()) {
      LineError(line.number, "Unexpected relationship suffix");
    }
    edge.range = line.range;
    graph.edges.push_back(std::move(edge));
  }
  if (group >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            graph.subgraphs[group].range, "Unclosed system boundary"};
  CheckLimit(graph.nodes.size() + graph.subgraphs.size() + notes > graph.limits.max_nodes, graph.current);
  for (auto& node : graph.nodes)
    if (node.shape == NodeShape::Rect) node.shape = NodeShape::UseCase;
  for (const auto& edge : graph.edges) {
    const auto a = graph.nodes[edge.src].shape;
    const auto b = graph.nodes[edge.dst].shape;
    const bool generalization = edge.start == EdgeEnd::Triangle || edge.end == EdgeEnd::Triangle;
    const bool dependency = edge.label == "«include»" || edge.label == "«extend»";
    if ((generalization && a != b) || (dependency && (a == NodeShape::Actor || b == NodeShape::Actor)))
      throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, edge.range,
                              "Invalid endpoint types for the use case relationship"};
  }
}

}  // namespace

void ParseUseCase(const std::vector<SourceLine>& lines, Model& model) {
  auto& graph = model.graph;
  if (model.language == DiagramLanguage::PlantUml) {
    UmlUseCases(lines, graph);
    return;
  }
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
