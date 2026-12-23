// ckplots examples — the gallery: every chart of the README and of docs/
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
//   ckplots_gallery DIR           write each chart to DIR, light and dark
//   ckplots_gallery --check DIR   compare DIR with what would be written
//
// Also two diagrams from text, for the README.
//
// The pictures are committed, so the README can show them, and the test suite
// runs the check: a change of a picture is a change to look at. The code
// between the [name] and [/name] marks is what docs/charts.md prints beside
// the picture; a test holds the two together.
//
// All numbers are made up for the pictures.
#include <cdiagram/render.hpp>
#include <cplot/cplot.hpp>

#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

using namespace cplot;

namespace {

// -- numbers for the pictures --------------------------------------------------

/// `count` numbers from `first` on, `step` apart.
std::vector<double> sequence(double first, double step, int count) {
    std::vector<double> out;
    for (int i = 0; i < count; ++i) out.push_back(first + step * i);
    return out;
}

/// `count` numbers that scatter like a sample around `mean`. A fixed recipe,
/// so that the pictures are the same on every machine.
std::vector<double> sample(int count, double mean, double spread, unsigned seed) {
    std::vector<double> out;
    unsigned state = seed;
    for (int i = 0; i < count; ++i) {
        double sum = 0.0;
        for (int k = 0; k < 6; ++k) {
            state = state * 1664525u + 1013904223u;
            sum += static_cast<double>(state >> 8) / 16777216.0;
        }
        out.push_back(mean + spread * (sum - 3.0) * 1.4142);
    }
    return out;
}

// -- the charts ----------------------------------------------------------------

void line(Figure& figure) {
    // [line]
    const std::vector<double> hour{0, 3, 6, 9, 12, 15, 18, 21, 24};
    Axes& ax = figure.axes();
    ax.title("Temperature over a day").x_label("hour").y_label("temperature").legend(LegendPosition::Bottom);
    ax.y_axis().unit("\u00B0C");
    ax.line(hour, std::vector<double>{11, 9, 10, 15, 20, 23, 21, 16, 12}).label("valley").marker(Marker::Circle);
    ax.line(hour, std::vector<double>{6, 5, 5, 8, 12, 14, 12, 9, 7}).label("ridge").dash("6 4");
    // [/line]
}

void scatter(Figure& figure) {
    // [scatter]
    const std::vector<double> length = sample(60, 40, 9, 7);
    std::vector<double> weight = sample(60, 0, 3, 99);
    for (std::size_t i = 0; i < length.size(); ++i) weight[i] += 0.8 * length[i] - 6;
    Axes& ax = figure.axes();
    ax.title("Length and weight").x_label("length in cm").y_label("weight in g");
    ax.scatter(length, weight).trendline(FitKind::Linear).label("samples").trend_label();
    // [/scatter]
}

void point_labels(Figure& figure) {
    // [point-labels]
    Axes& ax = figure.axes();
    ax.title("Speed and memory").x_label("memory in MB").y_label("requests per second");
    ax.scatter({2, 5, 6, 30, 34, 140, 700}, {90, 320, 300, 900, 870, 1500, 1650})
        .point_labels({"tiny", "small", "small, old", "medium", "medium, old", "large", "huge"});
    ax.x_axis().log10();
    // [/point-labels]
}

void bar(Figure& figure) {
    // [bar]
    const std::vector<std::string> quarter{"Q1", "Q2", "Q3", "Q4"};
    Axes& ax = figure.axes();
    ax.title("Rainfall").y_label("mm").legend(LegendPosition::Bottom);
    ax.bar(quarter, std::vector<double>{182, 210, 164, 231}).label("coast").value_labels();
    ax.bar(quarter, std::vector<double>{94, 121, 138, 102}).label("inland").value_labels();
    // [/bar]
}

void stacked_bar(Figure& figure) {
    // [stacked-bar]
    Axes& ax = figure.axes();
    ax.title("Energy by source").y_label("GWh").legend(LegendPosition::Right);
    ax.bar({"2021", "2022", "2023", "2024"}, {40, 38, 33, 29}).label("gas").stacked();
    ax.bar({"2021", "2022", "2023", "2024"}, {22, 27, 31, 36}).label("wind").stacked();
    // Values are placed by name, in whatever order a series lists them.
    ax.bar({"2024", "2023", "2022", "2021"}, {21, 16, 11, 8}).label("solar").stacked();
    // [/stacked-bar]
}

void horizontal_bar(Figure& figure) {
    // [horizontal-bar]
    Axes& ax = figure.axes();
    ax.title("Time per step").x_label("seconds");
    ax.barh({"read", "parse", "layout", "draw"}, std::vector<double>{1.8, 3.1, 7.4, 2.2})
        .value_labels()
        .value_error(std::vector<double>{0.2, 0.3, 0.9, 0.3});
    // [/horizontal-bar]
}

void area(Figure& figure) {
    // [area]
    const std::vector<double> week = sequence(1, 1, 8);
    Axes& ax = figure.axes();
    ax.title("Visitors").x_label("week").legend(LegendPosition::Bottom);
    ax.area(week, std::vector<double>{3, 4, 6, 5, 7, 9, 8, 10}).stacked().label("museum");
    ax.area(week, std::vector<double>{2, 2, 3, 5, 6, 6, 7, 9}).stacked().label("garden");
    // [/area]
}

void step(Figure& figure) {
    // [step]
    Axes& ax = figure.axes();
    ax.title("Machines in use").x_label("hour");
    ax.step(sequence(0, 1, 10), std::vector<double>{1, 1, 3, 4, 4, 2, 5, 5, 3, 1}).marker(Marker::Circle);
    // [/step]
}

void error_bars(Figure& figure) {
    // [error-bars]
    const std::vector<double> dose{1, 2, 3, 4, 5};
    Axes& ax = figure.axes();
    ax.title("Response").x_label("dose").y_label("signal").legend(LegendPosition::BottomRight);
    ax.line(dose, std::vector<double>{1.1, 2.3, 2.9, 4.2, 4.6})
        .y_error(std::vector<double>{0.2, 0.3, 0.25, 0.4, 0.3})
        .label("measured");
    ax.line(dose, std::vector<double>{1.0, 1.9, 2.8, 3.7, 4.6})
        .band(std::vector<double>{0.7, 1.5, 2.3, 3.1, 3.9}, std::vector<double>{1.3, 2.3, 3.3, 4.3, 5.3})
        .label("model");
    // [/error-bars]
}

void histogram(Figure& figure) {
    // [histogram]
    Axes& ax = figure.axes();
    ax.title("Reaction times").x_label("milliseconds").y_label("trials");
    ax.histogram(sample(400, 310, 45, 3)).bin_width(20);
    // [/histogram]
}

void density(Figure& figure) {
    // [density]
    Axes& ax = figure.axes();
    ax.title("Two groups").legend(LegendPosition::TopRight);
    ax.density(sample(200, 20, 3, 5)).label("first");
    ax.density(sample(200, 27, 4, 8)).label("second");
    // [/density]
}

void box(Figure& figure) {
    // [box]
    Axes& ax = figure.axes();
    ax.title("Yield by field");
    ax.boxplot({"north", "east", "south"},
               {sample(40, 50, 6, 1), sample(40, 58, 9, 2), sample(40, 46, 4, 3)});
    // [/box]
}

void violin(Figure& figure) {
    // [violin]
    Axes& ax = figure.axes();
    ax.title("Yield by field");
    ax.violin({"north", "east", "south"},
              {sample(80, 50, 6, 1), sample(80, 58, 9, 2), sample(80, 46, 4, 3)});
    // [/violin]
}

void heatmap(Figure& figure) {
    // [heatmap]
    Axes& ax = figure.axes();
    ax.title("Load by day and hour");
    ax.heatmap({"Mon", "Tue", "Wed", "Thu", "Fri"}, {"night", "morning", "noon", "evening"},
               {2, 3, 3, 4, 6, 21, 24, 22, 25, 19, 38, 41, 40, 44, 30, 17, 15, 18, 20, 33}, 4, 5)
        .cell_labels()
        .colorbar();
    // [/heatmap]
}

void contour(Figure& figure) {
    // [contour]
    const std::vector<double> at = sequence(-2, 0.25, 17);
    std::vector<double> height;
    for (const double y : at)
        for (const double x : at) height.push_back(x * x - y * y + 0.5 * x * y);
    Axes& ax = figure.axes();
    ax.title("A saddle");
    ax.contour(at, at, height, at.size(), at.size()).level_count(10).colorbar();
    // [/contour]
}

void quiver(Figure& figure) {
    // [quiver]
    std::vector<double> x, y, u, v;
    for (double row = -3; row <= 3; ++row)
        for (double column = -4; column <= 4; ++column) {
            x.push_back(column);
            y.push_back(row);
            u.push_back(-row);
            v.push_back(column);
        }
    Axes& ax = figure.axes();
    ax.title("A turning flow");
    ax.quiver(x, y, u, v);
    // [/quiver]
}

void color_grid(Figure& figure) {
    // [color-grid]
    const std::vector<double> x = sequence(0, 1, 12), y = sequence(0, 1, 6);
    std::vector<Color> cells;
    for (int row = 0; row < 6; ++row)
        for (int column = 0; column < 12; ++column)
            cells.push_back(lerp(Color::rgb(0x1B7F79), Color::rgb(0xF2A541), (row * column) / 55.0));
    Axes& ax = figure.axes();
    ax.title("Cells in given colours");
    ax.color_grid(x, y, cells, 6, 12);
    // [/color-grid]
}

void bubble(Figure& figure) {
    // [bubble]
    Axes& ax = figure.axes();
    ax.title("Towns").x_label("distance in km").y_label("rent");
    ax.bubble({4, 9, 15, 22, 31}, {14.5, 12.0, 11.2, 9.0, 7.5}, {60, 22, 35, 12, 8})
        .point_labels({"Ash", "Birch", "Cedar", "Elm", "Fir"});
    // [/bubble]
}

void candlestick(Figure& figure) {
    // [candlestick]
    const std::vector<double> day = sequence(1, 1, 8);
    Axes& ax = figure.axes();
    ax.title("Price").x_label("day");
    ax.candlestick(day, std::vector<double>{20, 22, 21, 24, 26, 25, 23, 24},
                   std::vector<double>{23, 23, 25, 27, 27, 26, 25, 28},
                   std::vector<double>{19, 20, 20, 23, 24, 22, 22, 23},
                   std::vector<double>{22, 21, 24, 26, 25, 23, 24, 27});
    // [/candlestick]
}

void waterfall(Figure& figure) {
    // [waterfall]
    Axes& ax = figure.axes();
    ax.title("From budget to result");
    ax.waterfall({"budget", "sales", "material", "travel", "result"}, {120, 45, -38, -12, 115})
        .total(4)
        .value_labels();
    // [/waterfall]
}

void lollipop(Figure& figure) {
    // [lollipop]
    Axes& ax = figure.axes();
    ax.title("Books read");
    ax.lollipop({"Ada", "Ben", "Cleo", "Dan", "Eve"}, {12, 7, 15, 4, 9});
    // [/lollipop]
}

void dumbbell(Figure& figure) {
    // [dumbbell]
    Axes& ax = figure.axes();
    ax.title("Before and after").x_label("minutes");
    ax.dumbbell({"build", "test", "deploy"}, std::vector<double>{14, 22, 9},
                std::vector<double>{6, 15, 4})
        .horizontal();
    // [/dumbbell]
}

void pie(Figure& figure) {
    // [pie]
    Axes& ax = figure.axes();
    ax.title("Land use").legend(LegendPosition::Right);
    ax.pie({"forest", "fields", "towns", "water"}, {42, 31, 18, 9}).slice_labels(PieLabelMode::Percent);
    // [/pie]
}

void doughnut(Figure& figure) {
    // [doughnut]
    Axes& ax = figure.axes();
    ax.title("Land use").legend(LegendPosition::Labeled);
    ax.doughnut({"forest", "fields", "towns", "water"}, {42, 31, 18, 9});
    // [/doughnut]
}

void radar(Figure& figure) {
    // [radar]
    Axes& ax = figure.axes();
    ax.title("Two bicycles").legend(LegendPosition::Bottom);
    ax.radar({"speed", "comfort", "weight", "price", "range"}, {8, 4, 7, 5, 6}).label("road");
    ax.radar({"speed", "comfort", "weight", "price", "range"}, {5, 8, 4, 6, 9}).label("touring");
    // [/radar]
}

void polar(Figure& figure) {
    // [polar]
    std::vector<double> angle, distance;
    for (int degree = 0; degree <= 360; degree += 4) {
        angle.push_back(degree);
        distance.push_back(2.0 + (degree % 120 < 60 ? degree % 60 : 60 - degree % 60) / 40.0);
    }
    Axes& ax = figure.axes();
    ax.title("Reach by direction");
    ax.polar(angle, distance).degrees().close().fill();
    // [/polar]
}

void log_scale(Figure& figure) {
    // [log-scale]
    Axes& ax = figure.axes();
    ax.title("Growth").x_label("day").y_label("cells").legend(LegendPosition::TopLeft);
    ax.line(sequence(0, 1, 9), std::vector<double>{1e2, 3e2, 1e3, 4e3, 2e4, 7e4, 3e5, 6e5, 9e5})
        .marker(Marker::Circle)
        .label("culture");
    ax.y_axis().log10();
    ax.hline(1e6, "capacity");
    // [/log-scale]
}

void dates(Figure& figure) {
    // [dates]
    // Seconds since 1970, one value every 30 days.
    const std::vector<double> time = sequence(1704067200, 30 * 86400.0, 12);
    Axes& ax = figure.axes();
    ax.title("Water level").y_label("m");
    ax.line(time, std::vector<double>{3.1, 3.4, 3.9, 3.6, 3.0, 2.4, 1.9, 1.7, 2.0, 2.5, 2.9, 3.2});
    ax.x_axis().datetime();
    // [/dates]
}

void two_axes(Figure& figure) {
    // [two-axes]
    const std::vector<std::string> month{"Jan", "Mar", "May", "Jul", "Sep", "Nov"};
    Axes& ax = figure.axes();
    ax.title("Rain and temperature").legend(LegendPosition::Bottom);
    ax.bar(month, std::vector<double>{58, 47, 62, 71, 55, 66}).label("rain");
    ax.line(month, std::vector<double>{1, 6, 14, 19, 14, 5}).label("temperature").on_y2();
    ax.y_axis().label("mm");
    ax.y2_axis().label("\u00B0C");
    // [/two-axes]
}

void subplots(Figure& figure) {
    // [subplots]
    figure.subplots(1, 2);
    figure.axes(0, 0).title("Counts").bar({"a", "b", "c"}, {4, 7, 5});
    figure.axes(0, 1).title("Shares").pie({"a", "b", "c"}, {4, 7, 5});
    // [/subplots]
}

void sankey(Figure& figure) {
    // [sankey]
    SankeyChart chart;
    chart.title = "Where the water goes";
    chart.node("well", "well").node("rain", "rain").node("tank", "tank");
    chart.node("house", "house").node("garden", "garden").node("loss", "loss");
    chart.link("well", "tank", 50).link("rain", "tank", 30);
    chart.link("tank", "house", 45).link("tank", "garden", 28).link("tank", "loss", 7);
    figure.sankey(chart);
    // [/sankey]
}

void treemap(Figure& figure) {
    // [treemap]
    TreemapChart chart;
    chart.title = "Disk use";
    chart.roots = {{"photos", "photos", 52.0, {}, {}},
                   {"music", "music", 23.0, {}, {}},
                   {"work", "work", {}, {}, {{"docs", "documents", 9.0, {}, {}}, {"code", "code", 14.0, {}, {}}}},
                   {"other", "other", 6.0, {}, {}}};
    figure.treemap(chart);
    // [/treemap]
}

void quadrant(Figure& figure) {
    // [quadrant]
    QuadrantChart chart;
    chart.title = "What to do first";
    chart.x_axis = {"little work", "much work"};
    chart.y_axis = {"small gain", "large gain"};
    chart.quadrants = {"plan", "do now", "maybe", "leave"};
    chart.point("a", "search", 0.25, 0.8).point("b", "new layout", 0.8, 0.7).point("c", "icons", 0.3, 0.3);
    figure.quadrant(chart);
    // [/quadrant]
}

void calendar(Figure& figure) {
    // [calendar]
    CalendarChart chart;
    chart.title = "Steps per day";
    for (int day = 0; day < 366; ++day) // days since 1970; 19723 is 1 January 2024
        chart.day(19723 + day, 4000 + 40 * (day % 90) + (day % 7 == 5 ? 5000 : 0));
    figure.calendar(chart);
    // [/calendar]
}

void gauge(Figure& figure) {
    // [gauge]
    GaugeChart chart;
    chart.title = "Tank";
    chart.gauge("filled", 72.5);
    chart.unit = " %";
    chart.bands = {{0, 20, Color::rgb(0xC0392B), "low"},
                   {20, 60, Color::rgb(0xF2A541), "fair"},
                   {60, 100, Color::rgb(0x2E8B57), "good"}};
    figure.gauge(chart);
    // [/gauge]
}

void table_heatmap(Figure& figure) {
    // [table-heatmap]
    TableHeatmapChart chart;
    chart.title = "Tests passed";
    chart.columns = {"parser", "layout", "text", "export"};
    const auto part = [](double value) { return TableHeatmapCell::measured(value); };
    chart.rows.push_back({"1", "release", {part(1.0), part(0.97), part(0.92), part(0.88)}, {}});
    chart.rows.push_back({"2", "candidate", {part(0.99), part(0.71), TableHeatmapCell::failed(), part(0.64)}, {}});
    chart.rows.push_back({"3", "draft", {part(0.58), part(0.33), part(0.41), TableHeatmapCell::empty()}, {}});
    chart.value_format.style = TableHeatmapValueStyle::Percent;
    figure.table_heatmap(chart);
    // [/table-heatmap]
}

// -- the diagrams ----------------------------------------------------------------

constexpr const char* kFlowchart = R"(flowchart LR
    A([Letter arrives]) --> B{Known sender?}
    B -->|yes| C[Read it]
    B -->|no| D[Ask a friend]
    D --> C
    C --> E[(Archive)]
)";

constexpr const char* kSequence = R"(sequenceDiagram
    participant R as Reader
    participant L as Library
    R->>L: Is the book there?
    alt on the shelf
        L-->>R: Yes, take it
    else lent
        L-->>R: Back on Monday
    end
)";

// -- writing and checking --------------------------------------------------------

struct Example {
    const char* name;
    void (*draw)(Figure&) = nullptr; ///< a chart
    double width = 440.0;
    double height = 300.0;
    const char* source = nullptr; ///< a diagram, which has a size of its own
};

constexpr Example kExamples[] = {
    {"line", line},
    {"scatter", scatter},
    {"point-labels", point_labels},
    {"bar", bar},
    {"stacked-bar", stacked_bar},
    {"horizontal-bar", horizontal_bar},
    {"area", area},
    {"step", step},
    {"error-bars", error_bars},
    {"histogram", histogram},
    {"density", density},
    {"box", box},
    {"violin", violin},
    {"heatmap", heatmap},
    {"contour", contour},
    {"quiver", quiver},
    {"color-grid", color_grid},
    {"bubble", bubble},
    {"candlestick", candlestick},
    {"waterfall", waterfall},
    {"lollipop", lollipop},
    {"dumbbell", dumbbell},
    {"pie", pie},
    {"doughnut", doughnut},
    {"radar", radar},
    {"polar", polar},
    {"log-scale", log_scale},
    {"dates", dates},
    {"two-axes", two_axes},
    {"subplots", subplots},
    {"sankey", sankey},
    {"treemap", treemap},
    {"quadrant", quadrant, 440.0, 400.0},
    {"calendar", calendar, 760.0, 180.0},
    {"gauge", gauge, 300.0, 220.0},
    {"table-heatmap", table_heatmap, 480.0, 200.0},
    {"flowchart", nullptr, 0.0, 0.0, kFlowchart},
    {"sequence", nullptr, 0.0, 0.0, kSequence},
};

std::string render(const Example& example, bool dark) {
    if (example.source != nullptr) {
        cdiagram::RenderOptions options;
        options.mode = dark ? cdiagram::ThemeMode::Dark : cdiagram::ThemeMode::Light;
        return SvgRenderer().render(cdiagram::render(example.source, options));
    }
    const Theme theme = dark ? Theme::dark() : Theme::print();
    Figure figure;
    figure.size(example.width, example.height).theme(theme);
    figure.alt_text(std::string("Example chart: ") + example.name);
    example.draw(figure);
    return figure.to_svg();
}

std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

int run(bool check, const std::filesystem::path& directory) {
    int different = 0;
    if (!check) std::filesystem::create_directories(directory);
    for (const Example& example : kExamples) {
        for (const bool dark : {false, true}) {
            const std::filesystem::path path =
                directory / (std::string(example.name) + (dark ? "-dark.svg" : "-light.svg"));
            const std::string svg = render(example, dark);
            if (check) {
                if (read(path) == svg) continue;
                std::fprintf(stderr, "%s is not what ckplots_gallery draws now\n",
                             path.string().c_str());
                ++different;
            } else {
                std::ofstream out(path, std::ios::binary);
                out << svg;
                if (!out.flush()) {
                    std::fprintf(stderr, "cannot write %s\n", path.string().c_str());
                    return 1;
                }
            }
        }
    }
    if (different > 0)
        std::fprintf(stderr, "%d pictures differ. Look at the new ones (ckplots_gallery DIR) and "
                             "commit them if the change is intended.\n",
                     different);
    return different > 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    const bool check = argc == 3 && std::string(argv[1]) == "--check";
    if (argc != 2 && !check) {
        std::fprintf(stderr, "usage: ckplots_gallery DIR | ckplots_gallery --check DIR\n");
        return 2;
    }
    try {
        return run(check, argv[argc - 1]);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ckplots_gallery: %s\n", error.what());
        return 1;
    }
}
