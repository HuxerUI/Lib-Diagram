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

}  // namespace

void ParseMindMap(const std::vector<SourceLine>& lines, Model& model) {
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
