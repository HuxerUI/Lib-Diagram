#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

string_view StateId(Scanner& sc) {
  sc.SkipSpaces();
  const auto start = sc.i;
  while (IsWordChar(sc.Peek()) || sc.Peek() == '.' || (sc.Peek() == '-' && sc.Peek(1) != '-' && sc.Peek(1) != '>'))
    ++sc.i;
  return sc.s.substr(start, sc.i - start);
}

struct Declaration {
  string_view id;
  std::string label;
  string_view style;
  std::optional<Color> fill;
  std::string description;
  NodeShape shape = NodeShape::Rounded;
};

Declaration StateDeclaration(const SourceLine& line, string_view text, bool uml) {
  Scanner sc{Trim(text)};
  Declaration state;
  if (uml) {
    const auto name = UmlDeclaration(sc, line.number);
    state.id = name.id;
    if (name.id != name.label) state.label = UmlText(name.label);
  } else if (sc.Peek() == '"') {
    if (!ScanQuoted(sc, &state.label) || FirstWord(Trim(sc.Rest())) != "as")
      LineError(line.number, "Expected a quoted label followed by 'as' and a state ID");
    sc.SkipSpaces();
    sc.Eat("as");
  }
  if (!uml) state.id = StateId(sc);
  if (state.id.empty()) LineError(line.number, "Missing state ID");
  sc.SkipSpaces();
  if (!uml && sc.Eat(":::")) {
    state.style = sc.Word();
    if (state.style.empty()) LineError(line.number, "Missing style class");
    sc.SkipSpaces();
  }
  if (sc.Eat("<<choice>>"))
    state.shape = NodeShape::Choice;
  else if (sc.Eat("<<fork>>") || sc.Eat("<<join>>"))
    state.shape = NodeShape::Bar;
  else if (uml && sc.Eat("<<start>>"))
    state.shape = NodeShape::Initial;
  else if (uml && sc.Eat("<<end>>"))
    state.shape = NodeShape::Final;
  else if (uml && (sc.Eat("<<history>>") || sc.Eat("<<history*>>"))) {
    state.shape = NodeShape::Circle;
    state.label = sc.s.substr(0, sc.i).ends_with("*>>") ? "H*" : "H";
  }
  if (uml) state.fill = UmlColor(sc, line.number);
  if (sc.Eat(":")) {
    if (Trim(sc.Rest()).empty()) LineError(line.number, "Missing state description");
    if (uml)
      state.description = UmlText(sc.Rest());
    else
      state.label = CleanLabel(sc.Rest());
    return state;
  }
  if (!Trim(sc.Rest()).empty()) LineError(line.number, "Unexpected state declaration suffix");
  return state;
}

int AddRegion(Graph& graph, int parent) {
  const auto name = "region:" + std::to_string(graph.subgraphs.size());
  return AddSubgraph(graph, name, {}, parent, true);
}

// A transition may target a composite before its declaration. Record each
// statement's owner before resolving endpoints, including region-local [*] IDs.
std::vector<int> CollectScopes(const std::vector<SourceLine>& lines, Graph& graph, bool uml) {
  std::vector<int> owners(lines.size(), -1);
  int scope = -1;
  for (size_t i = uml ? 0 : 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    owners[i] = scope;
    const auto word = FirstWord(line.text);
    if (word == "note" && line.text.find(':') == string_view::npos) {
      while (++i < lines.size() && lines[i].text != "end note") {
      }
      if (i == lines.size()) LineError(line.number, "Unclosed state note");
    } else if (word == "state" && line.text.ends_with('{')) {
      const auto text = AfterFirstWord(line.text);
      const auto state = StateDeclaration(line, text.substr(0, text.size() - 1), uml);
      if (state.shape != NodeShape::Rounded || FindSubgraph(graph, state.id) >= 0)
        LineError(line.number, "Invalid or repeated composite state");
      if (!state.style.empty()) graph.classes[std::string(state.id)].emplace_back(state.style);
      const auto title = state.label.empty() ? std::string(state.id) : state.label;
      scope = AddSubgraph(graph, state.id, title, scope);
    } else if (line.text == "--") {
      if (scope < 0) LineError(line.number, "Concurrent regions require a composite state");
      int parent = scope;
      if (graph.subgraphs[scope].region) {
        parent = graph.subgraphs[scope].parent;
      } else {
        // The first separator reveals that the preceding siblings form a region.
        const int first = AddRegion(graph, parent);
        for (size_t j = i; j > 0 && lines[j - 1].range.begin > graph.subgraphs[parent].range.begin; --j)
          if (owners[j - 1] == parent) owners[j - 1] = first;
        for (int j = 0; j < first; ++j)
          if (graph.subgraphs[j].parent == parent) graph.subgraphs[j].parent = first;
      }
      scope = AddRegion(graph, parent);
    } else if (line.text == "}") {
      if (scope < 0) LineError(line.number, "Unexpected end of composite state");
      if (graph.subgraphs[scope].region) scope = graph.subgraphs[scope].parent;
      scope = graph.subgraphs[scope].parent;
    }
  }
  if (scope >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            graph.subgraphs[scope].range, "Unclosed composite state"};
  return owners;
}

int SimpleState(Graph& graph, string_view id, int scope, int number) {
  const int existing = FindNode(graph, id);
  if (existing >= 0) {
    if (graph.nodes[existing].subgraph != scope)
      LineError(number, "Transitions cannot cross the boundary of a composite state");
    return existing;
  }
  const int index = AddNode(graph, id, scope);
  graph.nodes[index].shape = NodeShape::Rounded;
  return index;
}

void Endpoint(Scanner& sc, Graph& graph, int scope, int number, bool start, int& node, int& group) {
  sc.SkipSpaces();
  if (sc.Eat("[*]")) {
    // Initial and final symbols are shared within one composite, never between siblings.
    const auto id = std::string(start ? "initial:" : "final:") + std::to_string(scope);
    node = AddNode(graph, id, scope);
    graph.nodes[node].shape = start ? NodeShape::Initial : NodeShape::Final;
    graph.nodes[node].label = "[*]";
    return;
  }
  const bool uml = graph.limits.language == DiagramLanguage::PlantUml;
  const auto id = uml ? UmlToken(sc, number) : StateId(sc);
  if (id.empty()) LineError(number, "Missing transition endpoint");
  group = FindSubgraph(graph, id);
  if (group < 0)
    node = SimpleState(graph, id, scope, number);
  else if (graph.subgraphs[group].parent != scope)
    LineError(number, "Composite state belongs to another scope");
  if (!uml && sc.Eat(":::")) {
    const auto style = sc.Word();
    if (style.empty()) LineError(number, "Missing style class");
    graph.classes[std::string(id)].emplace_back(style);
  }
}

void Transition(Graph& graph, const SourceLine& line, int scope, bool uml) {
  Scanner sc{line.text};
  Edge edge;
  edge.range = line.range;
  const bool reverse = uml && line.text.substr(0, line.text.find(':')).find("<-") != string_view::npos;
  Endpoint(sc, graph, scope, line.number, !reverse, edge.src, edge.srcBox);
  sc.SkipSpaces();
  if (uml) {
    if (reverse) sc.Eat("<");
    if (!sc.Eat("-")) LineError(line.number, "Expected a state transition");
    edge.direction = UmlDirection(sc, '-');
    if (edge.direction == Direction::Auto) sc.Eat("-");
    if (!reverse && !sc.Eat(">")) LineError(line.number, "Missing transition arrow");
  } else if (!sc.Eat("-->")) {
    LineError(line.number, "Expected a state transition");
  }
  Endpoint(sc, graph, scope, line.number, reverse, edge.dst, edge.dstBox);
  if (reverse) {
    std::swap(edge.src, edge.dst);
    std::swap(edge.srcBox, edge.dstBox);
  }
  sc.SkipSpaces();
  if (sc.Eat(":")) {
    edge.label = uml ? UmlText(sc.Rest()) : CleanLabel(sc.Rest());
    if (edge.label.empty()) LineError(line.number, "Missing transition label");
  } else if (!sc.AtEnd()) {
    LineError(line.number, "Expected ':' before the transition label");
  }
  CheckLimit(graph.edges.size() >= graph.limits.max_edges, line.range);
  graph.edges.push_back(std::move(edge));
}

void Note(const std::vector<SourceLine>& lines, size_t& index, Graph& graph, int scope) {
  const auto& line = lines[index];
  Scanner sc{AfterFirstWord(line.text)};
  const auto side = sc.Word();
  sc.SkipSpaces();
  if ((side != "left" && side != "right") || sc.Word() != "of")
    LineError(line.number, "Expected 'note left of' or 'note right of'");
  const bool uml = graph.limits.language == DiagramLanguage::PlantUml;
  const auto id = uml ? UmlToken(sc, line.number) : StateId(sc);
  if (id.empty() || FindSubgraph(graph, id) >= 0)
    LineError(line.number, "Expected a simple state for the note");
  if (uml) {
    const int target = SimpleState(graph, id, scope, line.number);
    UmlNote(lines, index, sc, side == "left", graph.nodes[target]);
    return;
  }
  StateNote note{{}, side == "left", line.range};
  sc.SkipSpaces();
  if (sc.Eat(":")) {
    note.text = CleanLabel(sc.Rest());
  } else {
    if (!sc.AtEnd()) LineError(line.number, "Unexpected text after note target");
    while (++index < lines.size() && lines[index].text != "end note") {
      if (!note.text.empty()) note.text += '\n';
      note.text += CleanLabel(lines[index].text);
    }
    if (index == lines.size()) LineError(line.number, "Unclosed state note");
    note.range.end = lines[index].range.end;
  }
  if (note.text.empty()) LineError(line.number, "Empty state note");
  const int node = SimpleState(graph, id, scope, line.number);
  graph.nodes[node].notes.push_back(std::move(note));
}

} // namespace

void ParseState(const std::vector<SourceLine>& lines, Model& model) {
  auto& graph = model.graph;
  graph.current = lines.front().range;
  const bool uml = model.language == DiagramLanguage::PlantUml;
  if (!uml && !AfterFirstWord(lines.front().text).empty())
    LineError(lines.front().number, "Unexpected state diagram header suffix");
  const auto owners = CollectScopes(lines, graph, uml);
  size_t notes = 0;
  for (size_t i = uml ? 0 : 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto word = FirstWord(line.text);
    const int scope = owners[i];
    if (line.text == "}" || line.text == "--" || (word == "state" && line.text.ends_with('{'))) continue;
    const auto statement = uml ? line.text.substr(0, line.text.find(':')) : line.text;
    if (!uml && word == "direction") {
      SetDirection(graph, scope, line);
    } else if (word == "note") {
      Note(lines, i, graph, scope);
      ++notes;
    } else if (!uml && IsStylingLine(word)) {
      ReadStyle(model, line.text);
    } else if (word != "state" &&
               (statement.find("-->") != string_view::npos || line.text.starts_with("[*]") ||
                (uml && (statement.find("->") != string_view::npos || statement.find("<-") != string_view::npos)))) {
      Transition(graph, line, scope, uml);
    } else {
      auto text = word == "state" ? AfterFirstWord(line.text) : line.text;
      const auto state = StateDeclaration(line, text, uml);
      if (uml && word != "state" && state.description.empty()) LineError(line.number, "Expected a state or transition");
      if (!state.style.empty()) graph.classes[std::string(state.id)].emplace_back(state.style);
      const int box = FindSubgraph(graph, state.id);
      if (box >= 0) {
        auto& group = graph.subgraphs[box];
        if (group.parent != scope || state.shape != NodeShape::Rounded)
          LineError(line.number, "Invalid composite state declaration");
        if (!state.label.empty()) group.title = state.label;
        if (!state.description.empty()) group.title += "\n" + state.description;
      } else {
        auto& node = graph.nodes[SimpleState(graph, state.id, scope, line.number)];
        if (!uml || word == "state") {
          node.range = line.range;
          node.shape = state.shape;
          if (state.fill) graph.styles[node.id].fill = state.fill;
          if (!state.label.empty()) node.label = state.label;
        }
        if (!state.description.empty()) node.label += "\n" + state.description;
      }
    }
    CheckLimit(graph.nodes.size() + graph.subgraphs.size() + notes > graph.limits.max_nodes, line.range);
  }
  if (uml) {
    for (auto& node : graph.nodes) {
      const auto split = node.label.find('\n');
      if (node.shape == NodeShape::Rounded && split != std::string::npos)
        node.compartments = {{{node.label.substr(0, split)}}, {{node.label.substr(split + 1)}}};
    }
  }
  std::vector<bool> occupied(graph.subgraphs.size());
  for (const auto& node : graph.nodes)
    if (node.subgraph >= 0) occupied[node.subgraph] = true;
  for (const auto& group : graph.subgraphs)
    if (group.parent >= 0) occupied[group.parent] = true;
  for (size_t i = 0; i < graph.subgraphs.size(); ++i) {
    const auto& group = graph.subgraphs[i];
    if (group.region && !occupied[i])
      throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, group.range,
                              "Empty concurrent region"};
  }
}

} // namespace huxerui::diagram::detail::syntax
