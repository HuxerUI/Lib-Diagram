#include "preview.h"

#include "samples.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <app_resources.h>

#include <huxerui/diagram.h>
#include <huxerui/huxerui.h>

using namespace huxerui;
using namespace huxerui::diagram;

namespace preview {
namespace {

namespace icons = app::images;

TextStyle Label(float size, Color color, FontWeight weight = FontWeight::Medium) {
  return {Font::System(size).WithWeight(weight), color};
}

ThemeDefinition PreviewTheme(bool dark) {
  auto theme = dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec();
  auto& c = theme.colors;
  c.background = dark ? Color::Rgb(17, 19, 28) : Color::Rgb(244, 245, 250);
  c.surface = dark ? Color::Rgb(27, 30, 42) : Color::White();
  c.on_surface = dark ? Color::Rgb(239, 240, 251) : Color::Rgb(29, 33, 52);
  c.on_surface_variant = dark ? Color::Rgb(168, 175, 198) : Color::Rgb(99, 107, 132);
  c.outline = dark ? Color::Rgb(54, 59, 77) : Color::Rgb(224, 227, 237);
  c.primary = dark ? Color::Rgb(174, 164, 255) : Color::Rgb(91, 72, 211);
  c.primary_container = dark ? Color::Rgb(50, 46, 83) : Color::Rgb(239, 237, 255);
  c.secondary = dark ? Color::Rgb(104, 223, 194) : Color::Rgb(14, 128, 108);

  auto definition = HuxerThemeDefinition(theme);
  auto icon = IconButtonStyle::Default();
  icon.normal.foreground = c.on_surface_variant;
  icon.normal.corner_radii = CornerRadii{8.F};
  icon.icon_size = 18.F;
  definition.Set(icon);

  auto field = TextFieldStyle::Default();
  field.label_placement = TextFieldLabelPlacement::Hidden;
  field.text_style = {Font::Monospace(14.F), c.on_surface};
  field.selection = c.primary_container;
  field.caret = c.primary;
  field.border_width = field.focused_border_width = 0.F;
  field.padding = EdgeInsets::All(16.F);
  definition.Set(field);
  return definition;
}

View Glyph(const ImageResource& icon, Color tint, float size = 18.F) {
  return Image(icon).Tint(tint).With(Frame{.width = size, .height = size});
}

View Rule(Color color) {
  return Row {}.With(Frame{.height = 1.F}, Background(color));
}

View Panel(View heading, View body, View footer, const ColorScheme& colors) {
  return Column {
    std::move(heading),
    Rule(colors.outline),
    std::move(body).With(Grow()),
    Rule(colors.outline),
    std::move(footer),
  }.With(
    CrossAlign(CrossAxisAlignment::Stretch),
    Background(colors.surface),
    Border{colors.outline},
    CornerRadius(14.F),
    ClipChildren()
  );
}

struct Format {
  const char* label;
  const char* extension;
  const char* mime;
};

constexpr std::array<Format, 3> kFormats = {{
    {"SVG", "svg", "image/svg+xml"},
    {"PNG", "png", "image/png"},
    {"JPEG", "jpg", "image/jpeg"},
}};

struct Prepared {
  DiagramLayout layout;
  std::size_t format;
  File file;

  Prepared(DiagramLayout diagram, std::size_t type, File path)
      : layout(std::move(diagram)), format(type), file(std::move(path)) {}

  ~Prepared() { file.Delete(); }
};

Task<std::shared_ptr<Prepared>> Prepare(DiagramLayout layout, std::size_t format, Color background) {
  const auto folder = UseApplication().Directories().temporary_directory;
  const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
  auto file = folder.Child("diagram-" + std::to_string(id) + "." + kFormats[format].extension);
  auto output = std::make_shared<Prepared>(layout, format, file);
  bool written = false;
  if (format == 0) {
    written = co_await file.WriteStringAsync(layout.ToSvg({.background = background}));
  } else {
    const auto size = layout.MeasuredSize();
    if (size.width * size.height > 4000000.F || std::max(size.width, size.height) > 8192.F) {
      throw std::runtime_error("This diagram is too large for a 2x bitmap. Try SVG.");
    }
    auto bitmap = layout.RenderBitmap(2.F, background);
    if (!bitmap.Succeeded()) throw std::runtime_error("Could not render the diagram.");
    const ImageEncodeOptions options{.format = format == 1 ? ImageFormat::Png : ImageFormat::Jpeg};
    written = co_await bitmap->SaveAsync(file, options);
  }
  if (!written) throw std::runtime_error("Could not prepare the file.");
  co_return output;
}

[[huxerui::composable]] View ExportButton(DiagramLayout layout) {
  const auto tasks = UseTaskScope();
  const auto picker = UseService<FilePicker>();
  const auto menu = UseMenu();
  const auto target = UseViewHandle();
  const auto toast = UseToast();
  const auto background = UseTheme().colors.surface;
  auto busy = UseState(false);
  auto prepared = UseState(std::shared_ptr<Prepared>{});
  const std::shared_ptr<Prepared> output = prepared;
  const bool ready = output && output->layout == layout;
  const bool enabled = picker->CanSaveFiles() && !layout.Empty() && !busy;

  auto save = [=](std::size_t format) {
    busy = true;
    tasks.Launch([=]() -> Task<void> {
      try {
        auto file = output;
        if (!ready || file->format != format) {
          file = co_await Prepare(layout, format, background);
#ifdef __EMSCRIPTEN__
          // The browser needs a fresh user gesture after the asynchronous encoding step.
          prepared = file;
          busy = false;
          co_return;
#endif
        }
        const auto type = kFormats[format];
        const SaveFileOptions options{
            .suggested_name = std::string("diagram.") + type.extension,
            .filter = {.name = "Diagram", .extensions = {type.extension}, .content_types = {type.mime}},
        };
        if ((co_await picker->SaveFileAsync(file->file, options)).saved) toast.Show("Diagram exported");
        prepared = std::shared_ptr<Prepared>{};
      } catch (const std::exception& error) {
        toast.Show(std::string(error.what()));
      }
      busy = false;
    });
  };

  const std::string label = busy ? "Working…" : ready ? std::string("Save ") + kFormats[output->format].label : "Export";
  return Row {
    Glyph(icons::download, Color::White(), 16.F),
    Text(label).Style(Label(13.F, Color::White(), FontWeight::SemiBold)),
    ready || busy ? View{} : Glyph(icons::down, Color::White(), 14.F),
  }.With(
    CrossAlign(CrossAxisAlignment::Center),
    Spacing(7.F),
    Padding(EdgeInsets::Symmetric(13.F, 10.F)),
    Background(enabled ? Color::Rgb(99, 81, 224) : Color::Rgb(140, 143, 164)),
    CornerRadius(9.F),
    PointerCursor(PointerCursorKind::Hand),
    Semantics{.role = SemanticRole::Button, .label = label},
    Enabled{enabled},
    target
  ).OnClick([=] {
    if (ready) {
      save(output->format);
      return;
    }
    menu.Show(target, {
      MenuItem("SVG", [save] { save(0); }),
      MenuItem("PNG  ·  2×", [save] { save(1); }),
      MenuItem("JPEG  ·  2×", [save] { save(2); }),
    });
  }).Key("export");
}

[[huxerui::composable]] View Toolbar(State<bool> dark, std::size_t sample, bool plant,
                                   std::function<void(std::size_t, bool)> load, DiagramLayout layout) {
  const auto& c = UseTheme().colors;
  const bool wide = UseViewportClass() == ViewportClass::Expanded;
  struct Sample {
    ImageResource icon;
    const char* name;
  };
  const std::array samples{
    Sample{icons::flow, "Flowchart"},
    Sample{icons::sequence, "Sequence"},
    Sample{icons::model, "Class"},
    Sample{icons::state, "State"},
    Sample{icons::entity, "Entity relationship"},
    Sample{icons::usecase, "Use case"},
    Sample{icons::mindmap, "Mind map"},
    Sample{icons::architecture, "Architecture"},
    Sample{icons::gantt, "Gantt"},
    Sample{icons::requirement, "Requirement"},
    Sample{icons::swimlane, "Swimlane"},
    Sample{icons::flow, "Activity"},
    Sample{icons::architecture, "Component"},
  };
  static_assert(samples.size() == kSamples.size() + 2);
  std::vector<Sample> choices;
  if (plant) {
    for (auto& item : kPlantSamples) choices.push_back(samples[item.family]);
  } else {
    choices.assign(samples.begin(), samples.begin() + kSamples.size());
  }
  auto languages = Select(std::array{"Mermaid", "PlantUML"}, plant ? 1U : 0U, [c](const char* name) {
    return Text(name).Style(Label(14.F, c.on_surface, FontWeight::SemiBold));
  })
    .OnChanged([=](std::size_t index) {
      if (plant == (index == 1)) return;
      if (plant) {
        const auto family = kPlantSamples[sample].family;
        load(family < kSamples.size() ? family : 1, false);
      } else {
        const auto match = std::find_if(kPlantSamples.begin(), kPlantSamples.end(),
                                        [sample](auto& item) { return item.family == sample; });
        load(match == kPlantSamples.end() ? 0 : static_cast<std::size_t>(match - kPlantSamples.begin()), true);
      }
    })
    .Key("language");
  auto picker = Select(choices, sample, [c](const Sample& item) {
    return Row {
      Glyph(item.icon, c.primary),
      Text(item.name).Style(Label(14.F, c.on_surface, FontWeight::SemiBold)),
    }.With(
      CrossAlign(CrossAxisAlignment::Center),
      Spacing(9.F),
      Semantics{.label = item.name}
    );
  })
    .OnChanged([=](std::size_t index) { load(index, plant); })
    .Key("samples");
  auto inputs = Row {
    std::move(languages).With(Frame{.width = 124.F}),
    std::move(picker).With(Grow()),
  }.With(Spacing(8.F), CrossAlign(CrossAxisAlignment::Center));
  return Column {
    Row {
      Image(icons::brand).With(Frame{.width = 36.F, .height = 36.F}),
      Text("Lib-Diagram").Style(Label(wide ? 19.F : 17.F, c.on_surface, FontWeight::Bold)),
      Spacer(),
      wide ? std::move(inputs).With(Frame{.width = 370.F}) : View{},
      wide ? Spacer() : View{},
      IconButton(dark ? icons::sun : icons::moon, "Toggle theme")
        .OnClick([dark] { dark = !dark; })
        .With(Tooltip(dark ? "Light theme" : "Dark theme"))
        .Key("dark"),
      ExportButton(layout),
    }.With(CrossAlign(CrossAxisAlignment::Center), Spacing(8.F)),
    wide ? View{} : std::move(inputs),
  }.With(
    CrossAlign(CrossAxisAlignment::Stretch),
    Spacing(12.F),
    Padding(EdgeInsets::Symmetric(wide ? 24.F : 14.F, wide ? 15.F : 12.F)),
    Background(c.surface)
  );
}

// Color statement prefixes and connectors without interpreting or rewriting the source.
AttributedText SourceLine(std::string_view line, const ColorScheme& c) {
  const auto start = line.find_first_not_of(" \t");
  if (start == line.npos) return AttributedText(" ");
  if (line.substr(start).starts_with("%%") || line[start] == '\'') {
    return AttributedText{TextSpan(std::string(line)).Style({.foreground = c.on_surface_variant})};
  }
  const auto end = std::min(line.find_first_of(" \t[({-:", start), line.size());
  const auto arrow = line.find_first_of("-:<", end);
  const auto tail = arrow == line.npos ? line.npos : line.find_first_not_of("-:<>.+", arrow);
  std::vector<TextSpan> spans;
  spans.push_back(TextSpan(std::string(line.substr(0, end)))
    .Style({.font_weight = FontWeight::SemiBold, .foreground = c.primary}));
  spans.emplace_back(std::string(line.substr(end, arrow - end)));
  if (arrow != line.npos) {
    spans.push_back(TextSpan(std::string(line.substr(arrow, tail - arrow))).Style({.foreground = c.secondary}));
    if (tail != line.npos) spans.emplace_back(std::string(line.substr(tail)));
  }
  return AttributedText(spans);
}

struct Inspector {
  DiagramLayout layout;
  DiagramController controller;
  State<std::optional<DiagramElementKey>> selection;

  void Locate(const DiagramElement& element) const {
    const DiagramElementKey key{element.kind, element.id};
    selection = key;
    controller.FocusElement(key);
  }

  void Clear() const {
    selection = std::nullopt;
    controller.ResetView();
  }

  std::size_t SelectedIndex() const {
    const auto elements = layout.Elements();
    if (selection->has_value()) {
      for (std::size_t i = 0; i < elements.size(); ++i) {
        const auto& e = elements[i];
        if (e.kind == selection->value().kind && e.id == selection->value().id) return i;
      }
    }
    return elements.size();
  }
};

std::string ElementLabel(const DiagramElement& element) {
  if (element.label.empty() || element.label == element.id) return element.id;
  return element.label + "  ·  " + element.id;
}

struct Statement {
  std::size_t begin, end;
  std::vector<std::size_t> matches;
};

struct SourceRow {
  std::string text;
  std::size_t number;
  std::vector<Statement> statements;
  bool active = false;
};

[[huxerui::composable]] View SourceEntry(SourceRow line, Inspector inspector) {
  const auto& c = UseTheme().colors;
  const auto menu = UseMenu();
  const auto anchor = UseViewHandle();
  auto activate = [inspector, menu, anchor](const Statement& statement) {
    const auto elements = inspector.layout.Elements();
    if (statement.matches.size() == 1) {
      inspector.Locate(elements[statement.matches.front()]);
      return;
    }
    std::vector<MenuEntry> entries;
    for (auto i : statement.matches) {
      entries.emplace_back(MenuItem(ElementLabel(elements[i]), [inspector, i] {
        inspector.Locate(inspector.layout.Elements()[i]);
      }));
    }
    menu.Show(anchor, std::move(entries));
  };
  auto source = SourceLine(line.text, c);
  View content;
  if (line.statements.size() > 1) {
    // The parser counts UTF-8 bytes, while attributed text links use UTF-16 offsets.
    std::vector<TextLinkRange> links;
    for (const auto& statement : line.statements) {
      const auto start = AttributedText(line.text.substr(0, statement.begin)).Length();
      const auto end = AttributedText(line.text.substr(0, statement.end)).Length();
      links.push_back({{start, end}, Uri("diagram:statement/" + std::to_string(links.size()))});
    }
    auto styles = source.StyleRanges();
    source = AttributedText::FromRanges(line.text, {styles.begin(), styles.end()}, links);
    content = Text(source)
      .Style({Font::Monospace(14.F), c.on_surface})
      .On<TextEvents::LinkActivated>([links, activate, statements = line.statements](const TextLinkActivation& link) {
        for (std::size_t i = 0; i < links.size(); ++i)
          if (links[i].range == link.range) activate(statements[i]);
      });
  } else {
    content = Text(source).Style({Font::Monospace(14.F), c.on_surface});
  }
  auto row = Row {
    Text(std::to_string(line.number))
      .Style({Font::Monospace(13.F), line.active ? c.primary : c.on_surface_variant})
      .Align(TextAlign::Trailing)
      .With(Frame{.width = 26.F}),
    std::move(content).With(Grow()),
  }.With(
    CrossAlign(CrossAxisAlignment::Start),
    Spacing(14.F),
    Padding(EdgeInsets::Symmetric(10.F, 5.F)),
    Background(line.active ? c.primary_container : Color::Transparent()),
    anchor
  );
  if (line.statements.size() != 1) return row;
  return std::move(row)
    .With(PointerCursor(PointerCursorKind::Hand))
    .OnClick([activate, statement = std::move(line.statements.front())] { activate(statement); })
    .Key("source-" + std::to_string(line.number));
}

[[huxerui::composable]] View SourceListing(std::string text, Inspector inspector) {
  const auto scroll = UseScrollController();
  const auto elements = inspector.layout.Elements();
  const auto current = inspector.SelectedIndex();
  std::vector<SourceRow> lines;
  std::size_t first = 0;
  for (std::size_t start = 0;;) {
    const auto end = text.find('\n', start);
    SourceRow line{text.substr(start, end - start), lines.size() + 1, {}};
    for (std::size_t i = 0; i < elements.size(); ++i) {
      const auto range = elements[i].source_range;
      if (range.end <= start || range.begin >= end) continue;
      if (i == current) {
        line.active = true;
        if (range.begin >= start) first = lines.size();
      }
      const auto left = std::max(start, range.begin) - start;
      const auto right = std::min(end, range.end) - start;
      if (left >= right) continue;
      auto& parts = line.statements;
      const auto part = std::find_if(parts.begin(), parts.end(), [&](const Statement& s) {
        return s.begin < right && left < s.end;
      });
      if (part == parts.end()) parts.push_back({left, right, {i}});
      else if (part->begin == left && part->end == right) part->matches.push_back(i);
      else if (right - left < part->end - part->begin) *part = {left, right, {i}};
    }
    std::sort(line.statements.begin(), line.statements.end(),
              [](const Statement& a, const Statement& b) { return a.begin < b.begin; });
    lines.push_back(std::move(line));
    if (end == text.npos) break;
    start = end + 1;
  }
  Lifecycle([scroll, first] { scroll.ScrollToItem(first, ScrollAlignment::Center); }, first);
  return VirtualList(std::move(lines), [inspector](const SourceRow& row) {
    return SourceEntry(row, inspector);
  }).EstimatedItemExtent(28.F).Controller(scroll);
}

[[huxerui::composable]] View SourcePanel(State<TextEditingValue> input, Inspector inspector,
                                       State<bool> editing, DiagramLanguage language, std::function<void()> reset) {
  const auto title = language == DiagramLanguage::PlantUml ? "PlantUML source" : "Mermaid source";
  const bool valid = !inspector.layout.Empty();
  const auto& c = UseTheme().colors;
  const auto& text = input->text;
  const auto count = std::count(text.begin(), text.end(), '\n') + 1;
  const auto focus = UseViewHandle();
  Lifecycle([focus, editing] {
    if (editing) focus.RequestFocus();
  }, editing);
  const auto toggle = [editing] { editing = !editing; };
  View body;
  if (editing) {
    body = TextField(input)
      .Label(title)
      .LineLimits(TextFieldLineLimits::MultiLine(4, 16))
      .VerticalAlign(TextVerticalAlign::Top)
      .OnChanged([input, inspector](const TextEditingValue& value) {
        if (input->text != value.text) inspector.Clear();
        input = value;
      })
      .With(focus)
      .Key("editor");
  } else {
    // Keep large pastes in one text layout instead of allocating a view per line.
    View listing = count > 200 || text.size() > 16384
        ? ScrollView(Text(text).Style({Font::Monospace(14.F), c.on_surface}).With(Padding(16.F)))
        : SourceListing(text, inspector);
    body = std::move(listing).Key("listing");
  }

  auto heading = Row {
    Glyph(icons::code, c.primary),
    Text(title).Style(Label(15.F, c.on_surface, FontWeight::SemiBold)),
    Spacer(),
    IconButton(icons::reset, "Reset source")
      .OnClick(reset)
      .With(Tooltip("Reset source"))
      .Key("reset"),
    Row {
      Glyph(editing ? icons::check : icons::edit, c.primary, 14.F),
      Text(editing ? "Done" : "Edit").Style(Label(13.F, c.primary, FontWeight::SemiBold)),
    }.With(
      Spacing(6.F),
      Padding(EdgeInsets::Symmetric(10.F, 7.F)),
      CrossAlign(CrossAxisAlignment::Center),
      Background(c.primary_container),
      CornerRadius(7.F),
      PointerCursor(PointerCursorKind::Hand),
      Semantics{.role = SemanticRole::Button, .label = editing ? "Done" : "Edit source"}
    ).OnClick(toggle).Key("edit"),
  }.With(
    Spacing(8.F),
    CrossAlign(CrossAxisAlignment::Center),
    Padding(EdgeInsets::Symmetric(16.F, 7.F))
  );
  auto footer = Row {
    Row {}.With(Frame{.width = 7.F, .height = 7.F}, Background(valid ? c.secondary : c.error), CornerRadius(4.F)),
    Text(valid ? "Valid syntax" : "Check syntax").Style(Label(12.F, valid ? c.secondary : c.error)),
    Spacer(),
    Text::Format("{} {}", count, count == 1 ? "line" : "lines").Style(Label(12.F, c.on_surface_variant)),
  }.With(
    Spacing(7.F),
    CrossAlign(CrossAxisAlignment::Center),
    Padding(EdgeInsets::Symmetric(16.F, 12.F))
  );
  return Panel(std::move(heading), std::move(body), std::move(footer), c).Key("source");
}

DiagramLayoutMode EnhancedMode(const DiagramDocument& document) {
  if (SupportsLayoutMode(document, DiagramLayoutMode::Adaptive)) return DiagramLayoutMode::Adaptive;
  if (SupportsLayoutMode(document, DiagramLayoutMode::Orthogonal)) return DiagramLayoutMode::Orthogonal;
  return DiagramLayoutMode::Classic;
}

[[huxerui::composable]] View PreviewPanel(Inspector inspector, std::string error, State<bool> expanded,
                                         State<bool> enhanced, State<bool> layered) {
  const auto& layout = inspector.layout;
  const auto& controller = inspector.controller;
  const auto selected = inspector.selection;
  auto related = UseState(true);
  const auto& c = UseTheme().colors;
  auto grid = UseState(true);
  View heading = Row {
    Glyph(icons::preview, c.primary, 19.F),
    Text("Preview").Style(Label(15.F, c.on_surface, FontWeight::SemiBold)),
    Spacer(),
    IconButton(icons::related, "Highlight related elements")
      .OnClick([related] { related = !related; })
      .With(Background(related ? c.primary_container : Color::Transparent()), CornerRadius(8.F),
            Tooltip("Highlight related elements"))
      .Key("related"),
    IconButton(icons::grid, "Toggle grid")
      .OnClick([grid] { grid = !grid; })
      .With(Background(grid ? c.primary_container : Color::Transparent()), CornerRadius(8.F), Tooltip("Toggle grid"))
      .Key("grid"),
    IconButton(expanded ? icons::collapse : icons::expand, "Toggle expanded preview")
      .OnClick([expanded] { expanded = !expanded; })
      .With(Tooltip(expanded ? "Show source" : "Expand preview"))
      .Key("expand"),
  }.With(
    Spacing(8.F),
    CrossAlign(CrossAxisAlignment::Center),
    Padding(EdgeInsets::Symmetric(16.F, 7.F))
  );

  const auto mode = EnhancedMode(layout.Document());
  const bool canLayout = mode != DiagramLayoutMode::Classic;
  const bool canStyle = SupportsAppearance(layout.Document(), DiagramAppearance::Layered);
  if (canLayout || canStyle) {
    const auto family = layout.Document().Type();
    const bool tracks = family == DiagramType::Swimlane || family == DiagramType::Activity ||
                        family == DiagramType::Architecture;
    const bool adaptive = mode == DiagramLayoutMode::Adaptive;
    const auto hint = family == DiagramType::Gantt ? "Show task dependencies and fit date labels"
                      : family == DiagramType::MindMap ? "Balance branches and wrap long topics"
                      : family == DiagramType::Sequence ? "Fit message groups and separate activations"
                      : family == DiagramType::Architecture ? "Separate shared ports and avoid service labels"
                      : tracks ? "Separate branches, handoffs and returns"
                               : "Route connections horizontally and vertically";
    heading = Column {
      std::move(heading),
      Row {
        Switch(adaptive ? "Adaptive" : tracks ? "Optimize routes" : "Orthogonal", enhanced)
          .OnChanged([enhanced, controller, family, selected](bool enabled) {
            if (!enabled && family == DiagramType::Gantt && selected->has_value() &&
                selected->value().kind == DiagramElementKind::Edge)
              selected = std::nullopt;
            enhanced = enabled;
            controller.ResetView();
          })
          .With(Enabled{canLayout}, Tooltip(hint))
          .Key("layout-mode"),
        Switch("Layered", layered)
          .OnChanged([layered](bool enabled) { layered = enabled; })
          .With(Enabled{canStyle}, Tooltip("Emphasize node roles and headers"))
          .Key("layered"),
      }.With(
        Spacing(16.F),
        Padding(EdgeInsets{.right = 16.F, .bottom = 8.F, .left = 16.F}),
        CrossAlign(CrossAxisAlignment::Center)
      ),
    }.With(CrossAlign(CrossAxisAlignment::Stretch));
  }

  View diagram;
  if (layout.Empty()) {
    diagram = Text(std::move(error))
      .Align(TextAlign::Center)
      .With(Foreground(c.error), Padding(20.F))
      .Key("diagnostic");
  } else {
    diagram = Diagram(layout)
      .Zoomable()
      .Controller(controller)
      .Selection(selected)
      .HighlightRelated(related)
      .OnSelectionRequested([selected](std::optional<DiagramElementKey> key) { selected = std::move(key); })
      .Key("diagram");
  }
  const bool visible = grid;
  auto body = Stack {
    Canvas([visible, dot = c.outline](PaintContext& context, Size size) {
      if (!visible) return;
      for (float y = 10.F; y < size.height; y += 20.F)
        for (float x = 10.F; x < size.width; x += 20.F)
          context.DrawCircle({x, y}, 1.F, dot);
    }),
    Stack {std::move(diagram)}.With(Align(HorizontalAlignment::Center, VerticalAlignment::Center)),
  }.With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch), ClipChildren());
  const auto elements = layout.Elements();
  const auto current = inspector.SelectedIndex();
  std::vector<std::string> options{"Select element"};
  for (const auto& element : elements) options.push_back(ElementLabel(element));
  auto chooser = Row {
    Select(std::move(options), current < elements.size() ? current + 1 : 0, [c](const std::string& label) {
      return Text(label).Style(Label(13.F, c.on_surface)).LineLimit(1).Overflow(TextOverflow::Ellipsis);
    })
      .OnChanged([inspector](std::size_t index) {
        if (index) inspector.Locate(inspector.layout.Elements()[index - 1]);
        else inspector.selection = std::nullopt;
      })
      .With(Grow(), Enabled{!layout.Empty()})
      .Key("elements"),
    IconButton(icons::locate, "Locate selection")
      .OnClick([selected, controller] {
        if (selected->has_value()) controller.FocusElement(selected->value());
      })
      .With(Enabled{current < elements.size()}, Tooltip("Locate selection"))
      .Key("locate"),
  }.With(CrossAlign(CrossAxisAlignment::Center), Spacing(4.F));
  auto zoom = Row {
    IconButton(icons::minus, "Zoom out")
      .OnClick([controller] { controller.ZoomBy(0.8F); })
      .With(Enabled{!layout.Empty() && controller.Zoom() > 1.F}, Tooltip("Zoom out"))
      .Key("zoom-out"),
    Text::Format("{}%", std::lround(controller.Zoom() * 100))
      .Style({Font::Monospace(12.F), c.on_surface})
      .Align(TextAlign::Center)
      .With(Frame{.width = 44.F}),
    IconButton(icons::plus, "Zoom in")
      .OnClick([controller] { controller.ZoomBy(1.25F); })
      .With(Enabled{!layout.Empty() && controller.Zoom() < 12.F}, Tooltip("Zoom in"))
      .Key("zoom-in"),
    IconButton(icons::fit, "Reset view")
      .OnClick([controller] { controller.ResetView(); })
      .With(Enabled{!layout.Empty()}, Tooltip("Reset view"))
      .Key("fit"),
  }.With(
    Spacing(3.F),
    CrossAlign(CrossAxisAlignment::Center)
  );
  View footer;
  if (UseViewportClass() == ViewportClass::Expanded) {
    footer = Row {
      std::move(chooser).With(Grow()),
      std::move(zoom),
    }.With(Spacing(8.F), CrossAlign(CrossAxisAlignment::Center));
  } else {
    footer = Column {
      std::move(chooser),
      std::move(zoom),
    }.With(CrossAlign(CrossAxisAlignment::Center));
  }
  return Panel(std::move(heading), std::move(body),
               std::move(footer).With(Padding(EdgeInsets::Symmetric(12.F, 5.F))), c);
}

[[huxerui::composable]] View Editor(State<bool> dark) {
  const auto& theme = UseTheme();
  const auto& c = theme.colors;
  const bool wide = UseViewportClass() == ViewportClass::Expanded;
  auto sample = UseState(std::size_t{0});
  auto plant = UseState(false);
  auto input = UseState(TextEditingValue{.text = std::string(kSamples[0])});
  auto selected = UseState(std::optional<DiagramElementKey>{});
  const auto controller = UseDiagramController();
  auto editing = UseState(false);
  auto expanded = UseState(false);
  auto enhanced = UseState(true);
  auto layered = UseState(true);
  auto cache = UseState(std::make_shared<DiagramCache>(4));
  const std::shared_ptr<DiagramCache> diagrams = cache;
  auto palette = DiagramPalette::FromTheme(theme);
  palette.node_fill = c.primary_container;
  palette.node_border = dark ? c.primary : Color::Rgb(123, 106, 223);
  palette.edge = c.on_surface_variant;
  palette.edge_label = c.on_surface;
  const auto language = plant ? DiagramLanguage::PlantUml : DiagramLanguage::Mermaid;
  const auto doc = diagrams->Parse(input->text, {.language = language});
  const auto result = diagrams->Layout(doc, {
    .font_size = 16.F,
    .node_spacing = 72.F,
    .rank_spacing = doc.Type() == DiagramType::Class || doc.Type() == DiagramType::EntityRelationship ? 84.F : 54.F,
    .font_family = theme.typography.family,
    .palette = palette,
    .locale = std::string(UseEnvironment<Locale>().LanguageTag()),
    .layout_mode = enhanced ? EnhancedMode(doc) : DiagramLayoutMode::Classic,
    .appearance = layered ? DiagramAppearance::Layered : DiagramAppearance::Classic,
    .edge_corner_radius = 8.F,
  }, &UseTextMeasurer());
  const auto layout = result.Succeeded() ? result.Value() : DiagramLayout{};
  const Inspector inspector{layout, controller, selected};
  const auto load = [=](std::size_t index, bool uml) {
    const auto source = uml ? kPlantSamples[index].source : kSamples[index];
    sample = index;
    plant = uml;
    input = TextEditingValue{.text = std::string(source)};
    inspector.Clear();
    editing = false;
  };
  auto canvas = PreviewPanel(inspector, result.Succeeded() ? "" : result.Error().message,
                             expanded, enhanced, layered);
  View content;
  if (expanded) {
    content = std::move(canvas);
  } else {
    auto source = SourcePanel(input, inspector, editing, language, [=] { load(sample, plant); });
    if (wide) {
      content = Row {
        std::move(source).With(Grow(0.38F)),
        std::move(canvas).With(Grow(0.62F)),
      }.With(Spacing(18.F), CrossAlign(CrossAxisAlignment::Stretch));
    } else if (editing) {
      // Give the editor the remaining viewport when the software keyboard opens.
      content = std::move(source);
    } else {
      content = ScrollView(
        Column {
          std::move(canvas).With(Frame{.height = 504.F}),
          std::move(source).With(Frame{.height = 398.F}),
        }.With(Spacing(14.F), CrossAlign(CrossAxisAlignment::Stretch))
      ).FillViewport();
    }
  }

  auto picker = UseEnvironment<SelectStyle>();
  picker.background = c.surface;
  picker.popup_surface.background = c.surface;
  picker.foreground = c.on_surface;
  picker.indicator = c.on_surface_variant;
  picker.border = Border{c.outline};
  picker.active_item_background = picker.selected_item_background = c.primary_container;
  picker.maximum_popup_height = 520.F;
  return ProvideEnvironment(
    picker,
    Column {
      Toolbar(dark, sample, plant, load, layout),
      Rule(c.outline),
      Column {std::move(content).With(Grow())}
        .With(Grow(), Padding(wide ? 22.F : 12.F), CrossAlign(CrossAxisAlignment::Stretch)),
    }.With(Background(c.background), CrossAlign(CrossAxisAlignment::Stretch))
  );
}

} // namespace

[[huxerui::composable]] View Workspace() {
  auto dark = UseState(false);
  return Theme {PreviewTheme(dark), Editor(dark)};
}

} // namespace preview
