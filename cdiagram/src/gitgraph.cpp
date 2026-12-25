// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Git graph (`gitGraph`): commits on branch lanes, with the links of
// branches, merges and cherry-picks. The commands are carried out one after
// the other as git would; a command that git would refuse is reported and has
// no effect. Time runs to the right (LR), down (TB) or up (BT), with a lane
// per branch.

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "gitGraph";
constexpr double kStep = 46.0;   ///< between two commits, at least
constexpr double kDot = 7.0;     ///< radius of a commit

enum class CommitType { Normal, Highlight, Reverse };
enum class Origin { Commit, Merge, CherryPick };
enum class Direction { Right, Down, Up };

struct Branch {
    std::string name;
    std::optional<double> order;
    int head = -1; ///< its last commit
};

struct Commit {
    std::size_t branch = 0;
    std::string id;                ///< as written, empty when git would make one up
    std::vector<std::string> tags;
    CommitType type = CommitType::Normal;
    Origin origin = Origin::Commit;
    std::vector<int> parents;      ///< the branch's own first; a cherry-pick's source last
    std::size_t line = 0;
};

struct History {
    std::vector<Branch> branches;
    std::vector<Commit> commits;
    LinkTable links;  ///< commit id / tag -> hyperlink (click …)
};

/// The words of a statement; a quoted text is one word and loses its quotes.
struct Word {
    std::string text;
    bool quoted = false;
};

std::vector<Word> split_words(std::string_view text) {
    std::vector<Word> out;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (c == ' ' || c == '\t') {
            ++i;
        } else if (const std::size_t end = c == '"' || c == '\'' ? text.find(c, i + 1)
                                                                 : std::string_view::npos;
                   end != std::string_view::npos) {
            out.push_back({std::string(text.substr(i + 1, end - i - 1)), true});
            i = end + 1;
        } else {
            // A word ends at white space, after a colon (`id:"x"`), or where
            // a quoted text begins.
            const std::size_t start = i++;
            while (i < text.size() && text[i - 1] != ':' && text[i] != ' ' && text[i] != '\t' &&
                   text[i] != '"')
                ++i;
            out.push_back({std::string(text.substr(start, i - start)), false});
        }
    }
    return out;
}

/// What follows the command: `[name] [key: value …]`.
struct Arguments {
    std::string name;
    std::map<std::string, std::string, std::less<>> values;
    std::vector<std::string> tags;
    bool has_tag = false; ///< `tag: ""` asks for none

    std::string value(std::string_view key) const {
        const auto it = values.find(key);
        return it == values.end() ? std::string() : it->second;
    }
};

/// Carries out the commands and keeps the state between them.
class Repository {
public:
    Repository(const FrontMatter& matter, const RenderOptions& options) : options_(options) {
        history_.branches.push_back({matter.text("mainBranchName").value_or("main"),
                                     matter.number("mainBranchOrder").value_or(0.0), -1});
    }

    /// False when `line` holds none of the commands.
    bool run(const SourceLine& line) {
        line_ = line.number;
        if (read_click_statement(line, options_, kType, history_.links)) return true;
        const std::size_t end = std::min(line.text.find_first_of(" \t"), line.text.size());
        const std::string command = line.text.substr(0, end);
        const std::vector<Word> words = split_words(std::string_view(line.text).substr(end));
        if (command == "commit") {
            commit(words);
        } else if (command == "branch") {
            branch(words);
        } else if (command == "checkout" || command == "switch") {
            checkout(words, command);
        } else if (command == "merge") {
            merge(words);
        } else if (command == "cherry-pick") {
            cherry_pick(words);
        } else {
            return false;
        }
        return true;
    }

    History take() { return std::move(history_); }

private:
    void warn(const std::string& message) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(kType, line_, message));
    }

    /// Read the arguments of `command`; those not in `keys` are reported.
    Arguments read(const std::vector<Word>& words, bool named, std::string_view command,
                   std::initializer_list<std::string_view> keys) const {
        Arguments out;
        std::size_t i = 0;
        if (named && !words.empty()) out.name = words[i++].text;
        for (; i < words.size(); ++i) {
            const Word& word = words[i];
            // `commit "text"` is short for `commit msg: "text"`.
            const bool message = word.quoted && !named;
            if (!message && (word.quoted || word.text.size() < 2 || word.text.back() != ':')) {
                warn("'" + excerpt(word.text) + "' is no part of " + std::string(command) +
                     " (ignored)");
                continue;
            }
            const std::string key = message ? "msg" : word.text.substr(0, word.text.size() - 1);
            std::string value;
            if (message)
                value = word.text;
            else if (i + 1 < words.size() &&
                     (words[i + 1].quoted || words[i + 1].text.back() != ':'))
                value = words[++i].text;
            else {
                warn("'" + key + ":' has no value (ignored)");
                continue;
            }
            if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
                warn("'" + excerpt(key) + ":' is no part of " + std::string(command) +
                     " (ignored)");
            } else if (key == "tag") {
                out.has_tag = true;
                if (!value.empty()) out.tags.push_back(std::move(value));
            } else if (key == "msg") {
                warn("the message '" + excerpt(value) + "' is not drawn: a commit shows its id");
            } else if (!out.values.emplace(key, std::move(value)).second) {
                warn("'" + key + ":' is written twice (kept the first)");
            }
        }
        return out;
    }

    CommitType type_of(const Arguments& arguments) const {
        const std::string type = arguments.value("type");
        if (type == "HIGHLIGHT") return CommitType::Highlight;
        if (type == "REVERSE") return CommitType::Reverse;
        if (!type.empty() && type != "NORMAL")
            warn("unknown commit type '" + excerpt(type) + "' (drawn as NORMAL)");
        return CommitType::Normal;
    }

    int branch_index(const std::string& name) const {
        for (std::size_t i = 0; i < history_.branches.size(); ++i)
            if (history_.branches[i].name == name) return static_cast<int>(i);
        return -1;
    }

    int& head() { return history_.branches[current_].head; }

    void add(Commit commit, int source = -1) {
        commit.branch = current_;
        commit.line = line_;
        if (head() >= 0) commit.parents.push_back(head());
        if (source >= 0) commit.parents.push_back(source);
        head() = static_cast<int>(history_.commits.size());
        if (!commit.id.empty() && !by_id_.emplace(commit.id, head()).second)
            warn("the id '" + excerpt(commit.id) + "' is used twice; a cherry-pick finds the first");
        history_.commits.push_back(std::move(commit));
    }

    void commit(const std::vector<Word>& words) {
        const Arguments arguments = read(words, false, "commit", {"id", "tag", "type", "msg"});
        Commit out;
        out.id = arguments.value("id");
        out.tags = arguments.tags;
        out.type = type_of(arguments);
        add(std::move(out));
    }

    void branch(const std::vector<Word>& words) {
        const Arguments arguments = read(words, true, "branch", {"order"});
        if (arguments.name.empty()) return warn("branch needs a name (ignored)");
        if (branch_index(arguments.name) >= 0)
            return warn("branch '" + excerpt(arguments.name) +
                        "' exists already; checkout switches to it (ignored)");
        Branch out{arguments.name, std::nullopt, head()};
        if (const std::string written = arguments.value("order"); !written.empty()) {
            double order = 0.0;
            if (parse_number(written, order))
                out.order = order;
            else
                warn("the order '" + excerpt(written) + "' is no number (ignored)");
        }
        history_.branches.push_back(std::move(out));
        current_ = history_.branches.size() - 1;
    }

    void checkout(const std::vector<Word>& words, const std::string& command) {
        const Arguments arguments = read(words, true, command, {});
        const int found = branch_index(arguments.name);
        // Switching to a branch that was never created: a silent no-op would
        // hide the typo, so say so and carry on.
        if (found < 0)
            return warn(command + " of unknown branch '" + excerpt(arguments.name) +
                        "' (ignored)");
        current_ = static_cast<std::size_t>(found);
    }

    void merge(const std::vector<Word>& words) {
        const Arguments arguments = read(words, true, "merge", {"id", "tag", "type"});
        const std::string what = "merge of branch '" + excerpt(arguments.name) + "' ";
        const int found = branch_index(arguments.name);
        if (found < 0)
            return warn("merge of unknown branch '" + excerpt(arguments.name) + "' (ignored)");
        const int source = history_.branches[static_cast<std::size_t>(found)].head;
        if (static_cast<std::size_t>(found) == current_)
            return warn(what + "into itself (ignored)");
        if (source < 0) return warn(what + "without any commits (ignored)");
        if (source == head())
            return warn(what + "that ends in the same commit (ignored)");
        Commit out;
        out.id = arguments.value("id");
        out.tags = arguments.tags;
        out.type = type_of(arguments);
        out.origin = Origin::Merge;
        add(std::move(out), source);
    }

    void cherry_pick(const std::vector<Word>& words) {
        const Arguments arguments = read(words, false, "cherry-pick", {"id", "tag", "parent"});
        const std::string id = arguments.value("id");
        const std::string what = "cherry-pick of '" + excerpt(id) + "' ";
        const auto found = by_id_.find(id);
        // An unknown id must not fabricate a commit.
        if (found == by_id_.end())
            return warn("cherry-pick of unknown commit id '" + excerpt(id) + "' (ignored)");
        const Commit& source = history_.commits[static_cast<std::size_t>(found->second)];
        if (source.branch == current_) return warn(what + "from its own branch (ignored)");
        if (head() < 0) return warn(what + "onto a branch without commits (ignored)");
        // Of a merge commit, only the difference to one of its parents can be
        // picked, so that parent has to be named.
        const std::string parent = arguments.value("parent");
        if (source.origin == Origin::Merge) {
            if (parent.empty())
                return warn(what + "needs parent: \"…\", since that commit is a merge (ignored)");
            if (std::none_of(source.parents.begin(), source.parents.end(), [&](int p) {
                    return history_.commits[static_cast<std::size_t>(p)].id == parent;
                }))
                return warn(what + "names '" + excerpt(parent) +
                            "', which is no parent of that commit (ignored)");
        } else if (!parent.empty()) {
            warn(what + "needs no parent: that commit is no merge");
        }
        Commit out;
        out.origin = Origin::CherryPick;
        out.tags = arguments.tags;
        if (!arguments.has_tag)
            out.tags = {"cherry-pick:" + id +
                        (source.origin == Origin::Merge ? "|parent:" + parent : "")};
        add(std::move(out), found->second);
    }

    const RenderOptions& options_;
    History history_;
    std::map<std::string, int, std::less<>> by_id_;
    std::size_t current_ = 0;
    std::size_t line_ = 0;
};

Direction read_direction(const Document& source, const RenderOptions& options) {
    const SourceLine& header = significant_lines(source).front();
    std::string rest = header.text.substr(std::min<std::size_t>(8, header.text.size()));
    if (const std::size_t colon = rest.find(':'); colon != std::string::npos) rest.resize(colon);
    rest = cworks::trim(rest);
    if (rest == "TB" || rest == "TD") return Direction::Down;
    if (rest == "BT") return Direction::Up;
    if (!rest.empty() && rest != "LR")
        diagnose_unsupported(options, kType, header.number, rest, "expects LR, TB or BT");
    return Direction::Right;
}

/// Measured and placed. "Along" is the axis of time, "across" that of the
/// lanes; at() turns the two into x and y.
class Layout {
public:
    Layout(const History& history, Direction direction, const FrontMatter& matter,
           const RenderOptions& options)
        : history_(history), direction_(direction), options_(options), style_(style_for(options)),
          branch_font_(options.theme.base_font().with_weight(cplot::FontWeight::Bold)),
          small_(options.theme.base_font().with_size(options.theme.base_font().size - 1.0)),
          show_branches_(matter.boolean("showBranches").value_or(true)) {
        canvas_.background = style_.page;
        const bool show_ids = matter.boolean("showCommitLabel").value_or(true);
        const std::optional<bool> rotate = matter.boolean("rotateCommitLabel");
        const bool parallel = matter.boolean("parallelCommits").value_or(false);

        std::vector<std::size_t> position;
        for (std::size_t i = 0; i < history_.commits.size(); ++i) {
            const Commit& commit = history_.commits[i];
            const LabelSite site{&options_, kType, commit.line};
            ids_.push_back(show_ids ? make_label(commit.id, site, {small_}, kFreeText) : Label());
            tags_.emplace_back();
            for (const std::string& tag : commit.tags)
                tags_.back().push_back(make_label(tag, site, {small_}, kFreeText));
            // One after the other, or each right after its last parent.
            std::size_t at = parallel ? 0 : i;
            if (parallel)
                for (const int parent : commit.parents)
                    at = std::max(at, position[static_cast<std::size_t>(parent)] + 1);
            position.push_back(at);
        }
        // Leaning, an id leaves the way down from its commit free, where the
        // lines of branches and merges run.
        leaning_ = direction_ == Direction::Right && rotate.value_or(true);
        if (rotate && direction_ != Direction::Right && *rotate)
            diagnose_unsupported(options_, kType, 1, "rotateCommitLabel",
                                 "ids stand beside their commits in this direction");
        position_ = std::move(position);
        order_lanes();
    }

    cplot::Scene build() {
        if (direction_ == Direction::Right)
            place_rightward();
        else
            place_downward();
        draw();
        return canvas_.bake();
    }

private:
    static constexpr double kTagPad = 4.0;
    static constexpr double kTagGap = 3.0;
    static constexpr double kMargin = 22.0;
    static constexpr double kDiagonal = 0.70710678118654752; ///< cos 45°

    double tag_height() const { return small_.size * 1.4; }
    double pill_height() const { return branch_font_.size * 1.35 + 6.0; }

    /// The lane of each branch: by `order`; those without one after the main
    /// branch's usual 0 and before 1, as they were created.
    void order_lanes() {
        const std::vector<Branch>& branches = history_.branches;
        std::vector<std::size_t> sorted(branches.size());
        for (std::size_t i = 0; i < sorted.size(); ++i) sorted[i] = i;
        std::stable_sort(sorted.begin(), sorted.end(), [&](std::size_t a, std::size_t b) {
            return branches[a].order.value_or(0.5) < branches[b].order.value_or(0.5);
        });
        lane_.resize(branches.size());
        for (std::size_t i = 0; i < sorted.size(); ++i) lane_[sorted[i]] = i;
        for (const Branch& branch : branches)
            names_.push_back(make_label(branch.name, {&options_, kType, 0}, {branch_font_}, kFreeText));
    }

    std::size_t lane_of(std::size_t commit) const {
        return lane_[history_.commits[commit].branch];
    }
    std::size_t last_position() const {
        return *std::max_element(position_.begin(), position_.end());
    }

    void place_rightward() {
        const std::size_t lanes = lane_.size(), count = history_.commits.size();
        // Above a lane there is room for its tallest stack of tags, below it
        // for its longest id.
        std::vector<double> above(lanes, kDot + 4.0), below(lanes, kDot + 4.0);
        if (show_branches_)
            for (std::size_t i = 0; i < lanes; ++i)
                above[i] = below[i] = std::max(kDot + 4.0, pill_height() / 2.0 + 2.0);
        double names_w = 0.0;
        for (const Label& name : names_) names_w = std::max(names_w, name.width() + 16.0);
        double start = kMargin + (show_branches_ ? names_w + 18.0 : kDot);

        // Along: at least a step each, more where tags or level ids of the
        // same lane would touch.
        std::vector<std::vector<std::size_t>> at_position(last_position() + 1);
        for (std::size_t i = 0; i < count; ++i) at_position[position_[i]].push_back(i);
        std::vector<double> used(lanes, 0.0);
        std::vector<double> x(at_position.size(), 0.0);
        for (std::size_t p = 0; p < x.size(); ++p) {
            x[p] = p == 0 ? start : x[p - 1] + kStep;
            for (const std::size_t i : at_position[p]) {
                const std::size_t lane = lane_of(i);
                double half = leaning_ ? 0.0 : ids_[i].width() / 2.0;
                for (const Label& tag : tags_[i]) half = std::max(half, tag.width() / 2.0 + kTagPad);
                // The first ones must not run into the branch's name.
                const double from = std::max(used[lane], start - 14.0);
                if (half > 0.0) x[p] = std::max(x[p], from + 6.0 + half);
                if (leaning_ && !ids_[i].empty())
                    x[p] = std::max(x[p], 8.0 + (ids_[i].width() + ids_[i].height()) * kDiagonal);
            }
            for (const std::size_t i : at_position[p]) {
                const std::size_t lane = lane_of(i);
                double half = leaning_ ? 0.0 : ids_[i].width() / 2.0;
                for (const Label& tag : tags_[i]) half = std::max(half, tag.width() / 2.0 + kTagPad);
                if (half > 0.0) used[lane] = x[p] + half;
                const double stack = static_cast<double>(tags_[i].size()) * (tag_height() + kTagGap);
                if (stack > 0.0) above[lane] = std::max(above[lane], kDot + 3.0 + stack);
                if (!ids_[i].empty())
                    below[lane] = std::max(
                        below[lane], kDot + 6.0 + (leaning_ ? (ids_[i].width() + ids_[i].height()) *
                                                                  kDiagonal
                                                            : ids_[i].height()));
            }
        }
        double right = x.back() + kDot;
        for (const double edge : used) right = std::max(right, edge);
        std::vector<double> y(lanes);
        double top = kMargin;
        for (std::size_t i = 0; i < lanes; ++i) {
            y[i] = top + above[i];
            top = y[i] + below[i] + 8.0;
        }
        for (std::size_t i = 0; i < count; ++i) points_.push_back({x[position_[i]], y[lane_of(i)]});
        lane_across_ = y;
        canvas_.width = right + kMargin;
        canvas_.height = top - 8.0 + kMargin;
        first_ = start - 10.0;
        end_ = canvas_.width - kMargin / 2.0;
        half_step_ = kStep / 2.0;
    }

    void place_downward() {
        const std::size_t lanes = lane_.size(), count = history_.commits.size();
        // Ids and tags stand to the left of their commit.
        std::vector<double> left(lanes, kDot + 4.0), right(lanes, kDot + 4.0);
        double row = 40.0;
        for (std::size_t i = 0; i < count; ++i) {
            double width = ids_[i].empty() ? 0.0 : ids_[i].width() + 6.0;
            for (const Label& tag : tags_[i]) width += tag.width() + 2.0 * kTagPad + 6.0;
            left[lane_of(i)] = std::max(left[lane_of(i)], kDot + 6.0 + width);
            row = std::max(row, ids_[i].height() + 8.0);
        }
        if (show_branches_)
            for (std::size_t b = 0; b < lanes; ++b) {
                const double half = names_[b].width() / 2.0 + 8.0;
                left[lane_[b]] = std::max(left[lane_[b]], half);
                right[lane_[b]] = std::max(right[lane_[b]], half);
            }
        lane_across_.assign(lanes, 0.0);
        double edge = kMargin;
        for (std::size_t i = 0; i < lanes; ++i) {
            lane_across_[i] = edge + left[i];
            edge = lane_across_[i] + right[i] + 14.0;
        }
        canvas_.width = edge - 14.0 + kMargin;
        const double head = show_branches_ ? pill_height() + 20.0 : kDot;
        const double length = head + static_cast<double>(last_position()) * row + kDot + 8.0;
        canvas_.height = length + 2.0 * kMargin;
        const bool up = direction_ == Direction::Up;
        for (std::size_t i = 0; i < count; ++i) {
            const double along = kMargin + head + static_cast<double>(position_[i]) * row;
            points_.push_back({lane_across_[lane_of(i)], up ? canvas_.height - along : along});
        }
        first_ = kMargin + (show_branches_ ? pill_height() + 2.0 : 0.0);
        end_ = canvas_.height - kMargin / 2.0;
        half_step_ = row / 2.0;
    }

    /// The way from a commit to a later one on another lane. A branch leaves
    /// its commit across the lanes and then runs along its own; a merge runs
    /// along its lane and then goes across. Where a commit is in the way, and
    /// for a cherry-pick, whose source may have commits after it, the line
    /// changes lanes half a step after the first or before the second.
    std::vector<Point> route(std::size_t from, std::size_t to, bool leaves, bool picked) const {
        const Point a = points_[from], b = points_[to];
        const bool rightward = direction_ == Direction::Right;
        const auto along = [&](Point p) { return rightward ? p.x : p.y; };
        const auto across = [&](Point p) { return rightward ? p.y : p.x; };
        const auto point = [&](double s, double t) { return rightward ? Point{s, t} : Point{t, s}; };
        const double sign = along(b) > along(a) ? 1.0 : -1.0;
        const auto free = [&](double s) {
            const double low = std::min(across(a), across(b)), high = std::max(across(a), across(b));
            const auto found = crowd_.find(s);
            if (found == crowd_.end()) return true;
            return std::none_of(found->second.begin(), found->second.end(),
                                [&](double t) { return t > low && t < high; });
        };
        if (picked) {
            // Between the two lanes the dashed line meets no commit.
            // It turns nearer to its ends than a merge does, whose line may
            // run beside it.
            const double turn_a = along(a) + sign * half_step_ * 0.6;
            const double turn_b = along(b) - sign * half_step_ * 0.6;
            const double channel = across(b) + (across(a) > across(b) ? 1.0 : -1.0) * (kDot + 8.0);
            return {a, point(turn_a, across(a)), point(turn_a, channel), point(turn_b, channel),
                    point(turn_b, across(b)), b};
        }
        if (leaves) {
            if (free(along(a))) return {a, point(along(a), across(b)), b};
            const double turn = along(a) + sign * half_step_;
            return {a, point(turn, across(a)), point(turn, across(b)), b};
        }
        if (free(along(b))) return {a, point(along(b), across(a)), b};
        const double turn = along(b) - sign * half_step_;
        return {a, point(turn, across(a)), point(turn, across(b)), b};
    }

    /// `points` joined by straight lines with round corners.
    static cplot::PathItem rounded(const std::vector<Point>& points, const ShapeStyle& style) {
        constexpr double kRadius = 10.0;
        // Circle-like corner: the control points lie 45 % of the radius
        // before the corner itself.
        constexpr double kReach = 0.45;
        cplot::PathItem out;
        out.style = style;
        out.move_to(points.front());
        const auto toward = [](Point from, Point to, double distance) {
            // Every stretch is level or upright.
            const double dx = to.x - from.x, dy = to.y - from.y;
            const double length = std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
            if (length == 0.0) return from;
            return Point{from.x + dx / length * distance, from.y + dy / length * distance};
        };
        const auto length = [](Point p, Point q) {
            const double dx = q.x - p.x, dy = q.y - p.y;
            return std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
        };
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const double r = std::min({kRadius, length(points[i - 1], points[i]) / 2.0,
                                       length(points[i], points[i + 1]) / 2.0});
            out.line_to(toward(points[i], points[i - 1], r));
            out.curve_to(toward(points[i], points[i - 1], r * kReach),
                         toward(points[i], points[i + 1], r * kReach),
                         toward(points[i], points[i + 1], r));
        }
        out.line_to(points.back());
        return out;
    }

    void draw_links() {
        for (std::size_t i = 0; i < points_.size(); ++i)
            crowd_[direction_ == Direction::Right ? points_[i].x : points_[i].y].push_back(
                direction_ == Direction::Right ? points_[i].y : points_[i].x);
        for (std::size_t to = 0; to < history_.commits.size(); ++to) {
            const Commit& commit = history_.commits[to];
            for (std::size_t k = 0; k < commit.parents.size(); ++k) {
                const std::size_t from = static_cast<std::size_t>(commit.parents[k]);
                const bool picked = commit.origin == Origin::CherryPick &&
                                    k + 1 == commit.parents.size();
                const bool merged = commit.origin == Origin::Merge && k + 1 == commit.parents.size() &&
                                    commit.parents.size() > 1;
                // A branch's line wears its own colour from where it leaves; a
                // merged or picked one that of where it comes from.
                const std::size_t color_of = picked || merged ? from : to;
                ShapeStyle line;
                line.stroke = style_.series(history_.commits[color_of].branch);
                line.stroke_width = picked ? 1.6 : 2.4;
                line.cap = cplot::LineCap::Round;
                line.join = cplot::LineJoin::Round;
                if (picked) line.dash = cplot::DashPattern{{4.0, 4.0}};
                if (lane_of(from) == lane_of(to))
                    canvas_.line(points_[from], points_[to], line);
                else
                    canvas_.path(rounded(route(from, to, !merged, picked), line));
            }
        }
    }

    void draw_branches() {
        const bool rightward = direction_ == Direction::Right;
        for (std::size_t b = 0; b < history_.branches.size(); ++b) {
            const double across = lane_across_[lane_[b]];
            ShapeStyle track;
            track.stroke = style_.grid;
            track.stroke_width = 1.0;
            track.dash = cplot::DashPattern{{2.0, 3.0}};
            const Label& name = names_[b];
            const double w = name.width() + 16.0, h = pill_height();
            RectF pill;
            if (rightward) {
                canvas_.line({first_, across}, {end_, across}, track);
                pill = {kMargin, across - h / 2.0, w, h};
            } else {
                const bool up = direction_ == Direction::Up;
                const double y0 = up ? canvas_.height - first_ : first_;
                const double y1 = up ? canvas_.height - end_ : end_;
                canvas_.line({across, y0}, {across, y1}, track);
                pill = {across - w / 2.0, up ? canvas_.height - kMargin - h : kMargin, w, h};
            }
            ShapeStyle fill;
            fill.fill = style_.series(b);
            canvas_.rounded_rect(pill, 5.0, fill);
            name.draw(canvas_, {pill.x + w / 2.0, pill.y + h / 2.0}, text_on(*fill.fill, style_));
        }
    }

    /// HIGHLIGHT is a square and REVERSE a crossed circle, as in Mermaid; a
    /// merge is a ring and a cherry-pick a circle with a small one inside.
    void draw_commit(const Commit& commit, Point p) {
        ShapeStyle dot;
        dot.fill = style_.series(commit.branch);
        dot.stroke = style_.label_mask;
        dot.stroke_width = 1.5;
        if (commit.type == CommitType::Highlight) {
            canvas_.rect(RectF{p.x - kDot, p.y - kDot, 2.0 * kDot, 2.0 * kDot}, dot);
        } else {
            canvas_.circle(p, kDot, dot);
        }
        if (commit.type == CommitType::Reverse) {
            ShapeStyle bar;
            bar.stroke = style_.label_mask;
            bar.stroke_width = 1.8;
            canvas_.line({p.x - 3.5, p.y - 3.5}, {p.x + 3.5, p.y + 3.5}, bar);
            canvas_.line({p.x - 3.5, p.y + 3.5}, {p.x + 3.5, p.y - 3.5}, bar);
        } else if (commit.type == CommitType::Normal && commit.origin != Origin::Commit) {
            ShapeStyle inner;
            inner.fill = style_.label_mask;
            canvas_.circle(p, commit.origin == Origin::Merge ? 4.0 : 2.0, inner);
        }
    }

    void draw_tag(const Label& tag, const RectF& box) {
        ShapeStyle pill;
        pill.fill = style_.note_fill;
        pill.stroke = style_.note_stroke;
        pill.stroke_width = 1.0;
        canvas_.rounded_rect(box, 3.0, pill);
        tag.draw(canvas_, {box.x + box.w / 2.0, box.y + box.h / 2.0},
                 text_on(cplot::composite(style_.note_fill, style_.label_mask), style_));
    }

    void draw_leaning(const Label& id, Point p) {
        // The end of the text lies under the commit, so far to its left that
        // a line coming up from below passes it.
        const double w = (id.width() + 4.0) * kDiagonal, h = id.height() / 2.0 * kDiagonal;
        const Point end{p.x - h - 1.0, p.y + kDot + 6.0};
        ShapeStyle mask;
        mask.fill = style_.label_mask.with_alpha(0.75);
        canvas_.polygon({{end.x - h, end.y - h}, {end.x + h, end.y + h},
                         {end.x + h - w, end.y + h + w}, {end.x - h - w, end.y - h + w}},
                        mask);
        id.draw(canvas_, end, style_.muted, HAlign::Right, VAlign::Middle, -45.0);
    }

    void draw() {
        if (show_branches_) draw_branches();
        draw_links();
        for (std::size_t i = 0; i < history_.commits.size(); ++i) {
            const Commit& commit = history_.commits[i];
            const Point p = points_[i];
            if (direction_ == Direction::Right) {
                if (leaning_ && !ids_[i].empty())
                    draw_leaning(ids_[i], p);
                else
                    ids_[i].draw_masked(canvas_, {p.x, p.y + kDot + 4.0}, style_.muted,
                                        style_.label_mask, HAlign::Center, VAlign::Top);
                double bottom = p.y - kDot - 3.0;
                for (const Label& tag : tags_[i]) {
                    const double w = tag.width() + 2.0 * kTagPad;
                    draw_tag(tag, {p.x - w / 2.0, bottom - tag_height(), w, tag_height()});
                    bottom -= tag_height() + kTagGap;
                }
            } else {
                double right = p.x - kDot - 6.0;
                if (!ids_[i].empty()) {
                    ids_[i].draw_masked(canvas_, {right, p.y}, style_.muted, style_.label_mask,
                                        HAlign::Right, VAlign::Middle);
                    right -= ids_[i].width() + 6.0;
                }
                for (const Label& tag : tags_[i]) {
                    const double w = tag.width() + 2.0 * kTagPad;
                    draw_tag(tag, {right - w, p.y - tag_height() / 2.0, w, tag_height()});
                    right -= w + 6.0;
                }
            }
            draw_commit(commit, p);
            // A commit is small, so its hit area is the square around it
            // rather than the circle: aiming at one should not demand pixel
            // accuracy.
            const RectF grip{p.x - 9.0, p.y - 9.0, 18.0, 18.0};
            if (options_.regions != nullptr)
                options_.regions->push_back({"#" + std::to_string(i), 0 /* HitRole::Node */, grip,
                                             {}, {}, {}, commit.line});
            // A commit answers to its id or, failing that, to a tag.
            const LinkDirective* link = commit.id.empty() ? nullptr
                                                          : find_link(history_.links, {commit.id});
            for (const std::string& tag : commit.tags)
                if (link == nullptr) link = find_link(history_.links, {tag});
            if (link != nullptr) canvas_.add_link(grip, link->href, link->title, link->target);
        }
    }

    const History& history_;
    const Direction direction_;
    const RenderOptions& options_;
    const DiagramStyle style_;
    const Font branch_font_;
    const Font small_;
    const bool show_branches_;
    bool leaning_ = false;              ///< the ids stand at 45°
    std::vector<Label> ids_;            ///< by commit
    std::vector<std::vector<Label>> tags_;
    std::vector<Label> names_;          ///< by branch
    std::vector<std::size_t> position_; ///< of each commit in time
    std::vector<std::size_t> lane_;     ///< of each branch
    std::vector<double> lane_across_;   ///< of each lane
    std::vector<Point> points_;         ///< of each commit
    std::map<double, std::vector<double>> crowd_; ///< the lanes used at each point in time
    double first_ = 0.0, end_ = 0.0;    ///< where the lanes begin and end
    double half_step_ = kStep / 2.0;
    Canvas canvas_;
};

} // namespace

cplot::Scene build_git(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {"commit", "branch", "checkout", "switch",
                                                    "merge",  "cherry-pick", "click"};
    const FrontMatter matter(source, options, kType);
    const Direction direction = read_direction(source, options);
    Repository repository(matter, options);
    for_each_statement(source, options, kKnown,
                       [&](const SourceLine& line) { return repository.run(line); });
    const History history = repository.take();
    if (history.commits.empty()) throw Error(cworks::validation_failed("gitGraph: no commits"));
    return Layout(history, direction, matter, options).build();
}

} // namespace cdiagram::detail
