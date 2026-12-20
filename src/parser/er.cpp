#include "syntax.h"

#include <set>

namespace huxerui::diagram::detail::syntax {
namespace {

int Entity(Scanner& sc, Graph& graph, int number) {
  sc.SkipSpaces();
  if (graph.limits.language == DiagramLanguage::PlantUml) {
    const int index = AddNode(graph, UmlToken(sc, number), -1);
    graph.nodes[index].shape = NodeShape::Entity;
    return index;
  }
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
  if (graph.limits.language == DiagramLanguage::PlantUml && sc.AtEnd()) {
    graph.edges.push_back(std::move(edge));
    return;
  }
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

Attribute UmlAttribute(Scanner& sc, const SourceLine& line, bool separator) {
  Attribute field;
  field.range = line.range;
  field.separator = separator;
  // A mandatory column need not participate in a key.
  if (sc.Eat("*")) field.keys = "*";
  field.name = UmlText(UmlToken(sc, line.number));
  const bool typed = sc.Eat(":");
  const auto suffix = sc.Rest().find("<<");
  const auto type = Trim(sc.Rest().substr(0, suffix));
  if (typed != !type.empty()) LineError(line.number, "Expected an attribute name or name : type");
  field.type = type;
  if (suffix != string_view::npos) {
    const auto tag = sc.Rest().substr(suffix);
    if (tag.size() < 5 || !tag.ends_with(">>")) LineError(line.number, "Invalid attribute stereotype");
    const auto key = Trim(tag.substr(2, tag.size() - 4));
    if (key.empty()) LineError(line.number, "Empty attribute stereotype");
    if (!field.keys.empty()) field.keys += " ";
    field.keys += key;
  }
  return field;
}

void UmlEntities(const std::vector<SourceLine>& lines, Graph& graph) {
  int current = -1;
  bool separator = false;
  std::set<std::string> declared;
  for (const auto& line : lines) {
    graph.current = line.range;
    Scanner sc{line.text};
    if (current >= 0) {
      auto& node = graph.nodes[current];
      if (line.text == "}") {
        if (separator) LineError(line.number, "Missing attribute after separator");
        node.range.end = line.range.end;
        current = -1;
      } else if (line.text == "--") {
        if (separator || node.attributes.empty()) LineError(line.number, "Misplaced entity separator");
        separator = true;
      } else {
        node.attributes.push_back(UmlAttribute(sc, line, separator));
        separator = false;
      }
    } else if (FirstWord(line.text) == "entity") {
      sc.Eat("entity");
      const auto name = UmlDeclaration(sc, line.number);
      const int index = AddNode(graph, name.id, -1);
      auto& node = graph.nodes[index];
      if (!declared.insert(node.id).second) LineError(line.number, "Duplicate entity declaration");
      node.shape = NodeShape::Entity;
      node.label = UmlText(name.label);
      node.range = line.range;
      if (auto fill = UmlColor(sc, line.number)) graph.styles[node.id].fill = fill;
      if (sc.Eat("{")) {
        if (Trim(sc.Rest()).empty()) {
          current = index;
        } else {
          if (!sc.Rest().ends_with('}')) LineError(line.number, "Unclosed entity");
          const auto body = Trim(sc.Rest().substr(0, sc.Rest().size() - 1));
          if (!body.empty()) {
            Scanner attr{body};
            const auto start = line.range.begin + static_cast<size_t>(body.data() - line.text.data());
            node.attributes.push_back(UmlAttribute(attr, {line.number, body, {start, start + body.size()}}, false));
          }
        }
      } else if (!sc.AtEnd()) {
        LineError(line.number, "Unexpected entity suffix");
      }
    } else {
      const int src = Entity(sc, graph, line.number);
      Relationship(sc, graph, src, line.number);
    }
  }
  if (current >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            graph.nodes[current].range, "Unclosed entity"};
}

} // namespace

void ParseER(const std::vector<SourceLine>& lines, Model& model) {
  auto& graph = model.graph;
  if (model.language == DiagramLanguage::PlantUml) {
    UmlEntities(lines, graph);
    return;
  }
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
