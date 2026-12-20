#include <huxerui/huxerui.h>

#include "preview.h"

using namespace huxerui;

View App() {
  return preview::Workspace();
}

const Application application{App, {
  .window = {
    .title = "Lib-Diagram",
    .initial_size = {1140.F, 740.F},
    .minimum_size = Size{340.F, 420.F},
    .center_on_open = true,
  },
  .show_debug_overlay = false,
}};
