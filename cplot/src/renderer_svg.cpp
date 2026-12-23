// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// SVG backend. Output is deterministic: fixed number formatting, fixed
// attribute order, no timestamps, no random IDs.
#include "cplot/svg.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <locale>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/base64.hpp>
#include <cworks/app_error.hpp>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <cworks/format.hpp>
#include <cworks/text.hpp>
#include <ckplots/math.hpp>

#include "cplot/text.hpp"
#include "jpeg_internal.hpp"
#include "format_c.hpp"
#include "scene_internal.hpp"

namespace cplot {

namespace detail {

/// Trim the trailing zeros (and then the dot) a fixed-precision format
/// leaves behind, and normalise "-0" — a negative zero is the same number
/// as zero but a different byte sequence, which a byte-exact golden must
/// not have to tolerate.
std::string trim_fixed(std::string s) {
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

std::string svg_num(double v) {
    if (!std::isfinite(v)) return "0";
    // C-locale format: every SVG/PDF coordinate flows through here, and a
    // comma-radix locale would turn "12.50" into "12,50" — which also breaks
    // the comma-separated points="x,y" geometry (see format_c.hpp).
    return trim_fixed(format_c("%.2f", v));
}

std::string matrix_num(double v) {
    if (!std::isfinite(v)) return "0";
    return trim_fixed(format_c("%.6f", v));
}

} // namespace detail

namespace {

using detail::svg_num;

/// Text for an element's content or a quoted attribute. What XML cannot hold
/// at all — control characters, malformed UTF-8 — is replaced first: escaping
/// does not help there, and one such byte makes the file unreadable.
std::string escape_xml(std::string_view raw) {
    const std::string text = cworks::xml_safe_text(raw);
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string alpha_num(double a) {
    std::string s = detail::format_c("%.3f", a);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s.empty() ? "0" : s;
}

/// Stroke and fill presentation attributes. Every property is written
/// only when it differs from SVG's own initial value, so a document
/// that uses the defaults stays as small — and as byte-stable — as the
/// geometry it describes.
void append_style(std::ostringstream& o, const ShapeStyle& s, const std::string& gradient = {}) {
    if (!gradient.empty()) {
        o << " fill=\"url(#" << gradient << ")\"";
        if (s.fill_rule == FillRule::EvenOdd) o << " fill-rule=\"evenodd\"";
    } else if (s.fill) {
        if (s.fill->a <= 0.0) {
            o << " fill=\"none\"";
        } else {
            o << " fill=\"" << s.fill->hex() << "\"";
            if (s.fill->a < 1.0) o << " fill-opacity=\"" << alpha_num(s.fill->a) << "\"";
            if (s.fill_rule == FillRule::EvenOdd) o << " fill-rule=\"evenodd\"";
        }
    } else {
        o << " fill=\"none\"";
    }
    if (s.stroke && s.stroke->a > 0.0 && s.stroke_width > 0.0) {
        o << " stroke=\"" << s.stroke->hex() << "\"";
        if (s.stroke->a < 1.0) o << " stroke-opacity=\"" << alpha_num(s.stroke->a) << "\"";
        o << " stroke-width=\"" << svg_num(s.stroke_width) << "\"";
        if (!s.dash.empty()) {
            o << " stroke-dasharray=\"";
            for (std::size_t i = 0; i < s.dash.lengths.size(); ++i) {
                if (i) o << ",";
                o << svg_num(s.dash.lengths[i]);
            }
            o << "\"";
            if (s.dash.phase != 0.0)
                o << " stroke-dashoffset=\"" << svg_num(s.dash.phase) << "\"";
        }
        switch (s.cap) {
        case LineCap::Butt: break; // SVG initial value
        case LineCap::Round: o << " stroke-linecap=\"round\""; break;
        case LineCap::Square: o << " stroke-linecap=\"square\""; break;
        }
        switch (s.join) {
        case LineJoin::Miter: break; // SVG initial value
        case LineJoin::Round: o << " stroke-linejoin=\"round\""; break;
        case LineJoin::Bevel: o << " stroke-linejoin=\"bevel\""; break;
        }
        // SVG's initial stroke-miterlimit is 4, PDF's is 10. ShapeStyle
        // adopts SVG's, so SVG stays silent on the default while the PDF
        // backend always states it — both then clip miters identically.
        if (s.miter_limit != 4.0)
            o << " stroke-miterlimit=\"" << svg_num(s.miter_limit) << "\"";
    }
}

/// What painting a scene carries from group to group: the cancellation it
/// polls, the id namespace and the next clip and gradient ids, and the fonts
/// the text is set in when the document carries them.
struct RenderContext {
    const cworks::CancelToken* cancellation = nullptr;
    const std::string& id_prefix;
    std::size_t next_clip = 0;
    std::size_t next_gradient = 0;
    const SvgFontEmbedding* fonts = nullptr;
};

/// Whether `text` has a space an SVG viewer would collapse: at either end,
/// or next to another.
bool keeps_spaces(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t'; };
    if (text.empty()) return false;
    if (space(text.front()) || space(text.back())) return true;
    for (std::size_t i = 1; i < text.size(); ++i)
        if (space(text[i]) && space(text[i - 1])) return true;
    return false;
}

void append_font(std::ostringstream& o, const TextItem& text, const SvgFontEmbedding* fonts) {
    const Font& f = text.font;
    const std::string embedded_family=fonts ? fonts->family_of(text) : std::string{};
    const std::string_view family=fonts ? std::string_view(embedded_family) : std::string_view(f.family);
    o << " font-family=\"" << escape_xml(family)
      << "\" font-size=\"" << svg_num(f.size) << "\"";
    if (f.weight == FontWeight::Bold) o << " font-weight=\"bold\"";
    if (f.style == FontStyle::Italic) o << " font-style=\"italic\"";
}

/// One picture filling `box`.
///
/// Decoded pixels are written as a PNG. A JPEG is written as itself: its
/// stream becomes the `data:image/jpeg` URI unchanged, and when its EXIF
/// orientation turns it, the `<image>` spans the unit square under a matrix
/// that turns it the same way. SVG viewers disagree about whether an
/// embedded JPEG's EXIF orientation applies, so the embedded copy says
/// "as stored" — that two-byte field is the one thing rewritten — and the
/// matrix alone decides, identically in every viewer.
void render_picture(std::ostringstream& o, const ImageContent& image, const RectF& box,
                    double opacity, const cworks::CancelToken* cancellation) {
    detail::check_cancelled(cancellation);
    const auto* jpeg = std::get_if<JpegPicture>(&image);
    const bool upright = jpeg == nullptr || jpeg->info().orientation == 1;
    if (upright) {
        o << "  <image x=\"" << svg_num(box.x) << "\" y=\"" << svg_num(box.y) << "\" width=\""
          << svg_num(box.w) << "\" height=\"" << svg_num(box.h) << "\"";
    } else {
        const detail::jpeg::UnitMap map = detail::jpeg::orientation_map(jpeg->info().orientation);
        o << "  <image x=\"0\" y=\"0\" width=\"1\" height=\"1\" transform=\"matrix("
          << svg_num(box.w * map.a) << " " << svg_num(box.h * map.b) << " "
          << svg_num(box.w * map.c) << " " << svg_num(box.h * map.d) << " "
          << svg_num(box.x + box.w * map.e) << " " << svg_num(box.y + box.h * map.f) << ")\"";
    }
    if (opacity < 1.0) o << " opacity=\"" << alpha_num(opacity) << "\"";
    // The default `xMidYMid meet` would letterbox the picture inside the
    // box; the scene has already decided where the picture goes.
    o << " preserveAspectRatio=\"none\" xlink:href=\"";
    if (jpeg != nullptr) {
        o << "data:image/jpeg;base64,"
          << cworks::encode_base64(upright ? std::string(jpeg->bytes())
                                           : detail::jpeg::upright_stream(*jpeg));
    } else {
        o << "data:image/png;base64,"
          << cworks::encode_base64(svg_pixel_encoder()(std::get<RasterImage>(image), cancellation));
    }
    o << "\"/>\n";
}

/// The dash and the `<animate>` that make a stroke of `length` draw itself
/// — see StrokeReveal. Writes the end of the element's start tag; the caller
/// closes the element. The dash is two units longer than the stroke and the
/// gap as long, so a hidden stroke sits wholly in the gap with a unit to
/// spare at its start, where a dash ending exactly on the first point would
/// otherwise leave the cap of a zero-length dash.
void append_reveal(std::ostringstream& o, const ShapeStyle& style, const StrokeReveal& reveal,
                   double length) {
    if (!style.dash.empty())
        throw Error(cworks::validation_failed(
            "a dashed stroke cannot also be revealed by its dash offset"));
    const double dash = length + 2.0;
    const double hidden = dash + 1.0;
    const double shown = dash - length;
    o << " stroke-dasharray=\"" << svg_num(dash) << "," << svg_num(dash) << "\">\n";
    const double seconds =
        double(reveal.seconds_numerator) / double(std::max<std::uint32_t>(reveal.seconds_denominator, 1));
    o << "    <animate attributeName=\"stroke-dashoffset\" values=\"" << svg_num(hidden) << ";"
      << svg_num(hidden) << ";" << svg_num(shown) << ";" << svg_num(shown)
      << "\" keyTimes=\"0;" << cworks::format_double_fixed(reveal.begin, 6) << ";"
      << cworks::format_double_fixed(reveal.end, 6) << ";1\" dur=\""
      << cworks::format_double_fixed(seconds, 6) << "s\" repeatCount=\""
      << (reveal.plays == 0 ? std::string("indefinite") : std::to_string(reveal.plays))
      << "\" fill=\"freeze\"/>\n";
}

double polyline_length(const std::vector<Point>& points, bool closed) {
    double length = 0.0;
    for (std::size_t i = 1; i < points.size(); ++i)
        length += ckplots::math::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
    if (closed && points.size() > 2)
        length += ckplots::math::hypot(points.front().x - points.back().x,
                                points.front().y - points.back().y);
    return length;
}

void render_item(std::ostringstream& o, const SceneItem& item, RenderContext& context,
                 const StrokeReveal* reveal = nullptr) {
    const cworks::CancelToken* cancellation = context.cancellation;
    if (const auto* line = std::get_if<LineItem>(&item)) {
        o << "  <line x1=\"" << svg_num(line->a.x) << "\" y1=\"" << svg_num(line->a.y)
          << "\" x2=\"" << svg_num(line->b.x) << "\" y2=\"" << svg_num(line->b.y) << "\"";
        ShapeStyle s = line->style;
        s.fill.reset(); // lines have no fill
        append_style(o, s);
        if (reveal != nullptr && s.stroke) {
            append_reveal(o, s, *reveal, polyline_length({line->a, line->b}, false));
            o << "  </line>\n";
        } else {
            o << "/>\n";
        }
    } else if (const auto* pl = std::get_if<PolylineItem>(&item)) {
        o << "  <polyline points=\"";
        for (std::size_t i = 0; i < pl->points.size(); ++i) {
            if (i) o << " ";
            o << svg_num(pl->points[i].x) << "," << svg_num(pl->points[i].y);
        }
        o << "\"";
        ShapeStyle s = pl->style;
        if (!s.fill) s.fill = colors::transparent;
        s.fill = colors::transparent;
        append_style(o, s);
        if (reveal != nullptr && s.stroke) {
            append_reveal(o, s, *reveal, polyline_length(pl->points, false));
            o << "  </polyline>\n";
        } else {
            o << "/>\n";
        }
    } else if (const auto* pg = std::get_if<PolygonItem>(&item)) {
        o << "  <polygon points=\"";
        for (std::size_t i = 0; i < pg->points.size(); ++i) {
            if (i) o << " ";
            o << svg_num(pg->points[i].x) << "," << svg_num(pg->points[i].y);
        }
        o << "\"";
        append_style(o, pg->style,
                     pg->gradient ? context.id_prefix + "gradient-" + std::to_string(context.next_gradient++)
                                  : std::string{});
        if (reveal != nullptr && pg->style.stroke) {
            append_reveal(o, pg->style, *reveal, polyline_length(pg->points, true));
            o << "  </polygon>\n";
        } else {
            o << "/>\n";
        }
    } else if (const auto* r = std::get_if<RectItem>(&item)) {
        o << "  <rect x=\"" << svg_num(r->rect.x) << "\" y=\"" << svg_num(r->rect.y)
          << "\" width=\"" << svg_num(r->rect.w) << "\" height=\"" << svg_num(r->rect.h) << "\"";
        append_style(o, r->style);
        o << "/>\n";
    } else if (const auto* c = std::get_if<CircleItem>(&item)) {
        o << "  <circle cx=\"" << svg_num(c->center.x) << "\" cy=\"" << svg_num(c->center.y)
          << "\" r=\"" << svg_num(c->radius) << "\"";
        append_style(o, c->style);
        o << "/>\n";
    } else if (const auto* path = std::get_if<PathItem>(&item)) {
        if (path->subpaths.empty()) return;
        // Absolute commands throughout: `M`/`L`/`C`/`Z`. Relative forms
        // would shave bytes off the file at the cost of making every
        // coordinate depend on the rounding of the one before it, which
        // is the opposite of what a byte-pinned golden wants.
        o << "  <path d=\"";
        bool first = true;
        for (const SubPath& sub : path->subpaths) {
            if (!first) o << " ";
            first = false;
            o << "M " << svg_num(sub.start.x) << " " << svg_num(sub.start.y);
            for (const PathSegment& seg : sub.segments) {
                if (seg.curve) {
                    o << " C " << svg_num(seg.c1.x) << " " << svg_num(seg.c1.y) << " "
                      << svg_num(seg.c2.x) << " " << svg_num(seg.c2.y) << " "
                      << svg_num(seg.to.x) << " " << svg_num(seg.to.y);
                } else {
                    o << " L " << svg_num(seg.to.x) << " " << svg_num(seg.to.y);
                }
            }
            if (sub.closed) o << " Z";
        }
        o << "\"";
        append_style(o, path->style);
        o << "/>\n";
    } else if (const auto* sec = std::get_if<SectorItem>(&item)) {
        // Same convention and the same deterministic trigonometry as
        // scene.cpp's on_circle: these coordinates go straight into the
        // path data of every pie and doughnut, so they must not depend on
        // whose libm is linked.
        const auto point = [&](double radius, double angle_deg) {
            double sine = 0.0;
            double cosine = 0.0;
            ckplots::math::sincos_deg(angle_deg, sine, cosine);
            return std::pair<double, double>{sec->center.x + radius * sine,
                                             sec->center.y - radius * cosine};
        };
        const double span = sec->end_angle - sec->start_angle;
        o << "  <path d=\"";
        if (std::abs(span) >= 360.0 - 1e-9) {
            // Full circle (or ring): two arcs per circle, even-odd hole.
            const auto emit_circle = [&](double r) {
                const auto top = point(r, 0.0);
                const auto bottom = point(r, 180.0);
                o << "M " << svg_num(top.first) << " " << svg_num(top.second) << " A "
                  << svg_num(r) << " " << svg_num(r) << " 0 1 1 "
                  << svg_num(bottom.first) << " " << svg_num(bottom.second) << " A "
                  << svg_num(r) << " " << svg_num(r) << " 0 1 1 "
                  << svg_num(top.first) << " " << svg_num(top.second) << " Z ";
            };
            emit_circle(sec->radius_outer);
            if (sec->radius_inner > 0.0) emit_circle(sec->radius_inner);
            o << "\" fill-rule=\"evenodd\"";
        } else {
            const int large = std::abs(span) > 180.0 ? 1 : 0;
            const int sweep = span >= 0.0 ? 1 : 0;
            const auto outer_start = point(sec->radius_outer, sec->start_angle);
            const auto outer_end = point(sec->radius_outer, sec->end_angle);
            if (sec->radius_inner > 0.0) {
                const auto inner_start = point(sec->radius_inner, sec->end_angle);
                const auto inner_end = point(sec->radius_inner, sec->start_angle);
                o << "M " << svg_num(outer_start.first) << " "
                  << svg_num(outer_start.second) << " A " << svg_num(sec->radius_outer)
                  << " " << svg_num(sec->radius_outer) << " 0 " << large << " " << sweep
                  << " " << svg_num(outer_end.first) << " " << svg_num(outer_end.second)
                  << " L " << svg_num(inner_start.first) << " "
                  << svg_num(inner_start.second) << " A " << svg_num(sec->radius_inner)
                  << " " << svg_num(sec->radius_inner) << " 0 " << large << " "
                  << (1 - sweep) << " " << svg_num(inner_end.first) << " "
                  << svg_num(inner_end.second) << " Z\"";
            } else {
                o << "M " << svg_num(sec->center.x) << " " << svg_num(sec->center.y)
                  << " L " << svg_num(outer_start.first) << " "
                  << svg_num(outer_start.second) << " A " << svg_num(sec->radius_outer)
                  << " " << svg_num(sec->radius_outer) << " 0 " << large << " " << sweep
                  << " " << svg_num(outer_end.first) << " " << svg_num(outer_end.second)
                  << " Z\"";
            }
        }
        append_style(o, sec->style);
        o << "/>\n";
    } else if (const auto* t = std::get_if<TextItem>(&item)) {
        // Vertical alignment is resolved via measured metrics so output
        // does not depend on renderer-specific baseline attributes.
        const TextMetrics m = default_text_measurer().measure(t->text, t->font);
        double y = t->pos.y;
        switch (t->valign) {
        case VAlign::Baseline: break;
        case VAlign::Top: y += m.ascent; break;
        case VAlign::Middle: y += m.ascent - m.height / 2.0; break;
        case VAlign::Bottom: y -= m.descent; break;
        }
        o << "  <text x=\"" << svg_num(t->pos.x) << "\" y=\"" << svg_num(y) << "\"";
        append_font(o, *t, context.fonts);
        o << " fill=\"" << t->color.hex() << "\"";
        if (t->color.a < 1.0) o << " fill-opacity=\"" << alpha_num(t->color.a) << "\"";
        if (t->halign == HAlign::Center) o << " text-anchor=\"middle\"";
        else if (t->halign == HAlign::Right) o << " text-anchor=\"end\"";
        if (t->rotation != 0.0) {
            o << " transform=\"rotate(" << svg_num(t->rotation) << " " << svg_num(t->pos.x)
              << " " << svg_num(t->pos.y) << ")\"";
        }
        // The text's spaces are part of where its glyphs stand — a run that
        // begins after a change of style begins with the space before it —
        // and a viewer collapses a leading, trailing or repeated one unless
        // told to keep it.
        if (keeps_spaces(t->text)) o << " xml:space=\"preserve\"";
        o << ">" << escape_xml(t->text) << "</text>\n";
    } else if (const auto* img = std::get_if<ImageItem>(&item)) {
        // A negative extent is normalised rather than mirrored: SVG's
        // `width`/`height` are defined to be non-negative, and expressing a
        // mirror would mean synthesising a transform around the element —
        // which is what a group is for, and where a mirror belongs.
        RectF box = img->dest;
        if (box.w < 0.0) {
            box.x += box.w;
            box.w = -box.w;
        }
        if (box.h < 0.0) {
            box.y += box.h;
            box.h = -box.h;
        }
        ShapeStyle frame = img->style;
        if (frame.fill) {
            ShapeStyle under = frame;
            under.stroke.reset();
            render_item(o, RectItem{box, under}, context);
        }
        if (box.w > 0.0 && box.h > 0.0 && detail::image_is_drawable(img->image))
            render_picture(o, img->image, box, img->opacity, cancellation);
        if (frame.stroke) {
            ShapeStyle over = frame;
            over.fill.reset();
            render_item(o, RectItem{box, over}, context);
        }
    }
}

} // namespace

namespace {

bool group_has_image(const Group& group) {
    if (group.svg) return true;
    for (const Node& child : group.children) {
        if (child.is_group()) {
            if (group_has_image(child.group())) return true;
        } else if (std::holds_alternative<ImageItem>(child.item())) {
            return true;
        }
    }
    return false;
}

/// Both an anchor and an embedded picture reference `xlink:href`, and the
/// namespace declaration is emitted only when one of them is present — so a
/// scene that has neither stays byte-identical to the historical output.
bool scene_needs_image_xlink(const Scene& scene) { return group_has_image(scene.root); }

/// Every clip and every gradient in the tree, in the order the walk will meet
/// them — which is how their generated ids are assigned, so this pre-pass and
/// render_group() must agree: a group's own clip is numbered before its
/// children's.
///
/// The pass exists because `<clipPath>` and `<linearGradient>` elements live
/// in `<defs>`, which SVG puts before the geometry that references them.
struct Definitions {
    std::vector<const RectF*> clips;
    std::vector<const LinearGradient*> gradients;
};

void collect_definitions(const Group& group, Definitions& out) {
    if (group.clip) out.clips.push_back(&*group.clip);
    if (group.svg) return; // its children are not written
    for (const Node& child : group.children) {
        if (child.is_group()) {
            collect_definitions(child.group(), out);
        } else if (const auto* polygon = std::get_if<PolygonItem>(&child.item());
                   polygon != nullptr && polygon->gradient) {
            out.gradients.push_back(&*polygon->gradient);
        }
    }
}

/// Emit a transparent rectangle that takes the pointer: one with `fill="none"`
/// and `pointer-events="all"` does so across its whole interior without
/// altering the drawing. A tooltip becomes a nested `<title>`.
void render_hit_box(std::ostringstream& o, const RectF& box, const std::string& title) {
    o << "<rect x=\"" << svg_num(box.x) << "\" y=\"" << svg_num(box.y) << "\" width=\""
      << svg_num(box.w) << "\" height=\"" << svg_num(box.h)
      << "\" fill=\"none\" pointer-events=\"all\"";
    if (title.empty()) o << "/>";
    else o << "><title>" << escape_xml(title) << "</title></rect>";
}

/// Emit one `<a>` around the box of a link.
void render_link(std::ostringstream& o, const RectF& box, const std::string& href,
                 const std::string& title, const std::string& target) {
    o << "  <a xlink:href=\"" << escape_xml(href) << "\"";
    if (!target.empty()) o << " target=\"" << escape_xml(target) << "\"";
    o << ">";
    render_hit_box(o, box, title);
    o << "</a>\n";
}

/// Paint one group and everything under it.
///
/// A group that neither transforms nor clips nor is composited as a unit
/// emits **no element of its own** — not an empty `<g>`, not
/// `transform="matrix(1 0 0 1 0 0)"`. That is a correctness contract rather
/// than a size optimisation: grouping is how a producer organises its own
/// code, and a document must not gain markup because of it. Leaf items are
/// written at a fixed indent regardless of depth, so nesting never moves a
/// geometry byte either.
///
/// A unit (composited_as_unit) states its isolation explicitly, as
/// `isolation:isolate`, even where `opacity` or `mix-blend-mode` would
/// already imply it: the rule is the scene's, not the viewer's, and a
/// clipped group that isolates only by that rule has nothing else to say it.
void render_group(std::ostringstream& o, const Group& group, const Transform& parent_ctm,
                  RenderContext& context) {
    const Transform ctm = group.transform.then(parent_ctm);
    const bool moved = !group.transform.is_identity();
    const bool clipped = group.clip.has_value();
    const int opacity = group_opacity_per_mille(group);
    const bool unit = composited_as_unit(group);
    if (moved || clipped || unit) {
        o << "  <g";
        if (moved) {
            o << " transform=\"matrix(" << detail::matrix_num(group.transform.a) << " "
              << detail::matrix_num(group.transform.b) << " "
              << detail::matrix_num(group.transform.c) << " "
              << detail::matrix_num(group.transform.d) << " " << svg_num(group.transform.e)
              << " " << svg_num(group.transform.f) << ")\"";
        }
        // SVG resolves `clip-path` in the user space the element's own
        // `transform` establishes, which is exactly the local space
        // Group::clip is defined in — so the rectangle goes into `<defs>`
        // verbatim, with no mapping.
        if (clipped)
            o << " clip-path=\"url(#" << context.id_prefix << "clip-" << context.next_clip++
              << ")\"";
        if (opacity < 1000) o << " opacity=\"" << alpha_num(opacity / 1000.0) << "\"";
        if (unit) {
            o << " style=\"";
            if (group.blend != BlendMode::Normal)
                o << "mix-blend-mode:" << detail::css_blend_keyword(group.blend) << ";";
            o << "isolation:isolate\"";
        }
        o << ">\n";
    }
    if (group.svg) {
        // The SVG document itself, stretched to its rectangle as a
        // picture: its own children are the stand-in other formats draw.
        RectF box = group.svg->dest;
        if (box.w < 0.0) {
            box.x += box.w;
            box.w = -box.w;
        }
        if (box.h < 0.0) {
            box.y += box.h;
            box.h = -box.h;
        }
        if (box.w > 0.0 && box.h > 0.0)
            o << "  <image x=\"" << svg_num(box.x) << "\" y=\"" << svg_num(box.y)
              << "\" width=\"" << svg_num(box.w) << "\" height=\"" << svg_num(box.h)
              << "\" preserveAspectRatio=\"none\" xlink:href=\"data:image/svg+xml;base64,"
              << cworks::encode_base64(group.svg->document) << "\"/>\n";
    } else {
        for (const Node& child : group.children) {
            detail::check_cancelled(context.cancellation);
            if (child.is_group()) render_group(o, child.group(), ctm, context);
            else render_item(o, child.item(), context, group.reveal ? &*group.reveal : nullptr);
        }
    }
    if (moved || clipped || unit) o << "  </g>\n";
}

} // namespace

namespace {

struct SvgHooks {
    std::shared_mutex mutex;
    SvgFontEmbedder fonts;
    SvgPixelEncoder pixels;
};

SvgHooks& svg_hooks() {
    static SvgHooks hooks;
    return hooks;
}

} // namespace

void set_svg_font_embedder(SvgFontEmbedder embedder) {
    std::unique_lock lock(svg_hooks().mutex);
    svg_hooks().fonts = std::move(embedder);
}

void set_svg_pixel_encoder(SvgPixelEncoder encoder) {
    std::unique_lock lock(svg_hooks().mutex);
    svg_hooks().pixels = std::move(encoder);
}

SvgFontEmbedder svg_font_embedder() {
    std::shared_lock lock(svg_hooks().mutex);
    if (svg_hooks().fonts) return svg_hooks().fonts;
    return [](const Group&, const std::string&) -> std::unique_ptr<SvgFontEmbedding> {
        throw Error(cworks::unsupported(
            "embedding fonts in SVG needs a font embedder (cplot::set_svg_font_embedder)"));
    };
}

SvgPixelEncoder svg_pixel_encoder() {
    std::shared_lock lock(svg_hooks().mutex);
    if (svg_hooks().pixels) return svg_hooks().pixels;
    return [](const RasterImage&, const cworks::CancelToken*) -> std::string {
        throw Error(cworks::unsupported(
            "a pixel picture in SVG needs a PNG encoder (cplot::set_svg_pixel_encoder)"));
    };
}

bool is_script_link(std::string_view href) {
    // A browser drops leading white space and control characters, and every
    // tab and line end anywhere, before it reads the scheme.
    std::string scheme;
    bool leading = true;
    for (const char c : href) {
        const auto byte = static_cast<unsigned char>(c);
        if (leading && byte <= 0x20) continue;
        leading = false;
        if (c == '\t' || c == '\n' || c == '\r') continue;
        if (c == ':') return scheme == "javascript" || scheme == "vbscript" || scheme == "data";
        scheme.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
        if (scheme.size() > 10) return false; // longer than any of the three
    }
    return false;
}

namespace {

/// FNV-1a over the document's content, given in pieces: the part of an element
/// id that makes it differ from picture to picture and the same from run to run.
std::string checksum(std::initializer_list<std::string_view> content) {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const std::string_view text : content)
        for (const char c : text) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 0x100000001B3ULL;
        }
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    for (int shift = 60; shift >= 16; shift -= 4) out.push_back(kDigits[(hash >> shift) & 0xF]);
    return out;
}

} // namespace

std::string SvgRenderer::render(const Scene& scene) const {
    detail::validate_compositing(scene.root);
    std::vector<PlacedLink> links = collect_links(scene);
    if (!options_.allow_script_links)
        std::erase_if(links, [](const PlacedLink& link) { return is_script_link(link.href); });

    // The content first: the ids in the document's head are made from it.
    std::ostringstream o;
    o.imbue(std::locale::classic()); // not the program's: it may group 1500 as 1.500
    if (!scene.meta_generator.empty() || !scene.meta_extra.empty()) {
        o << "  <metadata>";
        if (!scene.meta_generator.empty()) o << escape_xml(scene.meta_generator);
        for (const auto& [key, value] : scene.meta_extra) {
            if (!scene.meta_generator.empty() || &key != &scene.meta_extra.front().first)
                o << "\n";
            o << escape_xml(key) << ": " << escape_xml(value);
        }
        o << "</metadata>\n";
    }

    Definitions definitions;
    collect_definitions(scene.root, definitions);

    const auto clip_path = [&](const std::string& id, const RectF& r) {
        o << "    <clipPath id=\"" << id << "\"><rect x=\"" << svg_num(r.x) << "\" y=\""
          << svg_num(r.y) << "\" width=\"" << svg_num(r.w) << "\" height=\"" << svg_num(r.h)
          << "\"/></clipPath>\n";
    };
    const auto linear_gradient = [&](const std::string& id, const LinearGradient& g) {
        o << "    <linearGradient id=\"" << id << "\" gradientUnits=\"userSpaceOnUse\" x1=\""
          << svg_num(g.from.x) << "\" y1=\"" << svg_num(g.from.y) << "\" x2=\"" << svg_num(g.to.x)
          << "\" y2=\"" << svg_num(g.to.y) << "\">";
        for (const auto& [offset, color] : {std::pair{"0", g.start}, std::pair{"1", g.end}}) {
            o << "<stop offset=\"" << offset << "\" stop-color=\"" << color.hex() << "\"";
            if (color.a < 1.0) o << " stop-opacity=\"" << alpha_num(color.a) << "\"";
            o << "/>";
        }
        o << "</linearGradient>\n";
    };
    std::unique_ptr<SvgFontEmbedding> fonts;
    if (options_.embed_fonts) {
        fonts = svg_font_embedder()(scene.root, options_.id_prefix);
        if (fonts && fonts->empty()) fonts.reset();
    }
    if (!definitions.clips.empty() || !definitions.gradients.empty() || fonts) {
        o << "  <defs>\n";
        if (fonts) fonts->write_style(o);
        for (std::size_t i = 0; i < definitions.clips.size(); ++i)
            clip_path(options_.id_prefix + "clip-" + std::to_string(i), *definitions.clips[i]);
        for (std::size_t i = 0; i < definitions.gradients.size(); ++i)
            linear_gradient(options_.id_prefix + "gradient-" + std::to_string(i), *definitions.gradients[i]);
        o << "  </defs>\n";
    }

    if (scene.background.a > 0.0) {
        o << "  <rect width=\"" << svg_num(scene.width) << "\" height=\""
          << svg_num(scene.height) << "\" fill=\"" << scene.background.hex() << "\"";
        if (scene.background.a < 1.0)
            o << " fill-opacity=\"" << alpha_num(scene.background.a) << "\"";
        o << "/>\n";
    }

    RenderContext context{options_.cancellation, options_.id_prefix, 0, 0, fonts.get()};
    render_group(o, scene.root, Transform{}, context);

    // Tooltips lie below the anchors, so that none takes a click from a link.
    for (const TooltipRegion& tooltip : collect_tooltips(scene)) {
        o << "  ";
        render_hit_box(o, tooltip.bbox, tooltip.text);
        o << "\n";
    }

    // Anchors are painted last, above all geometry, and in collect_links()
    // order — least specific first. A viewer hands an overlapped click to
    // the topmost anchor, which is the one painted last, so painting the
    // list forward is what makes the most specific anchor win here.
    if (!links.empty()) {
        o << "  <g class=\"cplot-links\">\n";
        for (const PlacedLink& link : links)
            render_link(o, link.box, link.href, link.title, link.target);
        o << "  </g>\n";
    }

    // A picture can have megabytes, so its text is moved on and not copied.
    std::string body = std::move(o).str();
    const std::string title = escape_xml(scene.meta_title);
    const std::string description = escape_xml(scene.meta_description);
    const std::string w_attr =
        scene.svg_width_attr.empty() ? svg_num(scene.width) : scene.svg_width_attr;
    const std::string h_attr =
        scene.svg_height_attr.empty() ? svg_num(scene.height) : scene.svg_height_attr;

    std::ostringstream head;
    head << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    head << "<svg xmlns=\"http://www.w3.org/2000/svg\"";
    // xlink is emitted only when something references it.
    if (!links.empty() || scene_needs_image_xlink(scene))
        head << " xmlns:xlink=\"http://www.w3.org/1999/xlink\"";
    // A blend mode composites with what lies below it up to the nearest
    // isolated group. Isolating the root keeps that inside the picture: an
    // SVG inlined into a page must not screen against the page.
    if (uses_blending(scene.root)) head << " style=\"isolation:isolate\"";
    head << " width=\"" << w_attr << "\" height=\"" << h_attr << "\" viewBox=\"0 0 "
         << svg_num(scene.width) << " " << svg_num(scene.height) << "\"";
    // To a screen reader a drawing is one image with a name, not a pile of
    // loose words. The name and the description are elements of the document,
    // referred to by id, because browsers do not agree on reading them
    // otherwise. A scene without any name says nothing of the kind: an image
    // that announces itself and has no name is worse than none.
    const std::string label = scene.meta_title.empty() ? escape_xml(scene.meta_label) : std::string();
    std::string id;
    if (!title.empty() || !description.empty())
        id = options_.id_prefix.empty()
                 ? "ck-" + checksum({w_attr, "|", h_attr, "|", title, "|", description, "|", body})
                 : options_.id_prefix;
    if (!options_.id_prefix.empty() && !id.empty() && id.back() == '-') id.pop_back();
    if (!title.empty() || !label.empty()) {
        // An image's links are not reachable inside it, so a picture with
        // links is a document made of graphics instead.
        head << (links.empty() ? " role=\"img\"" : " role=\"graphics-document document\"");
        if (!scene.meta_role_description.empty())
            head << " aria-roledescription=\"" << escape_xml(scene.meta_role_description) << "\"";
        if (!title.empty()) head << " aria-labelledby=\"" << id << "-title\"";
        else head << " aria-label=\"" << label << "\"";
        if (!description.empty()) head << " aria-describedby=\"" << id << "-desc\"";
    }
    head << ">\n";
    if (!title.empty()) head << "  <title id=\"" << id << "-title\">" << title << "</title>\n";
    if (!description.empty()) head << "  <desc id=\"" << id << "-desc\">" << description << "</desc>\n";
    body.insert(0, head.str());
    body += "</svg>\n";
    return body;
}

} // namespace cplot
