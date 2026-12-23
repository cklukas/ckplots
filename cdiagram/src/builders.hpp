// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: one builder per diagram family. Each parses the statements of
// its own grammar — the Document has taken out what all diagrams have in
// common — and lays them out into a cplot::Scene. render() dispatches to
// these on the detected type.
//
// A builder does not draw the diagram's title or set scene.meta_title:
// render() puts the title above every diagram in the same way. Only a chart,
// whose title is part of its layout, takes Document::title() itself and
// leaves the text it drew in scene.meta_title.
#pragma once

#include <cplot/scene.hpp>

#include "canvas.hpp"
#include "cdiagram/render.hpp"
#include "source.hpp"

namespace cdiagram::detail {

cplot::Scene build_pie(const Document& source, const RenderOptions& options);
cplot::Scene build_sequence(const Document& source, const RenderOptions& options);
cplot::Scene build_flowchart(const Document& source, const RenderOptions& options);
cplot::Scene build_state(const Document& source, const RenderOptions& options);
cplot::Scene build_er(const Document& source, const RenderOptions& options);
cplot::Scene build_class(const Document& source, const RenderOptions& options);
cplot::Scene build_quadrant(const Document& source, const RenderOptions& options);
cplot::Scene build_mindmap(const Document& source, const RenderOptions& options);
cplot::Scene build_timeline(const Document& source, const RenderOptions& options);
cplot::Scene build_journey(const Document& source, const RenderOptions& options);
cplot::Scene build_gantt(const Document& source, const RenderOptions& options);
cplot::Scene build_git(const Document& source, const RenderOptions& options);
cplot::Scene build_xychart(const Document& source, const RenderOptions& options);
cplot::Scene build_kanban(const Document& source, const RenderOptions& options);
cplot::Scene build_packet(const Document& source, const RenderOptions& options);
cplot::Scene build_requirement(const Document& source, const RenderOptions& options);
cplot::Scene build_radar(const Document& source, const RenderOptions& options);
cplot::Scene build_treemap(const Document& source, const RenderOptions& options);
cplot::Scene build_block(const Document& source, const RenderOptions& options);
cplot::Scene build_c4(const Document& source, const RenderOptions& options);
cplot::Scene build_sankey(const Document& source, const RenderOptions& options);
cplot::Scene build_architecture(const Document& source, const RenderOptions& options);
cplot::Scene build_zenuml(const Document& source, const RenderOptions& options);
cplot::Scene build_heatmap(const Document& source, const RenderOptions& options);

} // namespace cdiagram::detail
