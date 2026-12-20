// Adapted from imgui_rich_md. Copyright (c) 2022-2026 Pascal Thomet. MIT, see THIRD_PARTY_NOTICES.md.
#include "syntax.h"

#include <algorithm>

namespace huxerui::diagram::detail::syntax {
namespace {

// Generics: List~int~ shown as List<int>, nested ones too (a ~ before a name opens, any other closes)
std::string Generics(string_view text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '~')
      out += text[i];
    else
      out += (i + 1 < text.size() && IsWordChar(text[i + 1]) && i > 0 && IsWordChar(text[i - 1])) ? '<' : '>';
  }
  return out;
}

int AddClass(Model& d, string_view name, int ns) {
  if (name.empty())
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, d.graph.current,
                            "Missing class name"};
  int index = FindNode(d.graph, name);
  if (index >= 0 && d.graph.nodes[index].compartments.empty())
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, d.graph.current,
                            "Invalid class name"};
  if (index < 0) {
    index = AddNode(d.graph, name, ns);
    d.graph.nodes[index].compartments = {{ClassLine{std::string(name)}}, {}, {}};
  } else if (ns >= 0 && d.graph.nodes[index].subgraph < 0)
    d.graph.nodes[index].subgraph = ns;
  return index;
}

// <<annotation>> above the name, a member with parentheses in the methods, any other in the attributes. A $ at
// the end (or after the parentheses) makes a member static, a * abstract.
void AddMember(Node& node, string_view member) {
  member = Trim(member);
  if (member.starts_with("<<") && member.ends_with(">>")) {
    std::string annotation = "\xC2\xAB" + std::string(Trim(member.substr(2, member.size() - 4))) + "\xC2\xBB";
    node.compartments[0].insert(node.compartments[0].end() - 1, ClassLine{annotation});
    return;
  }
  ClassLine line;
  std::string text(member);
  size_t paren = text.find(')');
  for (size_t at :
       {text.empty() ? std::string::npos : text.size() - 1, paren == std::string::npos ? paren : paren + 1}) {
    if (at >= text.size() || (text[at] != '$' && text[at] != '*')) continue;
    (text[at] == '$' ? line.isStatic : line.isAbstract) = true;
    text.erase(at, 1);
    break;
  }
  line.text = Generics(Trim(text));
  node.compartments[member.find('(') != string_view::npos ? 2 : 1].push_back(line);
}

// The ends of a relation: <|, *, o, <, () before the line (-- or ..), |>, *, o, >, () after it
Marker ScanRelationEnd(Scanner& sc, bool before) {
  struct EndToken {
    string_view token;
    Marker marker;
  };

  static const EndToken beforeTokens[] = {{"<|", Marker::Triangle},
                                          {"()", Marker::Lollipop},
                                          {"*", Marker::DiamondFilled},
                                          {"o", Marker::Diamond},
                                          {"<", Marker::Arrow}};
  static const EndToken afterTokens[] = {{"|>", Marker::Triangle},
                                         {"()", Marker::Lollipop},
                                         {"*", Marker::DiamondFilled},
                                         {"o", Marker::Diamond},
                                         {">", Marker::Arrow}};
  for (const EndToken& t : before ? beforeTokens : afterTokens) {
    if (sc.Rest().substr(0, t.token.size()) != t.token) continue;
    char next = sc.Peek(t.token.size());
    if (!before && t.marker == Marker::Diamond && IsWordChar(next)) continue;
    if (before && next != '-' && next != '.')  // an o or a * before the line must touch it
      continue;
    sc.i += t.token.size();
    return t.marker;
  }
  return Marker::None;
}

// A "1" *-- "many" B : label. The markers of a hierarchy (triangle, diamonds) go to the source, an arrow to
// the target, so that the parents and the wholes are laid out first.
bool ScanRelation(const SourceLine& line, Model& d, int ns) {
  const bool uml = d.language == DiagramLanguage::PlantUml;
  Scanner sc{line.text};
  string_view src = uml ? UmlToken(sc, line.number) : sc.Word();
  std::string cardSrc, cardDst;
  if (src.empty() || !ScanQuoted(sc, &cardSrc)) return false;
  sc.SkipSpaces();
  Relation relation;
  relation.markerSrc = ScanRelationEnd(sc, true);
  if (sc.Eat(".."))
    relation.dashed = true;
  else if (!sc.Eat("--") && !(uml && sc.Eat("-")))
    return false;
  relation.markerDst = ScanRelationEnd(sc, false);
  const auto beforeCard = sc.i;
  if (!ScanQuoted(sc, &cardDst)) return false;
  sc.SkipSpaces();
  if (uml && !cardDst.empty() && (sc.AtEnd() || sc.Peek() == ':')) {
    sc.i = beforeCard;
    cardDst.clear();
  }
  string_view dst = uml ? UmlToken(sc, line.number) : sc.Word();
  sc.SkipSpaces();
  std::string label;
  if (sc.Eat(":"))
    label = uml ? UmlText(sc.Rest()) : CleanLabel(sc.Rest());
  else if (!sc.AtEnd())
    return false;
  if (dst.empty()) return false;
  auto hierarchy = [](Marker m) {
    return m == Marker::Triangle || m == Marker::Diamond || m == Marker::DiamondFilled;
  };
  if ((relation.markerSrc == Marker::None && hierarchy(relation.markerDst)) ||
      (relation.markerSrc == Marker::Arrow && relation.markerDst == Marker::None)) {
    std::swap(src, dst), std::swap(cardSrc, cardDst);
    std::swap(relation.markerSrc, relation.markerDst);
  }
  relation.cardinalitySrc = cardSrc;
  relation.cardinalityDst = cardDst;
  Edge edge;
  edge.src = AddClass(d, src, ns);
  edge.dst = AddClass(d, dst, ns);
  edge.label = label;
  edge.end = EdgeEnd::None;
  edge.style = relation.dashed ? LineStyle::Dotted : LineStyle::Solid;
  edge.range = d.graph.current;
  CheckLimit(d.graph.edges.size() >= d.graph.limits.max_edges, d.graph.current);
  d.graph.edges.push_back(edge);
  d.relations.push_back(relation);
  return true;
}

// A note: its own node, linked to its class by a dotted line
void AddClassNote(Model& d, int ns, int target, std::string label) {
  CheckLimit(d.graph.nodes.size() + d.graph.subgraphs.size() >= d.graph.limits.max_nodes, d.graph.current);
  Node note;
  note.range = d.graph.current;
  note.id = "note " + std::to_string(d.graph.nodes.size());
  note.label = std::move(label);
  note.shape = NodeShape::Note;
  note.subgraph = target >= 0 ? d.graph.nodes[target].subgraph : ns;
  d.graph.nodes.push_back(note);
  if (target >= 0) {
    Edge edge;
    edge.src = (int)d.graph.nodes.size() - 1;
    edge.dst = target;
    edge.end = EdgeEnd::None;
    edge.style = LineStyle::Dotted;
    Relation relation;
    relation.dashed = true;
    edge.range = d.graph.current;
    CheckLimit(d.graph.edges.size() >= d.graph.limits.max_edges, d.graph.current);
    d.graph.edges.push_back(edge);
    d.relations.push_back(relation);
  }
}

bool ScanClassNote(string_view line, Model& d, int ns) {
  Scanner sc{line};
  if (sc.Word() != "note") return false;
  sc.SkipSpaces();
  int target = -1;
  if (sc.Rest().substr(0, 4) == "for ") {
    sc.i += 4;
    sc.SkipSpaces();
    string_view name = sc.Word();
    if (name.empty()) return false;
    target = AddClass(d, name, ns);
    sc.SkipSpaces();
  }
  string_view text = Trim(sc.Rest());
  if (text.size() < 2 || text.front() != '"' || text.back() != '"') return false;
  std::string label;
  for (string_view rest = text.substr(1, text.size() - 2); !rest.empty();)  // \n: a line break
  {
    size_t escape = rest.find("\\n");
    label += std::string(rest.substr(0, escape));
    if (escape == string_view::npos) break;
    label += "<br>";
    rest.remove_prefix(escape + 2);
  }
  AddClassNote(d, ns, target, CleanLabel(label));
  return true;
}

// class Name, class Name~T~, class Name["Label"], class Name <<Annotation>>, class Name:::style, then maybe {
bool ScanClassDeclaration(string_view line, Model& d, int ns, int* opened) {
  Scanner sc{AfterFirstWord(line)};
  string_view name = sc.Word();
  if (name.empty()) return false;
  int index = AddClass(d, name, ns);
  Node& node = d.graph.nodes[index];
  std::string display(name);
  if (sc.Peek() == '~')  // generic: up to the last ~ of the line
  {
    size_t last = sc.s.rfind('~');
    if (last == sc.i) return false;
    display = Generics(std::string(name) + std::string(sc.s.substr(sc.i, last + 1 - sc.i)));
    sc.i = last + 1;
  }
  sc.SkipSpaces();
  if (sc.Eat("[")) {
    size_t close = sc.s.find(']', sc.i);
    if (close == string_view::npos) return false;
    display = CleanLabel(sc.s.substr(sc.i, close - sc.i));
    sc.i = close + 1;
    sc.SkipSpaces();
  }
  if (sc.Eat(":::")) d.graph.classes[std::string(name)].emplace_back(sc.Word()), sc.SkipSpaces();
  if (sc.Rest().substr(0, 2) == "<<") {
    size_t close = sc.s.find(">>", sc.i);
    if (close == string_view::npos) return false;
    AddMember(node, sc.s.substr(sc.i, close + 2 - sc.i));
    sc.i = close + 2;
    sc.SkipSpaces();
  }
  node.compartments[0].back().text = display;
  node.label = display;
  node.range = d.graph.current;
  if (sc.Eat("{")) {
    if (sc.Rest().ends_with("}")) {
      auto member = Trim(sc.Rest().substr(0, sc.Rest().size() - 1));
      if (!member.empty()) AddMember(node, member);
      return true;
    }
    *opened = index;
  }
  sc.SkipSpaces();
  return sc.AtEnd();
}

void UmlMember(Node& node, string_view member, int number) {
  ClassLine field;
  member = Trim(member);
  while (member.starts_with('{')) {
    const auto close = member.find('}');
    if (close == member.npos) LineError(number, "Unclosed member modifier");
    const auto modifier = member.substr(1, close - 1);
    if (modifier == "static" || modifier == "classifier")
      field.isStatic = true;
    else if (modifier == "abstract")
      field.isAbstract = true;
    else
      LineError(number, "Unsupported member modifier");
    member = Trim(member.substr(close + 1));
  }
  if (member.empty() || member.ends_with('}')) LineError(number, "Invalid class member");
  field.text = UmlText(member);
  node.compartments[member.find('(') == member.npos ? 1 : 2].push_back(std::move(field));
}

void UmlClasses(const std::vector<SourceLine>& lines, Model& d) {
  auto& graph = d.graph;
  int scope = -1, current = -1;
  bool hideEmpty = false;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto word = FirstWord(line.text);
    Scanner sc{AfterFirstWord(line.text)};
    if (current >= 0) {
      auto& node = graph.nodes[current];
      if (line.text == "}") {
        node.range.end = line.range.end;
        current = -1;
      } else {
        UmlMember(node, line.text, line.number);
      }
    } else if (line.text == "hide empty members") {
      hideEmpty = true;
    } else if (line.text == "hide circle") {
      // Native class headers already omit the classifier icon.
      continue;
    } else if (word == "package" || word == "namespace") {
      const auto name = UmlDeclaration(sc, line.number);
      if (sc.Rest() != "{" || FindSubgraph(graph, name.id) >= 0 || FindNode(graph, name.id) >= 0)
        LineError(line.number, "Invalid or repeated package");
      scope = AddSubgraph(graph, name.id, UmlText(name.label), scope);
    } else if (line.text == "}") {
      if (scope < 0) LineError(line.number, "Unexpected closing brace");
      scope = graph.subgraphs[scope].parent;
    } else if (word == "class" || word == "interface" || word == "abstract" || word == "enum") {
      if (word == "abstract" && FirstWord(sc.Rest()) == "class") sc.Eat("class");
      const auto name = UmlDeclaration(sc, line.number);
      if (FindSubgraph(graph, name.id) >= 0) LineError(line.number, "Package ID used as a class name");
      const auto index = AddClass(d, name.id, scope);
      auto& node = graph.nodes[index];
      node.label = UmlText(name.label);
      node.range = line.range;
      if (sc.Peek() == '<' && sc.Peek(1) != '<') {
        const auto close = sc.Rest().find('>');
        if (close == string_view::npos) LineError(line.number, "Unclosed generic parameters");
        node.label += sc.Rest().substr(0, close + 1);
        sc.i += close + 1;
        sc.SkipSpaces();
      }
      node.compartments.front().back().text = node.label;
      if (word != "class") AddMember(node, "<<" + std::string(word) + ">>");
      if (sc.Eat("<<")) {
        const auto close = sc.Rest().find(">>");
        if (!close || close == string_view::npos) LineError(line.number, "Invalid class stereotype");
        AddMember(node, sc.s.substr(sc.i - 2, close + 4));
        sc.i += close + 2;
        sc.SkipSpaces();
      }
      std::vector<std::pair<string_view, bool>> parents;
      while (FirstWord(sc.Rest()) == "extends" || FirstWord(sc.Rest()) == "implements") {
        const bool dashed = sc.Word() == "implements";
        do {
          parents.emplace_back(UmlToken(sc, line.number), dashed);
        } while (sc.Eat(","));
      }
      if (auto fill = UmlColor(sc, line.number)) graph.styles[node.id].fill = fill;
      if (sc.Eat("{")) {
        const auto rest = Trim(sc.Rest());
        if (rest.empty()) {
          current = index;
        } else {
          if (!rest.ends_with('}')) LineError(line.number, "Unclosed inline class");
          const auto member = Trim(rest.substr(0, rest.size() - 1));
          if (!member.empty()) UmlMember(node, member, line.number);
        }
      } else if (!sc.AtEnd()) {
        LineError(line.number, "Unexpected class suffix");
      }
      for (const auto& [parent, dashed] : parents) {
        CheckLimit(graph.edges.size() >= graph.limits.max_edges, line.range);
        Edge edge;
        edge.src = AddClass(d, parent, -1);
        edge.dst = index;
        edge.end = EdgeEnd::None;
        edge.style = dashed ? LineStyle::Dotted : LineStyle::Solid;
        edge.range = line.range;
        graph.edges.push_back(edge);
        Relation relation;
        relation.markerSrc = Marker::Triangle;
        relation.dashed = dashed;
        d.relations.push_back(relation);
      }
    } else if (word == "note") {
      const auto side = sc.Word();
      sc.SkipSpaces();
      if ((side != "left" && side != "right" && side != "top" && side != "bottom") || sc.Word() != "of")
        LineError(line.number, "Expected a note attached to a class");
      const int target = AddClass(d, UmlToken(sc, line.number), scope);
      std::string text;
      if (sc.Eat(":")) {
        text = UmlText(sc.Rest());
      } else {
        if (!sc.AtEnd()) LineError(line.number, "Invalid class note");
        while (++i < lines.size() && lines[i].text != "end note") {
          if (!text.empty()) text += '\n';
          text += UmlText(lines[i].text);
        }
        if (i == lines.size()) LineError(line.number, "Unclosed class note");
        graph.current.end = lines[i].range.end;
      }
      if (text.empty()) LineError(line.number, "Empty class note");
      AddClassNote(d, scope, target, std::move(text));
    } else {
      Scanner endpoint{line.text};
      const auto id = UmlToken(endpoint, line.number);
      if (endpoint.Eat(":"))
        UmlMember(graph.nodes[AddClass(d, id, scope)], endpoint.Rest(), line.number);
      else if (!ScanRelation(line, d, scope))
        LineError(line.number, "Expected a class declaration or relationship");
    }
  }
  if (current >= 0 || scope >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            current >= 0 ? graph.nodes[current].range : graph.subgraphs[scope].range,
                            "Unclosed class or package"};
  if (hideEmpty)
    for (auto& node : graph.nodes)
      std::erase_if(node.compartments, [](const auto& part) { return part.empty(); });
}

}  // namespace

void ParseClass(const std::vector<SourceLine>& lines, Model& d) {
  if (d.language == DiagramLanguage::PlantUml) {
    UmlClasses(lines, d);
    return;
  }
  std::vector<std::pair<int, int>> namespaces;  // the open ones: subgraph, line of the opening
  auto ns = [&]() { return namespaces.empty() ? -1 : namespaces.back().first; };
  int current = -1, currentLine = 0;  // inside `class X {`
  for (const SourceLine& line : lines) {
    d.graph.current = line.range;
    string_view word = FirstWord(line.text);
    if (current >= 0) {
      if (line.text == "}")
        current = -1;
      else
        AddMember(d.graph.nodes[current], line.text);
      continue;
    }
    if (word == "classDiagram" || word == "classDiagram-v2") continue;
    if (word == "direction") {
      SetDirection(d.graph, -1, line);
      continue;
    }
    if (word == "namespace")  // namespace Name, namespace Name["Label"], namespace A.B.C (A contains B, B
                              // contains C)
    {
      string_view rest = AfterFirstWord(line.text);
      if (rest.ends_with("{")) rest = Trim(rest.substr(0, rest.size() - 1));
      string_view name = rest;
      std::string title;
      size_t bracket = rest.find('[');
      if (bracket != string_view::npos && rest.ends_with("]")) {
        name = Trim(rest.substr(0, bracket));
        title = CleanLabel(rest.substr(bracket + 1, rest.size() - bracket - 2));
      }
      int parent = ns();
      // each level inside the previous one, named by its own part (its id: the path)
      while (!name.empty()) {
        size_t dot = name.find('.');
        string_view part = name.substr(0, dot);
        bool last = dot == string_view::npos;
        std::string id = parent < 0 ? std::string(part) : d.graph.subgraphs[parent].id + "." + std::string(part);
        parent = AddSubgraph(d.graph, id, last && !title.empty() ? title : std::string(part), parent);
        name = last ? string_view() : name.substr(dot + 1);
      }
      if (parent < 0 || parent == ns()) LineError(line.number, "Missing namespace name");
      CheckLimit(namespaces.size() >= d.graph.limits.max_nesting, line.range);
      namespaces.push_back({parent, line.number});
      continue;
    }
    if (line.text == "}") {
      if (namespaces.empty()) {
        LineError(line.number, "`}` without a block to close");
      }
      namespaces.pop_back();
      continue;
    }
    if (word == "class") {
      int opened = -1;
      if (!ScanClassDeclaration(line.text, d, ns(), &opened)) {
        LineError(line.number, "cannot parse `" + std::string(line.text) + "`");
      }
      if (opened >= 0) current = opened, currentLine = line.number;
      continue;
    }
    if (line.text.starts_with("<<") && line.text.find(">>") != string_view::npos)  // <<interface>> Shape
    {
      size_t close = line.text.find(">>");
      int index = AddClass(d, Trim(line.text.substr(close + 2)), ns());
      AddMember(d.graph.nodes[index], line.text.substr(0, close + 2));
      continue;
    }
    if (IsStylingLine(word)) {
      ReadStyle(d, line.text);
      continue;
    }
    if (ScanClassNote(line.text, d, ns()) || ScanRelation(line, d, ns())) continue;
    // Name : member
    Scanner sc{line.text};
    string_view name = sc.Word();
    sc.SkipSpaces();
    if (!name.empty() && sc.Eat(":") && !Trim(sc.Rest()).empty()) {
      AddMember(d.graph.nodes[AddClass(d, name, ns())], sc.Rest());
      continue;
    }
    LineError(line.number, "cannot parse `" + std::string(line.text) + "`");
  }
  if (current >= 0)
    LineError(currentLine, "the block of `" + d.graph.nodes[current].id + "` is not closed");
  else if (!namespaces.empty())
    LineError(namespaces.back().second,
              "the namespace `" + d.graph.subgraphs[namespaces.back().first].id + "` is not closed");
}

}  // namespace huxerui::diagram::detail::syntax
