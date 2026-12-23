// ckplots tests — a program's locale changes nothing
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A program that speaks German sets a locale in which 1.5 is written 1,5 and
// 1500 as 1.500. Neither the numbers the library reads nor the ones it writes
// follow it.
#include <clocale>
#include <locale>
#include <string>

#include <cplot/figure.hpp>
#include <cworks/yaml.hpp>

#include "cworks/microtest.hpp"

namespace {

struct Grouped : std::numpunct<char> {
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
};

/// Sets both locales for as long as it lives: the one of C++ streams, and the
/// one of the C library where the machine has a German one.
class German {
public:
    German() : streams_(std::locale::global(std::locale(std::locale::classic(), new Grouped))) {
        for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "German_Germany.1252"})
            if (std::setlocale(LC_NUMERIC, name) != nullptr) break;
    }
    ~German() {
        std::locale::global(streams_);
        std::setlocale(LC_NUMERIC, "C");
    }
    German(const German&) = delete;
    German& operator=(const German&) = delete;

private:
    std::locale streams_;
};

std::string picture() {
    cplot::Figure figure;
    figure.size(1600, 1200)
        .axes()
        .line({0.0, 1.5, 2.5}, {1500.25, 2500.5, 1000.75})
        .color(cplot::Color::rgb(0x336699, 0.5))
        .label("a");
    figure.axes().text(1.5, 2000.0, "note");
    return figure.to_svg();
}

} // namespace

TEST_CASE("a picture is the same under a locale with a decimal comma") {
    const std::string before = picture();
    std::string during;
    {
        const German locale;
        during = picture();
    }
    CHECK(before == during);
}

TEST_CASE("numbers in a document are read the same under any locale") {
    const cworks::YamlNode root = cworks::parse_yaml(
        "half: 1.5\nplus: +2.25\nsmall: -1e-3\nnone: nan\nend: inf\nhex: 0x10\nword: 1.5x\n");
    const German locale;
    const auto read = [&](const char* key, bool& ok) { return root.find(key)->as_double(&ok); };
    bool ok = false;
    CHECK(read("half", ok) == 1.5);
    CHECK(ok);
    CHECK(read("plus", ok) == 2.25);
    CHECK(ok);
    CHECK(read("small", ok) == -1e-3);
    CHECK(ok);
    for (const char* key : {"none", "end", "hex", "word"}) {
        CHECK(read(key, ok) == 0.0);
        CHECK(!ok);
    }
}
