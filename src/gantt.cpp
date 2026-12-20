#include "scene.h"

#include <array>
#include <chrono>
#include <limits>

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

struct TaskRow {
  Rect bar;
  float top = 0, bottom = 0;
  std::string duration;
  Rect caption;
  size_t incoming = 0, attached = 0;
  bool left = false, right = false;
};

// Travel between rows until a free column can carry the link past the intervening tasks.
void DrawDependencies(Builder& b, const Schedule& schedule, std::vector<TaskRow>& rows, float left, float right) {
  const float width = b.options.edge_width, lead = std::max(b.em, width + 8.F);
  const auto color = b.palette.edge;
  const float radius = std::max(5.F, width / 2);
  std::vector<Rect> tracks;
  size_t index = 0;
  for (const auto& link : schedule.dependencies) {
    if (link.implicit) continue;
    const auto& from = rows[link.from];
    auto& to = rows[link.to];
    const bool down = link.from < link.to;
    const float boundary = down ? from.bottom : from.top;
    const float approach = down ? to.top : to.bottom;
    const float shift = boundary == approach ? 0.F : (down ? 1.F : -1.F) * lead * .2F;
    const float y0 = boundary - shift, y1 = approach + shift;
    const auto a = from.bar, z = to.bar;
    const Point start{link.at_start ? a.x : a.x + a.width, Center(a).y};
    const float exit = start.x + (link.at_start ? -lead : lead);
    const bool milestone = schedule.tasks[link.to].milestone;
    const bool side = !to.attached && (to.incoming > 1 ? milestone || z.width < 3 * lead : start.x + lead < z.x);
    const float port = std::min(lead, z.width / (to.incoming + 1)) * (to.incoming - to.attached);
    const Point finish = side ? Point{z.x, Center(z).y}
                              : Point{z.x + (milestone ? z.width / 2 : port), down ? z.y : z.y + z.height};
    ++to.attached;
    const float entry = side ? z.x - lead : finish.x;
    float column = exit;
    if (y0 != y1) {
      float best = std::numeric_limits<float>::infinity();
      float before = exit, after = exit;
      for (size_t i = std::min(link.from, link.to) + 1; i < std::max(link.from, link.to); ++i) {
        const auto bar = rows[i].bar;
        before = std::min(before, bar.x - (rows[i].left ? 2 : 1) * lead);
        after = std::max(after, bar.x + bar.width + (rows[i].right ? 2 : 1) * lead);
      }
      for (const float x : {exit, entry, (exit + entry) / 2, before, after, left - lead, right + lead}) {
        const Rect track{x - width / 2, std::min(y0, y1), width, std::abs(y1 - y0)};
        float cost = std::abs(x - exit) + std::abs(x - entry);
        if (x != exit) cost += b.em;
        if (x != entry) cost += b.em;
        if (cost >= best) continue;
        bool clear = true;
        for (size_t i = std::min(link.from, link.to) + 1; i < std::max(link.from, link.to); ++i) {
          const auto& row = rows[i];
          auto blocked = Pad(row.bar, b.em * .3F);
          if (row.right) blocked.width += lead;
          if (blocked.Intersects(track) ||
              (!row.caption.IsEmpty() && Pad(row.caption, b.em * .25F).Intersects(track))) {
            clear = false;
            break;
          }
        }
        if (!clear) continue;
        for (const auto& other : tracks)
          if (other.Intersects(track)) cost += 8 * lead;
        if (cost < best) {
          best = cost;
          column = x;
        }
      }
      tracks.push_back({column - width, std::min(y0, y1), 2 * width, std::abs(y1 - y0)});
    }
    std::vector<Point> points{start, {exit, start.y}, {exit, y0}, {column, y0}, {column, y1}, {entry, y1}};
    if (side) points.push_back({entry, finish.y});
    points.push_back(finish);
    auto path = FinishConnector(std::move(points), b.options, std::clamp(b.em * .68F, 6.F, 16.F));
    b.PathLine(path, color, width);
    b.Arrow(finish, path[path.size() - 2], Tip::Filled, color, width);
    const auto bounds = Pad(Bounds(path), radius);
    b.Element({DiagramElementKind::Edge, "edge:" + std::to_string(index++), {}, bounds, link.range},
              {std::move(path), {}, schedule.tasks[link.from].id, schedule.tasks[link.to].id, 0, {}, radius});
  }
}

}  // namespace

void Builder::DrawGantt(const Schedule& schedule) {
  const auto& tasks = schedule.tasks;
  const bool adaptive = options.layout_mode == DiagramLayoutMode::Adaptive;
  const bool layered = options.appearance == DiagramAppearance::Layered;
  const float lead = std::max(em, options.edge_width + 8.F);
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
    const float height = std::max(size.height, sectionHeight) + em + options.edge_spacing * .5F;
    const float minimum = std::max(line_height + em * .4F, em * 1.25F) + 2 * lead;
    rows.push_back(rows.back() + (adaptive ? std::max(height, minimum) : height));
  }

  const auto tick = [&](int offset) {
    return schedule.relative ? "D+" + std::to_string(first + offset) : DateLabel(first + offset, schedule.axis);
  };
  const int span = last - first;
  float tickWidth = Measure(tick(0)).width + em;
  if (adaptive) tickWidth = std::max(tickWidth, Measure(tick(span)).width + em);
  const float left = sectionWidth + label + 2 * em + (adaptive ? std::max(2 * lead, tickWidth / 2) : tickWidth / 2);
  const float width = std::max(26.F * em, tickWidth * 4);
  const float header = schedule.title.empty() ? 0.F : Measure(schedule.title, true).height + em;
  const float top = header + line_height + em;
  const auto grid = MixColor(palette.node_fill, palette.edge, layered ? .14F : .25F);
  auto x = [&](int day) { return left + width * (span ? static_cast<float>(day - first) / span : .5F); };
  if (!schedule.title.empty())
    Text(schedule.title, {0, (header - em) / 2}, palette.text, true, false, false, true);

  // Tick count depends on available text space, never on the number of days.
  const int slots = static_cast<int>(std::clamp(width / tickWidth, 1.F, 10.F));
  std::vector<int> ticks;
  for (int n = slots; n > 0; --n) {
    const int step = std::max(1, (span + n - 1) / n);
    ticks.clear();
    float end = 0;
    for (int day = 0;; day = span - day < 2 * step ? span : day + step) {
      const float half = adaptive ? Measure(tick(day)).width / 2 : 0;
      const float pos = x(first + day);
      if (adaptive && n > 1 && day && pos - half < end + em * .6F) break;
      ticks.push_back(day);
      end = pos + half;
      if (day == span) break;
    }
    if (ticks.back() == span) break;
  }
  for (int day : ticks) {
    const float pos = x(first + day);
    Text(tick(day), {pos, header + line_height / 2}, palette.edge_label);
    PathLine({{pos, top}, {pos, top + rows.back()}}, grid, 1.F, layered);
    if (day == span) break;
  }
  for (const auto y : rows) PathLine({{sectionWidth, top + y}, {left + width, top + y}}, grid, 1.F);

  scene.first_element_command = scene.commands.size();
  std::vector<TaskRow> placed(tasks.size());
  if (adaptive) {
    for (const auto& link : schedule.dependencies) {
      if (link.implicit) continue;
      auto& src = placed[link.from];
      (link.at_start ? src.left : src.right) = true;
      placed[link.to].left = true;
      ++placed[link.to].incoming;
    }
  }
  float outside = left + width;
  for (size_t i = 0; i < tasks.size(); ++i) {
    const auto& task = tasks[i];
    auto& row = placed[i];
    row.top = top + rows[i];
    row.bottom = top + rows[i + 1];
    const float y = top + (rows[i] + rows[i + 1]) * .5F;
    if (task.milestone) {
      row.bar = Centered({(x(task.start) + x(task.finish)) * .5F, y}, {em * 1.25F, em * 1.25F});
      continue;
    }
    const float h = line_height + em * .4F;
    const auto w = std::max(1.F, x(task.finish) - x(task.start));
    row.bar = {x(task.start), y - h / 2, w, h};
    row.duration = task.progress >= 0 ? std::to_string(task.progress) + "%"
                                      : std::to_string(task.finish - task.start) + "d";
    const auto size = Measure(row.duration, true);
    if (size.width + em <= w) {
      row.caption = Centered(Center(row.bar), size);
    } else if (adaptive) {
      const float pad = size.width / 2 + em * .55F;
      float pos = row.bar.x + w + pad;
      if (row.right && !row.left && row.bar.x - 2 * pad >= left) pos = row.bar.x - pad;
      else if (row.right) pos += 2 * lead;
      row.caption = Centered({pos, y}, size);
      outside = std::max(outside, pos + pad);
    }
  }
  if (adaptive) DrawDependencies(*this, schedule, placed, left, outside);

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
      RectBox(r, MixColor(palette.node_fill, SeriesColor(task.section), layered ? .2F : .1F), {}, em * .4F, 0);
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
    const auto& row = placed[i];
    const auto bounds = row.bar;
    if (task.milestone) {
      diamond(bounds, color);
    } else {
      const float w = bounds.width, h = bounds.height;
      const auto fill = MixColor(palette.node_fill, color, layered ? .52F : .35F);
      RectBox(bounds, fill, {}, std::min(w * .25F, em * .32F), 0);
      if (task.progress > 0) {
        const float completed = w * static_cast<float>(task.progress) / 100.F;
        RectBox({bounds.x, bounds.y + h - em * .22F, completed, em * .22F}, color, {}, 0, 0);
      }
      if (!row.caption.IsEmpty()) {
        const bool inside = bounds.Contains(Center(row.caption));
        Text(row.duration, inside ? Center(bounds) : Center(row.caption),
             layered && inside ? LabelInk(fill) : palette.text, true);
      }
      if (task.critical && (task.done || task.active)) {
        const int state = task.done ? 1 : 2;
        used[state] = true;
        RectBox({bounds.x, bounds.y + h - em * .22F, w, em * .22F}, colors[state], {}, 0, 0);
      }
    }
    Element({task.milestone ? DiagramElementKind::Milestone : DiagramElementKind::Task, task.id, task.label,
             bounds, task.range},
            {{}, name, {}, {}, 0, {row.caption, {}}});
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
