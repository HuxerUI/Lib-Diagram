#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

// SourceLine stores trimmed text. Count columns in the untouched source so
// that tabs, CRLF and multibyte labels never change the reported byte offsets.
size_t Indentation(const std::string& source, size_t begin) {
  size_t start = begin;
  while (start && (source[start - 1] == ' ' || source[start - 1] == '\t')) --start;
  size_t column = 0;
  for (; start < begin; ++start)
    column += source[start] == '\t' ? 4 - column % 4 : 1;
  return column;
}

int Topic(Graph& graph, const SourceLine& line) {
  Scanner sc{line.text};
  auto id = sc.Word();
  auto shape = NodeShape::Plain;
  string_view end;
  if (sc.Eat("((")) {
    shape = NodeShape::Circle;
    end = "))";
  } else if (sc.Eat("(")) {
    shape = NodeShape::Rounded;
    end = ")";
  } else if (sc.Eat("[")) {
    shape = NodeShape::Rect;
    end = "]";
  } else {
    id = {};
    sc.i = 0;
  }
  auto text = sc.Rest();
  if (!text.ends_with(end)) LineError(line.number, "Unclosed mind map shape");
  text.remove_suffix(end.size());
  auto label = CleanLabel(text);
  if (label.empty()) LineError(line.number, "Empty mind map topic");
  if (!id.empty() && FindNode(graph, id) >= 0) LineError(line.number, "Repeated topic ID");
  const auto key = id.empty() ? "topic:" + std::to_string(graph.nodes.size()) : std::string(id);
  const int index = AddNode(graph, key, -1);
  graph.nodes[index].shape = shape;
  graph.nodes[index].label = std::move(label);
  return index;
}

void UmlTopics(const std::vector<SourceLine>& lines, Graph& graph) {
  std::vector<int> path;
  Direction side = Direction::Right;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    if (line.text == "left side" || line.text == "right side") {
      if (path.empty()) LineError(line.number, "Expected a root before switching sides");
      path.resize(1);
      side = line.text == "left side" ? Direction::Left : Direction::Right;
      continue;
    }
    Scanner sc{line.text};
    const char mark = sc.Peek();
    if (mark != '*' && mark != '+' && mark != '-' && mark != '#')
      LineError(line.number, "Missing mind map level marker");
    while (sc.Peek() == mark) ++sc.i;
    const auto depth = sc.i - 1;
    if (depth > path.size() || (!depth && !path.empty())) LineError(line.number, "Invalid mind map hierarchy");
    CheckLimit(depth > graph.limits.max_nesting, line.range);
    path.resize(depth);
    std::optional<Color> color;
    if (sc.Eat("[#")) {
      --sc.i;
      color = UmlColor(sc, line.number);
      if (!sc.Eat("]")) LineError(line.number, "Unclosed topic color");
    }
    const bool plain = sc.Eat("_");
    const bool block = sc.Eat(":");
    auto text = Trim(sc.Rest());
    std::string label;
    if (block) {
      while (!text.ends_with(';')) {
        label += UmlText(text);
        label += '\n';
        if (++i == lines.size()) LineError(line.number, "Unclosed mind map topic");
        text = lines[i].text;
      }
      text.remove_suffix(1);
      graph.current.end = lines[i].range.end;
    }
    label += UmlText(text);
    if (Trim(label).empty()) LineError(line.number, "Empty mind map topic");
    const int node = AddNode(graph, "topic:" + std::to_string(graph.nodes.size()), -1);
    auto& item = graph.nodes[node];
    item.label = std::move(label);
    item.shape = plain ? NodeShape::Plain : NodeShape::Rounded;
    if (color) graph.styles[item.id].fill = color;
    if (!path.empty()) {
      CheckLimit(graph.edges.size() >= graph.limits.max_edges, line.range);
      Edge edge;
      edge.src = path.back();
      edge.dst = node;
      edge.range = graph.current;
      edge.end = EdgeEnd::None;
      edge.direction = mark == '+' ? Direction::Right : mark == '-' ? Direction::Left : side;
      graph.edges.push_back(std::move(edge));
    }
    path.push_back(node);
  }
}

}  // namespace

void ParseMindMap(const std::vector<SourceLine>& lines, Model& model) {
  if (model.language == DiagramLanguage::PlantUml) {
    UmlTopics(lines, model.graph);
    return;
  }
  if (!AfterFirstWord(lines.front().text).empty()) LineError(lines.front().number, "Invalid mind map header");
  auto& graph = model.graph;
  struct Level {
    size_t indent;
    int node;
  };
  std::vector<Level> ancestors;
  for (size_t i = 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    graph.current = line.range;
    const auto indent = Indentation(model.source, line.range.begin);
    while (!ancestors.empty() && ancestors.back().indent >= indent) ancestors.pop_back();
    if (ancestors.empty() && i > 1) LineError(line.number, "A mind map requires a single root");
    CheckLimit(ancestors.size() > graph.limits.max_nesting, line.range);
    const int node = Topic(graph, line);
    if (!ancestors.empty()) {
      CheckLimit(graph.edges.size() >= graph.limits.max_edges, line.range);
      Edge edge;
      edge.src = ancestors.back().node;
      edge.dst = node;
      edge.end = EdgeEnd::None;
      edge.range = line.range;
      graph.edges.push_back(std::move(edge));
    }
    ancestors.push_back({indent, node});
  }
}
}  // namespace huxerui::diagram::detail::syntax
