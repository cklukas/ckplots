// ckplots base — YAML: what is written reads back as what it was
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <cworks/error.hpp>
#include <cworks/microtest.hpp>
#include <cworks/yaml.hpp>

using cworks::dump_yaml;
using cworks::dump_yaml_flow;
using cworks::parse_yaml;
using cworks::YamlNode;

namespace {

YamlNode list_of(std::vector<YamlNode> items) {
    YamlNode node;
    node.type = YamlNode::Type::List;
    node.list = std::move(items);
    return node;
}

YamlNode map_of(const std::string& key, YamlNode value) {
    YamlNode node;
    node.type = YamlNode::Type::Map;
    node.insert(key) = std::move(value);
    return node;
}

bool same(const YamlNode& a, const YamlNode& b) {
    if (a.type != b.type || a.scalar != b.scalar || (a.quoted && !b.quoted) ||
        a.list.size() != b.list.size() || a.map.size() != b.map.size())
        return false;
    for (std::size_t i = 0; i < a.list.size(); ++i)
        if (!same(a.list[i], b.list[i])) return false;
    for (std::size_t i = 0; i < a.map.size(); ++i)
        if (a.map[i].first != b.map[i].first || !same(a.map[i].second, b.map[i].second)) return false;
    return true;
}

bool reads_back(const YamlNode& node) {
    return same(node, parse_yaml(dump_yaml(node))) && same(node, parse_yaml(dump_yaml_flow(node)));
}

/// Documents of every shape, with the signs YAML gives a meaning to.
struct Documents {
    std::uint32_t state = 1;

    std::uint32_t next(std::uint32_t below) {
        state = state * 1664525U + 1013904223U;
        return (state >> 16U) % below;
    }
    std::string text() {
        static const std::string signs = "ab \"',:#[]{}-&\\\n\t*!|>%@?~1.\r";
        std::string out;
        for (std::uint32_t left = next(5); left > 0; --left)
            out += signs[next(static_cast<std::uint32_t>(signs.size()))];
        return out;
    }
    YamlNode node(int depth) {
        const std::uint32_t kind = next(depth > 2 ? 1 : 3);
        if (kind == 0) {
            YamlNode scalar = YamlNode::make_scalar(text());
            scalar.quoted = next(4) == 0;
            return scalar;
        }
        YamlNode out;
        out.type = kind == 1 ? YamlNode::Type::List : YamlNode::Type::Map;
        const std::uint32_t size = next(3);
        for (std::uint32_t i = 0; i < size; ++i) {
            if (kind == 1) out.list.push_back(node(depth + 1));
            else out.insert(text() + std::to_string(i)) = node(depth + 1);
        }
        return out;
    }
};

} // namespace

TEST_CASE("yaml: every written document reads back as what it was") {
    Documents documents;
    int wrong = 0;
    for (int i = 0; i < 20000; ++i) {
        YamlNode node = documents.node(0);
        if (node.is_scalar()) node = map_of("k", std::move(node));
        if (reads_back(node)) continue;
        if (wrong++ == 0) CHECK_EQ(dump_yaml(node), std::string("a document that reads back"));
    }
    CHECK_EQ(wrong, 0);
}

TEST_CASE("yaml: a text with double quotes stays itself inside a one-line list") {
    for (const char* text : {"\"", "\"a\"", "\"a\" + \"b\"", "say \"hi\"", "\"it's\""}) {
        const YamlNode node = list_of({YamlNode::make_scalar(text), YamlNode::make_scalar("b")});
        CHECK(reads_back(node));
        CHECK(reads_back(map_of("k", node)));
    }
    CHECK_EQ(dump_yaml_flow(list_of({YamlNode::make_scalar("\"a\" + \"b\"")})),
             std::string("['\"a\" + \"b\"']"));
}

TEST_CASE("yaml: a text that starts like YAML syntax is written in quotes") {
    for (const char* text : {"{a", "[a", "- a", "-", "a: b", "a #b"}) {
        CHECK_EQ(dump_yaml(map_of("k", YamlNode::make_scalar(text))),
                 "k: \"" + std::string(text) + "\"\n");
        CHECK(reads_back(list_of({YamlNode::make_scalar(text)})));
    }
    CHECK_EQ(dump_yaml(map_of("k", YamlNode::make_scalar("-5 {a, b}"))), std::string("k: -5 {a, b}\n"));
}

TEST_CASE("yaml: a text the reader takes as it stands is written without quotes") {
    for (const char* text : {"&N(1)", "*1+2", "!a", "|", ">", "%a", "@a", "`a", "?a", "it's", "f('a b')",
                             "region == \"north\"", "a == \"it's\""}) {
        CHECK_EQ(dump_yaml(map_of("k", YamlNode::make_scalar(text))), "k: " + std::string(text) + "\n");
        for (const std::string& written : {"k: " + std::string(text), "k: [" + std::string(text) + ", b]",
                                           "k: {a: " + std::string(text) + "}"}) {
            const YamlNode node = parse_yaml(written);
            const YamlNode again = parse_yaml(dump_yaml(node));
            CHECK(same(node, again));
            CHECK(same(again, node)); // `quoted` too
        }
    }
}

TEST_CASE("yaml: a list may be an item of a list") {
    const YamlNode inner = list_of({map_of("a", YamlNode::make_scalar("1")), YamlNode::make_scalar("b")});
    const YamlNode node = list_of({inner, list_of({YamlNode::make_scalar("c"), YamlNode::make_scalar("d")})});
    CHECK_EQ(dump_yaml(node), std::string("- - a: 1\n  - b\n- [c, d]\n"));
    CHECK(reads_back(node));
    const YamlNode read = parse_yaml("- - a\n  - b\n-   - c\n    -\n- - - d\n");
    REQUIRE(read.list.size() == 3);
    REQUIRE(read.list[0].list.size() == 2);
    CHECK_EQ(read.list[0].list[1].scalar, std::string("b"));
    REQUIRE(read.list[1].list.size() == 2);
    CHECK_EQ(read.list[1].list[0].scalar, std::string("c"));
    CHECK(read.list[1].list[1].is_null());
    CHECK_EQ(read.list[2].list[0].list[0].scalar, std::string("d"));
}

TEST_CASE("yaml: the keys of a list item may stand further behind the dash") {
    const YamlNode read = parse_yaml("-   a: 1\n    b: 2\n- a: 3\n  b: 4\n");
    REQUIRE(read.list.size() == 2);
    CHECK_EQ(read.list[0].find("b")->scalar, std::string("2"));
    CHECK_EQ(read.list[1].find("b")->scalar, std::string("4"));
}

TEST_CASE("yaml: a key may hold a line break and both kinds of quotes") {
    CHECK(reads_back(map_of("a\nb", YamlNode::make_scalar("1"))));
    CHECK(reads_back(map_of("she said \"it's\"", YamlNode::make_scalar("1"))));
    CHECK_EQ(dump_yaml(map_of("null", YamlNode::make_scalar("1"))), std::string("\"null\": 1\n"));
}

TEST_CASE("yaml: an apostrophe in a word opens no quotes") {
    const YamlNode read = parse_yaml(
        "title: it's new # draft\n"
        "don't: 1\n"
        "words: [it's, the boys' room, caf\xc3\xa9's, last]\n");
    CHECK_EQ(read.find("title")->scalar, std::string("it's new"));
    REQUIRE(read.find("don't") != nullptr);
    REQUIRE(read.find("words")->list.size() == 4);
    CHECK_EQ(read.find("words")->list[1].scalar, std::string("the boys' room"));
}

TEST_CASE("yaml: quotes protect text inside an unquoted expression") {
    const YamlNode read = parse_yaml(
        "a: name == \"x # y\" # note\n"
        "b: [f('p, q'), \"r\" == s, \"t\" == \"u\"]\n");
    CHECK_EQ(read.find("a")->scalar, std::string("name == \"x # y\""));
    const YamlNode& list = *read.find("b");
    REQUIRE(list.list.size() == 3);
    CHECK_EQ(list.list[0].scalar, std::string("f('p, q')"));
    CHECK_EQ(list.list[1].scalar, std::string("\"r\" == s"));
    CHECK_EQ(list.list[2].scalar, std::string("\"t\" == \"u\""));
    CHECK(!list.list[2].quoted);
}

TEST_CASE("yaml: two apostrophes inside single quotes are one") {
    const YamlNode read = parse_yaml("a: 'it''s # new'\nb: ['''x''', {'k''s': ''''}]\n");
    CHECK_EQ(read.find("a")->scalar, std::string("it's # new"));
    CHECK_EQ(read.find("b")->list[0].scalar, std::string("'x'"));
    CHECK_EQ(read.find("b")->list[1].find("k's")->scalar, std::string("'"));
}

TEST_CASE("yaml: text behind a closing quote and a stray bracket are refused with their line") {
    const std::vector<std::pair<const char*, const char*>> refused = {
        {"a: 1\nb: 'it's new'\n", "is written ''"},
        {"a: 1\nb: \"x\"y\n", "closing quote"},
        {"a: 1\nb: [c] d]\n", "begins with '[' is written in quotes"},
        {"a: 1\nb: [X]+[Y]\n", "the YAML list ends at ']'"},
        {"a: 1\nb: {c: 1} d}\n", "begins with '{' is written in quotes"},
        {"a: 1\nb: [c} d]\n", "unexpected '}'"},
    };
    for (const auto& [text, why] : refused) {
        std::string message;
        try {
            parse_yaml(text, "t.yaml");
        } catch (const cworks::Error& error) {
            message = error.what();
        }
        CHECK(message.find("t.yaml:2") != std::string::npos);
        CHECK(message.find(why) != std::string::npos);
    }
}
