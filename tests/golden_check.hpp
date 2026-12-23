// ckplots tests — the committed-golden comparison, shared by every suite
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The bytes match the committed golden on every platform, Windows included:
// the library computes, rounds and prints every number itself, so no C runtime
// has a say in them. (Until its own kernels replaced the last libm and printf
// calls, the comparison was left out on Windows.) The files are marked in
// .gitattributes so that a checkout does not change their line ends.
//
// Golden location: $CDIAGRAM_GOLDEN_DIR (set by ctest) or ./golden.
// Regenerate after an intentional change with CDIAGRAM_GOLDEN_UPDATE=1 — and
// review the diff: a golden change is a rendering change.
#pragma once

#include <cworks/microtest.hpp>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace cdiagram_test {

inline std::string golden_dir() {
    const char* dir = std::getenv("CDIAGRAM_GOLDEN_DIR");
    return dir ? dir : "tests/mermaid/golden";
}

inline bool golden_update() { return std::getenv("CDIAGRAM_GOLDEN_UPDATE") != nullptr; }

inline std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/// Compare `actual` against the committed golden file `filename` (a name
/// within the golden directory, extension included), or rewrite it under
/// CDIAGRAM_GOLDEN_UPDATE.
///
/// Every golden in the library goes through here, whatever it holds — a
/// rendered SVG, a layout projection in JSON. A test that reads its golden
/// with its own std::ifstream is a golden the documented regeneration does
/// not reach, which is how one goes stale and stays stale.
///
/// On a mismatch the whole produced document is reported, because the useful
/// question about a broken golden is never "did it differ" but "what does it
/// look like now" — and a diff against the committed file answers that only
/// if the new bytes are in the log.
inline void check_golden_file(const std::string& filename, const std::string& actual,
                              const char* file, int line) {
    const std::string path = golden_dir() + "/" + filename;
    if (golden_update()) {
        std::ofstream out(path, std::ios::binary);
        out << actual;
        microtest::check(out.good(), file, line, ("wrote golden " + path).c_str());
        return;
    }
    const std::string expected = read_file(path);
    if (actual == expected) {
        microtest::check(true, file, line, ("golden " + filename).c_str());
        return;
    }
    microtest::report_failure(file, line, "golden case '" + filename + "' matches " + path,
                              "got:\n" + actual);
}

/// The rendered-SVG spelling of the above: `name` is a bare stem and
/// ".expected.svg" is appended.
inline void check_golden(const std::string& name, const std::string& actual, const char* file,
                         int line) {
    check_golden_file(name + ".expected.svg", actual, file, line);
}

} // namespace cdiagram_test

#define CHECK_GOLDEN(name, actual) ::cdiagram_test::check_golden((name), (actual), __FILE__, __LINE__)
#define CHECK_GOLDEN_FILE(filename, actual)                                                        \
    ::cdiagram_test::check_golden_file((filename), (actual), __FILE__, __LINE__)
