// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The statements of a sequence diagram. Keywords are read without regard to
// case, as Mermaid reads them.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <map>
#include <string_view>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>
#include <cworks/text.hpp>
#include <cworks/yaml.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "sequence_model.hpp"

namespace cdiagram::detail::sequence {

namespace {

constexpr const char* kType = "sequence";

struct ArrowToken {
    std::string_view token;
    Arrow arrow;
};

// Longest first, so that `-->>` wins over `-->`.
constexpr std::array<ArrowToken, 30> kArrows{{
    {"<<-->>", {Head::Filled, Head::Filled, true}},
    {"<<->>", {Head::Filled, Head::Filled, false}},
    {"-->>", {Head::None, Head::Filled, true}},
    {"--|\\", {Head::None, Head::TopHalf, true}},
    {"--|/", {Head::None, Head::BottomHalf, true}},
    {"--\\\\", {Head::None, Head::TopStick, true}},
    {"--//", {Head::None, Head::BottomStick, true}},
    {"/|--", {Head::TopHalf, Head::None, true}},
    {"\\|--", {Head::BottomHalf, Head::None, true}},
    {"//--", {Head::TopStick, Head::None, true}},
    {"\\\\--", {Head::BottomStick, Head::None, true}},
    {"->>", {Head::None, Head::Filled, false}},
    {"-->", {Head::None, Head::None, true}},
    {"--x", {Head::None, Head::Cross, true}},
    {"--X", {Head::None, Head::Cross, true}},
    {"--)", {Head::None, Head::Open, true}},
    {"--\\", {Head::None, Head::TopStick, true}},
    {"-|\\", {Head::None, Head::TopHalf, false}},
    {"-|/", {Head::None, Head::BottomHalf, false}},
    {"-\\\\", {Head::None, Head::TopStick, false}},
    {"-//", {Head::None, Head::BottomStick, false}},
    {"/|-", {Head::TopHalf, Head::None, false}},
    {"\\|-", {Head::BottomHalf, Head::None, false}},
    {"//-", {Head::TopStick, Head::None, false}},
    {"\\\\-", {Head::BottomStick, Head::None, false}},
    {"->", {Head::None, Head::None, false}},
    {"-x", {Head::None, Head::Cross, false}},
    {"-X", {Head::None, Head::Cross, false}},
    {"-)", {Head::None, Head::Open, false}},
    {"-\\", {Head::None, Head::TopStick, false}},
}};

const std::vector<std::string>& known_words() {
    static const std::vector<std::string> words = {
        "participant", "actor", "create", "destroy", "box",      "end",    "activate",
        "deactivate",  "note",  "loop",   "alt",     "else",     "opt",    "par",
        "and",         "critical", "option", "break", "rect",    "autonumber", "link",
        "links",       "title"};
    return words;
}

std::string rest_after(const std::string& line, std::size_t word) {
    return cworks::trim(line.substr(word));
}

/// The text of a message, note, alias or block, without its `wrap:`.
Text read_text(const std::string& raw, std::size_t line) {
    Text out;
    out.line = line;
    out.source = cworks::trim(raw);
    for (const auto& [prefix, wrap] : {std::pair<std::string_view, bool>{"wrap:", true},
                                       std::pair<std::string_view, bool>{"nowrap:", false}}) {
        if (out.source.size() < prefix.size()) continue;
        const bool same = std::equal(prefix.begin(), prefix.end(), out.source.begin(),
                                     [](char a, char b) { return a == (b | 0x20) || a == b; });
        if (!same) continue;
        out.wrap = wrap;
        out.source = cworks::trim(out.source.substr(prefix.size()));
        break;
    }
    return out;
}

class Parser {
public:
    Parser(const Document& source, const RenderOptions& options, bool numbered)
        : source_(source), options_(options), numbered_(numbered) {}

    Model read() {
        for_each_statement(source_, options_, known_words(),
                           [this](const SourceLine& line) { return statement(line); });
        finish();
        if (model_.participants.empty())
            throw Error(cworks::validation_failed("sequence: no participants"));
        return std::move(model_);
    }

private:
    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(kType, line, what));
    }

    /// The index of participant `id`, which exists from its first mention.
    std::size_t participant(const std::string& id, std::size_t line) {
        const auto [it, added] = by_id_.emplace(id, model_.participants.size());
        if (added) model_.participants.push_back({id, Text{id, std::nullopt, line}, ActorKind::Box});
        return it->second;
    }

    Step& add(StepKind kind, std::size_t line) {
        Step step;
        step.kind = kind;
        step.line = line;
        model_.steps.push_back(std::move(step));
        return model_.steps.back();
    }

    bool statement(const SourceLine& source) {
        const std::string& line = source.text;
        const std::size_t number = source.number;
        if (starts_word_ci(line, "participant"))
            return declare(rest_after(line, 11), number, ActorKind::Box, StepKind::Message);
        if (starts_word_ci(line, "actor"))
            return declare(rest_after(line, 5), number, ActorKind::Person, StepKind::Message);
        if (starts_word_ci(line, "create")) return create(rest_after(line, 6), number);
        if (starts_word_ci(line, "destroy")) {
            const std::string id = rest_after(line, 7);
            if (id.empty()) return false;
            if (by_id_.count(id) == 0) {
                warn(number, "'destroy " + excerpt(id) + "' names no participant (ignored)");
                return true;
            }
            const std::size_t actor = participant(id, number);
            add(StepKind::Destroy, number).actor = actor;
            return true;
        }
        if (block(line, number)) return true;
        if (starts_word_ci(line, "activate") || starts_word_ci(line, "deactivate")) {
            const bool on = starts_word_ci(line, "activate");
            const std::string id = rest_after(line, on ? 8 : 10);
            if (id.empty()) return false;
            const std::size_t actor = participant(id, number);
            add(on ? StepKind::Activate : StepKind::Deactivate, number).actor = actor;
            return true;
        }
        if (starts_word_ci(line, "autonumber")) {
            autonumber(rest_after(line, 10), number);
            return true;
        }
        if (starts_word_ci(line, "links")) return links(rest_after(line, 5), number);
        if (starts_word_ci(line, "link")) return link(line, number);
        if (starts_word_ci(line, "properties") || starts_word_ci(line, "details")) {
            diagnose_unsupported(options_, kType, number, line.substr(0, line.find_first_of(" \t")),
                                 "a picture has no participant menu to show it in");
            return true;
        }
        if (starts_word_ci(line, "note")) return note(rest_after(line, 4), number);
        return message(line, number);
    }

    // -- participants ------------------------------------------------------------

    /// `X`, `X as Label`, `X@{ "type": "database" } as Label`. Returns the
    /// participant through `declared`.
    bool declare(const std::string& text, std::size_t line, ActorKind kind, StepKind how) {
        std::string id = text;
        std::optional<Text> label;
        const std::size_t config = id.find("@{");
        std::size_t close = 0;
        if (config != std::string::npos) {
            close = id.find('}', config);
            if (close == std::string::npos) return false;
        }
        const std::string lowered = lower(id);
        if (const std::size_t as = lowered.find(" as ", close); as != std::string::npos) {
            label = read_text(id.substr(as + 4), line);
            id = id.substr(0, as);
        }
        if (config != std::string::npos) {
            const std::string settings = id.substr(config + 1, close - config);
            id = id.substr(0, config);
            read_settings(settings, line, kind, label);
        }
        id = cworks::trim(id);
        if (id.empty()) return false;
        const bool known = by_id_.count(id) != 0;
        const std::size_t index = participant(id, line);
        Participant& declared = model_.participants[index];
        if (!known || kind != ActorKind::Box) declared.kind = kind;
        if (label && !label->source.empty()) {
            // Until it is given a name, a participant is called by its id.
            const std::string& before = declared.label.source;
            if (before != declared.id && before != label->source)
                warn(line, "participant '" + excerpt(id) + "' is called '" + excerpt(before) +
                               "' in line " + std::to_string(declared.label.line) +
                               "; this name counts");
            declared.label = *label;
        }
        if (group_open_) {
            Group& group = model_.groups.back();
            group.first = group.has_members ? std::min(group.first, index) : index;
            group.last = group.has_members ? std::max(group.last, index) : index;
            group.has_members = true;
        }
        if (how == StepKind::Create) {
            if (known)
                warn(line, "participant '" + excerpt(id) + "' exists before it is created");
            else
                add(StepKind::Create, line).actor = index;
        }
        return true;
    }

    static std::string lower(std::string text) {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return text;
    }

    void read_settings(const std::string& settings, std::size_t line, ActorKind& kind,
                       std::optional<Text>& label) const {
        cworks::YamlNode parsed;
        try {
            parsed = cworks::parse_yaml(settings);
        } catch (const std::exception&) {
            parsed = cworks::YamlNode{};
        }
        if (!parsed.is_map()) {
            warn(line, "the settings '@" + excerpt(settings) + "' are not {key: value} (ignored)");
            return;
        }
        static const std::map<std::string, ActorKind, std::less<>> kinds = {
            {"participant", ActorKind::Box},     {"actor", ActorKind::Person},
            {"boundary", ActorKind::Boundary},   {"control", ActorKind::Control},
            {"entity", ActorKind::Entity},       {"database", ActorKind::Database},
            {"collections", ActorKind::Collections}, {"queue", ActorKind::Queue}};
        for (const auto& entry : parsed.map) {
            const std::string& value = entry.second.scalar;
            if (entry.first == "type") {
                if (const auto found = kinds.find(value); found != kinds.end()) {
                    kind = found->second;
                    continue;
                }
                std::vector<std::string> names;
                for (const auto& known : kinds) names.push_back(known.first);
                const std::string close = cworks::closest_match(value, names);
                warn(line, "unknown participant type '" + excerpt(value) + "'" +
                               (close.empty() ? "" : " — did you mean '" + close + "'?") +
                               " (drawn as a box)");
            } else if (entry.first == "alias") {
                if (!label) label = read_text(value, line);
            } else {
                warn(line, "unknown participant setting '" + excerpt(entry.first) + "' (ignored)");
            }
        }
    }

    bool create(const std::string& text, std::size_t line) {
        if (starts_word_ci(text, "participant"))
            return declare(rest_after(text, 11), line, ActorKind::Box, StepKind::Create);
        if (starts_word_ci(text, "actor"))
            return declare(rest_after(text, 5), line, ActorKind::Person, StepKind::Create);
        return false;
    }

    // -- groups and blocks ---------------------------------------------------------

    /// A colour at the start of `text` — a name or `rgb(…)` — and take it off.
    static std::optional<Color> leading_color(std::string& text) {
        std::size_t end = text.find_first_of(" \t");
        if (const std::size_t open = text.find('('); open != std::string::npos && open < end) {
            const std::size_t close = text.find(')', open);
            if (close == std::string::npos) return std::nullopt;
            end = close + 1;
        }
        const std::string word = text.substr(0, end);
        const std::optional<Color> color = lower(word) == "transparent"
                                               ? std::optional<Color>(cplot::colors::transparent)
                                               : cplot::parse_css_color(word);
        if (color) text = end == std::string::npos ? std::string() : cworks::trim(text.substr(end));
        return color;
    }

    bool block(const std::string& line, std::size_t number) {
        struct Word {
            std::string_view word;
            BlockType type;
        };
        static constexpr Word kStarts[] = {
            {"alt", BlockType::Alt},           {"opt", BlockType::Opt},
            {"loop", BlockType::Loop},         {"par_over", BlockType::Par},
            {"par", BlockType::Par},           {"critical", BlockType::Critical},
            {"break", BlockType::Break},       {"rect", BlockType::Band}};
        for (const Word& start : kStarts) {
            if (!starts_word_ci(line, start.word)) continue;
            Step& step = add(StepKind::BlockStart, number);
            step.block = start.type;
            std::string text = rest_after(line, start.word.size());
            if (start.type == BlockType::Band) {
                step.color = leading_color(text);
                if (!text.empty())
                    warn(number, "unrecognized rect colour '" + excerpt(text) +
                                     "' (band drawn in a neutral tint)");
            } else {
                step.text = read_text(text, number);
            }
            open_.push_back({start.type, number});
            return true;
        }
        static constexpr Word kDividers[] = {{"else", BlockType::Alt},
                                             {"and", BlockType::Par},
                                             {"option", BlockType::Critical}};
        for (const Word& divider : kDividers) {
            if (!starts_word_ci(line, divider.word)) continue;
            const std::string word(divider.word);
            if (open_.empty() || open_.back().type == BlockType::Band) {
                warn(number, "'" + word + "' outside a control block (ignored)");
                return true;
            }
            if (open_.back().type != divider.type)
                warn(number, "'" + word + "' does not belong to the block opened on line " +
                                 std::to_string(open_.back().line));
            Step& step = add(StepKind::BlockDivider, number);
            step.text = read_text(rest_after(line, divider.word.size()), number);
            return true;
        }
        if (starts_word_ci(line, "end") && line.size() == 3) {
            if (group_open_) {
                group_open_ = false;
            } else if (open_.empty()) {
                warn(number, "'end' without a matching block (ignored)");
            } else {
                open_.pop_back();
                add(StepKind::BlockEnd, number);
            }
            return true;
        }
        if (starts_word_ci(line, "box")) {
            if (group_open_) warn(number, "a box inside a box: the first one ends here");
            Group group;
            std::string text = rest_after(line, 3);
            group.fill = leading_color(text);
            group.label = read_text(text, number);
            model_.groups.push_back(std::move(group));
            group_open_ = true;
            return true;
        }
        return false;
    }

    // -- numbers, links, notes -------------------------------------------------------

    /// `autonumber`, `autonumber off`, `autonumber 10`, `autonumber 10 5`.
    /// Numbers have up to two decimals and are counted in hundredths, which
    /// adds up exactly.
    void autonumber(const std::string& text, std::size_t line) {
        if (lower(text) == "off") {
            numbered_ = false;
            return;
        }
        numbered_ = true;
        const std::size_t space = text.find_first_of(" \t");
        const std::string values[2] = {
            text.substr(0, space),
            space == std::string::npos ? std::string() : cworks::trim(text.substr(space))};
        std::int64_t* const targets[2] = {&next_number_, &number_step_};
        const char* const names[2] = {"start", "step"};
        for (std::size_t i = 0; i < 2; ++i) {
            if (values[i].empty()) continue;
            double value = 0.0;
            if (parse_number(values[i], value) && value >= 0.0 && value <= 1e9)
                *targets[i] = static_cast<std::int64_t>(std::floor(value * 100.0 + 0.5));
            else
                warn(line, std::string("autonumber ") + names[i] + " '" + excerpt(values[i]) +
                               "' is not a number of zero or more (ignored)");
        }
    }

    static std::string hundredths(std::int64_t value) {
        std::string out = cworks::format_int(value / 100);
        const std::int64_t rest = value % 100;
        if (rest == 0) return out;
        out += '.';
        out += static_cast<char>('0' + rest / 10);
        if (rest % 10 != 0) out += static_cast<char>('0' + rest % 10);
        return out;
    }

    void add_link(const std::string& id, LinkDirective link, std::size_t line) {
        const std::size_t index = participant(id, line);
        const std::string title = link.title;
        if (!model_.links.emplace(model_.participants[index].id, std::move(link)).second)
            warn(line, "participant '" + excerpt(id) + "' has a link already; '" + excerpt(title) +
                           "' is left out, because a picture has no menu to choose from");
    }

    bool link(const std::string& line, std::size_t number) {
        std::string id;
        LinkDirective link;
        // The keyword is read here, in any case; the rest there.
        if (!parse_sequence_link_statement("link" + line.substr(4), id, link) || link.href.empty())
            return false;
        add_link(id, std::move(link), number);
        return true;
    }

    bool links(const std::string& text, std::size_t line) {
        const std::size_t colon = text.find(':');
        if (colon == std::string::npos) return false;
        const std::string id = cworks::trim(text.substr(0, colon));
        cworks::YamlNode parsed;
        try {
            parsed = cworks::parse_yaml(cworks::trim(text.substr(colon + 1)));
        } catch (const std::exception&) {
            return false;
        }
        if (id.empty() || !parsed.is_map() || parsed.map.empty()) return false;
        for (const auto& entry : parsed.map) {
            LinkDirective link;
            link.title = entry.first;
            link.href = entry.second.scalar;
            if (link.href.empty())
                warn(line, "the link '" + excerpt(entry.first) + "' has no address (ignored)");
            else
                add_link(id, std::move(link), line);
        }
        return true;
    }

    /// `left of X: text`, `right of X: text`, `over X[, Y …]: text`.
    bool note(const std::string& text, std::size_t line) {
        const std::size_t colon = text.find(':');
        if (colon == std::string::npos) {
            warn(line, "a note needs ': text' (ignored)");
            return true;
        }
        const std::string head = cworks::trim(text.substr(0, colon));
        Step step;
        step.kind = StepKind::Note;
        step.line = line;
        step.text = read_text(text.substr(colon + 1), line);
        std::string targets;
        if (starts_word_ci(head, "left of")) {
            step.place = NotePlace::LeftOf;
            targets = head.substr(7);
        } else if (starts_word_ci(head, "right of")) {
            step.place = NotePlace::RightOf;
            targets = head.substr(8);
        } else if (starts_word_ci(head, "over")) {
            step.place = NotePlace::Over;
            targets = head.substr(4);
        } else {
            warn(line, "a note stands 'left of', 'right of' or 'over' a participant (ignored)");
            return true;
        }
        bool any = false;
        std::size_t start = 0;
        while (start <= targets.size()) {
            const std::size_t end = std::min(targets.find(',', start), targets.size());
            const std::string id = cworks::trim(targets.substr(start, end - start));
            start = end + 1;
            if (id.empty()) continue;
            const std::size_t index = participant(id, line);
            step.first = any ? std::min(step.first, index) : index;
            step.last = any ? std::max(step.last, index) : index;
            any = true;
        }
        if (!any) {
            warn(line, "a note needs the participant it belongs to (ignored)");
            return true;
        }
        model_.steps.push_back(std::move(step));
        return true;
    }

    // -- messages ----------------------------------------------------------------------

    struct Found {
        std::size_t at = 0;
        const ArrowToken* token = nullptr;
    };

    /// The arrow in `head`, the statement up to its colon. A participant's
    /// name may itself hold what looks like one (`web-x1->>db`), so among
    /// several the one between two known participants counts, else the first
    /// that cannot be part of a name.
    Found find_arrow(const std::string& head) const {
        std::vector<Found> all;
        for (std::size_t i = 0; i < head.size();) {
            const auto token =
                std::find_if(kArrows.begin(), kArrows.end(), [&](const ArrowToken& arrow) {
                    return head.compare(i, arrow.token.size(), arrow.token) == 0;
                });
            if (token == kArrows.end()) {
                ++i;
                continue;
            }
            all.push_back({i, &*token});
            i += token->token.size();
        }
        if (all.empty()) return {};
        for (const Found& found : all) {
            Step unused;
            const auto [left, right] = ends(head, found, unused);
            if (by_id_.count(left) != 0 && by_id_.count(right) != 0) return found;
        }
        for (const Found& found : all)
            if (std::isalpha(static_cast<unsigned char>(found.token->token.back())) == 0)
                return found;
        return all.front();
    }

    /// The two names around an arrow, with what stands between name and arrow
    /// taken off and noted in `step`.
    static std::pair<std::string, std::string> ends(const std::string& head, const Found& found,
                                                    Step& step) {
        std::string left = cworks::trim(head.substr(0, found.at));
        std::string right = cworks::trim(head.substr(found.at + found.token->token.size()));
        if (left.size() > 2 && left.compare(left.size() - 2, 2, "()") == 0) {
            step.central_from = true;
            left = cworks::trim(left.substr(0, left.size() - 2));
        }
        while (!right.empty()) {
            if (right.front() == '+') {
                step.activates = true;
                right = cworks::trim(right.substr(1));
            } else if (right.front() == '-') {
                step.deactivates = true;
                right = cworks::trim(right.substr(1));
            } else if (right.compare(0, 2, "()") == 0) {
                step.central_to = true;
                right = cworks::trim(right.substr(2));
            } else {
                break;
            }
        }
        return {left, right};
    }

    bool message(const std::string& line, std::size_t number) {
        const std::size_t colon = line.find(':');
        const std::string head = line.substr(0, colon);
        const Found found = find_arrow(head);
        if (found.token == nullptr) return false;
        Step step;
        step.kind = StepKind::Message;
        step.line = number;
        step.arrow = found.token->arrow;
        const auto [from, to] = ends(head, found, step);
        if (from.empty() || to.empty()) return false;
        if (colon != std::string::npos) step.text = read_text(line.substr(colon + 1), number);
        step.from = participant(from, number);
        step.to = participant(to, number);
        if (numbered_) step.number = hundredths(next_number_);
        // Every message counts, whether numbers are shown at that point or not.
        next_number_ += number_step_;
        model_.steps.push_back(std::move(step));
        return true;
    }

    /// Close what is still open, and check that every participant that is
    /// created or destroyed has the message that does it.
    void finish() {
        for (; !open_.empty(); open_.pop_back()) {
            warn(open_.back().line, "unterminated control block (missing 'end')");
            add(StepKind::BlockEnd, open_.back().line);
        }
        if (group_open_) warn(model_.groups.back().label.line, "unterminated box (missing 'end')");
        for (std::size_t i = 0; i < model_.steps.size(); ++i) {
            const Step& step = model_.steps[i];
            if (step.kind != StepKind::Create && step.kind != StepKind::Destroy) continue;
            const auto next = std::find_if(
                model_.steps.begin() + static_cast<std::ptrdiff_t>(i), model_.steps.end(),
                [](const Step& later) { return later.kind == StepKind::Message; });
            const bool creates = step.kind == StepKind::Create;
            const bool fits = next != model_.steps.end() &&
                              (next->to == step.actor || (!creates && next->from == step.actor));
            if (!fits)
                warn(step.line, "the message after '" + std::string(creates ? "create" : "destroy") +
                                    "' does not " + (creates ? "go to" : "involve") + " '" +
                                    excerpt(model_.participants[step.actor].id) + "'");
        }
    }

    struct Open {
        BlockType type;
        std::size_t line;
    };

    const Document& source_;
    const RenderOptions& options_;
    Model model_;
    std::map<std::string, std::size_t, std::less<>> by_id_;
    std::vector<Open> open_;
    bool group_open_ = false;
    bool numbered_ = false;
    std::int64_t next_number_ = 100; ///< in hundredths
    std::int64_t number_step_ = 100;
};

} // namespace

Model parse(const Document& source, const RenderOptions& options, bool numbered) {
    return Parser(source, options, numbered).read();
}

} // namespace cdiagram::detail::sequence
