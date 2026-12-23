// ckplots — the extension points a host builds on
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/app_error.hpp>
#include <cworks/microtest.hpp>

#include <algorithm>
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#include <cdiagram/error.hpp>
#include <cdiagram/extension.hpp>
#include <cdiagram/render.hpp>
#include <cplot/axes.hpp>
#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/raster_image.hpp>
#include <cplot/svg.hpp>

namespace {

/// A diagram type of a host's own: `boxes N` draws N boxes in a row.
constexpr cdiagram::DiagramType kBoxes = cdiagram::DiagramType::FirstExtension;

struct BoxCount {
    int count = 0;
};

void register_boxes() {
    cdiagram::DiagramExtension boxes;
    boxes.entry = {kBoxes, cdiagram::DiagramFamily::Layout, "boxes", "boxes", "Boxes",
                   "A row of boxes.", "Testing extension types.", "boxes 3", "boxes 1", {}};
    boxes.aliases = {"box-row"};
    boxes.after = "block";
    boxes.options_type = typeid(BoxCount);
    boxes.render = [](std::string_view source, const cdiagram::RenderOptions& options) {
        int count = source.find('3') != std::string_view::npos ? 3 : 1;
        if (const auto* override_count = std::any_cast<BoxCount>(&options.extension_options))
            count = override_count->count;
        cplot::Scene scene;
        scene.width = 40.0 * count;
        scene.height = 40.0;
        return scene;
    };
    cdiagram::register_diagram_type(std::move(boxes));
}

/// A table of a host's own: columns of text by name.
struct TextTable {
    std::map<std::string, std::vector<std::string>> columns;
};

} // namespace

template <>
struct cplot::table_traits<TextTable> {
    static std::vector<double> numbers(const TextTable& table, const std::string& column) {
        std::vector<double> out;
        for (const std::string& cell : table.columns.at(column)) out.push_back(std::stod(cell));
        return out;
    }
    static std::vector<std::string> labels(const TextTable& table, const std::string& column) {
        return table.columns.at(column);
    }
    static bool categorical(const TextTable& table, const std::string& column) {
        const std::string& first = table.columns.at(column).front();
        return !first.empty() && (first.front() < '0' || first.front() > '9');
    }
};

TEST_CASE("an extension type classifies, joins the catalogue and renders") {
    register_boxes();
    CHECK(cdiagram::detect_type("boxes 3\n") == kBoxes);
    CHECK(cdiagram::detect_type("box-row\n") == kBoxes);
    CHECK_EQ(cdiagram::type_keyword(kBoxes), "boxes");
    // In its family, right after the entry it named.
    const auto& catalogue = cdiagram::catalogue();
    const auto at = std::find_if(catalogue.begin(), catalogue.end(),
                                 [](const cdiagram::CatalogEntry& e) { return e.name == "boxes"; });
    REQUIRE(at != catalogue.end());
    REQUIRE(at != catalogue.begin());
    CHECK_EQ((at - 1)->name, "block");
    CHECK_APPROX(cdiagram::render("boxes 3\n").width, 120.0);

    cdiagram::RenderOptions options;
    options.extension_options = BoxCount{5};
    CHECK_APPROX(cdiagram::render("boxes 3\n", options).width, 200.0);
    // A built-in type takes no extension options; the refusal names the
    // type they were made for.
    try {
        cdiagram::render("pie\n  \"A\" : 1\n", options);
        CHECK(false);
    } catch (const cdiagram::Error& error) {
        CHECK(std::string(error.what()).find("boxes diagrams only") != std::string::npos);
    }
    // Nor does an extension type take options of a type it did not declare.
    options.extension_options = std::string("five");
    CHECK_THROWS_AS(cdiagram::render("boxes 3\n", options), cdiagram::Error);
}

TEST_CASE("whatever a renderer throws, the caller gets an error of the library") {
    cdiagram::DiagramExtension faulty;
    constexpr auto kFaulty = static_cast<cdiagram::DiagramType>(static_cast<int>(kBoxes) + 7);
    faulty.entry = {kFaulty, cdiagram::DiagramFamily::Layout, "faulty", "faulty", "Faulty",
                    "Fails.", "Testing errors.", "faulty", "faulty", {}};
    faulty.render = [](std::string_view source, const cdiagram::RenderOptions&) -> cplot::Scene {
        if (source.find("memory") != std::string_view::npos) throw std::bad_alloc();
        if (source.find("number") != std::string_view::npos) throw 5;
        if (source.find("chart") != std::string_view::npos)
            throw cplot::Error(cworks::unsupported("a chart of this kind"));
        throw std::out_of_range("no such key");
    };
    cdiagram::register_diagram_type(std::move(faulty));
    for (const auto& [source, reason] : {std::pair{"faulty\n", "no such key"},
                                         std::pair{"faulty chart\n", "a chart of this kind"},
                                         std::pair{"faulty number\n", "fault in the program"},
                                         std::pair{"faulty memory\n", "not enough memory"}}) {
        std::string said;
        try {
            (void)cdiagram::render(source);
        } catch (const cdiagram::Error& error) {
            said = error.what();
        }
        CHECK(said.find(reason) != std::string::npos);
        const cworks::Diagnostics checked = cdiagram::check(source);  // promises not to throw
        REQUIRE(!checked.empty());
        CHECK(checked.back().severity == cworks::Diagnostic::Severity::Error);
        CHECK(checked.back().message.find(reason) != std::string::npos);
    }
    // The cause keeps its code, so that a program can still tell what went wrong.
    try {
        (void)cdiagram::render("faulty chart\n");
        CHECK(false);
    } catch (const cdiagram::Error& error) {
        REQUIRE(error.structured() != nullptr);
        CHECK(error.structured()->code == cworks::unsupported("").code);
    }
}

TEST_CASE("an extension type cannot take a built-in or a below-range type") {
    cdiagram::DiagramExtension taken;
    taken.entry = {static_cast<cdiagram::DiagramType>(65), cdiagram::DiagramFamily::Graph, "mine",
                   "pie", "Mine", "", "", "pie", "pie", {}};
    taken.render = [](std::string_view, const cdiagram::RenderOptions&) { return cplot::Scene{}; };
    CHECK_THROWS_AS(cdiagram::register_diagram_type(taken), cdiagram::Error);

    cdiagram::DiagramExtension low = taken;
    low.entry.type = cdiagram::DiagramType::Pie;
    low.entry.keyword = "mine";
    CHECK_THROWS_AS(cdiagram::register_diagram_type(low), cdiagram::Error);
}

TEST_CASE("a host table is chart data through table_traits") {
    TextTable table;
    table.columns["month"] = {"Jan", "Feb", "Mar"};
    table.columns["x"] = {"1", "2", "3"};
    table.columns["y"] = {"4", "5", "6"};
    cplot::Figure figure;
    auto& ax = figure.axes();
    ax.bar(table, "month", "y");
    ax.scatter(table, "x", "y");
    CHECK_EQ(ax.series_list().size(), 2u);
    CHECK(figure.to_svg().find(">Feb<") != std::string::npos);
}

TEST_CASE("SVG font embedding and pixel pictures need their hooks") {
    cplot::Scene scene;
    scene.width = 10.0;
    scene.height = 10.0;
    cplot::RasterImage pixels{1, 1, {255, 0, 0, 255}};
    cplot::ImageItem picture;
    picture.image = pixels;
    picture.dest = {0.0, 0.0, 10.0, 10.0};
    scene.root.add(std::move(picture));
    CHECK_THROWS_AS(cplot::SvgRenderer().render(scene), cplot::Error);

    cplot::set_svg_pixel_encoder([](const cplot::RasterImage&, const cworks::CancelToken*) {
        return std::string("PNG");
    });
    const std::string svg = cplot::SvgRenderer().render(scene);
    CHECK(svg.find("data:image/png;base64,UE5H") != std::string::npos);
    cplot::set_svg_pixel_encoder({});
}
