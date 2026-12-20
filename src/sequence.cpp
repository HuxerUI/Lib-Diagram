#include "scene.h"

#include <limits>

namespace huxerui::diagram::detail {
namespace {
Tip MessageTip(SequenceArrow tip) {
  switch (tip) {
    case SequenceArrow::Filled:
      return Tip::Filled;
    case SequenceArrow::Open:
      return Tip::Open;
    case SequenceArrow::Cross:
      return Tip::Cross;
    default:
      return Tip::None;
  }
}

struct RowLayout {
  std::string label;
  Rect bounds;
  float y = 0;
  float loop = 0, targetInset = 0;
  float exit = 0, entry = 0;
};

struct FrameLayout {
  float top = 0, bottom = 0;
  std::vector<std::pair<float, std::string>> sections;
  float left = std::numeric_limits<float>::infinity();
  float right = -std::numeric_limits<float>::infinity();
  float minimum = 0;
  bool full = false;

  void Include(float a, float z) {
    left = std::min(left, std::min(a, z));
    right = std::max(right, std::max(a, z));
  }
};

// Each inner activation starts on the enclosing bar and receives the call on its own edge.
std::vector<float> PlaceActivations(const Sequence& s, std::vector<RowLayout>& rows, float em) {
  std::vector<float> offsets;
  std::vector<std::vector<int>> ends(s.participantIds.size());
  for (const auto& call : s.activations) {
    auto& stack = ends[call.participant];
    while (!stack.empty() && (stack.back() < call.startRow || stack.back() < call.endRow)) stack.pop_back();
    const float offset = static_cast<float>(stack.size()) * em * .52F;
    offsets.push_back(offset);
    stack.push_back(call.endRow);
    for (int i = std::max(0, call.startRow); i <= call.endRow; ++i) {
      const auto& row = s.rows[i];
      if (row.isNote || row.pause != SequenceBreak::None) continue;
      if (row.src == call.participant && (row.src != row.dst || i != call.startRow))
        rows[i].exit = offset + (row.src <= row.dst ? .36F : -.36F) * em;
      if (row.dst == call.participant)
        rows[i].entry = offset + (row.src >= row.dst ? .36F : -.36F) * em;
    }
  }
  return offsets;
}
}  // namespace

void Builder::DrawSequence(const Sequence& s) {
  const bool adaptive = options.layout_mode == DiagramLayoutMode::Adaptive;
  const bool layered = options.appearance == DiagramAppearance::Layered;
  const std::size_t count = s.participantIds.size();
  std::vector<Size> heads(count);
  std::vector<float> x(count), gap(count);
  for (std::size_t i = 0; i < count; ++i) {
    auto size = Measure(s.participantLabels[i], true);
    heads[i] = {std::max(size.width + 2 * em, 5 * em),
                size.height + em * (s.roles[i] == Lifeline::Participant ? 1.4F : 3.4F)};
  }

  for (const auto& group : s.boxes) {
    const float title = Measure(group.label, true).width + em;
    auto& first = heads[group.first];
    first.width = std::max(first.width, title);
  }
  for (std::size_t i = 1; i < count; ++i)
    gap[i] = (heads[i - 1].width + heads[i].width) / 2 +
             (s.boxes.empty() ? options.node_spacing : std::max(options.node_spacing, em * 1.5F));

  // Reserve horizontal space before positioning lifelines, including self messages
  // and notes which can extend into the next participant's lane.
  std::vector<RowLayout> rows(s.rows.size());
  const auto offsets = adaptive ? PlaceActivations(s, rows, em) : std::vector<float>(s.activations.size());
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto& row = s.rows[i];
    auto& r = rows[i];
    r.label = row.number ? std::to_string(row.number) + ". " + row.text : row.text;
    auto size = Measure(r.label, row.pause == SequenceBreak::Divider);
    if (row.pause != SequenceBreak::None) {
      size.width += 2 * em;
      size.height += em;
    } else if (row.isNote) {
      size.width += 2 * em;
      size.height += em;
      const auto participant = row.over.front();
      if (row.notePlacement != 0) {
        int lane = participant + (row.notePlacement > 0 ? 1 : 0);
        if (lane > 0 && lane < static_cast<int>(count)) gap[lane] = std::max(gap[lane], size.width + 2 * em);
      }
    } else if (row.src == row.dst) {
      r.loop = std::max(3 * em, size.width + em) + std::max(r.exit, r.entry);
      auto lane = static_cast<std::size_t>(row.src + 1);
      if (lane < count) gap[lane] = std::max(gap[lane], r.loop + em);
    } else {
      int lo = std::min(row.src, row.dst), hi = std::max(row.src, row.dst);
      if (s.lifetimes[row.dst].birth == static_cast<int>(i))
        r.targetInset = (row.src < row.dst ? -1.F : 1.F) * heads[row.dst].width / 2;
      if (r.targetInset != 0) r.entry = r.targetInset;
      float needed = size.width + std::abs(r.entry) + 2 * em;
      if (adaptive) {
        needed += std::abs(r.exit);
        for (int j = lo + 1; j <= hi; ++j) needed -= gap[j];
      }
      const float extra = std::max(0.F, needed / static_cast<float>(hi - lo));
      for (int j = lo + 1; j <= hi; ++j)
        gap[j] = adaptive ? gap[j] + extra : std::max(gap[j], extra);
    }
    r.bounds = {0, 0, size.width, size.height};
  }
  for (std::size_t i = 1; i < count; ++i) x[i] = x[i - 1] + gap[i];
  float left = -heads.front().width / 2, right = x.back() + heads.back().width / 2;
  float y = em;
  std::vector<FrameLayout> frames(s.frames.size());
  std::vector<int> open;
  int depth = 0;
  auto event = s.events.begin();
  for (std::size_t i = 0; i <= rows.size(); ++i) {
    while (event != s.events.end() && event->row == i) {
      auto& box = frames[event->frame];
      const auto& frame = s.frames[event->frame];
      depth = std::max(depth, frame.depth);
      if (event->kind == FrameEvent::Kind::End) {
        box.bottom = y;
        if (adaptive) {
          open.pop_back();
          box.full = box.full || frame.kind == "rect" || box.left > box.right;
          if (!box.full) {
            const float margin = std::max(em * 1.25F, (box.minimum - (box.right - box.left)) / 2);
            box.left -= margin;
            box.right += margin;
          }
          if (!open.empty()) {
            auto& parent = frames[open.back()];
            if (box.full) parent.full = true;
            else parent.Include(box.left, box.right);
          }
        }
        y += em * .65F;
      } else if (event->kind == FrameEvent::Kind::Section) {
        box.sections.emplace_back(y, event->label);
        auto size = Measure(event->label, true);
        box.minimum = std::max(box.minimum, size.width + 2 * em);
        if (!adaptive) right = std::max(right, left + size.width + 2 * em);
        y += size.height + em;
      } else {
        box.top = y;
        if (adaptive) open.push_back(event->frame);
        if (frame.kind != "rect") {
          auto size = Measure(frame.label, true);
          box.minimum = size.width + Measure(frame.kind, true).width + 3 * em;
          if (!adaptive) right = std::max(right, left + size.width + Measure(frame.kind, true).width + 3 * em);
          y += size.height + em;
        } else
          y += em * .7F;
      }
      ++event;
    }
    if (i == rows.size()) break;
    const auto& row = s.rows[i];
    auto& r = rows[i];
    auto& box = r.bounds;
    y += std::max(em * .5F, options.edge_spacing * .5F);
    box.y = y;
    if (row.pause != SequenceBreak::None) {
      box.x = (left + right - box.width) / 2;
      r.y = Center(box).y;
      y += box.height;
    } else if (row.isNote) {
      const auto [first, last] = std::minmax_element(row.over.begin(), row.over.end());
      const float mid = (x[*first] + x[*last]) / 2;
      if (*first != *last) box.width = std::max(box.width, x[*last] - x[*first] + em * 2);
      box.x = mid - box.width / 2 + row.notePlacement * (box.width / 2 + em);
      r.y = Center(box).y;
      y += box.height;
    } else {
      box.x = (x[row.src] + x[row.dst] + r.exit + (r.loop ? r.loop : r.entry) - box.width) / 2;
      y += box.height + .38F * em;
      if (r.targetInset != 0) y = std::max(y, box.y + heads[row.dst].height / 2);
      r.y = y;
      box.y = r.y - box.height - .38F * em;
      if (r.targetInset != 0) y += heads[row.dst].height / 2;
      if (r.loop > 0) y += 1.45F * em;
      if (s.lifetimes[row.src].death == static_cast<int>(i) || s.lifetimes[row.dst].death == static_cast<int>(i))
        y += em;
    }
    if (!open.empty()) {
      auto& frame = frames[open.back()];
      frame.Include(box.x, box.x + box.width);
      if (row.pause != SequenceBreak::None) frame.full = true;
      else if (row.isNote) {
        for (int id : row.over) frame.Include(x[id], x[id]);
      } else {
        frame.Include(x[row.src] + r.exit, x[row.dst] + (r.loop ? r.loop : r.entry));
        if (r.targetInset != 0) frame.Include(x[row.dst] - r.targetInset, x[row.dst] + r.targetInset);
      }
    }
    left = std::min(left, box.x);
    right = std::max({right, box.x + box.width, x[row.src] + r.loop});
    y += std::max(em * .85F, options.edge_spacing * .5F);
  }
  const float bottom = y + em;
  if (adaptive) {
    for (const auto& frame : frames) {
      if (frame.full) right = std::max(right, left + frame.minimum);
      else {
        left = std::min(left, frame.left);
        right = std::max(right, frame.right);
      }
    }
  }
  float headerTop = 0;
  for (const auto& head : heads) headerTop = std::min(headerTop, -head.height);
  for (const auto& group : s.boxes) {
    const auto last = group.last - 1;
    const float x0 = x[group.first] - heads[group.first].width / 2 - em * .55F;
    const float x1 = x[last] + heads[last].width / 2 + em * .55F;
    const float y0 = headerTop - Measure(group.label, true).height - em * 1.5F;
    const Rect bounds{x0, y0, x1 - x0, bottom - y0 + em * .5F};
    const auto fill = group.color ? MixColor(palette.node_fill, *group.color, .32F) : palette.group_fill;
    RectBox(bounds, fill, palette.group_border, em * .5F, 1.F);
    Text(group.label, {(x0 + x1) / 2, (headerTop + y0) / 2}, palette.text, true);
    Element({DiagramElementKind::Group, "box:" + std::to_string(group.first), group.label, bounds, group.range});
  }
  std::vector<Rect> captions;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    auto& row = rows[i];
    if (s.rows[i].pause != SequenceBreak::None) {
      row.bounds.x = (left + right - row.bounds.width) / 2;
      captions.push_back({left, row.bounds.y, right - left, row.bounds.height});
    } else if (!row.label.empty()) {
      captions.push_back(Pad(row.bounds, em * .15F));
    }
  }
  for (std::size_t i = 0; i < frames.size(); ++i) {
    const auto& f = s.frames[i];
    const auto& box = frames[i];
    const float inset = (depth - f.depth + 1) * em * .75F;
    Rect rect{left - inset, box.top, right - left + 2 * inset, box.bottom - box.top};
    if (adaptive && !box.full) rect = {box.left, box.top, box.right - box.left, box.bottom - box.top};
    const auto accent = layered ? SeriesColor(i) : palette.accent;
    auto fill = palette.group_fill;
    if (layered) {
      fill = MixColor(fill, accent, .065F);
      fill.alpha = palette.group_fill.alpha;
    }
    const auto border = layered ? MixColor(palette.group_border, accent, .4F) : palette.group_border;
    RectBox(rect, f.color.value_or(fill), border, em * .35F, 1);
    if (f.kind != "rect") {
      const auto title = Measure(f.label, true);
      const float midY = rect.y + (title.height + em) / 2;
      const float tag = Measure(f.kind, true).width + em;
      captions.push_back({rect.x, rect.y, tag + em + title.width, title.height + em});
      RectBox({rect.x, rect.y, tag, rect.height > line_height + em ? line_height + em : rect.height},
              layered ? MixColor(palette.node_fill, accent, .2F) : palette.node_fill, border, em * .3F, 1);
      Text(f.kind, {rect.x + tag / 2, rect.y + (line_height + em) / 2},
           layered ? MixColor(accent, palette.text, .45F) : accent, true);
      Text(f.label, {rect.x + tag + em * .65F, midY}, palette.text, true, false, false, true);
    }
    for (const auto& [at, label] : box.sections) {
      PathLine({{rect.x, at}, {rect.x + rect.width, at}}, border, 1, true);
      const auto size = Measure(label, true);
      captions.push_back({rect.x, at, em * 1.25F + size.width, size.height + em});
      Text(label, {rect.x + em, at + (size.height + em) / 2}, palette.text, true, false, false, true);
    }
    Element({DiagramElementKind::Group, "frame:" + std::to_string(i), f.label, rect, f.range});
  }
  // Split vertical strokes around text so transparent exports need no opaque masking rectangles.
  std::sort(captions.begin(), captions.end(), [](Rect a, Rect b) { return a.y < b.y; });
  auto visibleSpans = [&](float center, float radius, float top, float end, auto draw) {
    for (const auto& box : captions) {
      if (box.y >= end) break;
      if (center + radius < box.x || center - radius > box.x + box.width) continue;
      if (box.y > top) draw(top, box.y);
      top = std::max(top, box.y + box.height);
    }
    if (top < end) draw(top, end);
  };
  for (std::size_t i = 0; i < count; ++i) {
    const auto& life = s.lifetimes[i];
    const float origin = life.birth < 0 ? -heads[i].height / 2 : rows[life.birth].y;
    const auto head = Centered({x[i], origin}, heads[i]);
    const float finish = life.death < 0 ? bottom : rows[life.death].y;
    visibleSpans(x[i], 1.F, head.y + head.height, finish, [&](float start, float end) {
      const auto stroke = layered ? MixColor(palette.group_border, palette.node_fill, .24F) : palette.group_border;
      PathLine({{x[i], start}, {x[i], end}}, stroke, 1.3F, true);
    });
    const auto ink = layered ? SeriesColor(i) : palette.node_border;
    const auto fill = s.colors[i].value_or(layered ? MixColor(palette.node_fill, ink, .15F) : palette.node_fill);
    const auto role = s.roles[i];
    if (role != Lifeline::Participant) {
      const float cx = x[i], cy = head.y + 1.45F * em;
      const auto rect = Centered({cx, cy}, Size{2.F * em, 2.F * em});
      if (role == Lifeline::Actor) {
        DrawActor({cx, head.y + em * .5F}, ink);
      } else if (role == Lifeline::Database) {
        auto lid = Ellipse({rect.x, rect.y, rect.width, .6F * em});
        auto base = Ellipse({rect.x, rect.y + 1.4F * em, rect.width, .6F * em});
        base.resize(33);
        base.insert(base.end(), lid.begin() + 32, lid.end());
        PathLine(std::move(base), ink, 1.5F, false, fill);
        PathLine(std::move(lid), ink, 1.5F, false, fill);
      } else if (role == Lifeline::Entity) {
        PathLine(Ellipse(rect), ink, 1.5F, false, fill);
        PathLine({{cx - em, cy + em}, {cx + em, cy + em}}, ink);
      } else if (role == Lifeline::Queue) {
        const float half = em * .8F;
        const Rect body{cx - em * 1.25F, cy - half, em * 2.5F, half * 2};
        RectBox(body, fill, ink, half);
        PathLine(Ellipse({cx + em * .48F, body.y, em * .77F, body.height}), ink, 1.3F, false, fill);
      } else if (role == Lifeline::Collections) {
        RectBox({rect.x + .25F * em, rect.y, rect.width, rect.height * .85F}, fill, ink, .1F * em);
        RectBox({rect.x - .25F * em, rect.y + .35F * em, rect.width, rect.height * .85F}, fill, ink, .1F * em);
      } else {
        PathLine(Ellipse(rect), ink, 1.5F, false, fill);
        if (role == Lifeline::Boundary) {
          const float bar = cx - em * 1.65F;
          PathLine({{bar, cy - em}, {bar, cy + em}}, ink);
          PathLine({{bar, cy}, {rect.x, cy}}, ink);
        } else {
          PathLine({{cx + em * .45F, rect.y - em * .35F}, {cx, rect.y},
                    {cx + em * .45F, rect.y + em * .35F}}, ink);
        }
      }
      const float labelY = head.y + head.height - Measure(s.participantLabels[i], true).height / 2 - em * .25F;
      Text(s.participantLabels[i], {x[i], labelY}, palette.text, true);
    } else {
      RectBox(head, fill, ink, .55F * em);
      Text(s.participantLabels[i], Center(head), s.colors[i] ? LabelInk(fill) : palette.text, true);
    }
    Element({DiagramElementKind::Participant, s.participantIds[i], s.participantLabels[i], head, s.ranges[i]});
  }
  auto at = [&](int row) { return row < 0 ? 0.F : rows[row].y; };
  for (size_t i = 0; i < s.activations.size(); ++i) {
    const auto& activation = s.activations[i];
    const auto& life = s.lifetimes[activation.participant];
    const float birth = life.birth < 0 ? 0 : at(life.birth) + heads[activation.participant].height / 2;
    float startY = at(activation.startRow);
    if (adaptive && activation.startRow >= 0 && rows[activation.startRow].loop) startY += em * 1.45F;
    const float top = std::max(birth, startY);
    const float center = x[activation.participant] + offsets[i];
    const float half = .36F * em;
    const float finish = life.death < 0 ? bottom : at(life.death);
    float endY = at(activation.endRow);
    if (adaptive && activation.endRow >= 0 && rows[activation.endRow].loop) endY += em * 1.45F;
    const auto stroke = layered ? SeriesColor(activation.participant) : palette.node_border;
    const auto fill = layered ? MixColor(palette.node_fill, stroke, .32F) : palette.node_fill;
    visibleSpans(center, half, top, std::min(finish, std::max(top + em, endY)), [&](float start, float end) {
      RectBox({center - half, start, 2 * half, end - start}, fill, stroke, .1F * em);
    });
  }
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto& row = s.rows[i];
    const auto& r = rows[i];
    if (row.pause != SequenceBreak::None) {
      const bool divider = row.pause == SequenceBreak::Divider;
      if (divider) {
        PathLine({{left, r.y}, {right, r.y}}, palette.group_border, 1.4F);
        RectBox(r.bounds, palette.node_fill, palette.node_border, em * .35F);
      }
      Text(r.label, Center(r.bounds), palette.text, divider, !divider);
      const auto id = (divider ? "divider:" : "delay:") + std::to_string(i);
      Element({DiagramElementKind::Note, id, row.text, r.bounds, row.range});
    } else if (row.isNote) {
      RectBox(r.bounds, palette.note_fill, palette.note_border, .28F * em, 1);
      Text(r.label, Center(r.bounds), palette.text);
      Element({DiagramElementKind::Note, "note:" + std::to_string(i), row.text, r.bounds, row.range});
    } else {
      std::vector<Point> path{{x[row.src] + r.exit, r.y}};
      if (r.loop > 0) {
        path.push_back({x[row.src] + r.loop, r.y});
        path.push_back({x[row.src] + r.loop, r.y + 1.45F * em});
      }
      path.push_back({x[row.dst] + r.entry, path.back().y});
      const auto color = layered ? MixColor(palette.edge, SeriesColor(row.src), .55F) : palette.edge;
      const float width = adaptive ? options.edge_width : 1.5F;
      const float arrow = adaptive ? width : 1.6F;
      PathLine(path, color, width, row.dashed);
      Arrow(path.front(), path[1], MessageTip(row.arrowStart), color, arrow);
      Arrow(path.back(), path[path.size() - 2], MessageTip(row.arrowEnd), color, arrow);
      Text(r.label, Center(r.bounds), palette.edge_label);
      const float radius = std::max(5.F, width / 2);
      const auto hitBounds = Pad(Bounds(path), radius);
      Element({DiagramElementKind::Message, "message:" + std::to_string(i), row.text, hitBounds, row.range},
              {std::move(path), r.bounds, s.participantIds[row.src], s.participantIds[row.dst], 0, {}, radius});
    }
  }
  for (std::size_t i = 0; i < count; ++i) {
    const auto& life = s.lifetimes[i];
    if (life.death < 0) continue;
    const auto& row = rows[life.death];
    const float yEnd = row.y + (row.loop > 0 ? 1.45F : 0.F) * em + em * .58F;
    const float h = em * .43F;
    PathLine({{x[i] - h, yEnd - h}, {x[i] + h, yEnd + h}}, palette.edge, 2.F);
    PathLine({{x[i] - h, yEnd + h}, {x[i] + h, yEnd - h}}, palette.edge, 2.F);
    Element({DiagramElementKind::Message, "destroy:" + s.participantIds[i], "destroy",
             Centered({x[i], yEnd}, {em, em}), life.destruction});
  }
}
}  // namespace huxerui::diagram::detail
