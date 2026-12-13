// ckplots — architecture guard: no library source calls a libm transcendental
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// IEEE-754 fixes `+ - * /` and `sqrt` and leaves transcendentals (and `hypot`)
// to the host C library, so a single `std::log` or `std::hypot` can shift a
// chart or diagram coordinate in its last bit between macOS, Linux and Windows.
// Every library source under `cplot/` and `cdiagram/` must route these through
// `ckplots::math`. `sqrt`, `abs`, `fabs`, `floor`, `ceil`, `round`, `trunc` and
// `fmod` are exact or IEEE-specified and remain allowed.
#include <cworks/microtest.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

constexpr std::array<std::string_view, 35> kBanned = {
    "sin",   "cos",    "tan",    "asin",  "acos",   "atan",  "atan2",
    "sinh",  "cosh",   "tanh",   "asinh", "acosh",  "atanh",
    "exp",   "exp2",   "expm1",  "log",   "log2",   "log10", "log1p", "logb",
    "pow",   "hypot",  "cbrt",   "lgamma","tgamma", "erf",   "erfc",
    "sinf",  "cosf",   "tanf",   "powf",  "logf",   "expf",  "hypotf",
};

bool is_identifier(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

// Replace C/C++ comments and string/character literals with spaces while
// preserving newlines so reported line numbers match the original file.
std::string strip_comments_and_strings(const std::string& text) {
    std::string out(text.size(), ' ');
    enum class State { Code, LineComment, BlockComment, String, Char } state = State::Code;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        if (c == '\n') out[i] = '\n';
        switch (state) {
        case State::Code:
            if (c == '/' && next == '/') {
                state = State::LineComment;
                ++i;
            } else if (c == '/' && next == '*') {
                state = State::BlockComment;
                ++i;
            } else if (c == '"') {
                state = State::String;
            } else if (c == '\'' && (i == 0 || !is_identifier(text[i - 1]))) {
                state = State::Char;
            } else {
                out[i] = c;
            }
            break;
        case State::LineComment:
            if (c == '\n') state = State::Code;
            break;
        case State::BlockComment:
            if (c == '*' && next == '/') {
                state = State::Code;
                ++i;
            }
            break;
        case State::String:
            if (c == '\\') ++i;
            else if (c == '"') state = State::Code;
            break;
        case State::Char:
            if (c == '\\') ++i;
            else if (c == '\'') state = State::Code;
            break;
        }
    }
    return out;
}

std::vector<std::string> scan_text(const std::string& label, const std::string& raw) {
    const std::string code = strip_comments_and_strings(raw);
    std::vector<std::string> findings;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (!is_identifier(code[i]) || (i > 0 && is_identifier(code[i - 1]))) continue;
        std::size_t end = i;
        while (end < code.size() && is_identifier(code[end])) ++end;
        const std::string_view name(code.data() + i, end - i);
        std::size_t after = end;
        while (after < code.size() && std::isspace(static_cast<unsigned char>(code[after])))
            ++after;
        if (after < code.size() && code[after] == '(' &&
            std::find(kBanned.begin(), kBanned.end(), name) != kBanned.end()) {
            std::size_t before = i;
            while (before > 0 && std::isspace(static_cast<unsigned char>(code[before - 1])))
                --before;
            std::string qualifier;
            if (before >= 2 && code[before - 1] == ':' && code[before - 2] == ':') {
                std::size_t start = before - 2;
                while (start > 0 && is_identifier(code[start - 1])) --start;
                qualifier = code.substr(start, before - 2 - start);
                if (qualifier.empty()) qualifier = "::";
            }
            if (qualifier == "std" || qualifier == "::") {
                const auto line =
                    1 + std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(i), '\n');
                findings.push_back(label + ":" + std::to_string(line) + " " +
                                   (qualifier == "::" ? "::" : qualifier + "::") + std::string(name));
            }
        }
        i = end - 1;
    }
    return findings;
}

} // namespace

TEST_CASE("architecture: libm guard catches std:: and global :: calls and ignores comments/owned calls") {
    const std::string sample = R"cpp(
// std::sin(1.0) in a line comment
/* std::pow(2.0, 3.0) in a block comment */
const char* s = "std::log(2.0)";
double ok1 = ckplots::math::sin(1.0);
double ok2 = obj.log(2.0);
double bad1 = std::sin(1.0);
double bad2 = ::pow(2.0, 3.0);
double bad3 = std::hypot(3.0, 4.0);
double bad4 = std::asinh(0.5);
)cpp";
    const std::vector<std::string> hits = scan_text("sample.cpp", sample);
    REQUIRE(hits.size() == 4u);
    CHECK(hits[0].find("std::sin") != std::string::npos);
    CHECK(hits[1].find("::pow") != std::string::npos);
    CHECK(hits[2].find("std::hypot") != std::string::npos);
    CHECK(hits[3].find("std::asinh") != std::string::npos);
}

TEST_CASE("architecture: ckplots libraries call no libm transcendental") {
    const fs::path root = CKPLOTS_SOURCE_ROOT;
    const std::array<fs::path, 3> trees = {root / "base", root / "cplot", root / "cdiagram"};
    std::vector<std::string> calls;
    int scanned = 0;
    for (const fs::path& tree : trees) {
        REQUIRE(fs::is_directory(tree));
        for (fs::recursive_directory_iterator it(tree), end; it != end; ++it) {
            if (it->is_directory()) {
                const std::string name = it->path().filename().string();
                if ((!name.empty() && name[0] == '.') || name == "third_party" ||
                    name == "tests" || name == "examples") {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!it->is_regular_file()) continue;
            const std::string ext = it->path().extension().string();
            if (ext != ".cpp" && ext != ".hpp" && ext != ".h" && ext != ".c" &&
                ext != ".cc" && ext != ".mm" && ext != ".m") {
                continue;
            }
            std::ifstream in(it->path());
            REQUIRE(in.good());
            const std::string text((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
            auto hits = scan_text(fs::relative(it->path(), root).generic_string(), text);
            calls.insert(calls.end(), hits.begin(), hits.end());
            ++scanned;
        }
    }
    CHECK(scanned >= 50);
    for (const std::string& call : calls)
        std::fprintf(stderr, "architecture: libm transcendental call %s\n", call.c_str());
    CHECK(calls.empty());
}
