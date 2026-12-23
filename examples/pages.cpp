// ckplots examples — the code of the pages in docs/, compiled and run
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Each part between [name] and [/name] stands word for word on a page of
// docs/ or in the README; a test compares them. The charts of docs/charts.md
// come from gallery.cpp instead.
#include <cdiagram/render.hpp>
#include <cplot/cplot.hpp>
#include <cworks/app_error.hpp>

#include <cmath>
#include <cstdio>
#include <exception>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

void readme_diagram() {
    // [readme-diagram]
    cdiagram::RenderOptions options;
    options.mode = cdiagram::ThemeMode::Dark;      // Light, Dark or Grayscale
    const cplot::Scene scene = cdiagram::render(R"(pie title Pets
        "Dogs" : 5
        "Cats" : 3)", options);
    const std::string svg = cplot::SvgRenderer().render(scene);
    // [/readme-diagram]
    if (svg.empty()) throw cplot::Error("nothing drawn");
}

void readme_chart() {
    // [readme-chart]
    cplot::Figure figure;
    cplot::Axes& ax = figure.axes();
    ax.scatter({1.0, 2.0, 30.0}, {2.0, 4.0, 3.0}).point_labels({"a", "b", "c"});
    ax.x_axis().log10();
    const std::string svg = figure.to_svg();
    // [/readme-chart]
    if (svg.empty()) throw cplot::Error("nothing drawn");
}

void first_chart() {
    // [first-chart]
    cplot::Figure figure;
    figure.size(440, 300);
    cplot::Axes& ax = figure.axes();
    ax.title("Rainfall").y_label("mm");
    ax.bar({"Q1", "Q2"}, {182, 210}).label("coast");
    figure.save_svg("rainfall.svg");
    // [/first-chart]
}

void axis_basics() {
    cplot::Figure figure;
    cplot::Axes& ax = figure.axes();
    ax.line({0, 1, 2}, {3, 5, 4});
    // [axis-basics]
    ax.x_axis().label("time").unit("s").range(0, 60);
    ax.y_axis().label("speed").unit("m/s").tick_format("%.1f");
    ax.y_axis().ticks({0, 2.5, 5}).grid(false);
    // [/axis-basics]
    figure.to_svg();
}

void categories() {
    cplot::Figure figure;
    cplot::Axes& ax = figure.axes();
    // [categories]
    ax.x_axis().categories({"low", "middle", "high"});
    ax.bar({"high", "low"}, {9, 2}).label("north");  // bars at "high" and "low"
    ax.bar({"low", "high"}, {3, 8}).label("south");  // the same two places
    // [/categories]
    figure.to_svg();
}

void log_axes() {
    cplot::Figure figure;
    cplot::Axes& ax = figure.axes();
    const std::vector<double> x{1, 2, 3}, gain{0.5, 40, 9000}, balance{-300, 2, 5000};
    // [log-axes]
    figure.subplots(1, 2);
    figure.axes(0, 0).line(x, gain);
    figure.axes(0, 0).y_axis().log10();                   // log2() and ln() too
    figure.axes(0, 1).line(x, balance);
    figure.axes(0, 1).y_axis().symlog().linthresh(10.0);  // linear from -10 to 10
    // [/log-axes]
    figure.to_svg();
    (void)ax;
}

void custom_scale() {
    // [custom-scale]
    cplot::register_scale("root", {[](double value) { return std::sqrt(value); },
                                   [](double place) { return place * place; }});
    cplot::Figure figure;
    figure.axes().line({0, 1, 4, 9}, {0, 1, 2, 3});
    figure.axes().x_axis().custom_scale("root");
    // [/custom-scale]
    figure.to_svg();
}

void shared_axes() {
    // [shared-axes]
    cplot::Figure figure;
    figure.subplots(2, 1);
    figure.axes(0, 0).line({0, 1, 2}, {3, 5, 4});
    figure.axes(1, 0).line({1, 2, 3}, {30, 10, 20});
    figure.x_extent(cplot::ExtentPolicy::Union);  // one x axis, 0 to 3, for both
    // [/shared-axes]
    figure.to_svg();
}

void point_labels() {
    cplot::Figure figure;
    cplot::Axes& ax = figure.axes();
    // [point-label-options]
    ax.scatter({1, 2, 2.1}, {5, 7, 7.1}).point_labels({"first", "second", "third"});
    cplot::PointLabelLayout layout;
    layout.max_distance = 60.0;   // px from the point, at most
    layout.leader_lines = true;   // a thin line where the label is farther off
    ax.point_label_options(layout);
    // [/point-label-options]
    figure.to_svg();
}

void annotations() {
    cplot::Figure figure;
    cplot::Axes& ax = figure.axes();
    // [annotations]
    ax.line({0, 1, 2, 3}, {1, 4, 3, 6});
    ax.hline(5, "limit");
    ax.span_x(1, 2, "test phase");
    ax.callout(3, 6, "new record");
    ax.text(0, 1, "start", 24, -6); // centred 24 px to the right, 6 px up
    // [/annotations]
    figure.to_svg();
}

void themes() {
    // [themes]
    cplot::Theme theme = cplot::Theme::print();
    theme.font_family("Georgia, serif").base_font_size(13);
    theme.palette = {cplot::Color::rgb(0x1B7F79), cplot::Color::rgb(0xF2A541)};
    cplot::Figure figure;
    figure.theme(theme);
    // [/themes]
    figure.axes().bar({"a"}, {1});
    figure.to_svg();
}

void text_on_fill() {
    const cplot::Theme theme;
    // [text-on]
    const cplot::Color fill = cplot::Color::rgb(0x1B7F79);
    const cplot::Color ink = theme.text_on(fill);  // contrast 4.5:1 or better
    // [/text-on]
    if (cplot::contrast_ratio(ink, fill) < cplot::kReadableContrast)
        throw cplot::Error("not readable");
}

void light_and_dark() {
    // [light-and-dark]
    const auto draw = [](const cplot::Theme& theme, const std::string& path) {
        cplot::Figure figure;
        figure.theme(theme);
        figure.axes().bar({"a", "b"}, {1, 2});
        figure.save_svg(path);
    };
    draw(cplot::Theme::print(), "chart-light.svg");
    draw(cplot::Theme::dark(), "chart-dark.svg");
    // [/light-and-dark]
}

void inline_svg() {
    cplot::Figure figure;
    figure.axes().line({0, 1}, {0, 1});
    // [inline-svg]
    cplot::SvgRenderer::Options options;
    options.id_prefix = "chart1-";  // another one for every picture of the page
    const std::string svg = cplot::SvgRenderer(options).render(figure.build_scene());
    // [/inline-svg]
    if (svg.empty()) throw cplot::Error("nothing drawn");
}

void physical_size() {
    // [physical-size]
    using namespace cplot::units;
    cplot::Figure figure;
    figure.size(85_mm, 60_mm);
    // [/physical-size]
    figure.axes().line({0, 1}, {0, 1});
    figure.to_svg();
}

void hit_regions() {
    // [hit-regions]
    cplot::Figure figure;
    figure.axes().bar({"a", "b"}, {1, 2}).hit_id(7);
    for (const cplot::HitRegion& region : cplot::collect_hit_regions(figure.build_scene()))
        std::cout << region.id << " at " << region.bbox.x << ", " << region.bbox.y << "\n";
    // [/hit-regions]
}

void own_frame() {
    // [own-frame]
    const cplot::RectF plot{40, 20, 300, 200};
    cplot::Scale x = cplot::Scale::linear(0, 10), y = cplot::Scale::linear(-1, 1);
    x.set_pixel_range(plot.x, plot.x + plot.w);
    y.set_pixel_range(plot.y + plot.h, plot.y);  // up is a smaller y
    std::vector<double> at, wave;
    for (int i = 0; i <= 100; ++i) {
        at.push_back(i / 10.0);
        wave.push_back((i % 20 - 10) / 10.0);
    }
    const cplot::LineSeries series(at, wave);
    cplot::Scene scene;
    scene.width = 360;
    scene.height = 240;
    scene.root.add(cplot::draw_series(series, x, y, plot, cplot::Theme::print()));
    const std::string svg = cplot::SvgRenderer().render(scene);
    // [/own-frame]
    if (svg.empty()) throw cplot::Error("nothing drawn");
}

void errors() {
    // [errors]
    try {
        cplot::Figure figure;
        figure.axes().line({1, 2}, {0, 5});
        figure.axes().y_axis().log10();
        figure.to_svg();
    } catch (const cplot::Error& error) {
        std::cout << error.what() << "\n";  // zero has no place on this axis
        if (const cworks::AppError* details = error.structured())
            std::cout << cworks::code_name(details->code) << "\n";
    }
    // [/errors]
}

void limits() {
    // [limits]
    cplot::RenderLimits limits;
    limits.series_points = {10'000, 100'000};  // a warning, and a refusal
    cplot::Figure figure;
    figure.limits(limits);
    // [/limits]
    figure.axes().line({0, 1}, {0, 1});
    figure.to_svg();
}

void threads() {
    // [threads]
    std::vector<std::string> pictures(4);
    std::vector<std::thread> workers;
    for (std::size_t i = 0; i < pictures.size(); ++i)
        workers.emplace_back([&pictures, i] {
            cplot::Figure figure;  // each thread builds its own
            figure.axes().bar({"a", "b"}, {1.0, 2.0 + static_cast<double>(i)});
            pictures[i] = figure.to_svg();
        });
    for (std::thread& worker : workers) worker.join();
    // [/threads]
    for (const std::string& picture : pictures)
        if (picture.empty()) throw cplot::Error("nothing drawn");
}

} // namespace

int main() {
    try {
        for (void (*example)() :
             {readme_diagram, readme_chart, first_chart, axis_basics, categories, log_axes,
              custom_scale, shared_axes, point_labels, annotations, themes, text_on_fill,
              light_and_dark, inline_svg, physical_size, hit_regions, own_frame, errors, limits,
              threads})
            example();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ckplots_pages: %s\n", error.what());
        return 1;
    }
    return 0;
}
