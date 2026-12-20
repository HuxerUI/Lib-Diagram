#include "syntax.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace huxerui::diagram {
namespace {

// Reject overlong encodings, surrogates and control characters that cannot be emitted as XML.
std::size_t InvalidByte(std::string_view input) {
  for (std::size_t i = 0; i < input.size();) {
    const auto start = i;
    const auto lead = static_cast<unsigned char>(input[i++]);
    if (lead < 0x80) {
      if (lead < 32 && lead != '\t' && lead != '\n' && lead != '\r') return start;
      continue;
    }
    if (lead < 0xc2 || lead > 0xf4) return start;
    const int n = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    unsigned cp = lead & (0x3f >> n);
    for (int j = 0; j < n; ++j) {
      if (i == input.size() || (input[i] & 0xc0) != 0x80) return start;
      cp = (cp << 6) | (input[i++] & 0x3f);
    }
    if ((n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) || (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff ||
        cp == 0xfffe || cp == 0xffff)
      return start;
  }
  return input.size();
}

std::string_view Strip(std::string_view s) {
  const auto first = s.find_first_not_of(" \t\r\n\"");
  return first == s.npos ? std::string_view{} : s.substr(first, s.find_last_not_of(" \t\r\n\"") - first + 1);
}

std::optional<float> Number(std::string_view s) {
  s = Strip(s);
  if (s.empty()) return {};
  float result = 0, factor = 1;
  bool decimal = false, digit = false;
  for (char c : s) {
    if (c == '.' && !decimal) {
      decimal = true;
      continue;
    }
    if (c < '0' || c > '9') return {};
    digit = true;
    if (decimal)
      result += (c - '0') * (factor *= 0.1F);
    else
      result = result * 10 + (c - '0');
    if (result > 10000) return {};
  }
  if (!digit) return {};
  return result;
}

}  // namespace

DiagramDocument::DiagramDocument() : data_(std::make_shared<detail::Model>()) {}

DiagramDocument::DiagramDocument(std::shared_ptr<const detail::Model> data) : data_(std::move(data)) {}

DiagramLanguage DiagramDocument::Language() const noexcept {
  return data_->language;
}

DiagramType DiagramDocument::Type() const noexcept {
  return data_->kind;
}

std::string_view DiagramDocument::Source() const noexcept {
  return data_->source;
}

bool DiagramDocument::Empty() const noexcept {
  return data_->Empty();
}

bool DiagramDocument::HasErrors() const noexcept {
  return std::any_of(data_->diagnostics.begin(), data_->diagnostics.end(),
                     [](const auto& item) { return item.severity == DiagramDiagnosticSeverity::Error; });
}

std::span<const DiagramDiagnostic> DiagramDocument::Diagnostics() const noexcept {
  return data_->diagnostics;
}

DiagramDocument ParseMermaid(std::string_view source, const DiagramParseOptions& options) {
  auto limits = options;
  limits.language = DiagramLanguage::Mermaid;
  return ParseDiagram(source, limits);
}

DiagramDocument ParsePlantUml(std::string_view source, const DiagramParseOptions& options) {
  auto limits = options;
  limits.language = DiagramLanguage::PlantUml;
  return ParseDiagram(source, limits);
}

DiagramDocument ParseDiagram(std::string_view source, const DiagramParseOptions& options) {
  if (!options.max_input_bytes || !options.max_nodes || !options.max_edges || !options.max_nesting)
    throw std::invalid_argument("Diagram limits must be positive");
  auto m = std::make_shared<detail::Model>();
  m->graph.limits = options;
  m->language = options.language;
  m->source = std::string(source);
  if (source.size() > options.max_input_bytes) {
    m->diagnostics.push_back({DiagramErrorCode::InputTooLarge,
                              DiagramDiagnosticSeverity::Error,
                              {options.max_input_bytes, source.size()},
                              "Diagram input is too large"});
  } else if (const auto i = InvalidByte(source); i != source.size()) {
    m->diagnostics.push_back({DiagramErrorCode::InvalidUtf8,
                              DiagramDiagnosticSeverity::Error,
                              {i, i + 1},
                              "Invalid UTF-8 or control character"});
  } else {
    detail::syntax::Parse(*m);
  }
  return detail::DocumentAccess::Make(std::move(m));
}

namespace detail {

namespace syntax {

void Parse(Model& d) {
  std::vector<SourceLine> lines;
  d.sequence.maxParticipants = d.graph.limits.max_nodes;
  try {
    if (d.language == DiagramLanguage::Auto)
      d.language = HasPlantUmlHeader(d.source) ? DiagramLanguage::PlantUml : DiagramLanguage::Mermaid;
    d.graph.limits.language = d.language;
    if (d.language == DiagramLanguage::PlantUml)
      ParsePlantUmlSource(lines, d);
    else
      ParseMermaidSource(lines, d);
    const auto& limits = d.graph.limits;
    CheckLimit(d.graph.edges.size() > limits.max_edges ||
                   d.graph.nodes.size() + d.graph.subgraphs.size() > limits.max_nodes ||
                   d.sequence.rows.size() > limits.max_edges || d.sequence.frames.size() > limits.max_edges ||
                   d.sequence.activations.size() > limits.max_edges,
               d.graph.current);
    if (d.Empty())
      throw DiagramDiagnostic{DiagramErrorCode::EmptyDiagram, DiagramDiagnosticSeverity::Error, lines.front().range,
                              "Diagram has no elements"};
  } catch (const SyntaxError& e) {
    auto range = d.graph.current;
    for (const auto& line : lines) {
      if (line.number != e.number) continue;
      range = line.range;
      if (line.range == d.graph.current) break;
    }
    d.diagnostics.push_back({DiagramErrorCode::InvalidSyntax, DiagramDiagnosticSeverity::Error, range,
                             "Line " + std::to_string(e.number) + ": " + e.message});
  } catch (const DiagramDiagnostic& diag) {
    d.diagnostics.push_back(diag);
  }
}

}  // namespace syntax

std::optional<Color> ParseColor(std::string_view s) {
  s = Strip(s);
  if (s == "transparent" || s == "none") return Color::Transparent();
  if (s == "white") return Color::White();
  if (s == "black") return Color::Black();
  if (s == "red") return Color::Rgb(255, 0, 0);
  if (s == "green") return Color::Rgb(0, 128, 0);
  if (s == "blue") return Color::Rgb(0, 0, 255);
  if (s.starts_with("#")) {
    s.remove_prefix(1);
    if (s.size() != 3 && s.size() != 4 && s.size() != 6 && s.size() != 8) return {};
    std::uint32_t rgba = 0;
    for (char ch : s) {
      unsigned v = 0;
      if (std::from_chars(&ch, &ch + 1, v, 16).ec != std::errc{}) return {};
      rgba = s.size() < 5 ? (rgba << 8) | v * 17 : (rgba << 4) | v;
    }
    if (s.size() == 3 || s.size() == 6) rgba = (rgba << 8) | 255;
    return Color::Rgba32(rgba);
  }
  if ((s.starts_with("rgb(") || s.starts_with("rgba(")) && s.ends_with(")")) {
    const int count = s[3] == 'a' ? 4 : 3;
    s.remove_prefix(count + 1);
    s.remove_suffix(1);
    Color c = Color::Black();
    float* channels[] = {&c.red, &c.green, &c.blue, &c.alpha};
    for (int i = 0; i < count; ++i) {
      const auto end = s.find(',');
      auto value = Number(s.substr(0, end));
      const float max = i == 3 ? 1.0F : 255.0F;
      if (!value || *value > max || ((i == count - 1) != (end == s.npos))) return {};
      *channels[i] = *value / max;
      if (end != s.npos) s.remove_prefix(end + 1);
    }
    return c;
  }
  return {};
}

void NodeStyle::Merge(const NodeStyle& other) {
  if (other.fill) fill = other.fill;
  if (other.stroke) stroke = other.stroke;
  if (other.text) text = other.text;
  if (other.width) width = other.width;
}

NodeStyle Graph::Style(const std::string& id) const {
  NodeStyle out;
  if (auto it = definitions.find("default"); it != definitions.end()) out = it->second;
  if (auto names = classes.find(id); names != classes.end()) {
    for (const auto& name : names->second)
      if (auto def = definitions.find(name); def != definitions.end()) out.Merge(def->second);
  }
  if (auto it = styles.find(id); it != styles.end()) out.Merge(it->second);
  return out;
}

void ReadStyle(Model& m, std::string_view line) {
  auto token = [&] {
    const auto n = line.find_first_of(" \t");
    auto word = line.substr(0, n);
    line = n == line.npos ? std::string_view{} : Strip(line.substr(n));
    return word;
  };
  auto warn = [&] {
    m.diagnostics.push_back({DiagramErrorCode::UnsupportedFeature, DiagramDiagnosticSeverity::Warning,
                             m.graph.current, "Unsupported style or interaction ignored"});
  };
  auto kind = token();
  auto ids = token();
  if (m.kind == DiagramType::Sequence || ids.empty() || line.empty() ||
      (kind != "style" && kind != "classDef" && kind != "cssClass" && kind != "class")) {
    warn();
    return;
  }
  NodeStyle style;
  const bool assign = kind == "class" || kind == "cssClass";
  if (!assign) {
    while (!line.empty()) {
      auto end = line.find(',');
      auto paren = line.find('(');
      if (paren < end) {
        const auto close = line.find(')', paren);
        if (close == line.npos) {
          warn();
          return;
        }
        end = line.find(',', close);
      }
      const auto property = line.substr(0, end);
      auto colon = property.find(':');
      if (colon == property.npos) {
        warn();
        return;
      }
      const auto name = Strip(property.substr(0, colon));
      auto value = Strip(property.substr(colon + 1));
      if (name == "stroke-width") {
        if (value.ends_with("px")) value.remove_suffix(2);
        const auto width = Number(value);
        if (width && *width <= 32)
          style.width = width;
        else
          warn();
      } else {
        const auto color = ParseColor(value);
        if (!color)
          warn();
        else if (name == "fill")
          style.fill = color;
        else if (name == "stroke")
          style.stroke = color;
        else if (name == "color")
          style.text = color;
        else
          warn();
      }
      if (end == line.npos) break;
      line.remove_prefix(end + 1);
    }
  }
  if (assign && line.find_first_of(" \t,") != std::string_view::npos) {
    warn();
    return;
  }
  if (static_cast<std::size_t>(std::count(ids.begin(), ids.end(), ',')) >= m.graph.limits.max_nodes) {
    throw DiagramDiagnostic{DiagramErrorCode::LimitExceeded, DiagramDiagnosticSeverity::Error, m.graph.current,
                            "Too many style targets"};
  }
  while (!ids.empty()) {
    const auto comma = ids.find(',');
    const std::string id(Strip(ids.substr(0, comma)));
    if (assign)
      m.graph.classes[id].emplace_back(line);
    else if (kind == "classDef")
      m.graph.definitions[id].Merge(style);
    else
      m.graph.styles[id].Merge(style);
    if (comma == ids.npos) break;
    ids.remove_prefix(comma + 1);
  }
}
}  // namespace detail
}  // namespace huxerui::diagram
