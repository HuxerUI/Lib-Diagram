// Adapted from mermaid.cpp. Copyright (c) 2026 mermaid.cpp contributors. MIT, see THIRD_PARTY_NOTICES.md.
// geometry.h - plain value types shared by every stage of the pipeline.
#pragma once

#include <algorithm>
#include <cmath>
#include "macros.h"

namespace huxerui::diagram::detail::engine {

struct Point {
  double x = 0;
  double y = 0;

  friend bool operator==(const Point& a, const Point& b) { return a.x == b.x && a.y == b.y; }

  friend Point operator+(const Point& a, const Point& b) { return {a.x + b.x, a.y + b.y}; }

  friend Point operator-(const Point& a, const Point& b) { return {a.x - b.x, a.y - b.y}; }
};

inline double distance(const Point& a, const Point& b) {
  return std::hypot(a.x - b.x, a.y - b.y);
}

struct Size {
  double width = 0;
  double height = 0;
};

struct Rect {
  double x = 0;
  double y = 0;
  double width = 0;
  double height = 0;

  static Rect from_center(const Point& c, const Size& s) {
    return {c.x - s.width / 2, c.y - s.height / 2, s.width, s.height};
  }

  double right() const { return x + width; }

  double bottom() const { return y + height; }

  Point center() const { return {x + width / 2, y + height / 2}; }

  Size size() const { return {width, height}; }

  bool contains(const Point& p) const { return p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom(); }

  Rect united(const Rect& o) const {
    const double l = HUXERUI_DAGRE_MIN(x, o.x), t = HUXERUI_DAGRE_MIN(y, o.y);
    const double r = HUXERUI_DAGRE_MAX(right(), o.right()), b = HUXERUI_DAGRE_MAX(bottom(), o.bottom());
    return {l, t, r - l, b - t};
  }

  Rect expanded(double m) const { return {x - m, y - m, width + 2 * m, height + 2 * m}; }
};

}  // namespace huxerui::diagram::detail::engine
