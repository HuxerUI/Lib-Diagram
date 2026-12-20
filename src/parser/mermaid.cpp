// Part of imgui_rich_md - MIT License - Copyright (c) 2022-2026 Pascal Thomet -
// https://github.com/pthom/imgui_rich_md
#include "syntax.h"
#include <charconv>
#include <limits>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <string_view>

namespace huxerui::diagram::detail {
namespace syntax {

string_view Trim(string_view s) {
  while (!s.empty() && std::isspace((unsigned char)s.front())) s.remove_prefix(1);
  while (!s.empty() && std::isspace((unsigned char)s.back())) s.remove_suffix(1);
  return s;
}

bool StartsWith(string_view s, string_view prefix) {
  return s.substr(0, prefix.size()) == prefix;
}

bool EndsWith(string_view s, string_view suffix) {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

// The first word of a line, and what follows it
string_view FirstWord(string_view line) {
  size_t n = 0;
  while (n < line.size() && !std::isspace((unsigned char)line[n])) ++n;
  return line.substr(0, n);
}

string_view AfterFirstWord(string_view line) {
  return Trim(line.substr(FirstWord(line).size()));
}

std::vector<SourceLine> Lines(const std::string& source) {
  std::vector<SourceLine> lines;
  string_view input(source);
  int number = 1;
  size_t start = input.starts_with("\xEF\xBB\xBF") ? 3 : 0;
  bool quoted = false;
  int brackets = 0;
  auto emit = [&](size_t end) {
    string_view part = Trim(input.substr(start, end - start));
    if (!part.empty()) {
      const auto pos = static_cast<size_t>(part.data() - input.data());
      lines.push_back({number, part, {pos, pos + part.size()}});
    }
  };
  for (size_t i = start; i < input.size(); ++i) {
    char ch = input[i];
    if (ch == '\n') {
      emit(i);
      ++number;
      start = i + 1;
      quoted = false;
      brackets = 0;
    } else if (ch == '"') {
      quoted = !quoted;
    } else if (!quoted) {
      if (input.substr(i, 2) == "%%") {
        emit(i);
        size_t end = input.find('\n', i);
        if (end == string_view::npos) return lines;
        i = end;
        start = i + 1;
        ++number;
        brackets = 0;
      } else if (ch == '[' || ch == '(')
        ++brackets;
      else if (ch == ']' || ch == ')')
        brackets = std::max(0, brackets - 1);
      else if (ch == ';' && !brackets) {
        const auto tail = input.substr(i - std::min<size_t>(i - start, 8), std::min<size_t>(i - start, 8));
        const auto hash = tail.rfind('#');
        if (hash != string_view::npos) {
          const auto name = tail.substr(hash + 1);
          if (name == "quot" || name == "amp" || name == "lt" || name == "gt" || name == "nbsp" ||
              (!name.empty() && name.find_first_not_of("0123456789") == string_view::npos &&
               !Trim(input.substr(start, i - start)).starts_with("style ") &&
               !Trim(input.substr(start, i - start)).starts_with("classDef ")))
            continue;
        }
        emit(i);
        start = i + 1;
      }
    }
  }
  emit(input.size());
  return lines;
}

struct SyntaxError {
  int number;
  std::string message;
};

[[noreturn]] void LineError(int number, std::string message) {
  throw SyntaxError{number, std::move(message)};
}

void CheckLimit(bool exceeded, DiagramSourceRange range) {
  if (exceeded)
    throw DiagramDiagnostic{DiagramErrorCode::LimitExceeded, DiagramDiagnosticSeverity::Error, range,
                            "Diagram complexity limit exceeded"};
}

int Positive(string_view value, int number) {
  if (value.empty()) return 1;
  int n{};
  const auto result = std::from_chars(value.data(), value.data() + value.size(), n);
  if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || n < 1)
    LineError(number, "Invalid autonumber value");
  return n;
}

bool IsKeyLine(string_view text, string_view key, char* opener) {
  if (!StartsWith(text, key)) return false;
  string_view rest = Trim(text.substr(key.size()));
  *opener = rest.empty() ? '\0' : rest.front();
  return *opener == ':' || *opener == '{';
}

// The lines Mermaid reads but that are not drawn here: a YAML front matter at the start (--- ... ---: a title,
// a configuration), and the accessibility lines (accTitle: ..., accDescr: ..., accDescr { ... })
void SkipUndrawnLines(std::vector<SourceLine>& lines) {
  if (!lines.empty() && lines[0].text == "---") {
    size_t close = 1;
    while (close < lines.size() && lines[close].text != "---") ++close;
    if (close == lines.size()) {
      LineError(lines[0].number, "the front matter is not closed (---)");
    }
    lines.erase(lines.begin(), lines.begin() + (long)close + 1);
  }
  std::vector<SourceLine> kept;
  for (size_t i = 0; i < lines.size(); ++i) {
    char opener = 0;
    if (IsKeyLine(lines[i].text, "accTitle", &opener) || IsKeyLine(lines[i].text, "accDescr", &opener)) {
      if (opener == '{' && lines[i].text.back() != '}')  // a block: up to its closing brace
        while (i + 1 < lines.size() && lines[i].text.back() != '}') ++i;
      continue;
    }
    kept.push_back(lines[i]);
  }
  lines = std::move(kept);
}

bool IsStylingLine(string_view word) {
  for (string_view w : {"classDef", "class", "cssClass", "style", "linkStyle", "click", "callback", "link"})
    if (word == w) return true;
  return false;
}

int FindNode(const Graph& graph, string_view id) {
  for (size_t i = 0; i < graph.nodes.size(); ++i)
    if (graph.nodes[i].id == id) return (int)i;
  return -1;
}

int FindSubgraph(const Graph& graph, string_view id) {
  for (size_t i = 0; i < graph.subgraphs.size(); ++i)
    if (graph.subgraphs[i].id == id) return (int)i;
  return -1;
}

// A subgraph (or a namespace), created at its first mention; its title is the last one given
int AddSubgraph(Graph& graph, string_view id, const std::string& title, int parent, bool region) {
  int index = FindSubgraph(graph, id);
  if (index < 0) {
    CheckLimit(graph.subgraphs.size() + graph.nodes.size() >= graph.limits.max_nodes, graph.current);
    size_t depth = region ? 0 : 1;
    for (int a = parent; a >= 0; a = graph.subgraphs[a].parent)
      if (!graph.subgraphs[a].region) ++depth;
    CheckLimit(depth > graph.limits.max_nesting, graph.current);
    graph.subgraphs.emplace_back();
    graph.subgraphs.back().range = graph.current;
    graph.subgraphs.back().id = std::string(id);
    graph.subgraphs.back().parent = parent;
    graph.subgraphs.back().region = region;
    index = (int)graph.subgraphs.size() - 1;
  }
  graph.subgraphs[index].title = title;
  return index;
}

// A node, created at its first mention; a node first seen outside a subgraph joins the first one that mentions
// it
int AddNode(Graph& graph, string_view id, int subgraph) {
  int index = FindNode(graph, id);
  if (index < 0) {
    CheckLimit(graph.nodes.size() + graph.subgraphs.size() >= graph.limits.max_nodes, graph.current);
    Node node;
    node.range = graph.current;
    node.id = node.label = std::string(id);
    node.subgraph = subgraph;
    graph.nodes.push_back(node);
    return (int)graph.nodes.size() - 1;
  }
  if (subgraph >= 0 && graph.nodes[index].subgraph < 0) graph.nodes[index].subgraph = subgraph;
  return index;
}

// Flowcharts

// A label as written in the source: without its quotes, with its line breaks (<br>) and entity codes (#quot;,
// #35;)
std::string CleanLabel(string_view text) {
  text = Trim(text);
  if (text.size() >= 2 && text.front() == '"' && text.back() == '"') text = text.substr(1, text.size() - 2);
  std::string out;
  for (size_t i = 0; i < text.size();) {
    if (text[i] == '<')  // <br>, <br/>, <br />
    {
      size_t close = text.find_first_of("<>", i + 1);
      if (close != string_view::npos && text[close] != '>') close = string_view::npos;
      std::string tag;
      for (size_t k = i + 1; close != string_view::npos && k < close; ++k)
        if (!std::isspace((unsigned char)text[k]) && text[k] != '/')
          tag += (char)std::tolower((unsigned char)text[k]);
      if (tag == "br") {
        out += '\n';
        i = close + 1;
        continue;
      }
    }
    if (text[i] == '#')  // #quot; #35;
    {
      size_t semicolon = text.substr(i, 9).find(';');
      if (semicolon != string_view::npos) semicolon += i;
      if (semicolon != string_view::npos && semicolon - i <= 8) {
        string_view name = text.substr(i + 1, semicolon - i - 1);
        const char* named = name == "quot"   ? "\""
                            : name == "amp"  ? "&"
                            : name == "lt"   ? "<"
                            : name == "gt"   ? ">"
                            : name == "nbsp" ? " "
                                             : nullptr;
        unsigned code = 0;
        bool numeric = !name.empty();
        for (char c : name)
          numeric = numeric && std::isdigit((unsigned char)c), code = code * 10 + (unsigned)(c - '0');
        if (named || (numeric && code >= 32 && code < 0x110000 && (code < 0xd800 || code > 0xdfff) &&
                      code != 0xfffe && code != 0xffff)) {
          if (named)
            out += named;
          else if (code < 0x80)
            out += (char)code;
          else if (code < 0x800)
            out += (char)(0xC0 | (code >> 6)), out += (char)(0x80 | (code & 0x3F));
          else if (code < 0x10000)
            out += (char)(0xE0 | (code >> 12)), out += (char)(0x80 | ((code >> 6) & 0x3F)),
                out += (char)(0x80 | (code & 0x3F));
          else
            out += (char)(0xF0 | (code >> 18)), out += (char)(0x80 | ((code >> 12) & 0x3F)),
                out += (char)(0x80 | ((code >> 6) & 0x3F)), out += (char)(0x80 | (code & 0x3F));
          i = semicolon + 1;
          continue;
        }
      }
    }
    out += text[i++];
  }
  return out;
}

// A node reference: an id, optionally its shape and label (A[label], A(label), A{label}, ...; a label may be
// quoted), and a :::class suffix
bool ScanNodeRef(Scanner& sc, Model& model, int subgraph, int* nodeIndex) {
  auto& graph = model.graph;
  sc.SkipSpaces();
  string_view id = sc.Word();
  if (id.empty()) return false;
  const bool in_lane = model.kind == DiagramType::Swimlane && subgraph >= 0;
  const int previous = in_lane ? FindNode(graph, id) : -1;
  const bool first_lane = previous >= 0 && graph.nodes[previous].subgraph < 0;
  *nodeIndex = AddNode(graph, id, subgraph);
  auto& owner = graph.nodes[*nodeIndex];
  if (first_lane) owner.range = graph.current;
  const bool shared = in_lane && owner.subgraph != subgraph;
  if (shared)
    model.diagnostics.push_back({DiagramErrorCode::UnsupportedFeature, DiagramDiagnosticSeverity::Warning,
                                 graph.current, "Node already belongs to another lane: " + owner.id});
  const size_t afterId = sc.i;
  sc.SkipSpaces();
  const size_t opener = sc.i;

  struct Bracket {
    string_view open, close;
    NodeShape shape;
  };

  static const Bracket brackets[] = {
      // the longest openers first
      {"(((", ")))", NodeShape::DoubleCircle},
      {"((", "))", NodeShape::Circle},
      {"([", "])", NodeShape::Stadium},
      {"[[", "]]", NodeShape::Subroutine},
      {"[(", ")]", NodeShape::Cylinder},
      {"{{", "}}", NodeShape::Hexagon},
      {"[/", "/]", NodeShape::Parallelogram},
      {"[/", "\\]", NodeShape::Trapezoid},
      {"[\\", "\\]", NodeShape::ParallelogramAlt},
      {"[\\", "/]", NodeShape::TrapezoidAlt},
      {"[", "]", NodeShape::Rect},
      {"(", ")", NodeShape::Rounded},
      {"{", "}", NodeShape::Diamond},
      {">", "]", NodeShape::Asymmetric},
  };
  bool matched = false;
  for (const Bracket& b : brackets) {
    sc.i = opener;
    if (!sc.Eat(b.open)) continue;
    size_t labelStart = sc.i, labelEnd;
    sc.SkipSpaces();
    if (sc.Peek() == '"')  // a quoted label may contain the closing bracket
    {
      size_t quote = sc.s.find('"', sc.i + 1);
      if (quote == string_view::npos) continue;
      sc.i = quote + 1;
      sc.SkipSpaces();
      if (sc.s.substr(sc.i, b.close.size()) != b.close) continue;
      labelEnd = sc.i;
    } else {
      labelEnd = sc.s.find(b.close, labelStart);
      if (labelEnd == string_view::npos) continue;
    }
    if (!shared) {
      owner.range = graph.current;
      owner.label = CleanLabel(sc.s.substr(labelStart, labelEnd - labelStart));
      owner.shape = b.shape;
    }
    sc.i = labelEnd + b.close.size();
    matched = true;
    break;
  }
  if (!matched) sc.i = afterId;  // no shape (an opener without its closer is left for the caller to reject)
  if (sc.Eat(":::")) graph.classes[std::string(id)].emplace_back(sc.Word());
  return true;
}

// A group of nodes: A, or A & B & C
bool ScanGroup(Scanner& sc, Model& model, int subgraph, std::vector<int>* nodes) {
  do {
    int node;
    if (!ScanNodeRef(sc, model, subgraph, &node)) return false;
    nodes->push_back(node);
    sc.SkipSpaces();
  } while (sc.Eat("&"));
  return true;
}

// The end of a link's line: >, o or x (an o or an x followed by a letter is the next node, unless `strict`)
bool ScanLinkEnd(Scanner& sc, Edge* edge, bool strict) {
  char c = sc.Peek();
  if (c == '>')
    edge->end = EdgeEnd::Arrow;
  else if ((c == 'o' || c == 'x') && (!strict || !IsWordChar(sc.Peek(1))))
    edge->end = c == 'o' ? EdgeEnd::Circle : EdgeEnd::Cross;
  else
    return false;
  ++sc.i;
  return true;
}

// A link: an optional start marker (<, o, x), a line (-- solid, == thick, -.- dotted, ~~~ invisible, of any
// length), an optional end marker (>, o, x). Its text goes inside (A -- text --> B) or after (A -->|text| B).
bool ScanLink(Scanner& sc, Edge* edge) {
  sc.SkipSpaces();
  edge->end = EdgeEnd::None;
  if (sc.Eat("~~~")) {
    while (sc.Eat("~")) {
    }
    edge->style = LineStyle::Invisible;
  } else {
    char c = sc.Peek(), next = sc.Peek(1);
    if ((c == '<' || c == 'o' || c == 'x') && (next == '-' || next == '=' || next == '.')) {
      edge->start = c == '<' ? EdgeEnd::Arrow : c == 'o' ? EdgeEnd::Circle : EdgeEnd::Cross;
      ++sc.i;
      c = next;
    }
    if (c == '-' && sc.Peek(1) == '.')  // dotted: -.-, -.->, -..->, or -. text .->
    {
      ++sc.i;
      int dots = 0;
      while (sc.Eat(".")) ++dots;
      edge->style = LineStyle::Dotted;
      if (sc.Eat("-"))
        ScanLinkEnd(sc, edge, true);
      else if (dots == 1 && std::isspace((unsigned char)sc.Peek())) {
        size_t close = sc.s.find(".-", sc.i);
        if (close == string_view::npos) return false;
        edge->label = CleanLabel(sc.s.substr(sc.i, close - sc.i));
        sc.i = close;
        while (sc.Eat(".")) {
        }
        if (!sc.Eat("-")) return false;
        ScanLinkEnd(sc, edge, true);
      } else
        return false;
    } else if (c == '-' || c == '=')  // solid or thick, of any length, or -- text -->
    {
      int n = 0;
      while (sc.Peek() == c) ++sc.i, ++n;
      if (n < 2) return false;
      edge->style = c == '=' ? LineStyle::Thick : LineStyle::Solid;
      if (!ScanLinkEnd(sc, edge, n > 2) && n == 2) {
        if (!std::isspace((unsigned char)sc.Peek())) return false;
        size_t close = sc.s.find(std::string(2, c), sc.i);  // the closing line
        if (close == string_view::npos) return false;
        edge->label = CleanLabel(sc.s.substr(sc.i, close - sc.i));
        sc.i = close;
        n = 0;
        while (sc.Peek() == c) ++sc.i, ++n;
        if (!ScanLinkEnd(sc, edge, true) && n < 3) return false;
      }
    } else
      return false;
  }
  sc.SkipSpaces();
  if (sc.Eat("|")) {
    size_t close = sc.s.find('|', sc.i);
    if (close == string_view::npos) return false;
    edge->label = CleanLabel(sc.s.substr(sc.i, close - sc.i));
    sc.i = close + 1;
  }
  return true;
}

void SetDirection(Graph& graph, int group, const SourceLine& line) {
  const auto dir = AfterFirstWord(line.text);
  const bool vertical = dir == "TD" || dir == "TB" || dir == "BT";
  const bool reversed = dir == "BT" || dir == "RL";
  if (!vertical && dir != "LR" && dir != "RL") LineError(line.number, "Invalid diagram direction");
  if (group < 0) {
    graph.vertical = vertical;
    graph.reversed = reversed;
  } else {
    auto& box = graph.subgraphs[group];
    box.hasDirection = true;
    box.vertical = vertical;
    box.reversed = reversed;
  }
}

void ParseFlowchart(const std::vector<SourceLine>& lines, Model& d) {
  Graph& graph = d.graph;
  const bool lanes = d.kind == DiagramType::Swimlane;
  std::vector<int> open;  // the open subgraphs, the innermost last
  for (const SourceLine& line : lines) {
    d.graph.current = line.range;
    const int subgraph = open.empty() ? -1 : open.back();
    string_view word = FirstWord(line.text);
    if (lanes && &line == &lines.front()) {
      if (!AfterFirstWord(line.text).empty()) SetDirection(graph, -1, line);
      continue;
    }
    if (!lanes && (word == "graph" || word == "flowchart" || word == "flowchart-elk")) {
      string_view direction = AfterFirstWord(line.text);
      if (direction.empty() || direction == "TD" || direction == "TB" || direction == "BT")
        graph.vertical = true, graph.reversed = direction == "BT";
      else if (direction == "LR" || direction == "RL")
        graph.vertical = false, graph.reversed = direction == "RL";
      else {
        LineError(line.number, "unknown direction `" + std::string(direction) + "`");
      }
      continue;
    }
    if (word == "subgraph") {
      if (lanes && subgraph >= 0) LineError(line.number, "Nested swimlanes are unsupported");
      // subgraph id, subgraph id[title], or subgraph some title
      string_view rest = AfterFirstWord(line.text);
      Scanner sc{rest};
      string_view id = sc.Word();
      sc.SkipSpaces();
      std::string title;
      if (!id.empty() && sc.AtEnd())
        title = std::string(id);
      else if (!id.empty() && sc.Eat("[") && EndsWith(rest, "]"))
        title = CleanLabel(rest.substr(sc.i, rest.size() - 1 - sc.i));
      else
        id = rest, title = CleanLabel(rest);
      if (id.empty() || FindSubgraph(graph, id) >= 0) LineError(line.number, "Missing or repeated subgraph ID");
      open.push_back(AddSubgraph(graph, id, title, subgraph));
      continue;
    }
    if (line.text == "end") {
      if (open.empty()) LineError(line.number, "Unexpected end");
      open.pop_back();
      continue;
    }
    if (word == "direction" && subgraph >= 0) {
      if (lanes) LineError(line.number, "Set the direction on the swimlane header");
      SetDirection(graph, subgraph, line);
      continue;
    }
    if (IsStylingLine(word)) {
      ReadStyle(d, line.text);
      continue;
    }
    // Nodes, and links between them: A --> B & C --> D (every node of a group to every node of the next)
    Scanner sc{line.text};
    std::vector<int> left;
    bool ok = ScanGroup(sc, d, subgraph, &left);
    while (ok && !sc.AtEnd()) {
      Edge link;
      std::vector<int> right;
      ok = ScanLink(sc, &link) && ScanGroup(sc, d, subgraph, &right);
      if (!ok) break;
      CheckLimit(!left.empty() && right.size() > (graph.limits.max_edges - graph.edges.size()) / left.size(),
                 line.range);
      link.range = line.range;
      for (int a : left)
        for (int b : right) {
          Edge edge = link;
          edge.src = a, edge.dst = b;
          graph.edges.push_back(edge);
        }
      left = right;
    }
    if (!ok) {
      LineError(line.number, "cannot parse `" + std::string(line.text) + "`");
    }
  }
  if (!open.empty()) LineError(lines.back().number, "Unclosed subgraph");
  if (lanes) {
    for (const auto& node : graph.nodes) {
      if (node.subgraph < 0)
        throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, node.range,
                                "Declare node " + node.id + " in a lane"};
    }
    return;
  }
  // A link to (or from) the id of a subgraph that has nodes ends on its box: the node the id made goes away
  for (size_t b = 0; b < graph.subgraphs.size(); ++b) {
    int phantom = FindNode(graph, graph.subgraphs[b].id);
    bool hasMembers = false;
    for (const Node& nd : graph.nodes)
      for (int s = nd.subgraph; s >= 0 && !hasMembers; s = graph.subgraphs[s].parent) hasMembers = s == (int)b;
    if (phantom < 0 || !hasMembers) continue;
    for (Edge& e : graph.edges) {
      if (e.src == phantom) e.srcBox = (int)b, e.src = -1;
      if (e.dst == phantom) e.dstBox = (int)b, e.dst = -1;
      e.src -= e.src > phantom ? 1 : 0;
      e.dst -= e.dst > phantom ? 1 : 0;
    }
    graph.nodes.erase(graph.nodes.begin() + phantom);
  }
}

// Sequence diagrams

int AddParticipant(Sequence& seq, string_view id, string_view label = {}, bool actor = false) {
  for (size_t i = 0; i < seq.participantIds.size(); ++i)
    if (seq.participantIds[i] == id) {
      if (!label.empty()) seq.participantLabels[i] = CleanLabel(label);
      seq.participantIsActor[i] = seq.participantIsActor[i] || actor;
      return (int)i;
    }
  if (id.empty())
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, seq.current,
                            "Missing participant ID"};
  CheckLimit(seq.participantIds.size() >= seq.maxParticipants, seq.current);
  seq.ranges.push_back(seq.current);
  seq.participantIds.emplace_back(id);
  seq.participantLabels.push_back(CleanLabel(label.empty() ? id : label));
  seq.participantIsActor.push_back(actor);
  return (int)seq.participantIds.size() - 1;
}

bool EqualsNoCase(string_view a, string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
  return true;
}

// Note over A,B: text / Note left of A: text / Note right of A: text
bool ScanNote(string_view line, Sequence& seq) {
  if (!EqualsNoCase(FirstWord(line), "note")) return false;
  string_view rest = AfterFirstWord(line);
  SequenceRow row;
  row.isNote = true;
  bool found = false;
  const std::pair<string_view, int> placements[] = {{"over", 0}, {"right of", 1}, {"left of", -1}};
  for (const auto& [where, placement] : placements)
    if (rest.size() > where.size() && EqualsNoCase(rest.substr(0, where.size()), where) &&
        std::isspace((unsigned char)rest[where.size()])) {
      rest = Trim(rest.substr(where.size()));
      row.notePlacement = placement;
      found = true;
      break;
    }
  size_t colon = rest.find(':');
  if (!found || colon == string_view::npos) return false;
  string_view names = rest.substr(0, colon);
  while (!names.empty()) {
    size_t comma = names.find(',');
    string_view name = Trim(names.substr(0, comma));
    if (name.empty()) return false;
    row.over.push_back(AddParticipant(seq, name));
    if (comma == string_view::npos) break;
    names.remove_prefix(comma + 1);
  }
  if (row.over.empty() || (row.notePlacement != 0 && row.over.size() != 1)) return false;
  row.text = CleanLabel(rest.substr(colon + 1));
  row.range = seq.current;
  seq.rows.push_back(row);
  return true;
}

// The state of the parser of a sequence diagram
struct SequenceParser {
  Sequence& seq;
  std::vector<std::pair<int, int>> openFrames;      // index in seq.frames, line of the opening
  std::map<int, std::vector<int>> openActivations;  // participant -> indices in seq.activations
  int nextNumber = 0, numberStep = 1;               // autonumber (0: off)

  void Activate(int participant, int row) {
    SequenceActivation a;
    a.participant = participant;
    a.startRow = row;
    openActivations[participant].push_back((int)seq.activations.size());
    seq.activations.push_back(a);
  }

  bool Deactivate(int participant, int row) {
    auto& open = openActivations[participant];
    if (open.empty()) return false;
    seq.activations[open.back()].endRow = row;
    open.pop_back();
    return true;
  }
};

// A->>B: text, A-->>+B: text (activates B), B-->>-A: text (deactivates B)
// The arrows: ->, --> (no head), ->>, -->> (filled), -x, --x (cross), -), --) (open), <<->>, <<-->> (both)
bool ScanMessage(string_view line, SequenceParser& parser, std::string* error) {
  Sequence& seq = parser.seq;

  struct ArrowToken {
    string_view token;
    bool dashed;
    SequenceArrow start, end;
  };

  static const ArrowToken arrows[] = {
      {"<<-->>", true, SequenceArrow::Filled, SequenceArrow::Filled},
      {"<<->>", false, SequenceArrow::Filled, SequenceArrow::Filled},
      {"-->>", true, SequenceArrow::None, SequenceArrow::Filled},
      {"->>", false, SequenceArrow::None, SequenceArrow::Filled},
      {"--x", true, SequenceArrow::None, SequenceArrow::Cross},
      {"-x", false, SequenceArrow::None, SequenceArrow::Cross},
      {"--)", true, SequenceArrow::None, SequenceArrow::Open},
      {"-)", false, SequenceArrow::None, SequenceArrow::Open},
      {"-->", true, SequenceArrow::None, SequenceArrow::None},
      {"->", false, SequenceArrow::None, SequenceArrow::None},
  };
  Scanner sc{line};
  string_view src = sc.Word();
  sc.SkipSpaces();
  const ArrowToken* found = nullptr;
  for (const ArrowToken& a : arrows)  // the longest token that matches
    if (sc.Rest().substr(0, a.token.size()) == a.token && (!found || a.token.size() > found->token.size()))
      found = &a;
  if (src.empty() || !found) return false;
  sc.i += found->token.size();
  sc.SkipSpaces();
  bool activate = sc.Eat("+"), deactivate = !activate && sc.Eat("-");
  sc.SkipSpaces();
  string_view dst = sc.Word();
  sc.SkipSpaces();
  if (dst.empty() || !sc.Eat(":")) return false;
  SequenceRow row;
  row.dashed = found->dashed;
  row.arrowStart = found->start;
  row.arrowEnd = found->end;
  row.src = AddParticipant(seq, src);
  row.dst = AddParticipant(seq, dst);
  row.text = CleanLabel(sc.Rest());
  if (parser.nextNumber > 0) {
    row.number = parser.nextNumber;
    if (parser.numberStep > (std::numeric_limits<int>::max)() - parser.nextNumber) {
      *error = "Message number overflow";
      return false;
    }
    parser.nextNumber += parser.numberStep;
  }
  int index = (int)seq.rows.size();
  row.range = seq.current;
  seq.rows.push_back(row);
  if (activate) parser.Activate(row.dst, index);
  if (deactivate && !parser.Deactivate(row.src, index)) {
    *error = "`" + std::string(src) + "` is not active";
    return false;
  }
  return true;
}

void ParseSequence(const std::vector<SourceLine>& lines, Model& d) {
  Sequence& seq = d.sequence;
  SequenceParser parser{seq, {}, {}};
  const auto limit = d.graph.limits.max_edges;
  for (const SourceLine& line : lines) {
    d.graph.current = seq.current = line.range;
    CheckLimit(seq.rows.size() > limit || seq.frames.size() > limit || seq.activations.size() > limit, line.range);
    string_view word = FirstWord(line.text);
    string_view rest = AfterFirstWord(line.text);
    if (word == "sequenceDiagram" || word == "title" || StartsWith(word, "title:"))  // a title: not drawn
      continue;
    if (word == "participant" || word == "actor") {
      size_t as = rest.find(" as ");
      if (rest.ends_with(" as")) LineError(line.number, "Missing participant alias");
      if (as == string_view::npos)
        AddParticipant(seq, Trim(rest), {}, word == "actor");
      else
        AddParticipant(seq, Trim(rest.substr(0, as)), Trim(rest.substr(as + 4)), word == "actor");
      continue;
    }
    if (word == "autonumber") {
      Scanner sc{rest};
      string_view start = sc.Word();
      sc.SkipSpaces();
      string_view step = sc.Word();
      parser.nextNumber = Positive(start, line.number);
      parser.numberStep = Positive(step, line.number);
      sc.SkipSpaces();
      if (!sc.AtEnd()) LineError(line.number, "Invalid autonumber arguments");
      continue;
    }
    if (word == "activate" || word == "deactivate") {
      int participant = AddParticipant(seq, Trim(rest));
      int row = (int)seq.rows.size() - 1;  // the message just before
      if (word == "activate")
        parser.Activate(participant, row);
      else if (!parser.Deactivate(participant, row)) {
        LineError(line.number, "`" + std::string(Trim(rest)) + "` is not active");
      }
      continue;
    }
    if (word == "loop" || word == "alt" || word == "opt" || word == "par" || word == "critical" ||
        word == "break" || word == "rect") {
      CheckLimit(parser.openFrames.size() >= d.graph.limits.max_nesting, line.range);
      SequenceFrame frame;
      frame.depth = static_cast<int>(parser.openFrames.size());
      frame.range = line.range;
      frame.kind = std::string(word);
      if (word == "rect") {
        frame.color = ParseColor(rest);
        if (!frame.color)
          d.diagnostics.push_back({DiagramErrorCode::UnsupportedFeature, DiagramDiagnosticSeverity::Warning,
                                   line.range, "Unsupported frame color"});
      } else
        frame.label = CleanLabel(rest);
      seq.events.push_back({FrameEvent::Kind::Begin, seq.rows.size(), static_cast<int>(seq.frames.size()), {}});
      parser.openFrames.push_back({(int)seq.frames.size(), line.number});
      seq.frames.push_back(frame);
      continue;
    }
    if (word == "else" || word == "and" || word == "option") {
      const char* owner = word == "else" ? "alt" : word == "and" ? "par" : "critical";
      if (parser.openFrames.empty() || seq.frames[parser.openFrames.back().first].kind != owner) {
        LineError(line.number, "`" + std::string(word) + "` outside of " + owner);
      }
      seq.events.push_back(
          {FrameEvent::Kind::Section, seq.rows.size(), parser.openFrames.back().first, CleanLabel(rest)});
      continue;
    }
    if (line.text == "end") {
      if (parser.openFrames.empty()) {
        LineError(line.number, "`end` without a block to close");
      }
      seq.events.push_back({FrameEvent::Kind::End, seq.rows.size(), parser.openFrames.back().first, {}});
      parser.openFrames.pop_back();
      continue;
    }
    if (IsStylingLine(word) || word == "links") {
      ReadStyle(d, line.text);
      continue;
    }
    std::string error;
    if (ScanNote(line.text, seq) || ScanMessage(line.text, parser, &error)) continue;
    LineError(line.number, error.empty() ? "cannot parse `" + std::string(line.text) + "`" : error);
  }
  if (!parser.openFrames.empty()) {
    LineError(parser.openFrames.back().second,
              "`" + seq.frames[parser.openFrames.back().first].kind + "` without its `end`");
  }
  // still active at the end: up to the last row
  for (const auto& [participant, open] : parser.openActivations)
    for (int index : open)
      seq.activations[index].endRow = std::max((int)seq.rows.size() - 1, seq.activations[index].startRow);
}

// Class diagrams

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
  if (StartsWith(member, "<<") && EndsWith(member, ">>")) {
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
    if (before && next != '-' && next != '.')  // an o or a * before the line must touch it
      continue;
    sc.i += t.token.size();
    return t.marker;
  }
  return Marker::None;
}

// An optional "cardinality"
bool ScanQuoted(Scanner& sc, std::string* text) {
  sc.SkipSpaces();
  if (!sc.Eat("\"")) return true;
  size_t end = sc.s.find('"', sc.i);
  if (end == string_view::npos) return false;
  *text = std::string(sc.s.substr(sc.i, end - sc.i));
  sc.i = end + 1;
  return true;
}

// A "1" *-- "many" B : label. The markers of a hierarchy (triangle, diamonds) go to the source, an arrow to
// the target, so that the parents and the wholes are laid out first.
bool ScanRelation(string_view line, Model& d, int ns) {
  Scanner sc{line};
  string_view src = sc.Word();
  std::string cardSrc, cardDst;
  if (src.empty() || !ScanQuoted(sc, &cardSrc)) return false;
  sc.SkipSpaces();
  Relation relation;
  relation.markerSrc = ScanRelationEnd(sc, true);
  if (sc.Eat(".."))
    relation.dashed = true;
  else if (!sc.Eat("--"))
    return false;
  relation.markerDst = ScanRelationEnd(sc, false);
  if (!ScanQuoted(sc, &cardDst)) return false;
  sc.SkipSpaces();
  string_view dst = sc.Word();
  sc.SkipSpaces();
  std::string label;
  if (sc.Eat(":"))
    label = CleanLabel(sc.Rest());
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
  CheckLimit(d.graph.nodes.size() + d.graph.subgraphs.size() >= d.graph.limits.max_nodes, d.graph.current);
  Node note;
  note.range = d.graph.current;
  note.id = "note " + std::to_string(d.graph.nodes.size());
  note.label = CleanLabel(label);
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
    if (EndsWith(sc.Rest(), "}")) {
      auto member = Trim(sc.Rest().substr(0, sc.Rest().size() - 1));
      if (!member.empty()) AddMember(node, member);
      return true;
    }
    *opened = index;
  }
  sc.SkipSpaces();
  return sc.AtEnd();
}

void ParseClass(const std::vector<SourceLine>& lines, Model& d) {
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
      if (EndsWith(rest, "{")) rest = Trim(rest.substr(0, rest.size() - 1));
      string_view name = rest;
      std::string title;
      size_t bracket = rest.find('[');
      if (bracket != string_view::npos && EndsWith(rest, "]")) {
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
    if (StartsWith(line.text, "<<") && line.text.find(">>") != string_view::npos)  // <<interface>> Shape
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
    if (ScanClassNote(line.text, d, ns()) || ScanRelation(line.text, d, ns())) continue;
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
}  // namespace syntax

void Parse(Model& d) {
  using namespace syntax;
  auto lines = Lines(d.source);
  try {
    SkipUndrawnLines(lines);
    if (lines.empty())
      throw DiagramDiagnostic{
          DiagramErrorCode::EmptyDiagram, DiagramDiagnosticSeverity::Error, {}, "Empty diagram"};
    auto type = FirstWord(lines.front().text);
    d.sequence.maxParticipants = d.graph.limits.max_nodes;
    if (type == "graph" || type == "flowchart" || type == "flowchart-elk") {
      d.kind = DiagramType::Flowchart;
      ParseFlowchart(lines, d);
    } else if (type == "sequenceDiagram") {
      d.kind = DiagramType::Sequence;
      ParseSequence(lines, d);
    } else if (type == "classDiagram" || type == "classDiagram-v2") {
      d.kind = DiagramType::Class;
      ParseClass(lines, d);
    } else if (type == "stateDiagram" || type == "stateDiagram-v2") {
      d.kind = DiagramType::State;
      ParseState(lines, d);
    } else if (type == "erDiagram") {
      d.kind = DiagramType::EntityRelationship;
      ParseER(lines, d);
    } else if (type == "usecase" || type == "usecase-beta") {
      d.kind = DiagramType::UseCase;
      ParseUseCase(lines, d);
    } else if (type == "mindmap") {
      d.kind = DiagramType::MindMap;
      ParseMindMap(lines, d);
    } else if (type == "architecture" || type == "architecture-beta") {
      d.kind = DiagramType::Architecture;
      ParseArchitecture(lines, d);
    } else if (type == "gantt") {
      d.kind = DiagramType::Gantt;
      ParseGantt(lines, d);
    } else if (type == "requirementDiagram") {
      d.kind = DiagramType::Requirement;
      ParseRequirement(lines, d);
    } else if (type == "swimlane" || type == "swimlane-beta") {
      d.kind = DiagramType::Swimlane;
      ParseFlowchart(lines, d);
    } else
      throw DiagramDiagnostic{DiagramErrorCode::UnsupportedDiagram, DiagramDiagnosticSeverity::Error,
                              lines.front().range, "Unsupported diagram type"};
    const auto& limits = d.graph.limits;
    CheckLimit(d.graph.edges.size() > limits.max_edges ||
                   d.graph.nodes.size() + d.graph.subgraphs.size() > limits.max_nodes ||
                   d.sequence.rows.size() > limits.max_edges || d.sequence.frames.size() > limits.max_edges ||
                   d.sequence.activations.size() > limits.max_edges,
               d.graph.current);
    if (d.Empty())
      throw DiagramDiagnostic{DiagramErrorCode::EmptyDiagram, DiagramDiagnosticSeverity::Error, lines.front().range,
                              "Diagram has no elements"};
  } catch (const SyntaxError& e) {
    auto range = d.graph.current;
    for (const auto& line : lines) {
      if (line.number != e.number) continue;
      range = line.range;
      if (line.range == d.graph.current) break;
    }
    d.diagnostics.push_back({DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, range,
                             "Line " + std::to_string(e.number) + ": " + e.message});
  } catch (const DiagramDiagnostic& diag) {
    d.diagnostics.push_back(diag);
  }
}
}  // namespace huxerui::diagram::detail
