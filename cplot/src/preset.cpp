// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cplot/preset.hpp"

#include <cworks/app_error.hpp>

#include "cplot/figure.hpp"

namespace cplot {

using namespace cplot::units;

namespace {

struct PresetDef {
    const char* name;
    const char* description;
    void (*apply)(Figure&);
};

const PresetDef kPresets[] = {
    {"paper-single-column", "85mm x 60mm, serif, 300 dpi — single-column journal figure",
     [](Figure& f) {
         f.size(85_mm, 60_mm);
         f.dpi(300);
         Theme t = Theme::paper();
         t.base_font_size(8.5);
         t.series_stroke_width = 1.0;
         t.padding = 6.0;
         f.theme(t);
     }},
    {"paper-double-column", "170mm x 80mm, serif, 300 dpi — full-width journal figure",
     [](Figure& f) {
         f.size(170_mm, 80_mm);
         f.dpi(300);
         Theme t = Theme::paper();
         t.base_font_size(9.0);
         t.series_stroke_width = 1.1;
         t.padding = 8.0;
         f.theme(t);
     }},
    {"thesis", "140mm x 90mm, serif, 300 dpi — thesis or report figure",
     [](Figure& f) {
         f.size(140_mm, 90_mm);
         f.dpi(300);
         Theme t = Theme::paper();
         t.base_font_size(10.0);
         f.theme(t);
     }},
    {"presentation-16-9", "1280x720 px — slide (16:9)",
     [](Figure& f) {
         f.size(1280, 720);
         f.theme(Theme::presentation());
     }},
    {"presentation-4-3", "1024x768 px — slide (4:3)",
     [](Figure& f) {
         f.size(1024, 768);
         f.theme(Theme::presentation());
     }},
    {"readme", "800x420 px — README / documentation image",
     [](Figure& f) {
         f.size(800, 420);
         f.theme(Theme::print());
     }},
    {"web-docs", "720x420 px, slightly larger fonts — web documentation",
     [](Figure& f) {
         f.size(720, 420);
         Theme t = Theme::print();
         t.base_font_size(13.0);
         f.theme(t);
     }},
    {"terminal", "720x400 px, high contrast — SIXEL terminal preview",
     [](Figure& f) {
         f.size(720, 400);
         f.theme(Theme::terminal());
     }},
    {"small-multiple", "300x200 px, compact fonts — one panel of a small-multiple grid",
     [](Figure& f) {
         f.size(300, 200);
         Theme t = Theme::print();
         t.base_font_size(9.0);
         t.padding = 6.0;
         t.tick_length = 3.0;
         f.theme(t);
     }},
};

} // namespace

const std::vector<PresetInfo>& presets() {
    static const std::vector<PresetInfo> list = [] {
        std::vector<PresetInfo> v;
        for (const auto& p : kPresets) v.push_back({p.name, p.description});
        return v;
    }();
    return list;
}

void apply_preset(Figure& figure, std::string_view name) {
    for (const auto& p : kPresets) {
        if (name == p.name) {
            p.apply(figure);
            return;
        }
    }
    std::string msg = "unknown preset '" + std::string(name) + "'\navailable presets:\n";
    for (const auto& p : kPresets) msg += "  " + std::string(p.name) + "\n";
    cworks::AppError e = cworks::object_not_found("preset", std::string(name));
    e.summary = std::move(msg);
    throw Error(std::move(e));
}

Figure& Figure::preset(std::string_view name) {
    apply_preset(*this, name);
    return *this;
}

} // namespace cplot
