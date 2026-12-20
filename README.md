# Lib-Diagram

Lib-Diagram renders Mermaid and PlantUML diagrams in [HuxerUI](https://github.com/HuxerUI/HuxerUI).
Embed a native `Diagram` view, inspect elements by their source
ranges, or export a complete diagram as SVG, PNG or JPEG. Parsing and automatic layout run in C++ and require
no WebView, JavaScript diagram engine or external rendering service.

[Integration](#integration) · [Quick start](#quick-start) · [Input languages](#input-languages) · [Supported diagrams](#supported-diagrams) · [Native view](#native-view) · [Layout and export](#layout-and-export)

## Gallery

Select a diagram to open the full-size SVG exported by Lib-Diagram. Examples use
[enhanced layouts and layered colors](#routing-and-graph-styles) where supported.

<table>
  <tr valign="top">
    <td align="center" width="50%">
      <strong>Flowchart</strong><br>
      <a href="docs/flowchart.svg"><img src="docs/flowchart.svg" alt="Document review workflow with approval and revision paths"></a>
    </td>
    <td align="center" width="50%">
      <strong>Mind map</strong><br>
      <a href="docs/mindmap.svg"><img src="docs/mindmap.svg" alt="Library alerts balanced against three service branches"></a>
    </td>
  </tr>
  <tr valign="top">
    <td align="center">
      <strong>Swimlane</strong><br>
      <a href="docs/swimlane.svg"><img src="docs/swimlane.svg" alt="Loan renewal with separate Yes and No paths across three lanes"></a>
    </td>
    <td align="center">
      <strong>Gantt chart</strong><br>
      <a href="docs/gantt.svg"><img src="docs/gantt.svg" alt="Library launch schedule with dependencies and a release milestone"></a>
    </td>
  </tr>
  <tr valign="top">
    <td align="center">
      <strong>Architecture</strong><br>
      <a href="docs/architecture.svg"><img src="docs/architecture.svg" alt="Search and loan services sharing the catalog database"></a>
    </td>
    <td align="center">
      <strong>Requirements</strong><br>
      <a href="docs/requirement.svg"><img src="docs/requirement.svg" alt="Renewal rules with two services and a shared verification suite"></a>
    </td>
  </tr>
  <tr valign="top">
    <td align="center">
      <strong>Sequence diagram</strong><br>
      <a href="docs/sequence.svg"><img src="docs/sequence.svg" width="290" alt="Paged catalog search and alternative responses"></a>
    </td>
    <td align="center">
      <strong>State diagram</strong><br>
      <a href="docs/state.svg"><img src="docs/state.svg" width="220" alt="Editorial review with a choice and two terminal paths"></a>
    </td>
  </tr>
  <tr valign="top">
    <td align="center">
      <strong>Class diagram</strong><br>
      <a href="docs/class.svg"><img src="docs/class.svg" width="134" alt="Catalog, Book and Ebook classes"></a>
    </td>
    <td align="center">
      <strong>ER diagram</strong><br>
      <a href="docs/er.svg"><img src="docs/er.svg" width="314" alt="Reader and book entities linked to a loan by separate relationships"></a>
    </td>
  </tr>
  <tr valign="top">
    <td align="center">
      <strong>Activity diagram</strong><br>
      <a href="docs/activity.svg"><img src="docs/activity.svg" width="214" alt="Member check with parallel loan and receipt actions"></a>
    </td>
    <td align="center">
      <strong>Component diagram</strong><br>
      <a href="docs/component.svg"><img src="docs/component.svg" width="144" alt="Library component with request and record ports"></a>
    </td>
  </tr>
  <tr>
    <td align="center" colspan="2">
      <strong>Use case diagram</strong><br>
      <a href="docs/usecase.svg"><img src="docs/usecase.svg" alt="Reader and librarian actions sharing an account check"></a>
    </td>
  </tr>
</table>

## Integration

Use CMake 3.20 or later with a HuxerUI SDK and a C++20 compiler, or use `mcpp` with C++23 modules.
The library target is `HuxerUI::Diagram`. Its public API lives in `huxerui::diagram`.
No application installation hook or platform plugin is required.

### CMake (Git tag)

After `huxerui_add_app(...)`, replace `my_app` with your application target and set `LIB_DIAGRAM_TAG` to
the [release tag](https://github.com/HuxerUI/Lib-Diagram/tags) you want to use.

```cmake
huxerui_use_library(my_app
    TARGET HuxerUI::Diagram
    URL "https://github.com/HuxerUI/Lib-Diagram.git"
    TAG "${LIB_DIAGRAM_TAG}"
)
```

### CMake (Git commit)

To pin a revision between releases, use the following call instead. Set `LIB_DIAGRAM_COMMIT` to the full
40-character commit SHA.

```cmake
huxerui_use_library(my_app
    TARGET HuxerUI::Diagram
    URL "https://github.com/HuxerUI/Lib-Diagram.git"
    COMMIT "${LIB_DIAGRAM_COMMIT}"
)
```

### mcpp (C++23 modules)

Declare the dependency in `mcpp.toml`.

```toml
[dependencies]
huxerui.diagram = "0.1.0"
```

The [module interface](modules/diagram.cppm) exports the same public types as the C++ headers.

```cpp
import huxerui;
import huxerui.diagram;
```

## Quick start

Pass UTF-8 diagram source directly to `Diagram`. For diagrams embedded in Markdown, pass the contents of the
code block without its opening and closing fences.

```cpp
#include <huxerui/diagram.h>
#include <huxerui/huxerui.h>

using namespace huxerui;
using namespace huxerui::diagram;

View ReviewFlow() {
  return Diagram(R"(flowchart LR
    Draft([Draft]) --> Review{Review}
    Review -->|Approved| Publish([Publish])
    Review -->|Changes| Edit[Edit]
    Edit --> Review)")
    .FontSize(15.F)
    .LayoutMode(DiagramLayoutMode::Orthogonal)
    .Appearance(DiagramAppearance::Layered)
    .Overflow(DiagramOverflow::ScaleDown)
    .Zoomable()
    .Key("review");
}
```

Use the constructor that matches the data your application already owns.

| Constructor | Behavior |
| --- | --- |
| `Diagram(source)` | Copies the source and handles parsing, measurement and rendering during composition. |
| `Diagram(document)` | Reuses a parsed document and resolves typography, spacing and colors for the current view. |
| `Diagram(layout)` | Reuses the measured geometry and palette, so the view and exported files share the same scene. |

## Input languages

`Diagram(source)`, `ParseDiagram(source)` and `DiagramCache::Parse(source)` recognize a PlantUML start
directive after leading whitespace, a UTF-8 BOM or full-line comments. Other inputs use Mermaid.
For a known language, use `ParseMermaid` or `ParsePlantUml` to override detection. Explicit PlantUML
input can omit the `@startuml` and `@enduml` delimiters. Keep the mind map and Gantt delimiters to identify
those grammars. Each call accepts one diagram.

```cpp
auto document = ParseDiagram(source);
auto language = document.Language();
auto family = document.Type();

auto view = Diagram(source).ParseWith({.language = DiagramLanguage::PlantUml});
```

The document stores the original UTF-8 text. Diagnostics and selectable elements use byte ranges
in that text, including the original line endings. The language participates in the parse cache key.

## Supported diagrams

### PlantUML

The native C++ parser reads a subset of [PlantUML](https://plantuml.com/). It uses the same layout,
theme, interaction and export APIs as Mermaid. No Java runtime, Graphviz installation or server is required.

| Family | Supported PlantUML syntax |
| --- | --- |
| [Sequence](https://plantuml.com/en/sequence-diagram) | Participants, actors, `boundary`, `control`, `collections`, `database`, `entity`, `queue`, aliases, `box`, arrows, `return`, notes, activation, numbering, grouped messages, lifetimes, dividers and delays |
| [Class](https://plantuml.com/en/class-diagram) | Classes, interfaces, enums, abstract classes, aliases, member visibility, static and abstract members, packages, notes, `extends`, `implements`, `hide empty members`, `hide circle`, aggregation, composition and multiplicity |
| [State](https://plantuml.com/en/state-diagram) | Initial and final states, transitions, aliases, descriptions, history, composite states, choices, forks, joins and side notes |
| [Use case](https://plantuml.com/en/use-case-diagram) | Named actors and use cases, aliases, shorthand endpoints, nested boundaries, side notes, associations, generalization, inclusion and extension |
| [Entity relationship](https://plantuml.com/en/ie-diagram) | Entities, aliases, typed and mandatory fields, stereotypes, separators and crow's foot relationships |
| [Mind map](https://plantuml.com/en/mindmap-diagram) | Repeated level markers, signed branches, side switches, topic colors and multiline labels |
| [Activity](https://plantuml.com/en/activity-diagram-beta) | Actions, decisions, switch cases, loops, break, parallel branches, partitions, notes and swimlanes |
| [Component](https://plantuml.com/en/component-diagram) | Nested components, ports, interfaces, databases, groups, associations, dependencies and side notes |
| [Gantt](https://plantuml.com/en/gantt-diagram) | Project dates, sections, task aliases, durations, dependencies, completion percentages and milestones |

```text
@startuml
actor Reader
box "Library services" #LightBlue
control "Library API" as API
database Catalog
end box
Reader -> API ++ : Find book
API -> Catalog ++ : Search
return Results
return Book list
@enduml
```

```cpp
auto document = ParsePlantUml("Reader -> API : Find book");
auto view = Diagram(document).Zoomable();
```

Place `create queue Jobs` or `create Worker` immediately before the message that creates the
participant. Use `destroy Worker` after its last message. Message suffixes `**` and `!!` create and
destroy the recipient. Use `== Phase ==` for a divider and `... waiting ...` or `...` for a delay.
These rows do not advance message numbering.

Declare a class before using an ambiguous association such as `A --> B`. Without a type declaration
or a distinguishing marker, a message arrow selects a sequence diagram. Use `class Book {` to open
a member block and `}` on its own line to close it. The member prefixes `{static}` and `{abstract}`
apply underline and italic styling.

Declare states with `state` or use `[*]` to mark a starting or ending transition.
For example, `[*] --> Reading` starts in the Reading state. Each composite state has its own initial
and final symbols. Keep both endpoints of a transition in the same scope.

Use `:Reader: --> (Find books)` for a short use case. For larger diagrams, name actors with `actor`
and cases with `usecase`. Nest `rectangle` and `package` to group cases within a system.
Use `Renew ..> Check : <<include>>` for a required step or `Reminder ..> Renew : <<extend>>`
for an optional extension.

An `entity` declaration with fields or crow's foot relationships selects an Information Engineering
diagram. A fieldless `entity` in a message exchange is a sequence participant. An asterisk means a mandatory field.
Use an explicit stereotype such as `<<PK>>` for a primary key. A line containing `--` separates
identifier fields from other fields. Relationship labels are optional.

```text
@startuml
entity Reader {
  * id : int <<PK>>
  --
  * name : string
}
Reader ||--o{ Loan : borrows
@enduml
```

Wrap a single mind map in `@startmindmap` and `@endmindmap`. Repeat `*` or `#` for each level.
The default side is right. Use `left side` and `right side`, or use `++` and `--` to place branches
on opposite sides. Children stay with their parent. Use `**:text;` for a multiline topic.

```text
@startmindmap
* Library
**[#dbeafe] Services
*** Borrow
left side
** Catalog
@endmindmap
```

Activity diagrams use `start`, `:action;` and `stop`. Use `if` / `elseif` / `else` / `endif` for decisions,
`while` / `endwhile` or `repeat` / `repeat while` for loops, and `fork` / `fork again` / `end fork` for
parallel branches. Use `switch (status)`, `case (value)` and `endswitch` for multiway decisions.
A `break` exits the innermost loop. Attach `note right: text` or a multiline `note left` block to the preceding step.
Group steps in nested `partition "Name" {` blocks or switch responsible parties with `|lane|`.
Use one grouping mode per diagram. The document type is `DiagramType::Activity`.

For activities without lanes, orthogonal routing extends fork and join bars across parallel actions
where space permits. Layered styling highlights decisions, synchronization bars and partition titles.
Activities with `|lane|` keep actions in their assigned lanes. Branches can enter a merge from
opposite sides when the adjacent slots are free. Synchronization bars stay in their own lanes,
and side notes reserve space before the connectors are attached. Choose **Swimlane** in the
PlantUML preview to try it. **Activity** still opens the partitioned example.

```text
@startuml
|Reader|
start
:Scan card;
|Library|
if (Valid?) then (Yes)
  :Record loan;
else (No)
  :Request renewal;
endif
stop
@enduml
```

Use `component` or square brackets for components and `interface` or `()` for interfaces.
An interface alone selects a class diagram. Use an explicit component or `()` to disambiguate.
Group elements with `package`, `node`, `rectangle`, `cloud`, `frame`, `folder` or `database`.
Containers share the native group outline. Within a `component` block, declare named ports with
`portin`, `portout` or `port`. Input and output ports sit on opposite boundaries. A neutral port
uses its first connection to choose a side. Use unique IDs across the document.

```text
@startuml
[Reader app] as App
() "API" as API
component Library {
  portin Requests
  component "Loan service" as Loans
  portout Records
  Requests --> Loans
  Loans --> Records
}
database Store
App ..> API
API -- Requests
Records --> Store
@enduml
```

Wrap project schedules in `@startgantt` and `@endgantt`. Use `Project starts YYYY-MM-DD` to set the
calendar origin, or omit dates for a relative `D+0` axis. A week is seven calendar days. An explicit
`ends` date includes the last day. Task IDs default to the bracketed name unless an alias is supplied.
A task with a start and no end or duration spans one day. Use `then` to chain tasks or name a predecessor
with `starts at [ID]'s start` or `starts at [ID]'s end`. Working calendars and resource assignments
are outside this subset.

```text
@startgantt
Project starts 2026-03-02
-- Prepare --
[Import titles] as [Import] requires 1 week and is 60% completed
-- Launch --
[Verify search] as [Test] starts at [Import]'s end and lasts 3 days
[Go live] happens at [Test]'s end
@endgantt
```

Use `title`, `header`, `footer` and `legend` blocks for captions. Close a block with
`end title`, `end header`, `end footer` or `endlegend`. The first three also accept inline text.
Add a fill such as `#LightBlue`, `#AliceBlue`, `#SteelBlue` or `#dbeafe` to a declaration.
Named colors are case-insensitive. State, use case and component links accept
`-up->`, `-down->`, `-left->`, `-right->` and their single-letter forms as layout hints.
The first directional link in a scope selects its ranking axis.

Use one statement per line. Full-line apostrophe comments and standalone `/' ... '/` comment blocks
are skipped. Single-line and balanced block `skinparam` settings each produce one warning covering
the entire setting. Native styles still apply. An unclosed block is an error. Preprocessor commands
including `!include`, `!includeurl` and macros are rejected. The parser never loads files or URLs.
Full PlantUML styling, sprites and standard libraries are outside the supported subset.

### Mermaid

| Family | Mermaid syntax | Supported features |
| --- | --- | --- |
| Flowchart | `flowchart`, `graph` | TB, TD, BT, LR and RL directions, node shapes, grouped and chained links, labels, markers, cycles, self-loops and nested subgraphs |
| Sequence | `sequenceDiagram` | Actors, participants, aliases, messages, replies, self-messages, numbering, activations, notes and nested `loop`, `alt`, `opt`, `par`, `critical` and `rect` blocks |
| Class | `classDiagram`, `classDiagram-v2` | Members, visibility, generics, annotations, inheritance, realization, dependencies, aggregation, composition, multiplicities, notes and namespaces |
| State | `stateDiagram`, `stateDiagram-v2` | Initial and final states, labeled transitions, aliases, nested composite states, direction, choices, forks, joins, concurrent regions and side notes |
| Entity-relationship | `erDiagram` | Entity aliases, typed attributes, key constraints, comments, cardinalities, identifying and non-identifying relationships |
| Use case | `usecase`, `usecase-beta` | Actors, elliptical and rectangular cases, system boundaries, associations, inclusion, extension and generalization |
| Mind map | `mindmap` | Indented topics, plain labels, rectangles, rounded boxes, circles and balanced branches |
| Architecture | `architecture`, `architecture-beta` | Nested groups, services, junctions, directional ports and arrows |
| Swimlane | `swimlane`, `swimlane-beta` | Ordered lanes, flowchart nodes, decisions, handoffs and return paths |
| Requirement | `requirementDiagram` | Six requirement categories, external elements and seven traceability relationships |
| Gantt | `gantt` | Sections, start and end dates, day and week durations, dependencies, task states and milestones |

### Sequence diagrams

**Adaptive** sizes an interaction frame around the participants, notes and nested frames used in
its branches. Empty blocks, full-width dividers and `rect` backgrounds keep the full span. A long
message uses the space already available between lifelines before increasing column gaps. Nested
activations are offset and messages meet the active bar. **Layered** uses participant colors for
headers, activation bars and outgoing messages while keeping arrowheads and dash patterns intact.

### State diagrams

In a [state diagram](https://mermaid.js.org/syntax/stateDiagram.html), `[*]` starts a transition at the initial
state or ends one at the final state. Each composite state has its own pair of symbols. A transition may
reference a composite before its declaration. Give each state a unique ID and keep transitions within one scope.

```text
stateDiagram-v2
  [*] --> Active
  state Active {
    direction LR
    [*] --> Idle
    Idle --> Busy : Start
    Busy --> [*] : Finish
  }
  Active --> [*]
```

Use `state "Display label" as ID` or `ID : Display label` to name a state. The stereotypes `<<choice>>`,
`<<fork>>` and `<<join>>` draw decision diamonds and synchronization bars. Attach a single-line or multiline
note to a simple state with `note left of` or `note right of`. Use `--` to separate concurrent regions
inside a composite. Each region has its own initial and final states.

Orthogonal transitions stay within their composite or concurrent region when a clear route exists.
Layered styling emphasizes composite headings, choice diamonds and start and end symbols. Set
`DiagramPalette::decision_fill` to customize a choice without changing its transitions.

### Entity-relationship diagrams

An [ER diagram](https://mermaid.js.org/syntax/entityRelationshipDiagram.html) can declare an entity by name,
in a relationship or with a block of attributes. Add `PK`, `FK` or `UK` after a field name. Multiple constraints
use commas. A trailing quoted string adds a comment.

```text
erDiagram
  CUSTOMER ||--o{ ORDER : places
  ORDER {
    int id PK
    int customer_id FK "Customer reference"
    date created_at
  }
```

Read the marker at each end from the adjacent entity. A circle means zero, a bar means one and a crow's
foot means many. Use `--` for an identifying relationship and `..` for a non-identifying relationship.
The renderer mirrors the markers for the two endpoints and supports `direction LR`, `RL`, `TB` and `BT`.
Orthogonal routing reserves straight segments for both markers and aligns short vertical chains of
similarly sized entities. Layered styling separates headings from attribute rows and distinguishes
primary, foreign and unique keys. Set `DiagramPalette::entity_header_fill` to override the heading fill.

### Use cases and mind maps

A [use case diagram](https://mermaid.js.org/syntax/usecase.html) accepts forward references. Declare actors
and cases inside or outside a single level of system boundaries. Write relationships outside the boundaries.
Use `--` for an association and `--|>` for generalization toward a more general actor or case.

Orthogonal layout separates associations at the actor and places dependency captions beside
the line when space permits. Shared use cases can receive links on different sides of their
ellipse. Layered styling relates actors to their cases by color and emphasizes system headings.

```text
usecase
  direction LR
  actor Reader
  systemBoundary "Library"
    Renew("Renew loan")
    Check[Check account]
  end
  Reader -- Renew
  Renew ..> : include Check
```

A [mind map](https://mermaid.js.org/syntax/mindmap.html) has one root. Indent children further than their
parent. One tab advances to the next four-column stop. Plain labels may repeat. Explicit topic IDs must be
unique. The renderer balances branch heights on the two sides of the root.

**Adaptive** measures wrapped topics before comparing the source-order placement with one that
assigns taller branches first. Explicit PlantUML sides stay fixed. Siblings retain their order on
each side, and a moved branch keeps its original color. A wrapped topic keeps its full label and
source range for selection. **Layered** emphasizes the root and main branches, respects explicit
topic fills and keeps plain leaves unboxed.

```text
mindmap
  root((Library))
    readers(Readers)
      Find books
      Renew loan
    staff[Librarians]
      Issue book
      Return book
```

### Architecture

An [architecture diagram](https://mermaid.js.org/syntax/architecture.html) assigns services and junctions
to optional groups. Use `L`, `R`, `T` and `B` for the left, right, top and bottom ports of each endpoint.
Edges accept `--`, `-->`, `<--` or `<-->`. Built-in shapes cover `cloud`, `database`, `disk`, `internet` and `server`.

With **Optimize routes** (`DiagramLayoutMode::Orthogonal`), connections sharing a service port
spread along its declared side. Clear connections stay straight where possible. Other paths try
nearby rows and columns to avoid icons, service names and group headings, with a per-link fallback
to the classic port route. Junctions retain a single connection point on each side. Layered styling
distinguishes group headings from services and emphasizes the built-in icon colors.

```text
architecture
  group lib(cloud)[Library]
  service web(internet)[Readers]
  service api(server)[Search] in lib
  service books(database)[Catalog] in lib
  web:R --> L:api
  api:R --> L:books
```

### Gantt charts

A [Gantt chart](https://mermaid.js.org/syntax/gantt.html) schedules tasks in calendar days. Give the first
independent task an explicit start date in `YYYY-MM-DD` format. A duration alone starts at the preceding
task's end. Use `after` with one or more task IDs to start at the latest of their end dates. Tasks stay in
source order on the chart. End dates are exclusive.

**Adaptive** measures date labels, keeps both ends of the time axis visible and moves durations or
completion percentages outside short bars. It draws explicit dependencies from Mermaid `after` and
PlantUML `then` or task references. A start reference leaves the start of the preceding bar. A finish
reference leaves its end. Implicit scheduling after the previous task produces no arrow. **Layered**
softens the grid and emphasizes sections, task states and milestones. Critical tasks use the source's
`crit` flag.

```text
gantt
  title Library launch
  dateFormat YYYY-MM-DD
  axisFormat %m/%d
  section Build
  Loan API :active, api, 2026-03-05, 1w
  Reader UI :active, ui, 2026-03-07, 6d
  section Release
  Integration :crit, qa, after api ui, 4d
  Go live :milestone, launch, after qa, 0d
```

Use `done`, `active`, `crit` and `milestone` to mark tasks. A milestone is centered on its interval. Set its
duration to `0d` to place it exactly at the start. Supported axis formats are `%Y-%m-%d`, `%m/%d`, `%d/%m` and
`%m-%d`. The chart omits the current-day marker and accepts `todayMarker off`. Hours, time zones, excluded
days and custom calendars are outside the supported grammar.

### Requirement diagrams

A [requirement diagram](https://mermaid.js.org/syntax/requirementDiagram.html) connects requirements
to their implementation and verification elements. Use declaration names as endpoints. The `id` field
is a display value, independent of element identity.

```text
requirementDiagram
  requirement Holds {
    id: "R-02"
    text: "Block renewals for reserved books"
    risk: high
    verifymethod: test
  }
  element RenewalTests {
    type: TestCase
  }
  RenewalTests - verifies -> Holds
```

The supported blocks are `requirement`, `functionalRequirement`, `interfaceRequirement`,
`performanceRequirement`, `physicalRequirement`, `designConstraint` and `element`.
Use one field per line. External elements accept `type` and `docref`. References remain plain text.
Relationships accept `contains`, `copies`, `derives`, `satisfies`, `verifies`, `refines` and `traces`,
including reverse notation such as `Holds <- verifies - RenewalTests`. Set `direction` to `TB`, `BT`, `LR` or `RL`.

Orthogonal routing aligns cards of similar depth in a rank and uses separate attachment points for
shared verification links where space permits. The arrows still follow the source relationship.
Layered styling pairs verification links with their test elements in violet and implementation links
with their elements in teal. Risk labels retain their text alongside colored indicators.
Override the two heading fills with `requirement_header_fill` and `element_header_fill` on `DiagramPalette`.

### Swimlane diagrams

A [swimlane diagram](https://mermaid.js.org/syntax/swimlanes.html) shows how a process moves between
people or systems. Declare each activity in a top-level `subgraph`. Cross-lane arrows can follow the
declarations. The header accepts `TB` (default), `TD`, `BT`, `LR` and `RL`.

```text
swimlane TB
  subgraph reader [Reader]
    A([Request renewal])
    B([Read decision])
  end
  subgraph desk [Loan desk]
    C[Check loan]
  end
  A --> C
  C -->|Result| B
```

Lanes retain their declaration order. A repeated activity belongs to its first lane and produces a warning.
Nested lanes, per-lane directions and activities outside all lanes are unsupported. Lane headings report
`Group` hits. Activities and connectors use `Node` and `Edge`. Empty lane space clears the selection.

Orthogonal layout keeps the lane order and handoff tracks, moves captions beside clear segments and
reuses outside tracks for return paths that occupy separate rows or columns. Layered styling emphasizes
lane headings, decisions and returns. The preview calls this routing option **Optimize routes** because
classic swimlanes already use horizontal and vertical lines.

### Syntax boundaries

Lib-Diagram implements a subset of Mermaid. Basic `style`, `classDef` and class assignments support fill,
stroke, stroke width and text color. HTML, JavaScript actions, advanced CSS, external resources
and Mermaid configuration directives are outside this subset. Text metrics and routing can differ
from Mermaid.js.

## Native view

### Appearance and navigation

The view inherits typography and semantic colors from the active HuxerUI theme. Use `DiagramStyle::FromTheme`
to customize a style, then apply it with `.Style(...)` or provide it to a subtree with `ProvideEnvironment`.
Set component options before general view modifiers such as `.With(...)` and `.Key(...)`.

- `.FontFamily(...)` and `.FontSize(...)` override the theme typography. `.Palette(...)` supplies diagram colors.
- `.NodeSpacing(...)` sets the gap between peers or sequence participants. `.RankSpacing(...)` controls the
  distance between graph layers. `.EdgeSpacing(...)` sets the connector gap or sequence row spacing.
- `.Overflow(DiagramOverflow::ScaleDown)` fits oversized diagrams while preserving their aspect ratio.
  `HorizontalScroll` and `Clip` retain the original scale.
- `.Zoomable()` enables wheel and pinch zoom from 1× to 12× and drag navigation. Panning and zooming affect
  the viewport only. Export always includes the entire diagram.

### Routing and graph styles

Use `SupportsLayoutMode(type, mode)` and `SupportsAppearance(type, appearance)` when building a diagram
picker. Pass a parsed document instead of a type to account for the source's constraints. Empty or
invalid documents return false for both queries.

```cpp
const auto document = ParseDiagram(source);
const bool canRoute = SupportsLayoutMode(document, DiagramLayoutMode::Orthogonal);
const bool canAdapt = SupportsLayoutMode(document, DiagramLayoutMode::Adaptive);
const bool canStyle = SupportsAppearance(document, DiagramAppearance::Layered);
```

Layout and appearance are independent. Both default to `Classic`. Unsupported layout modes keep
classic geometry. Flowcharts, component, class, state, ER, requirement, use case, swimlane, activity
and architecture diagrams support orthogonal routing.

- `DiagramLayoutMode::Orthogonal` prefers horizontal and vertical segments. It separates return paths,
  connects ports at their final positions and places captions beside clear segments where possible.
  Short vertical class chains with comparable widths align their boxes. When no clear route is found,
  the affected edge retains its original path.
- `DiagramLayoutMode::Adaptive` fits Gantt charts, sequence diagrams and mind maps to their content.
  Zooming or resizing the view keeps the measured scene intact.
- `DiagramAppearance::Layered` is available on all 13 diagram types. It distinguishes roles such as
  terminals, decisions, main branches, participants and task states.
  Switching the preset alone keeps the same node positions and hit regions.

Use the same mode for the native view and exports. For example, choose the enhanced layout for a
parsed document and pass it to `LayoutDiagram` or to a view using `.LayoutMode(mode)`.

```cpp
auto mode = SupportsLayoutMode(document, DiagramLayoutMode::Adaptive)
              ? DiagramLayoutMode::Adaptive
              : DiagramLayoutMode::Orthogonal;
auto layout = LayoutDiagram(document, {
    .layout_mode = mode,
    .appearance = DiagramAppearance::Layered,
});
```

Share a `DiagramStyle` across a subtree with `ProvideEnvironment`. For an application-wide default,
provide it around the root content. A view's `.Style(...)` replaces the inherited style. Individual
fluent options override that style regardless of call order. Explicit colors and widths in the source
take precedence over defaults for the corresponding elements.

```cpp
View ReviewDiagrams(std::string_view workflow, std::string_view classes) {
  DiagramStyle style{
    .layout_mode = DiagramLayoutMode::Orthogonal,
    .appearance = DiagramAppearance::Layered,
    .edge_corner_radius = 8.F,
    .edge_width = 1.6F,
    .node_border_width = 1.5F,
  };
  return ProvideEnvironment(
    style,
    Column {
      Diagram(workflow).EdgeCornerRadius(0.F),
      Diagram(classes).EdgeWidth(2.F).NodeBorderWidth(1.F),
    }
  );
}
```

All sizes are in DIPs. A zero corner radius keeps sharp bends. Larger radii are limited by the space
available near arrows and adjacent bends. Stroke widths must be finite and positive. Thick connections
use twice the base edge width. To customize role colors, set `decision_fill`, `port_fill`,
`class_header_fill`, `entity_header_fill`, `requirement_header_fill`, `element_header_fill` or `return_edge`
on a `DiagramPalette` created with `Light()`, `Dark()` or `FromTheme(theme)`.

### Viewport commands

Bind a controller to one zoomable view in a composition scope. The toolbar and gestures use the same
navigation state. Reading `Zoom()` in composition subscribes to its scale relative to the initial view.

```cpp
auto controller = UseDiagramController();
return Column {
  Row {
    Button("Zoom in").OnClick([controller] { controller.ZoomBy(1.25F); }),
    Button("Reset").OnClick([controller] { controller.ResetView(); }),
    Button("Locate").OnClick([controller] {
      controller.FocusElement({DiagramElementKind::Node, "B"});
    }),
  },
  Diagram("flowchart LR\nA --> B --> C")
    .Zoomable()
    .Controller(controller)
    .With(Grow()),
};
```

Commands return false if the view is unmounted, unmeasured or has zoom disabled. `ZoomBy` takes a positive
finite multiplier. `FocusElement` uses the current layout and returns false for an unknown kind or ID.
`ResetView` restores the initial overflow policy and clears horizontal scrolling.

### Element selection

`.OnElementClick(...)` receives the selected `DiagramElement`. Its `source_range` identifies the original
statement using a half-open range of UTF-8 byte offsets. Copy the element or range to retain it after the
callback. Simple states and pseudostates use `DiagramElementKind::State`, while composites use `Group`.
ER headers use `Entity`. Selecting an `Attribute` row returns its own source range and an ID such as
`ORDER.customer_id`. Transitions and relationships use `Edge`. Use case diagrams report `Actor`, `UseCase` and `Group`.
Mind map topics use `Node`, and each branch points to the source range of its child.
Activity steps and control nodes use `Node` with IDs such as `activity:0`. Lane headings use `Group`.
Component diagrams report `Component` for components and data stores, `Interface` for interfaces and
`Port` for boundary connection points.
Architecture diagrams report `Service`, `Junction`, `Group` and `Edge`. Gantt sections use `Group`. Both the
task label and the bar or diamond return the same `Task` or `Milestone` with its declaration range.
Adaptive Gantt dependencies use `Edge` with the reference's source range. Clear a selected dependency
when returning to classic layout.

For a controlled selection, keep the element key in application state. A tap on empty canvas requests
`std::nullopt`. Returning a key through `Selection()` updates the view without firing a click or another
request. Clear generated IDs when replacing the source, since a new statement may reuse an ordinal.

```cpp
auto selection = UseState(std::optional<DiagramElementKey>{});
return Diagram(layout)
  .Selection(selection)
  .HighlightRelated()
  .OnSelectionRequested([selection](std::optional<DiagramElementKey> next) {
    selection = std::move(next);
  });
```

`HighlightRelated()` emphasizes directly connected nodes and links, or the endpoints of the selected link.
Sequence messages connect their sender and receiver. Adaptive Gantt tasks highlight their direct
prerequisites and successors. Groups, notes and elements without recorded connections retain their
selection outline. Highlighting is off by default and never affects exports.
Requirement blocks report `Requirement` or `RequirementElement` with the entire declaration range.
The [preview](examples/preview/src/preview.cpp) links source ranges and diagram elements in both directions.
Use the element picker to focus a target, or choose a candidate when a statement describes several elements.

For custom interactions, use `DiagramLayout::Elements()` and `HitTest(point)`. Bounds and hit-test coordinates
are in unscaled device-independent pixels (DIPs) from the top-left corner of the padded layout.

## Layout and export

`ParseDiagram` creates an immutable `DiagramDocument` and can run on a worker thread. `LayoutDiagram` measures
labels and positions nodes, connectors and messages. Check the result before displaying or exporting it.

```cpp
Result<DiagramLayout, DiagramDiagnostic> RequestLayout(TextMeasurer& measurer) {
  auto document = ParseMermaid(R"(sequenceDiagram
    Client->>Server: Request
    Server-->>Client: Reply)");
  return LayoutDiagram(document, {.font_size = 16.F}, &measurer);
}
```

In a composable, call `RequestLayout(UseTextMeasurer())`. On success, pass `result.Value()` to both
`Diagram` and the export function. On failure, `result.Error()` contains the diagnostic and source range.

For independent rendering, set the same options on `DiagramLayoutOptions`. A view created from an
existing layout retains its measured geometry and colors. Reuse that layout for matching exports.

```cpp
auto palette = DiagramPalette::Light();
palette.decision_fill = Color::Rgb(255, 239, 215);
palette.return_edge = Color::Rgb(176, 83, 23);
auto result = LayoutDiagram(document, {
  .palette = palette,
  .layout_mode = DiagramLayoutMode::Orthogonal,
  .appearance = DiagramAppearance::Layered,
  .edge_corner_radius = 6.F,
}, &measurer);
```

### SVG, PNG and JPEG

`ToSvg()` returns standalone SVG with selectable text and a logical `viewBox`. `RenderBitmap(2.F)` produces
two physical pixels per DIP. The same bitmap can be saved in both raster formats.

```cpp
Task<bool> ExportDiagram(DiagramLayout layout, File svg, File png, File jpeg) {
  if (layout.Empty()) co_return false;
  if (!co_await svg.WriteStringAsync(layout.ToSvg())) co_return false;

  auto bitmap = layout.RenderBitmap(2.F);
  if (!bitmap.Succeeded()) co_return false;
  if (!co_await bitmap->SaveAsync(png, {.format = ImageFormat::Png})) co_return false;
  co_return co_await bitmap->SaveAsync(jpeg, {
    .format = ImageFormat::Jpeg,
    .jpeg_quality = 92,
    .jpeg_background = Color::White(),
  });
}
```

Launch export tasks from an event callback using `TaskScope` and handle encoder exceptions. For large
diagrams, check `MeasuredSize()` and the requested pixel scale before allocating a bitmap.

- PNG preserves transparency. JPEG composites transparent pixels against `jpeg_background`.
- Use `Bitmap::EncodeAsync` for in-memory output or `DiagramLayout::ToDrawing()` for composition with
  other HuxerUI drawing commands.
- SVG text uses fonts available to the viewer. Choose a bitmap when exact glyph appearance matters.

### Diagnostics and caching

`DiagramDocument::Diagnostics()` exposes parser warnings and errors. A parse error prevents layout.
For views built from text or a document, `.ErrorMode(...)` selects `FallbackSource`, `ShowDiagnostics` or
`Empty`. Invalid UTF-8 and oversized input produce diagnostic text unless `Empty` is selected.

`DiagramParseOptions` defaults to 128 KiB of source, 256 nodes or participants, 512 expanded edges or message
rows and 16 nesting levels. Pass custom limits to `ParseDiagram` or `.ParseWith(...)`. Limits must be positive.

Each view caches its most recent document and layout by default. Share a `DiagramCache` with `.Cache(...)` to
reuse work across views on the same UI thread. Clear the cache when installed fonts or the text measurement
service change.

## Headers and API overview

| Header | Public API |
| --- | --- |
| [`<huxerui/diagram.h>`](include/huxerui/diagram.h) | `Diagram`, `DiagramStyle`, `DiagramOverflow`, `DiagramErrorMode` and the parsing and layout APIs |
| [`<huxerui/diagram/document.h>`](include/huxerui/diagram/document.h) | `ParseDiagram`, `ParseMermaid`, `ParsePlantUml`, `DiagramLanguage`, `DiagramDocument`, `DiagramParseOptions`, `DiagramDiagnostic` and `DiagramSourceRange` |
| [`<huxerui/diagram/layout.h>`](include/huxerui/diagram/layout.h) | `LayoutDiagram`, `DiagramLayout`, `DiagramLayoutOptions`, `DiagramPalette`, `DiagramElement`, `DiagramSvgOptions` and `DiagramCache` |

## Platform support

Windows, Linux, macOS, Android, iOS and Web (Emscripten) share the C++ parser, layout engine and export API.
HuxerUI provides text measurement, painting and bitmap encoding. Use and release each layout on its measuring
thread. Android and Web require a live application host on the application thread for platform text measurement
and rasterization.

## Preview and tests

Run the [interactive preview](examples/preview) from the repository root. Replace `windows` with `linux`,
`macos`, `android`, `ios` or `web` for the target platform.

```sh
huxerui run windows -e preview
```

Choose Mermaid or PlantUML, select a [sample](examples/preview/src/samples.h) and edit its source.
Switching languages loads the corresponding example when available, or the sequence example otherwise.
Toggle **Orthogonal**, **Optimize routes** or **Adaptive** independently of **Layered**. The preview
starts with both enabled. Turn both off to compare the classic rendering.
Use **Export** to save the current diagram with those settings. The preview grid stays out of exported files.
On Web, a separate **Save** action opens the browser
picker after encoding.

### Running the test suite

With `HUXERUI_HOME` set to the SDK directory, run the desktop tests in a configured compiler shell.

```sh
cmake -S . -B build/tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DHUXERUI_DIAGRAM_BUILD_TESTS=ON
cmake --build build/tests
ctest --test-dir build/tests --output-on-failure
```

The [test suite](tests) covers parsing, layout, source ranges, diagnostics, hit testing, caching, image
encoding and preview interactions.

- **Web** uses Emscripten, Node.js and a Chromium browser. Configure the standalone test project with
  `emcmake cmake -S tests -B build/web-tests -G Ninja -DCMAKE_BUILD_TYPE=Release`, then build and run
  CTest in `build/web-tests`. Set `DIAGRAM_NODE` and `DIAGRAM_BROWSER` if discovery fails.
- **Android** uses the NDK toolchain for the target ABI. Copy `diagram_tests` and its adjacent
  `diagram_tests.resources` directory to the same folder on the device or emulator. Run `./diagram_tests`
  from that folder in `adb shell`. The shell suite uses the `UiTest` reference measurer. Use the preview
  to exercise native bitmap export.

## License

Lib-Diagram is distributed under the [MIT License](LICENSE). The PlantUML reader implements the documented
syntax in C++ and uses the library's existing diagram model. No PlantUML source, binaries or standard
library assets are bundled. The Mermaid parser and data model adapt code from `imgui_rich_md`.
Graph layout adapts the Dagre port in `mermaid.cpp`. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
for source revisions, attribution and license texts to retain when redistributing the library.
The HuxerUI SDK carries its own license and Unicode data notices. The preview's Gradle Wrapper is Apache-2.0.
