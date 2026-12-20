// Adapted from mermaid.cpp. Copyright (c) 2026 mermaid.cpp contributors. MIT, see THIRD_PARTY_NOTICES.md.
// macros.h - small portability macros shared by the library.
#pragma once

#include <algorithm>

// <windows.h> defines function-like `min` / `max` macros that rewrite std::min(a, b) before the
// compiler sees it. Wrapping the name in parentheses stops a function-like macro from expanding,
// so these spellings are safe whether or not NOMINMAX is set, and keep std::min/std::max's type
// checking and single evaluation of the arguments.
#define HUXERUI_DAGRE_MIN (std::min)
#define HUXERUI_DAGRE_MAX (std::max)
