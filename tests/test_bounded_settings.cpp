// ckplots cdiagram — settings and statements at the edge of what can be drawn
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <string>
#include <utility>
#include <vector>

#include <cplot/svg.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"

namespace {

struct Drawn {
    cplot::Scene scene;
    std::string notes;
};

Drawn draw(const std::string& source) {
    cworks::Diagnostics said;
    cdiagram::RenderOptions options;
    options.diagnostics = &said;
    Drawn out{cdiagram::render(source, options), {}};
    for (const cworks::Diagnostic& one : said) out.notes += one.message + "\n";
    return out;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string configured(const std::string& type, const std::string& settings, const std::string& body) {
    return "---\nconfig:\n  " + type + ": {" + settings + "}\n---\n" + body;
}

} // namespace

TEST_CASE("a size beyond what a picture can have is reported and not used") {
    const std::string sequence = "sequenceDiagram\nA->>B: hi\n";
    const std::string packet = "packet-beta\n0-7: \"a\"\n";
    const double plain_sequence = draw(sequence).scene.width, plain_packet = draw(packet).scene.width;
    for (const char* size : {"1e300", "10001", "-1", "inf", "nan"}) {
        for (const char* key : {"actorMargin", "width", "height"}) {
            const Drawn drawn = draw(configured("sequence", std::string(key) + ": " + size, sequence));
            CHECK(has(drawn.notes, key));
            CHECK_EQ(drawn.scene.width, plain_sequence);
        }
        for (const char* key : {"bitWidth", "rowHeight"}) {
            const Drawn drawn = draw(configured("packet", std::string(key) + ": " + size, packet));
            CHECK(has(drawn.notes, key));
            CHECK_EQ(drawn.scene.width, plain_packet);
        }
    }
    CHECK(has(draw(configured("packet", "bitWidth: 1e300", packet)).notes, "it has to lie between 0 and 10000 px"));
    const Drawn wide = draw(configured("sequence", "actorMargin: 10000", sequence));
    CHECK(wide.notes.empty());
    CHECK(wide.scene.width > 10000.0);
    for (const char* size : {"1e9", "100001", "inf"}) {
        const Drawn drawn = draw(configured("sankey", std::string("width: ") + size, "sankey-beta\nA,B,10\n"));
        CHECK(has(drawn.notes, "width"));
        CHECK_EQ(drawn.scene.width, 800.0);
    }
    CHECK_EQ(draw(configured("sankey", "width: 100000", "sankey-beta\nA,B,10\n")).scene.width, 100000.0);
}

TEST_CASE("a point of a quadrant chart has a size that can be drawn") {
    const std::string chart = "quadrantChart\nA: [0.3, 0.6] ";
    for (const char* style : {"radius: 1e9", "radius: 251", "stroke-width: 1e300px", "stroke-width: -2px"})
        CHECK(has(draw(chart + style + "\n").notes, "it lies between 0 and"));
    CHECK(draw(chart + "radius: 250, stroke-width: 100px\n").notes.empty());
}

TEST_CASE("a placement block of a version there cannot be is reported") {
    const std::string body = "\n  objects:\n    A: {pin: {x: 40, y: 40}}\n---\nflowchart TD\nA --> B\n";
    for (const char* version : {"1e300", "3e9", "nan", "-1", "0", "1.5", "inf", "one"})
        CHECK(has(draw("---\nplacement:\n  version: " + std::string(version) + body).notes,
                  "'version' has to be a whole number"));
    CHECK(draw("---\nplacement:\n  version: 1" + body).notes.empty());
    CHECK(has(draw("---\nplacement:\n  version: 2" + body).notes, "written by a newer version"));
}

TEST_CASE("a pin far outside of any picture is reported") {
    for (const auto& [at, note] : {std::pair{"x: 1e300, y: 0", "'A' has a pin more than 100000 px away"},
                                   std::pair{"x: 0, y: -100001", "'A' has a pin more than 100000 px away"},
                                   std::pair{"x: inf, y: 0", "'A' has a pin without numeric x and y"},
                                   std::pair{"x: nan, y: 0", "'A' has a pin without numeric x and y"}}) {
        const Drawn drawn = draw("---\nplacement:\n  version: 1\n  objects:\n    A: {pin: {" + std::string(at) +
                                 "}}\n---\nflowchart TD\nA --> B\n");
        CHECK(has(drawn.notes, note));
        CHECK(drawn.scene.width < 1000.0);
    }
}

TEST_CASE("nodes aligned to one another in a row all move, whatever the order they are written in") {
    const std::string nodes = "---\nflowchart TD\nA --> B\nA --> C\nA --> D\nA --> E\n";
    const auto centers = [&](const std::string& align) {
        cworks::Diagnostics said;
        std::vector<cdiagram::DrawnRegion> regions;
        cdiagram::RenderOptions options;
        options.diagnostics = &said;
        options.regions = &regions;
        (void)cdiagram::render("---\nplacement:\n  version: 1\n  objects:\n" + align + nodes, options);
        std::string notes, out;
        for (const cworks::Diagnostic& one : said) notes += one.message + "\n";
        for (const cdiagram::DrawnRegion& r : regions)
            if (r.role == 0) out += r.key + std::to_string(r.bounds.x + r.bounds.w / 2.0) + " ";
        return std::pair(out, notes);
    };
    const auto [forward, none] = centers("    B: {align: {to: C, axis: x}}\n    C: {align: {to: D, axis: x}}\n"
                                         "    D: {align: {to: E, axis: x}}\n");
    const auto [backward, neither] = centers("    D: {align: {to: E, axis: x}}\n    C: {align: {to: D, axis: x}}\n"
                                             "    B: {align: {to: C, axis: x}}\n");
    CHECK_EQ(forward, backward);
    CHECK(none.empty() && neither.empty());
    // B leads into a circle of C and D; E stands by itself.
    const auto [part, circular] = centers("    B: {align: {to: C, axis: x}}\n    C: {align: {to: D, axis: x}}\n"
                                          "    D: {align: {to: C, axis: x}}\n    E: {align: {to: A, axis: x}}\n");
    for (const char* name : {"'B'", "'C'", "'D'"}) CHECK(has(circular, std::string(name) + " is part of a circular alignment"));
    CHECK(!has(circular, "'E'"));
    CHECK(part != forward);
}

TEST_CASE("zenuml: an object goes by the name it is assigned to, quoted or not") {
    const Drawn drawn = draw("zenuml\n\"x\" = new T() {\nB.n()\n}\nx.close()\n");
    CHECK(drawn.notes.empty());
    CHECK(has(cplot::SvgRenderer().render(drawn.scene), "x: T"));
    const Drawn spaced = draw("zenuml\n\"the job: 1\" = new Job()\n\"the job: 1\".run()\n");
    CHECK(spaced.notes.empty());
    CHECK(has(cplot::SvgRenderer().render(spaced.scene), "the job: 1: Job"));
    CHECK(draw("zenuml\n\"a/b\" = new T()\n").notes.empty());
    CHECK(draw("zenuml\nT x = new T()\nx.run()\n").notes.empty());
    CHECK(has(draw("zenuml\nx = new T()\n\"x\" = new T()\n").notes, "'x' exists already"));
}

TEST_CASE("a long description of a packet field stands in the field once") {
    const std::string head = "---\nconfig:\n  packet:\n    bitsPerRow: 8\n---\npacket-beta\n0-31: \"";
    const auto count = [](const std::string& text, const std::string& part) {
        int n = 0;
        for (std::size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
        return n;
    };
    CHECK_EQ(count(cplot::SvgRenderer().render(draw(head + "Payload\"\n").scene), "Payload"), 4);
    std::string description = "Payload";
    while (description.size() < 201) description += " and so on";
    CHECK_EQ(count(cplot::SvgRenderer().render(draw(head + description + "\"\n").scene), "Payload"), 1);
}
