// ckplots tests — runs a fuzz target without libFuzzer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
//   ckplots_smoke_diagram ROUNDS SEED_DIRECTORY   seeds, then ROUNDS mutations
//   ckplots_smoke_diagram FILE                    one input, to repeat a finding
//
// Every run on every machine tries the same inputs in the same order. The
// input being tried is kept in a file in the working directory, named after the
// program, so after a crash the file holds what caused it.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#include "bounds/work_count.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

/// Holds the input being tried. Each program has its own: they run side by side.
std::filesystem::path current_file = "smoke-input.bin";
/// Million steps for the input that took the most.
double most_taken = 0.0;
/// No input may take this many million steps (work_count.hpp): a small input
/// that does is a finding too.
constexpr double kMegasteps = 100.0;

/// Numbers with a fixed recipe (splitmix64): std::mt19937's distributions are
/// not the same on every platform.
class Random {
public:
    std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    std::size_t below(std::size_t n) { return n == 0 ? 0 : static_cast<std::size_t>(next() % n); }

private:
    std::uint64_t state_ = 20261223;
};

std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool run(const std::string& input) {
    {
        std::ofstream out(current_file, std::ios::binary);
        out << input;
    }
    ckplots_bounds::start_count();
    try {
        LLVMFuzzerTestOneInput(reinterpret_cast<const std::uint8_t*>(input.data()), input.size());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "an exception that is no refusal: %s; the input is in %s\n",
                     error.what(), current_file.string().c_str());
        std::exit(1); // the file is kept
    }
    const double took = ckplots_bounds::megasteps();
    most_taken = std::max(most_taken, took);
    if (took < kMegasteps) return true;
    std::fprintf(stderr, "an input of %zu bytes took %.0f million steps; it is in %s\n", input.size(),
                 took, current_file.string().c_str());
    return false;
}

/// One to four small changes: what a person mistypes and what a parser trips
/// over (a line repeated, moved or cut, a bracket lost, a number grown).
std::string mutate(std::string text, const std::vector<std::string>& seeds, Random& random) {
    static const char* const kPieces[] = {
        "\n", " ", "\t", "\"", "[", "]", "{", "}", "(", ")", "-->", "---", ":", ";", ",", "%%",
        "end\n", "subgraph a\n", "#", "&", "<br/>", "\\n", "\xC3\xA9", "\xFF", "0", "-1", "1e309",
        "99999999999999999999", "nan", "init", "---\ntitle: x\n---\n", "direction LR\n", "|", "~~~"};
    for (std::size_t changes = 1 + random.below(4); changes > 0; --changes) {
        const std::size_t at = random.below(text.size() + 1);
        switch (random.below(7)) {
        case 0:
            text.insert(at, kPieces[random.below(std::size(kPieces))]);
            break;
        case 1:
            text.erase(at, 1 + random.below(8));
            break;
        case 2:
            if (at < text.size()) text[at] = static_cast<char>(random.next());
            break;
        case 3: { // repeat a stretch
            const std::string part = text.substr(at, 1 + random.below(40));
            text.insert(random.below(text.size() + 1), part);
            break;
        }
        case 4: { // a line of another seed
            const std::string& other = seeds[random.below(seeds.size())];
            const std::size_t start = other.rfind('\n', random.below(other.size() + 1));
            const std::size_t from = start == std::string::npos ? 0 : start;
            const std::size_t line = std::min(text.find('\n', at), text.size());
            text.insert(line, other.substr(from, other.find('\n', from + 1) - from));
            break;
        }
        case 5: // the end is missing
            text.resize(at);
            break;
        default: // random bytes, which is all the chart target looks at
            for (std::size_t i = random.below(24); i > 0; --i)
                text.push_back(static_cast<char>(random.next()));
        }
    }
    return text;
}

} // namespace

int main(int argc, char** argv) {
    current_file = std::filesystem::path(argv[0]).stem();
    current_file += "-input.bin";
    if (argc == 2) return run(read(argv[1])) ? 0 : 1;
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s ROUNDS SEED_DIRECTORY | %s FILE\n", argv[0], argv[0]);
        return 2;
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(argv[2]))
        if (entry.is_regular_file()) files.push_back(entry.path());
    std::sort(files.begin(), files.end()); // a directory has no order of its own
    std::vector<std::string> seeds;
    for (const auto& file : files) seeds.push_back(read(file));
    if (seeds.empty()) {
        std::fprintf(stderr, "no seeds in %s\n", argv[2]);
        return 2;
    }

    bool good = true;
    for (const std::string& seed : seeds) good = run(seed) && good;
    Random random;
    const long rounds = std::strtol(argv[1], nullptr, 10);
    for (long round = 0; round < rounds; ++round)
        good = run(mutate(seeds[random.below(seeds.size())], seeds, random)) && good;
    std::error_code left_behind; // by a virus scanner that still reads it, say
    std::filesystem::remove(current_file, left_behind);
    std::printf("the input that took the most: %.1f million steps\n", most_taken);
    return good ? 0 : 1;
}
