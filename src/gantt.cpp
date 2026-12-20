#include "scene.h"

#include <array>
#include <chrono>

namespace huxerui::diagram::detail {
namespace {

std::string DateLabel(int day, const std::string& format) {
  using namespace std::chrono;
  const year_month_day date{sys_days{days{day}}};
  auto padded = [](int number, size_t count) {
    auto s = std::to_string(number);
    if (s.size() < count) s.insert(0, count - s.size(), '0');
    return s;
  };
  const auto m = padded(static_cast<unsigned>(date.month()), 2);
  const auto d = padded(static_cast<unsigned>(date.day()), 2);
  if (format == "%m/%d") return m + "/" + d;
  if (format == "%d/%m") return d + "/" + m;
  if (format == "%m-%d") return m + "-" + d;
  return padded(static_cast<int>(date.year()), 4) + "-" + m + "-" + d;
}

}  // namespace

void Builder::DrawGantt(const Schedule& schedule) {
  const auto& tasks = schedule.tasks;
  int first = tasks.front().start, last = tasks.front().finish;
  float label = 0, sectionWidth = 0;
  std::vector<float> rows{0};
  for (const auto& section : schedule.sections)
    sectionWidth = std::max(sectionWidth, Measure(section.label, true).width + 2 * em);
  for (const auto& task : tasks) {
    first = std::min(first, task.start);
    last = std::max(last, task.finish);
    auto size = Measure(task.label);
    label = std::max(label, size.width);
    const auto sectionHeight =
        task.section < 0 ? 0.F : Measure(schedule.sections[task.section].label, true).height;
    rows.push_back(rows.back() + std::max(size.height, sectionHeight) + em + options.edge_spacing * .5F);
  }

  const auto tick = [&](int offset) {
    return schedule.relative ? "D+" + std::to_string(first + offset) : DateLabel(first + offset, schedule.axis);
  };
  const float tickWidth = Measure(tick(0)).width + em;
  const float left = sectionWidth + label + 2 * em + tickWidth / 2;
  const int span = last - first;
  const float width = std::max(26.F * em, tickWidth * 4);
  const float header = schedule.title.empty() ? 0.F : Measure(schedule.title, true).height + em;
  const float top = header + line_height + em;
  const auto grid = MixColor(palette.node_fill, palette.edge, .25F);
  auto x = [&](int day) { return left + width * (span ? static_cast<float>(day - first) / span : .5F); };
  if (!schedule.title.empty())
    Text(schedule.title, {0, (header - em) / 2}, palette.text, true, false, false, true);

  // Tick count depends on available text space, never on the number of days.
  const int slots = static_cast<int>(std::clamp(width / tickWidth, 1.F, 10.F));
  const int step = std::max(1, (span + slots - 1) / slots);
  for (int day = 0;; day = span - day < 2 * step ? span : day + step) {
    const float pos = x(first + day);
    Text(tick(day), {pos, header + line_height / 2}, palette.edge_label);
    PathLine({{pos, top}, {pos, top + rows.back()}}, grid, 1.F);
    if (day == span) break;
  }
  for (const auto y : rows) PathLine({{sectionWidth, top + y}, {left + width, top + y}}, grid, 1.F);

  const std::array colors{palette.edge, SeriesColor(2), palette.accent, SeriesColor(1), SeriesColor(3)};
  constexpr std::array names{"Planned", "Done", "Active", "Critical", "Milestone"};
  std::array<bool, 5> used{};
  auto diamond = [&](Rect r, Color color) {
    const auto c = Center(r);
    PathLine({{c.x, r.y}, {r.x + r.width, c.y}, {c.x, r.y + r.height}, {r.x, c.y}}, color, 0, false, color);
  };
  for (size_t i = 0; i < tasks.size(); ++i) {
    const auto& task = tasks[i];
    if (task.section >= 0 && (!i || tasks[i - 1].section != task.section)) {
      size_t end = i + 1;
      while (end < tasks.size() && tasks[end].section == task.section) ++end;
      const auto& section = schedule.sections[task.section];
      const Rect r{0, top + rows[i] + 2, sectionWidth - em * .5F, rows[end] - rows[i] - 4};
      RectBox(r, MixColor(palette.node_fill, SeriesColor(task.section), .1F), {}, em * .4F, 0);
      Text(section.label, Center(r), palette.text, true);
      Element({DiagramElementKind::Group, "section:" + std::to_string(task.section), section.label, r,
               section.range});
    }
    const float y = top + (rows[i] + rows[i + 1]) * .5F;
    const Rect name{sectionWidth, top + rows[i], label + em * 1.5F, rows[i + 1] - rows[i]};
    Text(task.label, {sectionWidth + em * .6F, y}, palette.text, false, false, false, true);
    const int key = task.milestone ? 4 : task.critical ? 3 : task.active ? 2 : task.done ? 1 : 0;
    used[key] = true;
    const auto color = colors[key];
    Rect bounds;
    if (task.milestone) {
      bounds = Centered({(x(task.start) + x(task.finish)) * .5F, y}, {em * 1.25F, em * 1.25F});
      diamond(bounds, color);
    } else {
      const auto w = std::max(1.F, x(task.finish) - x(task.start));
      const float h = line_height + em * .4F;
      bounds = {x(task.start), y - h / 2, w, h};
      RectBox(bounds, MixColor(palette.node_fill, color, .35F), {}, std::min(w * .25F, em * .32F), 0);
      if (task.progress > 0) {
        const float completed = w * static_cast<float>(task.progress) / 100.F;
        RectBox({bounds.x, bounds.y + h - em * .22F, completed, em * .22F}, color, {}, 0, 0);
      }
      const auto duration = task.progress >= 0 ? std::to_string(task.progress) + "%"
                                               : std::to_string(task.finish - task.start) + "d";
      if (Measure(duration, true).width + em <= w) Text(duration, Center(bounds), palette.text, true);
      if (task.critical && (task.done || task.active)) {
        const int state = task.done ? 1 : 2;
        used[state] = true;
        RectBox({bounds.x, bounds.y + h - em * .22F, w, em * .22F}, colors[state], {}, 0, 0);
      }
    }
    Element({task.milestone ? DiagramElementKind::Milestone : DiagramElementKind::Task, task.id, task.label,
             bounds, task.range},
            {{}, name});
  }
  float cursor = 0;
  const float y = top + rows.back() + em * 1.7F;
  for (size_t i = 0; i < colors.size(); ++i) {
    if (!used[i]) continue;
    const auto swatch = Centered({cursor + em * .36F, y}, {em * .72F, em * .72F});
    if (i == 4)
      diamond(swatch, colors[i]);
    else
      RectBox(swatch, colors[i], {}, em * .18F, 0);
    Text(names[i], {cursor + em * 1.1F, y}, palette.edge_label, false, false, false, true);
    cursor += Measure(names[i]).width + em * 2.6F;
  }
}

}  // namespace huxerui::diagram::detail
