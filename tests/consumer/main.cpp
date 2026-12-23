// ckplots tests — a caller's program: one diagram and one chart
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cdiagram/render.hpp>
#include <cplot/cplot.hpp>

#include <cstdio>
#include <string>

int main() {
    const cplot::Scene scene = cdiagram::render("pie\n    \"Dogs\" : 5\n    \"Cats\" : 3");
    const std::string diagram = cplot::SvgRenderer().render(scene);

    cplot::Figure figure;
    figure.axes().bar({"a", "b"}, {1.0, 2.0});
    const std::string chart = figure.to_svg();

    const bool drawn = diagram.find("Dogs") != std::string::npos &&
                       chart.find("</svg>") != std::string::npos;
    std::printf("%s\n", drawn ? "ok" : "nothing drawn");
    return drawn ? 0 : 1;
}
