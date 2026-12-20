#include "syntax.h"

namespace huxerui::diagram::detail::syntax {
namespace {

[[noreturn]] void Reject(const SourceLine& line, DiagramErrorCode code, const char* message) {
  throw DiagramDiagnostic{code, DiagramDiagnosticSeverity::Error, line.range, message};
}

// Keep views into the original bytes. PlantUML labels can contain Mermaid comment
// markers and semicolons, so the two languages cannot share a statement splitter.
template <typename Visitor>
void ReadLines(string_view source, Visitor visit) {
  int number = 1;
  size_t begin = source.starts_with("\xEF\xBB\xBF") ? 3 : 0;
  SourceLine comment{};
  while (begin < source.size()) {
    const auto end = source.find('\n', begin);
    auto text = Trim(source.substr(begin, end - begin));
    const auto offset = static_cast<size_t>(text.data() - source.data());
    const SourceLine line{number, text, {offset, offset + text.size()}};
    if (!comment.number && text.starts_with("/'")) comment = line;
    if (comment.number) {
      if (text.ends_with("'/")) comment = {};
    } else if (!text.empty() && !text.starts_with('\'') && !visit(line)) {
      return;
    }
    if (end == source.npos) break;
    begin = end + 1;
    ++number;
  }
  if (comment.number) Reject(comment, DiagramErrorCode::InvalidSyntax, "Unclosed PlantUML comment");
}

// A display name or message can itself contain a diagram marker. Only the
// unquoted endpoints and connector distinguish an otherwise ambiguous link.
std::string LinkSyntax(string_view text) {
  std::string result;
  bool quoted = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    if (quoted && ch == '\\' && i + 1 < text.size()) {
      ++i;
    } else if (ch == '"') {
      quoted = !quoted;
      result += ch;
    } else if (!quoted) {
      if (ch == ':') break;
      result += ch;
    }
  }
  return result;
}

DiagramType Family(const std::vector<SourceLine>& lines) {
  bool sequence = false, relation = false, actor = false;
  bool interfaceDecl = false, boundary = false, entity = false;
  bool note = false;
  for (const auto& line : lines) {
    const auto word = FirstWord(line.text);
    if (note) {
      note = line.text != "end note";
      continue;
    }
    if (word == "note") {
      note = line.text.find(':') == string_view::npos;
      continue;
    }
    const bool action = line.text.starts_with(':') &&
                        (line.text.ends_with(';') || line.text.find(':', 1) == string_view::npos);
    if (word == "partition" || word == "switch" || line.text.starts_with("switch("))
      return DiagramType::Activity;
    if (line.text == "start" || line.text == "fork" || word == "repeat" || word == "while" || word == "if" ||
        line.text.starts_with('|') || action || (line.text.starts_with('#') && line.text.find(':') != string_view::npos))
      return DiagramType::Activity;
    if (word == "port" || word == "portin" || word == "portout" || word == "portIn" || word == "portOut")
      return DiagramType::Component;
    if (word == "component" || word == "node" || word == "cloud" || word == "folder" ||
        word == "frame" || line.text.starts_with("()") || (word == "database" && line.text.ends_with('{')))
      return DiagramType::Component;
    // Interfaces and rectangles also occur before the first explicit component.
    if (word == "interface") interfaceDecl = true;
    if (word == "rectangle") boundary = true;
    if (word == "class" || word == "abstract" || word == "enum" || (word == "interface" && line.text.ends_with('{')))
      return DiagramType::Class;
    if (word == "participant" || word == "autonumber" || word == "box" || word == "boundary" ||
        word == "control" || word == "collections" || word == "queue" || word == "create" ||
        word == "destroy" || line.text.starts_with("==") || line.text.starts_with("..."))
      return DiagramType::Sequence;
    if (word == "database") sequence = true;
    // An entity without fields may be a lifeline. Look for a message or a cardinality first.
    if (word == "entity") {
      if (line.text.ends_with('{') || line.text.ends_with('}')) return DiagramType::EntityRelationship;
      entity = true;
      continue;
    }
    if (word == "usecase" || line.text.starts_with(':') || line.text.starts_with('('))
      return DiagramType::UseCase;
    const auto statement = LinkSyntax(line.text);
    if (statement.find("||") != string_view::npos || statement.find("}o") != string_view::npos ||
        statement.find("o{") != string_view::npos || statement.find("}|") != string_view::npos ||
        statement.find("|{") != string_view::npos || statement.find("|o--o|") != string_view::npos ||
        statement.find("|o..o|") != string_view::npos) return DiagramType::EntityRelationship;
    if (word == "state" || statement.find("[*]") != string_view::npos) return DiagramType::State;
    if (statement.starts_with('[') || statement.find("()") != string_view::npos ||
        (statement.find('[') != string_view::npos && statement.find_first_of("-.") != string_view::npos))
      return DiagramType::Component;
    if (statement.find('(') != string_view::npos && statement.find_first_of("-.") != string_view::npos)
      return DiagramType::UseCase;
    if (word == "actor") actor = true;
    // Only a standalone 'o' at the connector is an aggregation marker.
    if (statement.find(" o--") != string_view::npos || statement.find("--o ") != string_view::npos ||
        (statement.find(" -- ") != string_view::npos && statement.find('<') == string_view::npos &&
         statement.find('>') == string_view::npos)) relation = true;
    for (auto token : {"<|", "|>", "*--", "--*", "..>"})
      if (statement.find(token) != string_view::npos) relation = true;
    if (statement.find("->") != string_view::npos || statement.find("<-") != string_view::npos)
      sequence = true;
  }
  if (entity && !sequence && !actor) return DiagramType::EntityRelationship;
  if (interfaceDecl) return DiagramType::Class;
  if (boundary) return DiagramType::UseCase;
  if (relation) return actor ? DiagramType::UseCase : DiagramType::Class;
  return (actor || sequence) ? DiagramType::Sequence : DiagramType::Unknown;
}

}  // namespace

string_view UmlToken(Scanner& sc, int number) {
  sc.SkipSpaces();
  const bool quoted = sc.Eat("\"");
  const auto start = sc.i;
  if (quoted) {
    while (!sc.AtEnd() && sc.Peek() != '"') {
      if (sc.Peek() == '\\' && sc.Peek(1)) ++sc.i;
      ++sc.i;
    }
    if (sc.AtEnd()) LineError(number, "Unclosed quoted name");
  } else {
    while (IsWordChar(sc.Peek()) || (sc.Peek() == '.' && IsWordChar(sc.Peek(1)))) ++sc.i;
  }
  const auto name = sc.s.substr(start, sc.i - start);
  if (Trim(name).empty()) LineError(number, "Expected a name");
  if (quoted) ++sc.i;
  sc.SkipSpaces();
  return name;
}

// PlantUML accepts both "Display name" as ID and ID as "Display name".
UmlName UmlDeclaration(Scanner& sc, int number) {
  const auto first = UmlToken(sc, number);
  if (FirstWord(sc.Rest()) != "as") return {first, first};
  sc.Eat("as");
  sc.SkipSpaces();
  const bool display = sc.Peek() == '"';
  const auto second = UmlToken(sc, number);
  return display ? UmlName{first, second} : UmlName{second, first};
}

std::string UmlText(string_view value) {
  value = Trim(value);
  std::string text;
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '\\' && i + 1 < value.size()) {
      const auto next = value[i + 1];
      if (next == 'n' || next == '"' || next == '\\') {
        text += next == 'n' ? '\n' : next;
        ++i;
        continue;
      }
    }
    text += value[i];
  }
  return text;
}

std::optional<Color> UmlColor(Scanner& sc, int number) {
  sc.SkipSpaces();
  if (!sc.Eat("#")) return {};
  const auto token = sc.Word();
  sc.SkipSpaces();
  std::string name(token);
  for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (auto color = ParseColor("#" + name)) return color;
  if (auto color = ParseColor(name)) return color;
  static const std::map<string_view, string_view> names{
      {"lightblue", "#add8e6"}, {"lightgreen", "#90ee90"}, {"lightyellow", "#ffffe0"},
      {"lightgray", "#d3d3d3"}, {"lightgrey", "#d3d3d3"}, {"pink", "#ffc0cb"}, {"orange", "#ffa500"},
      {"yellow", "#ffff00"}, {"cyan", "#00ffff"}, {"purple", "#800080"}, {"gray", "#808080"},
      {"skyblue", "#87ceeb"}, {"palegreen", "#98fb98"}, {"lavender", "#e6e6fa"}, {"wheat", "#f5deb3"},
      {"aliceblue", "#f0f8ff"}, {"aqua", "#00ffff"}, {"aquamarine", "#7fffd4"}, {"azure", "#f0ffff"},
      {"beige", "#f5f5dc"}, {"bisque", "#ffe4c4"}, {"brown", "#a52a2a"}, {"coral", "#ff7f50"},
      {"cornflowerblue", "#6495ed"}, {"crimson", "#dc143c"}, {"darkblue", "#00008b"}, {"darkgray", "#a9a9a9"},
      {"darkgrey", "#a9a9a9"}, {"darkgreen", "#006400"}, {"darkorange", "#ff8c00"}, {"darkred", "#8b0000"},
      {"gold", "#ffd700"}, {"grey", "#808080"}, {"honeydew", "#f0fff0"}, {"indigo", "#4b0082"},
      {"ivory", "#fffff0"}, {"khaki", "#f0e68c"}, {"lightcoral", "#f08080"}, {"lightcyan", "#e0ffff"},
      {"lightpink", "#ffb6c1"}, {"lightsalmon", "#ffa07a"}, {"lightskyblue", "#87cefa"}, {"lime", "#00ff00"},
      {"linen", "#faf0e6"}, {"magenta", "#ff00ff"}, {"maroon", "#800000"}, {"mintcream", "#f5fffa"},
      {"mistyrose", "#ffe4e1"}, {"navy", "#000080"}, {"olive", "#808000"}, {"orchid", "#da70d6"},
      {"paleturquoise", "#afeeee"}, {"peachpuff", "#ffdab9"}, {"plum", "#dda0dd"}, {"royalblue", "#4169e1"},
      {"salmon", "#fa8072"}, {"seagreen", "#2e8b57"}, {"silver", "#c0c0c0"}, {"snow", "#fffafa"},
      {"steelblue", "#4682b4"}, {"tan", "#d2b48c"}, {"teal", "#008080"}, {"thistle", "#d8bfd8"},
      {"tomato", "#ff6347"}, {"turquoise", "#40e0d0"}, {"violet", "#ee82ee"}, {"whitesmoke", "#f5f5f5"}};
  const auto it = names.find(name);
  if (it == names.end()) LineError(number, "Expected a hex or supported named color");
  return ParseColor(it->second);
}

Direction UmlDirection(Scanner& sc, char stroke) {
  const auto start = sc.i;
  const auto word = sc.Word();
  if (sc.Peek() == stroke) {
    ++sc.i;
    if (word == "left" || word == "l") return Direction::Left;
    if (word == "right" || word == "r") return Direction::Right;
    if (word == "up" || word == "u") return Direction::Up;
    if (word == "down" || word == "d") return Direction::Down;
  }
  sc.i = start;
  return Direction::Auto;
}

void UmlNote(const std::vector<SourceLine>& lines, size_t& index, Scanner& sc, bool left, Node& target) {
  const auto& line = lines[index];
  StateNote note{{}, left, line.range};
  sc.SkipSpaces();
  if (sc.Eat(":")) {
    note.text = UmlText(sc.Rest());
  } else {
    if (!sc.AtEnd()) LineError(line.number, "Invalid note target");
    while (++index < lines.size() && lines[index].text != "end note") {
      if (!note.text.empty()) note.text += '\n';
      note.text += UmlText(lines[index].text);
    }
    if (index == lines.size()) LineError(line.number, "Unclosed note");
    note.range.end = lines[index].range.end;
  }
  if (note.text.empty()) LineError(line.number, "Empty note");
  target.notes.push_back(std::move(note));
}

bool HasPlantUmlHeader(string_view source) {
  bool found = false;
  ReadLines(source, [&](const SourceLine& line) {
    found = line.text.starts_with("@start");
    return false;
  });
  return found;
}

void ParsePlantUmlSource(std::vector<SourceLine>& lines, Model& model) {
  SourceLine header{}, style{};
  size_t styleDepth = 0;
  bool closed = false, note = false, members = false;
  string_view endDirective;
  Caption* block = nullptr;
  std::string terminator;
  ReadLines(model.source, [&](const SourceLine& line) {
    const auto word = FirstWord(line.text);
    if (closed) Reject(line, DiagramErrorCode::InvalidSyntax, "Expected a single PlantUML diagram");
    if (word.starts_with('!'))
      Reject(line, DiagramErrorCode::UnsupportedFeature, "PlantUML preprocessing is disabled");
    if (styleDepth || (!block && !members && !note && word == "skinparam")) {
      if (word.starts_with('@')) Reject(style, DiagramErrorCode::InvalidSyntax, "Unclosed skinparam block");
      if (!styleDepth) style = line;
      bool quoted = false;
      for (size_t i = 0; i < line.text.size(); ++i) {
        const auto ch = line.text[i];
        if (quoted && ch == '\\' && i + 1 < line.text.size()) {
          ++i;
        } else if (ch == '"') {
          quoted = !quoted;
        } else if (!quoted && ch == '{') {
          CheckLimit(++styleDepth > model.graph.limits.max_nesting, line.range);
        } else if (!quoted && ch == '}') {
          if (!styleDepth) Reject(line, DiagramErrorCode::InvalidSyntax, "Unexpected end of skinparam");
          if (!--styleDepth && !Trim(line.text.substr(i + 1)).empty())
            Reject(line, DiagramErrorCode::InvalidSyntax, "Unexpected text after skinparam");
        }
      }
      if (!styleDepth) {
        style.range.end = line.range.end;
        model.diagnostics.push_back({DiagramErrorCode::UnsupportedFeature, DiagramDiagnosticSeverity::Warning,
                                     style.range, "Ignored skinparam setting, using native diagram styles"});
      }
      return true;
    }
    if (block && !word.starts_with('@')) {
      if (line.text == "end " + terminator || line.text == "end" + terminator) {
        block->range.end = line.range.end;
        block = nullptr;
      } else {
        if (!block->text.empty()) block->text += '\n';
        block->text += UmlText(line.text);
      }
    } else if (members && !word.starts_with('@')) {
      // A member named title, header or footer is data, even without a visibility prefix.
      lines.push_back(line);
      members = line.text != "}";
    } else if (note && !word.starts_with('@')) {
      lines.push_back(line);
      note = line.text != "end note";
    } else if (word == "@startuml" || word == "@startmindmap" || word == "@startgantt") {
      if (header.number || !lines.empty()) Reject(line, DiagramErrorCode::InvalidSyntax, "Unexpected diagram start");
      endDirective = word == "@startgantt" ? "@endgantt" : word == "@startmindmap" ? "@endmindmap" : "@enduml";
      header = line;
    } else if (line.text == "@enduml" || line.text == "@endmindmap" || line.text == "@endgantt") {
      if (line.text != endDirective)
        Reject(line, DiagramErrorCode::InvalidSyntax, "Mismatched PlantUML terminator");
      closed = true;
    } else if (word.starts_with('@')) {
      Reject(line, DiagramErrorCode::UnsupportedDiagram, "Unsupported PlantUML directive");
    } else if (word == "title" || word == "header" || word == "footer" || word == "legend") {
      auto& caption = word == "title" ? model.title : word == "header" ? model.header
                                      : word == "footer" ? model.footer : model.legend;
      const auto text = AfterFirstWord(line.text);
      caption = {{}, line.range};
      if (text.empty() || word == "legend") {
        block = &caption;
        terminator = word;
      } else {
        caption.text = UmlText(text);
      }
    } else if (line.text == "left to right direction" || line.text == "top to bottom direction") {
      model.graph.vertical = word == "top";
    } else {
      note = word == "note" && line.text.find(':') == string_view::npos;
      members = line.text.ends_with('{') && (word == "entity" || word == "class" || word == "abstract" ||
                                            word == "interface" || word == "enum");
      lines.push_back(line);
    }
    return true;
  });
  if (styleDepth) Reject(style, DiagramErrorCode::InvalidSyntax, "Unclosed skinparam block");
  if (block) throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                                     block->range, "Unclosed " + terminator};
  if (header.number && !closed)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            header.range, "Missing " + std::string(endDirective)};
  if (lines.empty()) Reject(header, DiagramErrorCode::EmptyDiagram, "Empty PlantUML diagram");
  model.kind = endDirective == "@endgantt" ? DiagramType::Gantt
             : endDirective == "@endmindmap" ? DiagramType::MindMap
                                             : Family(lines);
  if (model.kind == DiagramType::Gantt)
    ParseGantt(lines, model);
  else if (model.kind == DiagramType::MindMap)
    ParseMindMap(lines, model);
  else if (model.kind == DiagramType::Sequence)
    ParseSequence(lines, model);
  else if (model.kind == DiagramType::Class)
    ParseClass(lines, model);
  else if (model.kind == DiagramType::Activity)
    ParseActivity(lines, model);
  else if (model.kind == DiagramType::EntityRelationship)
    ParseER(lines, model);
  else if (model.kind == DiagramType::State)
    ParseState(lines, model);
  else if (model.kind == DiagramType::UseCase || model.kind == DiagramType::Component)
    ParseUmlStructure(lines, model);
  else
    Reject(lines.front(), DiagramErrorCode::UnsupportedDiagram, "Unsupported PlantUML diagram");
}

}  // namespace huxerui::diagram::detail::syntax
