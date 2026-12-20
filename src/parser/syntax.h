// Adapted from imgui_rich_md. Copyright (c) 2022-2026 Pascal Thomet. MIT, see THIRD_PARTY_NOTICES.md.
#pragma once

#include "model.h"

#include <cctype>
#include <string_view>

namespace huxerui::diagram::detail::syntax {

using std::string_view;

struct SourceLine {
  int number;
  string_view text;
  DiagramSourceRange range;
};

inline bool IsWordChar(char c) {
  return std::isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

struct SyntaxError {
  int number;
  std::string message;
};

void Parse(Model& model);
void ParseMermaidSource(std::vector<SourceLine>& lines, Model& model);
bool HasPlantUmlHeader(string_view source);
void ParsePlantUmlSource(std::vector<SourceLine>& lines, Model& model);
void ParseSequence(const std::vector<SourceLine>& lines, Model& model);
void ParseClass(const std::vector<SourceLine>& lines, Model& model);

// A cursor over the original statement keeps source offsets in UTF-8 bytes.
struct Scanner {
  string_view s;
  size_t i = 0;

  bool AtEnd() const { return i >= s.size(); }

  char Peek(size_t offset = 0) const { return i + offset < s.size() ? s[i + offset] : '\0'; }

  void SkipSpaces() {
    while (i < s.size() && std::isspace((unsigned char)s[i]))
      ++i;
  }

  string_view Word() {
    size_t start = i;
    while (i < s.size() && IsWordChar(s[i]))
      ++i;
    return s.substr(start, i - start);
  }

  bool Eat(string_view token) {
    if (s.substr(i, token.size()) != token) return false;
    i += token.size();
    return true;
  }

  string_view Rest() const { return i < s.size() ? s.substr(i) : string_view(); }
};

struct UmlName {
  string_view id;
  string_view label;
};

string_view UmlToken(Scanner& sc, int number);
UmlName UmlDeclaration(Scanner& sc, int number);
std::string UmlText(string_view value);
std::optional<Color> UmlColor(Scanner& sc, int number);
Direction UmlDirection(Scanner& sc, char stroke);
void UmlNote(const std::vector<SourceLine>& lines, size_t& index, Scanner& sc, bool left, Node& target);

string_view Trim(string_view text);
string_view FirstWord(string_view line);
string_view AfterFirstWord(string_view line);
std::string CleanLabel(string_view text);
bool ScanQuoted(Scanner& sc, std::string* text);
bool IsStylingLine(string_view word);
[[noreturn]] void LineError(int number, std::string message);
void CheckLimit(bool exceeded, DiagramSourceRange range);

int FindNode(const Graph& graph, string_view id);
int FindSubgraph(const Graph& graph, string_view id);
int AddNode(Graph& graph, string_view id, int subgraph);
int AddSubgraph(Graph& graph, string_view id, const std::string& title, int parent = -1, bool region = false);
void SetDirection(Graph& graph, int group, const SourceLine& line);

void ParseActivity(const std::vector<SourceLine>& lines, Model& model);
void ParseState(const std::vector<SourceLine>& lines, Model& model);
void ParseUmlStructure(const std::vector<SourceLine>& lines, Model& model);
void ParseUseCase(const std::vector<SourceLine>& lines, Model& model);
void ParseArchitecture(const std::vector<SourceLine>& lines, Model& model);
void ParseRequirement(const std::vector<SourceLine>& lines, Model& model);
void ParseGantt(const std::vector<SourceLine>& lines, Model& model);
void ParseMindMap(const std::vector<SourceLine>& lines, Model& model);
void ParseER(const std::vector<SourceLine>& lines, Model& model);

} // namespace huxerui::diagram::detail::syntax
