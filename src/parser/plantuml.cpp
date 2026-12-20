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

}  // namespace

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
  Reject(lines.front(), DiagramErrorCode::UnsupportedDiagram, "Unsupported PlantUML diagram");
}

}  // namespace huxerui::diagram::detail::syntax
