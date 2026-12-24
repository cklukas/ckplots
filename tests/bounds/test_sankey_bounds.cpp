// ckplots — large Sankey diagrams take work in proportion to their size
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include <cmath>
#include <cstddef>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>
#include <cworks/microtest.hpp>

#include "ribbon_stack.hpp"
#include "work_meter.hpp"

using namespace cplot;

namespace {

/// A diagram with about `flows` flows.
using Shape = std::function<SankeyChart(int flows)>;

SankeyChart into_one(int flows) {
    SankeyChart chart;
    chart.node("hub", "hub");
    for (int i = 0; i < flows; ++i) {
        const std::string id = "n" + std::to_string(i);
        chart.node(id, id).link(id, "hub", 1.0 + i % 3);
    }
    return chart;
}

SankeyChart through_one(int flows) {
    SankeyChart chart;
    chart.node("hub", "hub");
    for (int i = 0; i < flows / 2; ++i) {
        const std::string from = "a" + std::to_string(i), to = "b" + std::to_string(i);
        chart.node(from, from).node(to, to);
        chart.link(from, "hub", 1.0 + i % 3).link("hub", to, 1.0 + i % 4);
    }
    return chart;
}

/// Every node of one side with every one of the other.
SankeyChart each_with_each(int flows) {
    SankeyChart chart;
    const int side = static_cast<int>(std::sqrt(flows));
    for (int i = 0; i < side; ++i)
        for (const std::string name : {"a", "b"})
            chart.node(name + std::to_string(i), name + std::to_string(i));
    for (int i = 0; i < side; ++i)
        for (int j = 0; j < side; ++j)
            chart.link("a" + std::to_string(i), "b" + std::to_string(j), 1.0 + (i * 7 + j * 13) % 5);
    return chart;
}

SankeyChart one_after_another(int flows) {
    SankeyChart chart;
    for (int i = 0; i <= flows; ++i) chart.node("n" + std::to_string(i), "n" + std::to_string(i));
    for (int i = 0; i < flows; ++i)
        chart.link("n" + std::to_string(i), "n" + std::to_string(i + 1), 3.0);
    return chart;
}

double steps_to_draw(const SankeyChart& chart, double width, double height) {
    Figure figure;
    figure.size(width, height).sankey(chart);
    return ckplots_bounds::work_of([&] { (void)figure.build_scene(); }).megasteps;
}

} // namespace

TEST_CASE("bounds: twice the flows of a sankey diagram take about twice the work") {
    for (const Shape& shape : {Shape(into_one), Shape(through_one), Shape(each_with_each)}) {
        const double once = steps_to_draw(shape(5000), 800, 440);
        const double twice = steps_to_draw(shape(10000), 800, 440);
        CHECK(twice <= 2.6 * once + 1.0);
    }
}

TEST_CASE("bounds: the names of a sankey diagram are moved for a limited time") {
    // Thousands of nodes at the same height, on a canvas with room for all of
    // their names above each other: no order of looking at them is short.
    CHECK(steps_to_draw(one_after_another(8000), 800, 440) < 2500.0);
    CHECK(steps_to_draw(one_after_another(8000), 800, 100000) < 2500.0);
    CHECK(steps_to_draw(into_one(8000), 800, 100000) < 2500.0);
}

TEST_CASE("a stack of ribbons tells the same as adding up those above") {
    std::mt19937 random(7);
    const std::size_t few = detail::RibbonStack::kFew;
    for (const std::size_t count : {std::size_t{1}, std::size_t{2}, few, few + 1, few + 2, std::size_t{700}}) {
        detail::RibbonStack stack;
        std::vector<double> heights, ends;
        // Whole numbers, whose sums are exact; few different ends, so that many
        // are at the same height.
        const auto end = [&] { return static_cast<double>(random() % (count / 2 + 2)); };
        for (std::size_t i = 0; i < count; ++i) {
            heights.push_back(1.0 + static_cast<double>(random() % 1000));
            ends.push_back(end());
            stack.add(heights.back(), ends.back());
        }
        std::size_t wrong = 0;
        for (int round = 0; round < 4; ++round) {
            for (std::size_t i = 0; i < count; ++i) {
                double above = 0.0;
                for (std::size_t k = 0; k < count; ++k)
                    if (ends[k] < ends[i] || (ends[k] == ends[i] && k < i)) above += heights[k];
                wrong += stack.above(i) != above ? 1 : 0;
            }
            for (std::size_t moves = 0; moves < count; ++moves) {
                const std::size_t i = random() % count;
                ends[i] = end();
                stack.move(i, ends[i]);
            }
        }
        CHECK_EQ(wrong, 0u);
    }
}
