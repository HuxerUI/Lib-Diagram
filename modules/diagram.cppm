module;

#include <huxerui/diagram.h>

export module huxerui.diagram;

export import huxerui;

export namespace huxerui::diagram {
  using huxerui::diagram::DiagramAppearance;
  using huxerui::diagram::Diagram;
  using huxerui::diagram::DiagramCache;
  using huxerui::diagram::DiagramController;
  using huxerui::diagram::DiagramDiagnostic;
  using huxerui::diagram::DiagramDiagnosticSeverity;
  using huxerui::diagram::DiagramDocument;
  using huxerui::diagram::DiagramElement;
  using huxerui::diagram::DiagramElementKey;
  using huxerui::diagram::DiagramElementKind;
  using huxerui::diagram::DiagramErrorCode;
  using huxerui::diagram::DiagramErrorMode;
  using huxerui::diagram::DiagramLanguage;
  using huxerui::diagram::DiagramLayout;
  using huxerui::diagram::DiagramLayoutMode;
  using huxerui::diagram::DiagramLayoutOptions;
  using huxerui::diagram::DiagramOverflow;
  using huxerui::diagram::DiagramPalette;
  using huxerui::diagram::DiagramParseOptions;
  using huxerui::diagram::DiagramSourceRange;
  using huxerui::diagram::DiagramStyle;
  using huxerui::diagram::DiagramSvgOptions;
  using huxerui::diagram::DiagramType;
  using huxerui::diagram::LayoutDiagram;
  using huxerui::diagram::ParseDiagram;
  using huxerui::diagram::ParseMermaid;
  using huxerui::diagram::ParsePlantUml;
  using huxerui::diagram::SupportsAppearance;
  using huxerui::diagram::SupportsLayoutMode;
  using huxerui::diagram::UseDiagramController;
}
