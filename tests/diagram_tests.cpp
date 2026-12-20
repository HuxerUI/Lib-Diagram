#include <huxerui/diagram.h>
#include <huxerui/huxerui.h>
#include <huxerui/testing/ui_test.h>

#include "../src/scene.h"
#include "preview.h"
#include "samples.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

using namespace huxerui;
using namespace huxerui::diagram;
using huxerui::testing::UiSelector;
using huxerui::testing::UiTest;

namespace {

void Check(bool ok, std::string_view why) {
  if (!ok) throw std::runtime_error(std::string(why));
}

#if defined(__ANDROID__)
// An adb shell process has no Activity. Borrow UiTest's reference measurer in composition.
std::function<void(TextMeasurer*)> measure;

[[huxerui::composable]] View MeasureContent() {
  measure(&UseTextMeasurer());
  return Text("Measured");
}

void WithMeasurer(std::function<void(TextMeasurer*)> work) {
  const Application app(MeasureContent, {.show_debug_overlay = false});
  measure = std::move(work);
  try {
    UiTest ui(app);
  } catch (...) {
    measure = {};
    throw;
  }
  measure = {};
}
#else
void WithMeasurer(const std::function<void(TextMeasurer*)>& work) {
  work(nullptr);
}
#endif

DiagramLayout Render(std::string_view text, DiagramLayoutOptions options = {}) {
  const auto doc = ParseDiagram(text);
  DiagramLayout result;
  WithMeasurer([&](TextMeasurer* measurer) {
    auto placed = LayoutDiagram(doc, options, measurer);
    if (!placed.Succeeded()) throw std::runtime_error(placed.Error().message + " in " + std::string(text));
    result = placed.Value();
  });
  const auto size = result.MeasuredSize();
  Check(size.width > 0 && size.height > 0 && !result.Empty(), "Empty output");
  for (const auto& item : result.Elements()) {
    Check(item.source_range.begin < item.source_range.end && item.source_range.end <= text.size(),
          "Missing source range for " + item.id);
    Check(item.bounds.width > 0 && item.bounds.height > 0, "Missing bounds for " + item.id);
  }
  return result;
}

DiagramElement Find(const DiagramLayout& layout, std::string_view id) {
  for (const auto& item : layout.Elements())
    if (item.id == id) return item;
  throw std::runtime_error("Missing element " + std::string(id));
}

Point Middle(Rect r) {
  return {r.x + r.width / 2, r.y + r.height / 2};
}

const huxerui::diagram::detail::HitRegion& EdgeHit(const DiagramLayout& layout, std::size_t index) {
  const auto& scene = huxerui::diagram::detail::LayoutAccess::Get(layout);
  for (std::size_t i = 0; i < scene.elements.size(); ++i)
    if (scene.elements[i].id == "edge:" + std::to_string(index)) return scene.hits[i];
  throw std::runtime_error("Missing edge geometry");
}

void GraphCapabilities() {
  auto check = [](std::string_view source) {
    const auto doc = ParseDiagram(source);
    const auto type = doc.Type();
    const bool adaptive = type == DiagramType::Gantt || type == DiagramType::Sequence || type == DiagramType::MindMap;
    Check(SupportsLayoutMode(type, DiagramLayoutMode::Classic) &&
              SupportsAppearance(doc, DiagramAppearance::Classic), "Classic diagram capabilities");
    Check(SupportsLayoutMode(doc, DiagramLayoutMode::Orthogonal) == !adaptive &&
              SupportsLayoutMode(type, DiagramLayoutMode::Orthogonal) == !adaptive &&
              SupportsLayoutMode(doc, DiagramLayoutMode::Adaptive) == adaptive &&
              SupportsLayoutMode(type, DiagramLayoutMode::Adaptive) == adaptive &&
              SupportsAppearance(doc, DiagramAppearance::Layered) &&
              SupportsAppearance(type, DiagramAppearance::Layered), "Layout capabilities");
  };
  for (const auto source : preview::kSamples) check(source);
  for (const auto& sample : preview::kPlantSamples) check(sample.source);
  Check(!SupportsAppearance(DiagramType::Unknown, DiagramAppearance::Classic) &&
            !SupportsLayoutMode(DiagramType::Unknown, DiagramLayoutMode::Classic), "Unknown diagram type");
  for (const auto& doc : {DiagramDocument{}, ParseDiagram("flowchart LR\nA -->")})
    Check(!SupportsLayoutMode(doc, DiagramLayoutMode::Classic) &&
              !SupportsLayoutMode(doc, DiagramLayoutMode::Adaptive) &&
              !SupportsAppearance(doc, DiagramAppearance::Layered), "Invalid document capabilities");
  const auto flow = preview::kSamples[0];
  Check(!SupportsLayoutMode(DiagramType::Flowchart, DiagramLayoutMode::Adaptive) &&
            Render(flow, {.layout_mode = DiagramLayoutMode::Adaptive}).ToSvg() == Render(flow).ToSvg(),
        "Adaptive preserves classic geometry on graphs");
}

void ConnectorGeometry() {
  using huxerui::diagram::detail::FinishConnector;
  const std::vector<Point> path{{0, 0}, {12, 0}, {12, 0}, {40, 0}, {40, 35}};
  const auto sharp = FinishConnector(path, {.edge_corner_radius = 0});
  Check(sharp == std::vector<Point>{{0, 0}, {40, 0}, {40, 35}}, "Merge straight connector segments");
  const auto curve = FinishConnector(path, {.edge_corner_radius = 1000}, 24.F);
  Check(curve.size() > sharp.size() && curve.front() == path.front() && curve.back() == path.back() &&
            curve[1].x >= 24 && curve[curve.size() - 2].y <= 11, "Limit rounding near endpoint markers");
  const std::vector<Point> turn{{10, 0}, {10, 15}, {10, 0}};
  Check(FinishConnector(turn, {.edge_corner_radius = 0}) == turn, "Preserve a reversed segment");
}

void OrthogonalFlow() {
  DiagramLayoutOptions options{.layout_mode = DiagramLayoutMode::Orthogonal, .edge_corner_radius = 0};
  for (std::string dir : {"LR", "RL", "TB", "BT"}) {
    const auto source = "flowchart " + dir + R"(
      Draft([Draft]) --> Review{Review}
      Review -->|Approved| Publish([Publish])
      Review -->|Changes| Edit[Edit]
      Edit --> Review)";
    const auto graph = Render(source, options);
    Check(graph.ToSvg() == Render(source, options).ToSvg(), "Repeatable flow routing");
    for (int i = 0; i < 4; ++i) {
      const auto& line = EdgeHit(graph, i).line;
      for (std::size_t j = 1; j < line.size(); ++j) {
        const auto d = line[j] - line[j - 1];
        Check(std::abs(d.x) < .01F || std::abs(d.y) < .01F, "Axis-aligned connection");
      }
    }
    const auto& back = EdgeHit(graph, 3).line;
    Check(back.size() >= 4 && back.front() != EdgeHit(graph, 2).line.back(), "Separate return track");
    Check(EdgeHit(graph, 1).line.front() != EdgeHit(graph, 2).line.front(), "Distinct decision exits");
    const auto hit = graph.HitTest((back[1] + back[2]) / 2);
    Check(hit && hit->id == "edge:3", "Return track hit");
    auto rounded = options;
    rounded.edge_corner_radius = 1000.F;
    const auto smooth = Render(source, rounded);
    const auto& bend = EdgeHit(smooth, 3).line;
    Check(bend.size() > back.size(), "Round the return bends");
    const auto corner = smooth.HitTest(bend[3]);
    Check(corner && corner->id == "edge:3", "Rounded bend hit");
  }
  const auto loops = Render("graph LR; A --> B; A --> B; B --> B; B --> B", options);
  Check(EdgeHit(loops, 0).line != EdgeHit(loops, 1).line && EdgeHit(loops, 2).line != EdgeHit(loops, 3).line,
        "Separate parallel edges and loops");
  const auto bypass = Render("graph LR; A --> B; B --> C; A --> C", options);
  const auto middle = Find(bypass, "B").bounds;
  const auto& path = EdgeHit(bypass, 2).line;
  for (std::size_t i = 1; i < path.size(); ++i)
    for (int step = 0; step <= 16; ++step)
      Check(!middle.Contains(path[i - 1] + (path[i] - path[i - 1]) * (step / 16.F)), "Avoid intermediate node");
  Render("flowchart TD\nsubgraph s [Nested]\nA --> B\nend\nB --> C\nC --> A", options);
  const auto seq = "sequenceDiagram\nA->>B: hello";
  Check(Render(seq, options).ToSvg() == Render(seq).ToSvg(), "Preserve specialized layout");
  try {
    Diagram("graph LR; A --> B").EdgeCornerRadius(-1);
    Check(false, "Negative radius accepted");
  } catch (const std::invalid_argument&) {
  }
}

void RoutedLabels() {
  const DiagramLayoutOptions options{.layout_mode = DiagramLayoutMode::Orthogonal};
  const auto classes = Render(preview::kSamples[2], options);
  const auto width = Find(classes, "Catalog").bounds.width;
  Check(Find(classes, "Book").bounds.width == width && Find(classes, "Ebook").bounds.width == width,
        "Align a short class chain");
  const auto& hit = EdgeHit(classes, 0);
  Check(hit.line.size() == 2 && hit.label.x > hit.line.front().x, "Relationship name beside connector");
  for (const auto& box : hit.multiplicity) {
    Check(!box.IsEmpty() && box.x + box.width < hit.line.front().x, "Multiplicity opposite name");
    const auto item = classes.HitTest(Middle(box));
    Check(item && item->id == "edge:0", "Multiplicity hit");
  }
  const auto flow = Render("flowchart LR; A -->|提交审核| B; B -->|Published| C", options);
  for (int i : {0, 1}) {
    const auto& edge = EdgeHit(flow, i);
    const auto item = flow.HitTest(Middle(edge.label));
    Check(item && item->id == "edge:" + std::to_string(i) &&
              edge.label.y + edge.label.height < edge.line.front().y, "Detached flow caption hit");
  }
  const auto wide = Render("classDiagram\nclass A {\n +aVeryLongFunctionNameThatNeedsSpace()\n}\nA --> B", options);
  Check(Find(wide, "A").bounds.width > Find(wide, "B").bounds.width, "Limit class expansion");
  Render("@startuml\nclass Parent\nclass Child\nParent \"1\" o-- \"0..*\" Child : contains\n@enduml", options);
}

void Languages() {
  const auto flow = "flowchart TD\nA --> B";
  const auto uml = "\xEF\xBB\xBF ' comment\r\n/'multi\r\nline'/\r\n @startuml sample\r\n@enduml";
  Check(DiagramDocument{}.Language() == DiagramLanguage::Auto, "Default language");
  Check(ParseDiagram(flow).Language() == DiagramLanguage::Mermaid, "Mermaid detection");
  Check(!ParseMermaid(flow, {.language = DiagramLanguage::PlantUml}).HasErrors(), "Explicit Mermaid");
  const auto empty = ParseDiagram(uml);
  Check(empty.Language() == DiagramLanguage::PlantUml && empty.HasErrors() &&
            empty.Diagnostics().back().code == DiagramErrorCode::EmptyDiagram, "PlantUML detection");
  Check(ParsePlantUml("", {.language = DiagramLanguage::Mermaid}).Language() == DiagramLanguage::PlantUml,
        "Explicit PlantUML");
  DiagramCache cache;
  const auto original = cache.Parse(flow);
  const auto other = cache.Parse(flow, {.language = DiagramLanguage::PlantUml});
  Check(original != other && other.HasErrors() && cache.Parse(flow) == original, "Language-aware cache");
  for (auto source : {"@startuml\nA -> B", "@startuml\n@enduml\n@startuml\n@enduml", "@startuml\n/'"}) {
    const auto doc = ParseDiagram(source);
    Check(doc.HasErrors() && doc.Diagnostics().back().code == DiagramErrorCode::InvalidSyntax, "PlantUML block");
  }
  for (auto directive : {"!include local.puml", "!includeurl https://example.org/schema", "!define COLOR blue"}) {
    const auto doc = ParseDiagram(std::string("@startuml\n  ") + directive + "\n@enduml");
    const auto& error = doc.Diagnostics().back();
    Check(doc.HasErrors() && error.code == DiagramErrorCode::UnsupportedFeature &&
              doc.Source().substr(error.range.begin, error.range.end - error.range.begin) == directive,
          "Preprocessing is rejected at the directive");
  }
  Check(ParsePlantUml(uml, {.max_input_bytes = 2}).Diagnostics().front().code == DiagramErrorCode::InputTooLarge,
        "Input limit precedes dispatch");
  Check(ParsePlantUml("\xff").Diagnostics().front().code == DiagramErrorCode::InvalidUtf8, "PlantUML UTF-8");
}

void Flowcharts() {
  Render(
      "\xEF\xBB\xBF"
      "graph LR; A --> B; style A fill:#123456; B --> C");
  auto flow = Render("%% review\nflowchart LR; A[提交] --> B{Review}; B -->|Yes| C([Done]); B -->|No| A; C --> C");
  Check(flow.Document().Type() == DiagramType::Flowchart, "Flow type");
  Check(flow.Elements().size() == 7, "Flow nodes and edges");
  Check(Find(flow, "A").bounds.x < Find(flow, "C").bounds.x, "LR direction");
  const auto hit = flow.HitTest(Middle(Find(flow, "A").bounds));
  Check(hit && hit->id == "A" && hit->label == "提交", "Node hit");
  Check(!flow.HitTest({-1, -1}), "Hit outside");
  Check(flow.ToSvg().find("Yes") != std::string::npos, "Missing edge label");
  auto nested = Render(R"(graph TB
    subgraph One [Group]
      direction RL
      subgraph Two
        X --> Y
      end
      Z --> Two
    end
    Y --> Out
    Out --> One)");
  Check(Find(nested, "One").bounds.Contains(Middle(Find(nested, "X").bounds)), "Nested group");
  auto grouped = Render("flowchart BT\nA & B --> C & D");
  Check(grouped.Elements().size() == 8, "Expanded edges");
  Check(Find(grouped, "A").bounds.y > Find(grouped, "C").bounds.y, "BT direction");
  auto styled = Render(
      "flowchart RL\n A[\"x <script> & y\"]:::good -.-> B\nclassDef good fill:#12ab34,stroke-width:3px\nclick A "
      "\"unused\"");
  auto svg = styled.ToSvg({.scale = 2});
  Check(svg.find("rgb(18,171,52)") != std::string::npos && svg.find("stroke-dasharray") != std::string::npos,
        "Flow styles");
  Check(svg.find("<script>") == std::string::npos && svg.find("&lt;script&gt; &amp;") != std::string::npos,
        "XML escaping");
  Check(!styled.Document().Diagnostics().empty() && !styled.Document().HasErrors(), "Ignored directive warning");
  Check(Find(styled, "A").bounds.x > Find(styled, "B").bounds.x, "RL direction");
}

void Sequences() {
  const auto block = Render("sequenceDiagram\nparticipant A\nalt Long heading\nA->>A: Wait\nend").ToSvg();
  const auto first = block.find("stroke-dasharray");
  Check(first != std::string::npos && block.find("stroke-dasharray", first + 1) != std::string::npos,
        "Lifeline must leave a gap behind the heading");
  auto layout = Render(R"(sequenceDiagram
    actor C as Client
    participant DB as Storage
    autonumber
    C->>+DB: Read
    alt available
      Note over C,DB: Shared
      loop retry
        DB->>DB: Validate
      end
    else offline
      Note right of DB: Failure
    end
    DB-->>-C: Reply)");
  Check(layout.Document().Type() == DiagramType::Sequence, "Sequence type");
  Check(Find(layout, "C").label == "Client", "Actor alias");
  Check(Find(layout, "note:1").kind == DiagramElementKind::Note, "Sequence note");
  auto self = Find(layout, "message:2");
  Check(self.bounds.height > 12, "Self message");
  auto hit = layout.HitTest({self.bounds.x + 6, self.bounds.y + 5});
  Check(hit && hit->id == self.id, "Path hit");
  auto svg = layout.ToSvg();
  for (auto label : {"1. Read", "2. Validate", "3. Reply", "offline", "Shared", "stroke-dasharray"})
    Check(svg.find(label) != std::string::npos, label);
  Render("sequenceDiagram\nparticipant A\nactivate A\nopt empty\nend\ndeactivate A");
}

void PlantError(std::string_view source, DiagramErrorCode code = DiagramErrorCode::InvalidSyntax,
                DiagramParseOptions options = {}) {
  auto doc = ParsePlantUml(source, options);
  Check(doc.HasErrors() && doc.Diagnostics().back().code == code && !LayoutDiagram(doc).Succeeded(),
        "Unexpected PlantUML diagnostic for " + std::string(source));
}

void PlantCompatibility() {
  const std::string style = "skinparam class {\r\n  BackgroundColor #Snow\r\n  FontName \"A}B\"\r\n}";
  const auto layout = Render("@startuml\r\n" + style + "\r\nclass Document #aLiCeBlUe\r\n@enduml");
  const auto& doc = layout.Document();
  const auto issues = doc.Diagnostics();
  Check(issues.size() == 1 && issues[0].severity == DiagramDiagnosticSeverity::Warning &&
            doc.Source().substr(issues[0].range.begin, issues[0].range.end - issues[0].range.begin) == style,
        "A skipped style has a single diagnostic spanning the full block");
  Check(layout.ToSvg().find("rgb(240,248,255)") != std::string::npos, "Case-insensitive named color");
  for (auto body : {"entity Item\nactor User\nUser -> Item : select", "actor User\nentity Item\nUser -> Item",
                    "entity Item\nUser -> Item : database ||--o{ table"})
    Check(Render(std::string("@startuml\n") + body + "\n@enduml").Document().Type() == DiagramType::Sequence,
          "Entity participant inferred from surrounding messages");
  Check(Render("@startuml\nentity A\nentity B\nA ||--o{ B\n@enduml").Document().Type() ==
            DiagramType::EntityRelationship, "Fieldless entities with cardinality");
  Render("@startuml\nskinparam shadowing false\nskinparam class { BackgroundColor Red }\nclass A\n@enduml");
  PlantError("@startuml\nskinparam node {\nclass A\n@enduml");
  PlantError("skinparam class {\n!include remote\n}\nclass A", DiagramErrorCode::UnsupportedFeature);
  PlantError("skinparam A {\nB {\n}\n}\nclass A", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
}

void PlantSyntax() {
  auto seq = Render("@startuml\nheader Library\ntitle Search\nbox Services #LightBlue\nboundary UI\n"
                    "control API\ncollections Cache\ndatabase DB #ffeecc\nend box\nUI -> API ++ : find\n"
                    "API -> DB ++ : read\nreturn books\nreturn list\nlegend\nInternal\nendlegend\nfooter v1\n@enduml");
  Check(Find(seq, "caption:header").bounds.y < Find(seq, "caption:title").bounds.y &&
            Find(seq, "caption:footer").bounds.y > Find(seq, "caption:legend").bounds.y, "Caption order");
  Check(Find(seq, "box:0").bounds.Contains(Middle(Find(seq, "API").bounds)), "Participant box");
  const auto& rows = huxerui::diagram::detail::DocumentAccess::Get(seq.Document()).sequence.rows;
  Check(rows.size() == 4 && rows[2].dst == 1 && rows[3].dst == 0 && rows[3].src == 1, "Nested return");
  auto classes = Render("@startuml\nhide circle\nhide empty members\nclass A extends B implements X, Y #Pink\n"
                        "interface X\ninterface Y\n@enduml");
  const auto& model = huxerui::diagram::detail::DocumentAccess::Get(classes.Document());
  Check(model.relations.size() == 3 && model.relations[2].dashed && model.graph.nodes[0].compartments.size() == 1,
        "Inline inheritance and hidden empty compartments");
  auto states = Render("@startuml\nstate A <<start>>\nstate B #LightBlue\nB : Ready\nstate H <<history*>>\n"
                       "state Z <<end>>\nA -right-> B\nB -> H\nH -> Z\n@enduml");
  Check(Find(states, "A").bounds.x < Find(states, "B").bounds.x && Find(states, "H").label == "H*",
        "State direction and history");
  auto cases = Render("@startuml\npackage A {\nrectangle B {\nusecase X #SkyBlue\nusecase Y\nX -l-> Y\n}\n}\n"
                      "note left of Y\nOnly once\nend note\n@enduml");
  Check(Find(cases, "X").bounds.x > Find(cases, "Y").bounds.x && cases.ToSvg().find("Only once") != std::string::npos,
        "Nested use cases and notes");
  PlantError("participant A\nreturn unexpected");
  PlantError("box Test\nparticipant X");
  PlantError("title\nMissing end\nclass A");
  PlantError("class A #UnknownColor");
  PlantError("class A implements X, Y", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  PlantError("usecase A\nnote left of A : note", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
}

void PlantLifetimes() {
  const std::string source = "@startuml\nentity Reader\nqueue Jobs\n== Processing ==\nReader -> Jobs : Submit\n"
                             "... waiting ...\ncreate control Worker\nJobs -> Worker : Start\n"
                             "Worker --> Jobs : Done\ndestroy Worker\n@enduml";
  auto layout = Render(source);
  const auto head = Find(layout, "Worker"), end = Find(layout, "destroy:Worker");
  Check(head.bounds.y > Find(layout, "delay:2").bounds.y && head.bounds.y < end.bounds.y &&
            Find(layout, "divider:0").label == "Processing", "Lifeline and separator ordering");
  Check(source.substr(end.source_range.begin, end.source_range.end - end.source_range.begin) == "destroy Worker",
        "Destruction source range");
  const auto hit = layout.HitTest(Middle(head.bounds));
  Check(hit && hit->id == head.id, "Created participant hit");
  auto shortForm = Render("@startuml\nautonumber\nA -> B ** : New\n...\nA -> B !! : Close\n@enduml");
  Check(Find(shortForm, "destroy:B").bounds.y > Find(shortForm, "B").bounds.y &&
            shortForm.ToSvg().find("2. Close") != std::string::npos, "Lifecycle shorthand and numbering");
  Render("@startuml\ncreate B\nA -> B ++ : Call\nreturn Done\ndestroy B\n@enduml");
  PlantError("create A");
  PlantError("create A\nB -> C");
  PlantError("A -> B\ncreate B\nA -> B");
  PlantError("A -> B\ndestroy B\nB -> A");
  PlantError("queue Q\n== Unclosed");
  PlantError("participant A\n...\n== End ==", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
}

void PlantSequences() {
  const auto demo = Render(preview::kPlantSamples[0].source);
  Check(demo.Document().Language() == DiagramLanguage::PlantUml && demo.Document().Type() == DiagramType::Sequence,
        "PlantUML sequence detection");
  Check(Find(demo, "API").label == "Library" && Find(demo, "frame:0").label == "Matches", "Alias and frame");
  const std::string input = "\xef\xbb\xbf' example\r\n@startuml test\r\nactor 用户\r\nparticipant S as \"Server\"\r\n"
                            "autonumber 2 3\r\n用户 -> S ++ : Login; 50%%\r\nS ->> S : Lookup\r\n"
                            "note over 用户,S\r\n  Session\r\n  token\r\nend note\r\n用户 <-- S -- : Done\r\n@enduml";
  auto layout = Render(input);
  Check(Find(layout, "S").label == "Server", "Quoted participant label");
  auto range = Find(layout, "message:0").source_range;
  Check(input.substr(range.begin, range.end - range.begin) == "用户 -> S ++ : Login; 50%%", "Original UTF-8 bytes");
  Check(Find(layout, "note:2").label == "Session\ntoken", "Multiline note");
  auto svg = layout.ToSvg();
  for (auto label : {"2. Login; 50%%", "5. Lookup", "8. Done", "stroke-dasharray"})
    Check(svg.find(label) != std::string::npos, label);
  const auto& scene = huxerui::diagram::detail::LayoutAccess::Get(layout);
  const auto& seq = huxerui::diagram::detail::DocumentAccess::Get(scene.document).sequence;
  Check(seq.activations.size() == 1 && seq.activations[0].endRow == 3 && seq.rows[3].src == 1 &&
            seq.rows[3].dst == 0 && seq.rows[1].arrowEnd == huxerui::diagram::detail::SequenceArrow::Open,
        "Reverse message direction and activation");
  Check(Render("@startuml\nFoo-->Bar : a..>b\n@enduml").Document().Type() == DiagramType::Sequence,
        "An identifier ending in o is not an aggregation marker");
  auto body = ParsePlantUml("Alice -> Bob : Ping");
  Check(!body.HasErrors() && body.Type() == DiagramType::Sequence, "Explicit body");
  Check(ParseMermaid(input).HasErrors(), "Mermaid parser stays strict");
  Render("@startuml\nA -> B\nloop More\nopt Active\nnote right of B : Click\nend\nend\n@enduml");
  PlantError("participant A\nA -> : bad");
  PlantError("participant A\ndeactivate A");
  PlantError("A -> B\nalt Missing end");
  PlantError("A -> B : X", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  PlantError("A -> B\nB -> A", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  PlantError("participant A\nalt X\nloop Y\nend\nend", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
}

void Classes() {
  auto layout = Render(R"(classDiagram
    direction LR
    class Vehicle {
      +String name
      +move()*
      +create()$
    }
    Vehicle <|-- Car
    Car "1" *-- "4" Wheel : contains
    Car ..> Driver : uses
    note for Wheel "Replacement")");
  Check(layout.Document().Type() == DiagramType::Class, "Class type");
  Check(Find(layout, "Vehicle").kind == DiagramElementKind::Class, "Compartment box");
  auto svg = layout.ToSvg();
  for (auto part : {"move()", "italic", "underline", ">4<", "contains", "Replacement", "stroke-dasharray"})
    Check(svg.find(part) != std::string::npos, part);
  Render("classDiagram\nnamespace Store {\nclass Order\nclass Item\n}\nOrder o-- Item");
}

void PlantClasses() {
  const auto demo = Render(preview::kPlantSamples[1].source);
  Check(demo.Document().Type() == DiagramType::Class && Find(demo, "Book").kind == DiagramElementKind::Class,
        "Class sample");
  const std::string source = R"(@startuml
left to right direction
package "借阅系统" as library {
  interface Readable
  abstract class "电子书" as Book <<resource>> {
    -isbn : String
    {abstract} +read() : void
    {static} +open() : Book
  }
  enum Kind { PDF }
}
Readable <|.. Book
Book "1" *-- "4" Page : contains
Book ..> Kind
note right of Page : Printed
@enduml)";
  const auto layout = Render(source);
  const auto book = Find(layout, "Book");
  Check(book.label == "电子书" && Find(layout, "library").label == "借阅系统", "PlantUML class aliases");
  const auto block = source.substr(book.source_range.begin, book.source_range.end - book.source_range.begin);
  Check(block.starts_with("abstract class") && block.ends_with("  }"), "Class body range");
  const auto svg = layout.ToSvg();
  for (auto part : {"interface", "abstract", "resource", "enum", "italic", "underline", ">4<",
                    "contains", "Printed", "stroke-dasharray"})
    Check(svg.find(part) != std::string::npos, part);
  Check(Render("@startuml\nBase <|-- Child\n@enduml").Document().Type() == DiagramType::Class,
        "Implicit inheritance");
  Render("@startuml\nclass List<T>\nList : +add(value : T)\nList --> Book\n@enduml");
  PlantError("class Missing {\n+method()");
  PlantError("class X\nX -->");
  PlantError("class X\nX *-- Y", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  PlantError("class X\nX ..> Y\nY ..> Z", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  PlantError("package A {\npackage B {\nclass X\n}\n}", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
}

DiagramLayout CheckAppearance(std::string_view source, DiagramLayoutMode mode) {
  DiagramLayoutOptions options{.layout_mode = mode};
  const auto routed = Render(source, options);
  options.appearance = DiagramAppearance::Layered;
  const auto layered = Render(source, options);
  Check(routed.ToSvg() != layered.ToSvg(), "Distinct layered styling in " + std::string(source));
  Check(routed.MeasuredSize() == layered.MeasuredSize(), "Stable layered size in " + std::string(source));
  Check(layered.ToSvg() == Render(source, options).ToSvg(), "Repeatable graph output");
  std::size_t i = 0;
  const auto& original = huxerui::diagram::detail::LayoutAccess::Get(routed);
  const auto& scene = huxerui::diagram::detail::LayoutAccess::Get(layered);
  Check(original.elements.size() == scene.elements.size(), "Stable graph element count");
  for (const auto& item : scene.elements) {
    const auto& other = original.elements[i];
    Check(item.id == other.id && item.bounds == other.bounds && item.source_range.begin == other.source_range.begin &&
              item.source_range.end == other.source_range.end && original.hits[i].line == scene.hits[i].line &&
              original.hits[i].label == scene.hits[i].label, "Stable source mapping and hit geometry");
    ++i;
  }
  return layered;
}

DiagramLayout CheckGraphPresets(std::string_view source) {
  CheckAppearance(source, DiagramLayoutMode::Classic);
  return CheckAppearance(source, DiagramLayoutMode::Orthogonal);
}

DiagramLayout CheckAdaptivePresets(std::string_view source) {
  CheckAppearance(source, DiagramLayoutMode::Classic);
  return CheckAppearance(source, DiagramLayoutMode::Adaptive);
}

void AdaptiveSequence() {
  using huxerui::diagram::detail::LayoutAccess;
  const auto chart = CheckAdaptivePresets(preview::kSamples[1]);
  const auto left = Find(chart, "Reader").bounds;
  const auto right = Find(chart, "DB").bounds;
  const auto loop = Find(chart, "frame:0").bounds;
  const auto alt = Find(chart, "frame:1").bounds;
  Check(loop.x > left.x + left.width && alt.x + alt.width < right.x, "Local sequence frames");
  auto message = [](const DiagramLayout& layout, std::string_view id) {
    const auto& scene = LayoutAccess::Get(layout);
    for (size_t i = 0; i < scene.elements.size(); ++i)
      if (scene.elements[i].id == id) return scene.hits[i];
    throw std::runtime_error("Missing sequence message");
  };
  const auto initial = message(chart, "message:0");
  const auto search = message(chart, "message:1");
  const auto center = Middle(Find(chart, "API").bounds);
  Check(initial.line.back().x < center.x && search.line.front().x > center.x, "Call reaches the activation edge");
  const auto hit = chart.HitTest(Middle(search.label));
  Check(hit && hit->id == "message:1", "Adaptive message label hit");
  const auto plant = CheckAdaptivePresets(preview::kPlantSamples[0].source);
  const auto self = message(plant, "message:2");
  Check(self.line.size() == 4 && self.line.back().x > self.line.front().x, "Self call enters nested activation");
  bool anchored = false;
  for (const auto& command : LayoutAccess::Get(plant).commands) {
    if (const auto* box = std::get_if<huxerui::diagram::detail::Box>(&command)) {
      const auto r = box->bounds;
      if (std::abs(r.x + r.width - self.line.back().x) < .01F && std::abs(r.y - self.line.back().y) < .01F)
        anchored = true;
    }
  }
  Check(anchored, "Nested activation begins at the incoming arrow");
  Check(Find(plant, "destroy:Q").bounds.y > Find(plant, "Q").bounds.y, "Creation and destruction");
  const auto nested = CheckAdaptivePresets(R"(sequenceDiagram
    participant First
    A->>B: Query
    alt Ready
      loop Batch
        B->>B: Validate
        Note right of B: Keep the latest version
      end
    else A longer description of the fallback
      B-->>A: Retry
    end)");
  const auto parent = Find(nested, "frame:0").bounds;
  const auto inner = Find(nested, "frame:1").bounds;
  const auto note = Find(nested, "note:2").bounds;
  Check(inner.x > parent.x && inner.x + inner.width < parent.x + parent.width &&
            note.x + note.width < inner.x + inner.width, "Nested frame includes its side note");
  const DiagramLayoutOptions opts{.layout_mode = DiagramLayoutMode::Adaptive};
  Render("sequenceDiagram\nparticipant A\nopt Empty\nend\nrect #dbeafe\nA->>B: Ask\nend", opts);
  const auto span = "sequenceDiagram\nA->>B: Long request covering several fields\nB->>C: OK\n"
                    "A->>C: Long request spanning the whole service boundary";
  Check(Render(span, opts).MeasuredSize().width < Render(span).MeasuredSize().width,
        "Cross-participant messages use the available span");
}

void StateRouting() {
  const auto state = CheckGraphPresets(preview::kSamples[3]);
  const auto scope = Find(state, "Workflow").bounds;
  Check(state.ToSvg().find("rgb(204,255,238)") != std::string::npos, "Preserve explicit state colors");
  for (int i = 0; i < 6; ++i) {
    const auto& edge = EdgeHit(state, i);
    for (const auto p : edge.line) Check(scope.Contains(p), "Keep transition in composite");
    if (edge.label.IsEmpty()) continue;
    const auto hit = state.HitTest(Middle(edge.label));
    Check(hit && hit->id == "edge:" + std::to_string(i), "Transition label hit");
  }
  Check(EdgeHit(state, 2).line.front() != EdgeHit(state, 3).line.front(), "Distinct choice exits");
  CheckGraphPresets(preview::kPlantSamples[2].source);
  const auto concurrent = CheckGraphPresets(R"(stateDiagram-v2
    state Running {
      [*] --> A
      A --> B
      B --> A : retry
      --
      [*] --> C
      C --> [*]
    })");
  Check(concurrent.ToSvg().find("stroke-dasharray") != std::string::npos, "Concurrent regions retain separators");
  auto palette = DiagramPalette::Dark();
  palette.decision_fill = Color::Rgb(30, 50, 70);
  palette.return_edge = Color::Rgb(140, 210, 250);
  const auto cycle = Render("stateDiagram-v2\ndirection LR\nstate B <<choice>>\nA --> B\nB --> A : retry",
                            {.palette = palette, .layout_mode = DiagramLayoutMode::Orthogonal});
  Check(cycle.ToSvg().find("rgb(30,50,70)") != std::string::npos &&
            cycle.ToSvg().find("rgb(140,210,250)") != std::string::npos, "State role palette");
}

void States() {
  const std::string input = R"(stateDiagram-v2
  direction LR
  [*] --> Online
  Online : Connected
  state Online {
    direction TB
    [*] --> Idle
    state "On a call" as Busy
    Idle --> Busy : Incoming & accepted
    Busy --> [*]
  }
  Online --> [*] : Disconnect)";
  auto layout = Render(input);
  Check(layout.Document().Type() == DiagramType::State, "State diagram type");
  auto online = Find(layout, "Online");
  Check(online.kind == DiagramElementKind::Group && online.label == "Connected", "Forward composite reference");
  auto idle = Find(layout, "Idle");
  auto busy = Find(layout, "Busy");
  Check(online.bounds.Contains(Middle(busy.bounds)) && idle.bounds.y < busy.bounds.y, "Local state direction");
  Check(busy.kind == DiagramElementKind::State && busy.label == "On a call", "State alias");
  const auto hit = layout.HitTest(Middle(busy.bounds));
  Check(hit && hit->id == "Busy" &&
            input.substr(hit->source_range.begin, hit->source_range.end - hit->source_range.begin) ==
                "state \"On a call\" as Busy",
        "State declaration range");
  auto svg = layout.ToSvg();
  Check(svg.find("Incoming &amp; accepted") != std::string::npos && svg.find("[*]") == std::string::npos,
        "Transition label and graphical start and stop symbols");
  Check(std::count_if(layout.Elements().begin(), layout.Elements().end(),
                      [](const auto& item) {
                        return item.kind == DiagramElementKind::State && item.label == "[*]";
                      }) == 4,
        "Each composite owns its initial and final states");

  auto styled = Render("stateDiagram-v2\nA:::approved\nclassDef approved fill:#123456");
  Check(styled.ToSvg().find("rgb(18,52,86)") != std::string::npos, "State style class");
  auto parallel = Render(R"(stateDiagram-v2
    [*] --> Running
    state Running {
      [*] --> Front
      state Front {
        [*] --> Ready
      }
      --
      [*] --> Back
      Back --> [*]
    }
    Running --> [*])");
  Check(Find(parallel, "Front").bounds.Contains(Middle(Find(parallel, "Ready").bounds)), "Nested region");
  Check(Find(parallel, "Running").bounds.Contains(Middle(Find(parallel, "Back").bounds)), "Parallel region");
  Check(parallel.ToSvg().find("stroke-dasharray") != std::string::npos, "Region separator");
  Check(std::count_if(parallel.Elements().begin(), parallel.Elements().end(),
                      [](const auto& item) { return item.kind == DiagramElementKind::Group; }) == 2,
        "Only declared composites are selectable");

  auto fork = Render(R"(stateDiagram
    direction LR
    state fork <<fork>>
    state join <<join>>
    state decide <<choice>>
    [*] --> fork
    fork --> A
    fork --> B
    A --> join
    B --> join
    join --> decide
    decide --> A : retry
    decide --> [*] : done)");
  const auto bar = Find(fork, "fork").bounds;
  Check(bar.height > bar.width && fork.ToSvg().find(">decide<") == std::string::npos, "State symbols");
  auto notes = Render("stateDiagram\nS : 待机\nS --> S : timeout\nnote left of S : 等待\n"
                      "note right of S\nReady\nTo start\nend note");
  const auto state = Find(notes, "S");
  for (const auto& item : notes.Elements()) {
    if (item.kind != DiagramElementKind::Note) continue;
    Check(item.label == "等待" ? item.bounds.x + item.bounds.width < state.bounds.x
                               : item.bounds.x > state.bounds.x + state.bounds.width,
          "State note position");
  }
  Check(notes.ToSvg().find("To start") != std::string::npos, "Multiline state note");
}

void PlantStates() {
  const auto demo = Render(preview::kPlantSamples[2].source);
  Check(demo.Document().Type() == DiagramType::State && Find(demo, "decision").kind == DiagramElementKind::State,
        "PlantUML state choice");
  const std::string source = R"(@startuml
left to right direction
[*] --> Active
state "办理中" as Active {
  Idle <- [*]
  state Idle as "等待"
  Idle : Waiting for input
  Idle->Busy : Submit
  note right of Busy : Read only
  Busy --> [*] : Done
}
Active --> [*]
@enduml)";
  const auto layout = Render(source);
  Check(Find(layout, "Active").kind == DiagramElementKind::Group, "PlantUML composite");
  Check(Find(layout, "Idle").label == "等待\nWaiting for input", "State alias and description");
  Check(layout.ToSvg().find("Read only") != std::string::npos, "PlantUML state note");
  auto transition = Find(layout, "edge:2");
  Check(source.substr(transition.source_range.begin, transition.source_range.end - transition.source_range.begin) ==
            "Idle->Busy : Submit", "Transition source");
  Check(Render("@startuml\n[*] --> Open\nOpen --> [*]\n@enduml").Document().Type() == DiagramType::State,
        "Implicit states");
  Render("@startuml\nstate Sync <<fork>>\nstate Done <<join>>\nSync -> A\nA --> Done\n@enduml");
  PlantError("[*] -->");
  PlantError("state A {\n[*] --> X");
  PlantError("state A {\nstate B {\nstate C\n}\n}", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  PlantError("[*] --> A\nA --> [*]", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
}

void EntityRouting() {
  const auto loan = CheckGraphPresets(preview::kSamples[4]);
  Check(EdgeHit(loan, 0).line.back() != EdgeHit(loan, 1).line.back(), "Separate foreign key relationships");
  Check(loan.ToSvg().find("stroke-dasharray") != std::string::npos, "Non-identifying relationship");
  const auto row = Find(loan, "LOAN.book_id");
  const auto hit = loan.HitTest(Middle(row.bounds));
  Check(hit && hit->id == row.id && row.bounds.width == Find(loan, "LOAN").bounds.width, "Full attribute row hit");
  CheckGraphPresets(preview::kPlantSamples[4].source);
  auto palette = DiagramPalette::Dark();
  palette.entity_header_fill = Color::Rgb(22, 44, 66);
  DiagramLayoutOptions options{.rank_spacing = 0, .palette = palette, .layout_mode = DiagramLayoutMode::Orthogonal,
                               .edge_corner_radius = 1000, .edge_width = 3, .node_border_width = 2};
  for (std::string dir : {"LR", "RL", "TB", "BT"}) {
    const auto chain = Render("erDiagram\ndirection " + dir + "\nA }o--o{ B : links\nB { int user_id FK }",
                              options);
    const auto& line = EdgeHit(chain, 0).line;
    const auto d = line.back() - line.front();
    Check(line.size() == 2 && std::hypot(d.x, d.y) >= 44.F, "Space for both cardinality symbols");
    if (dir == "TB" || dir == "BT")
      Check(Find(chain, "A").bounds.width == Find(chain, "B").bounds.width, "Aligned entity chain");
    Check(chain.ToSvg().find("rgb(22,44,66)") != std::string::npos, "Custom entity header");
    const auto label = chain.HitTest(Middle(EdgeHit(chain, 0).label));
    Check(label && label->id == "edge:0", "Relationship name hit");
  }
  const auto loop = Render("erDiagram\nA ||--o{ A : manages", options);
  const auto& line = EdgeHit(loop, 0).line;
  for (const auto d : {line[1] - line.front(), line.back() - line[line.size() - 2]})
    Check(std::hypot(d.x, d.y) >= 21.F, "Rounded self link clears the markers");
}

void Entities() {
  const std::string input = R"(erDiagram
  direction LR
  USER ||--o{ LINE-ITEM : "places & tracks"
  USER["Account"] {
    int id PK
    string email UK "unique <email>"
  }
  LINE-ITEM {
    int user_id PK, FK "owner"
    decimal(10,2) total
  }
  LINE-ITEM }o..o| "Tax rule" : uses)";
  auto layout = Render(input);
  Check(layout.Document().Type() == DiagramType::EntityRelationship, "ER diagram type");
  auto user = Find(layout, "USER");
  auto line = Find(layout, "LINE-ITEM");
  Check(user.kind == DiagramElementKind::Entity && user.label == "Account" && user.bounds.x < line.bounds.x,
        "ER entity alias and direction");
  auto field = Find(layout, "LINE-ITEM.user_id");
  const auto hit = layout.HitTest(Middle(field.bounds));
  Check(hit && hit->kind == DiagramElementKind::Attribute && hit->label == "user_id", "Attribute row hit");
  const auto range = field.source_range;
  Check(input.substr(range.begin, range.end - range.begin) == "int user_id PK, FK \"owner\"",
        "Attribute source");
  const auto svg = layout.ToSvg();
  for (auto token : {"places &amp; tracks", "Tax rule", "PK, FK", "decimal(10,2)", "unique &lt;email&gt;",
                     "stroke-dasharray", ">UK<"})
    Check(svg.find(token) != std::string::npos, token);
  auto self = Render("erDiagram\n员工 ||--o{ 员工 : 管理\n员工 { int *id string[] names }");
  Check(Find(self, "员工.names").label == "names" && self.ToSvg().find(">PK<") != std::string::npos,
        "ER self reference and inline attributes");
  auto optional = Render("erDiagram\nA |o..|{ B : uses");
  auto alias = Render("erDiagram\nA zero or one optionally to one or many B : uses");
  Check(optional.ToSvg() == alias.ToSvg(), "Equivalent cardinality spellings");
  Check(optional.ToSvg() != Render("erDiagram\nA }|..|| B : uses").ToSvg(), "Distinct cardinality markers");
  Render("erDiagram\nA }|--|| B : \"\"\nB ||--o| C : owns\nD");
}

void UseCaseRouting() {
  const auto source = preview::kSamples[5];
  const auto layout = CheckGraphPresets(source);
  const auto target = Find(layout, "Check").bounds;
  for (int i : {0, 2})
    Check(EdgeHit(layout, i).line.front() != EdgeHit(layout, i + 1).line.front(), "Separate actor exits");
  for (int i : {4, 5}) {
    const auto& hit = EdgeHit(layout, i);
    const auto p = hit.line.back() - Middle(target);
    Check(std::abs(std::hypot(2 * p.x / target.width, 2 * p.y / target.height) - 1.F) < .001F,
          "Dependency ends on the ellipse");
    Check(!hit.label.Intersects(target), "Dependency caption clears the shared case");
    for (std::size_t j = 1; j < hit.line.size(); ++j)
      Check(!hit.label.Contains((hit.line[j - 1] + hit.line[j]) / 2), "Dependency caption beside the line");
    const auto link = layout.HitTest(Middle(hit.label));
    Check(link && link->id == "edge:" + std::to_string(i), "Include label selects its relationship");
  }
  Check(EdgeHit(layout, 4).line.back() != EdgeHit(layout, 5).line.back(), "Distinct shared use case entries");
  CheckGraphPresets(preview::kPlantSamples[3].source);
  CheckGraphPresets("usecase\ndirection TB\nactor A\nactor B\nB --|> A\nA -- V\nV[借阅验证]\nX ..> : extend V");
}

void UseCases() {
  const std::string source = R"(usecase-beta
  direction LR
  Reader -- Renew
  Renew ..> : include Verify
  Coupon ..> : extend Renew
  Student --|> Reader
  actor Reader("读者")
  actor Student
  systemBoundary app["Library"]
    Renew("Renew loan")
    Verify[Check account]
    Coupon
  end)";
  const auto layout = Render(source);
  Check(layout.Document().Type() == DiagramType::UseCase, "Use case type");
  const auto actor = Find(layout, "Reader"), renew = Find(layout, "Renew");
  Check(actor.kind == DiagramElementKind::Actor && actor.label == "读者", "Forward actor declaration");
  Check(source.substr(actor.source_range.begin, actor.source_range.end - actor.source_range.begin) ==
            "actor Reader(\"读者\")", "Actor declaration range");
  Check(renew.kind == DiagramElementKind::UseCase && Find(layout, "app").bounds.Contains(Middle(renew.bounds)),
        "System membership");
  const auto hit = layout.HitTest(Middle(renew.bounds));
  Check(hit && hit->id == renew.id, "Use case hit");
  Check(Find(layout, "edge:1").label == "«include»" && Find(layout, "edge:2").label == "«extend»",
        "Use case dependencies");
  Check(layout.ToSvg().find("stroke-dasharray") != std::string::npos, "Dependency line style");
  auto plain = Render("usecase\nactor A\nA -- \"manages\" --> B\nB <-- C\n\"Anonymous case\"");
  Check(Find(plain, "edge:0").label == "manages", "Association label");
}

void PlantUseCases() {
  const auto demo = Render(preview::kPlantSamples[3].source);
  Check(demo.Document().Type() == DiagramType::UseCase, "PlantUML use case detection");
  const auto staff = Find(demo, "Staff"), renew = Find(demo, "Renew");
  Check(staff.kind == DiagramElementKind::Actor && staff.label == "Librarian", "Actor alias");
  Check(renew.kind == DiagramElementKind::UseCase && Find(demo, "Library").bounds.Contains(Middle(renew.bounds)),
        "Use case boundary");
  const auto hit = demo.HitTest(Middle(renew.bounds));
  Check(hit && hit->id == renew.id && Find(demo, "edge:4").label == "«include»", "Use case hit and inclusion");
  const auto range = Find(demo, "edge:4").source_range;
  Check(demo.Document().Source().substr(range.begin, range.end - range.begin) == "Renew ..> Check : <<include>>",
        "Use case link source");
  const auto simple = Render("@startuml\n:读者: --> (找书)\n@enduml");
  Check(Find(simple, "读者").kind == DiagramElementKind::Actor && Find(simple, "找书").label == "找书",
        "Implicit shorthand declarations");
  auto graph = Render(R"(@startuml
R --> Open
:Reader: as R
actor Admin
Admin --|> R
package "App" {
  (Open book) as (Open)
  usecase "Bookmark" as Mark
}
Mark .> Open : <<extend>>
@enduml)");
  Check(Find(graph, "R").kind == DiagramElementKind::Actor && Find(graph, "Open").label == "Open book" &&
            Find(graph, "edge:2").label == "«extend»", "Forward references and extension");
  Check(ParsePlantUml("actor A\nA -> B : ping()").Type() == DiagramType::Sequence, "Actor as participant");
  Check(Render("@startuml\nactor \"Client (web-v2)\" as A\nA -> B : [*]\n@enduml").Document().Type() ==
            DiagramType::Sequence, "Quoted labels cannot select a diagram family");
  PlantError("actor A\nusecase A");
  PlantError(":A: --|> (Read)");
  PlantError(":A: ..> (Read) : <<include>>");
  PlantError("usecase Missing\nMissing -->");
  PlantError("rectangle App {\nusecase X");
  PlantError("rectangle A {\nrectangle B {\nusecase X\n}\n}", DiagramErrorCode::LimitExceeded,
             {.max_nesting = 1});
  PlantError("usecase A\nA --> B", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  PlantError(":User: --> (A)\n:User: --> (B)", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
}

void PlantPorts() {
  const std::string source = "@startuml\nleft to right direction\n[Client] --> in1\ncomponent \"Library\" as Lib {\n"
                             "portin \"Search\" as in1\nportin in2\ncomponent Core {\nport input\n"
                             "[Index]\ninput --> [Index]\n}\nportout result\nin1 --> input\nin2 --> input\n"
                             "Core --> result\n}\nresult --> [View]\n[Monitor] ..> Lib\n@enduml";
  const auto layout = Render(source);
  const auto lib = Find(layout, "Lib"), core = Find(layout, "Core");
  const auto first = Find(layout, "in1"), second = Find(layout, "in2"), out = Find(layout, "result");
  Check(lib.kind == DiagramElementKind::Component && lib.bounds.Contains(Middle(core.bounds)) &&
            core.bounds.Contains(Middle(Find(layout, "Index").bounds)), "Nested components");
  Check(first.kind == DiagramElementKind::Port && first.label == "Search" &&
            std::abs(Middle(first.bounds).x - lib.bounds.x) < .01F &&
            std::abs(Middle(out.bounds).x - lib.bounds.x - lib.bounds.width) < .01F,
        "Input and output ports are pinned to opposite borders");
  const auto hit = layout.HitTest(Middle(first.bounds));
  Check(!first.bounds.Contains(Middle(second.bounds)) && hit && hit->id == "in1",
        "Distinct ports and hit priority");
  Check(source.substr(first.source_range.begin, first.source_range.end - first.source_range.begin) ==
            "portin \"Search\" as in1", "Port source range");
  const auto demo = Render(preview::kPlantSamples[7].source);
  Check(std::abs(Middle(Find(demo, "Requests").bounds).y - Find(demo, "Library").bounds.y) < .01F,
        "Vertical component input");
  const DiagramLayoutOptions options{.layout_mode = DiagramLayoutMode::Orthogonal};
  const auto routed = Render(preview::kPlantSamples[7].source, options);
  const auto axis = Middle(Find(routed, "Loans").bounds).x;
  for (auto id : {"Requests", "Records", "API", "DB"})
    Check(std::abs(Middle(Find(routed, id).bounds).x - axis) < .01F, "Aligned component chain");
  for (int i : {0, 2, 4, 5})
    Check(EdgeHit(routed, i).line.size() == 2, "Direct port connection");
  Check(EdgeHit(routed, 1).line.front() != EdgeHit(routed, 2).line.front(), "Separate dependency and port exits");
  Check(routed.MeasuredSize().height < demo.MeasuredSize().height, "Reuse the input rank");
  const auto multi = Render(source, options);
  const auto p = Find(multi, "in1").bounds, q = Find(multi, "in2").bounds;
  Check(p.y + p.height < q.y || q.y + q.height < p.y, "Separate horizontal ports");
  const auto horizontal = Render("@startuml\nleft to right direction\ncomponent Lib {\nportin a\nportout b\n"
                                 "a --> [Service]\n[Service] --> b\n}\n@enduml", options);
  Check(EdgeHit(horizontal, 0).line.size() == 2 && EdgeHit(horizontal, 1).line.size() == 2,
        "Horizontal service axis");
  Render("@startuml\n[X] --> C\ncomponent C {\nportIn p\nportOut q\np --> q\n}\n@enduml");
  PlantError("port p");
  PlantError("package A {\nportin p\n}");
  PlantError("component A {\nport p\nportout p\n}");
  PlantError("component A {\ncomponent B {\nport p\n}\n}", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  PlantError("component A {\nportin p\nportout q\n}", DiagramErrorCode::LimitExceeded, {.max_nodes = 2});
}

void PlantComponents() {
  const auto demo = Render(preview::kPlantSamples[7].source);
  const auto service = Find(demo, "Loans"), api = Find(demo, "API");
  Check(demo.Document().Type() == DiagramType::Component && service.kind == DiagramElementKind::Component &&
            api.kind == DiagramElementKind::Interface && Find(demo, "Library").bounds.Contains(Middle(service.bounds)),
        "Component diagram and package");
  auto hit = demo.HitTest(Middle(api.bounds));
  Check(hit && hit->id == "API" && demo.ToSvg().find("stroke-dasharray") != std::string::npos, "Interface hit");
  const std::string source = "@startuml\ninterface Reader\nnode Server {\npackage Search {\n"
                             "component [Index service] as Index #LightBlue\n}\n}\nReader -right-> Index : lookup\n"
                             "note right of Index : local cache\n@enduml";
  auto nested = Render(source);
  const auto index = Find(nested, "Index");
  Check(index.label == "Index service" && Find(nested, "Reader").bounds.x < index.bounds.x &&
            Find(nested, "Server").bounds.Contains(Middle(index.bounds)), "Interface before component declaration");
  Check(source.substr(index.source_range.begin, index.source_range.end - index.source_range.begin) ==
            "component [Index service] as Index #LightBlue", "Component declaration range");
  Render("@startuml\n[Client] --> [Backend]\n[Backend] ..> () HTTP\n@enduml");
  Render("@startuml\ndatabase Data\n[Server] --> Data\n@enduml");
  Render("@startuml\nrectangle App {\n[A] --> [B]\n}\n@enduml");
  Check(Render("@startuml\ninterface I\nclass X implements I\n@enduml").Document().Type() == DiagramType::Class,
        "Class diagram interface disambiguation");
  PlantError("component A\ninterface A");
  PlantError("[Missing endpoint");
  PlantError("node X {\n[A]");
  PlantError("component X\nX -->");
  PlantError("[A] --> [B]", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  PlantError("node A {\npackage B {\n[X]\n}\n}", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
}

void PlantActivityBlocks() {
  const auto activity = Render(preview::kPlantSamples[6].source);
  Check(Find(activity, "partition:0").bounds.Contains(Middle(Find(activity, "activity:2").bounds)) &&
            activity.ToSvg().find("Card and expiry") != std::string::npos, "Activity partition and note");
  auto flow = Render("@startuml\npartition Intake {\nstart\nrepeat\nswitch (Status)\ncase (cancel)\n:Close;\n"
                     "break\ncase (hold)\n:Wait;\ncase (retry)\n:Retry;\nendswitch\nrepeat while (Again?)\n"
                     "}\n:Exit;\nstop\n@enduml");
  const auto& graph = huxerui::diagram::detail::DocumentAccess::Get(flow.Document()).graph;
  int cases = 0, exits = 0;
  for (const auto& edge : graph.edges) {
    if (graph.nodes[edge.src].label == "Status" && !edge.label.empty()) ++cases;
    if (graph.nodes[edge.src].label == "Close") {
      Check(graph.nodes[edge.dst].subgraph == 0 && edge.dst > 7, "Break skips the loop test");
      ++exits;
    }
  }
  Check(cases == 3 && exits == 1, "All switch cases have labelled exits");
  Render("@startuml\nstart\nwhile (More?)\nif (Done?) then\nbreak\nendif\n:Read;\nendwhile\nstop\n@enduml");
  Render("@startuml\n|Reader|\nstart\n:Scan;\nnote left\nFirst line\nSecond line\nend note\n|Desk|\n:Save;\nstop\n@enduml");
  PlantError("start\nbreak");
  PlantError("start\ncase (A)");
  PlantError("switch (A)\nendswitch");
  PlantError("partition A {\n:Read;");
  PlantError("start\nnote right\nmissing end");
  PlantError("partition A {\nswitch (X)\ncase (Y)\n:Y;\nendswitch\n}", DiagramErrorCode::LimitExceeded,
             {.max_nesting = 1});
  PlantError("start\nnote right: Hi\nstop", DiagramErrorCode::LimitExceeded, {.max_nodes = 2});
}

void ActivityRouting() {
  const auto activity = CheckGraphPresets(preview::kPlantSamples[6].source);
  const auto& graph = huxerui::diagram::detail::DocumentAccess::Get(activity.Document()).graph;
  int branches = 0;
  for (std::size_t i = 0; i < graph.edges.size(); ++i) {
    const auto& edge = graph.edges[i];
    const auto& hit = EdgeHit(activity, i);
    if (!edge.label.empty()) {
      const auto label = activity.HitTest(Middle(hit.label));
      Check(label && label->id == "edge:" + std::to_string(i), "Selectable branch label");
    }
    if (graph.nodes[edge.src].label != "fork" && graph.nodes[edge.dst].label != "join") continue;
    Check(hit.line.size() == 2 && std::abs(hit.line.front().x - hit.line.back().x) < .01F,
          "Vertical branch at synchronization bar");
    ++branches;
  }
  Check(branches == 4, "Fork and join both align with actions");
  CheckGraphPresets("@startuml\nstart\nwhile (More?) is (yes)\n:Read;\nendwhile (no)\nstop\n@enduml");
}

void ActivityLaneRouting() {
  const auto lanes = CheckGraphPresets(preview::kPlantSamples[9].source);
  const auto& doc = lanes.Document();
  Check(SupportsLayoutMode(doc, DiagramLayoutMode::Classic) && SupportsAppearance(doc, DiagramAppearance::Classic) &&
            SupportsLayoutMode(doc, DiagramLayoutMode::Orthogonal) &&
            SupportsAppearance(doc, DiagramAppearance::Layered), "Activity lane capabilities");
  const auto scan = Find(lanes, "activity:2").bounds;
  const auto heading = Find(lanes, "lane:Loan desk").bounds;
  Check(std::abs(Middle(scan).x - Middle(heading).x) < .01F &&
            std::abs(EdgeHit(lanes, 1).line.back().x - scan.x) < .01F,
        "Attach at the actual action, excluding note space");
  Check(lanes.ToSvg().find("Member ID") != std::string::npos &&
            lanes.ToSvg().find("rgb(209,250,229)") != std::string::npos, "Preserve side note and action color");
  Check(lanes.ToSvg().find("rgb(51,87,185)") != std::string::npos, "Visible activity terminals");
  for (const auto& item : lanes.Elements())
    if (item.kind == DiagramElementKind::Note)
      Check(std::abs(Middle(scan).y - Middle(item.bounds).y) < .01F, "Center the unobstructed note");
  const auto merge = Find(lanes, "activity:6").bounds;
  Check(EdgeHit(lanes, 5).line.back() != EdgeHit(lanes, 6).line.back() &&
            std::abs(EdgeHit(lanes, 5).line.back().y - Middle(merge).y) < .01F, "Opposing merge entries");
  const auto fork = CheckGraphPresets("@startuml\n|A|\nstart\nfork\n:Scan;\nfork again\n|B|\n:Log;\n"
                                      "|A|\nend fork\nstop\n@enduml");
  const auto bar = Find(fork, "activity:1").bounds;
  Check(bar.width < Find(fork, "lane:A").bounds.width, "A synchronization bar stays in its lane");
  CheckGraphPresets("@startuml\n|Reader|\nstart\nwhile (More?) is (Yes)\n|Desk|\n:Read;\n"
                    "|Reader|\nendwhile (No)\nstop\n@enduml");
}

void PlantActivities() {
  const auto demo = Render(preview::kPlantSamples[6].source);
  const auto action = Find(demo, "activity:1");
  Check(demo.Document().Type() == DiagramType::Activity && action.label == "Scan card", "Activity type and action");
  const auto hit = demo.HitTest(Middle(action.bounds));
  Check(hit && hit->id == action.id, "Activity action hit");
  const auto& graph = huxerui::diagram::detail::DocumentAccess::Get(demo.Document()).graph;
  Check(graph.nodes.size() == 11 && graph.edges.size() == 12 && graph.edges[3].label == "Yes",
        "Fork and decision topology");
  const std::string input = "@startuml\nstart\nwhile (more()) is (yes)\nrepeat\n#LightBlue:Read\nbook;\n"
                            "repeat while (retry?) is (yes) not (no)\nendwhile (done)\nstop\n@enduml";
  const auto loops = Render(input);
  const auto& edges = huxerui::diagram::detail::DocumentAccess::Get(loops.Document()).graph.edges;
  Check(edges.size() == 7 && edges[4].dst == 2 && edges[5].dst == 1 && edges[6].label == "done",
        "Nested loop return and exit paths");
  const auto range = Find(loops, "activity:3").source_range;
  Check(input.substr(range.begin, range.end - range.begin) == "#LightBlue:Read\nbook;", "Multiline action range");
  auto early = Render("@startuml\nstart\nif (A) then (Y)\nstop\nelseif (B) then (Y)\n:B;\nelse (N)\n:C;\n"
                      "endif\nstop\n@enduml");
  for (const auto& edge : huxerui::diagram::detail::DocumentAccess::Get(early.Document()).graph.edges)
    Check(edge.src != 2, "Terminal branches do not rejoin");
  const auto lanes = Render("@startuml\nstart\n|A|\n:Open;\n|B|\n:Check;\n|A|\nstop\n@enduml");
  const auto center = Middle(Find(lanes, "lane:A").bounds).x;
  Check(std::abs(center - Middle(Find(lanes, "activity:0").bounds).x) < .01F &&
            std::abs(center - Middle(Find(lanes, "activity:3").bounds).x) < .01F &&
            center < Middle(Find(lanes, "activity:2").bounds).x, "Initial activity and lane switches");
  PlantError("start\n:missing end");
  PlantError("start\nif (condition) then\n:Open;");
  PlantError("start\nfork\n:A;\nend fork");
  PlantError("start\nelse\nstop");
  PlantError("start\nif (A) then\nwhile (B)\nendwhile\nendif", DiagramErrorCode::LimitExceeded,
             {.max_nesting = 1});
  PlantError("start\n:A;\nstop", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  PlantError("|A|\nstart\nstop", DiagramErrorCode::LimitExceeded, {.max_nodes = 2});
}

void PlantEntities() {
  auto layout = Render(preview::kPlantSamples[4].source);
  Check(layout.Document().Type() == DiagramType::EntityRelationship && Find(layout, "Card").label == "Library card",
        "PlantUML entity aliases");
  const auto row = Find(layout, "Card.reader");
  const auto hit = layout.HitTest(Middle(row.bounds));
  Check(hit && hit->id == row.id && row.kind == DiagramElementKind::Attribute, "Mandatory field hit");
  const auto& graph = huxerui::diagram::detail::DocumentAccess::Get(layout.Document()).graph;
  Check(graph.nodes[0].attributes[1].keys == "*" && graph.nodes[0].attributes[1].separator,
        "Mandatory fields are independent of keys");
  const std::string source = "@startuml\nA }|..|| B\nentity A { * name : varchar(80) }\nentity B #LightBlue\n@enduml";
  auto aliased = Render(source);
  auto range = Find(aliased, "A.name").source_range;
  Check(source.substr(range.begin, range.end - range.begin) == "* name : varchar(80)", "Inline field range");
  Check(aliased.ToSvg().find("stroke-dasharray") != std::string::npos, "Unlabelled optional link");
  Render("@startuml\nA |o--o{ B\nB }o--|{ C\n@enduml");
  auto fields = Render("@startuml\nentity Document {\ntitle : string\nfooter : string\n}\n@enduml");
  Check(Find(fields, "Document.title").label == "title" && Find(fields, "Document.footer").label == "footer",
        "Member names do not become captions");
  Render("@startuml\nA |o..o| B\n@enduml");
  PlantError("entity A {\n* id :\n}");
  PlantError("entity A {\n--\n}");
  PlantError("entity A {\nname : string");
  PlantError("entity A\nentity A");
  PlantError("entity A\nA ||--o{ B", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  PlantError("A ||--o{ B\nA ||--o{ C", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
}

void PlantMindMaps() {
  auto demo = Render(preview::kPlantSamples[5].source);
  const auto root = Find(demo, "topic:0");
  Check(demo.Document().Type() == DiagramType::MindMap && Find(demo, "topic:1").bounds.x > root.bounds.x &&
            Find(demo, "topic:6").bounds.x < root.bounds.x, "Explicit mind map sides");
  const std::string source = "@startmindmap\r\n+ Root\r\n++ Topic\r\n-- Topic\r\n---:Part A\r\nPart B;\r\n@endmindmap";
  const auto layout = Render(source);
  const auto leaf = Find(layout, "topic:3");
  Check(leaf.bounds.x < Find(layout, "topic:2").bounds.x && leaf.label == "Part A\nPart B", "Signed branch depth");
  Check(source.substr(leaf.source_range.begin, leaf.source_range.end - leaf.source_range.begin) ==
            "---:Part A\r\nPart B;", "Multiline topic source");
  const auto hit = layout.HitTest(Middle(leaf.bounds));
  Check(hit && hit->id == leaf.id, "Mind map topic hit");
  Render("@startmindmap\n# Root\n## A\nleft side\n## B\nright side\n## C\n@endmindmap");
  PlantError("@startmindmap\n* R\n@enduml");
  PlantError("@startmindmap\n* R\n* Other\n@endmindmap");
  PlantError("@startmindmap\n* R\n*** Gap\n@endmindmap");
  PlantError("@startmindmap\n* R\n**:Missing end\n@endmindmap");
  PlantError("@startmindmap\n* R\n** A\n*** B\n@endmindmap", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  PlantError("@startmindmap\n* R\n** A\n** B\n@endmindmap", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
}

void AdaptiveMindMap() {
  const auto source = preview::kSamples[6];
  const auto chart = CheckAdaptivePresets(source);
  const auto root = Find(chart, "root").bounds;
  const auto alerts = Find(chart, "alerts").bounds;
  Check(alerts.x < root.x && Find(chart, "readers").bounds.x > root.x &&
            Find(chart, "staff").bounds.y < Find(chart, "books").bounds.y, "Balance the last large branch");
  const auto classic = Render(source);
  const auto longTopic = Find(chart, "topic:10");
  Check(longTopic.label == "Reserved books ready for collection" &&
            longTopic.bounds.height > Find(classic, longTopic.id).bounds.height &&
            longTopic.source_range == Find(classic, longTopic.id).source_range,
        "Wrap long topic text without changing its label or byte range");
  const auto hit = chart.HitTest(Middle(longTopic.bounds));
  Check(hit && hit->id == longTopic.id, "Wrapped topic hit");
  const auto& curve = EdgeHit(chart, 9).line;
  const auto branch = chart.HitTest(curve[curve.size() / 2]);
  Check(branch && branch->id == "edge:9", "Adaptive branch hit");
  const auto fixed = CheckAdaptivePresets(preview::kPlantSamples[5].source);
  const auto center = Middle(Find(fixed, "topic:0").bounds);
  Check(Find(fixed, "topic:1").bounds.x > center.x && Find(fixed, "topic:6").bounds.x < center.x &&
            fixed.ToSvg().find("rgb(209,250,229)") != std::string::npos, "Honor explicit sides and colors");
  const DiagramLayoutOptions options{.layout_mode = DiagramLayoutMode::Adaptive};
  const auto circle = Render("mindmap\nroot((图书馆))\n  A\n  B\n  C\n  D", options);
  const auto disk = Find(circle, "root").bounds;
  for (size_t i = 0; i < 4; ++i) {
    const auto d = EdgeHit(circle, i).line.front() - Middle(disk);
    Check(std::abs(std::hypot(d.x, d.y) - disk.width / 2) < .01F, "Branch starts on the root circle");
  }
  const auto text = Render("@startmindmap\n* R\n**:预约图书可领取通知和借阅到期自动提醒\nSecond line;\n@endmindmap",
                           options);
  Check(Find(text, "topic:1").label.ends_with("\nSecond line") &&
            text.ToSvg().find("Second line") != std::string::npos, "Keep explicit topic breaks");
}

void MindMaps() {
  const std::string source = "mindmap\r\n  root((图书馆))\r\n    a[读者]\r\n      借书\r\n    b(馆员)\r\n      借书";
  const auto layout = Render(source);
  Check(layout.Document().Type() == DiagramType::MindMap, "Mind map type");
  const auto root = Find(layout, "root"), a = Find(layout, "a"), b = Find(layout, "b");
  Check(root.bounds.width == root.bounds.height && a.bounds.x < root.bounds.x && root.bounds.x < b.bounds.x,
        "Circle and balanced branches");
  const auto first = Find(layout, "topic:2"), last = Find(layout, "topic:4");
  Check(first.label == last.label && first.source_range.begin == source.find("借书") &&
            last.source_range.begin == source.rfind("借书"), "Repeated label ranges");
  const auto hit = layout.HitTest(Middle(last.bounds));
  Check(hit && hit->id == last.id, "Mind map hit");
  Check(layout.ToSvg() == Render(source).ToSvg(), "Stable branch order");
  auto chain = Render("mindmap\nRoot\n\tChild\n\t\tLeaf\n\t\tOther\n\t\tA long unbroken topic name");
  auto leaf = Find(chain, "topic:2").bounds;
  Check(leaf.y + leaf.height <= Find(chain, "topic:3").bounds.y, "Mind map sibling spacing");
  Render("mindmap\nOnly one");
}

void ArchitectureRouting() {
  const auto source = preview::kSamples[7];
  const auto graph = CheckGraphPresets(source);
  for (int i = 0; i < 5; ++i) Check(EdgeHit(graph, i).line.size() == 2, "Keep clear architecture links straight");
  const auto& link = EdgeHit(graph, 5).line;
  Check(link.size() > 4 && link.front() != EdgeHit(graph, 3).line.front() &&
            link.back() != EdgeHit(graph, 2).line.back(), "Separate both shared service ports");
  Check(link[1].x > link.front().x && link[link.size() - 2].x < link.back().x,
        "Respect the declared exit and entry sides");
  const auto selected = graph.HitTest(link[3]);
  Check(selected && selected->id == "edge:5", "Rounded architecture bend hit");
  const auto sharp = Render(source, {.layout_mode = DiagramLayoutMode::Orthogonal,
                                    .edge_corner_radius = 0, .edge_width = 3, .node_border_width = 2});
  Check(EdgeHit(sharp, 5).line.size() == 4, "Sharp architecture route");
  const auto busy = CheckGraphPresets(R"(architecture
    service a(internet)[Requests]
    service b(database)[Open reservations]
    service c(server)[Long running job processor]
    a:R --> L:b
    a:R --> L:c
    c:T --> B:a
    b:R --> R:b)");
  const auto& back = EdgeHit(busy, 2).line;
  Check(back[1].y < back.front().y && back.back().y > Find(busy, "a").bounds.y + Find(busy, "a").bounds.height,
        "Bottom port below the caption");
  const auto& loop = EdgeHit(busy, 3).line;
  Check(loop.front() != loop.back() && loop[1].x > loop.front().x && loop[loop.size() - 2].x > loop.back().x,
        "Two distinct stubs on a service self link");
  const auto bypass = CheckGraphPresets(R"(architecture
    service middle(server)[Long service name]
    service a(internet)[App]
    service b(database)[Books]
    middle:L <-- R:a
    middle:R --> L:b
    a:R --> L:b)");
  const auto obstacle = Find(bypass, "middle").bounds;
  const auto& line = EdgeHit(bypass, 2).line;
  Check(line.size() > 4, "Route the bypass around the intervening service");
  for (std::size_t i = 1; i < line.size(); ++i) {
    const auto a = line[i - 1], b = line[i];
    const Rect stroke{std::min(a.x, b.x) - .8F, std::min(a.y, b.y) - .8F,
                      std::abs(a.x - b.x) + 1.6F, std::abs(a.y - b.y) + 1.6F};
    Check(!stroke.Intersects(obstacle), "Bypass clears the service and its caption");
  }
}

void Architecture() {
  const auto graph = Render(preview::kSamples[7]);
  Check(graph.Document().Type() == DiagramType::Architecture, "Architecture type");
  const auto web = Find(graph, "web"), search = Find(graph, "catalog"), loan = Find(graph, "loan");
  Check(web.kind == DiagramElementKind::Service && web.bounds.x < search.bounds.x &&
            search.bounds.y < loan.bounds.y, "Architecture ports");
  const auto group = Find(graph, "lib");
  Check(group.kind == DiagramElementKind::Group && group.bounds.Contains(Middle(loan.bounds)) &&
            !group.bounds.Contains(Middle(web.bounds)), "Service grouping");
  Check(Find(graph, "edge:0").bounds.height <= 11 && Find(graph, "edge:4").bounds.width <= 11,
        "Horizontal and vertical routes");
  const std::string text = R"(architecture-beta
  left:R --> L:hub
  hub:R <--> L:db
  hub:B -- T:fs
  fs:L --> B:left
  service left(cloud)[入口]
  junction hub in inner
  group inner[Storage] in outer
  group outer[Platform]
  service fs(disk)[Files] in inner
  service db(database)[Users] in inner)";
  auto junction = Render(text);
  const auto hub = Find(junction, "hub");
  auto hit = junction.HitTest(Middle(hub.bounds));
  Check(hit && hit->kind == DiagramElementKind::Junction &&
            hit->source_range.begin == text.find("junction"), "Junction source");
  Check(Find(junction, "outer").bounds.Contains(Middle(Find(junction, "inner").bounds)), "Nested group");
  Check(junction.ToSvg() == Render(text).ToSvg(), "Stable architecture routing");
  const auto routed = CheckGraphPresets(text);
  const auto point = routed.HitTest(Middle(Find(routed, "hub").bounds));
  Check(point && point->id == "hub" && Find(routed, "outer").bounds.Contains(Middle(Find(routed, "inner").bounds)),
        "Routed junction in nested groups");
  Render("architecture\nservice a\nservice b\nservice c\na:R --> L:b\na:R --> L:c\nc:T --> B:a");
}

void PlantGantt() {
  const auto demo = Render(preview::kPlantSamples[8].source);
  Check(demo.Document().Type() == DiagramType::Gantt && demo.Document().Language() == DiagramLanguage::PlantUml,
        "PlantUML Gantt detection");
  Check(Find(demo, "section:0").label == "Prepare" && Find(demo, "Import").label == "Import titles",
        "Gantt sections and task aliases");
  const auto live = Find(demo, "Go live");
  const auto hit = demo.HitTest(Middle(live.bounds));
  Check(hit && hit->kind == DiagramElementKind::Milestone && hit->id == live.id, "Gantt milestone hit");
  for (auto token : {"Digital library launch", "100%", "60%", "2026-03-02", "2026-03-16"})
    Check(demo.ToSvg().find(token) != std::string::npos, token);
  const std::string source = "@startgantt\r\nProject starts the 2024/02/28\r\n"
                             "[Follow] requires 2 days\r\n[Follow] starts at [X]'s end\r\n"
                             "[Review] as [X] starts D+0 and ends 2024-02-29\r\n"
                             "[Parallel] starts at [X]'s start and lasts 1 day\r\n"
                             "[Cutover] happens 2024-03-01\r\n@endgantt";
  const auto leap = Render(source);
  const auto& tasks = huxerui::diagram::detail::DocumentAccess::Get(leap.Document()).schedule.tasks;
  Check(tasks[1].finish - tasks[1].start == 2 && tasks[0].start == tasks[1].finish &&
            tasks[2].start == tasks[1].start && tasks[3].start == tasks[0].start,
        "Inclusive dates, leap day, forward references and start anchors");
  const auto range = Find(leap, "X").source_range;
  Check(source.substr(range.begin, range.end - range.begin) == "[Review] as [X] starts D+0 and ends 2024-02-29",
        "Original Gantt declaration range");
  const auto relative = Render("@startgantt\n[A] requires 1 week then [B] lasts 2 days\n"
                               "[Done] happens at [B]'s end\n@endgantt");
  const auto& plan = huxerui::diagram::detail::DocumentAccess::Get(relative.Document()).schedule;
  Check(plan.relative && plan.tasks[1].start == 7 && plan.tasks[2].start == 9 &&
            relative.ToSvg().find("D+9") != std::string::npos, "Relative project and task chaining");
  Render("@startgantt\n[A] lasts 1 day and ends 2024-02-29\n@endgantt");
  PlantError("@startgantt\n[A] lasts 2 days\n@enduml");
  PlantError("@startgantt\n[A] starts 2025-02-29\n@endgantt");
  PlantError("@startgantt\n[A] lasts 0 days\n@endgantt");
  PlantError("@startgantt\n[A] is 101% completed\n@endgantt");
  PlantError("@startgantt\n[A] starts at [Missing]'s end\n@endgantt");
  PlantError("@startgantt\n[A] starts at [B]'s end\n[B] starts at [A]'s end\n@endgantt");
  PlantError("@startgantt\n[A] starts D+2 and ends D+1\n@endgantt");
  PlantError("@startgantt\n[A] lasts 1 day then [B] lasts 1 day\n@endgantt", DiagramErrorCode::LimitExceeded,
             {.max_nodes = 1});
  PlantError("@startgantt\n[A] lasts 1 day then [B] lasts 1 day then [C] lasts 1 day\n@endgantt",
             DiagramErrorCode::LimitExceeded, {.max_edges = 1});
}

void GanttDependencies() {
  using huxerui::diagram::detail::DocumentAccess;
  const std::string source = "gantt\r\n验收 :qa, after api ui, 1d\r\n接口 :api, 2026-03-02, 2d\r\n"
                             "界面 :ui, 2026-03-02, 3d\r\n整理 :1d";
  const auto doc = ParseDiagram(source);
  const auto& schedule = DocumentAccess::Get(doc).schedule;
  const auto& links = schedule.dependencies;
  Check(!doc.HasErrors() && links.size() == 3 && links[0].from == 1 && links[1].from == 2 &&
            links[0].to == 0 && links[1].to == 0 && links[2].implicit && links[2].from == 2,
        "Forward references and implicit predecessor");
  for (int i : {0, 1}) {
    const auto& link = links[i];
    Check(!link.implicit && !link.at_start &&
              source.substr(link.range.begin, link.range.end - link.range.begin) == schedule.tasks[link.from].id,
          "Distinct after references in the original source");
  }
  const std::string plant = "@startgantt\r\n[Import] as [A] lasts 3 days then [Check] lasts 1 day\r\n"
                            "[Review] lasts 2 days\r\n[Review] starts at [A]'s start\r\n"
                            "[Ship] happens at [Check]'s end\r\n@endgantt";
  const auto uml = ParseDiagram(plant);
  const auto& deps = DocumentAccess::Get(uml).schedule.dependencies;
  Check(!uml.HasErrors() && deps.size() == 3 && deps[0].from == 0 && !deps[0].implicit &&
            deps[1].at_start && deps[1].to == 2 && !deps[2].at_start, "PlantUML anchors and chaining");
  auto reference = [&](size_t i) {
    const auto range = deps[i].range;
    return plant.substr(range.begin, range.end - range.begin);
  };
  Check(reference(0) == "[Check]" && reference(1) == "[A]'s start" && reference(2) == "[Check]'s end",
        "Locate the reference on the constraint line");
}

void AdaptiveGantt() {
  using namespace huxerui::diagram::detail;
  const auto source = preview::kSamples[8];
  const auto chart = CheckAdaptivePresets(source);
  const auto& scene = LayoutAccess::Get(chart);
  Check(chart.Elements().size() == Render(source).Elements().size() + 5, "Only explicit dependencies add edges");
  for (int i = 0; i < 5; ++i) {
    const auto& hit = EdgeHit(chart, i);
    const auto range = Find(chart, "edge:" + std::to_string(i)).source_range;
    Check(source.substr(range.begin, range.end - range.begin) == hit.from, "Dependency source token");
    for (const auto point : hit.line)
      Check(point.y >= hit.line.front().y - .01F && point.y <= hit.line.back().y + .01F,
            "Dependency stays between its task rows");
    const auto p = (hit.line[0] + hit.line[1]) / 2;
    const auto item = chart.HitTest(p);
    Check(item && item->id == "edge:" + std::to_string(i), "Select a dependency by its path");
    for (const auto& task : chart.Elements()) {
      if (task.kind != DiagramElementKind::Task || task.id == hit.from || task.id == hit.to) continue;
      for (size_t j = 1; j < hit.line.size(); ++j)
        Check(!task.bounds.Contains((hit.line[j - 1] + hit.line[j]) / 2), "Dependency bypasses task bars");
    }
  }
  const auto& first = EdgeHit(chart, 2);
  const auto& second = EdgeHit(chart, 3);
  Check(first.to == "qa" && second.to == "qa" && first.line.back() != second.line.back(), "Separate join ports");
  const auto effect = scene.Highlight(DiagramElementKey{DiagramElementKind::Task, "qa"}, true, {});
  Check(std::count(effect.elements.begin(), effect.elements.end(), Emphasis::Related) == 6,
        "Direct Gantt prerequisites and successors");
  const auto plant = CheckAdaptivePresets(preview::kPlantSamples[8].source);
  Check(EdgeHit(plant, 0).from == "Audit" && plant.ToSvg().find("60%") != std::string::npos, "Progress and aliases");
  const DiagramLayoutOptions opts{.layout_mode = DiagramLayoutMode::Adaptive};
  const auto relative = Render("@startgantt\n[A] lasts 1 day then [B] lasts 1000 days\n"
                               "[C] starts at [A]'s start\n@endgantt", opts);
  Check(std::abs(EdgeHit(relative, 1).line.front().x - Find(relative, "A").bounds.x) < .01F &&
            relative.ToSvg().find("D+1001") != std::string::npos &&
            relative.ToSvg().find(">1d<") != std::string::npos, "Start anchor, relative axis and short task label");
  const auto implicit = Render("gantt\nA :2024-02-28, 2d\nB :1d", opts);
  Check(implicit.Elements().size() == 2, "Implicit scheduling adds no links");
  const auto day = Render("gantt\nShip :milestone, 2024-02-29, 0d", opts).ToSvg();
  Check(day.find("2024-02-29") != day.npos && day.find("2024-02-29") == day.rfind("2024-02-29"),
        "Single milestone tick");
  Check(Render("gantt\nHistory :0001-01-01, 9999-12-31", opts).ToSvg().size() < 16000, "Bounded adaptive axis");
}

void Gantt() {
  const auto source = preview::kSamples[8];
  const auto chart = Render(source);
  Check(chart.Document().Type() == DiagramType::Gantt, "Gantt type");
  const auto api = Find(chart, "api"), ui = Find(chart, "ui"), qa = Find(chart, "qa");
  const auto live = Find(chart, "live");
  const auto right = [](Rect r) { return r.x + r.width; };
  const auto close = [](float a, float b) { return std::abs(a - b) < .01F; };
  Check(qa.kind == DiagramElementKind::Task && live.kind == DiagramElementKind::Milestone,
        "Schedule element kinds");
  Check(right(api.bounds) < right(ui.bounds) && close(qa.bounds.x, right(ui.bounds)),
        "Later prerequisite sets the start");
  Check(close(right(qa.bounds), Middle(live.bounds).x), "Milestone follows acceptance");
  auto hit = chart.HitTest(Middle(live.bounds));
  Check(hit && hit->id == "live" && hit->source_range.begin == source.find("Go live"), "Milestone source");
  const auto svg = chart.ToSvg();
  for (const auto label : {"Library launch", "03/02", "03/17", "Release", "Critical"})
    Check(svg.find(label) != std::string::npos, label);
  auto leap = Render("gantt\nReview :b, after a, 1d\n准备 :a, 2024-02-28, 2024-03-01\nTest :1w");
  auto a = Find(leap, "a"), b = Find(leap, "b");
  Check(close(a.bounds.width, 2 * b.bounds.width) && close(right(a.bounds), b.bounds.x),
        "Leap day and forward reference");
  Check(close(Find(leap, "task3").bounds.width, 7 * b.bounds.width), "Week and implicit predecessor");
  auto day = Render("gantt\nCutover :milestone, 2025-01-01, 0d");
  Check(day.ToSvg().find("2025-01-01") != std::string::npos, "Single milestone axis");
  auto span = Render("gantt\nHistory :0001-01-01, 9999-12-31");
  Check(span.MeasuredSize().width < 2000 && span.ToSvg().size() < 16000, "Bounded date axis");
  auto narrow = Render("gantt\nA :2024-02-01, 1d\nB :2024-02-02, 4w");
  const auto row = Find(narrow, "task1");
  auto name = narrow.HitTest({DiagramLayoutOptions{}.padding.left + 10, Middle(row.bounds).y});
  Check(name && name->id == row.id, "Task name hit");
}

void RequirementRouting() {
  const auto source = preview::kSamples[9];
  const auto graph = CheckGraphPresets(source);
  const auto tests = Find(graph, "RenewalTests").bounds;
  Check(EdgeHit(graph, 3).line.front() != EdgeHit(graph, 4).line.front(), "Separate shared test connections");
  for (int i = 0; i < 6; ++i) {
    const auto& hit = EdgeHit(graph, i);
    const auto label = graph.HitTest(Middle(hit.label));
    Check(label && label->id == "edge:" + std::to_string(i), "Traceability label hit");
    if (i == 3 || i == 4) {
      const auto child = Find(graph, i == 3 ? "Holds" : "DueDate").bounds;
      Check(std::abs(hit.line.front().y - tests.y) < .01F &&
                std::abs(hit.line.back().y - child.y - child.height) < .01F, "Verification points to requirement");
    }
  }
  auto palette = DiagramPalette::Dark();
  palette.requirement_header_fill = Color::Rgb(34, 45, 56);
  palette.element_header_fill = Color::Rgb(56, 67, 78);
  palette.return_edge = Color::Rgb(123, 45, 67);
  const auto svg = Render(source, {.palette = palette, .layout_mode = DiagramLayoutMode::Orthogonal,
                                   .appearance = DiagramAppearance::Layered}).ToSvg();
  Check(svg.find("rgb(34,45,56)") != svg.npos && svg.find("rgb(56,67,78)") != svg.npos &&
            svg.find("rgb(123,45,67)") == svg.npos, "Trace roles independent of return edges");
  const std::string peers = R"(requirementDiagram
    requirement Root {
      id: R
    }
    requirement A {
      text: Read
      risk: Low
    }
    requirement B {
      text: Write
    }
    Root - contains -> A
    Root - contains -> B)";
  const auto aligned = CheckGraphPresets(peers);
  Check(Find(aligned, "A").bounds.height == Find(aligned, "B").bounds.height, "Align adjacent card edges");
  for (std::string direction : {"LR", "RL", "BT"}) {
    auto rotated = std::string(source);
    rotated.replace(rotated.find("TB"), 2, direction);
    CheckGraphPresets(rotated);
  }
}

void Requirements() {
  const auto source = preview::kSamples[9];
  const auto layout = Render(source);
  const auto svg = layout.ToSvg();
  Check(layout.Document().Type() == DiagramType::Requirement && layout.Elements().size() == 12,
        "Requirements with shared verification");
  const auto parent = Find(layout, "Renewal"), child = Find(layout, "Holds"), test = Find(layout, "RenewalTests");
  Check(parent.kind == DiagramElementKind::Requirement && test.kind == DiagramElementKind::RequirementElement,
        "Requirement kinds");
  Check(child.bounds.y > parent.bounds.y && test.bounds.y > child.bounds.y, "Requirement levels");
  Check(svg.find("R-02") != svg.npos && svg.find("Risk high") != svg.npos, "Requirement metadata");
  const auto range = child.source_range;
  Check(source.substr(range.begin, range.end - range.begin).ends_with('}'), "Whole requirement block");
  const auto hit = layout.HitTest(Middle(test.bounds));
  Check(hit && hit->id == test.id && Find(layout, "edge:3").label == "verifies", "Requirement hit");
  const std::string declarations = R"(requirementDiagram
  "借阅 规则" <- satisfies - api
  requirement "借阅 规则" {
    id: "R-01"
    text: "图书已被预约时不可续借。超过借阅期限后需要联系工作人员。"
    risk: High
    verifymethod: Inspection
  }
  element api {
    type: "Library API"
    docref: "docs/api"
  })";
  auto forward = declarations;
  const auto start = forward.find('"');
  forward.replace(start, forward.find('\n', start) - start, "api - satisfies -> \"借阅 规则\"");
  const auto reversed = Render(declarations);
  Check(reversed.ToSvg() == Render(forward).ToSvg(), "Forward references and reversed syntax");
  Check(Find(reversed, "借阅 规则").bounds.width < 22.F * DiagramLayoutOptions{}.font_size,
        "CJK description wrapping");
  Check(reversed.ToSvg().find("docs/api") != svg.npos, "Element reference");
  for (const std::string dir : {"TB", "BT", "LR", "RL"}) {
    const auto graph = Render("requirementDiagram\ndirection " + dir +
                              "\nphysicalRequirement A {\n}\ndesignConstraint B {\n}\nA - contains -> B");
    const auto a = Middle(Find(graph, "A").bounds), b = Middle(Find(graph, "B").bounds);
    Check(dir == "TB" ? a.y < b.y : dir == "BT" ? a.y > b.y : dir == "LR" ? a.x < b.x : a.x > b.x,
          "Requirement direction");
  }
  for (const std::string type : {"contains", "copies", "derives", "satisfies", "verifies", "refines", "traces"}) {
    const auto graph = Render("requirementDiagram\ninterfaceRequirement A {\n}\nperformanceRequirement B {\n}\n"
                              "A - " + type + " -> B");
    Check(Find(graph, "edge:0").label == type, "Requirement relationship");
  }
}

void SwimlaneRouting() {
  const auto source = preview::kSamples[10];
  const auto layout = CheckGraphPresets(source);
  const auto classic = Render(source);
  for (auto id : {"reader", "loan", "catalog", "A", "D", "G"})
    Check(Find(layout, id).bounds == Find(classic, id).bounds, "Keep the original lane slots");
  for (int i : {3, 4}) {
    const auto& hit = EdgeHit(layout, i);
    Check(hit.line.size() == 2 && hit.label.y + hit.label.height < hit.line.front().y,
          "Detached decision caption above the lane crossing");
    const auto link = layout.HitTest(Middle(hit.label));
    Check(link && link->id == "edge:" + std::to_string(i), "Lane caption selects its edge");
  }
  Check(EdgeHit(layout, 2).line.size() > 4, "Round both handoff corners");
  auto palette = DiagramPalette::Light();
  palette.return_edge = Color::Rgb(83, 76, 145);
  palette.decision_fill = Color::Rgb(244, 223, 189);
  for (std::string direction : {"TB", "BT", "LR", "RL"}) {
    const auto lanes = Render("swimlane " + direction +
        "\nsubgraph L\nA{Retry?} --> B --> C --> D\nend\nA --> A\nD --> D\nD --> D",
        {.palette = palette, .layout_mode = DiagramLayoutMode::Orthogonal, .edge_corner_radius = 0});
    auto track = [&](int i) {
      const auto& path = EdgeHit(lanes, i).line;
      Check(path.size() == 6, "Keep the outer loop track");
      return direction == "TB" || direction == "BT" ? path[2].x : path[2].y;
    };
    Check(track(3) == track(4) && track(4) != track(5), "Only disjoint returns share an outside track");
    Check(lanes.ToSvg().find("rgb(83,76,145)") != std::string::npos &&
              lanes.ToSvg().find("rgb(244,223,189)") != std::string::npos, "Swimlane palette overrides");
  }
}

void Swimlanes() {
  const auto source = preview::kSamples[10];
  const auto layout = Render(source);
  Check(layout.Document().Type() == DiagramType::Swimlane && layout.Elements().size() == 18, "Lane elements");
  const auto reader = Find(layout, "reader"), loan = Find(layout, "loan"), catalog = Find(layout, "catalog");
  const auto a = Find(layout, "A"), d = Find(layout, "D"), h = Find(layout, "H");
  Check(reader.kind == DiagramElementKind::Group && reader.bounds.x < loan.bounds.x &&
            loan.bounds.x < catalog.bounds.x, "Declared lane order");
  const auto centerError = std::max({std::abs(Middle(a.bounds).x - Middle(reader.bounds).x),
                                     std::abs(Middle(h.bounds).x - Middle(reader.bounds).x),
                                     std::abs(Middle(d.bounds).x - Middle(loan.bounds).x)});
  Check(centerError < .001F, "Tasks stay centered in their lane");
  Check(a.bounds.y < d.bounds.y && d.bounds.y < h.bounds.y, "Process progression");
  const auto title = layout.HitTest(Middle(reader.bounds));
  Check(title && title->id == "reader" && !layout.HitTest({Middle(reader.bounds).x, a.bounds.y - 5}),
        "Lane header and blank area");
  const auto yes = Find(layout, "edge:3"), no = Find(layout, "edge:4");
  const auto left = layout.HitTest(Middle(yes.bounds)), right = layout.HitTest(Middle(no.bounds));
  Check(left && right && left->label == "Yes" && right->label == "No", "Cross-lane decisions");
  Check(source.substr(left->source_range.begin, left->source_range.end - left->source_range.begin) == "D -->|Yes| E",
        "Branch source");
  Check(layout.ToSvg() == Render(source).ToSvg(), "Stable lane geometry");

  // Fractional coordinates exercise the difference between a translated path and its measured bounds.
  auto fractional = Render(source, {.font_size = 15.3F, .node_spacing = 71.8F});
  const auto& scene = huxerui::diagram::detail::LayoutAccess::Get(fractional);
  const auto accent = Color::Rgb(243, 14, 111);
  const auto style = scene.Highlight(DiagramElementKey{DiagramElementKind::Node, "D"}, false, accent);
  Drawing drawing;
  PaintContext paint(drawing, {0, 0, scene.size.width, scene.size.height});
  scene.Paint(paint, {}, {}, style);
  paint.Finish();
  bool contour = false;
  for (const auto& command : drawing.Commands()) {
    if (const auto* border = std::get_if<DrawBorderCommand>(&command))
      Check(border->color != accent, "Unexpected rectangular decision highlight");
    if (const auto* path = std::get_if<StrokePathCommand>(&command)) contour |= path->brush == Brush(accent);
  }
  Check(contour, "Selected decision follows the diamond contour");
  for (const std::string dir : {"TB", "TD", "BT", "LR", "RL"}) {
    const auto graph = Render("swimlane-beta " + dir + R"(
    subgraph one [读者]
      A([Start]) --> B(Check)
    end
    subgraph two [借阅]
      C{Ready?} --> D((End))
    end
    B -->|Handoff| C
    C -->|Retry| A
    B --> B)");
    const auto x = Middle(Find(graph, "A").bounds), y = Middle(Find(graph, "B").bounds);
    const auto z = Middle(Find(graph, "C").bounds);
    Check(dir == "LR" ? x.x < y.x : dir == "RL" ? x.x > y.x : dir == "BT" ? x.y > y.y : x.y < y.y,
          "Lane direction");
    Check(dir == "LR" || dir == "RL" ? z.y > y.y : z.x > y.x, "Perpendicular grouping");
    Check(graph.ToSvg().find("Retry") != std::string::npos, "Return track label");
  }
  const std::string early = "swimlane\nA --> B\nsubgraph L\nA\nB\nend";
  const auto declared = Render(early);
  Check(Find(declared, "B").source_range.begin == early.rfind('B'), "Forward reference uses lane declaration");
  const auto shared = Render("swimlane\nsubgraph First\nA[Original]\nend\nsubgraph Second\nA[Duplicate]\nB\nend");
  Check(Find(shared, "A").label == "Original" && !shared.Document().Diagnostics().empty() &&
            !shared.Document().HasErrors(), "First lane retains shared node");
  Render("swimlane\nsubgraph Lane\nA --> B --> C --> A\nA --> C\nA -->|Other| B\nend");
}

void Diagnostics() {
  auto fails = [](std::string_view input, DiagramErrorCode code, DiagramParseOptions opts = {}) {
    const auto doc = ParseMermaid(input, opts);
    Check(doc.HasErrors() && doc.Diagnostics().back().code == code,
          "Unexpected diagnostic for " + std::string(input));
    Check(!LayoutDiagram(doc).Succeeded(), "Invalid source laid out");
    return doc.Diagnostics().back().range;
  };
  fails("", DiagramErrorCode::EmptyDiagram);
  fails("swimlane XY\nsubgraph L\nA\nend", DiagramErrorCode::InvalidSyntax);
  fails("swimlane\nsubgraph A\nsubgraph B\nX\nend\nend", DiagramErrorCode::InvalidSyntax);
  fails("swimlane\nsubgraph A\nX\nend\nX --> Y", DiagramErrorCode::InvalidSyntax);
  fails("swimlane\nsubgraph A\nX", DiagramErrorCode::InvalidSyntax);
  fails("swimlane\nsubgraph A\nX\nend\nsubgraph A\nY\nend", DiagramErrorCode::InvalidSyntax);
  fails(preview::kSamples[10], DiagramErrorCode::LimitExceeded, {.max_nodes = 3});
  fails(preview::kSamples[10], DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  fails("requirementDiagram\nrequirement A {\nrisk: urgent\n}", DiagramErrorCode::InvalidSyntax);
  fails("requirementDiagram\nrequirement A {\nverifymethod: none\n}", DiagramErrorCode::InvalidSyntax);
  fails("requirementDiagram\nrequirement A {\nid: 2\nid: 3\n}", DiagramErrorCode::InvalidSyntax);
  fails("requirementDiagram\nrequirement A {\n}\nelement A {\n}", DiagramErrorCode::InvalidSyntax);
  fails("requirementDiagram\nrequirement A {\nid: 2", DiagramErrorCode::InvalidSyntax);
  fails("requirementDiagram\nelement A {\nrisk: low\n}", DiagramErrorCode::InvalidSyntax);
  const std::string unknown_verifier = "requirementDiagram\nrequirement A {\n}\nB - verifies -> A";
  const auto where = fails(unknown_verifier, DiagramErrorCode::InvalidSyntax);
  Check(unknown_verifier.substr(where.begin, where.end - where.begin) == "B - verifies -> A", "Unknown verifier range");
  fails(preview::kSamples[9], DiagramErrorCode::LimitExceeded, {.max_nodes = 3});
  fails(preview::kSamples[9], DiagramErrorCode::LimitExceeded, {.max_edges = 2});
  fails("gantt\nTask :2026-02-29, 2d", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nTask :2024-02-10, 2024-02-01", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nTask :2024-01-01, 0d", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nTask :9999-12-31, 1d", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nTask :2024-01-01, 300000000w", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nA :a, after b, 1d\nB :b, after a, 2d", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nA :a, 2025-01-01, 1d\nB :a, after a, 1d", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nexcludes weekends\nA :2025-01-01, 2d", DiagramErrorCode::InvalidSyntax);
  fails("gantt\ndateFormat DD-MM-YYYY", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nA :2025-01-01, 2h", DiagramErrorCode::InvalidSyntax);
  fails("gantt\nsection A\nTask :2025-01-01, 1d", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  fails("gantt\nA :2025-01-01, 1d\nB :1w\nC :1d", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  const std::string missing = "gantt\nsection 测试\n  验收 :after absent, 1d\nEnd :1d";
  const auto dependency = fails(missing, DiagramErrorCode::InvalidSyntax);
  Check(missing.substr(dependency.begin, dependency.end - dependency.begin) == "验收 :after absent, 1d",
        "Unknown dependency source range");
  fails("architecture\nservice x in absent", DiagramErrorCode::InvalidSyntax);
  fails("architecture\nservice x\nx:Q --> R:x", DiagramErrorCode::InvalidSyntax);
  fails("architecture\nservice x\nx:R --> L:missing", DiagramErrorCode::InvalidSyntax);
  fails("architecture\ngroup a in b\ngroup b in a", DiagramErrorCode::InvalidSyntax);
  fails("architecture\ngroup a\nservice a", DiagramErrorCode::InvalidSyntax);
  fails("architecture\nservice a(missing)", DiagramErrorCode::InvalidSyntax);
  fails("architecture\nservice a\njunction j", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  fails("architecture\ngroup a\ngroup b in a", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  fails("architecture\njunction j\nservice b\nj:L -- R:b\nj:R -- T:b", DiagramErrorCode::LimitExceeded,
        {.max_edges = 1});
  fails("usecase\nactor A\nA ..> : include B", DiagramErrorCode::InvalidSyntax);
  fails("usecase\nA --|> B\nactor B", DiagramErrorCode::InvalidSyntax);
  fails("usecase\nsystemBoundary X\nY", DiagramErrorCode::InvalidSyntax);
  fails("usecase\nsystemBoundary X\nsystemBoundary Y", DiagramErrorCode::InvalidSyntax);
  fails("usecase\nA -->", DiagramErrorCode::InvalidSyntax);
  fails("usecase\nA -- B\nA -- C", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  fails("mindmap\nA\nB", DiagramErrorCode::InvalidSyntax);
  fails("mindmap\nid((name)", DiagramErrorCode::InvalidSyntax);
  fails("mindmap\na(X)\n  a(Y)", DiagramErrorCode::InvalidSyntax);
  fails("mindmap\nA\n B\n  C", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  fails("mindmap\nA\n B\n C", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  fails("stateDiagram\nstate A {\n--\nB\n}", DiagramErrorCode::InvalidSyntax);
  fails("stateDiagram\nA\n--\nB", DiagramErrorCode::InvalidSyntax);
  fails("stateDiagram\nstate A {\nB", DiagramErrorCode::InvalidSyntax);
  fails("stateDiagram-v2\n[*] -->", DiagramErrorCode::InvalidSyntax);
  fails("stateDiagram\nstate A <<bad>>", DiagramErrorCode::InvalidSyntax);
  fails("stateDiagram\nnote right of A\ntext", DiagramErrorCode::InvalidSyntax);
  fails("stateDiagram\nstate A {\nstate B {\nC\n}\n}", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  fails("stateDiagram\n[*] --> S\nS --> [*]", DiagramErrorCode::LimitExceeded, {.max_nodes = 2});
  fails("stateDiagram\nA --> B\nB --> C", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  fails("erDiagram\nA ||--|o B : bad", DiagramErrorCode::InvalidSyntax);
  fails("erDiagram\nA ||--|{ B", DiagramErrorCode::InvalidSyntax);
  fails("erDiagram\nA {\nint id PK", DiagramErrorCode::InvalidSyntax);
  fails("erDiagram\nA { int id PK, BAD }", DiagramErrorCode::InvalidSyntax);
  fails("erDiagram\nA ||..|| B : is", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  fails("erDiagram\nA ||--|| B : is\nB ||--|| C : is", DiagramErrorCode::LimitExceeded, {.max_edges = 1});
  const std::string broken = "erDiagram\r\n  TEST {\r\n  int\r\n}";
  auto attr = fails(broken, DiagramErrorCode::InvalidSyntax);
  Check(broken.substr(attr.begin, attr.end - attr.begin) == "int", "ER syntax error range");
  fails("pie\n\"A\":1", DiagramErrorCode::UnsupportedDiagram);
  fails("graph TD\nA[\xC0\xA0]", DiagramErrorCode::InvalidUtf8);
  fails("graph TD\nA", DiagramErrorCode::InputTooLarge, {.max_input_bytes = 4});
  fails("graph TD\nA --> B", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  fails("graph TD\nA & B --> C & D", DiagramErrorCode::LimitExceeded, {.max_edges = 3});
  fails("sequenceDiagram\nparticipant A\nactor B", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  fails("sequenceDiagram\nalt A\nloop B", DiagramErrorCode::LimitExceeded, {.max_nesting = 1});
  fails("sequenceDiagram\nA-->>-B: error", DiagramErrorCode::InvalidSyntax);
  fails("classDiagram\nclass A {\n+start()", DiagramErrorCode::InvalidSyntax);
  fails("flowchart LR\nsubgraph group\nA --> B", DiagramErrorCode::InvalidSyntax);
  fails("classDiagram\n<<interface>>", DiagramErrorCode::InvalidSyntax);
  fails("classDiagram\nnote \"One\"\nnote \"Two\"", DiagramErrorCode::LimitExceeded, {.max_nodes = 1});
  fails("sequenceDiagram\nautonumber 2 3 x\nA->>B: Test", DiagramErrorCode::InvalidSyntax);
  std::string row = "flowchart LR; A --> B; B -->";
  auto failure = fails(row, DiagramErrorCode::InvalidSyntax);
  Check(row.substr(failure.begin, failure.end - failure.begin) == "B -->", "Semicolon diagnostic range");
  std::string text = "graph TD\r\n  A --> B\r\n  B -->";
  auto range = fails(text, DiagramErrorCode::InvalidSyntax);
  Check(text.substr(range.begin, range.end - range.begin) == "B -->", "Input byte range");
  bool threw = false;
  try {
    ParseMermaid("graph LR", {.max_nodes = 0});
  } catch (const std::invalid_argument&) {
    threw = true;
  }
  Check(threw, "Invalid limits");
}

void CacheAndExport() {
  DiagramCache cache(1);
  const std::string text = "flowchart TD\nA[Start] --> B[Finish]";
  const auto doc = cache.Parse(text);
  Check(doc == cache.Parse(text), "Cache reuse");
  DiagramLayout layout;
  WithMeasurer([&](TextMeasurer* measurer) {
    auto place = [&](DiagramLayoutOptions options = {}) {
      return cache.Layout(doc, options, measurer);
    };
    auto a = place();
    Check(a.Succeeded() && a.Value() == place().Value(), "Scene reuse");
    auto big = place({.font_size = 24, .palette = DiagramPalette::Dark()});
    Check(big.Succeeded() && big->MeasuredSize().height > a->MeasuredSize().height && a->ToSvg() != big->ToSvg(),
          "Resolved style cache key");
    Check(place().Value() != a.Value(), "Placement eviction");
    Check(cache.Parse(text, {.max_nodes = 1}).HasErrors(), "Parse cache limits");
    cache.Clear();
    Check(doc != cache.Parse(text), "Clear");
    layout = a.Value();
  });
  Check(layout.ToSvg() == Render(text).ToSvg(), "Deterministic render");
  Check(!layout.ToDrawing().Commands().empty(), "No drawing commands");
#if !defined(__ANDROID__)
  const auto image = layout.RenderBitmap(2.F, Color::White());
  Check(image.Succeeded(), "Bitmap rendering failed");
  Check(std::abs(image->PixelWidth() - 2 * layout.MeasuredSize().width) <= 1, "Pixel scale");
  const auto pixels = image->Pixels();
  Check(pixels.size() > 16 && pixels.front() == std::byte{255}, "White background");
  Check(std::any_of(pixels.begin(), pixels.end(), [](auto b) { return b != std::byte{255}; }), "No diagram ink");
#endif
  const DiagramLayout empty;
  Check(empty.Empty() && empty.ToSvg().empty() && !empty.RenderBitmap().Succeeded(), "Empty export");
  bool threw = false;
  try {
    layout.ToSvg({.scale = 0});
  } catch (const std::invalid_argument&) {
    threw = true;
  }
  Check(threw, "Invalid scale");
}

void PlantViews() {
  const auto root = []() -> View {
    return FlatTheme {
      Column {
        Diagram("@startuml\n:Reader: --> (Search)\n@enduml")
          .ErrorMode(DiagramErrorMode::Empty)
          .Key("auto-uml"),
        Diagram(":Reader: --> (Search)")
          .ParseWith({.language = DiagramLanguage::PlantUml})
          .ErrorMode(DiagramErrorMode::Empty)
          .Key("body-uml"),
      }
    };
  };
  const Application app(root, {.show_debug_overlay = false});
  UiTest ui(app, {.viewport = {640, 800}});
  const auto automatic = ui.Find(UiSelector::Key("auto-uml")).One().size;
  const auto body = ui.Find(UiSelector::Key("body-uml")).One().size;
  Check(automatic.width > 0 && automatic.height > 0 && automatic == body, "View input language and detection");
}

void ViewInteractions() {
  static std::string selected;
  static const auto layout = Render("flowchart LR\nA[Open] --> B[Close]");
  const auto root = []() -> View {
    return FlatTheme {
      Column {
        Diagram(layout)
          .Zoomable()
          .OnElementClick([](const DiagramElement& e) { selected = e.id; })
          .With(Frame{.width = 132.F})
          .Key("scaled"),
        Diagram(layout.Document())
          .Overflow(DiagramOverflow::HorizontalScroll)
          .With(Frame{.width = 132.F})
          .Key("scroll"),
        Diagram("graph TD\nA -->").ErrorMode(DiagramErrorMode::ShowDiagnostics),
      }.With(CrossAlign(CrossAxisAlignment::Start))
    };
  };
  const Application app(root, {.show_debug_overlay = false});
  UiTest ui(app, {.viewport = {320, 480}});
  auto region = ui.Find(UiSelector::Key("scaled")).One().bounds;
  Check(region.height < ui.Find(UiSelector::Key("scroll")).One().size.height, "Scale and scroll");
  auto pos =
      Middle(Find(layout, "A").bounds) * (region.width / layout.MeasuredSize().width) + Point{region.x, region.y};
  auto tap = [&](Point at) {
    PointerEvent event{.type = PointerEventType::Down,
                       .pointer_id = 7,
                       .position = at,
                       .device_kind = PointerDeviceKind::Touch,
                       .changed_button = PointerButton::Primary,
                       .pressed_buttons = PointerButton::Primary};
    ui.SendPointer(event);
    event.type = PointerEventType::Up;
    event.pressed_buttons = PointerButton::None;
    ui.SendPointer(event);
    ui.Pump();
  };
  tap(pos);
  Check(selected == "A", "Scaled hit callback");
  auto before = ui.CaptureSnapshot();
  ui.SendScroll({.position = pos, .delta_y = -120});
  ui.Pump();
  Check(ui.CaptureSnapshot() != before, "Scroll zoom");
  selected.clear();
  tap(Middle(region) + (pos - Middle(region)) * std::exp(.30F));
  Check(selected == "A", "Zoomed hit callback");
  ui.SetWindowMetrics({.viewport = {960, 540}});
  ui.Pump();
}

[[huxerui::composable]] View ControlledDiagram(DiagramLayout layout, DiagramOverflow mode,
                                             DiagramController* handle) {
  auto controller = UseDiagramController();
  *handle = controller;
  return FlatTheme {
    Diagram(layout)
      .Overflow(mode)
      .Zoomable()
      .Controller(controller)
      .With(Frame{.width = 128.F, .height = 84.F}),
  };
}

void Navigation() {
  static DiagramController controller;
  static DiagramOverflow mode;
  Check(controller.Zoom() == 1 && !controller.ZoomBy(2) && !controller.ResetView(), "Unbound handle");
  static const auto layout = Render("graph LR\nA --> B --> C --> D --> E");
  const auto svg = layout.ToSvg();
  for (auto policy : {DiagramOverflow::ScaleDown, DiagramOverflow::Clip, DiagramOverflow::HorizontalScroll}) {
    mode = policy;
    const Application app([]() -> View {
      return ControlledDiagram(layout, mode, &controller);
    }, {.show_debug_overlay = false});
    UiTest ui(app, {.viewport = {200, 120}});
    const auto original = ui.CaptureSnapshot();
    Check(!controller.ZoomBy(0) && !controller.ZoomBy(-1) && !controller.ZoomBy(INFINITY), "Bad zoom");
    Check(!controller.FocusElement({DiagramElementKind::Edge, "E"}), "Wrong element kind");
    Check(controller.FocusElement({DiagramElementKind::Node, "E"}), "Focus last node");
    ui.Pump();
    Check(ui.CaptureSnapshot() != original, "Focus moves viewport");
    Check(controller.ZoomBy(100) && controller.Zoom() == 12.F, "Upper zoom limit");
    ui.Pump();
    Check(controller.ZoomBy(.01F) && controller.Zoom() == 1.F, "Lower zoom limit");
    Check(controller.ResetView(), "Reset accepted");
    ui.Pump();
    Check(ui.CaptureSnapshot() == original, "Reset restores initial transform");
    Check(layout.ToSvg() == svg, "Navigation changed export");
  }
  Check(!controller.ResetView(), "Detached controller");
}

struct SelectionFixture {
  static inline State<std::optional<DiagramElementKey>> selected;
  static inline State<bool> related;
  static inline bool accept = false;
  static inline int requests = 0, clicks = 0;

  static void Test();
};

[[huxerui::composable]] View SelectableDiagram(DiagramLayout layout) {
  using Test = SelectionFixture;
  Test::selected = UseState(std::optional<DiagramElementKey>{});
  Test::related = UseState(false);
  return FlatTheme {
    Column {
      Diagram(layout)
        .Selection(Test::selected)
        .HighlightRelated(Test::related)
        .OnSelectionRequested([](std::optional<DiagramElementKey> next) {
          ++Test::requests;
          if (Test::accept) Test::selected = next;
        })
        .OnElementClick([](const DiagramElement&) { ++Test::clicks; })
        .Key("select"),
      Diagram(layout).Key("other"),
    }.With(CrossAlign(CrossAxisAlignment::Start))
  };
}

void SelectionFixture::Test() {
  static const auto layout = Render("graph LR\nA --> B{Ready?} --> C --> D");
  const Application app([]() -> View {
    return SelectableDiagram(layout);
  }, {.show_debug_overlay = false});
  UiTest ui(app, {.viewport = {960, 480}});
  const auto svg = layout.ToSvg();
  const auto base = ui.CaptureSnapshot();
  const auto area = ui.Find(UiSelector::Key("select")).One().bounds;
  const auto origin = Point{area.x + (area.width - layout.MeasuredSize().width) / 2, area.y};
  const auto center = origin + Middle(Find(layout, "B").bounds);
  auto tap = [&](Point at, bool drag = false) {
    PointerEvent e{.type = PointerEventType::Down, .pointer_id = 7, .position = at,
                   .device_kind = PointerDeviceKind::Touch, .changed_button = PointerButton::Primary,
                   .pressed_buttons = PointerButton::Primary};
    ui.SendPointer(e);
    if (drag) {
      e.type = PointerEventType::Move;
      e.position.x += 12;
      ui.SendPointer(e);
    }
    e.type = PointerEventType::Up;
    e.pressed_buttons = PointerButton::None;
    ui.SendPointer(e);
    ui.Pump();
  };
  tap(center);
  Check(requests == 1 && clicks == 1 && ui.CaptureSnapshot() == base, "Selection is controlled");
  accept = true;
  tap(center);
  const auto outline = ui.CaptureSnapshot();
  Check(selected->has_value() && selected->value().id == "B" && outline != base, "Select diamond");
  related = true;
  ui.Pump();
  Check(ui.CaptureSnapshot() != outline, "Direct neighbors");
  tap(center, true);
  Check(requests == 2 && clicks == 2, "Drag must not select");
  tap(origin + Point{2, 2});
  Check(!selected->has_value() && requests == 3 && clicks == 2 && ui.CaptureSnapshot() == base, "Clear on blank");
  selected = DiagramElementKey{DiagramElementKind::Edge, "edge:0"};
  ui.Pump();
  Check(ui.CaptureSnapshot() != base && layout.ToSvg() == svg, "Connector highlight is view-only");
  selected = DiagramElementKey{DiagramElementKind::Node, "missing"};
  ui.Pump();
  Check(ui.CaptureSnapshot() == base && requests == 3, "Missing key and programmatic requests");
}

void GraphAppearance() {
  const auto source = "flowchart LR; A([Draft]) --> B{Review}; B --> C[Edit]; C --> B";
  DiagramLayoutOptions options{.layout_mode = DiagramLayoutMode::Orthogonal};
  const auto plain = Render(source, options);
  options.appearance = DiagramAppearance::Layered;
  const auto layered = Render(source, options);
  Check(plain.MeasuredSize() == layered.MeasuredSize() && plain.ToSvg() != layered.ToSvg(),
        "Layered colors preserve layout");
  for (const auto& item : plain.Elements()) {
    const auto other = Find(layered, item.id);
    Check(item.bounds == other.bounds && item.source_range.begin == other.source_range.begin,
          "Appearance preserves geometry and source");
  }
  Check(EdgeHit(plain, 2).line == EdgeHit(layered, 2).line, "Appearance preserves routing");
  auto palette = DiagramPalette::Dark();
  palette.decision_fill = Color::Rgb(11, 22, 33);
  palette.return_edge = Color::Rgb(33, 44, 55);
  palette.class_header_fill = Color::Rgb(44, 55, 66);
  palette.port_fill = Color::Rgb(55, 66, 77);
  options.palette = palette;
  options.edge_width = 2.5F;
  options.node_border_width = 3.F;
  const auto svg = Render(source, options).ToSvg();
  Check(svg.find("rgb(11,22,33)") != svg.npos && svg.find("rgb(33,44,55)") != svg.npos &&
            svg.find("stroke-width=\"2.5\"") != svg.npos && svg.find("stroke-width=\"3\"") != svg.npos,
        "Custom decision, return and stroke settings");
  const auto broad = Render("flowchart LR; A --> B", {.edge_width = 18.F});
  const auto along = Middle(Find(broad, "edge:0").bounds);
  const auto hit = broad.HitTest(along + Point{0, 8.F});
  Check(hit && hit->id == "edge:0", "Hit the full visible width of a thick edge");
  const auto explicitStyle = Render(std::string(source) + "; style B fill:#abcdef,stroke-width:4px", options).ToSvg();
  Check(explicitStyle.find("rgb(171,205,239)") != svg.npos && explicitStyle.find("rgb(11,22,33)") == svg.npos &&
            explicitStyle.find("stroke-width=\"4\"") != svg.npos, "Explicit source overrides palette and width");
  Check(Render(preview::kSamples[2], options).ToSvg().find("rgb(44,55,66)") != svg.npos, "Class header fill");
  const auto component = Render(preview::kPlantSamples[7].source, options).ToSvg();
  Check(component.find("rgb(55,66,77)") != svg.npos && component.find("rgb(219,234,254)") != svg.npos,
        "Port color preserves explicit PlantUML fill");
  for (float bad : {-1.F, 0.F, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
    try {
      Diagram(source).EdgeWidth(bad);
      Check(false, "Invalid connector width accepted");
    } catch (const std::invalid_argument&) {
    }
    try {
      Diagram(source).Style({.node_border_width = bad});
      Check(false, "Invalid node border width accepted");
    } catch (const std::invalid_argument&) {
    }
  }
  WithMeasurer([&](TextMeasurer* measurer) {
    DiagramCache cache(4);
    auto doc = cache.Parse(source);
    const auto first = cache.Layout(doc, options, measurer).Value();
    options.appearance = DiagramAppearance::Classic;
    const auto second = cache.Layout(doc, options, measurer).Value();
    options.layout_mode = DiagramLayoutMode::Classic;
    Check(first != second && second != cache.Layout(doc, options, measurer).Value(), "Style-aware scene cache");
  });
}

void AdaptiveOptions() {
  WithMeasurer([](TextMeasurer* measurer) {
    DiagramCache cache(4);
    for (auto i : {1, 6, 8}) {
      const auto doc = cache.Parse(preview::kSamples[i]);
      const auto base = cache.Layout(doc, {}, measurer).Value();
      DiagramLayoutOptions options{.layout_mode = DiagramLayoutMode::Adaptive};
      const auto adaptive = cache.Layout(doc, options, measurer).Value();
      Check(base != adaptive && base.ToSvg() != adaptive.ToSvg(), "Adaptive layout cache key");
      options.appearance = DiagramAppearance::Layered;
      const auto styled = cache.Layout(doc, options, measurer).Value();
      Check(adaptive != styled && styled == cache.Layout(doc, options, measurer).Value(),
            "Reuse matching adaptive appearance");
      for (const auto& item : base.Elements()) {
        const auto enhanced = Find(styled, item.id);
        Check(item.kind == enhanced.kind && item.label == enhanced.label &&
                  item.source_range == enhanced.source_range, "Stable identity across layouts");
      }
    }
  });
  const Application app([]() -> View {
    const auto source = "gantt\nPlan :a, 2026-03-02, 1d\nBuild :after a, 3d";
    return FlatTheme {
      ProvideEnvironment(
        DiagramStyle{.layout_mode = DiagramLayoutMode::Adaptive, .appearance = DiagramAppearance::Layered},
        Column {
          Diagram(source).Key("adaptive"),
          Diagram(source).LayoutMode(DiagramLayoutMode::Classic).Key("classic"),
        }
      ),
    };
  }, {.show_debug_overlay = false});
  UiTest ui(app, {.viewport = {900, 700}});
  Check(ui.Find(UiSelector::Key("adaptive")).One().size.height > ui.Find(UiSelector::Key("classic")).One().size.height,
        "Adaptive style inheritance and view override");
}

void Themes() {
  static const auto body = []() -> View {
    return ProvideEnvironment(
      DiagramStyle{.font_size = 15.F},
      Column {
        Diagram("graph LR\nA --> B").Key("base"),
        Diagram("graph LR\nA --> B").FontSize(30).Key("large"),
      }
    );
  };
  const Application light([]() -> View { return FlatTheme {body()}; }, {.show_debug_overlay = false});
  const Application dark([]() -> View { return FlatDarkTheme {body()}; }, {.show_debug_overlay = false});
  UiTest first(light, {.viewport = {900, 480}});
  UiTest second(dark, {.viewport = {900, 480}});
  Check(first.CaptureSnapshot() != second.CaptureSnapshot(), "Theme adaptation");
  Check(first.Find(UiSelector::Key("large")).One().size.height >
            first.Find(UiSelector::Key("base")).One().size.height,
        "Font override");
  const Application styled([]() -> View {
    const auto source = "graph LR; A --> B; B --> A";
    return FlatTheme {
      ProvideEnvironment(
        DiagramStyle{.layout_mode = DiagramLayoutMode::Orthogonal, .appearance = DiagramAppearance::Layered},
        Column {
          Diagram(source).Key("inherited"),
          Diagram(source)
            .LayoutMode(DiagramLayoutMode::Classic)
            .Appearance(DiagramAppearance::Classic)
            .EdgeSpacing(16.F)
            .EdgeCornerRadius(0.F)
            .EdgeWidth(1.6F)
            .NodeBorderWidth(1.5F)
            .FontFamily(FontFamily::System())
            .Palette(DiagramPalette::Light())
            .Key("override"),
        }
      ),
    };
  }, {.show_debug_overlay = false});
  UiTest overrides(styled, {.viewport = {720, 480}});
  Check(overrides.Find(UiSelector::Key("inherited")).One().size.height >
            overrides.Find(UiSelector::Key("override")).One().size.height,
        "View override takes priority over environment routing");
}

// UiTest has no platform host to open the preview's compiled SVG icons.
struct PreviewResources final : PlatformResources {
  ResourceConfiguration Configuration() const override { return {}; }

  std::optional<InputStream> OpenRead(std::string_view path) override {
    auto stream = File(PREVIEW_RESOURCES "/" + std::string(path)).OpenRead();
    if (!stream.Succeeded()) return std::nullopt;
    return std::move(stream).Value();
  }
};

void Preview() {
  for (const auto source : preview::kSamples) {
    auto diagram = Render(source);
    Check(!diagram.ToSvg().empty(), "Preview SVG");
  }
  for (const auto& sample : preview::kPlantSamples) {
    const auto diagram = Render(sample.source, {.palette = DiagramPalette::Dark()});
    Check(diagram.Document().Diagnostics().empty() && !diagram.ToSvg().empty(), "PlantUML dark preview");
  }
  const Application app(preview::Workspace, {.show_debug_overlay = false});
  UiTest ui(app, {.viewport = {360, 800}, .resource_provider = std::make_shared<PreviewResources>()});
  Check(ui.Find(UiSelector::Key("diagram")).Exists(), "Missing preview diagram");
  const auto routing = ui.Find(UiSelector::Key("layout-mode"));
  const auto colors = ui.Find(UiSelector::Key("layered"));
  Check(routing.One().in_viewport && colors.One().in_viewport, "Compact diagram options");
  const auto enhanced = ui.CaptureSnapshot();
  colors.Tap();
  ui.Pump();
  const auto lines = ui.CaptureSnapshot();
  Check(lines != enhanced, "Preview appearance switch");
  routing.Tap();
  ui.Pump();
  Check(ui.CaptureSnapshot() != lines, "Preview routing switch");
  colors.Tap();
  routing.Tap();
  ui.Pump();
  ui.Find(UiSelector::Key("zoom-in")).Tap();
  Check(ui.Find(UiSelector::Text("125%")).Exists(), "Zoom toolbar");
  ui.Find(UiSelector::Key("fit")).Tap();
  Check(ui.Find(UiSelector::Text("100%")).Exists(), "Reset toolbar");
  const auto languages = ui.Find(UiSelector::Key("language"));
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("PlantUML")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("@startuml")).Exists() && ui.Find(UiSelector::Text("Valid syntax")).Exists(),
        "Switch to PlantUML");
  const auto samples = ui.Find(UiSelector::Key("samples"));
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Activity")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text(":Scan card;")).Exists(), "Select a PlantUML activity");
  Check(routing.One().enabled && colors.One().enabled, "Activity diagram options");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Class")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("class Catalog {")).Exists(), "Select a PlantUML class");
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Mermaid")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("classDiagram")).Exists(), "Keep the diagram family on language change");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Swimlane")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("swimlane TB")).Exists(), "Switch to swimlane");
  Check(routing.One().in_viewport && colors.One().in_viewport, "Swimlane options in compact preview");
  ui.Find(UiSelector::Key("source-3")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Key("locate")).One().enabled, "Swimlane source selection");
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("PlantUML")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("|Loan desk|")).Exists() && routing.One().enabled && colors.One().enabled,
        "PlantUML activity with swimlanes");
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Mermaid")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("swimlane TB")).Exists(), "Return to the Mermaid swimlane sample");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Requirement")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("requirementDiagram")).Exists() &&
            !ui.Find(UiSelector::Key("locate")).One().enabled, "Changing samples clears selection");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Use case")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("usecase")).Exists(), "Switch to use case");
  Check(routing.One().enabled && colors.One().enabled, "Use case layout and appearance options");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Architecture")).Tap();
  ui.Pump();
  Check(routing.One().in_viewport && colors.One().in_viewport, "Architecture options in compact preview");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Mind map")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("mindmap")).Exists(), "Switch to mind map");
  Check(routing.One().in_viewport && colors.One().in_viewport && ui.Find(UiSelector::Text("Adaptive")).Exists(),
        "Compact adaptive mind map preview");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Flowchart")).Tap();
  ui.Pump();
  const auto before = ui.CaptureSnapshot();
  ui.Find(UiSelector::Key("dark")).Tap();
  Check(before != ui.CaptureSnapshot(), "Dark toggle");
  ui.SetWindowMetrics({.viewport = {1024, 768}});
  ui.Pump();
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("PlantUML")).Tap();
  ui.Pump();
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("State")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("state decision <<choice>>")).Exists(), "PlantUML state in wide preview");
  Check(routing.One().enabled && colors.One().enabled, "State diagram options");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Component")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("[Reader app] as App")).Exists(), "PlantUML component in wide preview");
  Check(routing.One().in_viewport && colors.One().in_viewport, "Wide component options");
  routing.Tap();
  colors.Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Key("diagram")).Exists(), "Classic component in dark mode");
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Mermaid")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("sequenceDiagram")).Exists(), "Fallback for PlantUML-only samples");
  Check(ui.Find(UiSelector::Text("Adaptive")).Exists() && colors.One().enabled, "Adaptive sequence preview");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Gantt")).Tap();
  ui.Pump();
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("PlantUML")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("@startgantt")).Exists(), "Keep Gantt when switching to PlantUML");
  Check(ui.Find(UiSelector::Text("Adaptive")).Exists() && colors.One().enabled, "Adaptive Gantt preview");
  routing.Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Key("diagram")).Exists(), "Gantt dependency preview");
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Use case")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("PlantUML source")).Exists(), "PlantUML source heading");
  ui.Find(UiSelector::Key("source-3")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Key("locate")).One().enabled, "Locate an actor from PlantUML source");
  ui.Find(UiSelector::Key("edit")).Tap();
  ui.Pump();
  auto plantEditor = ui.Find(UiSelector::Key("editor"));
  plantEditor.ReplaceText("!include sample.puml");
  Check(ui.Find(UiSelector::Key("diagnostic")).Exists(), "Preprocessor diagnostic");
  plantEditor.ReplaceText(":User: --> (Read)");
  Check(ui.Find(UiSelector::Key("diagram")).Exists(), "Explicit headerless PlantUML preview");
  ui.Find(UiSelector::Key("edit")).Tap();
  ui.Pump();
  languages.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Mermaid")).Tap();
  ui.Pump();
  samples.Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("Flowchart")).Tap();
  ui.Pump();
  const auto source = ui.Find(UiSelector::Key("source"));
  Check(source.Exists(), "Missing source panel");
  const auto grid = ui.Find(UiSelector::Key("grid"));
  const auto dotted = ui.CaptureSnapshot();
  grid.Tap();
  Check(dotted != ui.CaptureSnapshot(), "Grid toggle");
  ui.Find(UiSelector::Key("source-2")).Tap();
  ui.Pump();
  ui.Find(UiSelector::Text("New order  ·  A")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Key("locate")).One().enabled, "Locate from ambiguous source line");
  const auto linked = ui.CaptureSnapshot();
  ui.Find(UiSelector::Key("related")).Tap();
  Check(ui.CaptureSnapshot() != linked, "Preview relationship toggle");
  ui.Find(UiSelector::Key("fit")).Tap();
  const auto expand = ui.Find(UiSelector::Key("expand"));
  expand.Tap();
  Check(!source.Exists() && ui.Find(UiSelector::Key("diagram")).Exists(), "Expanded preview");
  expand.Tap();
  ui.Find(UiSelector::Key("edit")).Tap();
  const auto editor = ui.Find(UiSelector::Key("editor"));
  ui.Pump();
  Check(editor.One().focused, "Edit did not focus the input");
  editor.ReplaceText("invalid");
  Check(ui.Find(UiSelector::Key("diagnostic")).Exists(), "Missing live diagnostic");
  editor.ReplaceText("flowchart LR\nA[借书]; B[还书]; A --> B");
  ui.Find(UiSelector::Key("edit")).Tap();
  ui.Pump();
  Check(ui.Find(UiSelector::Text("A[借书]; B[还书]; A --> B")).Exists(), "Disjoint UTF-8 statements");
  ui.Find(UiSelector::Key("edit")).Tap();
  ui.Pump();
  editor.ReplaceText("sequenceDiagram\nAlice->>Bob: Hi");
  Check(ui.Find(UiSelector::Key("diagram")).Exists(), "Live preview did not recover");
  for (std::size_t i = 3; i < preview::kSamples.size(); ++i) {
    editor.ReplaceText(std::string(preview::kSamples[i]));
    Check(ui.Find(UiSelector::Key("diagram")).One().in_viewport, "Native diagram preview");
  }
  ui.Find(UiSelector::Key("edit")).Tap();
  Check(ui.Find(UiSelector::Key("listing")).Exists(), "Missing formatted source");
  ui.Find(UiSelector::Key("reset")).Tap();
  Check(ui.Find(UiSelector::Text("flowchart TD")).Exists(), "Reset source");
  ui.SetWindowMetrics({.viewport = {360, 800}});
  ui.Pump();
  ui.Find(UiSelector::Key("edit")).Tap();
  ui.SetWindowMetrics({.viewport = {360, 480}});
  ui.Pump();
  Check(editor.One().focused && editor.One().in_viewport, "Compact editor focus");
  for (std::size_t i = 3; i < preview::kSamples.size(); ++i) {
    editor.ReplaceText(std::string(preview::kSamples[i]));
    Check(ui.Find(UiSelector::Text("Valid syntax")).Exists(), "Compact source validation");
  }
  editor.ReplaceText("flowchart TD\nA --> B" + std::string(201, '\n'));
  ui.Find(UiSelector::Key("edit")).Tap();
  Check(ui.Find(UiSelector::Key("diagram")).One().in_viewport, "Return to compact canvas");
}

#if !defined(__ANDROID__)
[[huxerui::composable]] View EncodeButton(std::function<Task<void>()> encode) {
  auto scope = UseTaskScope();
  return Button("Encode").OnClick([scope, encode] { scope.Launch(encode); }).Key("encode");
}

struct EncodingTest {
  inline static Bytes png, jpeg;
  inline static bool done = false;
  inline static std::string error;

  static View Root() {
    return EncodeButton([]() -> Task<void> {
      try {
        std::vector<std::string_view> inputs(preview::kSamples.begin(), preview::kSamples.end());
        for (const auto& sample : preview::kPlantSamples) inputs.push_back(sample.source);
        for (auto source : inputs) {
          const bool adaptive = SupportsLayoutMode(ParseDiagram(source), DiagramLayoutMode::Adaptive);
          auto bitmap = Render(source, {.layout_mode = adaptive ? DiagramLayoutMode::Adaptive
                                                                : DiagramLayoutMode::Orthogonal,
                                        .appearance = DiagramAppearance::Layered}).RenderBitmap();
          Check(bitmap.Succeeded(), "Preview bitmap");
          png = co_await bitmap->EncodeAsync({.format = ImageFormat::Png});
          jpeg = co_await bitmap->EncodeAsync({.format = ImageFormat::Jpeg, .jpeg_quality = 90});
          Verify();
        }
      } catch (const std::exception& ex) {
        error = ex.what();
      }
      done = true;
    });
  }

  Application app{Root, {.show_debug_overlay = false}};
  UiTest ui{app};

  EncodingTest() { ui.Find(UiSelector::Key("encode")).Tap(); }

  static void Verify() {
    Check(error.empty(), error);
    Check(png.size() > 32 && png[0] == std::byte{137} && png[1] == std::byte{'P'} && png[2] == std::byte{'N'} &&
              png[3] == std::byte{'G'},
          "PNG signature");
    Check(
        jpeg.size() > 32 && jpeg[0] == std::byte{255} && jpeg[1] == std::byte{216} && jpeg.back() == std::byte{217},
        "JPEG signature");
  }
};

#if !defined(__EMSCRIPTEN__)
void Encoders() {
  EncodingTest test;
  test.ui.PumpUntil([] { return EncodingTest::done; }, {.timeout = std::chrono::seconds(120)});
  test.Verify();
}
#endif
#endif
}  // namespace

#if defined(__EMSCRIPTEN__)
// Return control to the browser between frames so image encoding can complete.
extern "C" EMSCRIPTEN_KEEPALIVE int pollEncoding() {
  try {
    static EncodingTest test;
    test.ui.Pump();
    if (!test.done) return -1;
    test.Verify();
    std::cout << "PASS Encoders" << std::endl;
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "FAIL Encoders " << ex.what() << std::endl;
    return 1;
  }
}
#endif

int main() {
  int failures = 0;
  auto run = [&](const char* test, auto function) {
    try {
      function();
      std::cout << "PASS " << test << std::endl;
    } catch (const std::exception& e) {
      std::cerr << "FAIL " << test << " " << e.what() << std::endl;
      ++failures;
    }
  };
  run("Languages", Languages);
  run("Flowcharts", Flowcharts);
  run("Graph capabilities", GraphCapabilities);
  run("Connector geometry", ConnectorGeometry);
  run("Orthogonal flow", OrthogonalFlow);
  run("Routed labels", RoutedLabels);
  run("Sequences", Sequences);
  run("Adaptive sequence", AdaptiveSequence);
  run("PlantUML compatibility", PlantCompatibility);
  run("PlantUML syntax", PlantSyntax);
  run("PlantUML lifetimes", PlantLifetimes);
  run("PlantUML sequences", PlantSequences);
  run("Classes", Classes);
  run("PlantUML classes", PlantClasses);
  run("States", States);
  run("State routing", StateRouting);
  run("PlantUML states", PlantStates);
  run("Entities", Entities);
  run("Entity routing", EntityRouting);
  run("Use cases", UseCases);
  run("Use case routing", UseCaseRouting);
  run("PlantUML use cases", PlantUseCases);
  run("PlantUML ports", PlantPorts);
  run("PlantUML components", PlantComponents);
  run("PlantUML activity blocks", PlantActivityBlocks);
  run("Activity routing", ActivityRouting);
  run("Activity lane routing", ActivityLaneRouting);
  run("PlantUML activities", PlantActivities);
  run("PlantUML entities", PlantEntities);
  run("PlantUML mind maps", PlantMindMaps);
  run("Mind maps", MindMaps);
  run("Adaptive mind map", AdaptiveMindMap);
  run("Architecture", Architecture);
  run("Architecture routing", ArchitectureRouting);
  run("PlantUML Gantt", PlantGantt);
  run("Gantt dependencies", GanttDependencies);
  run("Adaptive Gantt", AdaptiveGantt);
  run("Gantt", Gantt);
  run("Requirements", Requirements);
  run("Requirement routing", RequirementRouting);
  run("Swimlanes", Swimlanes);
  run("Swimlane routing", SwimlaneRouting);
  run("Diagnostics", Diagnostics);
  run("CacheAndExport", CacheAndExport);
  run("PlantUML views", PlantViews);
  run("ViewInteractions", ViewInteractions);
  run("Navigation", Navigation);
  run("Selection", SelectionFixture::Test);
  run("Themes", Themes);
  run("Graph appearance", GraphAppearance);
  run("Adaptive options", AdaptiveOptions);
  run("Preview", Preview);
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
  run("Encoders", Encoders);
#endif
  return failures ? 1 : 0;
}
