// ckplots cdiagram — label text: line breaks, entities, styles, wrapping
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <string>
#include <vector>

#include "canvas.hpp"
#include "label.hpp"
#include "scene_probe.hpp"

using cdiagram::detail::Label;
using cdiagram::detail::LabelSite;
using cdiagram::detail::LabelStyle;
using cdiagram::detail::LongWords;
using cdiagram::detail::make_label;
using cdiagram::detail::parse_label;
using cdiagram::detail::RichLine;
using cdiagram::detail::RichText;
using cdiagram::detail::Script;
using cdiagram::detail::TextRun;

namespace {

/// The text with its styles written out: `[b:x]` for a bold x.
std::string spelled(const std::string& source, cworks::Diagnostics* diagnostics = nullptr) {
    cdiagram::RenderOptions options;
    options.diagnostics = diagnostics;
    const RichText text = parse_label(source, LabelSite{&options, "test", 7});
    std::string out;
    for (std::size_t i = 0; i < text.lines.size(); ++i) {
        if (i > 0) out += "|";
        for (const TextRun& run : text.lines[i]) {
            std::string marks;
            if (run.style.bold) marks += "b";
            if (run.style.italic) marks += "i";
            if (run.style.underline) marks += "u";
            if (run.style.strike) marks += "s";
            if (run.style.code) marks += "c";
            if (run.style.script == Script::Sub) marks += "-";
            if (run.style.script == Script::Super) marks += "+";
            if (run.style.color) marks += "#";
            out += marks.empty() ? run.text : "[" + marks + ":" + run.text + "]";
        }
    }
    return out;
}

std::string wrapped(const std::string& source, double width,
                    LongWords long_words = LongWords::Keep) {
    LabelStyle style;
    style.font = cplot::Font{};
    style.font.size = 14.0;
    style.wrap_width = width;
    style.long_words = long_words;
    std::string out;
    for (const std::string& line : make_label(source, {}, style).line_texts()) {
        if (!out.empty()) out += "|";
        out += line;
    }
    return out;
}

} // namespace

TEST_CASE("a label breaks its line at every spelling of a line break") {
    CHECK_EQ(spelled("one<br>two<br/>three<br />four<BR/>five"),
             std::string("one|two|three|four|five"));
    CHECK_EQ(spelled("one\\ntwo"), std::string("one|two"));
    CHECK_EQ(spelled("\"one\ntwo\""), std::string("one|two"));
    CHECK_EQ(spelled("a <br/> b"), std::string("a|b"));
    CHECK_EQ(spelled("a<br/><br/>b"), std::string("a||b"));
}

TEST_CASE("a label decodes entities and leaves what is none") {
    CHECK_EQ(spelled("Q&amp;A &lt;ok&gt;"), std::string("Q&A <ok>"));
    CHECK_EQ(spelled("say #quot;hi#quot; #35;1"), std::string("say \"hi\" #1"));
    CHECK_EQ(spelled("#9829; &#9829; &#x2665;"), std::string("♥ ♥ ♥"));
    CHECK_EQ(spelled("R&D; issue #12 & #nosuch;"), std::string("R&D; issue #12 & #nosuch;"));
    // A decoded `<` is a character and never begins a tag.
    CHECK_EQ(spelled("&lt;b&gt;x"), std::string("<b>x"));
}

TEST_CASE("a number that names no character to show is text, in every spelling") {
    CHECK_EQ(spelled("Plan #1; next"), std::string("Plan #1; next"));
    for (const char* text :
         {"a#0;b", "a#1;b", "a&#1;b", "a&#x1;b", "a#31;b", "a#127;b", "a&#x9F;b", "a#55296;b",
          "a&#xD800;b", "a&#xDFFF;b", "a&#xFFFE;b", "a#1114112;b", "a&#x110000;b",
          "a#99999999999;b"})
        CHECK_EQ(spelled(text), std::string(text));
    // The neighbours of those ranges are characters.
    CHECK_EQ(spelled("a#33;b"), std::string("a!b"));
    CHECK_EQ(spelled("a&#xA1;b"), std::string("a\xC2\xA1" "b"));
    CHECK_EQ(spelled("a&#x10FFFD;b"), std::string("a\xF4\x8F\xBF\xBD" "b"));
    // White space by number is meant only in HTML's spelling.
    CHECK_EQ(spelled("a&#10;b&#9;c"), std::string("a b c"));
    CHECK_EQ(spelled("issue #10; done"), std::string("issue #10; done"));
}

TEST_CASE("a label understands the style tags and keeps what is not HTML") {
    CHECK_EQ(spelled("<b>bold</b> and <i>it</i> <u>un</u> <s>no</s>"),
             std::string("[b:bold] and [i:it] [u:un] [s:no]"));
    CHECK_EQ(spelled("H<sub>2</sub>O x<sup>2</sup> <code>f()</code>"),
             std::string("H[-:2]O x[+:2] [c:f()]"));
    CHECK_EQ(spelled("<b>a <i>b</i></b>c"), std::string("[b:a ][bi:b]c"));
    CHECK_EQ(spelled("<span style=\"color:red\">x</span>y"), std::string("[#:x]y"));
    // A generic type is text.
    CHECK_EQ(spelled("List<String> and Map<K, V>"), std::string("List<String> and Map<K, V>"));
    CHECK_EQ(spelled("a < b > c"), std::string("a < b > c"));
    CHECK_EQ(spelled("5 <= x"), std::string("5 <= x"));
}

TEST_CASE("an element that is not drawn keeps its text and is reported") {
    cworks::Diagnostics diagnostics;
    CHECK_EQ(spelled("<a href=\"x\">link</a> text", &diagnostics), std::string("link text"));
    REQUIRE(diagnostics.size() == 1u);
    CHECK(diagnostics[0].message.find("line 7") != std::string::npos);
    CHECK(diagnostics[0].message.find("<a>") != std::string::npos);

    diagnostics.clear();
    CHECK_EQ(spelled("<ul><li>a</li><li>b</li></ul>", &diagnostics), std::string("• a|• b"));
    CHECK(!diagnostics.empty());

    diagnostics.clear();
    CHECK_EQ(spelled("x<script>alert(1)</script>y", &diagnostics), std::string("xy"));
    REQUIRE(diagnostics.size() == 1u);
    CHECK(diagnostics[0].message.find("<script> and its content are left out") != std::string::npos);
}

TEST_CASE("icons and formulas are reported, never dropped in silence") {
    cworks::Diagnostics diagnostics;
    CHECK_EQ(spelled("fa:fa-car Drive", &diagnostics), std::string("Drive"));
    CHECK_EQ(diagnostics.size(), 1u);
    // Nothing but an icon: its name is better than an empty box.
    CHECK_EQ(spelled("fab:fa-github", &diagnostics), std::string("github"));
    diagnostics.clear();
    CHECK_EQ(spelled("$$x^2$$", &diagnostics), std::string("x^2"));
    CHECK_EQ(diagnostics.size(), 1u);
    CHECK_EQ(spelled("costs $$ and $5"), std::string("costs $$ and $5"));
}

TEST_CASE("a Markdown string sets bold and italic") {
    CHECK_EQ(spelled("\"`**bold** and _it_ and *it*`\""),
             std::string("[b:bold] and [i:it] and [i:it]"));
    CHECK_EQ(spelled("\"`***both***`\""), std::string("[bi:both]"));
    CHECK_EQ(spelled("\"`**a *b* c**`\""), std::string("[b:a ][bi:b][b: c]"));
    CHECK_EQ(spelled("\"`snake_case_name 2 * 3 * 4`\""),
             std::string("snake_case_name 2 * 3 * 4"));
    CHECK_EQ(spelled("\"`**open`\""), std::string("**open"));
    CHECK_EQ(spelled("\"`first\n   second`\""), std::string("first|second"));
    CHECK_EQ(spelled("\"`\\*plain\\*`\""), std::string("*plain*"));
    // Outside a Markdown string a star is a star.
    CHECK_EQ(spelled("\"2 ** 3 ** 4\""), std::string("2 ** 3 ** 4"));
}

TEST_CASE("free text keeps its quotes and backticks") {
    const auto free = [](const char* text) {
        return cdiagram::detail::plain_text(text, {}, cdiagram::detail::kFreeText);
    };
    CHECK_EQ(free("\"quoted\""), std::string("\"quoted\""));
    CHECK_EQ(free("`code`"), std::string("`code`"));
    CHECK_EQ(free("a<br/>b"), std::string("a b"));
}

TEST_CASE("a label wraps between words and at its own breaks") {
    CHECK_EQ(wrapped("the quick brown fox jumps over the lazy dog", 100.0),
             std::string("the quick brown|fox jumps over|the lazy dog"));
    CHECK_EQ(wrapped("short", 100.0), std::string("short"));
    CHECK_EQ(wrapped("one<br/>two three", 100.0), std::string("one|two three"));
    // 0 = no wrapping.
    CHECK_EQ(wrapped("the quick brown fox jumps over", 0.0),
             std::string("the quick brown fox jumps over"));
    // Every wrapped line fits.
    LabelStyle style;
    style.font.size = 14.0;
    style.wrap_width = 100.0;
    CHECK(make_label("the quick brown fox jumps over the lazy dog", {}, style).width() <= 100.0);
}

TEST_CASE("a long word keeps its shape in a node and is cut in a column") {
    const std::string word = "GeneralPurposeInputOutputController";
    CHECK_EQ(wrapped(word, 100.0), word);
    const std::string cut = wrapped(word, 100.0, LongWords::Break);
    CHECK(cut.find('|') != std::string::npos);
    std::string joined;
    for (const char c : cut)
        if (c != '|') joined += c;
    CHECK_EQ(joined, word);
    // Even a node does not grow without end.
    const std::string endless(400, 'x');
    CHECK(wrapped(endless, 100.0).find('|') != std::string::npos);
}

TEST_CASE("wrapping cuts between characters, never inside one") {
    // Chinese and Japanese have no spaces: a line may end after any character,
    // but no line begins with a closing mark.
    const std::string han = wrapped("数据库连接池配置参数说明文档。", 60.0);
    CHECK(han.find('|') != std::string::npos);
    CHECK(han.find("|。") == std::string::npos);
    // A family emoji is several code points and one character; so is a flag.
    const std::string family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    std::string many;
    for (int i = 0; i < 12; ++i) many += family;
    const std::string pieces = wrapped(many, 60.0, LongWords::Break);
    CHECK(pieces.find('|') != std::string::npos);
    CHECK(pieces.find("\xE2\x80\x8D|") == std::string::npos);
    CHECK(pieces.find("|\xE2\x80\x8D") == std::string::npos);
    // Malformed bytes are replaced, not split or passed on.
    CHECK_EQ(wrapped("a\xFF\xC3", 100.0), std::string("a\xEF\xBF\xBD\xEF\xBF\xBD"));
}

TEST_CASE("a style survives the line it wraps over") {
    LabelStyle style;
    style.font.size = 14.0;
    style.wrap_width = 80.0;
    const Label label = make_label("\"`plain **bold words that wrap**`\"", {}, style);
    cdiagram::detail::Canvas canvas;
    canvas.width = canvas.height = 200.0;
    label.draw(canvas, {100.0, 100.0}, cplot::Color(0, 0, 0));
    probe::Drawing drawing;
    drawing.scene = canvas.bake();
    probe::take_apart(drawing);
    CHECK(label.line_count() > 1u);
    std::size_t bold = 0;
    for (const probe::Word& word : drawing.words)
        if (word.font.weight == cplot::FontWeight::Bold) ++bold;
    CHECK(bold >= label.line_count());
    CHECK_EQ(drawing.overlapping_words(), std::string());
}

TEST_CASE("a label reads any input in time that grows with its length") {
    // Texts made of what the readers look ahead for. Each was, or would be,
    // quadratic without its bound; the test process has a time limit.
    const std::size_t n = 100000;
    for (const char* unit : {"<", "<b", "</b>", "<b>", "*", "_a", "**a ", "&", "#", "$$", "fa:fa-",
                             "a ", "x", "<i>*", "<!--"}) {
        std::string text = "\"`";
        while (text.size() < n) text += unit;
        text += "`\"";
        LabelStyle style;
        style.wrap_width = 200.0;
        style.long_words = LongWords::Break;
        const Label label = make_label(text, {}, style);
        CHECK(label.line_count() < n);
    }
}
