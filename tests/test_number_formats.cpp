// ckplots cplot — number formats: one conversion, checked, never handed on
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>
#include <cplot/ticks.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "chart_probe.hpp"

using namespace cplot;
using cplot::detail::format_value;
using cplot::detail::format_with;
using cplot::detail::value_labels;

namespace {

std::string refusal(const std::string& format) {
    try {
        (void)format_with(format, 1.5);
    } catch (const Error& error) {
        return error.what();
    }
    return "accepted";
}

bool mentions(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("number formats: printf, brace and compact forms write the number") {
    CHECK(format_with("%.1f", 1234.56) == "1234.6");
    CHECK(format_with("$%.2f", 3.5) == "$3.50");
    CHECK(format_with("%.0f%%", 42.0) == "42%");
    CHECK(format_with("{:.1f} km", 1.25) == "1.2 km"); // ties to even, as printf
    CHECK(format_with("{}", 1234.56) == "1234.56");
    CHECK(format_with("%d", 1234.56) == "1235");
    CHECK(format_with("%+.1e", 1234.0) == "+1.2e+03");
    CHECK(format_with("%06.1f", -3.14159) == "-003.1");
    CHECK(format_with("%lf", 0.5) == "0.500000");
    CHECK(format_with("compact", 1200.0) == "1.2k");
}

TEST_CASE("number formats: anything but one numeric conversion is refused by name") {
    // Each of these reads an argument that was never passed, writes to memory,
    // or never ends when it reaches the C library's printf.
    CHECK(mentions(refusal("%s%f"), "'s' does not write a number"));
    CHECK(mentions(refusal("%s"), "'s' does not write a number"));
    CHECK(mentions(refusal("%n%g"), "'n' does not write a number"));
    CHECK(mentions(refusal("%*.*g"), "'*' takes a width or precision from an argument"));
    CHECK(mentions(refusal("%.*f"), "'*' takes a width or precision from an argument"));
    CHECK(mentions(refusal("%500000000.9f"), "above the limit"));
    CHECK(mentions(refusal("%.999999999f"), "above the limit"));
    CHECK(mentions(refusal("%99999999999999999999f"), "above the limit"));
    CHECK(mentions(refusal("%f %f"), "number format"));
    CHECK(mentions(refusal("{:.1f"), "never closed"));
    CHECK(mentions(refusal("%"), "number format"));
    CHECK(mentions(refusal("plain text"), "no place for the number"));
    for (const char* format : {"%s%f", "%p", "%c", "%n", "%*.*g", "%1$f", "%hhn", "{:s}", "{0}{1}",
                               "%.1f %s", "{:.1f} {}"})
        CHECK(refusal(format) != "accepted");
    // Beside a brace field a percent sign is text, as in "42.0 %".
    CHECK(format_with("{:.1f} %", 42.0) == "42.0 %");
    CHECK(format_with("{:.1f} %d", 42.0) == "42.0 %d");
}

TEST_CASE("number formats: a chart passes the refusal on") {
    const std::vector<double> x{1.0, 2.0}, y{1.0, 2.0};
    Figure figure;
    figure.axes().line(x, y);
    figure.axes().y_axis().tick_format("%s%f");
    CHECK_THROWS_AS(figure.to_svg(), Error);

    Figure gauge;
    GaugeChart dial;
    dial.gauge("speed", 5.0).value_format = "%*.*g";
    gauge.gauge(dial);
    CHECK_THROWS_AS(gauge.to_svg(), Error);

    Figure heat;
    heat.axes().heatmap({"a"}, {"b"}, {1.0}, 1, 1).cell_labels(true).value_format("%n");
    CHECK_THROWS_AS(heat.to_svg(), Error);
}

TEST_CASE("number formats: extreme numbers stay bounded") {
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(format_with("%.2f", 1e300).size() < 400u);
    CHECK(format_with("%d", 1e300).size() < 400u);
    CHECK(format_with("%d", -1e19) == "-10000000000000000000");
    CHECK(!format_with("%.2f", inf).empty());
    CHECK(!format_with("%.2f", std::nan("")).empty());
    CHECK(format_with("%.1f", -0.01) == "0.0");
}

TEST_CASE("value labels keep the digits of the value") {
    CHECK(format_value(0.5) == "0.5");
    CHECK(format_value(12.5) == "12.5");
    CHECK(format_value(0.25) == "0.25");
    CHECK(format_value(-0.0) == "0");
    CHECK(format_value(1234567.0) == "1234567");
    CHECK(format_value(1e-7) == "1e-07");
    CHECK(value_labels({0.25, 0.5, 1.0}) == (std::vector<std::string>{"0.25", "0.5", "1"}));
    // Close values get the digits that tell them apart.
    const std::vector<std::string> close = value_labels({1000001.0, 1000002.0});
    CHECK(close == (std::vector<std::string>{"1000001", "1000002"}));

    // On a chart: bars labelled with their values, and a colour bar's ends.
    Figure figure;
    figure.axes().bar({"a", "b"}, {0.5, 12.5}).value_labels(true);
    const Scene bars = figure.build_scene();
    CHECK(chart_test::shows(bars, "0.5"));
    CHECK(chart_test::shows(bars, "12.5"));
    Figure heat;
    heat.axes().heatmap({"a", "b"}, {"r"}, {0.25, 0.75}, 1, 2).colorbar(true);
    const Scene cells = heat.build_scene();
    CHECK(chart_test::shows(cells, "0.25"));
    CHECK(chart_test::shows(cells, "0.75"));
}

TEST_CASE("fixed ticks are labelled with their own values") {
    Figure figure;
    figure.axes().line({0.0, 1.0}, {0.0, 1.0});
    figure.axes().y_axis().ticks({0.0, 0.25, 0.5, std::nan("")});
    const Scene scene = figure.build_scene();
    CHECK(chart_test::shows(scene, "0.25"));
    CHECK(!chart_test::shows(scene, "nan"));
}
