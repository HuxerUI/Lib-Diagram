#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

int Entity(Scanner& sc, Graph& graph, int number) {
  sc.SkipSpaces();
  std::string id;
  if (sc.Peek() == '"') {
    if (!ScanQuoted(sc, &id)) LineError(number, "Unclosed entity name");
  } else {
    const auto start = sc.i;
    while (IsWordChar(sc.Peek()) || (sc.Peek() == '-' && sc.Peek(1) != '-'))
      ++sc.i;
    id = sc.s.substr(start, sc.i - start);
  }
  if (Trim(id).empty()) LineError(number, "Missing entity name");
  const int index = AddNode(graph, id, -1);
  auto& node = graph.nodes[index];
  node.shape = NodeShape::Entity;
  sc.SkipSpaces();
  if (sc.Eat("[")) {
    const auto close = sc.s.find(']', sc.i);
    if (close == string_view::npos) LineError(number, "Unclosed entity alias");
    node.label = CleanLabel(sc.s.substr(sc.i, close - sc.i));
    if (node.label.empty()) LineError(number, "Empty entity alias");
    node.range = graph.current;
    sc.i = close + 1;
    sc.SkipSpaces();
  }
  if (sc.Eat(":::")) {
    const auto name = sc.Word();
    if (name.empty()) LineError(number, "Missing style class");
    graph.classes[id].emplace_back(name);
    sc.SkipSpaces();
  }
  return index;
}

// The maximum cardinality sits next to the entity. Mermaid mirrors its spelling
// on the left, while the renderer always measures inward from the endpoint.
EdgeEnd Cardinality(Scanner& sc, bool left, int number) {
  sc.SkipSpaces();
  if (sc.Eat("||")) return EdgeEnd::One;
  if (sc.Eat(left ? "|o" : "o|")) return EdgeEnd::ZeroOrOne;
  if (sc.Eat(left ? "}o" : "o{")) return EdgeEnd::ZeroOrMany;
  if (sc.Eat(left ? "}|" : "|{")) return EdgeEnd::OneOrMany;
  if (sc.Eat("one or zero") || sc.Eat("zero or one")) return EdgeEnd::ZeroOrOne;
  if (sc.Eat("zero or more") || sc.Eat("zero or many") || sc.Eat("many(0)") || sc.Eat("0+"))
    return EdgeEnd::ZeroOrMany;
  if (sc.Eat("one or more") || sc.Eat("one or many") || sc.Eat("many(1)") || sc.Eat("1+"))
    return EdgeEnd::OneOrMany;
  if (sc.Eat("only one") || sc.Eat("1")) return EdgeEnd::One;
  LineError(number, "Invalid relationship cardinality");
}

void Relationship(Scanner& sc, Graph& graph, int src, int number) {
  CheckLimit(graph.edges.size() >= graph.limits.max_edges, graph.current);
  Edge edge;
  edge.src = src;
  edge.range = graph.current;
  edge.start = Cardinality(sc, true, number);
  sc.SkipSpaces();
  if (sc.Eat("..") || sc.Eat("optionally to"))
    edge.style = LineStyle::Dotted;
  else if (!sc.Eat("--") && !sc.Eat("to"))
    LineError(number, "Expected an identifying or non-identifying relationship");
  edge.end = Cardinality(sc, false, number);
  edge.dst = Entity(sc, graph, number);
  if (!sc.Eat(":") || Trim(sc.Rest()).empty()) LineError(number, "Missing relationship label");
  sc.SkipSpaces();
  if (sc.Peek() == '"') {
    if (!ScanQuoted(sc, &edge.label) || !Trim(sc.Rest()).empty())
      LineError(number, "Invalid quoted relationship label");
    edge.label = CleanLabel(edge.label);
  } else {
    edge.label = CleanLabel(sc.Rest());
  }
  graph.edges.push_back(std::move(edge));
}

string_view FieldToken(Scanner& sc, int number) {
  sc.SkipSpaces();
  const auto start = sc.i;
  if (!IsWordChar(sc.Peek())) LineError(number, "Expected an attribute type and name");
  while (IsWordChar(sc.Peek()) || sc.Peek() == '-' || sc.Peek() == '[' || sc.Peek() == ']')
    ++sc.i;
  if (sc.Eat("(")) {
    const auto end = sc.s.find(')', sc.i);
    if (end == string_view::npos) LineError(number, "Unclosed attribute size");
    sc.i = end + 1;
  }
  return sc.s.substr(start, sc.i - start);
}

void AttributeKeys(Scanner& sc, Attribute& field, int number) {
  bool required = false;
  for (;;) {
    sc.SkipSpaces();
    const auto start = sc.i;
    const auto key = sc.Word();
    if (key != "PK" && key != "FK" && key != "UK") {
      if (required) LineError(number, "Expected PK, FK or UK after comma");
      sc.i = start;
      return;
    }
    if (field.keys.find(key) != std::string::npos) LineError(number, "Duplicate attribute key");
    if (!field.keys.empty()) field.keys += ", ";
    field.keys += key;
    sc.SkipSpaces();
    if (!sc.Eat(",")) return;
    required = true;
  }
}

void Attributes(Scanner& sc, Graph& graph, int& current, const SourceLine& line) {
  sc.SkipSpaces();
  while (!sc.AtEnd()) {
    if (sc.Eat("}")) {
      if (!Trim(sc.Rest()).empty()) LineError(line.number, "Unexpected text after entity block");
      current = -1;
      return;
    }
    Attribute field;
    const auto start = sc.i;
    field.type = FieldToken(sc, line.number);
    if (!std::isspace(static_cast<unsigned char>(sc.Peek()))) LineError(line.number, "Missing attribute name");
    sc.SkipSpaces();
    if (sc.Eat("*")) field.keys = "PK";
    field.name = FieldToken(sc, line.number);
    AttributeKeys(sc, field, line.number);
    if (!ScanQuoted(sc, &field.comment)) LineError(line.number, "Unclosed attribute comment");
    const auto text = Trim(sc.s.substr(start, sc.i - start));
    field.range = {line.range.begin + start, line.range.begin + start + text.size()};
    graph.nodes[current].attributes.push_back(std::move(field));
    sc.SkipSpaces();
  }
}

} // namespace

void ParseER(const std::vector<SourceLine>& lines, Model& model) {
  auto& graph = model.graph;
  graph.current = lines.front().range;
  if (!AfterFirstWord(lines.front().text).empty())
    LineError(lines.front().number, "Unexpected ER diagram header suffix");
  int current = -1;
  for (size_t i = 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    Scanner sc{line.text};
    if (current >= 0) {
      Attributes(sc, graph, current, line);
      continue;
    }
    const auto word = FirstWord(line.text);
    if (word == "direction") {
      SetDirection(graph, -1, line);
    } else if (IsStylingLine(word)) {
      ReadStyle(model, line.text);
    } else {
      const int src = Entity(sc, graph, line.number);
      if (sc.Eat("{")) {
        current = src;
        graph.nodes[src].range = line.range;
        Attributes(sc, graph, current, line);
      } else if (!sc.AtEnd()) {
        Relationship(sc, graph, src, line.number);
      }
    }
  }
  if (current >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            graph.nodes[current].range, "Unclosed entity attribute block"};
}

} // namespace huxerui::diagram::detail::syntax
