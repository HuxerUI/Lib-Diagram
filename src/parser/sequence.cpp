// Adapted from imgui_rich_md. Copyright (c) 2022-2026 Pascal Thomet. MIT, see THIRD_PARTY_NOTICES.md.
#include "syntax.h"

#include <algorithm>
#include <charconv>
#include <limits>

namespace huxerui::diagram::detail::syntax {
namespace {

int Positive(string_view value, int number) {
  if (value.empty()) return 1;
  int n{};
  const auto result = std::from_chars(value.data(), value.data() + value.size(), n);
  if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || n < 1)
    LineError(number, "Invalid autonumber value");
  return n;
}

int AddParticipant(Sequence& seq, string_view id, string_view label = {}, bool actor = false) {
  for (size_t i = 0; i < seq.participantIds.size(); ++i)
    if (seq.participantIds[i] == id) {
      if (!label.empty()) seq.participantLabels[i] = CleanLabel(label);
      seq.participantIsActor[i] = seq.participantIsActor[i] || actor;
      return (int)i;
    }
  if (id.empty())
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, seq.current,
                            "Missing participant ID"};
  CheckLimit(seq.participantIds.size() >= seq.maxParticipants, seq.current);
  seq.ranges.push_back(seq.current);
  seq.participantIds.emplace_back(id);
  seq.participantLabels.push_back(CleanLabel(label.empty() ? id : label));
  seq.participantIsActor.push_back(actor);
  return (int)seq.participantIds.size() - 1;
}

bool EqualsNoCase(string_view a, string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
  return true;
}

// Note over A,B: text / Note left of A: text / Note right of A: text
bool ScanNote(string_view line, Sequence& seq) {
  if (!EqualsNoCase(FirstWord(line), "note")) return false;
  string_view rest = AfterFirstWord(line);
  SequenceRow row;
  row.isNote = true;
  bool found = false;
  const std::pair<string_view, int> placements[] = {{"over", 0}, {"right of", 1}, {"left of", -1}};
  for (const auto& [where, placement] : placements)
    if (rest.size() > where.size() && EqualsNoCase(rest.substr(0, where.size()), where) &&
        std::isspace((unsigned char)rest[where.size()])) {
      rest = Trim(rest.substr(where.size()));
      row.notePlacement = placement;
      found = true;
      break;
    }
  size_t colon = rest.find(':');
  if (!found || colon == string_view::npos) return false;
  string_view names = rest.substr(0, colon);
  while (!names.empty()) {
    size_t comma = names.find(',');
    string_view name = Trim(names.substr(0, comma));
    if (name.empty()) return false;
    row.over.push_back(AddParticipant(seq, name));
    if (comma == string_view::npos) break;
    names.remove_prefix(comma + 1);
  }
  if (row.over.empty() || (row.notePlacement != 0 && row.over.size() != 1)) return false;
  row.text = CleanLabel(rest.substr(colon + 1));
  row.range = seq.current;
  seq.rows.push_back(row);
  return true;
}

// The state of the parser of a sequence diagram
struct SequenceParser {
  Sequence& seq;
  std::vector<std::pair<int, int>> openFrames;      // index in seq.frames, line of the opening
  std::map<int, std::vector<int>> openActivations;  // participant -> indices in seq.activations
  int nextNumber = 0, numberStep = 1;               // autonumber (0: off)

  void Activate(int participant, int row) {
    SequenceActivation a;
    a.participant = participant;
    a.startRow = row;
    openActivations[participant].push_back((int)seq.activations.size());
    seq.activations.push_back(a);
  }

  bool Deactivate(int participant, int row) {
    auto& open = openActivations[participant];
    if (open.empty()) return false;
    seq.activations[open.back()].endRow = row;
    open.pop_back();
    return true;
  }
};

// A->>B: text, A-->>+B: text (activates B), B-->>-A: text (deactivates B)
// The arrows: ->, --> (no head), ->>, -->> (filled), -x, --x (cross), -), --) (open), <<->>, <<-->> (both)
bool ScanMessage(const SourceLine& line, SequenceParser& parser, bool uml, std::string* error) {
  Sequence& seq = parser.seq;

  struct ArrowToken {
    string_view token;
    bool dashed;
    SequenceArrow start, end;
  };

  static const ArrowToken arrows[] = {
      {"<<-->>", true, SequenceArrow::Filled, SequenceArrow::Filled},
      {"<<->>", false, SequenceArrow::Filled, SequenceArrow::Filled},
      {"-->>", true, SequenceArrow::None, SequenceArrow::Filled},
      {"->>", false, SequenceArrow::None, SequenceArrow::Filled},
      {"--x", true, SequenceArrow::None, SequenceArrow::Cross},
      {"-x", false, SequenceArrow::None, SequenceArrow::Cross},
      {"--)", true, SequenceArrow::None, SequenceArrow::Open},
      {"-)", false, SequenceArrow::None, SequenceArrow::Open},
      {"-->", true, SequenceArrow::None, SequenceArrow::None},
      {"->", false, SequenceArrow::None, SequenceArrow::None},
  };
  static const ArrowToken plantArrows[] = {
      {"-->>", true, SequenceArrow::None, SequenceArrow::Open},
      {"->>", false, SequenceArrow::None, SequenceArrow::Open},
      {"-->", true, SequenceArrow::None, SequenceArrow::Filled},
      {"->", false, SequenceArrow::None, SequenceArrow::Filled},
      {"<<--", true, SequenceArrow::Open, SequenceArrow::None},
      {"<<-", false, SequenceArrow::Open, SequenceArrow::None},
      {"<--", true, SequenceArrow::Filled, SequenceArrow::None},
      {"<-", false, SequenceArrow::Filled, SequenceArrow::None},
      {"<->", false, SequenceArrow::Filled, SequenceArrow::Filled},
      {"<-->", true, SequenceArrow::Filled, SequenceArrow::Filled},
  };
  Scanner sc{line.text};
  const auto src = uml ? UmlToken(sc, line.number) : sc.Word();
  sc.SkipSpaces();
  const ArrowToken* found = nullptr;
  for (const auto& a : uml ? std::span(plantArrows) : std::span(arrows))
    if (sc.Rest().substr(0, a.token.size()) == a.token && (!found || a.token.size() > found->token.size()))
      found = &a;
  if (src.empty() || !found) return false;
  sc.i += found->token.size();
  sc.SkipSpaces();
  bool activate = !uml && sc.Eat("+"), deactivate = !uml && !activate && sc.Eat("-");
  sc.SkipSpaces();
  const auto dst = uml ? UmlToken(sc, line.number) : sc.Word();
  sc.SkipSpaces();
  if (uml) {
    activate = sc.Eat("++");
    deactivate = !activate && sc.Eat("--");
    sc.SkipSpaces();
  }
  if (dst.empty() || (!sc.Eat(":") && (!uml || !sc.AtEnd()))) return false;
  SequenceRow row;
  row.dashed = found->dashed;
  row.arrowStart = found->start;
  row.arrowEnd = found->end;
  row.src = AddParticipant(seq, src);
  row.dst = AddParticipant(seq, dst);
  if (uml && row.arrowStart != SequenceArrow::None && row.arrowEnd == SequenceArrow::None) {
    std::swap(row.src, row.dst);
    std::swap(row.arrowStart, row.arrowEnd);
  }
  row.text = uml ? UmlText(sc.Rest()) : CleanLabel(sc.Rest());
  if (parser.nextNumber > 0) {
    row.number = parser.nextNumber;
    if (parser.numberStep > (std::numeric_limits<int>::max)() - parser.nextNumber) {
      *error = "Message number overflow";
      return false;
    }
    parser.nextNumber += parser.numberStep;
  }
  int index = (int)seq.rows.size();
  row.range = seq.current;
  seq.rows.push_back(row);
  if (activate) parser.Activate(row.dst, index);
  if (deactivate && !parser.Deactivate(row.src, index)) {
    *error = "`" + std::string(src) + "` is not active";
    return false;
  }
  return true;
}

}  // namespace

void ParseSequence(const std::vector<SourceLine>& lines, Model& d) {
  Sequence& seq = d.sequence;
  SequenceParser parser{seq, {}, {}};
  const auto limit = d.graph.limits.max_edges;
  const bool uml = d.language == DiagramLanguage::PlantUml;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    d.graph.current = seq.current = line.range;
    CheckLimit(seq.rows.size() > limit || seq.frames.size() > limit || seq.activations.size() > limit, line.range);
    string_view word = FirstWord(line.text);
    string_view rest = AfterFirstWord(line.text);
    if (!uml && (word == "sequenceDiagram" || word == "title" || word.starts_with("title:")))
      continue;
    if (word == "participant" || word == "actor") {
      if (uml) {
        Scanner sc{rest};
        const auto name = UmlDeclaration(sc, line.number);
        if (!sc.AtEnd()) LineError(line.number, "Unexpected participant suffix");
        const int id = AddParticipant(seq, name.id, {}, word == "actor");
        seq.participantLabels[id] = UmlText(name.label);
        seq.ranges[id] = line.range;
        continue;
      }
      size_t as = rest.find(" as ");
      if (rest.ends_with(" as")) LineError(line.number, "Missing participant alias");
      if (as == string_view::npos)
        AddParticipant(seq, Trim(rest), {}, word == "actor");
      else
        AddParticipant(seq, Trim(rest.substr(0, as)), Trim(rest.substr(as + 4)), word == "actor");
      continue;
    }
    if (word == "autonumber") {
      Scanner sc{rest};
      string_view start = sc.Word();
      sc.SkipSpaces();
      string_view step = sc.Word();
      parser.nextNumber = Positive(start, line.number);
      parser.numberStep = Positive(step, line.number);
      sc.SkipSpaces();
      if (!sc.AtEnd()) LineError(line.number, "Invalid autonumber arguments");
      continue;
    }
    if (word == "activate" || word == "deactivate") {
      Scanner sc{rest};
      int participant = AddParticipant(seq, uml ? UmlToken(sc, line.number) : Trim(rest));
      if (uml && !sc.AtEnd()) LineError(line.number, "Invalid activation target");
      int row = (int)seq.rows.size() - 1;  // the message just before
      if (word == "activate")
        parser.Activate(participant, row);
      else if (!parser.Deactivate(participant, row)) {
        LineError(line.number, "`" + std::string(Trim(rest)) + "` is not active");
      }
      continue;
    }
    if (word == "loop" || word == "alt" || word == "opt" || word == "par" || word == "critical" ||
        word == "break" || (uml ? word == "group" : word == "rect")) {
      CheckLimit(parser.openFrames.size() >= d.graph.limits.max_nesting, line.range);
      SequenceFrame frame;
      frame.depth = static_cast<int>(parser.openFrames.size());
      frame.range = line.range;
      frame.kind = std::string(word);
      if (word == "rect") {
        frame.color = ParseColor(rest);
        if (!frame.color)
          d.diagnostics.push_back({DiagramErrorCode::UnsupportedFeature, DiagramDiagnosticSeverity::Warning,
                                   line.range, "Unsupported frame color"});
      } else
        frame.label = CleanLabel(rest);
      seq.events.push_back({FrameEvent::Kind::Begin, seq.rows.size(), static_cast<int>(seq.frames.size()), {}});
      parser.openFrames.push_back({(int)seq.frames.size(), line.number});
      seq.frames.push_back(frame);
      continue;
    }
    if (word == "else" || word == "and" || word == "option") {
      const char* owner = word == "else" ? "alt" : word == "and" ? "par" : "critical";
      if (uml && word == "else" && !parser.openFrames.empty() &&
          seq.frames[parser.openFrames.back().first].kind == "par") owner = "par";
      if (parser.openFrames.empty() || seq.frames[parser.openFrames.back().first].kind != owner) {
        LineError(line.number, "`" + std::string(word) + "` outside of " + owner);
      }
      seq.events.push_back(
          {FrameEvent::Kind::Section, seq.rows.size(), parser.openFrames.back().first, CleanLabel(rest)});
      continue;
    }
    if (line.text == "end") {
      if (parser.openFrames.empty()) {
        LineError(line.number, "`end` without a block to close");
      }
      seq.events.push_back({FrameEvent::Kind::End, seq.rows.size(), parser.openFrames.back().first, {}});
      parser.openFrames.pop_back();
      continue;
    }
    if (!uml && (IsStylingLine(word) || word == "links")) {
      ReadStyle(d, line.text);
      continue;
    }
    std::string error;
    if (uml && word == "note") {
      std::string note(line.text);
      if (rest.find(':') == string_view::npos) {
        note += ':';
        while (++i < lines.size() && lines[i].text != "end note") {
          note += '\n';
          note += lines[i].text;
        }
        if (i == lines.size()) LineError(line.number, "Unclosed sequence note");
        seq.current.end = lines[i].range.end;
      }
      if (!ScanNote(note, seq)) LineError(line.number, "Expected a note over, left of or right of a participant");
      seq.rows.back().text = UmlText(seq.rows.back().text);
      continue;
    }
    if ((!uml && ScanNote(line.text, seq)) || ScanMessage(line, parser, uml, &error)) continue;
    LineError(line.number, error.empty() ? "cannot parse `" + std::string(line.text) + "`" : error);
  }
  if (!parser.openFrames.empty()) {
    LineError(parser.openFrames.back().second,
              "`" + seq.frames[parser.openFrames.back().first].kind + "` without its `end`");
  }
  // still active at the end: up to the last row
  for (const auto& [participant, open] : parser.openActivations)
    for (int index : open)
      seq.activations[index].endRow = std::max((int)seq.rows.size() - 1, seq.activations[index].startRow);
}

}  // namespace huxerui::diagram::detail::syntax
