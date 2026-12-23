// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The statements of an entity-relationship diagram, read along Mermaid's
// grammar:
//
//   entity     NAME [ "[" alias "]" ] [:::style[,style]]       NAME  word | "any text"
//   statement  entity [ "{" attributes "}" ]
//            | entity CARDINALITY LINE CARDINALITY entity [: label]
//   attribute  type name [PK|FK|UK [, …]] ["comment"]
//
// Cardinalities and lines are written in symbols or in words, and both may be
// mixed: `A ||--o{ B`, `A only one to zero or more B`, `A 1 optionally to 0+ B`.

#include "er_model.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "statement_cursor.hpp"

namespace cdiagram::detail::er {

namespace {

/// See kDeepestSpace in class_parse.cpp.
constexpr std::size_t kDeepestGroup = 24;

/// What a pair of brackets in an attribute may hold, in bytes.
constexpr std::size_t kLongestBracket = 2048;

const std::vector<std::string>& known_words() {
    static const std::vector<std::string> words = {"direction", "subgraph", "end",   "style",
                                                   "classDef",  "class",    "click", "title",
                                                   "accTitle",  "accDescr"};
    return words;
}

bool word_byte(char c) { return StatementCursor::word_byte(c); }

struct Spelling {
    std::string_view text;
    EndMark mark;
};

// Longest first where one is the beginning of another. A symbol means the same
// on either side of the line.
constexpr Spelling kSymbols[] = {
    {"|o", EndMark::ZeroOrOne}, {"o|", EndMark::ZeroOrOne},  {"||", EndMark::OnlyOne},
    {"}o", EndMark::ZeroOrMore}, {"o{", EndMark::ZeroOrMore}, {"}|", EndMark::OneOrMore},
    {"|{", EndMark::OneOrMore},
};
constexpr Spelling kPhrases[] = {
    {"one or zero", EndMark::ZeroOrOne},   {"zero or one", EndMark::ZeroOrOne},
    {"one or more", EndMark::OneOrMore},   {"one or many", EndMark::OneOrMore},
    {"many(1)", EndMark::OneOrMore},       {"1+", EndMark::OneOrMore},
    {"zero or more", EndMark::ZeroOrMore}, {"zero or many", EndMark::ZeroOrMore},
    {"many(0)", EndMark::ZeroOrMore},      {"0+", EndMark::ZeroOrMore},
    {"many", EndMark::ZeroOrMore},         {"only one", EndMark::OnlyOne},
    {"one", EndMark::OnlyOne},             {"1", EndMark::OnlyOne},
};

std::optional<EndMark> take_cardinality(StatementCursor& cursor) {
    for (const Spelling& symbol : kSymbols)
        if (cursor.take(symbol.text)) return symbol.mark;
    for (const Spelling& phrase : kPhrases)
        if (cursor.take_phrase(phrase.text)) return phrase.mark;
    return std::nullopt;
}

/// The line between two cardinalities: whether it is an identifying one.
std::optional<bool> take_line(StatementCursor& cursor) {
    if (cursor.take("--") || cursor.take_phrase("to")) return true;
    if (cursor.take("..") || cursor.take(".-") || cursor.take("-.") || cursor.take_phrase("optionally to"))
        return false;
    return std::nullopt;
}

/// The name of an entity: a word, which may contain `-` and `.`, or a text in
/// quotes.
std::optional<std::string> take_name(StatementCursor& cursor) {
    if (cursor.peek() == '"') {
        const std::size_t before = cursor.position();
        std::optional<std::string> name = cursor.take_quoted();
        if (name) *name = cworks::trim(*name);
        if (!name || name->empty()) {
            cursor.go(before);
            return std::nullopt;
        }
        return name;
    }
    std::string name;
    while (!cursor.at_end()) {
        const char c = cursor.peek();
        const bool joins = !name.empty() && (c == '-' || c == '.') && word_byte(cursor.peek(1));
        if (!word_byte(c) && !joins) break;
        name.push_back(c);
        cursor.advance();
    }
    if (name.empty()) return std::nullopt;
    return name;
}

/// One word of an attribute. What stands in its brackets belongs to it, blanks
/// and all: `decimal(10, 2)`, `List~string, int~`.
std::string take_word(StatementCursor& cursor) {
    std::string word;
    bool broken = false;
    while (!cursor.at_end()) {
        const char c = cursor.peek();
        if (StatementCursor::blank(c) || c == '"' || c == '}' || c == '{') break;
        const char close = c == '(' ? ')' : c == '[' ? ']' : '~';
        std::optional<std::string> inner;
        if (c == '(' || c == '[') inner = cursor.take_bracketed(c, close, kLongestBracket);
        else if (c == '~' && !word.empty() && !broken) inner = cursor.take_generic(kLongestBracket);
        if (inner) {
            word.push_back(c);
            word += *inner;
            word.push_back(close);
            continue;
        }
        broken = broken || c == '~';  // not closed here
        if (c == ',') break;
        word.push_back(c);
        cursor.advance();
    }
    return word;
}

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options)
        : document_(document), options_(options) {}

    Model read() {
        const std::vector<SourceLine>& statements = document_.statements();
        for (std::size_t i = 1; i < statements.size(); ++i) {
            line_ = statements[i].number;
            same_line_ = false;
            std::string_view text = statements[i].text;
            // What follows the end of a block on the same line is a statement.
            while (!text.empty()) text = trimmed(step(text));
        }
        finish();
        return std::move(model_);
    }

private:
    struct Reference {  ///< to an entity or subgraph that may come later
        std::string name;
        std::size_t line = 0;
        const char* what = "";
        std::optional<StyleProps> props{};
        StyleClassesPtr style_classes{};
        std::optional<LinkDirective> link{};
    };
    struct Mention {
        std::string name;
        bool quoted = false;
        std::optional<std::string> alias{};
        std::vector<std::string> style_classes{};
    };

    static std::string_view trimmed(std::string_view text) {
        while (!text.empty() && StatementCursor::blank(text.front())) text.remove_prefix(1);
        while (!text.empty() && StatementCursor::blank(text.back())) text.remove_suffix(1);
        return text;
    }

    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning,
                 at_line(document_.type_name(), line, what));
    }

    int group() const { return open_groups_.empty() ? -1 : open_groups_.back(); }

    std::size_t entity_of(const Mention& mention) {
        const auto [it, added] = by_name_.emplace(mention.name, model_.entities.size());
        if (added) model_.entities.push_back({mention.name, std::nullopt, false, {}, group(), line_});
        Entity& entity = model_.entities[it->second];
        entity.quoted = entity.quoted || mention.quoted;
        if (entity.group < 0) entity.group = group();
        if (mention.alias) {
            if (entity.alias && *entity.alias != *mention.alias)
                warn(line_, "entity '" + entity.name + "' is already shown as '" + excerpt(*entity.alias) +
                                "' (kept)");
            else
                entity.alias = mention.alias;
        }
        give(entity.name, mention.style_classes);
        return it->second;
    }

    Reference& refer(const std::string& name, const char* what) {
        references_.push_back({name, line_, what});
        return references_.back();
    }

    /// `:::a:::b` behind a name.
    void give(const std::string& name, const std::vector<std::string>& style_classes) {
        if (style_classes.empty()) return;
        refer(name, "").style_classes =
            std::make_shared<const StyleClasses>(StyleClasses{style_classes, line_});
    }

    std::optional<Mention> take_mention(StatementCursor& cursor) const {
        const bool quoted = cursor.peek() == '"';
        const std::optional<std::string> name = take_name(cursor);
        if (!name) return std::nullopt;
        Mention mention{*name, quoted};
        for (;;) {
            const std::size_t before = cursor.position();
            cursor.skip_blanks();
            if (cursor.peek() == '[') {
                std::optional<std::string> alias = cursor.take_bracketed('[', ']');
                if (alias && !cworks::trim(*alias).empty()) {
                    mention.alias = cworks::trim(*alias);
                    continue;
                }
                if (alias) continue;
            } else if (cursor.take(":::")) {
                std::vector<std::string> names = take_style_names(cursor);
                if (!names.empty()) {
                    mention.style_classes.insert(mention.style_classes.end(), names.begin(), names.end());
                    continue;
                }
            }
            cursor.go(before);
            return mention;
        }
    }

    static std::vector<std::string> take_style_names(StatementCursor& cursor) {
        std::vector<std::string> names;
        do {
            cursor.skip_blanks();
            std::string name;
            while (!cursor.at_end() && (word_byte(cursor.peek()) || cursor.peek() == '-')) {
                name.push_back(cursor.peek());
                cursor.advance();
            }
            if (name.empty()) break;
            names.push_back(std::move(name));
        } while (cursor.take(","));
        return names;
    }

    /// Read one statement at the beginning of `text` and return what is left
    /// behind it: nothing, or what follows a block.
    std::string_view step(std::string_view text) {
        StatementCursor cursor(text);
        if (block_) {
            attribute_line(cursor);
            return cursor.rest();
        }
        while (!text.empty() && (text.back() == ';' || StatementCursor::blank(text.back())))
            text.remove_suffix(1);
        if (text.empty()) return text;
        cursor = StatementCursor(text);
        // Entities first: a word such as `style` or `end` with a cardinality
        // behind it is the name of one.
        if (relation(cursor) || keyword(cursor) || entity(cursor)) {
            cursor.skip_blanks();
            if (block_ || cursor.at_end()) return cursor.rest();
            warn(line_, "'" + excerpt(std::string(cursor.rest())) + "' is not understood here (ignored)");
            return {};
        }
        diagnose_unrecognized(options_, document_.type_name(), line_, std::string(text), known_words());
        return {};
    }

    // -- entities and relations ------------------------------------------------------

    bool relation(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        const std::optional<Mention> from = take_mention(cursor);
        cursor.skip_blanks();
        const std::optional<EndMark> from_mark = from ? take_cardinality(cursor) : std::nullopt;
        cursor.skip_blanks();
        const std::optional<bool> identifying = from_mark ? take_line(cursor) : std::nullopt;
        cursor.skip_blanks();
        const std::optional<EndMark> to_mark = identifying ? take_cardinality(cursor) : std::nullopt;
        cursor.skip_blanks();
        const std::optional<Mention> to = to_mark ? take_mention(cursor) : std::nullopt;
        cursor.skip_blanks();
        if (!to || !(cursor.at_end() || cursor.peek() == ':')) {
            cursor.go(begin);
            return false;
        }
        Relation relation;
        relation.line = line_;
        relation.from_mark = *from_mark;
        relation.to_mark = *to_mark;
        relation.identifying = *identifying;
        if (cursor.take(":")) {
            relation.label = cworks::trim(std::string(cursor.rest()));
            cursor.advance(cursor.rest().size());
        } else {
            diagnose(options_, cworks::Diagnostic::Severity::Note,
                     at_line(document_.type_name(), line_,
                             "Mermaid wants a label behind a relation, ': \"\"' for none (drawn without one)"));
        }
        model_.relations.push_back(std::move(relation));
        // Which of the names are subgraphs is known at the end (bind_ends).
        ends_.push_back({from->name, to->name});
        for (const Mention* mention : {&*from, &*to}) {
            if (group_by_id_.count(mention->name) == 0) {
                entity_of(*mention);
                continue;
            }
            give(mention->name, mention->style_classes);
        }
        return true;
    }

    bool entity(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        const std::optional<Mention> mention = take_mention(cursor);
        cursor.skip_blanks();
        const bool block = mention && cursor.take("{");
        // `style` alone is a statement that was not finished, and no entity.
        const auto& words = known_words();
        const bool unfinished = mention && !block && !mention->alias && mention->style_classes.empty() &&
                                std::find(words.begin(), words.end(), mention->name) != words.end();
        if (!mention || unfinished || !(block || cursor.at_end())) {
            cursor.go(begin);
            return false;
        }
        const std::size_t index = entity_of(*mention);
        Entity& one = model_.entities[index];
        one.line = line_;
        if (group() >= 0 && one.group != group())
            warn(line_, "entity '" + excerpt(one.name) + "' already stands in the subgraph '" +
                            excerpt(model_.groups[static_cast<std::size_t>(one.group)].id) + "' and stays there");
        declared_.insert(mention->name);
        if (block) {
            block_ = index;
            block_line_ = line_;
            same_line_ = true;
        }
        return true;
    }

    /// The attributes on one line of a block, which may close it.
    void attribute_line(StatementCursor& cursor) {
        std::vector<Attribute>& attributes = model_.entities[*block_].attributes;
        bool first = true;
        for (;;) {
            cursor.skip_blanks();
            if (cursor.at_end()) return;
            if (cursor.take("}")) {
                block_.reset();
                return;
            }
            // One attribute stands on a line, unless the block does as well.
            if (!first && !same_line_) {
                const std::string_view rest = cursor.rest();
                const std::size_t close = rest.find('}');
                const std::string_view extra = trimmed(rest.substr(0, close));
                warn(line_, "'" + excerpt(std::string(extra)) + "' behind the attribute '" +
                                excerpt(attributes.back().name) + "' is not understood (ignored)");
                cursor.advance(close == std::string_view::npos ? rest.size() : close);
                continue;
            }
            first = false;
            Attribute attribute;
            attribute.line = line_;
            attribute.type = take_word(cursor);
            if (attribute.type.empty()) {  // a quote or a brace that begins nothing
                const std::string_view rest = cursor.rest();
                const std::size_t close = rest.find('}');
                warn(line_, "'" + excerpt(std::string(trimmed(rest.substr(0, close)))) +
                                "' is no attribute: type name [PK, FK, UK] [\"comment\"] (ignored)");
                cursor.advance(close == std::string_view::npos ? rest.size() : close);
                continue;
            }
            cursor.skip_blanks();
            attribute.name = take_word(cursor);
            if (attribute.name.empty())
                warn(line_, "the attribute '" + excerpt(attribute.type) + "' has no name behind its type");
            attribute.keys = take_keys(cursor);
            cursor.skip_blanks();
            if (const std::optional<std::string> comment = cursor.take_quoted())
                attribute.comment = cworks::trim(*comment);
            attributes.push_back(std::move(attribute));
        }
    }

    static std::string take_keys(StatementCursor& cursor) {
        std::string keys;
        for (;;) {
            const std::size_t before = cursor.position();
            cursor.skip_blanks();
            if (!keys.empty()) {
                cursor.take(",");
                cursor.skip_blanks();
            }
            const std::string word = take_word(cursor);
            if (word != "PK" && word != "FK" && word != "UK") {
                cursor.go(before);
                return keys;
            }
            if (!keys.empty()) keys += ", ";
            keys += word;
        }
    }

    // -- the statements that begin with a word -------------------------------------------

    bool keyword(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        std::string word;
        while (word_byte(cursor.peek())) {
            word.push_back(cursor.peek());
            cursor.advance();
        }
        const bool more = cursor.skip_blanks();
        if (word == "end" && cursor.at_end()) {
            if (open_groups_.empty()) {
                warn(line_, "'end' closes nothing (ignored)");
            } else {
                open_groups_.pop_back();
                group_lines_.pop_back();
            }
            return true;
        }
        bool known = false;
        if (more && cursor.peek() != '{') {
            if (word == "direction") known = direction(cursor);
            else if (word == "subgraph") known = open_group(cursor);
            else if (word == "style" || word == "class") known = style(cursor, word);
            else if (word == "classDef") known = define(cursor);
            else if (word == "click") known = click(cursor);
        }
        if (!known) cursor.go(begin);
        return known;
    }

    bool direction(StatementCursor& cursor) {
        const std::string word = cworks::trim(std::string(cursor.rest()));
        cursor.advance(cursor.rest().size());
        const std::optional<FlowDir> dir = parse_direction(word);
        if (!dir) warn(line_, "'" + excerpt(word) + "' is no direction: TB, BT, LR or RL (ignored)");
        else {
            once_[group()](options_, document_.type_name(), line_, "direction");
            (group() >= 0 ? model_.groups[static_cast<std::size_t>(group())].dir : model_.dir) = dir;
        }
        return true;
    }

    /// `subgraph id`, `subgraph "Id with blanks"`, `subgraph id [Title]`.
    bool open_group(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        std::optional<std::string> id = take_name(cursor);
        cursor.skip_blanks();
        std::optional<std::string> title;
        if (id && cursor.peek() == '[') title = cursor.take_bracketed('[', ']');
        cursor.skip_blanks();
        if (!id || !cursor.at_end()) {
            // Several words without quotes: Mermaid refuses them, but there is
            // only one thing they can mean.
            cursor.go(begin);
            id = cworks::trim(std::string(cursor.rest()));
            title.reset();
            cursor.advance(cursor.rest().size());
            warn(line_, "the title '" + excerpt(*id) + "' of the subgraph has to stand in quotes for Mermaid");
        }
        if (open_groups_.size() >= kDeepestGroup) {
            warn(line_, "subgraphs are drawn " + std::to_string(kDeepestGroup) + " deep; '" + excerpt(*id) +
                            "' is left out as a frame");
            open_groups_.push_back(group());
            group_lines_.push_back(line_);
            return true;
        }
        const auto [it, added] = group_by_id_.emplace(*id, static_cast<int>(model_.groups.size()));
        if (added) {
            model_.groups.push_back({*id, title ? cworks::trim(*title) : *id, group(), std::nullopt, line_});
        } else {
            warn(line_, "a subgraph '" + excerpt(*id) + "' exists already; what follows joins it");
        }
        open_groups_.push_back(it->second);
        group_lines_.push_back(line_);
        return true;
    }

    /// `style A,B fill:…` and `class A,B name,name`.
    bool style(StatementCursor& cursor, const std::string& word) {
        std::vector<std::string> names;
        bool complete = false;
        for (;;) {
            cursor.skip_blanks();
            const std::optional<std::string> name = take_name(cursor);
            if (!name) break;
            names.push_back(*name);
            const std::size_t behind = cursor.position();
            cursor.skip_blanks();
            if (!cursor.take(",")) {
                cursor.go(behind);
                complete = true;
                break;
            }
        }
        cursor.skip_blanks();
        const std::string rest = cworks::trim(std::string(cursor.rest()));
        cursor.advance(cursor.rest().size());
        if (!complete || rest.empty()) {
            warn(line_, "'" + word + "' needs the names of entities and " +
                            (word == "style" ? "properties such as fill:#f96" : "the name of a style class") +
                            " (ignored)");
            return true;
        }
        if (word == "style") {
            const StyleProps props = parse_style_props(rest, options_, document_.type_name(), line_, StyleVocabulary::WithFont);
            for (const std::string& name : names) refer(name, "style").props = props;
        } else {
            const auto given =
                std::make_shared<const StyleClasses>(StyleClasses{split_commas(rest), line_});
            for (const std::string& name : names) refer(name, "class").style_classes = given;
        }
        return true;
    }

    bool define(StatementCursor& cursor) {
        const std::string statement = "classDef " + std::string(cursor.rest());
        cursor.advance(cursor.rest().size());
        // One sheet for the entities and one for the frames; the problems of
        // the definition are reported once.
        parse_style_statement(statement, model_.styles, options_, document_.type_name(), line_, "class",
                              StyleVocabulary::WithFont);
        parse_style_statement(statement, model_.group_styles, RenderOptions{}, document_.type_name(), line_, "class",
                              StyleVocabulary::WithFont);
        return true;
    }

    bool click(StatementCursor& cursor) {
        const std::optional<std::string> name = take_name(cursor);
        if (!name) return false;
        cursor.skip_blanks();
        LinkDirective link;
        const bool parsed = parse_click_action(cursor.rest(), link);
        cursor.advance(cursor.rest().size());
        if (parsed && link.callback)
            diagnose_unsupported(options_, document_.type_name(), line_, "click",
                                 "callbacks are not rendered in a static export");
        else if (link.href.empty())
            warn(line_, "'click " + excerpt(*name) + "' has no address (ignored)");
        else
            refer(*name, "click").link = std::move(link);
        return true;
    }

    // -- the end ----------------------------------------------------------------

    void finish() {
        if (block_)
            warn(block_line_, "the attributes of '" + excerpt(model_.entities[*block_].name) +
                                  "' are never closed with '}'");
        if (!open_groups_.empty()) warn(group_lines_.back(), "the subgraph is never closed with 'end'");
        bind_ends();
        for (const Reference& reference : references_) settle(reference);
        model_.styles.report_undefined(options_, document_.type_name());
        model_.group_styles.report_undefined(options_, document_.type_name());
        if (model_.entities.empty()) throw Error(cworks::validation_failed("erDiagram: no entities"));
    }

    /// A name in a relation that a subgraph has as well means the subgraph,
    /// wherever that is opened: the entity made for the name goes.
    void bind_ends() {
        std::vector<int> place(model_.entities.size(), -1);
        std::vector<Entity> kept;
        for (std::size_t i = 0; i < model_.entities.size(); ++i) {
            Entity& entity = model_.entities[i];
            if (group_by_id_.count(entity.name) != 0 && declared_.count(entity.name) == 0) continue;
            place[i] = static_cast<int>(kept.size());
            kept.push_back(std::move(entity));
        }
        model_.entities = std::move(kept);
        const auto end_of = [&](const std::string& name) {
            const auto it = by_name_.find(name);
            const int index = it == by_name_.end() ? -1 : place[it->second];
            return index >= 0 ? DagEnd(index) : DagEnd::on_cluster(group_by_id_.at(name));
        };
        for (std::size_t k = 0; k < ends_.size(); ++k) {
            model_.relations[k].from = end_of(ends_[k].first);
            model_.relations[k].to = end_of(ends_[k].second);
        }
        for (auto it = by_name_.begin(); it != by_name_.end();) {
            if (place[it->second] < 0) it = by_name_.erase(it);
            else ++it;
        }
    }

    void settle(const Reference& reference) {
        const bool is_entity = by_name_.count(reference.name) != 0;
        const bool is_group = !is_entity && group_by_id_.count(reference.name) != 0;
        if (!is_entity && !(is_group && !reference.link)) {
            warn(reference.line, std::string("'") + reference.what + " " + excerpt(reference.name) +
                                     "' names nothing in the diagram (ignored)");
            return;
        }
        StyleSheet& sheet = is_entity ? model_.styles : model_.group_styles;
        if (reference.props) sheet.style(reference.name, *reference.props);
        if (reference.style_classes) sheet.assign(reference.name, reference.style_classes);
        if (reference.link && !model_.links.insert_or_assign(reference.name, *reference.link).second)
            warn(reference.line, "entity '" + reference.name + "' has another link already; this one counts");
    }

    const Document& document_;
    const RenderOptions& options_;
    Model model_;
    std::map<std::string, std::size_t> by_name_;
    std::set<std::string> declared_;  ///< entities with a statement of their own
    std::map<std::string, int> group_by_id_;
    std::vector<int> open_groups_;          ///< the innermost last
    std::vector<std::size_t> group_lines_;  ///< where each of them was opened
    std::vector<Reference> references_;
    std::map<int, OncePerDiagram> once_;  ///< by subgraph, -1 = the diagram
    std::vector<std::pair<std::string, std::string>> ends_;  ///< the names each relation joins
    std::optional<std::size_t> block_;  ///< the entity whose attributes follow
    std::size_t block_line_ = 0;
    bool same_line_ = false;  ///< the block was opened on this line
    std::size_t line_ = 0;
};

} // namespace

Model parse(const Document& document, const RenderOptions& options) {
    return Parser(document, options).read();
}

} // namespace cdiagram::detail::er
