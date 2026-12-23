// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "cdiagram/render.hpp"

#include <algorithm>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <cplot/svg.hpp>
#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "cdiagram/extension.hpp"
#include "diagnostics.hpp"
#include "extension_registry.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram {

namespace {

[[noreturn]] void throw_unknown(std::string_view source) {
    const std::string token = detail::leading_keyword(source);
    // The two halves of this helper are deliberately different codes: with no
    // token there is no name to look up and nothing to offer, but with one
    // there is a catalogue to choose from. A helper that could not tell them
    // apart would have to guess, so this one splits rather than flatten.
    if (token.empty())
        throw Error(
            cworks::validation_failed("empty diagram: expected a diagram type on the first line "
                                      "(e.g. 'flowchart TD', 'sequenceDiagram', 'pie')"));
    // Suggest from the live catalogue so every real type is a candidate
    // (the list can never drift out of sync with the detector).
    std::vector<std::string> known;
    known.reserve(catalogue().size());
    for (const CatalogEntry& e : catalogue()) known.push_back(e.keyword);
    std::string message = "unknown diagram type '" + token + "'";
    const std::string suggestion = cworks::closest_match(token, known);
    if (!suggestion.empty()) message += " — did you mean '" + suggestion + "'?";
    // ObjectNotFound: catalogue() is public and lists every type, so a grouped
    // insert dialog is the answer here — not a retype prompt.
    cworks::AppError e = cworks::object_not_found("diagram type", token);
    e.summary = std::move(message);
    throw Error(std::move(e));
}

cplot::Scene dispatch(const detail::Document& source, const RenderOptions& options) {
    const DiagramType type = source.type();
    // An extension reads its source itself: it gets the text without the
    // parts read here, every other byte in its place.
    if (const DiagramExtension* extension = diagram_extension(type))
        return extension->render(source.body(), options);
    switch (type) {
    case DiagramType::Pie:
        return detail::build_pie(source, options);
    case DiagramType::Sequence:
        return detail::build_sequence(source, options);
    case DiagramType::Flowchart:
        return detail::build_flowchart(source, options);
    case DiagramType::State:
        return detail::build_state(source, options);
    case DiagramType::Er:
        return detail::build_er(source, options);
    case DiagramType::Class:
        return detail::build_class(source, options);
    case DiagramType::Quadrant:
        return detail::build_quadrant(source, options);
    case DiagramType::Mindmap:
        return detail::build_mindmap(source, options);
    case DiagramType::Timeline:
        return detail::build_timeline(source, options);
    case DiagramType::Journey:
        return detail::build_journey(source, options);
    case DiagramType::Gantt:
        return detail::build_gantt(source, options);
    case DiagramType::Git:
        return detail::build_git(source, options);
    case DiagramType::XyChart:
        return detail::build_xychart(source, options);
    case DiagramType::Kanban:
        return detail::build_kanban(source, options);
    case DiagramType::Packet:
        return detail::build_packet(source, options);
    case DiagramType::Requirement:
        return detail::build_requirement(source, options);
    case DiagramType::Radar:
        return detail::build_radar(source, options);
    case DiagramType::Treemap:
        return detail::build_treemap(source, options);
    case DiagramType::Block:
        return detail::build_block(source, options);
    case DiagramType::C4:
        return detail::build_c4(source, options);
    case DiagramType::Sankey:
        return detail::build_sankey(source, options);
    case DiagramType::Architecture:
        return detail::build_architecture(source, options);
    case DiagramType::ZenUml:
        return detail::build_zenuml(source, options);
    case DiagramType::Heatmap:
        return detail::build_heatmap(source, options);
    default:
        // A recognised type the engine does not lay out yet. Name it
        // precisely so the author knows it is a coverage gap, not a
        // syntax error.
        // Unsupported, not ValidationFailed: the source is legal Mermaid that
        // this build does not lay out yet, so nothing the author edits fixes
        // it. The code carries the coverage gap the comment describes.
        throw Error(cworks::unsupported("diagram type '" + type_keyword(type) +
                                        "' is recognised but not yet supported by ckdiagram"));
    }
}

void move_region(DrawnRegion& region, double dx, double dy) {
    region.bounds.x += dx;
    region.bounds.y += dy;
    for (cplot::Point& p : region.shape) p = {p.x + dx, p.y + dy};
    for (cplot::Point& p : region.path) p = {p.x + dx, p.y + dy};
}

/// Put the title above the finished diagram, in a band of its own.
///
/// One place does this for every diagram type, so a title looks the same
/// everywhere, wraps where it is longer than the picture is wide, and widens
/// a picture that is narrower than its words. A chart lays its title out
/// itself and says so by leaving it in scene.meta_title.
void add_title(const detail::Document& document, const RenderOptions& options,
               cplot::Scene& scene, std::size_t first_region) {
    if (document.title().empty() || !scene.meta_title.empty()) return;
    constexpr double kTop = 8.0;    // above the title; the diagram's own margin is below it
    constexpr double kSide = 12.0;
    constexpr double kNarrow = 320.0; // a title is not squeezed below this width
    const detail::LabelSite site{&options, document.type_name(), 0};
    const detail::Label label = detail::make_label(
        document.title(), site,
        {options.theme.title_font(), std::max(scene.width - 2.0 * kSide, kNarrow)});
    if (label.empty()) return;
    const double band = kTop + label.height();
    const double width = std::max(scene.width, label.width() + 2.0 * kSide);
    const double dx = (width - scene.width) / 2.0;
    // The move is one transform on the content's own group — the diagram's
    // coordinates are left exactly as its builder produced them, and the
    // title is a sibling that the move therefore cannot reach. A diagram that
    // drew nothing gets no group at all: an empty one still writes a
    // `<g transform=…>` into the document, and there is nothing in it.
    cplot::Group content = std::move(scene.root);
    scene.root = cplot::Group{};
    if (!content.children.empty() || !content.link_regions.empty()) {
        content.transform = content.transform.then(cplot::Transform::translate(dx, band));
        scene.root.add(std::move(content));
    }
    if (options.regions != nullptr)
        for (std::size_t i = first_region; i < options.regions->size(); ++i)
            move_region((*options.regions)[i], dx, band);
    scene.width = width;
    scene.height += band;
    detail::Canvas canvas;
    label.draw(canvas, {width / 2.0, kTop}, detail::style_for(options).text,
               cplot::HAlign::Center, cplot::VAlign::Top);
    scene.root.add(canvas.items());
}

/// Give the picture its name and description for a reader who does not see
/// it: `accTitle` and `accDescr` when the author wrote them, else the title,
/// else what kind of diagram it is.
void name_scene(const detail::Document& document, cplot::Scene& scene) {
    const std::string& name =
        document.accessible_title().empty() ? document.title() : document.accessible_title();
    // Without a site: whatever is wrong with the title was reported when it
    // was drawn.
    if (const std::string plain = detail::plain_text(name, {}); !plain.empty())
        scene.meta_title = plain;
    if (const std::string plain = detail::plain_text(document.accessible_description(), {},
                                                     detail::kFreeText, "\n");
        !plain.empty())
        // After it, what a chart says about labels it has no room for.
        scene.meta_description = scene.meta_description.empty()
                                     ? plain
                                     : plain + "\n" + scene.meta_description;
    scene.meta_label = type_title(document.type());
    scene.meta_role_description = scene.meta_label;
}

// Front-matter `link:` makes the whole diagram a hyperlink (a cworks
// extension). It rides on the scene and every backend renders it beneath any
// per-element link, so the overall link is the click target everywhere except
// on an element that carries its own.
void add_whole_link(const detail::Document& document, const RenderOptions& options,
                    cplot::Scene& scene) {
    const detail::FrontMatter matter(document, options, "");
    if (matter.link().empty()) return;
    scene.link = matter.link();
    scene.link_target = matter.link_target();
}

/// Take out the links that would run a script (cplot::is_script_link) and
/// report each. The SVG writer refuses them as well; doing it here covers
/// every other renderer of the scene, and tells the author.
void drop_script_links(const detail::Document& document, const RenderOptions& options,
                       cplot::Scene& scene) {
    std::set<std::string> told;
    const auto dropped = [&](const std::string& href) {
        if (!cplot::is_script_link(href)) return false;
        if (!told.insert(href).second) return true;
        const std::string& text = document.text();
        const std::size_t at = text.find(href);
        const std::string what = "the link '" + detail::excerpt(href) +
                                 "' could run a script and was left out";
        detail::diagnose(
            options, cworks::Diagnostic::Severity::Warning,
            at == std::string::npos
                ? document.type_name() + ": " + what
                : detail::at_line(document.type_name(),
                                  1 + static_cast<std::size_t>(std::count(
                                          text.begin(),
                                          text.begin() + static_cast<std::ptrdiff_t>(at), '\n')),
                                  what));
        return true;
    };
    if (dropped(scene.link)) scene.link.clear();
    const auto visit = [&](const auto& self, cplot::Group& group) -> void {
        std::erase_if(group.link_regions,
                      [&](const cplot::LinkRegion& link) { return dropped(link.href); });
        for (cplot::Node& child : group.children)
            if (child.is_group()) self(self, child.group());
    };
    visit(visit, scene.root);
}

/// One mistake can be met more than once — by the text of a label that is
/// measured and drawn, by an option two passes look up — and is one mistake.
void drop_repeated(cworks::Diagnostics& diagnostics, std::size_t first) {
    std::set<std::string> seen;
    std::size_t kept = first;
    for (std::size_t i = first; i < diagnostics.size(); ++i) {
        if (!seen.insert(diagnostics[i].message).second) continue;
        if (kept != i) diagnostics[kept] = std::move(diagnostics[i]);
        ++kept;
    }
    diagnostics.resize(kept);
}

} // namespace

namespace {

cplot::Scene render_source(std::string_view source, const RenderOptions& options) {
    const DiagramType type = detect_type(source);
    detail::check_extension_options(type, options);
    if (type == DiagramType::Unknown) throw_unknown(source);
    const std::size_t first_region = options.regions != nullptr ? options.regions->size() : 0;
    const std::size_t first_diagnostic =
        options.diagnostics != nullptr ? options.diagnostics->size() : 0;
    const detail::Document document(source, type, options);
    cplot::Scene scene = dispatch(document, options);
    // What the picture itself had to leave out.
    for (const cworks::Diagnostic& one : scene.diagnostics)
        detail::diagnose(options, one.severity, document.type_name() + ": " + one.message);
    add_title(document, options, scene, first_region);
    name_scene(document, scene);
    add_whole_link(document, options, scene);
    drop_script_links(document, options, scene);
    // An extension looks its configuration up on its own.
    if (diagram_extension(type) == nullptr) document.report_unused_config(options);
    if (options.diagnostics != nullptr) drop_repeated(*options.diagnostics, first_diagnostic);
    return scene;
}

} // namespace

cplot::Scene render(std::string_view source, const RenderOptions& options) {
    // A caller is promised one type of error. What a chart of cplot or a renderer
    // of the host reports as its own type is passed on under that type, with what
    // it says about the cause. Any other exception is a fault of the library or of
    // an extension, and is told as one: it must not end a program that catches
    // what is documented. The new error is thrown after the handler has finished,
    // for the reason that render_chart() gives.
    std::optional<cworks::AppError> failure;
    try {
        return render_source(source, options);
    } catch (const Error&) {
        throw;
    } catch (const cworks::Error& error) {
        failure = error.structured() != nullptr ? *error.structured() : cworks::validation_failed({});
        failure->summary = error.what();
    } catch (const std::bad_alloc&) {
        failure = cworks::validation_failed("the diagram is too large to be drawn: there is not enough memory");
    } catch (const std::exception& error) {
        failure = cworks::from_exception(error);
        failure->summary = "the diagram could not be drawn, because of a fault in the program (" +
                           std::string(error.what()) + ")";
    } catch (...) {
        failure = cworks::internal_error("an exception that is no std::exception");
        failure->summary = "the diagram could not be drawn, because of a fault in the program";
    }
    throw Error(std::move(*failure));
}

cworks::Diagnostics check(std::string_view source) {
    cworks::Diagnostics diagnostics;
    RenderOptions options;
    options.diagnostics = &diagnostics; // collect non-fatal (skipped-line) reports
    try {
        (void)render(source, options);
    } catch (const Error& e) {
        // A fatal parse/layout error becomes the terminal Error diagnostic,
        // after any non-fatal warnings already recorded during rendering.
        diagnostics.push_back({cworks::Diagnostic::Severity::Error, e.what()});
    }
    return diagnostics;
}

} // namespace cdiagram
