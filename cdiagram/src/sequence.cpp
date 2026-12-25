// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Sequence diagram: the layout and the drawing. Participants stand side by
// side on lifelines, and the steps follow each other downward in source
// order, so nothing has to be solved but two one-dimensional questions.
//
// Across: every text asks for the distance it needs between two lifelines,
// and the distances grow until all of them have it. A long message therefore
// moves the columns apart instead of running into its neighbours.
//
// Down: a cursor. Everything a step draws lies between the cursor before and
// after it, whatever the number of its lines.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "sequence_model.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

using namespace sequence;


constexpr double kMargin = 20.0;
constexpr double kBarWidth = 8.0;     // an activation
constexpr double kBarShift = 5.0;     // one activation on top of another
constexpr double kShortBar = 16.0;    // one that ends where it begins
constexpr double kHeadLength = 10.0;  // of an arrowhead
constexpr double kHeadSpread = 8.0;
constexpr double kSelfWidth = 44.0;   // the loop of a message to oneself
constexpr double kNotePadX = 10.0;
constexpr double kNotePadY = 7.0;
constexpr double kNoteDistance = 8.0; // from the lifeline beside it
constexpr double kFramePad = 14.0;    // from a block's frame to its content
constexpr double kBandPad = 18.0;
constexpr double kReach = 10.0;       // what a message takes beside its lifelines
constexpr double kGroupPad = 10.0;
constexpr double kSymbolHeight = 38.0; // the figure above an actor's name
constexpr double kCentralRadius = 4.5;

/// How the texts of one diagram are set.
struct Texts {
    const RenderOptions& options;
    const char* type; ///< the diagram's, for messages
    Font font;
    double width = 150.0; ///< a wrapped text's column
    bool wrap = false;    ///< whether texts wrap that say nothing about it

    bool wraps(const Text& text) const { return text.wrap.value_or(wrap); }

    Label label(const Text& text, double wrap_width,
                LongWords long_words = LongWords::Keep) const {
        const LabelSite site{&options, type, text.line};
        RichText lines = parse_label(text.source, site, kFreeText);
        if (!text.remark.empty()) {
            // Remarks are Markdown, the text under them is not.
            RichText remark = parse_label("`" + text.remark + "`", site);
            for (RichLine& line : remark.lines)
                for (TextRun& run : line) run.style.italic = true;
            if (!lines.empty())
                remark.lines.insert(remark.lines.end(), lines.lines.begin(), lines.lines.end());
            lines = std::move(remark);
        }
        return Label(lines, {font, wrap_width, long_words, 0.0});
    }
    /// The text at its own width, or in a column where it asks for one.
    Label natural(const Text& text, double available) const {
        return label(text, wraps(text) ? std::max(width, available) : 0.0);
    }
};

/// A participant's head: what stands at the top of its lifeline.
struct HeadBox {
    Label label;
    ActorKind kind = ActorKind::Box;
    double w = 0.0;
    double h = 0.0;
    bool boxed() const { return kind == ActorKind::Box || kind == ActorKind::Queue ||
                                kind == ActorKind::Collections; }
};

/// Distances between neighbouring lifelines.
class Columns {
public:
    Columns(const std::vector<HeadBox>& heads, double gap) {
        for (std::size_t i = 0; i + 1 < heads.size(); ++i)
            gaps_.push_back(heads[i].w / 2.0 + heads[i + 1].w / 2.0 + gap);
        count_ = heads.size();
    }

    std::size_t count() const { return count_; }

    /// Ask for at least `width` px between lifelines `a` and `b`.
    void need(std::size_t a, std::size_t b, double width) {
        if (a == b) return;
        needs_.push_back({std::min(a, b), std::max(a, b), width});
    }
    /// Add to the distance in front of lifeline `i` (1 … count-1).
    void widen(std::size_t i, double by) {
        if (i >= 1 && i < count_) gaps_[i - 1] += by;
    }

    /// Grow the distances until every wish is met: short spans first, whose
    /// gain the longer ones over them then share.
    void solve() {
        std::stable_sort(needs_.begin(), needs_.end(), [](const Need& x, const Need& y) {
            return x.last - x.first < y.last - y.first;
        });
        for (const Need& need : needs_) {
            double have = 0.0;
            for (std::size_t i = need.first; i < need.last; ++i) have += gaps_[i];
            if (have >= need.width) continue;
            const double each = (need.width - have) / static_cast<double>(need.last - need.first);
            for (std::size_t i = need.first; i < need.last; ++i) gaps_[i] += each;
        }
        needs_.clear();
        sums_.clear();
    }

    double distance(std::size_t a, std::size_t b) {
        if (sums_.empty()) {
            sums_.push_back(0.0);
            for (const double gap : gaps_) sums_.push_back(sums_.back() + gap);
        }
        return std::abs(sums_[b] - sums_[a]);
    }
    void changed() { sums_.clear(); }

private:
    struct Need {
        std::size_t first, last;
        double width;
    };
    std::size_t count_ = 0;
    std::vector<double> gaps_;
    std::vector<double> sums_; ///< of the gaps, rebuilt after a change
    std::vector<Need> needs_;
};

/// A control block or band, from its first step to its `end`.
struct Block {
    BlockType type = BlockType::Alt;
    std::optional<Color> color;
    std::size_t depth = 0;
    std::size_t start = 0;                ///< its BlockStart among the steps
    std::vector<std::size_t> divided_at;  ///< and its BlockDividers
    double left = 0.0, right = 0.0;
    bool any = false; ///< whether anything lies in it
    double top = 0.0, bottom = 0.0;
    Label label;
    double band = 0.0; ///< height of the row with the keyword
    struct Divider {
        double y = 0.0;
        Label label;
    };
    std::vector<Divider> dividers;

    void cover(double x0, double x1) {
        left = any ? std::min(left, x0) : x0;
        right = any ? std::max(right, x1) : x1;
        any = true;
    }
    double pad() const { return type == BlockType::Band ? kBandPad : kFramePad; }
};

struct Bar {
    std::size_t actor = 0;
    double top = 0.0, bottom = 0.0;
    std::size_t level = 0; ///< how many it lies on
};

const char* block_word(BlockType type) {
    switch (type) {
    case BlockType::Alt: return "alt";
    case BlockType::Opt: return "opt";
    case BlockType::Loop: return "loop";
    case BlockType::Par: return "par";
    case BlockType::Critical: return "critical";
    case BlockType::Break: return "break";
    case BlockType::Try: return "try";
    case BlockType::Band: break;
    }
    return "";
}

/// Everything there is to know about one step once it is laid out.
struct Placed {
    Label label;
    double y = 0.0;                ///< a message's line; the top of a note
    double from_x = 0.0, to_x = 0.0; ///< where its line leaves and arrives
    double loop = 0.0;             ///< height of a message to oneself
    double x0 = 0.0, x1 = 0.0;     ///< a note's sides
    std::size_t block = 0;         ///< of a BlockStart
};

class Layout {
public:
    Layout(Model model, const FrontMatter& matter, const RenderOptions& options, const char* type)
        : options_(options), type_(type), matter_(matter), style_(style_for(options)),
          texts_{options, type, options.theme.base_font()}, model_(std::move(model)) {
        texts_.wrap = matter_.boolean("wrap").value_or(
            matter_.shared_boolean("wrap").value_or(false));
        texts_.width = matter_.wrap_width("width", 150.0);
        number_font_ = texts_.font.with_size(std::max(8.0, texts_.font.size - 3.0));
        number_font_.weight = cplot::FontWeight::Bold;
        mirrored_ = matter_.boolean("mirrorActors").value_or(false);
        message_align_ = alignment("messageAlign");
        note_align_ = alignment("noteAlign");
        if (matter_.boolean("hideUnusedParticipants").value_or(false)) hide_unused();
        placed_.resize(model_.steps.size());
    }

    cplot::Scene build() {
        make_heads();
        place_columns();
        find_extents();
        place_rows();
        return draw();
    }

private:
    HAlign alignment(const char* key) const {
        const std::optional<std::string> value = matter_.text(key);
        if (!value || *value == "center") return HAlign::Center;
        if (*value == "left") return HAlign::Left;
        if (*value == "right") return HAlign::Right;
        diagnose_unrecognized(options_, type_, 1, *value, {"left", "center", "right"});
        return HAlign::Center;
    }

    double line_height() const { return texts_.font.size * 1.35; }
    double number_width(const Step& step) const {
        if (step.number.empty()) return 0.0;
        return std::max(number_font_.size + 5.0, text_width(step.number, number_font_) + 8.0);
    }

    /// Take participants out that no step mentions.
    void hide_unused() {
        std::vector<bool> used(model_.participants.size(), false);
        for (const Step& step : model_.steps) {
            if (step.kind == StepKind::Message) used[step.from] = used[step.to] = true;
            else if (step.kind == StepKind::Note)
                for (std::size_t i = step.first; i <= step.last; ++i) used[i] = true;
        }
        std::vector<std::size_t> moved(used.size(), 0);
        std::vector<Participant> kept;
        for (std::size_t i = 0; i < used.size(); ++i) {
            moved[i] = kept.size();
            if (used[i]) kept.push_back(std::move(model_.participants[i]));
        }
        if (kept.empty()) {
            // Nothing happens in the diagram: showing its participants is
            // all it can do.
            for (std::size_t i = 0; i < used.size(); ++i) kept.push_back(model_.participants[i]);
            model_.participants = std::move(kept);
            return;
        }
        for (Group& group : model_.groups) {
            std::size_t first = 0, last = 0;
            bool any = false;
            for (std::size_t i = group.first; group.has_members && i <= group.last; ++i) {
                if (!used[i]) continue;
                if (!any) first = moved[i];
                last = moved[i];
                any = true;
            }
            group.first = first;
            group.last = last;
            group.has_members = any;
        }
        std::vector<Step> steps;
        for (Step& step : model_.steps) {
            const bool about_actor = step.kind == StepKind::Activate ||
                                     step.kind == StepKind::Deactivate ||
                                     step.kind == StepKind::Create ||
                                     step.kind == StepKind::Destroy;
            if (about_actor && !used[step.actor]) continue;
            if (about_actor) step.actor = moved[step.actor];
            step.from = moved[step.from];
            step.to = moved[step.to];
            step.first = moved[step.first];
            step.last = moved[step.last];
            steps.push_back(std::move(step));
        }
        model_.steps = std::move(steps);
        model_.participants = std::move(kept);
    }

    // -- across -------------------------------------------------------------------

    void make_heads() {
        const double min_w = std::max(64.0, matter_.length("width").value_or(0.0));
        const double min_h = std::max(34.0, matter_.length("height").value_or(0.0));
        double boxes_h = min_h;
        for (const Participant& participant : model_.participants) {
            HeadBox head;
            head.kind = participant.kind;
            // One pair of quotes only keeps a name such as "end" from being
            // read as a keyword.
            const LabelSite site{&options_, type_, participant.label.line};
            head.label = make_label(participant.label.source, site,
                                    {texts_.font,
                                     texts_.wraps(participant.label)
                                         ? std::max(40.0, texts_.width - 20.0) : 0.0},
                                    {true, false});
            if (head.kind == ActorKind::Outside) {
                head.w = 2.0;
            } else if (head.boxed()) {
                double side = 28.0;
                if (head.kind == ActorKind::Queue) side += 20.0;
                head.w = std::max(min_w, head.label.width() + side);
                boxes_h = std::max(boxes_h, head.label.height() + 15.0);
            } else {
                head.w = std::max(48.0, head.label.width() + 8.0);
                head.h = kSymbolHeight + 4.0 + head.label.height();
            }
            heads_.push_back(std::move(head));
        }
        for (HeadBox& head : heads_) {
            if (head.boxed()) head.h = boxes_h;
            head_h_ = std::max(head_h_, head.h);
        }
    }

    double note_width(const Label& label) const { return label.width() + 2.0 * kNotePadX; }

    /// What a step's texts need between the lifelines.
    void ask(Columns& columns, const Step& step, const Label& label) const {
        const std::size_t last = columns.count() - 1;
        if (step.kind == StepKind::Message) {
            if (step.from == step.to) {
                if (step.from < last)
                    columns.need(step.from, step.from + 1,
                                 self_reach(step) + label.width() + 2.0 * kReach);
                return;
            }
            // Room for the text, and beside it for the number at one end.
            double width = label.width() + 24.0 + number_width(step);
            if (creates(step)) width += heads_[step.to].w / 2.0;
            columns.need(step.from, step.to, width);
            return;
        }
        const double width = note_width(label);
        const double beside = kNoteDistance + width + kNoteDistance;
        if (step.place == NotePlace::LeftOf) {
            if (step.first > 0) columns.need(step.first - 1, step.first, beside);
        } else if (step.place == NotePlace::RightOf) {
            if (step.last < last) columns.need(step.last, step.last + 1, beside);
        } else if (step.first == step.last) {
            const double half = width / 2.0 + kNoteDistance;
            if (step.first > 0) columns.need(step.first - 1, step.first, half);
            if (step.last < last) columns.need(step.last, step.last + 1, half);
        } else {
            columns.need(step.first, step.last, width - 2.0 * 24.0);
        }
    }

    /// Whether `step` is the message a `create` waits for.
    bool creates(const Step& step) const {
        const std::size_t index = static_cast<std::size_t>(&step - model_.steps.data());
        for (std::size_t i = index; i-- > 0;) {
            const Step& before = model_.steps[i];
            if (before.kind == StepKind::Message) return false;
            if (before.kind == StepKind::Create && before.actor == step.to) return true;
        }
        return false;
    }

    double self_reach(const Step& step) const {
        // Up to two activations lie between the lifeline and the loop.
        return kSelfWidth + kBarWidth + (step.activates ? kBarShift : 0.0) + 6.0;
    }

    void place_columns() {
        const std::size_t n = heads_.size();
        Columns columns(heads_, std::max(10.0, matter_.length("actorMargin").value_or(60.0)));
        const auto each_text = [&](const auto& rule) {
            for (std::size_t i = 0; i < model_.steps.size(); ++i)
                if (model_.steps[i].kind == StepKind::Message || model_.steps[i].kind == StepKind::Note)
                    rule(i, model_.steps[i]);
        };
        // The room a text has between its lifelines: what it wraps at.
        const auto available = [&](const Step& step) {
            if (step.kind == StepKind::Message)
                return step.from == step.to
                           ? 0.0
                           : columns.distance(step.from, step.to) - 24.0 - number_width(step);
            return step.place == NotePlace::Over && step.first != step.last
                       ? columns.distance(step.first, step.last) + 48.0 - 2.0 * kNotePadX
                       : 0.0;
        };
        // Texts that do not wrap decide first. The others then use the room
        // there is, and ask for a column's width where there is less.
        each_text([&](std::size_t i, const Step& step) {
            if (texts_.wraps(step.text)) return;
            placed_[i].label = texts_.natural(step.text, 0.0);
            ask(columns, step, placed_[i].label);
        });
        columns.solve();
        each_text([&](std::size_t i, const Step& step) {
            if (!texts_.wraps(step.text)) return;
            placed_[i].label = texts_.natural(step.text, available(step));
            ask(columns, step, placed_[i].label);
        });
        columns.solve();
        each_text([&](std::size_t i, const Step& step) {
            if (texts_.wraps(step.text))
                placed_[i].label = texts_.natural(step.text, available(step));
        });

        // A group whose name is wider than its members takes room at both
        // sides.
        for (const Group& group : model_.groups) {
            group_labels_.emplace_back();
            group_extra_.push_back(0.0);
            if (!group.has_members) {
                diagnose(options_, cworks::Diagnostic::Severity::Warning,
                         at_line(type_, group.label.line, "a box without participants (ignored)"));
                continue;
            }
            const double span = columns.distance(group.first, group.last) +
                                heads_[group.first].w / 2.0 + heads_[group.last].w / 2.0;
            group_labels_.back() = texts_.label(group.label, std::max(160.0, span));
            const double missing = group_labels_.back().width() - span;
            if (missing <= 0.0) continue;
            group_extra_.back() = missing / 2.0;
            columns.widen(group.first, missing / 2.0);
            columns.widen(group.last + 1, missing / 2.0);
        }
        columns.changed();

        x_.assign(n, 0.0);
        for (std::size_t i = 1; i < n; ++i) x_[i] = columns.distance(0, i);
    }

    /// The horizontal reach of every step, which gives each block its width
    /// and the picture its left and right side.
    void find_extents() {
        left_ = x_.front() - heads_.front().w / 2.0;
        right_ = x_.back() + heads_.back().w / 2.0;
        for (std::size_t g = 0; g < model_.groups.size(); ++g) {
            const Group& group = model_.groups[g];
            if (!group.has_members) continue;
            left_ = std::min(left_, group_left(g));
            right_ = std::max(right_, group_right(g));
        }
        std::vector<std::size_t> open;
        const auto cover = [&](double x0, double x1) {
            if (!open.empty()) blocks_[open.back()].cover(x0, x1);
            left_ = std::min(left_, x0);
            right_ = std::max(right_, x1);
        };
        for (std::size_t i = 0; i < model_.steps.size(); ++i) {
            const Step& step = model_.steps[i];
            Placed& placed = placed_[i];
            switch (step.kind) {
            case StepKind::Message:
                if (step.from == step.to) {
                    cover(x_[step.from] - kReach, x_[step.from] + self_reach(step) +
                                                      placed.label.width() + kReach);
                } else {
                    const double half = placed.label.width() / 2.0;
                    const double middle = (x_[step.from] + x_[step.to]) / 2.0;
                    double x0 = std::min({x_[step.from] - kReach, x_[step.to] - kReach, middle - half});
                    double x1 = std::max({x_[step.from] + kReach, x_[step.to] + kReach, middle + half});
                    if (creates(step)) {
                        x0 = std::min(x0, x_[step.to] - heads_[step.to].w / 2.0);
                        x1 = std::max(x1, x_[step.to] + heads_[step.to].w / 2.0);
                    }
                    cover(x0, x1);
                }
                break;
            case StepKind::Note: {
                const double width = note_width(placed.label);
                if (step.place == NotePlace::LeftOf) {
                    placed.x1 = x_[step.first] - kNoteDistance;
                    placed.x0 = placed.x1 - width;
                } else if (step.place == NotePlace::RightOf) {
                    placed.x0 = x_[step.last] + kNoteDistance;
                    placed.x1 = placed.x0 + width;
                } else {
                    const double span = x_[step.last] - x_[step.first];
                    const double middle = (x_[step.first] + x_[step.last]) / 2.0;
                    const double half = std::max(width, span + 48.0) / 2.0;
                    placed.x0 = middle - half;
                    placed.x1 = middle + half;
                }
                cover(placed.x0, placed.x1);
                break;
            }
            case StepKind::BlockStart: {
                placed.block = blocks_.size();
                Block block;
                block.type = step.block;
                block.color = step.color;
                block.depth = open.size();
                block.start = i;
                blocks_.push_back(std::move(block));
                open.push_back(placed.block);
                break;
            }
            case StepKind::BlockEnd: {
                const std::size_t index = open.back();
                open.pop_back();
                close_block(blocks_[index]);
                cover(blocks_[index].left, blocks_[index].right);
                break;
            }
            case StepKind::BlockDivider: blocks_[open.back()].divided_at.push_back(i); break;
            case StepKind::Activate:
            case StepKind::Deactivate:
            case StepKind::Create:
            case StepKind::Destroy: break;
            }
        }
    }

    double keyword_width(BlockType type) const {
        return text_width(block_word(type), texts_.font) + 14.0;
    }

    /// The width of a block is known: set its label, and its dividers', in
    /// what is left beside the keyword, and widen it where a word needs more.
    void close_block(Block& block) {
        if (!block.any) block.cover(x_.front() - kReach, x_.back() + kReach);
        block.left -= block.pad();
        block.right += block.pad();
        if (block.type == BlockType::Band) return;
        const double tab = keyword_width(block.type);
        double need = tab + 20.0;
        const double width = block.right - block.left;
        block.label = bracketed(model_.steps[block.start].text, std::max(140.0, width - tab - 16.0));
        need = std::max(need, tab + block.label.width() + 16.0);
        for (const std::size_t i : block.divided_at) {
            Block::Divider divider;
            divider.label = bracketed(model_.steps[i].text, std::max(140.0, width - 16.0));
            need = std::max(need, divider.label.width() + 16.0);
            block.dividers.push_back(std::move(divider));
        }
        if (need > width) {
            block.left -= (need - width) / 2.0;
            block.right += (need - width) / 2.0;
        }
    }

    Label bracketed(const Text& text, double wrap_width) const {
        if (text.source.empty() && text.remark.empty()) return {};
        return texts_.label({text.source.empty() ? "" : "[" + text.source + "]", text.wrap,
                             text.line, text.remark}, wrap_width);
    }

    double group_left(std::size_t g) const {
        const Group& group = model_.groups[g];
        return x_[group.first] - heads_[group.first].w / 2.0 - group_extra_[g] - kGroupPad;
    }
    double group_right(std::size_t g) const {
        const Group& group = model_.groups[g];
        return x_[group.last] + heads_[group.last].w / 2.0 + group_extra_[g] + kGroupPad;
    }

    // -- down ---------------------------------------------------------------------

    /// The x at which a message meets lifeline `actor` coming from, or going
    /// to, the side `direction` (-1 left, +1 right), with `level` activations
    /// on it.
    double side_of(std::size_t actor, std::size_t level, double direction) const {
        if (level == 0) return x_[actor];
        if (direction < 0.0) return x_[actor] - kBarWidth / 2.0;
        return x_[actor] + kBarWidth / 2.0 + static_cast<double>(level - 1) * kBarShift;
    }

    void place_rows() {
        const std::size_t n = heads_.size();
        double group_h = 0.0;
        for (std::size_t g = 0; g < model_.groups.size(); ++g)
            if (model_.groups[g].has_members)
                group_h = std::max(group_h, 6.0 + (group_labels_[g].empty()
                                                       ? 0.0 : group_labels_[g].height() + 4.0));
        head_top_ = kMargin + group_h;
        life_top_.assign(n, head_top_ + head_h_);
        life_bottom_.assign(n, 0.0);
        created_.assign(n, false);
        destroyed_.assign(n, false);

        double y = head_top_ + head_h_ + 1.0;
        double anchor = -1.0; // the last message's line, while nothing else followed it
        std::vector<std::vector<double>> active(n); // the open activations' tops
        std::vector<std::size_t> open;              // the open blocks
        std::vector<std::size_t> dividers;          // seen in each of them
        // The participants a `create` and a `destroy` announced, for the message that follows.
        constexpr auto nobody = static_cast<std::size_t>(-1);
        std::size_t creating = nobody;
        std::size_t destroying = nobody;

        const auto deactivate = [&](std::size_t actor, double at, std::size_t line) {
            if (active[actor].empty()) {
                diagnose(options_, cworks::Diagnostic::Severity::Warning,
                         at_line(type_, line, "participant '" +
                                                  excerpt(model_.participants[actor].id) +
                                                  "' is not active here (ignored)"));
                return;
            }
            const double top = active[actor].back();
            active[actor].pop_back();
            bars_.push_back({actor, top, std::max(at, top + kShortBar), active[actor].size()});
        };
        // An activation begins at the message that brings it, but never on top
        // of the head of a participant that this message creates.
        const auto activate = [&](std::size_t actor, double at) {
            active[actor].push_back(std::max(at, life_top_[actor]));
        };
        const auto place_created = [&](std::size_t actor, double middle) {
            created_[actor] = true;
            head_tops_[actor] = middle - heads_[actor].h / 2.0;
            life_top_[actor] = middle + heads_[actor].h / 2.0;
        };
        head_tops_.assign(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) head_tops_[i] = head_top_ + head_h_ - heads_[i].h;

        for (std::size_t i = 0; i < model_.steps.size(); ++i) {
            const Step& step = model_.steps[i];
            Placed& placed = placed_[i];
            switch (step.kind) {
            case StepKind::BlockStart: {
                Block& block = blocks_[placed.block];
                block.top = y + 6.0;
                if (block.type == BlockType::Band) {
                    y = block.top + 4.0;
                } else {
                    block.band = std::max(line_height(), block.label.height()) + 10.0;
                    y = block.top + block.band + 3.0;
                }
                open.push_back(placed.block);
                dividers.push_back(0);
                anchor = -1.0;
                break;
            }
            case StepKind::BlockDivider: {
                Block::Divider& divider = blocks_[open.back()].dividers[dividers.back()++];
                divider.y = y + 4.0;
                y = divider.y + 5.0 + (divider.label.empty() ? 0.0 : divider.label.height() + 5.0);
                anchor = -1.0;
                break;
            }
            case StepKind::BlockEnd:
                y += 2.0;
                blocks_[open.back()].bottom = y;
                open.pop_back();
                dividers.pop_back();
                y += 8.0;
                anchor = -1.0;
                break;
            case StepKind::Create: creating = step.actor; break;
            case StepKind::Destroy: destroying = step.actor; break;
            case StepKind::Activate:
                if (anchor < 0.0) y += 4.0;
                activate(step.actor, anchor < 0.0 ? y : anchor);
                break;
            case StepKind::Deactivate:
                deactivate(step.actor, anchor < 0.0 ? y : anchor, step.line);
                break;
            case StepKind::Note:
                placed.y = y + 4.0;
                y = placed.y + placed.label.height() + 2.0 * kNotePadY + 7.0;
                anchor = -1.0;
                break;
            case StepKind::Message: {
                const bool makes = creating != nobody && step.to == creating && step.from != step.to;
                place_message(step, placed, i, active, y, makes);
                if (makes) place_created(creating, placed.y);
                else if (creating != nobody) {
                    // No message brings it: it stands on its own from here on.
                    place_created(creating, y + heads_[creating].h / 2.0);
                    y += heads_[creating].h + 8.0;
                }
                creating = nobody;
                anchor = placed.y + placed.loop;
                if (step.activates) activate(step.to, anchor);
                if (step.deactivates)
                    deactivate(step.from, step.from == step.to ? anchor : placed.y, step.line);
                if (destroying != nobody) {
                    destroyed_[destroying] = true;
                    life_bottom_[destroying] = anchor;
                    while (!active[destroying].empty()) deactivate(destroying, anchor, step.line);
                    destroying = nobody;
                }
                break;
            }
            }
        }
        if (creating != nobody) {
            place_created(creating, y + 4.0 + heads_[creating].h / 2.0);
            y += heads_[creating].h + 12.0;
        }
        if (destroying != nobody) {
            destroyed_[destroying] = true;
            life_bottom_[destroying] = y + 6.0;
            y += 14.0;
        }
        bottom_ = y + 6.0;
        // What is still active is so to the end.
        for (std::size_t i = 0; i < n; ++i) {
            if (!destroyed_[i]) life_bottom_[i] = bottom_;
            while (!active[i].empty()) {
                const double top = active[i].back();
                active[i].pop_back();
                bars_.push_back({i, top, std::max(bottom_ - 6.0, top + kShortBar), active[i].size()});
            }
        }
        std::stable_sort(bars_.begin(), bars_.end(),
                         [](const Bar& a, const Bar& b) { return a.level < b.level; });
    }

    void place_message(const Step& step, Placed& placed, std::size_t index,
                       const std::vector<std::vector<double>>& active, double& y, bool makes) {
        // A message may activate with `+` or with the statements after it;
        // either way its arrow ends at the side of the bar that begins there.
        const auto level_after = [&](std::size_t actor) {
            std::size_t level = active[actor].size() + (step.activates && step.to == actor ? 1 : 0);
            for (std::size_t i = index + 1; i < model_.steps.size() &&
                                            model_.steps[i].kind == StepKind::Activate; ++i)
                if (model_.steps[i].actor == actor) ++level;
            return level;
        };
        if (step.from == step.to) {
            placed.loop = std::max(20.0, placed.label.height());
            placed.y = y + 14.0;
            placed.from_x = side_of(step.from, active[step.from].size(), 1.0);
            placed.to_x = side_of(step.from, level_after(step.from), 1.0);
            y = placed.y + placed.loop + 14.0;
            return;
        }
        const double direction = x_[step.to] > x_[step.from] ? 1.0 : -1.0;
        const double text_h = placed.label.empty() ? 0.0 : placed.label.height() + 8.0;
        placed.y = y + std::max(27.0, text_h);
        if (makes) placed.y = std::max(placed.y, y + heads_[step.to].h / 2.0 + 4.0);
        placed.from_x = side_of(step.from, std::max<std::size_t>(active[step.from].size(),
                                                                 level_after(step.from)),
                                direction);
        placed.to_x = makes ? x_[step.to] - direction * heads_[step.to].w / 2.0
                            : side_of(step.to, level_after(step.to), -direction);
        y = placed.y + (makes ? std::max(19.0, heads_[step.to].h / 2.0 + 8.0) : 19.0);
    }

    // -- drawing --------------------------------------------------------------------

    static ShapeStyle painted(std::optional<Color> fill, std::optional<Color> stroke,
                              double width = 1.0) {
        ShapeStyle style;
        style.fill = fill;
        style.stroke = stroke;
        style.stroke_width = width;
        return style;
    }

    double X(double x) const { return x - left_ + kMargin; }

    cplot::Scene draw() {
        const double mirror_h = mirrored_ ? head_h_ : 0.0;
        canvas_.background = style_.page;
        canvas_.width = right_ - left_ + 2.0 * kMargin;
        canvas_.height = bottom_ + mirror_h + kMargin;
        draw_groups(bottom_ + mirror_h);
        for (const Block& block : blocks_)
            if (block.type == BlockType::Band)
                canvas_.rect(RectF{X(block.left), block.top, block.right - block.left,
                                   block.bottom - block.top},
                             painted(block.color ? backdrop_tint(*block.color, style_)
                                                 : style_.grid.with_alpha(0.12), std::nullopt));

        ShapeStyle lifeline = painted(std::nullopt, style_.grid);
        lifeline.dash = cplot::DashPattern{{3.0, 3.0}};
        for (std::size_t i = 0; i < heads_.size(); ++i)
            if (heads_[i].kind != ActorKind::Outside)
                canvas_.line({X(x_[i]), life_top_[i]}, {X(x_[i]), life_bottom_[i]}, lifeline);
        for (std::size_t i = 0; i < heads_.size(); ++i) {
            draw_head(i, head_tops_[i], true);
            if (mirrored_ && !destroyed_[i]) draw_head(i, bottom_, false);
        }
        for (const Bar& bar : bars_)
            canvas_.rect(RectF{X(x_[bar.actor]) - kBarWidth / 2.0 +
                                   static_cast<double>(bar.level) * kBarShift,
                               bar.top, kBarWidth, bar.bottom - bar.top},
                         painted(style_.node_fill, style_.node_stroke));
        for (std::size_t i = 0; i < heads_.size(); ++i)
            if (destroyed_[i]) draw_cross({X(x_[i]), life_bottom_[i]}, 8.0, style_.edge, 2.0);
        draw_blocks();
        draw_steps();
        return canvas_.bake();
    }

    void draw_groups(double bottom) {
        for (std::size_t g = 0; g < model_.groups.size(); ++g) {
            const Group& group = model_.groups[g];
            if (!group.has_members) continue;
            const double x0 = X(group_left(g));
            const RectF box{x0, kMargin, X(group_right(g)) - x0, bottom + 6.0 - kMargin};
            const bool filled = group.fill && group.fill->a > 0.0;
            canvas_.rounded_rect(
                box, 6.0,
                painted(filled ? std::optional<Color>(backdrop_tint(
                                     group.fill->with_alpha(group.fill->a * 0.45), style_))
                               : std::nullopt,
                        filled ? *group.fill : style_.grid));
            group_labels_[g].draw(canvas_, {box.x + box.w / 2.0, box.y + 3.0}, style_.text,
                                  HAlign::Center, VAlign::Top);
        }
    }

    void draw_head(std::size_t index, double top, bool first) {
        const HeadBox& head = heads_[index];
        if (head.kind == ActorKind::Outside) return;
        const Participant& participant = model_.participants[index];
        const double x = X(x_[index]);
        const RectF box{x - head.w / 2.0, top, head.w, head.h};
        const ShapeStyle paint = painted(style_.node_fill, style_.node_stroke);
        Point text{x, top + head.h / 2.0};
        switch (head.kind) {
        case ActorKind::Box: canvas_.rounded_rect(box, 4.0, paint); break;
        case ActorKind::Collections:
            canvas_.rect(RectF{box.x + 5.0, box.y, box.w - 5.0, box.h - 5.0}, paint);
            canvas_.rect(RectF{box.x, box.y + 5.0, box.w - 5.0, box.h - 5.0}, paint);
            text = {x - 2.5, text.y + 2.5};
            break;
        case ActorKind::Queue: draw_queue(box, paint); break;
        default:
            draw_symbol(head.kind, {x, top}, paint);
            text.y = top + kSymbolHeight + 4.0 + head.label.height() / 2.0;
            // The lifeline of a neighbour with a taller head begins lower;
            // the name itself stands free on the page.
            break;
        }
        head.label.draw(canvas_, text, style_.text);
        // Say where this participant was drawn, so it can be selected. It is
        // addressed by its own id rather than by its position, because it has
        // one, and moving it should not make it another object.
        if (first && options_.regions != nullptr) {
            DrawnRegion region{participant.id, 0 /* HitRole::Node */, box};
            region.object_kind = "sequence.participant";
            options_.regions->push_back(std::move(region));
        }
        if (const auto link = model_.links.find(participant.id); link != model_.links.end())
            canvas_.add_link(box, link->second.href, link->second.title, link->second.target);
    }

    /// A cylinder on its side, its open end to the right.
    void draw_queue(const RectF& box, const ShapeStyle& paint) {
        const double cap = 8.0;
        canvas_.rect(RectF{box.x + cap, box.y, box.w - 2.0 * cap, box.h},
                     painted(paint.fill, std::nullopt));
        canvas_.ellipse(RectF{box.x, box.y, 2.0 * cap, box.h}, paint);
        // The left end lies behind the body: cover its inner half.
        canvas_.rect(RectF{box.x + cap, box.y + 1.0, cap + 1.0, box.h - 2.0},
                     painted(paint.fill, std::nullopt));
        canvas_.line({box.x + cap, box.y}, {box.x + box.w - cap, box.y}, paint);
        canvas_.line({box.x + cap, box.y + box.h}, {box.x + box.w - cap, box.y + box.h}, paint);
        canvas_.ellipse(RectF{box.x + box.w - 2.0 * cap, box.y, 2.0 * cap, box.h}, paint);
    }

    /// The figure of an actor kind, its middle at `top.x`, kSymbolHeight high.
    void draw_symbol(ActorKind kind, Point top, const ShapeStyle& paint) {
        const double x = top.x;
        const double y = top.y;
        ShapeStyle ink = painted(std::nullopt, style_.edge, 1.4);
        ink.cap = cplot::LineCap::Round;
        ShapeStyle body = paint;
        body.stroke = style_.edge;
        body.stroke_width = 1.4;
        switch (kind) {
        case ActorKind::Person:
            canvas_.circle({x, y + 7.0}, 6.0, body);
            canvas_.line({x, y + 13.0}, {x, y + 26.0}, ink);
            canvas_.line({x - 10.0, y + 18.0}, {x + 10.0, y + 18.0}, ink);
            canvas_.line({x, y + 26.0}, {x - 8.0, y + 37.0}, ink);
            canvas_.line({x, y + 26.0}, {x + 8.0, y + 37.0}, ink);
            break;
        case ActorKind::Boundary:
            canvas_.line({x - 19.0, y + 8.0}, {x - 19.0, y + 32.0}, ink);
            canvas_.line({x - 19.0, y + 20.0}, {x - 9.0, y + 20.0}, ink);
            canvas_.circle({x + 4.0, y + 20.0}, 13.0, body);
            break;
        case ActorKind::Control:
            canvas_.circle({x, y + 22.0}, 13.0, body);
            canvas_.line({x - 1.0, y + 9.0}, {x + 5.0, y + 4.5}, ink);
            canvas_.line({x - 1.0, y + 9.0}, {x + 5.0, y + 13.5}, ink);
            break;
        case ActorKind::Entity:
            canvas_.circle({x, y + 20.0}, 13.0, body);
            canvas_.line({x - 13.0, y + 35.0}, {x + 13.0, y + 35.0}, ink);
            canvas_.line({x, y + 33.0}, {x, y + 35.0}, ink);
            break;
        case ActorKind::Database: {
            const double w = 30.0;
            const double cap = 8.0;
            canvas_.ellipse(RectF{x - w / 2.0, y + 28.0, w, cap}, body);
            canvas_.rect(RectF{x - w / 2.0, y + 8.0, w, 24.0}, painted(paint.fill, std::nullopt));
            canvas_.line({x - w / 2.0, y + 8.0}, {x - w / 2.0, y + 32.0}, ink);
            canvas_.line({x + w / 2.0, y + 8.0}, {x + w / 2.0, y + 32.0}, ink);
            canvas_.ellipse(RectF{x - w / 2.0, y + 4.0, w, cap}, body);
            break;
        }
        case ActorKind::Box:
        case ActorKind::Collections:
        case ActorKind::Queue:
        case ActorKind::Outside: break;
        }
    }

    void draw_cross(Point center, double reach, Color color, double width) {
        const ShapeStyle ink = painted(std::nullopt, color, width);
        canvas_.line({center.x - reach, center.y - reach}, {center.x + reach, center.y + reach}, ink);
        canvas_.line({center.x - reach, center.y + reach}, {center.x + reach, center.y - reach}, ink);
    }

    void draw_blocks() {
        // Outer frames first, so that the inner ones lie on top.
        std::vector<const Block*> order;
        for (const Block& block : blocks_)
            if (block.type != BlockType::Band) order.push_back(&block);
        std::stable_sort(order.begin(), order.end(),
                         [](const Block* a, const Block* b) { return a->depth < b->depth; });
        for (const Block* const block : order) {
            const double x0 = X(block->left);
            const double x1 = X(block->right);
            canvas_.rect(RectF{x0, block->top, x1 - x0, block->bottom - block->top},
                         painted(std::nullopt, style_.accent));
            const double tab = keyword_width(block->type);
            const double tab_h = line_height() + 10.0;
            canvas_.rect(RectF{x0, block->top, tab, tab_h}, painted(style_.note_fill, style_.accent));
            canvas_.text({x0 + 7.0, block->top + tab_h / 2.0}, block_word(block->type), texts_.font,
                         style_.text, HAlign::Left, VAlign::Middle);
            block->label.draw_masked(canvas_, {(x0 + tab + x1) / 2.0, block->top + block->band / 2.0},
                                     style_.muted, style_.label_mask);
            ShapeStyle rule = painted(std::nullopt, style_.accent);
            rule.dash = cplot::DashPattern{{4.0, 4.0}};
            for (const Block::Divider& divider : block->dividers) {
                canvas_.line({x0, divider.y}, {x1, divider.y}, rule);
                divider.label.draw_masked(canvas_, {(x0 + x1) / 2.0, divider.y + 5.0}, style_.muted,
                                          style_.label_mask, HAlign::Center, VAlign::Top);
            }
        }
    }

    void draw_steps() {
        std::size_t messages = 0;
        std::size_t notes = 0;
        for (std::size_t i = 0; i < model_.steps.size(); ++i) {
            const Step& step = model_.steps[i];
            if (step.kind == StepKind::Message) draw_message(step, placed_[i], messages++);
            else if (step.kind == StepKind::Note) draw_note(step, placed_[i], notes++);
        }
    }

    void draw_note(const Step& step, const Placed& placed, std::size_t ordinal) {
        const RectF box{X(placed.x0), placed.y, placed.x1 - placed.x0,
                        std::max(line_height(), placed.label.height()) + 2.0 * kNotePadY};
        if (options_.regions != nullptr) {
            DrawnRegion region{"#" + std::to_string(ordinal), 0 /* HitRole::Node */, box};
            region.object_kind = "sequence.note";
            region.line = step.line;
            options_.regions->push_back(std::move(region));
        }
        canvas_.rect(box, painted(style_.note_fill, style_.note_stroke));
        double x = box.x + box.w / 2.0;
        if (note_align_ == HAlign::Left) x = box.x + kNotePadX;
        if (note_align_ == HAlign::Right) x = box.x + box.w - kNotePadX;
        placed.label.draw(canvas_, {x, box.y + box.h / 2.0}, style_.text, note_align_);
    }

    /// Draw the end of a line at `tip`, which it reaches going in `direction`,
    /// and return how much shorter the line has to be.
    double draw_arrow_end(Head head, Point tip, double direction) {
        const Color ink = style_.edge;
        const Point base{tip.x - direction * kHeadLength, tip.y};
        const double half = kHeadSpread / 2.0;
        const ShapeStyle stroke = painted(std::nullopt, ink, 1.4);
        switch (head) {
        case Head::None: return 0.0;
        case Head::Filled:
            canvas_.arrow_head(tip, base, kHeadLength, kHeadSpread, ink);
            return kHeadLength - 1.0;
        case Head::TopHalf:
        case Head::BottomHalf: {
            const double side = head == Head::TopHalf ? -half - 1.0 : half + 1.0;
            canvas_.polygon({tip, {base.x, tip.y + side}, base}, painted(ink, std::nullopt));
            return 1.0;
        }
        case Head::Open:
            canvas_.polyline({{base.x, tip.y - half}, tip, {base.x, tip.y + half}}, stroke);
            return 0.0;
        case Head::TopStick: canvas_.line(tip, {base.x, tip.y - half - 1.0}, stroke); return 0.0;
        case Head::BottomStick: canvas_.line(tip, {base.x, tip.y + half + 1.0}, stroke); return 0.0;
        case Head::Cross: {
            const Point center{tip.x - direction * 7.0, tip.y};
            draw_cross(center, 5.0, ink, 1.4);
            return 0.0;
        }
        }
        return 0.0;
    }

    void draw_central(double x, double y) {
        canvas_.circle({x, y}, kCentralRadius, painted(style_.label_mask, style_.edge, 1.4));
    }

    void draw_message(const Step& step, const Placed& placed, std::size_t ordinal) {
        ShapeStyle line = painted(std::nullopt, style_.edge, 1.4);
        if (step.arrow.dashed) line.dash = cplot::DashPattern{{5.0, 3.0}};
        const bool self = step.from == step.to;
        // Which way the line leaves the sender and arrives at the receiver.
        const double leaves = self || x_[step.to] > x_[step.from] ? 1.0 : -1.0;
        const double arrives = self ? -1.0 : leaves;
        Point start{X(placed.from_x), placed.y};
        Point end{X(placed.to_x), placed.y + placed.loop};
        if (step.central_from) start.x += leaves * kCentralRadius;
        if (step.central_to) end.x -= arrives * kCentralRadius;

        std::vector<Point> path{start, end};
        const double far = X(x_[step.from]) + kSelfWidth + kBarWidth +
                           (step.activates ? kBarShift : 0.0);
        if (self) path = {start, {far, start.y}, {far, end.y}, end};
        report_message(step, ordinal, path);
        std::vector<Point> stroke = path;
        const double cut_end = draw_arrow_end(step.arrow.end, end, arrives);
        const double cut_start = draw_arrow_end(step.arrow.start, start, -leaves);
        stroke.front().x += leaves * cut_start;
        stroke.back().x -= arrives * cut_end;
        if (self) canvas_.polyline(std::move(stroke), line);
        else canvas_.line(stroke.front(), stroke.back(), line);
        if (step.central_from) draw_central(start.x - leaves * kCentralRadius, start.y);
        if (step.central_to) draw_central(end.x + arrives * kCentralRadius, end.y);

        if (!step.number.empty()) {
            // The number sits where the line begins; behind the arrowhead or
            // the cross that ends a lifeline, where there is one at this end.
            const double badge = number_width(step);
            const double height = number_font_.size + 5.0;
            const bool shifted = step.arrow.start != Head::None || step.central_from ||
                                 (destroyed_[step.from] && life_bottom_[step.from] <= start.y);
            const double middle =
                start.x + (shifted ? leaves * (kHeadLength + 2.0 + badge / 2.0) : 0.0);
            canvas_.rounded_rect(
                RectF{middle - badge / 2.0, start.y - height / 2.0, badge, height}, height / 2.0,
                painted(style_.edge, std::nullopt));
            canvas_.text({middle, start.y}, step.number, number_font_, text_on(style_.edge, style_),
                         HAlign::Center, VAlign::Middle);
        }

        if (placed.label.empty()) return;
        if (self) {
            placed.label.draw_masked(canvas_, {far + 6.0, (start.y + end.y) / 2.0}, style_.text,
                                     style_.label_mask, HAlign::Left);
            return;
        }
        const double low = std::min(start.x, end.x) + kReach;
        const double high = std::max(start.x, end.x) - kReach;
        double x = (X(x_[step.from]) + X(x_[step.to])) / 2.0;
        if (creates(step)) x = (start.x + end.x) / 2.0;
        if (message_align_ == HAlign::Left) x = low;
        if (message_align_ == HAlign::Right) x = high;
        placed.label.draw_masked(canvas_, {x, placed.y - 6.0}, style_.text, style_.label_mask,
                                 message_align_, VAlign::Bottom);
    }

    void report_message(const Step& step, std::size_t ordinal, const std::vector<Point>& path) {
        if (options_.regions == nullptr) return;
        double min_x = path.front().x, max_x = min_x, min_y = path.front().y, max_y = min_y;
        for (const Point& point : path) {
            min_x = std::min(min_x, point.x);
            max_x = std::max(max_x, point.x);
            min_y = std::min(min_y, point.y);
            max_y = std::max(max_y, point.y);
        }
        constexpr double kGrip = 5.0;
        DrawnRegion region{"#" + std::to_string(ordinal), 1 /* HitRole::Edge */,
                           RectF{min_x - kGrip, min_y - kGrip, (max_x - min_x) + 2 * kGrip,
                                 (max_y - min_y) + 2 * kGrip}};
        region.path = path;
        region.object_kind = "sequence.message";
        region.line = step.line;
        options_.regions->push_back(std::move(region));
    }

    const RenderOptions& options_;
    const char* const type_;
    const FrontMatter& matter_;
    DiagramStyle style_;
    Texts texts_;
    Font number_font_{};
    bool mirrored_ = false;
    HAlign message_align_ = HAlign::Center;
    HAlign note_align_ = HAlign::Center;
    Model model_;

    std::vector<HeadBox> heads_;
    double head_h_ = 0.0;
    std::vector<double> x_; ///< of the lifelines, the first at 0
    double left_ = 0.0, right_ = 0.0;
    std::vector<Placed> placed_; ///< one per step
    std::vector<Block> blocks_;
    std::vector<Label> group_labels_;
    std::vector<double> group_extra_;

    double head_top_ = 0.0;
    double bottom_ = 0.0;
    std::vector<double> head_tops_;
    std::vector<double> life_top_, life_bottom_;
    std::vector<bool> created_, destroyed_;
    std::vector<Bar> bars_;
    Canvas canvas_;
};

} // namespace

cplot::Scene sequence::draw(Model model, const FrontMatter& matter, const RenderOptions& options,
                            const char* type) {
    return Layout(std::move(model), matter, options, type).build();
}

cplot::Scene build_sequence(const Document& source, const RenderOptions& options) {
    const FrontMatter matter(source, options, "sequence");
    Model model = parse(source, options, matter.boolean("showSequenceNumbers").value_or(false));
    return sequence::draw(std::move(model), matter, options, "sequence");
}

} // namespace cdiagram::detail
