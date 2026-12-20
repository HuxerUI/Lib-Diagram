#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

struct UmlEndpoint {
  UmlName name;
  NodeShape shape;
};

string_view DelimitedName(Scanner& sc, char close, int number) {
  const auto end = sc.s.find(close, sc.i);
  if (end == sc.s.npos) LineError(number, "Unclosed endpoint");
  const auto label = Trim(sc.s.substr(sc.i, end - sc.i));
  if (label.empty()) LineError(number, "Empty endpoint");
  sc.i = end + 1;
  sc.SkipSpaces();
  return label;
}

UmlEndpoint ReadEndpoint(Scanner& sc, int number, bool component, NodeShape shape = NodeShape::Plain) {
  sc.SkipSpaces();
  if (component) {
    if (sc.Eat("()")) {
      if (shape != NodeShape::Plain && shape != NodeShape::Interface)
        LineError(number, "Expected an interface");
      return {UmlDeclaration(sc, number), NodeShape::Interface};
    }
    if (!sc.Eat("[")) return {UmlDeclaration(sc, number), shape};
    if (shape != NodeShape::Plain && shape != NodeShape::Component)
      LineError(number, "Expected a component");
    const auto label = DelimitedName(sc, ']', number);
    auto id = label;
    if (FirstWord(sc.Rest()) == "as") {
      sc.Eat("as");
      id = UmlToken(sc, number);
    }
    return {{id, label}, NodeShape::Component};
  }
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
    LineError(number, "Expected a relationship");
  }
  if (sc.Eat("|>"))
    edge.end = EdgeEnd::Triangle;
  else if (sc.Eat(">"))
    edge.end = EdgeEnd::Open;
  if (edge.start != EdgeEnd::None && edge.end != EdgeEnd::None)
    LineError(number, "Expected a single relationship direction");
  return edge;
}

NodeShape DeclarationShape(string_view word, bool component) {
  if (word == "actor") return NodeShape::Actor;
  if (component) {
    if (word == "component") return NodeShape::Component;
    if (word == "interface") return NodeShape::Interface;
    if (word == "database") return NodeShape::Cylinder;
  } else if (word == "usecase") {
    return NodeShape::UseCase;
  }
  return NodeShape::Plain;
}

}  // namespace

// Component and use case diagrams share declarations, boundaries, aliases and
// connector syntax. Resolve implicit endpoints after reading all declarations.
void ParseUmlStructure(const std::vector<SourceLine>& lines, Model& model) {
  const bool component = model.kind == DiagramType::Component;
  auto& graph = model.graph;
  int group = -1;
  std::vector<bool> declared;
  size_t notes = 0;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto word = FirstWord(line.text);
    const bool container = component && (word == "node" || word == "cloud" || word == "folder" ||
                                        word == "frame" || (word == "database" && line.text.ends_with('{')));
    if (word == "rectangle" || word == "package" || container) {
      Scanner sc{AfterFirstWord(line.text)};
      const auto name = UmlDeclaration(sc, line.number);
      const auto color = UmlColor(sc, line.number);
      if (sc.Rest() != "{" || FindSubgraph(graph, name.id) >= 0 || FindNode(graph, name.id) >= 0)
        LineError(line.number, "Invalid or repeated system boundary");
      group = AddSubgraph(graph, name.id, UmlText(name.label), group);
      if (color) graph.styles[std::string(name.id)].fill = color;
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
      if (declaration && declared[index]) LineError(line.number, "Repeated element declaration");
      if (item.shape != NodeShape::Plain) {
        if (node.shape != NodeShape::Rect && node.shape != item.shape)
          LineError(line.number, "Conflicting element types");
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
        LineError(line.number, "Expected note left or right of an element");
      const int target = resolve(ReadEndpoint(sc, line.number, component), false);
      UmlNote(lines, i, sc, side == "left", graph.nodes[target]);
      ++notes;
      CheckLimit(graph.nodes.size() + graph.subgraphs.size() + notes > graph.limits.max_nodes, line.range);
      continue;
    }
    const auto kind = DeclarationShape(word, component);
    const bool keyword = kind != NodeShape::Plain;
    Scanner sc{keyword ? AfterFirstWord(line.text) : line.text};
    const auto first = ReadEndpoint(sc, line.number, component, kind);
    if (auto fill = UmlColor(sc, line.number)) graph.styles[std::string(first.name.id)].fill = fill;
    if (sc.AtEnd()) {
      if (first.shape == NodeShape::Plain) LineError(line.number, "Expected an element declaration");
      resolve(first, true);
      continue;
    }
    CheckLimit(graph.edges.size() >= graph.limits.max_edges, line.range);
    auto edge = UmlAssociation(sc, line.number);
    edge.src = resolve(first, keyword);
    edge.dst = resolve(ReadEndpoint(sc, line.number, component), false);
    if (sc.Eat(":")) {
      edge.label = UmlText(sc.Rest());
      if (edge.label.empty()) LineError(line.number, "Empty relationship label");
      if (!component && (edge.label == "<<include>>" || edge.label == "<<extend>>"))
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
    if (node.shape == NodeShape::Rect) node.shape = component ? NodeShape::Component : NodeShape::UseCase;
  if (component) return;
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

}  // namespace huxerui::diagram::detail::syntax
