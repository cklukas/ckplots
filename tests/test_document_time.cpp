// ckplots cdiagram — splitting a source into statements takes linear time
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <chrono>
#include <string>

#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "source.hpp"

using cdiagram::DiagramType;
using cdiagram::detail::Document;

TEST_CASE("quotes and brackets nobody closes do not make reading slow") {
    // Every one of them opens something at each step whose end is looked for
    // on the lines that follow, and is not there or far away.
    for (const DiagramType type : {DiagramType::Flowchart, DiagramType::Class, DiagramType::Sequence})
        for (const char* piece : {"[\n", "[[)", "A[\"x\n", "A[(\n", "|a", "A|\"", "\"a", "\"`a\n", "\"`x\" ",
                                  "a\"[x\"\n", "[\n(\n[\n)\n", "((((()\n", "title a\n"}) {
            std::string source = "header\n";
            while (source.size() < 300000) source += piece;
            const auto start = std::chrono::steady_clock::now();
            const Document document(source, type, {});
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            microtest::check(seconds < 4.0 && !document.statements().empty(), __FILE__, __LINE__,
                             ("fast for " + std::string(piece)).c_str());
        }
}

TEST_CASE("a text may still hold brackets and end on a later line") {
    const Document document("flowchart TD\nA[one (two)\nthree] --> B\nC[open\nD[\"x ] y\"] --> E\n",
                            DiagramType::Flowchart, {});
    REQUIRE(document.statements().size() == 4u);
    CHECK_EQ(document.statements()[1].text, std::string("A[one (two)\nthree] --> B"));
    CHECK_EQ(document.statements()[2].text, std::string("C[open"));
    CHECK_EQ(document.statements()[3].text, std::string("D[\"x ] y\"] --> E"));
}
