#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

// A pending exit carries its branch label until the next activity is known.
// Terminal branches have no exit and therefore cannot reconnect at a merge.
struct Exit {
  int node;
  std::string label;
};

enum class Block { If, While, Repeat, Fork };

struct Frame {
  Block kind;
  int entry;
  DiagramSourceRange range;
  std::vector<Exit> exits;
  bool alternative = false;
};

std::string Condition(Scanner& sc, int number) {
  sc.SkipSpaces();
  if (!sc.Eat("(")) LineError(number, "Expected a parenthesized condition or branch label");
  const auto begin = sc.i;
  size_t nesting = 1;
  while (!sc.AtEnd()) {
    const auto ch = sc.s[sc.i++];
    if (ch == '(') ++nesting;
    if (ch == ')' && --nesting == 0) {
      auto text = UmlText(sc.s.substr(begin, sc.i - begin - 1));
      if (text.empty()) LineError(number, "Empty condition or branch label");
      sc.SkipSpaces();
      return text;
    }
  }
  LineError(number, "Unclosed activity condition");
}

std::string BranchLabel(Scanner& sc, int number) {
  sc.SkipSpaces();
  if (sc.Peek() != '(') return {};
  return Condition(sc, number);
}

class Activities {
public:
  explicit Activities(Graph& graph) : graph_(graph) {}

  void Read(const std::vector<SourceLine>& lines) {
    for (size_t i = 0; i < lines.size(); ++i) {
      const auto& line = lines[i];
      graph_.current = line.range;
      const int number = line.number;
      Scanner sc{line.text};
      if (sc.Eat("|")) {
        if (!sc.Rest().ends_with('|')) LineError(number, "Unclosed activity lane");
        const auto title = UmlText(sc.Rest().substr(0, sc.Rest().size() - 1));
        if (title.empty()) LineError(number, "Missing activity lane name");
        const bool first = graph_.subgraphs.empty();
        lane_ = AddSubgraph(graph_, "lane:" + title, title);
        // A start symbol before the first lane belongs to that lane.
        if (first)
          for (auto& node : graph_.nodes) node.subgraph = lane_;
        continue;
      }
      const auto color = UmlColor(sc, number);
      if (sc.Eat(":")) {
        std::string action;
        auto text = sc.Rest();
        while (!text.ends_with(';')) {
          action += UmlText(text);
          action += '\n';
          if (++i == lines.size()) LineError(number, "Expected ';' after activity");
          text = lines[i].text;
        }
        action += UmlText(text.substr(0, text.size() - 1));
        if (Trim(action).empty()) LineError(number, "Empty activity");
        graph_.current.end = lines[i].range.end;
        const int id = Append(NodeShape::Rounded, std::move(action));
        if (color) graph_.styles[graph_.nodes[id].id].fill = color;
        continue;
      }
      if (color) LineError(number, "Expected an activity after color");
      const auto word = sc.Word();
      sc.SkipSpaces();
      if (word == "start") {
        if (!graph_.nodes.empty()) LineError(number, "Unexpected activity start");
        Append(NodeShape::Initial, "start");
      } else if (word == "end" && (sc.Eat("fork") || sc.Eat("merge"))) {
        Join(number);
      } else if (word == "stop" || word == "end") {
        Append(NodeShape::Final, std::string(word));
        pending_.clear();
      } else if (word == "if" || word == "while") {
        const bool branch = word == "if";
        const auto id = Append(NodeShape::Diamond, Condition(sc, number));
        Open(branch ? Block::If : Block::While, id);
        if (branch) {
          if (!sc.Eat("then")) LineError(number, "Expected then after condition");
        } else if (!sc.Eat("is")) {
          sc.Eat("equals");
        }
        pending_.front().label = BranchLabel(sc, number);
      } else if (word == "else" || word == "elseif") {
        auto& frame = Top(Block::If, number);
        if (frame.alternative) LineError(number, "Duplicate else branch");
        SaveExits(frame);
        if (word == "elseif") {
          pending_ = {{frame.entry, {}}};
          frame.entry = Append(NodeShape::Diamond, Condition(sc, number));
          if (!sc.Eat("then")) LineError(number, "Expected then after condition");
          pending_.front().label = BranchLabel(sc, number);
        } else {
          frame.alternative = true;
          pending_ = {{frame.entry, BranchLabel(sc, number)}};
        }
      } else if (word == "endif") {
        auto& frame = Top(Block::If, number);
        if (!frame.alternative) frame.exits.push_back({frame.entry, {}});
        SaveExits(frame);
        pending_ = std::move(frame.exits);
        stack_.pop_back();
        if (pending_.size() > 1) Append(NodeShape::Choice, "merge");
      } else if (word == "endwhile") {
        const int id = Top(Block::While, number).entry;
        Connect(id);
        stack_.pop_back();
        pending_ = {{id, BranchLabel(sc, number)}};
      } else if (word == "repeat") {
        if (sc.Eat("while")) {
          const int entry = Top(Block::Repeat, number).entry;
          stack_.pop_back();
          const int test = Append(NodeShape::Diamond, Condition(sc, number));
          if (!sc.Eat("is")) sc.Eat("equals");
          pending_.front().label = BranchLabel(sc, number);
          Connect(entry);
          sc.Eat("not");
          pending_ = {{test, BranchLabel(sc, number)}};
        } else {
          Open(Block::Repeat, Append(NodeShape::Choice, "repeat"));
        }
      } else if (word == "fork") {
        if (sc.Eat("again")) {
          auto& frame = Top(Block::Fork, number);
          SaveExits(frame);
          frame.alternative = true;
          pending_ = {{frame.entry, {}}};
        } else {
          Open(Block::Fork, Append(NodeShape::Bar, "fork"));
        }
      } else if (word == "endfork") {
        Join(number);
      } else {
        LineError(number, "Expected an action or activity control statement");
      }
      if (!Trim(sc.Rest()).empty()) LineError(number, "Unexpected activity suffix");
    }
    if (!stack_.empty())
      throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                              stack_.back().range, "Unclosed activity block"};
    if (graph_.nodes.empty()) LineError(lines.front().number, "Missing activities");
  }

private:
  void Open(Block kind, int id) {
    CheckLimit(stack_.size() >= graph_.limits.max_nesting, graph_.current);
    stack_.push_back({kind, id, graph_.current, {}, false});
  }

  Frame& Top(Block kind, int number) {
    if (stack_.empty() || stack_.back().kind != kind) LineError(number, "Mismatched activity block");
    return stack_.back();
  }

  void SaveExits(Frame& frame) {
    for (auto& exit : pending_) frame.exits.push_back(std::move(exit));
    pending_.clear();
  }

  void Join(int number) {
    auto& frame = Top(Block::Fork, number);
    if (!frame.alternative) LineError(number, "Expected fork again before join");
    SaveExits(frame);
    pending_ = std::move(frame.exits);
    stack_.pop_back();
    if (!pending_.empty()) Append(NodeShape::Bar, "join");
  }

  void Connect(int target) {
    for (auto& exit : pending_) {
      CheckLimit(graph_.edges.size() >= graph_.limits.max_edges, graph_.current);
      Edge edge;
      edge.src = exit.node;
      edge.dst = target;
      edge.range = graph_.current;
      edge.label = std::move(exit.label);
      graph_.edges.push_back(std::move(edge));
    }
  }

  int Append(NodeShape shape, std::string label) {
    const int id = AddNode(graph_, "activity:" + std::to_string(graph_.nodes.size()), lane_);
    graph_.nodes[id].shape = shape;
    graph_.nodes[id].label = std::move(label);
    Connect(id);
    pending_ = {{id, {}}};
    return id;
  }

  Graph& graph_;
  int lane_ = -1;
  std::vector<Exit> pending_;
  std::vector<Frame> stack_;
};

}  // namespace

void ParseActivity(const std::vector<SourceLine>& lines, Model& model) {
  Activities(model.graph).Read(lines);
}

}  // namespace huxerui::diagram::detail::syntax
