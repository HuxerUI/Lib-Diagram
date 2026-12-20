#include "syntax.h"

#include <algorithm>
#include <charconv>
#include <chrono>

namespace huxerui::diagram::detail::syntax {
namespace {

using namespace std::chrono;

int Number(string_view token, int line) {
  if (token.empty() || token.front() == '-') LineError(line, "Expected a nonnegative integer");
  int n{};
  const auto end = token.data() + token.size();
  const auto result = std::from_chars(token.data(), end, n);
  if (result.ec != std::errc{} || result.ptr != end) LineError(line, "Expected a nonnegative integer");
  return n;
}

int Day(string_view text, int line) {
  if (text.size() != 10 || text[4] != '-' || text[7] != '-')
    LineError(line, "Expected a date in YYYY-MM-DD format");
  const int y = Number(text.substr(0, 4), line);
  const int m = Number(text.substr(5, 2), line);
  const int d = Number(text.substr(8), line);
  const year_month_day date = year{y} / m / d;
  if (!y || !date.ok()) LineError(line, "Invalid calendar date");
  return static_cast<int>(sys_days{date}.time_since_epoch().count());
}

struct Timing {
  struct Dependency {
    std::string id;
    bool atStart, implicit;
    DiagramSourceRange range;
    int line;
  };
  int line;
  int duration = -1;
  std::vector<Dependency> after;
};

void ReadTask(const SourceLine& line, Schedule& schedule, std::vector<Timing>& timing, size_t& links,
              const DiagramParseOptions& limits) {
  CheckLimit(schedule.tasks.size() + schedule.sections.size() >= limits.max_nodes, line.range);
  const auto colon = line.text.find(':');
  if (colon == string_view::npos) LineError(line.number, "Expected a task followed by ':' and its schedule");
  auto& task = schedule.tasks.emplace_back();
  task.range = line.range;
  task.section = static_cast<int>(schedule.sections.size()) - 1;
  task.label = CleanLabel(line.text.substr(0, colon));
  if (task.label.empty()) LineError(line.number, "Missing task name");
  std::vector<string_view> fields;
  auto rest = line.text.substr(colon + 1);
  for (;;) {
    const auto comma = rest.find(',');
    const auto part = Trim(rest.substr(0, comma));
    if (part.empty()) LineError(line.number, "Missing task field");
    if (fields.empty() && part == "done")
      task.done = true;
    else if (fields.empty() && part == "active")
      task.active = true;
    else if (fields.empty() && part == "crit")
      task.critical = true;
    else if (fields.empty() && part == "milestone")
      task.milestone = true;
    else
      fields.push_back(part);
    if (comma == string_view::npos) break;
    rest.remove_prefix(comma + 1);
  }
  if (fields.empty() || fields.size() > 3 || (task.active && task.done))
    LineError(line.number, "Invalid task metadata");
  task.id = fields.size() == 3 ? std::string(fields.front()) : "task" + std::to_string(schedule.tasks.size());
  if (task.id.find_first_of(" \t") != std::string::npos) LineError(line.number, "Invalid task ID");

  auto& spec = timing.emplace_back();
  spec.line = line.number;
  auto depends = [&](string_view id, bool implicit) {
    CheckLimit(links >= limits.max_edges, line.range);
    ++links;
    auto range = line.range;
    if (!implicit) {
      range.begin += id.data() - line.text.data();
      range.end = range.begin + id.size();
    }
    spec.after.push_back({std::string(id), false, implicit, range, line.number});
  };
  if (fields.size() == 1) {
    if (schedule.tasks.size() < 2) LineError(line.number, "The first task needs a start date");
    depends(schedule.tasks[schedule.tasks.size() - 2].id, true);
  } else {
    const auto start = fields[fields.size() - 2];
    if (FirstWord(start) == "after") {
      for (auto tail = AfterFirstWord(start); !tail.empty(); tail = AfterFirstWord(tail))
        depends(FirstWord(tail), false);
      if (spec.after.empty()) LineError(line.number, "Missing task dependency");
    } else {
      task.start = Day(start, line.number);
    }
  }
  auto finish = fields.back();
  if (finish.ends_with('d') || finish.ends_with('w')) {
    const int unit = finish.back() == 'd' ? 1 : 7;
    finish.remove_suffix(1);
    const auto count = Number(finish, line.number);
    if (count > 3660000 / unit) LineError(line.number, "Task duration out of range");
    spec.duration = count * unit;
  } else {
    task.finish = Day(finish, line.number);
  }
}

// Resolve in dependency order while preserving source order for display.
// All dates are whole civil days. Time zones and daylight saving never enter the calculation.
void Resolve(Schedule& schedule, const std::vector<Timing>& timing, Graph& graph) {
  auto& tasks = schedule.tasks;
  std::map<string_view, size_t> ids;
  std::vector<std::vector<size_t>> followers(tasks.size());
  std::vector<size_t> pending(tasks.size()), ready;
  for (size_t i = 0; i < tasks.size(); ++i) {
    graph.current = tasks[i].range;
    if (!ids.emplace(tasks[i].id, i).second) LineError(timing[i].line, "Duplicate task ID");
  }
  for (size_t i = 0; i < tasks.size(); ++i) {
    graph.current = tasks[i].range;
    pending[i] = timing[i].after.size();
    if (!pending[i])
      ready.push_back(i);
    else
      tasks[i].start = Day("0001-01-01", timing[i].line);
    // Keep one entry per reference, including the non-controlling parents of a join.
    for (const auto& [id, atStart, implicit, range, line] : timing[i].after) {
      const auto parent = ids.find(id);
      if (parent == ids.end()) LineError(line, "Unknown dependency '" + id + "'");
      followers[parent->second].push_back(schedule.dependencies.size());
      schedule.dependencies.push_back({parent->second, i, atStart, implicit, range});
    }
  }
  const auto lastDay = Day("9999-12-31", 0);
  for (size_t j = 0; j < ready.size(); ++j) {
    const auto i = ready[j];
    auto& task = tasks[i];
    graph.current = task.range;
    if (timing[i].duration >= 0) task.finish = task.start + timing[i].duration;
    if (task.finish > lastDay || task.finish < task.start || (task.finish == task.start && !task.milestone))
      LineError(timing[i].line, "Invalid task interval");
    for (const auto index : followers[i]) {
      const auto& link = schedule.dependencies[index];
      auto& start = tasks[link.to].start;
      start = std::max(start, link.at_start ? task.start : task.finish);
      if (--pending[link.to] == 0) ready.push_back(link.to);
    }
  }
  for (size_t i = 0; i < tasks.size(); ++i) {
    if (!pending[i]) continue;
    graph.current = tasks[i].range;
    LineError(timing[i].line, "Circular task dependencies");
  }
}

std::string TaskName(Scanner& sc, int number) {
  sc.SkipSpaces();
  if (!sc.Eat("[")) LineError(number, "Expected a bracketed task name");
  const auto end = sc.s.find(']', sc.i);
  if (end == string_view::npos) LineError(number, "Unclosed task name");
  auto name = UmlText(sc.s.substr(sc.i, end - sc.i));
  if (name.empty()) LineError(number, "Empty task name");
  sc.i = end + 1;
  sc.SkipSpaces();
  return name;
}

bool Take(Scanner& sc, string_view token) {
  sc.SkipSpaces();
  if (FirstWord(sc.Rest()) != token) return false;
  sc.i += token.size();
  sc.SkipSpaces();
  return true;
}

// Keep offsets separate from calendar dates until the project origin is known.
struct DateSpec {
  int day;
  bool relative;
};

DateSpec UmlDate(Scanner& sc, int number) {
  Take(sc, "the");
  const auto token = FirstWord(sc.Rest());
  sc.i += token.size();
  sc.SkipSpaces();
  if (token.starts_with("D+")) {
    const int days = Number(token.substr(2), number);
    if (days > 3660000) LineError(number, "Day offset out of range");
    return {days, true};
  }
  std::string date(token);
  if (date.size() == 10 && date[4] == '/' && date[7] == '/') date[4] = date[7] = '-';
  return {Day(date, number), false};
}

struct Constraints {
  std::optional<DateSpec> start, end;
};

class UmlSchedule {
public:
  explicit UmlSchedule(Model& model) : graph_(model.graph), schedule_(model.schedule) {}

  void Read(const std::vector<SourceLine>& lines) {
    for (const auto& line : lines) {
      graph_.current = line.range;
      Scanner sc{line.text};
      if (Take(sc, "Project") || Take(sc, "project")) {
        if (origin_ || (!Take(sc, "starts") && !Take(sc, "start"))) LineError(line.number, "Invalid project start");
        Take(sc, "on");
        const auto value = UmlDate(sc, line.number);
        if (value.relative || !sc.AtEnd()) LineError(line.number, "Expected a project start date");
        origin_ = value.day;
      } else if (sc.Eat("--")) {
        if (!sc.Rest().ends_with("--")) LineError(line.number, "Unclosed Gantt section");
        auto name = UmlText(sc.Rest().substr(0, sc.Rest().size() - 2));
        if (name.empty()) LineError(line.number, "Empty Gantt section");
        CheckCapacity();
        schedule_.sections.push_back({std::move(name), line.range});
      } else {
        bool chained = Take(sc, "then");
        do {
          Task(sc, line, chained);
          chained = Take(sc, "then");
        } while (chained);
        if (!sc.AtEnd()) LineError(line.number, "Unexpected text after task");
      }
    }
    Finish();
  }

private:
  void CheckCapacity() const {
    CheckLimit(schedule_.tasks.size() + schedule_.sections.size() >= graph_.limits.max_nodes, graph_.current);
  }

  void Depend(Timing& timing, std::string name, bool atStart, int number, DiagramSourceRange range) {
    CheckLimit(links_ >= graph_.limits.max_edges, graph_.current);
    ++links_;
    timing.line = number;
    timing.after.push_back({std::move(name), atStart, false, range, number});
  }

  void Task(Scanner& sc, const SourceLine& line, bool chained) {
    const int number = line.number;
    auto range = [&](size_t start) {
      const auto text = Trim(line.text.substr(start, sc.i - start));
      const auto offset = line.range.begin + (text.data() - line.text.data());
      return DiagramSourceRange{offset, offset + text.size()};
    };
    const size_t begin = sc.i;
    auto label = TaskName(sc, number);
    const bool aliased = Take(sc, "as");
    const auto id = aliased ? TaskName(sc, number) : label;
    auto [it, inserted] = ids_.emplace(id, schedule_.tasks.size());
    const auto index = it->second;
    if (inserted) {
      CheckCapacity();
      auto& item = schedule_.tasks.emplace_back();
      item.id = id;
      item.label = std::move(label);
      item.section = static_cast<int>(schedule_.sections.size()) - 1;
      timing_.emplace_back().line = number;
      constraints_.emplace_back();
    } else if (aliased || chained) {
      LineError(number, "Duplicate task ID");
    }
    auto& task = schedule_.tasks[index];
    auto& timing = timing_[index];
    auto& dates = constraints_[index];
    if (chained) {
      if (!index) LineError(number, "Missing predecessor before then");
      Depend(timing, schedule_.tasks[index - 1].id, false, number, range(begin));
    }
    do {
      if (Take(sc, "lasts") || Take(sc, "requires")) {
        if (timing.duration >= 0 || task.milestone) LineError(number, "Repeated or invalid task duration");
        const auto count = Number(sc.Word(), number);
        const bool weeks = Take(sc, "week") || Take(sc, "weeks");
        if (!weeks && !Take(sc, "day") && !Take(sc, "days")) LineError(number, "Expected days or weeks");
        const int unit = weeks ? 7 : 1;
        if (!count || count > 3660000 / unit) LineError(number, "Task duration out of range");
        timing.duration = count * unit;
      } else if (Take(sc, "ends")) {
        if (dates.end || task.milestone) LineError(number, "Repeated or invalid task end");
        if (!Take(sc, "at")) Take(sc, "on");
        dates.end = UmlDate(sc, number);
      } else if (Take(sc, "is")) {
        const auto percent = Number(sc.Word(), number);
        if (percent > 100 || task.progress >= 0 || !sc.Eat("%") || !Take(sc, "completed"))
          LineError(number, "Expected a completion percentage from 0 to 100");
        task.progress = percent;
        task.done = percent == 100;
        task.active = percent > 0 && !task.done;
      } else {
        const bool milestone = Take(sc, "happens");
        if (!milestone && !Take(sc, "starts")) LineError(number, "Expected a task constraint");
        if (milestone) {
          if (timing.duration >= 0 || dates.end) LineError(number, "A milestone cannot have a duration");
          task.milestone = true;
        }
        if (!Take(sc, "at") && !Take(sc, "on")) Take(sc, "after");
        if (dates.start) LineError(number, "Conflicting start dates");
        if (sc.Peek() == '[') {
          const auto reference = sc.i;
          auto parent = TaskName(sc, number);
          bool atStart = false;
          if (sc.Eat("'s")) {
            atStart = Take(sc, "start");
            if (!atStart && !Take(sc, "end")) LineError(number, "Expected a task start or end");
          }
          Depend(timing, std::move(parent), atStart, number, range(reference));
        } else {
          if (!timing.after.empty()) LineError(number, "Conflicting task start constraints");
          dates.start = UmlDate(sc, number);
        }
      }
    } while (Take(sc, "and"));
    if (inserted) task.range = range(begin);
  }

  void Finish() {
    if (!origin_) {
      for (const auto& dates : constraints_) {
        if (dates.start && !dates.start->relative) {
          origin_ = dates.start->day;
          break;
        }
      }
    }
    if (!origin_) {
      for (size_t i = 0; i < constraints_.size(); ++i) {
        const auto& end = constraints_[i].end;
        if (end && !end->relative) {
          origin_ = end->day + 1 - std::max(1, timing_[i].duration);
          break;
        }
      }
    }
    schedule_.relative = !origin_;
    const int base = origin_.value_or(0);
    const auto day = [base](DateSpec date) { return date.day + (date.relative ? base : 0); };
    for (size_t i = 0; i < timing_.size(); ++i) {
      auto& task = schedule_.tasks[i];
      auto& timing = timing_[i];
      const auto& dates = constraints_[i];
      graph_.current = task.range;
      task.start = dates.start ? day(*dates.start) : base;
      if (task.milestone) {
        timing.duration = 0;
      } else if (dates.end) {
        // PlantUML includes the last day. The renderer uses half-open intervals.
        task.finish = day(*dates.end) + 1;
        if (!dates.start && timing.after.empty() && timing.duration > 0)
          task.start = task.finish - timing.duration;
      } else if (timing.duration < 0) {
        timing.duration = 1;
      }
    }
    Resolve(schedule_, timing_, graph_);
    for (size_t i = 0; i < timing_.size(); ++i) {
      const auto& task = schedule_.tasks[i];
      const auto& dates = constraints_[i];
      if (task.start < (schedule_.relative ? 0 : Day("0001-01-01", 0)) ||
          (dates.end && task.finish != day(*dates.end) + 1))
        LineError(timing_[i].line, "Inconsistent task dates or duration");
    }
  }

  Graph& graph_;
  Schedule& schedule_;
  std::map<std::string, size_t> ids_;
  std::vector<Timing> timing_;
  std::vector<Constraints> constraints_;
  std::optional<int> origin_;
  size_t links_ = 0;
};

}  // namespace

void ParseGantt(const std::vector<SourceLine>& lines, Model& model) {
  if (model.language == DiagramLanguage::PlantUml) {
    UmlSchedule(model).Read(lines);
    return;
  }
  if (!AfterFirstWord(lines.front().text).empty()) LineError(lines.front().number, "Invalid Gantt header");
  auto& schedule = model.schedule;
  const auto& limits = model.graph.limits;
  std::vector<Timing> timing;
  size_t links = 0;
  for (size_t i = 1; i < lines.size(); ++i) {
    const auto& line = lines[i];
    model.graph.current = line.range;
    const auto word = FirstWord(line.text);
    const auto value = AfterFirstWord(line.text);
    if (word == "title") {
      schedule.title = CleanLabel(value);
    } else if (word == "dateFormat") {
      if (value != "YYYY-MM-DD") LineError(line.number, "Only YYYY-MM-DD dates are supported");
    } else if (word == "axisFormat") {
      if (value != "%Y-%m-%d" && value != "%m/%d" && value != "%d/%m" && value != "%m-%d")
        LineError(line.number, "Unsupported time axis format");
      schedule.axis = value;
    } else if (word == "todayMarker") {
      if (value != "off") LineError(line.number, "Only 'todayMarker off' is supported");
    } else if (word == "section") {
      if (value.empty()) LineError(line.number, "Missing section name");
      CheckLimit(schedule.tasks.size() + schedule.sections.size() >= limits.max_nodes, line.range);
      schedule.sections.push_back({CleanLabel(value), line.range});
    } else {
      ReadTask(line, schedule, timing, links, limits);
    }
  }
  Resolve(schedule, timing, model.graph);
}
}  // namespace huxerui::diagram::detail::syntax
