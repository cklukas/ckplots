// ckplots — the documentation keeps to the library
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The code on the pages is compiled as part of examples/, so a page cannot
// show a call that does not exist; the pictures are checked by the gallery's
// own test (ckplots_gallery --check). Here: both are really the ones the pages
// show, and every link inside the documentation leads somewhere.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"

namespace {

namespace fs = std::filesystem;

const fs::path kRoot = CKPLOTS_SOURCE_ROOT;

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end()); // a Windows checkout
    return text;
}

std::vector<fs::path> pages() {
    std::vector<fs::path> out{kRoot / "README.md"};
    for (const auto& entry : fs::directory_iterator(kRoot / "docs"))
        if (entry.path().extension() == ".md") out.push_back(entry.path());
    std::sort(out.begin(), out.end());
    return out;
}

/// The parts of examples/*.cpp between "// [name]" and "// [/name]", without
/// their indentation: the way the pages print them.
std::vector<std::string> code_parts() {
    std::vector<std::string> out;
    for (const char* file : {"gallery.cpp", "pages.cpp"}) {
        const std::string source = read(kRoot / "examples" / file);
        const std::string mark = "    // [";
        for (std::size_t at = source.find("\n" + mark); at != std::string::npos;
             at = source.find("\n" + mark, at + 1)) {
            const std::size_t name = at + 1 + mark.size();
            if (source[name] == '/') continue; // the end of a part
            const std::string end_mark =
                mark + "/" + source.substr(name, source.find(']', name) - name) + "]\n";
            const std::size_t begin = source.find('\n', name) + 1;
            const std::size_t end = source.find(end_mark, begin);
            REQUIRE(end != std::string::npos);
            std::string part;
            for (std::size_t line = begin; line < end;) {
                const std::size_t next = source.find('\n', line) + 1;
                const std::string text = source.substr(line, next - line);
                part += text.compare(0, 4, "    ") == 0 ? text.substr(4) : text;
                line = next;
            }
            out.push_back(part);
        }
    }
    return out;
}

/// The bodies of the fenced blocks of `page` in `language`.
std::vector<std::string> fenced(const std::string& page, const std::string& language) {
    std::vector<std::string> out;
    const std::string open = "\n```" + language + "\n";
    for (std::size_t at = page.find(open); at != std::string::npos; at = page.find(open, at + 1)) {
        const std::size_t begin = at + open.size();
        out.push_back(page.substr(begin, page.find("\n```", begin) + 1 - begin));
    }
    return out;
}

/// `page` without its fenced blocks and its `code`.
std::string prose(const std::string& page) {
    std::string out;
    bool block = false;
    for (std::size_t line = 0; line < page.size();) {
        const std::size_t next = std::min(page.find('\n', line), page.size() - 1) + 1;
        const std::string text = page.substr(line, next - line);
        line = next;
        if (text.compare(0, 3, "```") == 0) {
            block = !block;
            continue;
        }
        if (block) continue;
        bool code = false;
        for (const char c : text) {
            if (c == '`') code = !code;
            else if (!code) out += c;
        }
    }
    return out;
}

/// A heading as the address of its section: lower case, spaces as '-'.
std::string anchor(const std::string& heading) {
    std::string out;
    for (const char c : heading) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (c == ' ')
            out += '-';
    }
    return out;
}

bool has_section(const std::string& page, const std::string& name) {
    bool code = false;
    for (std::size_t line = 0; line < page.size();) {
        const std::size_t next = std::min(page.find('\n', line), page.size() - 1) + 1;
        const std::string text = page.substr(line, next - line - 1);
        line = next;
        if (text.compare(0, 3, "```") == 0) code = !code;
        const std::size_t start = text.find_first_not_of('#');
        if (!code && start != 0 && start != std::string::npos && text[start] == ' ' &&
            anchor(text.substr(start + 1)) == name)
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("docs: the C++ code of the pages is code of the examples") {
    const std::vector<std::string> parts = code_parts();
    CHECK(parts.size() > 40u);
    std::set<std::string> shown;
    for (const fs::path& page : pages())
        for (const std::string& code : fenced(read(page), "cpp")) {
            shown.insert(code);
            if (std::count(code.begin(), code.end(), '\n') <= 2 || code[0] == '#')
                continue; // a line or two of a table call, or includes
            const bool known = std::find(parts.begin(), parts.end(), code) != parts.end();
            if (!known)
                std::fprintf(stderr, "%s shows code that is not in examples/:\n%s",
                             page.string().c_str(), code.c_str());
            CHECK(known);
        }
    for (const std::string& part : parts) {
        if (shown.count(part) == 0)
            std::fprintf(stderr, "no page shows this part of examples/:\n%s", part.c_str());
        CHECK(shown.count(part) == 1u);
    }
}

TEST_CASE("docs: every picture is shown and every shown picture exists") {
    std::set<std::string> named;
    for (const fs::path& page : pages()) {
        const std::string text = read(page);
        for (const char* attribute : {"src=\"", "srcset=\""})
            for (std::size_t at = text.find(attribute); at != std::string::npos;
                 at = text.find(attribute, at + 1)) {
                const std::size_t begin = at + std::string(attribute).size();
                const std::string target = text.substr(begin, text.find('"', begin) - begin);
                if (target.find("images/") == std::string::npos) continue; // a caller's own file
                CHECK(fs::exists(page.parent_path() / target));
                named.insert(fs::path(target).filename().string());
            }
    }
    CHECK(!named.empty());
    REQUIRE(fs::is_directory(kRoot / "docs" / "images"));
    for (const auto& entry : fs::directory_iterator(kRoot / "docs" / "images")) {
        const std::string name = entry.path().filename().string();
        if (named.count(name) == 0) std::fprintf(stderr, "no page shows %s\n", name.c_str());
        CHECK(named.count(name) == 1u);
    }
}

TEST_CASE("docs: links between the pages lead somewhere") {
    std::size_t links = 0;
    for (const fs::path& page : pages()) {
        const std::string text = prose(read(page));
        for (std::size_t at = text.find("]("); at != std::string::npos; at = text.find("](", at + 2)) {
            const std::string target = text.substr(at + 2, text.find(')', at) - at - 2);
            if (target.find("://") != std::string::npos || target.find('\n') != std::string::npos ||
                target.empty())
                continue;
            const std::size_t hash = target.find('#');
            const std::string file = target.substr(0, hash);
            const fs::path to = file.empty() ? page : page.parent_path() / file;
            bool good = fs::exists(to);
            if (good && hash != std::string::npos) good = has_section(read(to), target.substr(hash + 1));
            if (!good)
                std::fprintf(stderr, "%s links to %s\n", page.string().c_str(), target.c_str());
            CHECK(good);
            ++links;
        }
    }
    CHECK(links > 20u);
}
