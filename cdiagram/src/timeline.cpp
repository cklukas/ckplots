// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Timeline (`timeline`): periods in a row along a line, each with its events
// under it in the order they are written, the first on top. `timeline TD`
// turns it: the line runs down and the events stand beside their period.
// Pure geometry, deterministic.

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "timeline";
constexpr double kWrapWidth = 150.0; ///< of a period's name and of its events
constexpr double kMargin = 24.0;
constexpr double kCardPad = 8.0;
constexpr double kCardGap = 8.0;
constexpr double kDotRadius = 5.0;

struct Text {
    std::string source;
    std::size_t line = 0;
};

struct Period {
    Text name;
    std::vector<Text> events;
    int section = -1;  ///< index into the section list (-1 = ungrouped)
};

struct Timeline {
    std::vector<Period> periods;
    std::vector<Text> sections;
    LinkTable links;  ///< event text -> hyperlink (click …)
    bool downward = false;
};

/// The parts of a line between its colons. A colon separates when white space
/// or the end of the line follows it, so that `10:30` and an address stay whole.
std::vector<std::string> split_events(const std::string& line) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= line.size(); ++i) {
        const bool separates =
            i == line.size() ||
            (line[i] == ':' && (i + 1 == line.size() || line[i + 1] == ' ' || line[i + 1] == '\t'));
        if (!separates) continue;
        out.push_back(cworks::trim(line.substr(start, i - start)));
        start = i + 1;
    }
    return out;
}

Timeline parse_timeline(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {"title", "section", "click"};
    Timeline out;
    const SourceLine& header = significant_lines(source).front();
    const std::string direction = cworks::trim(header.text.substr(std::string_view(kType).size()));
    if (direction == "TD" || direction == "TB")
        out.downward = true;
    else if (!direction.empty() && direction != "LR")
        diagnose_unsupported(options, kType, header.number, direction, "expects LR or TD");

    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        if (read_click_statement(line, options, kType, out.links)) return true;
        if (starts_word(line.text, "section")) {
            out.sections.push_back({cworks::trim(line.text.substr(7)), line.number});
            return true;
        }
        // Styling statements belong to other types; a period would be made of
        // their properties.
        if (starts_word(line.text, "classDef") || starts_word(line.text, "style")) return false;
        const std::vector<std::string> parts = split_events(line.text);
        // `: event` goes on with the period above it.
        if (parts.front().empty() && out.periods.empty()) return false;
        if (!parts.front().empty()) {
            Period period;
            period.name = {parts.front(), line.number};
            period.section = static_cast<int>(out.sections.size()) - 1;
            out.periods.push_back(std::move(period));
        }
        for (std::size_t i = 1; i < parts.size(); ++i)
            if (!parts[i].empty()) out.periods.back().events.push_back({parts[i], line.number});
        return true;
    });
    if (out.periods.empty()) throw Error(cworks::validation_failed("timeline: no periods"));
    return out;
}

/// The timeline measured: what both directions draw.
class Layout {
public:
    Layout(const Timeline& timeline, bool multicolor, const RenderOptions& options)
        : timeline_(timeline), multicolor_(multicolor), options_(options),
          style_(style_for(options)), font_(options.theme.base_font()) {
        const Font bold = font_.with_weight(cplot::FontWeight::Bold);
        for (const Period& period : timeline_.periods) {
            names_.push_back(label(period.name, bold, kWrapWidth));
            events_.emplace_back();
            for (const Text& event : period.events)
                events_.back().push_back(label(event, font_, kWrapWidth));
        }
        canvas_.background = style_.page;
    }

    cplot::Scene build() {
        if (timeline_.downward)
            downward();
        else
            rightward();
        return canvas_.bake();
    }

private:
    Label label(const Text& text, const Font& font, double width) const {
        return make_label(text.source, {&options_, kType, text.line},
                          {font, width, LongWords::Keep, 0.0}, kFreeText);
    }

    /// Periods of a section wear its colour; without sections each has one of
    /// its own.
    Color color_of(std::size_t period) const {
        if (!multicolor_) return style_.series(0);
        const int section = timeline_.periods[period].section;
        return style_.series(section >= 0 ? static_cast<std::size_t>(section) : period);
    }

    static double card_height(const Label& event) { return event.height() + 2.0 * kCardPad; }

    void draw_card(const RectF& box, std::size_t period, std::size_t event) {
        const Color color = color_of(period);
        ShapeStyle card;
        card.fill = color.with_alpha(0.16);
        card.stroke = color;
        card.stroke_width = 1.0;
        canvas_.rounded_rect(box, 6.0, card);
        const Label& text = events_[period][event];
        text.draw(canvas_, {box.x + box.w / 2.0, box.y + box.h / 2.0}, style_.text);
        // Events are counted across all periods, in the order of the source.
        const Text& source = timeline_.periods[period].events[event];
        if (options_.regions != nullptr)
            options_.regions->push_back({"#" + std::to_string(ordinal_), 0 /* HitRole::Node */, box,
                                         {}, {}, {}, source.line});
        ++ordinal_;
        if (const LinkDirective* link = find_link(timeline_.links, {source.source, text.text()}))
            canvas_.add_link(box, link->href, link->title, link->target);
    }

    void draw_dot(Point center, std::size_t period) {
        ShapeStyle dot;
        dot.fill = color_of(period);
        canvas_.circle(center, kDotRadius, dot);
    }

    void draw_axis(Point from, Point to) {
        ShapeStyle axis;
        axis.stroke = style_.edge;
        axis.stroke_width = 2.0;
        canvas_.line(from, to, axis);
    }

    void draw_section(const RectF& box, std::size_t section, const Label& name) {
        const Color color = style_.series(multicolor_ ? section : 0);
        ShapeStyle band;
        band.fill = color.with_alpha(0.16);
        band.stroke = color;
        band.stroke_width = 1.0;
        canvas_.rounded_rect(box, 4.0, band);
        name.draw(canvas_, {box.x + box.w / 2.0, box.y + box.h / 2.0}, style_.text);
    }

    /// The periods of each section that has any, first and last: they always
    /// follow each other.
    struct Span {
        std::size_t section, first, last;
    };
    std::vector<Span> spans() const {
        std::vector<Span> out;
        for (std::size_t i = 0; i < timeline_.periods.size(); ++i) {
            const int section = timeline_.periods[i].section;
            if (section < 0) continue;
            if (!out.empty() && out.back().section == static_cast<std::size_t>(section))
                out.back().last = i;
            else
                out.push_back({static_cast<std::size_t>(section), i, i});
        }
        for (std::size_t s = 0; s < timeline_.sections.size(); ++s)
            if (std::none_of(out.begin(), out.end(), [&](const Span& x) { return x.section == s; }))
                diagnose(options_, cworks::Diagnostic::Severity::Warning,
                         at_line(kType, timeline_.sections[s].line,
                                 "the section '" + excerpt(timeline_.sections[s].source) +
                                     "' has no periods and is not drawn"));
        return out;
    }

    void rightward() {
        constexpr double kColumnGap = 24.0;
        const std::size_t count = names_.size();
        std::vector<double> width(count);
        double names_h = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            width[i] = names_[i].width();
            for (const Label& event : events_[i])
                width[i] = std::max(width[i], event.width() + 2.0 * kCardPad);
            names_h = std::max(names_h, names_[i].height());
        }
        // A section is at least as wide as the longest word of its name.
        const std::vector<Span> sections = spans();
        std::vector<Label> titles;
        double band_h = 0.0;
        for (const Span& span : sections) {
            double inside = kColumnGap * static_cast<double>(span.last - span.first);
            for (std::size_t i = span.first; i <= span.last; ++i) inside += width[i];
            titles.push_back(label(timeline_.sections[span.section], font_,
                                   std::max(inside - 12.0, kWrapWidth)));
            const double missing = titles.back().width() + 12.0 - inside;
            const double each = missing / static_cast<double>(span.last - span.first + 1);
            for (std::size_t i = span.first; missing > 0.0 && i <= span.last; ++i) width[i] += each;
            band_h = std::max(band_h, titles.back().height() + 6.0);
        }

        std::vector<double> left(count);
        double x = kMargin;
        for (std::size_t i = 0; i < count; ++i) {
            left[i] = x;
            x += width[i] + kColumnGap;
        }
        canvas_.width = x - kColumnGap + kMargin;
        double y = kMargin;
        for (std::size_t s = 0; s < sections.size(); ++s) {
            const double from = left[sections[s].first];
            const double to = left[sections[s].last] + width[sections[s].last];
            draw_section({from, y, to - from, band_h}, sections[s].section, titles[s]);
        }
        if (!sections.empty()) y += band_h + 10.0;
        const double axis_y = y + names_h + 12.0;
        draw_axis({kMargin, axis_y}, {canvas_.width - kMargin, axis_y});
        double bottom = axis_y + kDotRadius;
        for (std::size_t i = 0; i < count; ++i) {
            const double middle = left[i] + width[i] / 2.0;
            names_[i].draw(canvas_, {middle, y + names_h}, style_.text, HAlign::Center,
                           VAlign::Bottom);
            draw_dot({middle, axis_y}, i);
            double top = axis_y + 16.0;
            for (std::size_t e = 0; e < events_[i].size(); ++e) {
                const double h = card_height(events_[i][e]);
                draw_card({left[i], top, width[i], h}, i, e);
                top += h + kCardGap;
                bottom = std::max(bottom, top - kCardGap);
            }
        }
        canvas_.height = bottom + kMargin;
    }

    void downward() {
        constexpr double kRowGap = 18.0;
        const std::size_t count = names_.size();
        double names_w = 0.0, events_w = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            names_w = std::max(names_w, names_[i].width());
            for (const Label& event : events_[i])
                events_w = std::max(events_w, event.width() + 2.0 * kCardPad);
        }
        const std::vector<Span> sections = spans();
        std::vector<Label> titles;
        for (const Span& span : sections) {
            titles.push_back(label(timeline_.sections[span.section], font_, 2.0 * kWrapWidth));
            events_w = std::max(events_w, titles.back().width() + 12.0 - names_w - 40.0);
        }
        const double axis_x = kMargin + names_w + 20.0;
        canvas_.width = axis_x + 20.0 + events_w + kMargin;

        double y = kMargin;
        struct Stretch {
            double top, bottom;
        };
        std::vector<Stretch> line; // the axis, interrupted by the sections
        std::vector<Point> dots(count);
        std::vector<double> tops(count);
        std::size_t next = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (next < sections.size() && sections[next].first == i) {
                const double h = titles[next].height() + 6.0;
                draw_section({kMargin, y, canvas_.width - 2.0 * kMargin, h}, sections[next].section,
                             titles[next]);
                y += h + 10.0;
                ++next;
                line.push_back({y, y});
            } else if (line.empty()) {
                line.push_back({y, y});
            }
            double events_h = 0.0;
            for (const Label& event : events_[i]) events_h += card_height(event) + kCardGap;
            const double h = std::max(names_[i].height(), events_h - kCardGap);
            const double first = events_[i].empty() ? names_[i].height() : card_height(events_[i][0]);
            // The name stands beside its first event.
            const double middle = y + std::max(first, names_[i].height()) / 2.0;
            dots[i] = {axis_x, middle};
            tops[i] = events_[i].empty() ? y : middle - first / 2.0;
            y = std::max(y + h, tops[i] + events_h - kCardGap);
            line.back().bottom = y;
            y += kRowGap;
        }
        for (const Stretch& stretch : line) draw_axis({axis_x, stretch.top}, {axis_x, stretch.bottom});
        for (std::size_t i = 0; i < count; ++i) {
            names_[i].draw(canvas_, {axis_x - 20.0, dots[i].y}, style_.text, HAlign::Right,
                           VAlign::Middle);
            draw_dot(dots[i], i);
            double top = tops[i];
            for (std::size_t e = 0; e < events_[i].size(); ++e) {
                const double h = card_height(events_[i][e]);
                draw_card({axis_x + 20.0, top, events_w, h}, i, e);
                top += h + kCardGap;
            }
        }
        canvas_.height = y - kRowGap + kMargin;
    }

    const Timeline& timeline_;
    const bool multicolor_;
    const RenderOptions& options_;
    const DiagramStyle style_;
    const Font font_;
    std::vector<Label> names_;                ///< of the periods
    std::vector<std::vector<Label>> events_;  ///< by period
    std::size_t ordinal_ = 0;
    Canvas canvas_;
};

} // namespace

cplot::Scene build_timeline(const Document& source, const RenderOptions& options) {
    const FrontMatter matter(source, options, kType);
    const bool multicolor = !matter.boolean("disableMulticolor").value_or(false);
    const Timeline timeline = parse_timeline(source, options);
    return Layout(timeline, multicolor, options).build();
}

} // namespace cdiagram::detail
