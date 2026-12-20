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
  int line;
  int duration = -1;
  std::vector<std::string> after;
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
  auto depends = [&](string_view id) {
    CheckLimit(links >= limits.max_edges, line.range);
    ++links;
    spec.after.emplace_back(id);
  };
  if (fields.size() == 1) {
    if (schedule.tasks.size() < 2) LineError(line.number, "The first task needs a start date");
    depends(schedule.tasks[schedule.tasks.size() - 2].id);
  } else {
    const auto start = fields[fields.size() - 2];
    if (FirstWord(start) == "after") {
      for (auto tail = AfterFirstWord(start); !tail.empty(); tail = AfterFirstWord(tail))
        depends(FirstWord(tail));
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
    for (const auto& id : timing[i].after) {
      const auto parent = ids.find(id);
      if (parent == ids.end()) LineError(timing[i].line, "Unknown dependency '" + std::string(id) + "'");
      followers[parent->second].push_back(i);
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
    for (const auto to : followers[i]) {
      tasks[to].start = std::max(tasks[to].start, task.finish);
      if (--pending[to] == 0) ready.push_back(to);
    }
  }
  for (size_t i = 0; i < tasks.size(); ++i) {
    if (!pending[i]) continue;
    graph.current = tasks[i].range;
    LineError(timing[i].line, "Circular task dependencies");
  }
}

}  // namespace

void ParseGantt(const std::vector<SourceLine>& lines, Model& model) {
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
