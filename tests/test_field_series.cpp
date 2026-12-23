// ckplots cplot — vector fields, colour grids and drawing into a given frame
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <variant>
#include <vector>
#include <cplot/draw.hpp>
#include <cplot/figure.hpp>
#include <cplot/scene.hpp>
#include <cplot/svg.hpp>
#include <cplot/text.hpp>
#include "cworks/microtest.hpp"

using namespace cplot;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

/// A 100 × 100 pixel frame at (10, 20) showing [0, 10] × [0, 10], y upward.
struct Frame {
    RectF plot{10.0, 20.0, 100.0, 100.0};
    Scale x = Scale::linear(0.0, 10.0);
    Scale y = Scale::linear(0.0, 10.0);
    Theme theme = Theme::print();
    Frame() {
        x.set_pixel_range(10.0, 110.0);
        y.set_pixel_range(120.0, 20.0);
    }
    Group draw(const Series& series, std::size_t color = 0) const {
        return draw_series(series, x, y, plot, theme, {.color_index = color});
    }
};

template <class Item>
std::vector<Item> items(const Group& group) {
    std::vector<Item> out;
    for (const PlacedItem& placed : collect_items(group))
        if (const auto* item = std::get_if<Item>(placed.item)) out.push_back(*item);
    return out;
}

bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

} // namespace

TEST_CASE("quiver arrows are centred on their samples and point along the vector") {
    const Frame frame;
    QuiverSeries field(std::vector<double>{5.0, 2.0}, std::vector<double>{5.0, 2.0},
                       std::vector<double>{3.0, 0.0}, std::vector<double>{0.0, 1.5});
    field.max_length(20.0);
    const std::vector<PathItem> paths = items<PathItem>(frame.draw(field));
    REQUIRE(paths.size() == 2u); // shafts, heads
    REQUIRE(paths[0].subpaths.size() == 2u);
    REQUIRE(paths[1].subpaths.size() == 2u);
    // The larger vector gets the full 20 pixels around (60, 70), to the right.
    CHECK(near(paths[0].subpaths[0].start.x, 50.0));
    CHECK(near(paths[0].subpaths[0].start.y, 70.0));
    CHECK(near(paths[1].subpaths[0].start.x, 70.0));
    CHECK(near(paths[1].subpaths[0].start.y, 70.0));
    // The other is half as large, and up is towards smaller pixel rows.
    CHECK(near(paths[0].subpaths[1].start.x, 30.0));
    CHECK(near(paths[0].subpaths[1].start.y, 105.0));
    CHECK(near(paths[1].subpaths[1].start.y, 95.0));

    field.uniform_length();
    const std::vector<PathItem> equal = items<PathItem>(frame.draw(field));
    CHECK(near(equal[0].subpaths[1].start.y, 110.0));
    CHECK(near(equal[1].subpaths[1].start.y, 90.0));
}

TEST_CASE("quiver leaves out samples without a direction") {
    const Frame frame;
    QuiverSeries field(std::vector<double>{1.0, 2.0, 3.0, 4.0, kNaN},
                       std::vector<double>{1.0, 2.0, 3.0, 4.0, 5.0},
                       std::vector<double>{1.0, 0.0, kNaN, 0.01, 1.0},
                       std::vector<double>{0.0, 0.0, 1.0, 0.0, 1.0});
    field.max_length(20.0).heads(false);
    const std::vector<PathItem> paths = items<PathItem>(frame.draw(field));
    REQUIRE(paths.size() == 1u); // no heads
    CHECK(paths[0].subpaths.size() == 1u);
    CHECK(!paths[0].style.fill.has_value());
    CHECK(items<PathItem>(frame.draw(QuiverSeries{})).empty());
    CHECK_THROWS_AS(QuiverSeries(std::vector<double>{1.0}, std::vector<double>{1.0},
                                 std::vector<double>{1.0}, std::vector<double>{}),
                    Error);
    CHECK_THROWS_AS(field.max_length(-1.0), Error);
}

TEST_CASE("quiver directions follow the axes, whatever their scales") {
    // y = x^2 has the slope 2x. On logarithmic axes the curve is a straight
    // line of slope 2, and its dashes have to lie along it.
    Scale x = Scale::log10(1.0, 100.0);
    Scale y = Scale::log10(1.0, 10000.0);
    x.set_pixel_range(0.0, 100.0);
    y.set_pixel_range(200.0, 0.0);
    std::vector<double> px, py, u, v;
    for (const double at : {2.0, 10.0, 50.0}) {
        px.push_back(at);
        py.push_back(at * at);
        u.push_back(1.0);
        v.push_back(2.0 * at);
    }
    QuiverSeries slopes(px, py, u, v);
    slopes.heads(false).uniform_length().max_length(10.0);
    const Group group = draw_series(slopes, x, y, RectF{0.0, 0.0, 100.0, 200.0}, Theme::print());
    const std::vector<PathItem> paths = items<PathItem>(group);
    REQUIRE(paths.size() == 1u);
    REQUIRE(paths[0].subpaths.size() == 3u);
    for (const SubPath& dash : paths[0].subpaths) {
        REQUIRE(dash.segments.size() == 1u);
        const double dx = dash.segments[0].to.x - dash.start.x;
        const double dy = dash.segments[0].to.y - dash.start.y;
        CHECK(std::abs(dy / dx + 2.0) < 1e-5);
    }
}

TEST_CASE("quiver fits its arrows to the distance between the samples") {
    const Frame frame;
    std::vector<double> x, y, u, v;
    for (int row = 0; row < 5; ++row)
        for (int col = 0; col < 5; ++col) {
            x.push_back(1.0 + 2.0 * col);
            y.push_back(1.0 + 2.0 * row);
            u.push_back(1.0);
            v.push_back(0.0);
        }
    const std::vector<PathItem> paths = items<PathItem>(frame.draw(QuiverSeries(x, y, u, v)));
    REQUIRE(paths.size() == 2u);
    REQUIRE(paths[0].subpaths.size() == 25u);
    // The samples are 20 pixels apart.
    const auto length = [&](const QuiverSeries& field) {
        const std::vector<PathItem> drawn = items<PathItem>(frame.draw(field));
        return drawn[1].subpaths[0].start.x - drawn[0].subpaths[0].start.x;
    };
    CHECK(near(length(QuiverSeries(x, y, u, v)), 15.0));
    CHECK(near(length(QuiverSeries(x, y, u, v).relative_length(0.5)), 10.0));
    // Halving the distance between the rows halves the arrows.
    std::vector<double> closer = y;
    for (double& value : closer) value *= 0.5;
    CHECK(near(length(QuiverSeries(x, closer, u, v)), 7.5));
    // Four samples across a diagonal are no grid: 60 × 60 pixels, 60 apart.
    const std::vector<double> diagonal{1.0, 3.0, 5.0, 7.0}, one(4, 1.0), zero(4, 0.0);
    CHECK(near(length(QuiverSeries(diagonal, diagonal, one, zero).relative_length(0.5)), 10.0));
    CHECK_THROWS_AS(QuiverSeries(x, y, u, v).relative_length(0.0), Error);
}

TEST_CASE("color grid paints every cell in its own colour, without a seam") {
    const Frame frame;
    const std::vector<double> x{2.5, 7.5}, y{2.5, 7.5};
    const Color red = Color::rgb(0xCC0000), green = Color::rgb(0x00AA00);
    const Color blue = Color::rgb(0x0000CC), gold = Color::rgb(0xCCAA00);
    const std::vector<RectItem> cells = items<RectItem>(
        frame.draw(ColorGridSeries(x, y, std::vector<Color>{red, green, blue, gold}, 2, 2)));
    REQUIRE(cells.size() == 4u);
    CHECK(*cells[0].style.fill == red);
    CHECK(*cells[3].style.fill == gold);
    // Row 0 lies at the bottom. The first cell reaches one pixel under both
    // neighbours, which are painted after it; the last one ends at its edges.
    CHECK(near(cells[0].rect.x, 10.0));
    CHECK(near(cells[0].rect.w, 51.0));
    CHECK(near(cells[0].rect.y, 69.0));
    CHECK(near(cells[0].rect.h, 51.0));
    CHECK(near(cells[3].rect.x, 60.0));
    CHECK(near(cells[3].rect.w, 50.0));
    CHECK(near(cells[3].rect.y, 20.0));
    CHECK(near(cells[3].rect.h, 50.0));
}

TEST_CASE("color grid keeps empty and translucent cells to themselves") {
    const Frame frame;
    const std::vector<double> x{2.5, 7.5}, y{5.0};
    const Color solid = Color::rgb(0x336699);
    const std::vector<RectItem> gap = items<RectItem>(
        frame.draw(ColorGridSeries(x, y, std::vector<Color>{solid, colors::transparent}, 1, 2)));
    REQUIRE(gap.size() == 1u);
    CHECK(near(gap[0].rect.w, 50.0));
    const std::vector<RectItem> glass = items<RectItem>(
        frame.draw(ColorGridSeries(x, y, std::vector<Color>{solid, solid.with_alpha(0.5)}, 1, 2)));
    REQUIRE(glass.size() == 2u);
    CHECK(near(glass[0].rect.w, 50.0));
    CHECK_THROWS_AS(ColorGridSeries(x, y, std::vector<Color>{solid}, 1, 2), Error);
    CHECK_THROWS_AS(ColorGridSeries(std::vector<double>{2.0, 1.0}, y,
                                    std::vector<Color>{solid, solid}, 1, 2),
                    Error);
}

TEST_CASE("fields and colour grids are ordinary series of a figure") {
    Figure figure;
    Axes& axes = figure.axes();
    const std::vector<double> at{-1.0, 0.0, 1.0};
    axes.color_grid(at, at, std::vector<Color>(9, Color::rgb(0xDDEEFF)), 3, 3);
    std::vector<double> x, y, u, v;
    for (const double row : at)
        for (const double col : at) {
            x.push_back(col);
            y.push_back(row);
            u.push_back(-row);
            v.push_back(col);
        }
    axes.quiver(x, y, u, v).label("rotation");
    const std::string svg = SvgRenderer().render(figure.build_scene());
    CHECK(svg == SvgRenderer().render(figure.build_scene()));
    CHECK(svg.find("rotation") != std::string::npos);
    CHECK(svg.find("#DDEEFF") != std::string::npos);
    CHECK(svg.find("nan") == std::string::npos);
}

TEST_CASE("draw_series cuts a line at the frame and draws in the asked colour") {
    const Frame frame;
    const std::vector<double> x{-1000.0, 5.0, 5.0, 1.0e6}, y{5.0, 5.0, 8.0, 8.0};
    const Group group = frame.draw(LineSeries(x, y), 3);
    REQUIRE(group.clip.has_value());
    CHECK(near(group.clip->x, 10.0));
    const std::vector<PolylineItem> lines = items<PolylineItem>(group);
    REQUIRE(lines.size() == 1u);
    REQUIRE(lines[0].points.size() == 4u);
    CHECK(near(lines[0].points.front().x, 10.0));
    CHECK(near(lines[0].points.back().x, 110.0));
    CHECK(*lines[0].style.stroke == frame.theme.series_color(3));

    LineSeries own(x, y);
    own.color(Color::rgb(0x123456));
    CHECK(*items<PolylineItem>(frame.draw(own, 3))[0].style.stroke == Color::rgb(0x123456));

    LineSeries hidden(x, y);
    hidden.visible(false);
    CHECK(collect_items(frame.draw(hidden)).empty());
    PieSeries pie(std::vector<std::string>{"a"}, std::vector<double>{1.0});
    CHECK_THROWS_AS(frame.draw(pie), Error);
}

TEST_CASE("draw_series places point labels clear of the line they stand on") {
    const Frame frame;
    ScatterSeries points(std::vector<double>{5.0}, std::vector<double>{5.0});
    points.point_labels(std::vector<std::string>{"root"});
    const std::vector<TextItem> labels = items<TextItem>(frame.draw(points));
    REQUIRE(labels.size() == 1u);
    CHECK(labels[0].text == "root");

    // Beside the point runs an axis the caller draws, through it a curve.
    const auto clear_of = [](const TextItem& label, const Point& a, const Point& b) {
        const RectF box = text_bounds(label, default_text_measurer());
        return clip_polyline(std::vector<Point>{a, b}, box).empty();
    };
    const Point left{10.0, 70.0}, right{110.0, 70.0};
    LineSeries rising(std::vector<double>{0.0, 10.0}, std::vector<double>{0.0, 10.0});
    const std::vector<const Series*> both{&rising, &points};
    const std::vector<TextItem> moved = items<TextItem>(
        draw_series(both, frame.x, frame.y, frame.plot, frame.theme, {.lines = {{left, right}}}));
    REQUIRE(moved.size() == 1u);
    CHECK(clear_of(moved[0], left, right));
    CHECK(clear_of(moved[0], Point{10.0, 120.0}, Point{110.0, 20.0}));
}

TEST_CASE("draw_series gives each series the next colour of the theme") {
    const Frame frame;
    const std::vector<double> x{1.0, 9.0}, low{2.0, 2.0}, high{8.0, 8.0};
    const LineSeries first(x, low), second(x, high);
    const std::vector<const Series*> both{&first, &second};
    const std::vector<PolylineItem> lines = items<PolylineItem>(
        draw_series(both, frame.x, frame.y, frame.plot, frame.theme, {.color_index = 2}));
    REQUIRE(lines.size() == 2u);
    CHECK(*lines[0].style.stroke == frame.theme.series_color(2));
    CHECK(*lines[1].style.stroke == frame.theme.series_color(3));
}

TEST_CASE("clip_polyline keeps inside points and splits at every excursion") {
    const RectF box{0.0, 0.0, 10.0, 10.0};
    const std::vector<Point> zigzag{{1.0, 5.0}, {5.0, 5.0}, {5.0, 25.0}, {8.0, 25.0}, {8.0, 5.0}};
    const auto runs = clip_polyline(zigzag, box);
    REQUIRE(runs.size() == 2u);
    REQUIRE(runs[0].size() == 3u);
    CHECK(runs[0][0].x == 1.0);
    CHECK(runs[0][1].x == 5.0);
    CHECK(near(runs[0][2].y, 10.0));
    REQUIRE(runs[1].size() == 2u);
    CHECK(near(runs[1][0].y, 10.0));
    CHECK(runs[1][1].y == 5.0);

    CHECK(clip_polyline(std::vector<Point>{}, box).empty());
    CHECK(clip_polyline(std::vector<Point>{{3.0, 3.0}}, box).size() == 1u);
    CHECK(clip_polyline(std::vector<Point>{{30.0, 3.0}}, box).empty());
    CHECK(clip_polyline(std::vector<Point>{{-5.0, -1.0}, {15.0, -1.0}}, box).empty());
}

namespace {

/// The outline of everything a quiver draws in a finished figure.
RectF arrows_of(const Scene& scene) {
    double left = 1e300, top = 1e300, right = -1e300, bottom = -1e300;
    for (const PlacedItem& placed : collect_items(scene.root))
        if (const auto* path = std::get_if<PathItem>(placed.item))
            for (const SubPath& part : path->subpaths) {
                std::vector<Point> points{part.start};
                for (const PathSegment& segment : part.segments) points.push_back(segment.to);
                for (const Point& p : points) {
                    left = std::min(left, p.x);
                    right = std::max(right, p.x);
                    top = std::min(top, p.y);
                    bottom = std::max(bottom, p.y);
                }
            }
    return {left, top, right - left, bottom - top};
}

/// The plot area: the largest rectangle in the panel's background colour.
RectF plot_of(const Scene& scene) {
    RectF plot;
    for (const PlacedItem& placed : collect_items(scene.root))
        if (const auto* rect = std::get_if<RectItem>(placed.item))
            if (rect->style.fill == Theme::print().plot_background &&
                rect->rect.w * rect->rect.h > plot.w * plot.h)
                plot = rect->rect;
    return plot;
}

} // namespace

TEST_CASE("quiver arrows at the ends of automatic axes are whole") {
    // The arrows of the outermost samples reach past them by half their
    // length; the axes make room for that, unless the caller fixed the range.
    std::vector<double> x, y, u, v;
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            x.push_back(col);
            y.push_back(row);
            u.push_back(1.0);
            v.push_back(1.0);
        }
    Figure automatic;
    automatic.axes().quiver(x, y, u, v).relative_length(1.0);
    const Scene wide = automatic.build_scene();
    const RectF plot = plot_of(wide), arrows = arrows_of(wide);
    REQUIRE(plot.w > 0.0);
    CHECK(arrows.x >= plot.x - 1e-6);
    CHECK(arrows.x + arrows.w <= plot.x + plot.w + 1e-6);
    CHECK(arrows.y >= plot.y - 1e-6);
    CHECK(arrows.y + arrows.h <= plot.y + plot.h + 1e-6);

    Figure fixed;
    fixed.axes().quiver(x, y, u, v).relative_length(1.0);
    fixed.axes().x_axis().range(0.0, 3.0);
    fixed.axes().y_axis().range(0.0, 3.0);
    const Scene tight = fixed.build_scene();
    CHECK(arrows_of(tight).x < plot_of(tight).x);
}

TEST_CASE("quiver directions do not depend on the size of the vectors") {
    // The direction is taken from a small step along the vector. A step in
    // proportion to a huge or tiny vector used to overflow, or to vanish.
    const Frame frame;
    for (const double size : {1e-150, 1e-20, 1.0, 1e20, 1e149}) {
        QuiverSeries field(std::vector<double>{5.0}, std::vector<double>{5.0},
                           std::vector<double>{size}, std::vector<double>{size});
        field.max_length(20.0).heads(false);
        const std::vector<PathItem> paths = items<PathItem>(frame.draw(field));
        REQUIRE(paths.size() == 1u);
        REQUIRE(paths[0].subpaths.size() == 1u);
        const SubPath& shaft = paths[0].subpaths[0];
        CHECK(std::abs(shaft.segments[0].to.x - shaft.start.x - 20.0 / std::sqrt(2.0)) < 1e-6);
        CHECK(std::abs(shaft.start.y - shaft.segments[0].to.y - 20.0 / std::sqrt(2.0)) < 1e-6);
    }
}

TEST_CASE("quiver follows the missing-value policy") {
    const Frame frame;
    QuiverSeries field(std::vector<double>{1.0, 2.0}, std::vector<double>{1.0, 2.0},
                       std::vector<double>{1.0, kNaN}, std::vector<double>{1.0, 1.0});
    CHECK(!items<PathItem>(frame.draw(field)).empty());
    field.missing(MissingPolicy::Error);
    CHECK_THROWS_AS(frame.draw(field), Error);
    field.missing(MissingPolicy::Interpolate);
    CHECK_THROWS_AS(frame.draw(field), Error);
}

TEST_CASE("quiver heads point along the arrow and stay behind its tip") {
    const Frame frame;
    QuiverSeries field(std::vector<double>{5.0}, std::vector<double>{5.0},
                       std::vector<double>{-1.0}, std::vector<double>{0.0});
    field.max_length(20.0);
    const std::vector<PathItem> paths = items<PathItem>(frame.draw(field));
    REQUIRE(paths.size() == 2u);
    const SubPath& head = paths[1].subpaths[0];
    REQUIRE(head.segments.size() >= 2u);
    CHECK(near(head.start.x, 50.0));
    CHECK(near(head.segments[0].to.x, 55.0));
    CHECK(near(head.segments[1].to.x, 55.0));
    CHECK(near(head.segments[0].to.y + head.segments[1].to.y, 140.0));
    CHECK(near(paths[0].subpaths[0].segments[0].to.x, 55.0));
}

TEST_CASE("cells on a logarithmic axis meet midway as drawn") {
    // Between 1, 10 and 100 the edges are at the geometric middle: every cell
    // is as wide as its neighbour, and the middle one centred on its value.
    Scale x = Scale::log10(1.0, 100.0);
    Scale y = Scale::linear(0.0, 1.0);
    x.set_pixel_range(0.0, 200.0);
    y.set_pixel_range(100.0, 0.0);
    const std::vector<double> at{1.0, 10.0, 100.0}, row{0.5};
    const std::vector<Color> cells{colors::black, colors::white, colors::black};
    const Group group = draw_series(ColorGridSeries(at, row, cells, 1, 3), x, y,
                                    RectF{0.0, 0.0, 200.0, 100.0}, Theme::print());
    const std::vector<RectItem> drawn = items<RectItem>(group);
    REQUIRE(drawn.size() == 3u);
    CHECK(near(drawn[1].rect.x, 50.0));
    CHECK(near(drawn[2].rect.x, 150.0));

    // A figure's own range makes room for whole cells at both ends, which
    // means less than the smallest value and never zero.
    Figure figure;
    figure.axes().color_grid(at, row, cells, 1, 3);
    figure.axes().x_axis().log10();
    const Scene scene = figure.build_scene();
    std::vector<double> widths;
    for (const PlacedItem& placed : collect_items(scene.root))
        if (const auto* rect = std::get_if<RectItem>(placed.item))
            if (rect->style.fill == colors::black || rect->style.fill == colors::white)
                if (rect->rect.h > 100.0 && rect->rect.w < 0.5 * scene.width)
                    widths.push_back(rect->rect.w);
    REQUIRE(widths.size() == 3u);
    CHECK(std::abs(widths[2] - (widths[0] - 1.0)) < 1.5); // the seam pixel aside
}

TEST_CASE("draw_series refuses what its scales have no place for") {
    const std::vector<double> x{1.0, 2.0}, zero{0.0, 5.0};
    Scale across = Scale::linear(0.0, 3.0), log = Scale::log10(1.0, 10.0);
    across.set_pixel_range(0.0, 100.0);
    log.set_pixel_range(100.0, 0.0);
    const RectF plot{0.0, 0.0, 100.0, 100.0};
    CHECK_THROWS_AS(draw_series(LineSeries(x, zero), across, log, plot, Theme::print()), Error);
    CHECK_THROWS_AS(draw_series(ScatterSeries(x, zero), across, log, plot, Theme::print()), Error);
    // Passed as missing, the value leaves a gap.
    const std::vector<double> gap{kNaN, 5.0};
    CHECK(items<CircleItem>(draw_series(ScatterSeries(x, gap), across, log, plot, Theme::print()))
              .size() == 1u);

    Scale names = Scale::category({"b", "a"});
    names.set_pixel_range(0.0, 100.0);
    Scale up = Scale::linear(0.0, 10.0);
    up.set_pixel_range(100.0, 0.0);
    const std::vector<double> values{4.0, 8.0};
    const std::vector<RectItem> bars = items<RectItem>(draw_series(
        BarSeries({"a", "b"}, values), names, up, plot, Theme::print()));
    REQUIRE(bars.size() == 2u);
    CHECK(bars[0].rect.x > 50.0); // "a" is the second name of the scale
    CHECK(near(bars[0].rect.h, 40.0));
    CHECK_THROWS_AS(draw_series(BarSeries({"a", "c"}, values), names, up, plot, Theme::print()),
                    Error);
    CHECK_THROWS_AS(Scale::log10(0.0, 10.0), Error);
    CHECK_THROWS_AS(Scale::ln(-1.0, 10.0), Error);
    CHECK_THROWS_AS(Scale::log2(1.0, 0.0), Error);
}

TEST_CASE("clip_polyline takes corners, edges and coordinates without a number") {
    const RectF box{0.0, 0.0, 10.0, 10.0};
    // Through two corners: both are on the border.
    const auto corners = clip_polyline(std::vector<Point>{{-5.0, -5.0}, {15.0, 15.0}}, box);
    REQUIRE(corners.size() == 1u);
    CHECK(near(corners[0].front().x, 0.0));
    CHECK(near(corners[0].back().x, 10.0));
    // Along an edge.
    const auto edge = clip_polyline(std::vector<Point>{{-5.0, 10.0}, {15.0, 10.0}}, box);
    REQUIRE(edge.size() == 1u);
    CHECK(near(edge[0].front().x, 0.0));
    // A point that is none breaks the line; the parts on both sides stay.
    const auto broken = clip_polyline(
        std::vector<Point>{{1.0, 1.0}, {2.0, 2.0}, {kNaN, 3.0}, {4.0, 4.0}, {5.0, 5.0}}, box);
    REQUIRE(broken.size() == 2u);
    CHECK(broken[0].back().x == 2.0);
    CHECK(broken[1].front().x == 4.0);
    // Far outside on both sides: the crossing is still exact.
    const auto far = clip_polyline(std::vector<Point>{{-1e300, 5.0}, {1e300, 5.0}}, box);
    REQUIRE(far.size() == 1u);
    CHECK(near(far[0].front().x, 0.0));
    CHECK(near(far[0].back().x, 10.0));
}
