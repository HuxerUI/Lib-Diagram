// Adapted from mermaid.cpp. Copyright (c) 2026 mermaid.cpp contributors. MIT, see THIRD_PARTY_NOTICES.md.
// dagre_acyclic.h (private) - makes the graph acyclic by reversing back edges.
#pragma once

#include "dagre_util.h"

namespace huxerui::diagram::detail::engine::dagre::detail {

class Acyclic {
public:
  Acyclic(LayoutGraph& g, IdGenerator& ids) : g_(g), ids_(ids) {}

  // Depth-first search; every edge that closes a cycle is reversed.
  void run();
  // Puts the reversed edges back the way they were.
  void undo();

private:
  LayoutGraph& g_;
  IdGenerator& ids_;
};

}  // namespace huxerui::diagram::detail::engine::dagre::detail
