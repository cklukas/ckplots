// ckplots cdiagram — every type of diagram can be read, in every mode
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The same check as for the charts (test_text_contrast.cpp), over one diagram
// of every type: the sources the fuzz targets start from. Each text has to
// stand out by 4.5 : 1 from what is behind it, coloured area or page.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <cdiagram/render.hpp>
#include <cplot/color.hpp>
#include <cplot/registry.hpp>

#include "cworks/microtest.hpp"
#include "contrast_probe.hpp"
#include "style.hpp"

namespace {

std::vector<std::filesystem::path> sources() {
    std::vector<std::filesystem::path> out;
    for (const auto& entry : std::filesystem::directory_iterator(
             std::filesystem::path(CKPLOTS_SOURCE_ROOT) / "tests" / "fuzz" / "seeds"))
        if (entry.path().extension() == ".mmd") out.push_back(entry.path());
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

TEST_CASE("every text of every type of diagram reaches 4.5 : 1 in every mode") {
    const std::vector<std::filesystem::path> files = sources();
    REQUIRE(files.size() >= 20u);
    for (int variant = 0; variant < 6; ++variant) {
        cdiagram::RenderOptions options;
        options.mode = std::array{cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark,
                                  cdiagram::ThemeMode::Grayscale}[static_cast<std::size_t>(variant / 2)];
        options.theme.increased_contrast = variant % 2 == 1;
        const cplot::Color page = cdiagram::detail::style_for(options).label_mask;
        for (const std::filesystem::path& path : files) {
            std::ifstream in(path, std::ios::binary);
            const std::string source{std::istreambuf_iterator<char>(in),
                                     std::istreambuf_iterator<char>()};
            std::vector<chart_test::ReadText> texts;
            try {
                texts = chart_test::read_texts(cdiagram::render(source, options), page, {});
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s: %s\n", path.filename().string().c_str(), error.what());
            }
            CHECK(!texts.empty());
            for (const chart_test::ReadText& read : texts) {
                if (read.ratio < cplot::kReadableContrast)
                    std::fprintf(stderr, "%s, mode %d%s: '%s' %s on %s is %.2f : 1\n",
                                 path.filename().string().c_str(), variant / 2,
                                 options.theme.increased_contrast ? " with more contrast" : "",
                                 read.text.c_str(), read.ink.hex().c_str(),
                                 read.behind.hex().c_str(), read.ratio);
                CHECK(read.ratio >= cplot::kReadableContrast);
            }
        }
    }
}
