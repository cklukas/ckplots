// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// User journey (`journey`): tasks in sequence, each scored from 1 to 5 and
// tagged with the people who take part, grouped into sections. Pure geometry.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "label.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "journey";
constexpr double kWrapWidth = 150.0; ///< of a task's name and of its people

struct Task {
    std::string name;
    std::string actors;
    int score = 3;
    int section = -1; ///< index into the sections (-1 = none)
    std::size_t line = 0;
};

struct Section {
    std::string name;
    std::size_t line = 0;
};

struct Journey {
    std::vector<Task> tasks;
    std::vector<Section> sections;
    LinkTable links;  ///< task name -> hyperlink (click …)
};

Journey parse_journey(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {"title", "section", "click"};
    Journey out;
    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        const std::string& text = line.text;
        if (starts_word(text, "section")) {
            out.sections.push_back({cworks::trim(text.substr(7)), line.number});
            return true;
        }
        if (read_click_statement(line, options, kType, out.links)) return true;
        // `Name: score[: person, person …]`. A line without a whole number as
        // its score is a typo, not a task with a score made up for it.
        const std::size_t first = text.find(':');
        if (first == std::string::npos || first == 0) return false;
        const std::size_t second = text.find(':', first + 1);
        const std::string number = cworks::trim(text.substr(
            first + 1, second == std::string::npos ? std::string::npos : second - first - 1));
        std::int64_t score = 0;
        if (!cworks::parse_int(number, score)) return false;
        if (score < 1 || score > 5)
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(kType, line.number,
                             "a score is from 1 to 5, not " + number + " (drawn as " +
                                 (score < 1 ? "1)" : "5)")));
        Task task;
        task.name = cworks::trim(text.substr(0, first));
        task.score = static_cast<int>(std::clamp<std::int64_t>(score, 1, 5));
        if (second != std::string::npos) task.actors = cworks::trim(text.substr(second + 1));
        task.section = static_cast<int>(out.sections.size()) - 1;
        task.line = line.number;
        out.tasks.push_back(std::move(task));
        return true;
    });
    if (out.tasks.empty()) throw Error(cworks::validation_failed("journey: no tasks"));
    return out;
}

} // namespace

cplot::Scene build_journey(const Document& source, const RenderOptions& options) {
    const cplot::Theme& theme = options.theme;
    const DiagramStyle sty = style_for(options);
    const Journey journey = parse_journey(source, options);
    const std::vector<Task>& tasks = journey.tasks;

    const Font font = theme.base_font();
    const Font section_font = font.with_weight(cplot::FontWeight::Bold);
    const Font small = font.with_size(font.size - 1.0);
    const double margin = 24.0;
    const double gap = 12.0;
    const double side = 12.0; // beside the text of a column
    const auto label = [&](const std::string& text, std::size_t line, const Font& face,
                           double width) {
        return make_label(text, {&options, kType, line}, {face, width, LongWords::Keep, 0.0},
                          kFreeText);
    };

    // One column per task: its name, and the people under it.
    std::vector<Label> names, actors;
    std::vector<double> width(tasks.size());
    double names_h = 0.0, actors_h = 0.0;
    for (std::size_t i = 0; i < tasks.size(); ++i) {
        names.push_back(label(tasks[i].name, tasks[i].line, font, kWrapWidth));
        actors.push_back(label(tasks[i].actors, tasks[i].line, small, kWrapWidth));
        width[i] = std::max(std::max(names[i].width(), actors[i].width()) + 2.0 * side, 90.0);
        names_h = std::max(names_h, names[i].height());
        actors_h = std::max(actors_h, actors[i].height());
    }

    // A section spans the columns of its tasks, and widens them where its
    // name is longer.
    struct Span {
        std::size_t first, last;
        Label name;
    };
    std::vector<Span> spans;
    double band_h = 0.0;
    std::vector<bool> used(journey.sections.size(), false);
    for (std::size_t i = 0; i < tasks.size();) {
        std::size_t end = i + 1;
        while (end < tasks.size() && tasks[end].section == tasks[i].section) ++end;
        if (tasks[i].section >= 0) {
            const std::size_t index = static_cast<std::size_t>(tasks[i].section);
            used[index] = true;
            double inside = gap * static_cast<double>(end - 1 - i);
            for (std::size_t t = i; t < end; ++t) inside += width[t];
            Span span{i, end - 1,
                      label(journey.sections[index].name, journey.sections[index].line,
                            section_font, std::max(inside - 2.0 * side, kWrapWidth))};
            const double missing = span.name.width() + 2.0 * side - inside;
            if (missing > 0.0)
                for (std::size_t t = i; t < end; ++t)
                    width[t] += missing / static_cast<double>(end - i);
            band_h = std::max(band_h, span.name.height() + 6.0);
            spans.push_back(std::move(span));
        }
        i = end;
    }
    for (std::size_t s = 0; s < used.size(); ++s)
        if (!used[s])
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(kType, journey.sections[s].line,
                             "the section '" + excerpt(journey.sections[s].name) +
                                 "' has no tasks and is not drawn"));

    std::vector<double> x(tasks.size());
    double right = margin;
    for (std::size_t i = 0; i < tasks.size(); ++i) {
        x[i] = right;
        right += width[i] + gap;
    }

    const double card_y = margin + (spans.empty() ? 0.0 : band_h + 10.0);
    const double dot_y = card_y + 14.0;
    const double names_y = card_y + 34.0;
    const double actors_y = names_y + names_h + 2.0;
    const double card_h = actors_y + actors_h + 4.0 - card_y;
    Canvas canvas;
    canvas.background = sty.page;
    canvas.width = right - gap + margin;
    canvas.height = card_y + card_h + margin;

    for (const Span& span : spans) {
        const double from = x[span.first];
        const double to = x[span.last] + width[span.last];
        ShapeStyle band;
        band.fill =
            sty.series(static_cast<std::size_t>(tasks[span.first].section)).with_alpha(0.15);
        canvas.rect(RectF{from, margin, to - from, band_h}, band);
        span.name.draw(canvas, {(from + to) / 2.0, margin + band_h / 2.0}, sty.text);
    }

    // The line from score to score.
    constexpr double kDot = 11.0;
    ShapeStyle track;
    track.stroke = sty.grid;
    track.stroke_width = 2.0;
    for (std::size_t i = 1; i < tasks.size(); ++i)
        canvas.line({x[i - 1] + width[i - 1] / 2.0 + kDot, dot_y},
                    {x[i] + width[i] / 2.0 - kDot, dot_y}, track);

    for (std::size_t i = 0; i < tasks.size(); ++i) {
        const Task& task = tasks[i];
        const double middle = x[i] + width[i] / 2.0;
        ShapeStyle dot;
        dot.fill = sty.score_scale[static_cast<std::size_t>(task.score - 1)];
        canvas.circle({middle, dot_y}, kDot, dot);
        canvas.text({middle, dot_y}, cworks::format_int(task.score),
                    small.with_weight(cplot::FontWeight::Bold), text_on(*dot.fill, sty),
                    HAlign::Center, VAlign::Middle);
        names[i].draw(canvas, {middle, names_y}, sty.text, HAlign::Center, VAlign::Top);
        actors[i].draw(canvas, {middle, actors_y}, sty.muted, HAlign::Center, VAlign::Top);
        // The whole column is the task's hit area: the dot, its name and its
        // people are one thing to a reader, and aiming at any of them means
        // the task.
        const RectF column{x[i], card_y, width[i], card_h};
        if (options.regions != nullptr)
            options.regions->push_back({"#" + std::to_string(i), 0 /* HitRole::Node */, column,
                                        {}, {}, {}, task.line});
        if (const LinkDirective* link = find_link(journey.links, {task.name, names[i].text()}))
            canvas.add_link(column, link->href, link->title, link->target);
    }
    return canvas.bake();
}

} // namespace cdiagram::detail
