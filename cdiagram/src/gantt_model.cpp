// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "gantt_model.hpp"

#include <algorithm>
#include <memory>
#include <string_view>
#include <unordered_map>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"

namespace cdiagram::detail {

// -- working days ------------------------------------------------------------------

void WorkCalendar::finish() {
    any_ = !excluded_.empty();
    open_per_week_ = 0;
    for (const bool closed : closed_weekday_) {
        any_ = any_ || closed;
        open_per_week_ += closed ? 0 : 1;
    }
    const auto sort_unique = [](std::vector<std::int64_t>& days) {
        std::sort(days.begin(), days.end());
        days.erase(std::unique(days.begin(), days.end()), days.end());
    };
    sort_unique(excluded_);
    sort_unique(included_);
    exceptions_.clear();
    for (const std::int64_t day : excluded_)
        if (!closed_weekday_[weekday_of(day)] &&
            !std::binary_search(included_.begin(), included_.end(), day))
            exceptions_.emplace_back(day, -1);
    for (const std::int64_t day : included_)
        if (closed_weekday_[weekday_of(day)]) exceptions_.emplace_back(day, 1);
    std::sort(exceptions_.begin(), exceptions_.end());
    std::int64_t sum = 0;
    for (auto& [day, change] : exceptions_) change = sum += change;
}

std::int64_t WorkCalendar::open_until(std::int64_t day) const {
    // Whole weeks since a Sunday before every date, then the days after them.
    constexpr std::int64_t kOrigin = kFirstInstant / kDayMs - 7;
    const std::int64_t since = day - kOrigin;
    std::int64_t open = since / 7 * open_per_week_;
    for (std::int64_t d = since / 7 * 7; d < since; ++d)
        if (!closed_weekday_[weekday_of(kOrigin + d + 1)]) ++open;
    const auto after = std::upper_bound(
        exceptions_.begin(), exceptions_.end(), day,
        [](std::int64_t value, const auto& exception) { return value < exception.first; });
    return after == exceptions_.begin() ? open : open + std::prev(after)->second;
}

std::optional<std::int64_t> WorkCalendar::nth_open_day_after(std::int64_t day, std::int64_t n,
                                                             std::int64_t last) const {
    const std::int64_t wanted = open_until(day) + n;
    if (last <= day || open_until(last) < wanted) return std::nullopt;
    std::int64_t low = day, high = last;  // open_until(low) < wanted <= open_until(high)
    while (high - low > 1) {
        const std::int64_t middle = low + (high - low) / 2;
        (open_until(middle) < wanted ? low : high) = middle;
    }
    return high;
}

std::int64_t WorkCalendar::last_open_day(std::int64_t day, std::int64_t after) const {
    const std::int64_t count = open_until(day);
    std::int64_t low = after, high = day;  // the first day that reaches `count`
    if (open_until(low) == count) return after;
    while (high - low > 1) {
        const std::int64_t middle = low + (high - low) / 2;
        (open_until(middle) < count ? low : high) = middle;
    }
    return high;
}

namespace {

constexpr std::string_view kType = "gantt";
constexpr std::int64_t kLastDay = kLastInstant / kDayMs;
/// More tasks than any picture can show, and few enough that a hostile source
/// cannot make the layout run for long.
constexpr std::size_t kMaxTasks = 10'000;

std::string quoted(std::string_view text) { return "'" + std::string(text) + "'"; }

/// The words of `text`, separated by blanks (and commas where `commas`).
std::vector<std::string> words_of(std::string_view text, bool commas) {
    std::vector<std::string> words;
    std::string word;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || (commas && c == ',')) {
            if (!word.empty()) words.push_back(std::move(word));
            word.clear();
        } else {
            word.push_back(c);
        }
    }
    if (!word.empty()) words.push_back(std::move(word));
    return words;
}

/// The items of a task's metadata, trimmed; empty ones keep their place.
std::vector<std::string> items_of(const std::string& text) {
    std::vector<std::string> items;
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = text.find(',', start);
        items.push_back(cworks::trim(text.substr(start, comma - start)));
        if (comma == std::string::npos) return items;
        start = comma + 1;
    }
}

/// `word` followed by blanks and something: what follows. `after a b` → `a b`.
std::optional<std::string> after_word(const std::string& text, std::string_view word) {
    if (!starts_word(text, word)) return std::nullopt;
    return cworks::trim(text.substr(word.size()));
}

bool looks_like_id(std::string_view text) {
    const auto letter = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
               static_cast<unsigned char>(c) >= 0x80;
    };
    return !text.empty() && letter(text.front()) &&
           std::all_of(text.begin(), text.end(), [&](char c) {
               return letter(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
           });
}

/// A number with or without letters behind it: a duration whose unit does
/// not exist (`3dX`) or is missing (`5`).
bool looks_like_duration(std::string_view text) {
    const std::size_t digits = text.find_first_not_of("0123456789.");
    if (digits == 0 || text.empty()) return false;
    return digits == std::string_view::npos ||
           std::all_of(text.begin() + static_cast<std::ptrdiff_t>(digits), text.end(), [](char c) {
               return c == ' ' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
           });
}

/// Where a task begins, as written.
struct StartRule {
    enum class Kind { Previous, At, After } kind = Kind::Previous;
    Millis at = 0;
    std::vector<std::string> ids{};
};
/// Where a task ends, as written.
struct EndRule {
    enum class Kind { None, At, For, Until } kind = Kind::None;
    Millis at = 0;
    Duration duration{};
    std::vector<std::string> ids{};
};

class Reader {
public:
    Reader(const Document& document, const RenderOptions& options)
        : document_(document), options_(options) {}

    GanttModel read() {
        read_statements();
        model_.date_format = DateFormat(date_format_);
        check_date_format();
        read_calendar();
        for (const RawTask& raw : raw_tasks_) read_task(raw);
        if (model_.tasks.empty())
            throw Error(cworks::validation_failed("gantt: no tasks"));
        schedule();
        attach_links();
        return std::move(model_);
    }

private:
    struct RawTask {
        std::string name;
        std::string data;
        const SourceLine* statement = nullptr;
        int section = -1;
    };
    struct RawDays {
        std::string text;
        std::size_t line = 0;
        bool included = false;
    };

    struct RawLink {
        std::string id;
        LinkDirectivePtr link;
        std::size_t line = 0;
    };

    // -- reporting --

    void warn(std::size_t line, std::string_view what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(kType, line, what));
    }

    /// Refuse the chart because of one statement, with a span for a caret.
    [[noreturn]] void refuse(const SourceLine& statement, std::string_view what) const {
        cworks::AppError error =
            cworks::validation_failed(at_line(kType, statement.number, what));
        std::size_t offset = 0;
        const std::string& text = document_.text();
        for (std::size_t line = 1; line < statement.number; ++line) {
            const std::size_t end = text.find('\n', offset);
            if (end == std::string::npos) break;
            offset = end + 1;
        }
        error.source_span = cworks::SourceSpan{offset + statement.indent,
                                               std::max<std::size_t>(statement.text.size(), 1)};
        throw Error(std::move(error));
    }

    [[noreturn]] void refuse_task(std::size_t index, std::string_view what) const {
        refuse(*raw_tasks_[index].statement, "task " + task_name(index) + " " + std::string(what));
    }

    std::string task_name(std::size_t index) const {
        const GanttTask& task = model_.tasks[index];
        if (!task.name.empty()) return quoted(task.name);
        return task.id.empty() ? "without a name" : quoted(task.id);
    }

    // -- statements --

    void read_statements() {
        static const std::vector<std::string> kKnown = {
            "title",        "dateFormat", "inclusiveEndDates", "axisFormat", "tickInterval",
            "topAxis",      "excludes",   "includes",          "weekend",    "weekday",
            "todayMarker",  "section",    "click"};
        const SourceLine& header = document_.statements().front();
        const std::string behind = cworks::trim(header.text.substr(kType.size()));
        if (!behind.empty() && behind != ";")
            warn(header.number, quoted(excerpt(behind)) + " behind 'gantt' was ignored; every "
                                "statement needs a line of its own");
        int section = -1;
        for_each_statement(document_, options_, kKnown, [&](const SourceLine& statement) {
            const std::string& text = statement.text;
            if (text.front() == '#') return true;  // a comment in this grammar
            if (is_click_statement(text)) {
                read_click(statement);
                return true;
            }
            if (read_directive(statement, section)) return true;
            const std::size_t colon = text.find(':');
            if (colon == std::string::npos) return false;
            if (raw_tasks_.size() == kMaxTasks)
                refuse(statement, "the chart has more than " + std::to_string(kMaxTasks) + " tasks");
            // Behind a colon the shared reader keeps `%%`, which may be text
            // there. In a task's metadata it can only begin a comment.
            std::string data = value_of(statement, colon + 1);
            data = cworks::trim(data.substr(0, data.find("%%")));
            raw_tasks_.push_back({cworks::trim(text.substr(0, colon)), std::move(data), &statement,
                                  section});
            return true;
        });
        std::vector<bool> used(model_.sections.size());
        for (const RawTask& task : raw_tasks_)
            if (task.section >= 0) used[static_cast<std::size_t>(task.section)] = true;
        for (std::size_t i = 0; i < used.size(); ++i)
            if (!used[i])
                warn(model_.sections[i].line, "section " + quoted(model_.sections[i].name) +
                                                  " has no tasks and is not drawn");
    }

    /// The value of a statement that begins at `from`: up to the `#` of a
    /// comment or a `;`, which this grammar has at the end of a line only.
    std::string value_of(const SourceLine& statement, std::size_t from) const {
        const std::string& text = statement.text;
        const std::size_t end = text.find_first_of("#;", from);
        if (end != std::string::npos && text[end] == ';') {
            const std::string behind = cworks::trim(text.substr(end + 1));
            if (!behind.empty() && behind.front() != '#')
                warn(statement.number, quoted(excerpt(behind)) + " behind the ';' was ignored; every "
                                       "statement needs a line of its own");
        }
        return cworks::trim(text.substr(from, end == std::string::npos ? end : end - from));
    }

    /// The statements that begin with a keyword. Keywords are recognised in
    /// any case, as in Mermaid.
    bool read_directive(const SourceLine& statement, int& section) {
        static constexpr std::string_view kKeywords[] = {
            "dateFormat", "inclusiveEndDates", "axisFormat", "tickInterval", "topAxis",
            "excludes",   "includes",          "weekend",    "weekday",      "todayMarker",
            "section",    "title"};
        const std::string& text = statement.text;
        const std::size_t line = statement.number;
        std::string_view keyword;
        for (const std::string_view candidate : kKeywords)
            if (starts_word_ci(text, candidate) ||
                (text.size() > candidate.size() && text[candidate.size()] == ':' &&
                 starts_word_ci(text.substr(0, candidate.size()), candidate)))
                keyword = candidate;
        if (keyword.empty()) return false;
        const auto malformed = [&](std::string_view why) {
            diagnose_unsupported(options_, kType, line, keyword, why);
        };
        if (text.size() > keyword.size() && text[keyword.size()] == ':') {
            malformed("a Gantt keyword is followed by a space, not a colon");
            return true;
        }
        if (keyword == "section") {
            // A name runs to the end of the line, whatever is in it.
            std::string value = cworks::trim(text.substr(keyword.size()));
            if (value.empty()) {
                malformed("a section needs a name");
                return true;
            }
            if (const std::size_t colon = value.find(':');
                colon != std::string::npos && colon + 1 < value.size() &&
                read_duration(items_of(value.substr(colon + 1)).back()))
                warn(line, "this line is read as a section because it begins with 'section'");
            section = static_cast<int>(model_.sections.size());
            model_.sections.push_back({std::move(value), line});
            return true;
        }
        if (keyword == "todayMarker") {
            // A picture that shows the day it was made changes every day.
            const std::string style = cworks::trim(text.substr(keyword.size()));
            if (style.substr(0, style.find(';')) != "off")
                malformed("the output does not depend on the day it is made, so today is not marked");
            return true;
        }
        const std::string value = value_of(statement, keyword.size());
        if (keyword == "inclusiveEndDates" || keyword == "topAxis") {
            if (!value.empty()) warn(line, quoted(keyword) + " takes no value; " + quoted(value) + " was ignored");
            (keyword == "topAxis" ? model_.top_axis : inclusive_end_dates_) = true;
            return true;
        }
        if (value.empty()) {
            malformed("it needs a value");
            return true;
        }
        if (keyword == "dateFormat") {
            set_once(date_format_line_, line, keyword);
            date_format_ = value;
        } else if (keyword == "axisFormat") {
            set_once(model_.axis_format_line, line, keyword);
            model_.axis_format = value;
        } else if (keyword == "tickInterval") {
            set_once(model_.tick_interval_line, line, keyword);
            model_.tick_interval = value;
        } else if (keyword == "excludes" || keyword == "includes") {
            raw_days_.push_back({value, line, keyword == "includes"});
        } else if (keyword == "weekend") {
            const std::optional<int> day = weekday_named(value);
            if (day == 5 || day == 6) weekend_start_ = *day;
            else malformed("a weekend begins on friday or saturday, not on " + quoted(value));
        } else if (keyword == "weekday") {
            if (const std::optional<int> day = weekday_named(value)) model_.week_start = day;
            else malformed(quoted(value) + " is not a day of the week");
        }
        return true;
    }

    /// A setting given twice: the last one holds, as in Mermaid.
    void set_once(std::size_t& at, std::size_t line, std::string_view keyword) const {
        if (at != 0)
            warn(line, quoted(keyword) + " replaces the one in line " + std::to_string(at));
        at = line;
    }

    void read_click(const SourceLine& statement) {
        std::string ids;
        LinkDirective link;
        const bool parsed = parse_click_statement(statement.text, ids, link);
        if (!parsed) {
            diagnose_unsupported(options_, kType, statement.number, "click",
                                 "expected: click <task id> href \"<address>\"");
            return;
        }
        if (link.callback) {
            // `click a call f() href "…"` has a link as well.
            diagnose_unsupported(options_, kType, statement.number, "click",
                                 "callbacks are not rendered in a static export");
            const std::size_t href = statement.text.find(" href ");
            if (href == std::string::npos) return;
            std::string again;
            if (!parse_click_statement("click " + ids + statement.text.substr(href), again, link) ||
                link.callback)
                return;
        } else if (statement.text.find("\" call ") != std::string::npos) {
            diagnose_unsupported(options_, kType, statement.number, "call",
                                 "callbacks are not rendered in a static export");
        }
        const auto shared = std::make_shared<const LinkDirective>(std::move(link));
        for (const std::string& id : words_of(ids, true))
            raw_links_.push_back({id, shared, statement.number});
    }

    // -- calendar --

    void check_date_format() const {
        if (date_format_line_ == 0) return;
        for (const std::string& letters : model_.date_format.literal_letters())
            warn(date_format_line_, quoted(letters) + " in the dateFormat is not a date token and "
                                    "stands for these letters themselves");
        if (date_format_.find(',') != std::string::npos)
            warn(date_format_line_, "a dateFormat with a comma matches no date, because a comma "
                                    "separates the items of a task");
    }

    void read_calendar() {
        static const std::vector<std::string> kKnown = {
            "weekends", "sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
        std::size_t weekday_line = 0;
        for (const RawDays& days : raw_days_) {
            for (const std::string& word : words_of(days.text, true)) {
                std::string lower = word;
                for (char& c : lower)
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                if (!days.included && lower == "weekends") {
                    model_.calendar.exclude_weekday(weekend_start_);
                    model_.calendar.exclude_weekday((weekend_start_ + 1) % 7);
                    weekday_line = days.line;
                    continue;
                }
                if (const std::optional<int> weekday = weekday_named(word); weekday && !days.included) {
                    model_.calendar.exclude_weekday(*weekday);
                    weekday_line = days.line;
                    continue;
                }
                DateReading date = model_.date_format.read(word);
                if (!date.ok()) {
                    const DateReading iso = read_iso_date(word);
                    if (iso.ok() || date.outcome == DateReading::Outcome::Mismatch) date = iso;
                }
                if (date.ok()) {
                    if (days.included) model_.calendar.include_day(day_of(date.time));
                    else model_.calendar.exclude_day(day_of(date.time));
                    continue;
                }
                std::string what = quoted(word) + " in " + (days.included ? "includes" : "excludes") +
                                   " is ";
                if (date.outcome == DateReading::Outcome::NotOnCalendar) {
                    what += "not a date: " + date.problem;
                } else {
                    what += days.included ? "not a date" : "neither a date, a day of the week nor 'weekends'";
                    const std::string near = cworks::closest_match(lower, kKnown);
                    if (!days.included && !near.empty()) what += " — did you mean " + quoted(near) + "?";
                }
                warn(days.line, what + " (ignored)");
            }
        }
        if (weekday_line != 0 && !model_.date_format.names_year())
            warn(weekday_line, "the dateFormat has no year, so the days of the week are those of "
                               "the year 2000");
        model_.calendar.finish();
    }

    // -- tasks --

    void read_task(const RawTask& raw) {
        const std::size_t index = model_.tasks.size();
        const std::size_t line = raw.statement->number;
        GanttTask task;
        task.name = raw.name;
        task.line = line;
        task.section = raw.section;
        std::vector<std::string> items = items_of(raw.data);

        const auto take_tag = [&](const std::string& item) {
            if (item == "active") task.active = true;
            else if (item == "done") task.done = true;
            else if (item == "crit") task.crit = true;
            else if (item == "milestone") task.milestone = true;
            else if (item == "vert") task.vert = true;
            else return false;
            return true;
        };
        std::size_t first = 0;
        while (first < items.size() && take_tag(items[first])) ++first;
        items.erase(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(first));
        // A tag behind the id: Mermaid's grammar has no place for it, but it
        // can mean only one thing.
        while (items.size() > 3) {
            const auto misplaced = std::find_if(items.begin(), items.end() - 1, take_tag);
            if (misplaced == items.end() - 1) break;
            warn(line, quoted(*misplaced) + " belongs in front of the task's id and dates");
            items.erase(misplaced);
        }
        // `Release : milestone, after build` says where it is, not how long.
        if (items.empty() || after_word(items.back(), "after")) items.emplace_back();
        model_.tasks.push_back(std::move(task));
        GanttTask& stored = model_.tasks.back();
        if (items.size() > 3)
            refuse_task(index, "has more items than an id, a start and an end");

        StartRule start;
        EndRule end = read_end(index, items.back());
        if (items.size() == 3) {
            stored.id = items[0];
            start = read_start(index, items[1]);
        } else if (items.size() == 2) {
            const std::string& item = items[0];
            if (looks_like_id(item) && !after_word(item, "after") &&
                !model_.date_format.read(item).ok()) {
                stored.id = item;
                if (index > 0)
                    warn(line, "task " + task_name(index) + " has an id but no start; it begins at "
                               "the end of the task before it");
            } else {
                start = read_start(index, item);
            }
        }
        if (start.kind == StartRule::Kind::Previous) {
            // One date alone is an end. For a mark that has no length the
            // author most likely meant where it stands.
            const bool mark = (stored.milestone || stored.vert) && end.kind == EndRule::Kind::At;
            const std::string hint = mark ? "; a single date is an end, so write the start and a "
                                            "length: '" + items.back() + ", 0d'"
                                          : "";
            if (index == 0)
                refuse_task(index, "needs a start date, because no task comes before it" + hint);
            if (mark)
                warn(line, "task " + task_name(index) + " has no start and begins at the end of the "
                           "task before it" + hint);
        }
        if (!stored.id.empty()) {
            const auto [known, added] = by_id_.try_emplace(stored.id, index);
            if (!added) {
                warn(line, "the id " + quoted(stored.id) + " is already used in line " +
                               std::to_string(model_.tasks[known->second].line) +
                               "; it now means this task");
                known->second = index;
            }
        }
        starts_.push_back(std::move(start));
        ends_.push_back(std::move(end));
    }

    /// A date in the chart's format or, failing that, in ISO 8601.
    DateReading read_date(std::size_t index, const std::string& text) const {
        DateReading date = model_.date_format.read(text);
        if (date.outcome != DateReading::Outcome::Mismatch) return date;
        const DateReading iso = read_iso_date(text);
        if (iso.outcome == DateReading::Outcome::Mismatch) return date;
        if (iso.ok())
            warn(model_.tasks[index].line, quoted(text) + " is not written in the dateFormat " +
                                               quoted(date_format_) + "; it was read as " +
                                               readable_time(iso.time));
        return iso;
    }

    std::vector<std::string> read_ids(std::size_t index, const std::string& text,
                                      std::string_view word) const {
        std::vector<std::string> ids = words_of(text, false);
        if (ids.empty()) refuse_task(index, "names no task behind " + quoted(word));
        return ids;
    }

    StartRule read_start(std::size_t index, const std::string& item) const {
        StartRule rule;
        if (item.empty()) return rule;
        if (const std::optional<std::string> ids = after_word(item, "after")) {
            rule.kind = StartRule::Kind::After;
            rule.ids = read_ids(index, *ids, "after");
            return rule;
        }
        const DateReading date = read_date(index, item);
        if (date.outcome == DateReading::Outcome::NotOnCalendar)
            refuse_task(index, "has the start " + quoted(item) + ", which is not a date: " + date.problem);
        if (!date.ok())
            refuse_task(index, "has the start " + quoted(item) + ", which is neither 'after <id>' nor a "
                               "date in the format " + quoted(date_format_) + ": " + date.problem);
        rule.kind = StartRule::Kind::At;
        rule.at = date.time;
        return rule;
    }

    EndRule read_end(std::size_t index, const std::string& item) const {
        EndRule rule;
        const std::size_t line = model_.tasks[index].line;
        if (item.empty()) {
            // A milestone is one instant; for anything else a length is missing.
            if (!model_.tasks[index].milestone && !model_.tasks[index].vert)
                warn(line, "task " + task_name(index) + " has no end or duration and is drawn without length");
            return rule;
        }
        if (const std::optional<std::string> ids = after_word(item, "until")) {
            rule.kind = EndRule::Kind::Until;
            rule.ids = read_ids(index, *ids, "until");
            return rule;
        }
        // A date first: with `dateFormat YYYY` the end `1930` is a year.
        const DateReading strict = model_.date_format.read(item);
        if (!strict.ok()) {
            if (const std::optional<Duration> duration = read_duration(item)) {
                rule.kind = EndRule::Kind::For;
                rule.duration = *duration;
                return rule;
            }
        }
        const DateReading date = read_date(index, item);
        if (date.ok()) {
            rule.kind = EndRule::Kind::At;
            rule.at = date.time;
            if (inclusive_end_dates_) rule.at += kDayMs;
            return rule;
        }
        if (date.outcome == DateReading::Outcome::NotOnCalendar)
            refuse_task(index, "has the end " + quoted(item) + ", which is not a date: " + date.problem);
        if (looks_like_duration(item)) {
            warn(line, quoted(item) + " is not a duration; the units are ms, s, m, h, d, w, M and y. "
                       "Task " + task_name(index) + " is drawn without length");
            return rule;
        }
        refuse_task(index, "has the end " + quoted(item) + ", which is neither a duration such as '3d', "
                           "'until <id>' nor a date in the format " + quoted(date_format_) + ": " +
                           date.problem);
    }

    // -- schedule --

    /// Work out every start and end. Each is a node of a graph: a start waits
    /// for the ends it follows, an end for its own start and for the starts it
    /// runs until. They are computed in an order in which nothing waits, so a
    /// task may name one that comes later in the source.
    void schedule() {
        const std::size_t count = model_.tasks.size();
        const auto start_node = [](std::size_t task) { return 2 * task; };
        const auto end_node = [](std::size_t task) { return 2 * task + 1; };
        std::vector<std::vector<std::size_t>> waits_for(2 * count);
        const auto find = [&](std::size_t task, const std::string& id, std::string_view word) {
            const auto known = by_id_.find(id);
            if (known == by_id_.end()) refuse_unknown(task, id, word);
            return known->second;
        };
        for (std::size_t i = 0; i < count; ++i) {
            if (starts_[i].kind == StartRule::Kind::Previous)
                waits_for[start_node(i)].push_back(end_node(i - 1));
            for (const std::string& id : starts_[i].ids)
                waits_for[start_node(i)].push_back(end_node(find(i, id, "after")));
            waits_for[end_node(i)].push_back(start_node(i));
            for (const std::string& id : ends_[i].ids)
                waits_for[end_node(i)].push_back(start_node(find(i, id, "until")));
        }
        std::vector<std::vector<std::size_t>> wakes(2 * count);
        std::vector<std::size_t> open(2 * count);
        std::vector<std::size_t> ready;
        for (std::size_t node = 0; node < 2 * count; ++node) {
            open[node] = waits_for[node].size();
            for (const std::size_t other : waits_for[node]) wakes[other].push_back(node);
            if (open[node] == 0) ready.push_back(node);
        }
        for (std::size_t next = 0; next < ready.size(); ++next) {
            const std::size_t node = ready[next];
            if (node % 2 == 0) compute_start(node / 2, waits_for[node]);
            else compute_end(node / 2, waits_for[node]);
            for (const std::size_t waiting : wakes[node])
                if (--open[waiting] == 0) ready.push_back(waiting);
        }
        if (ready.size() < 2 * count) refuse_cycle(waits_for, open);
    }

    [[noreturn]] void refuse_unknown(std::size_t task, const std::string& id,
                                     std::string_view word) const {
        std::vector<std::string> ids;
        for (const GanttTask& known : model_.tasks)
            if (!known.id.empty()) ids.push_back(known.id);
        std::string what = "waits for " + quoted(id) + " (" + std::string(word) +
                           "), but no task has that id";
        if (word == "until") what = "runs until " + quoted(id) + ", but no task has that id";
        const std::string near = cworks::closest_match(id, ids);
        if (!near.empty()) what += " — did you mean " + quoted(near) + "?";
        refuse_task(task, what);
    }

    /// Some nodes still wait: at least one ring of them waits for itself.
    [[noreturn]] void refuse_cycle(const std::vector<std::vector<std::size_t>>& waits_for,
                                   const std::vector<std::size_t>& open) const {
        std::size_t node = 0;
        while (open[node] == 0) ++node;
        // Following what each node still waits for ends in a ring.
        std::vector<bool> seen(open.size());
        const auto next = [&](std::size_t from) {
            for (const std::size_t other : waits_for[from])
                if (open[other] != 0) return other;
            return from;
        };
        while (!seen[node]) {
            seen[node] = true;
            node = next(node);
        }
        std::vector<std::size_t> ring;
        const std::size_t begin = node;
        do {
            if (ring.empty() || ring.back() != node / 2) ring.push_back(node / 2);
            node = next(node);
        } while (node != begin);
        if (ring.size() > 1 && ring.front() == ring.back()) ring.pop_back();
        std::rotate(ring.begin(), std::min_element(ring.begin(), ring.end()), ring.end());
        if (ring.size() == 1) refuse_task(ring.front(), "waits for itself");
        std::string chain;
        constexpr std::size_t kShown = 5;
        for (std::size_t i = 0; i < ring.size() && i < kShown; ++i)
            chain += task_name(ring[i]) + " (line " + std::to_string(model_.tasks[ring[i]].line) + "), ";
        if (ring.size() > kShown) chain += std::to_string(ring.size() - kShown) + " more, ";
        refuse_task(ring.front(), "waits for itself through other tasks: each of these waits for the "
                                  "next, and the last for the first: " +
                                      chain.substr(0, chain.size() - 2));
    }

    void compute_start(std::size_t index, const std::vector<std::size_t>& waits_for) {
        GanttTask& task = model_.tasks[index];
        if (starts_[index].kind == StartRule::Kind::At) {
            task.start = starts_[index].at;
            return;
        }
        task.start = kFirstInstant;
        for (const std::size_t node : waits_for)
            task.start = std::max(task.start, model_.tasks[node / 2].end);
    }

    void compute_end(std::size_t index, const std::vector<std::size_t>& waits_for) {
        GanttTask& task = model_.tasks[index];
        const EndRule& rule = ends_[index];
        task.end = task.start;
        switch (rule.kind) {
        case EndRule::Kind::None: break;
        case EndRule::Kind::At: task.end = rule.at; break;
        case EndRule::Kind::Until: {
            task.end = kLastInstant;
            // The first entry is the task's own start.
            for (std::size_t i = 1; i < waits_for.size(); ++i)
                task.end = std::min(task.end, model_.tasks[waits_for[i] / 2].start);
            break;
        }
        case EndRule::Kind::For: {
            const std::optional<Millis> end = add_duration(task.start, rule.duration);
            if (!end || *end > kLastInstant) refuse_task(index, "ends after the year 9999");
            task.end = *end;
            break;
        }
        }
        if (task.end > kLastInstant) refuse_task(index, "ends after the year 9999");
        if (task.end < task.start)
            refuse_task(index, "ends (" + readable_time(task.end) + ") before it starts (" +
                                   readable_time(task.start) + ")");
        task.drawn_end = task.end;
        // A length counts working days; an end that was given is where it is.
        if (rule.kind == EndRule::Kind::For && model_.calendar.any()) extend(index);
    }

    /// Move a task's end past the excluded days it runs over.
    ///
    /// Mermaid looks at the days after the one the task starts on: each one it
    /// reaches that is excluded moves the end by a day, which may reach the
    /// next. In other words, a length of n whole days ends on the nth open day
    /// after the first, at the time of day it would have ended.
    void extend(std::size_t index) {
        GanttTask& task = model_.tasks[index];
        const Millis written_end = task.end;
        const std::int64_t whole_days = (written_end - task.start) / kDayMs;
        if (whole_days == 0) return;
        const std::int64_t first = day_of(task.start);
        const std::optional<std::int64_t> last =
            model_.calendar.nth_open_day_after(first, whole_days, kLastDay);
        if (!last) refuse_task(index, "never ends, because too few days are not excluded");
        task.end = written_end + (*last - (first + whole_days)) * kDayMs;
        if (!in_calendar(task.end)) refuse_task(index, "ends after the year 9999");
        // Excluded days at the very end belong to the pause, not to the bar.
        const std::int64_t final_day = day_of(task.end - 1);
        const std::int64_t worked = model_.calendar.last_open_day(final_day, first - 1);
        task.drawn_end = worked == final_day ? task.end
                                             : std::max(written_end, (worked + 1) * kDayMs);
    }

    /// A link names a task by its id, or by its name when it has none.
    void attach_links() {
        std::unordered_map<std::string, std::size_t> named = by_id_;
        for (std::size_t i = 0; i < model_.tasks.size(); ++i)
            if (model_.tasks[i].id.empty()) named.try_emplace(model_.tasks[i].name, i);
        std::vector<bool> linked(model_.tasks.size());
        for (RawLink& raw : raw_links_) {
            const auto it = named.find(raw.id);
            if (it == named.end()) {
                warn(raw.line, "no task has the id " + quoted(raw.id) + "; the link was ignored");
            } else if (linked[it->second]) {
                warn(raw.line, "task " + quoted(raw.id) + " already has a link (kept the first)");
            } else {
                linked[it->second] = true;
                model_.links.push_back({it->second, std::move(raw.link)});
            }
        }
    }

    const Document& document_;
    const RenderOptions& options_;
    GanttModel model_;
    std::string date_format_ = "YYYY-MM-DD";
    std::size_t date_format_line_ = 0;
    bool inclusive_end_dates_ = false;
    int weekend_start_ = 6;
    std::vector<RawDays> raw_days_;
    std::vector<RawTask> raw_tasks_;
    std::vector<RawLink> raw_links_;
    std::vector<StartRule> starts_;
    std::vector<EndRule> ends_;
    std::unordered_map<std::string, std::size_t> by_id_;
};

} // namespace

GanttModel read_gantt(const Document& document, const RenderOptions& options) {
    return Reader(document, options).read();
}

} // namespace cdiagram::detail
