#include "syntax.h"

#include <algorithm>

namespace huxerui::diagram::detail::syntax {
namespace {

std::string Lower(string_view value) {
  std::string result(value);
  for (auto& ch : result) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return result;
}

std::string Value(string_view text, int number) {
  text = Trim(text);
  if (text.empty()) LineError(number, "Missing requirement value");
  if (text.front() == '"') {
    Scanner sc{text};
    std::string quoted;
    if (!ScanQuoted(sc, &quoted) || !sc.AtEnd() || quoted.empty()) LineError(number, "Invalid quoted value");
  } else if (text.find('"') != text.npos) {
    LineError(number, "Unexpected quote");
  }
  return CleanLabel(text);
}

void Field(Node& node, const SourceLine& line) {
  const auto split = line.text.find(':');
  if (split == string_view::npos) LineError(line.number, "Expected a field and value");
  const auto name = Lower(Trim(line.text.substr(0, split)));
  const auto value = Value(line.text.substr(split + 1), line.number);
  auto& fields = *node.requirement;
  auto set = [&](std::string& target) {
    if (!target.empty()) LineError(line.number, "Repeated field " + name);
    target = value;
  };
  if (node.shape == NodeShape::RequirementElement) {
    if (name == "type") set(fields.type);
    else if (name == "docref") set(fields.reference);
    else LineError(line.number, "Unknown element field " + name);
  } else if (name == "id") {
    set(fields.identifier);
  } else if (name == "text") {
    set(fields.text);
  } else if (name == "risk") {
    const auto risk = Lower(value);
    if (risk != "low" && risk != "medium" && risk != "high") LineError(line.number, "Unknown risk level");
    set(fields.risk);
  } else if (name == "verifymethod") {
    const auto method = Lower(value);
    if (method != "analysis" && method != "inspection" && method != "test" && method != "demonstration")
      LineError(line.number, "Unknown verification method");
    set(fields.method);
  } else {
    LineError(line.number, "Unknown requirement field " + name);
  }
}

std::string Name(Scanner& sc, int number) {
  sc.SkipSpaces();
  std::string name;
  if (sc.Peek() == '"') {
    if (!ScanQuoted(sc, &name)) LineError(number, "Unclosed name");
    name = CleanLabel(name);
  } else {
    name = sc.Word();
  }
  sc.SkipSpaces();
  if (name.empty()) LineError(number, "Missing relationship endpoint");
  return name;
}

void Relationship(Graph& graph, const SourceLine& line) {
  Scanner sc{line.text};
  auto left = Name(sc, line.number);
  const bool reverse = sc.Eat("<-");
  if (!reverse && !sc.Eat("-")) LineError(line.number, "Expected a requirement relationship");
  sc.SkipSpaces();
  const auto relation = Lower(sc.Word());
  if (relation != "contains" && relation != "copies" && relation != "derives" && relation != "satisfies" &&
      relation != "verifies" && relation != "refines" && relation != "traces")
    LineError(line.number, "Unknown requirement relationship");
  sc.SkipSpaces();
  if (!sc.Eat(reverse ? "-" : "->")) LineError(line.number, "Invalid relationship direction");
  auto right = Name(sc, line.number);
  if (!sc.AtEnd()) LineError(line.number, "Unexpected relationship suffix");
  if (reverse) std::swap(left, right);
  Edge edge;
  edge.src = FindNode(graph, left);
  edge.dst = FindNode(graph, right);
  if (edge.src < 0 || edge.dst < 0) LineError(line.number, "Unknown endpoint " + (edge.src < 0 ? left : right));
  edge.label = relation;
  edge.style = relation == "contains" ? LineStyle::Solid : LineStyle::Dotted;
  edge.end = EdgeEnd::Open;
  edge.range = line.range;
  graph.edges.push_back(std::move(edge));
}

}  // namespace

void ParseRequirement(const std::vector<SourceLine>& lines, Model& model) {
  auto& graph = model.graph;
  if (lines.front().text != "requirementDiagram") LineError(lines.front().number, "Unexpected header suffix");
  Node* current = nullptr;
  std::vector<SourceLine> relations;
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto word = Lower(FirstWord(line.text));
    if (current) {
      if (line.text == "}") {
        current->range.end = line.range.end;
        current = nullptr;
      } else {
        Field(*current, line);
      }
    } else if (word == "direction") {
      const auto direction = AfterFirstWord(line.text);
      if (direction.empty() || direction == "TD") LineError(line.number, "Invalid requirement direction");
      SetDirection(graph, -1, line);
    } else if (word == "requirement" || word == "functionalrequirement" || word == "interfacerequirement" ||
               word == "performancerequirement" || word == "physicalrequirement" || word == "designconstraint" ||
               word == "element") {
      auto declaration = AfterFirstWord(line.text);
      if (!declaration.ends_with('{')) LineError(line.number, "Missing declaration brace");
      declaration.remove_suffix(1);
      const auto name = Value(declaration, line.number);
      if (FindNode(graph, name) >= 0) LineError(line.number, "Duplicate declaration " + name);
      const int index = AddNode(graph, name, -1);
      current = &graph.nodes[index];
      current->shape = word == "element" ? NodeShape::RequirementElement : NodeShape::Requirement;
      current->requirement.emplace().category = FirstWord(line.text);
    } else {
      CheckLimit(relations.size() >= graph.limits.max_edges, line.range);
      relations.push_back(line);
    }
  }
  if (current)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, current->range,
                            "Unclosed requirement declaration"};
  for (const auto& line : relations) {
    graph.current = line.range;
    Relationship(graph, line);
  }
}

}  // namespace huxerui::diagram::detail::syntax
