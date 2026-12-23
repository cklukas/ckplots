// ckplots tests — looking into a finished scene
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The chart tests ask about the picture, not about the way it was made: which
// texts it shows and where, which marks stand at which place. These helpers
// read a scene's drawing elements in paint order.
#pragma once

#include <cplot/figure.hpp>
#include <cplot/scene.hpp>
#include <cplot/text.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace chart_test {

template <class Item>
std::vector<Item> items(const cplot::Scene& scene) {
    std::vector<Item> out;
    for (const cplot::PlacedItem& placed : cplot::collect_items(scene.root))
        if (const auto* item = std::get_if<Item>(placed.item)) out.push_back(*item);
    return out;
}

/// The text items showing exactly `text`.
inline std::vector<cplot::TextItem> texts(const cplot::Scene& scene, const std::string& text) {
    std::vector<cplot::TextItem> out;
    for (const cplot::TextItem& item : items<cplot::TextItem>(scene))
        if (item.text == text) out.push_back(item);
    return out;
}

inline bool shows(const cplot::Scene& scene, const std::string& text) {
    return !texts(scene, text).empty();
}

/// Every text of the scene on one line, for messages.
inline std::string all_text(const cplot::Scene& scene) {
    std::string out;
    for (const cplot::TextItem& item : items<cplot::TextItem>(scene)) out += "[" + item.text + "]";
    return out;
}

/// The rectangles filled with `color` (its opacity set aside), in paint order.
inline std::vector<cplot::RectF> filled(const cplot::Scene& scene, cplot::Color color) {
    std::vector<cplot::RectF> out;
    for (const cplot::RectItem& item : items<cplot::RectItem>(scene))
        if (item.style.fill && item.style.fill->r == color.r && item.style.fill->g == color.g &&
            item.style.fill->b == color.b)
            out.push_back(item.rect);
    return out;
}

/// The box a text covers: its unturned box, turned about its anchor.
inline cplot::RectF text_box(const cplot::TextItem& item) {
    const cplot::TextMetrics size = cplot::default_text_measurer().measure(item.text, item.font);
    const double left = item.halign == cplot::HAlign::Left     ? 0.0
                        : item.halign == cplot::HAlign::Center ? -size.width / 2.0
                                                               : -size.width;
    const double top = item.valign == cplot::VAlign::Top      ? 0.0
                       : item.valign == cplot::VAlign::Middle ? -size.height / 2.0
                       : item.valign == cplot::VAlign::Bottom ? -size.height
                                                              : -size.ascent;
    const double turn = item.rotation * 3.14159265358979323846 / 180.0;
    const double c = std::cos(turn), s = std::sin(turn);
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& [x, y] : {std::pair{left, top}, std::pair{left + size.width, top},
                               std::pair{left, top + size.height},
                               std::pair{left + size.width, top + size.height}}) {
        const double px = item.pos.x + c * x - s * y;
        const double py = item.pos.y + s * x + c * y;
        x0 = std::min(x0, px);
        x1 = std::max(x1, px);
        y0 = std::min(y0, py);
        y1 = std::max(y1, py);
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

/// Is every text of the scene inside the canvas? Names the first that is not.
inline std::string text_outside(const cplot::Scene& scene) {
    for (const cplot::TextItem& item : items<cplot::TextItem>(scene)) {
        const cplot::RectF box = text_box(item);
        if (box.x < -0.5 || box.y < -0.5 || box.x + box.w > scene.width + 0.5 ||
            box.y + box.h > scene.height + 0.5)
            return item.text.empty() ? "(empty)" : item.text;
    }
    return {};
}

} // namespace chart_test
