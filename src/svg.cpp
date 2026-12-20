#include "scene.h"

#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace huxerui::diagram {
namespace {

std::string Escape(std::string_view source) {
  std::string result;
  for (char c : source) {
    switch (c) {
      case '&':
        result += "&amp;";
        break;
      case '<':
        result += "&lt;";
        break;
      case '>':
        result += "&gt;";
        break;
      case '"':
        result += "&quot;";
        break;
      case '\'':
        result += "&apos;";
        break;
      default:
        result += c;
    }
  }
  return result;
}

void Ink(std::ostream& out, const char* name, Color color) {
  out << ' ' << name << "=\"rgb(" << std::lround(color.red * 255) << ',' << std::lround(color.green * 255) << ','
      << std::lround(color.blue * 255) << ")\"";
  if (color.alpha < 1) out << ' ' << name << "-opacity=\"" << color.alpha << "\"";
}

void Stroke(std::ostream& out, Color color, float width) {
  if (!width) return;
  Ink(out, "stroke", color);
  out << " stroke-width=\"" << width << "\"";
}
}  // namespace

std::string DiagramLayout::ToSvg(const DiagramSvgOptions& options) const {
  const auto [w, h] = MeasuredSize();
  const float scale = options.scale;
  if (scale <= 0 || !std::isfinite(scale) || !std::isfinite(w * scale) || !std::isfinite(h * scale))
    throw std::invalid_argument("Invalid SVG scale");
  if (options.background) detail::Validate(*options.background);
  if (Empty()) return {};
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(8) << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << w * scale << "\" height=\""
      << h * scale << "\" viewBox=\"0 0 " << w << ' ' << h
      << "\" stroke-linejoin=\"round\" stroke-linecap=\"round\">\n";
  if (auto bg = options.background ? options.background : scene_->background) {
    out << "<rect width=\"100%\" height=\"100%\"";
    Ink(out, "fill", *bg);
    out << "/>\n";
  }
  for (const auto& command : scene_->commands) {
    if (auto* b = std::get_if<detail::Box>(&command)) {
      const auto r = b->bounds;
      out << "<rect x=\"" << r.x << "\" y=\"" << r.y << "\" width=\"" << r.width << "\" height=\"" << r.height
          << "\" rx=\"" << b->radius << "\"";
      Ink(out, "fill", b->fill);
      Stroke(out, b->stroke, b->width);
      out << "/>\n";
    } else if (auto* l = std::get_if<detail::Label>(&command)) {
      const auto& font = l->style.font;
      out << "<text xml:space=\"preserve\" x=\"" << l->baseline.x << "\" y=\"" << l->baseline.y << "\" font-size=\""
          << font.Size() << "\" font-weight=\"" << static_cast<int>(font.Weight()) << "\" font-family=\"";
      if (!font.FamilyName().empty()) out << Escape(font.FamilyName()) << ", ";
      out << "sans-serif\"";
      if (font.Slant() == FontSlant::Italic) out << " font-style=\"italic\"";
      if (l->style.decoration == TextDecoration::Underline) out << " text-decoration=\"underline\"";
      Ink(out, "fill", l->style.foreground);
      out << '>' << Escape(l->text) << "</text>\n";
    } else {
      const auto& line = std::get<detail::Line>(command);
      out << "<path d=\"";
      char op = 'M';
      for (Point p : line.points) {
        out << op << p.x << ' ' << p.y;
        op = 'L';
      }
      if (line.fill) {
        out << "Z\"";
        Ink(out, "fill", *line.fill);
      } else
        out << "\" fill=\"none\"";
      Stroke(out, line.stroke, line.width);
      if (line.dashed) out << " stroke-dasharray=\"5 5\"";
      out << "/>\n";
    }
  }
  out << "</svg>\n";
  return out.str();
}

}  // namespace huxerui::diagram
