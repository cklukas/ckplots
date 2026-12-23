// ckplots tests — fuzz target: any text as a diagram source
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A source is drawn or refused with cdiagram::Error; check() reports and does
// not throw. Anything else — a crash, another exception, a picture that no
// viewer can read — is a finding.
#include <cdiagram/render.hpp>
#include <cplot/svg.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size > 8192) return 0; // long inputs find little and cost much
    const std::string source(reinterpret_cast<const char*>(data), size);
    (void)cdiagram::check(source);
    cdiagram::RenderOptions options;
    options.mode = size % 2 == 0 ? cdiagram::ThemeMode::Light : cdiagram::ThemeMode::Dark;
    try {
        const std::string svg = cplot::SvgRenderer().render(cdiagram::render(source, options));
        for (const char* bad : {"=\"nan", "=\"-nan", "=\"inf", "=\"-inf"})
            if (svg.find(bad) != std::string::npos) {
                std::fprintf(stderr, "the picture holds a number that is none (%s)\n", bad);
                std::abort();
            }
    } catch (const cworks::Error&) { // refused, with a reason
    }
    return 0;
}
