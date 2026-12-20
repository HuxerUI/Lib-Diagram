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
    if (word == "class" || word == "interface" || word == "abstract" || word == "enum")
      return DiagramType::Class;
    if (word == "participant" || word == "autonumber") return DiagramType::Sequence;
    if (word == "usecase" || word == "rectangle" || line.text.starts_with(':') || line.text.starts_with('('))
      return DiagramType::UseCase;
    const auto statement = LinkSyntax(line.text);
    if (word == "state" || statement.find("[*]") != string_view::npos) return DiagramType::State;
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

bool HasPlantUmlHeader(string_view source) {
  bool found = false;
  ReadLines(source, [&](const SourceLine& line) {
    found = line.text.starts_with("@start");
    return false;
  });
  return found;
}

void ParsePlantUmlSource(std::vector<SourceLine>& lines, Model& model) {
  SourceLine header{};
  bool closed = false;
  ReadLines(model.source, [&](const SourceLine& line) {
    const auto word = FirstWord(line.text);
    if (closed) Reject(line, DiagramErrorCode::InvalidSyntax, "Expected a single PlantUML diagram");
    if (word == "@startuml") {
      if (header.number || !lines.empty()) Reject(line, DiagramErrorCode::InvalidSyntax, "Unexpected @startuml");
      header = line;
    } else if (line.text == "@enduml") {
      if (!header.number) Reject(line, DiagramErrorCode::InvalidSyntax, "Unexpected @enduml");
      closed = true;
    } else if (word.starts_with('@')) {
      Reject(line, DiagramErrorCode::UnsupportedDiagram, "Unsupported PlantUML directive");
    } else if (word.starts_with('!')) {
      Reject(line, DiagramErrorCode::UnsupportedFeature, "PlantUML preprocessing is disabled");
    } else if (line.text == "left to right direction" || line.text == "top to bottom direction") {
      model.graph.vertical = word == "top";
    } else if (word == "title" || (word == "skinparam" && !line.text.ends_with('{'))) {
      model.diagnostics.push_back({DiagramErrorCode::UnsupportedFeature, DiagramDiagnosticSeverity::Warning,
                                   line.range, "PlantUML presentation directive ignored"});
    } else {
      lines.push_back(line);
    }
    return true;
  });
  if (header.number && !closed) Reject(header, DiagramErrorCode::InvalidSyntax, "Missing @enduml");
  if (lines.empty()) Reject(header, DiagramErrorCode::EmptyDiagram, "Empty PlantUML diagram");
  model.kind = Family(lines);
  if (model.kind == DiagramType::Sequence)
    ParseSequence(lines, model);
  else if (model.kind == DiagramType::Class)
    ParseClass(lines, model);
  else if (model.kind == DiagramType::State)
    ParseState(lines, model);
  else if (model.kind == DiagramType::UseCase)
    ParseUseCase(lines, model);
  else
    Reject(lines.front(), DiagramErrorCode::UnsupportedDiagram, "Unsupported PlantUML diagram");
}

}  // namespace huxerui::diagram::detail::syntax
