// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "cplot/compose.hpp"

#include <algorithm>
#include <string>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/error.hpp>

namespace cplot {

namespace {

double h_offset(HCellAlign a, double cell_w, double scene_w) {
    switch (a) {
    case HCellAlign::Left: return 0.0;
    case HCellAlign::Right: return cell_w - scene_w;
    case HCellAlign::Center: break;
    }
    return (cell_w - scene_w) / 2.0;
}

double v_offset(VCellAlign a, double cell_h, double scene_h) {
    switch (a) {
    case VCellAlign::Top: return 0.0;
    case VCellAlign::Bottom: return cell_h - scene_h;
    case VCellAlign::Middle: break;
    }
    return (cell_h - scene_h) / 2.0;
}

} // namespace

Scene compose_grid(const std::vector<Scene>& scenes, const GridLayout& layout) {
    if (scenes.empty())
        throw cworks::Error(cworks::validation_failed("compose_grid: no scenes to compose"));
    if (layout.rows < 1 || layout.cols < 1)
        throw cworks::Error(
            cworks::validation_failed("compose_grid: grid must have at least one row and column"));
    const std::size_t cells =
        static_cast<std::size_t>(layout.rows) * static_cast<std::size_t>(layout.cols);
    if (scenes.size() > cells)
        throw cworks::Error(cworks::validation_failed(
            "compose_grid: " + std::to_string(scenes.size()) + " scenes do not fit a " +
            std::to_string(layout.rows) + "x" + std::to_string(layout.cols) + " grid"));

    // Content-fit cell sizes: each column as wide as its widest scene,
    // each row as tall as its tallest. Empty trailing cells contribute
    // nothing.
    std::vector<double> col_w(static_cast<std::size_t>(layout.cols), 0.0);
    std::vector<double> row_h(static_cast<std::size_t>(layout.rows), 0.0);
    for (std::size_t i = 0; i < scenes.size(); ++i) {
        const std::size_t r = i / static_cast<std::size_t>(layout.cols);
        const std::size_t c = i % static_cast<std::size_t>(layout.cols);
        col_w[c] = std::max(col_w[c], scenes[i].width);
        row_h[r] = std::max(row_h[r], scenes[i].height);
    }

    // Cell origins from cumulative sizes plus gutters, offset by the outer
    // margin.
    std::vector<double> col_x(static_cast<std::size_t>(layout.cols), 0.0);
    std::vector<double> row_y(static_cast<std::size_t>(layout.rows), 0.0);
    double x = layout.margin;
    for (std::size_t c = 0; c < col_w.size(); ++c) {
        col_x[c] = x;
        x += col_w[c] + layout.gutter;
    }
    double y = layout.margin;
    for (std::size_t r = 0; r < row_h.size(); ++r) {
        row_y[r] = y;
        y += row_h[r] + layout.gutter;
    }

    double grid_w = 0.0;
    for (const double w : col_w) grid_w += w;
    grid_w += layout.gutter * static_cast<double>(col_w.size() - 1);
    double grid_h = 0.0;
    for (const double h : row_h) grid_h += h;
    grid_h += layout.gutter * static_cast<double>(row_h.size() - 1);

    Scene out;
    out.width = grid_w + 2.0 * layout.margin;
    out.height = grid_h + 2.0 * layout.margin;
    out.background = layout.background;
    out.meta_generator = "cplot";
    out.meta_label = "Charts";
    out.meta_role_description = "charts";

    for (std::size_t i = 0; i < scenes.size(); ++i) {
        const std::size_t r = i / static_cast<std::size_t>(layout.cols);
        const std::size_t c = i % static_cast<std::size_t>(layout.cols);
        const double dx = col_x[c] + h_offset(layout.halign, col_w[c], scenes[i].width);
        const double dy = row_y[r] + v_offset(layout.valign, row_h[r], scenes[i].height);
        // One transform per input, composed *after* whatever placement the
        // input's own root already carried, so a composed figure can itself
        // be composed. The alternative -- rewriting every coordinate of
        // every item -- is what this used to do, and it had to grow a case
        // each time the scene grew a primitive.
        Group placed = scenes[i].root;
        placed.transform = placed.transform.then(Transform::translate(dx, dy));
        out.root.add(std::move(placed));
        // Carry forward any soft-limit diagnostics the inputs collected.
        out.diagnostics.insert(out.diagnostics.end(), scenes[i].diagnostics.begin(),
                               scenes[i].diagnostics.end());
    }
    return out;
}

} // namespace cplot
