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
      if (actor) seq.roles[i] = Lifeline::Actor;
      return (int)i;
    }
  if (id.empty())
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, seq.current,
                            "Missing participant ID"};
  CheckLimit(seq.participantIds.size() >= seq.maxParticipants, seq.current);
  seq.ranges.push_back(seq.current);
  seq.participantIds.emplace_back(id);
  seq.participantLabels.push_back(CleanLabel(label.empty() ? id : label));
  seq.roles.push_back(actor ? Lifeline::Actor : Lifeline::Participant);
  seq.colors.emplace_back();
  seq.lifetimes.emplace_back();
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

  int pending = -1;

  void Create(int id, int number) {
    auto& life = seq.lifetimes[id];
    if (life.birth >= 0 || life.death >= 0 || pending >= 0) LineError(number, "Repeated or pending creation");
    life.birth = static_cast<int>(seq.rows.size());
    pending = id;
  }

  void Destroy(int id, int number) {
    auto& life = seq.lifetimes[id];
    const int row = static_cast<int>(seq.rows.size()) - 1;
    if (row < 0 || seq.rows.back().isNote || seq.rows.back().pause != SequenceBreak::None ||
        (seq.rows.back().src != id && seq.rows.back().dst != id) || life.death >= 0 || life.birth == row)
      LineError(number, "Destroy requires a preceding message involving a live participant");
    life.death = row;
    life.destruction = seq.current;
    while (Deactivate(id, row)) {}
  }

  void CheckMessage(const SequenceRow& row, int number) {
    if (pending >= 0 && (row.dst != pending || row.src == pending ||
                         seq.lifetimes[pending].birth != static_cast<int>(seq.rows.size())))
      LineError(number, "Expected a creation message to the new participant");
    if (seq.lifetimes[row.src].death >= 0 || seq.lifetimes[row.dst].death >= 0)
      LineError(number, "Message references a destroyed participant");
    pending = -1;
  }

  void Number(SequenceRow& row, int line) {
    if (nextNumber <= 0) return;
    if (numberStep > (std::numeric_limits<int>::max)() - nextNumber)
      LineError(line, "Message number overflow");
    row.number = nextNumber;
    nextNumber += numberStep;
  }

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
  bool create = false, destroy = false;
  if (uml) {
    create = sc.Eat("**");
    destroy = !create && sc.Eat("!!");
    activate = !create && !destroy && sc.Eat("++");
    deactivate = !create && !destroy && !activate && sc.Eat("--");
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
  if (create) parser.Create(row.dst, line.number);
  if (uml) parser.CheckMessage(row, line.number);
  parser.Number(row, line.number);
  int index = (int)seq.rows.size();
  row.range = seq.current;
  seq.rows.push_back(row);
  if (destroy) parser.Destroy(row.dst, line.number);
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
  bool inBox = false;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    d.graph.current = seq.current = line.range;
    CheckLimit(seq.rows.size() > limit || seq.frames.size() > limit || seq.activations.size() > limit, line.range);
    string_view word = FirstWord(line.text);
    string_view rest = AfterFirstWord(line.text);
    if (!uml && (word == "sequenceDiagram" || word == "title" || word.starts_with("title:")))
      continue;
    const bool create = uml && word == "create";
    if (create) {
      word = FirstWord(rest);
      if (word == "actor" || word == "participant" || word == "entity" || word == "queue" ||
          word == "database" || word == "boundary" || word == "control" || word == "collections")
        rest = AfterFirstWord(rest);
      else
        word = "participant";
    }
    if (uml && word == "destroy") {
      Scanner sc{rest};
      const auto id = UmlToken(sc, line.number);
      if (!sc.AtEnd()) LineError(line.number, "Unexpected destroy suffix");
      parser.Destroy(AddParticipant(seq, id), line.number);
      continue;
    }
    if (uml && (line.text.starts_with("==") || line.text.starts_with("..."))) {
      const bool divider = line.text.starts_with("==");
      const string_view marker = divider ? "==" : "...";
      auto label = line.text.substr(marker.size());
      if (!divider && label.empty()) {
        label = "…";
      } else {
        if (!label.ends_with(marker)) LineError(line.number, "Unclosed sequence separator or delay");
        label.remove_suffix(marker.size());
      }
      SequenceRow row;
      row.pause = divider ? SequenceBreak::Divider : SequenceBreak::Delay;
      row.text = UmlText(label);
      if (row.text.empty()) row.text = divider ? "—" : "…";
      row.range = line.range;
      seq.rows.push_back(std::move(row));
      continue;
    }
    if (uml && word == "box") {
      if (inBox) LineError(line.number, "Nested participant boxes are unsupported");
      Scanner sc{rest};
      std::string title;
      if (!sc.AtEnd() && sc.Peek() != '#') title = UmlText(UmlToken(sc, line.number));
      auto color = UmlColor(sc, line.number);
      if (!sc.AtEnd()) LineError(line.number, "Unexpected participant box suffix");
      CheckLimit(seq.boxes.size() + seq.participantIds.size() >= d.graph.limits.max_nodes, line.range);
      seq.boxes.push_back({title, color, seq.participantIds.size(), 0, line.range});
      inBox = true;
      continue;
    }
    if (uml && line.text == "end box") {
      if (!inBox) LineError(line.number, "Unexpected end box");
      auto& box = seq.boxes.back();
      box.last = seq.participantIds.size();
      if (box.first == box.last) LineError(line.number, "Empty participant box");
      inBox = false;
      continue;
    }
    if (uml && word == "return") {
      // The most recently opened activation owns the reply, even after a self-call.
      int latest = -1;
      for (const auto& [id, stack] : parser.openActivations)
        if (!stack.empty()) latest = std::max(latest, stack.back());
      if (latest < 0) LineError(line.number, "Return requires an active call");
      const auto& call = seq.activations[latest];
      if (call.startRow < 0 || seq.rows[call.startRow].isNote || seq.rows[call.startRow].dst != call.participant)
        LineError(line.number, "Activation has no calling message");
      SequenceRow reply;
      reply.src = call.participant;
      reply.dst = seq.rows[call.startRow].src;
      reply.dashed = true;
      reply.text = UmlText(rest);
      reply.range = line.range;
      parser.CheckMessage(reply, line.number);
      parser.Number(reply, line.number);
      parser.Deactivate(reply.src, static_cast<int>(seq.rows.size()));
      seq.rows.push_back(std::move(reply));
      continue;
    }
    if (word == "participant" || word == "actor" ||
        (uml && (word == "database" || word == "boundary" || word == "control" || word == "collections" ||
                 word == "entity" || word == "queue"))) {
      if (uml) {
        Scanner sc{rest};
        const auto name = UmlDeclaration(sc, line.number);
        const auto fill = UmlColor(sc, line.number);
        if (!sc.AtEnd()) LineError(line.number, "Unexpected participant suffix");
        const int id = AddParticipant(seq, name.id, {}, word == "actor");
        CheckLimit(seq.participantIds.size() + seq.boxes.size() > d.graph.limits.max_nodes, line.range);
        if (create) parser.Create(id, line.number);
        if (word == "entity") seq.roles[id] = Lifeline::Entity;
        if (word == "queue") seq.roles[id] = Lifeline::Queue;
        if (word == "database") seq.roles[id] = Lifeline::Database;
        if (word == "boundary") seq.roles[id] = Lifeline::Boundary;
        if (word == "control") seq.roles[id] = Lifeline::Control;
        if (word == "collections") seq.roles[id] = Lifeline::Collections;
        seq.colors[id] = fill;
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
      if (uml && (seq.lifetimes[participant].death >= 0 || parser.pending == participant))
        LineError(line.number, "Activation outside the participant lifetime");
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
  CheckLimit(seq.rows.size() > limit || seq.frames.size() > limit || seq.activations.size() > limit, seq.current);
  if (parser.pending >= 0)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                            seq.ranges[parser.pending], "Missing creation message"};
  if (uml) {
    for (size_t i = 0; i < seq.rows.size(); ++i) {
      const auto& row = seq.rows[i];
      const auto validate = [&](int id) {
        const auto& life = seq.lifetimes[id];
        if (life.birth > static_cast<int>(i) || (life.death >= 0 && life.death < static_cast<int>(i)))
          throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error,
                                  row.range, "Reference outside the participant lifetime"};
      };
      if (row.isNote) {
        for (int id : row.over) validate(id);
      } else if (row.pause == SequenceBreak::None) {
        validate(row.src);
        validate(row.dst);
      }
    }
  }
  if (inBox)
    throw DiagramDiagnostic{DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, seq.boxes.back().range,
                            "Unclosed participant box"};
  CheckLimit(seq.boxes.size() + seq.participantIds.size() > d.graph.limits.max_nodes, seq.current);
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
