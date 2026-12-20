#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

string_view Name(Scanner& sc, int number) {
  sc.SkipSpaces();
  const auto id = sc.Word();
  if (id.empty()) LineError(number, "Missing architecture identifier");
  sc.SkipSpaces();
  return id;
}

Icon IconName(string_view id, int number) {
  if (id == "server") return Icon::Server;
  if (id == "internet") return Icon::Internet;
  if (id == "database") return Icon::Database;
  if (id == "disk") return Icon::Disk;
  if (id == "cloud") return Icon::Cloud;
  LineError(number, "Unsupported service icon");
}

char Port(Scanner& sc, int number) {
  const auto side = Name(sc, number);
  if (side.size() != 1 || string_view("LRTB").find(side.front()) == string_view::npos)
    LineError(number, "Expected a port L, R, T or B");
  return side.front();
}

using Ids = std::map<string_view, int>;

int Lookup(const Ids& ids, string_view id, int number) {
  const auto it = ids.find(id);
  if (it == ids.end()) LineError(number, "Unknown architecture reference '" + std::string(id) + "'");
  return it->second;
}

Connection Link(const SourceLine& line, const Ids& services) {
  Scanner sc{line.text};
  Connection link;
  link.range = line.range;
  link.from = Lookup(services, Name(sc, line.number), line.number);
  if (!sc.Eat(":")) LineError(line.number, "Expected a source port");
  link.start = Port(sc, line.number);
  link.arrow_start = sc.Eat("<");
  if (!sc.Eat("--")) LineError(line.number, "Expected an architecture connection");
  link.arrow_end = sc.Eat(">");
  link.end = Port(sc, line.number);
  if (!sc.Eat(":")) LineError(line.number, "Expected a target service");
  link.to = Lookup(services, Name(sc, line.number), line.number);
  if (!sc.AtEnd()) LineError(line.number, "Unexpected text after connection");
  return link;
}

}  // namespace

void ParseArchitecture(const std::vector<SourceLine>& lines, Model& model) {
  if (!AfterFirstWord(lines.front().text).empty()) LineError(lines.front().number, "Invalid architecture header");
  auto& diagram = model.architecture;
  const auto& limits = model.graph.limits;
  Ids groups, services;
  struct Parent {
    bool group;
    int index;
    string_view id;
    int line;
  };
  std::vector<Parent> parents;
  std::vector<size_t> links;
  for (size_t i = 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    model.graph.current = line.range;
    const auto word = FirstWord(line.text);
    const bool group = word == "group";
    const bool junction = word == "junction";
    if (!group && !junction && word != "service") {
      CheckLimit(links.size() >= limits.max_edges, line.range);
      links.push_back(i);
      continue;
    }
    CheckLimit(groups.size() + services.size() >= limits.max_nodes, line.range);
    Scanner sc{AfterFirstWord(line.text)};
    const auto id = Name(sc, line.number);
    if (groups.contains(id) || services.contains(id)) LineError(line.number, "Duplicate architecture ID");
    auto& list = group ? diagram.groups : diagram.services;
    const int index = static_cast<int>(list.size());
    (group ? groups : services).emplace(id, index);
    auto& item = list.emplace_back();
    item.range = line.range;
    item.id = id;
    item.icon = group ? Icon::Cloud : junction ? Icon::Junction : Icon::Server;
    if (!junction) {
      if (sc.Eat("(")) {
        item.icon = IconName(Name(sc, line.number), line.number);
        if (!sc.Eat(")")) LineError(line.number, "Unclosed service icon");
        sc.SkipSpaces();
      }
      item.label = id;
      if (sc.Eat("[")) {
        const auto close = sc.s.find(']', sc.i);
        if (close == string_view::npos) LineError(line.number, "Unclosed service label");
        item.label = CleanLabel(sc.s.substr(sc.i, close - sc.i));
        if (item.label.empty()) LineError(line.number, "Empty service label");
        sc.i = close + 1;
        sc.SkipSpaces();
      }
    }
    if (!sc.AtEnd()) {
      if (sc.Word() != "in") LineError(line.number, "Expected a parent group");
      parents.push_back({group, index, Name(sc, line.number), line.number});
      if (!sc.AtEnd()) LineError(line.number, "Unexpected text after parent group");
    }
  }
  for (const auto& ref : parents) {
    auto& item = (ref.group ? diagram.groups : diagram.services)[ref.index];
    model.graph.current = item.range;
    item.parent = Lookup(groups, ref.id, ref.line);
  }
  for (const auto& item : diagram.groups) {
    size_t depth = 1;
    for (int parent = item.parent; parent >= 0; parent = diagram.groups[parent].parent) {
      if (++depth > diagram.groups.size())
        throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, item.range,
                                "Circular architecture group membership"};
      CheckLimit(depth > limits.max_nesting, item.range);
    }
  }
  for (const auto index : links) {
    model.graph.current = lines[index].range;
    diagram.links.push_back(Link(lines[index], services));
  }
}
}  // namespace huxerui::diagram::detail::syntax
