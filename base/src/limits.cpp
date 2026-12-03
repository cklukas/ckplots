// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cworks/limits.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

#include "cworks/app_error.hpp"
#include "cworks/error.hpp"
#include "cworks/format.hpp"
#include "cworks/text.hpp"

namespace cworks {

namespace {

std::uint64_t need_uint(const YamlNode& node, const std::string& what) {
    bool ok = false;
    const double v = node.as_double(&ok);
    if (!ok || v < 0 || v != static_cast<double>(static_cast<std::uint64_t>(v))) {
        throw Error(validation_failed("limits: " + what +
                                      " must be a non-negative integer, got '" +
                                      node.scalar + "'"));
    }
    return static_cast<std::uint64_t>(v);
}

/// "rows, columns, cell_text_bytes, query_steps" — the known limits,
/// listed from the schema so the message cannot go stale.
std::string known_limits() {
    std::string list;
    for (const Limits::Field& field : Limits::fields()) {
        if (!list.empty()) list += ", ";
        list += field.name;
    }
    return list;
}

} // namespace

const std::vector<Limits::Field>& Limits::fields() {
    // Declaring a limit means adding a member to Limits and a row here.
    // Everything else — parsing, writing, validation, the configuration
    // editor's dialog — is generated from this table.
    static const std::vector<Field> table = {
        {"rows", "Rows", "rows",
         "Rows in one table, sheet, or query result.", &Limits::rows},
        {"columns", "Columns", "columns",
         "Columns in one table, sheet, or query result.", &Limits::columns},
        {"cell_text_bytes", "Cell text", "bytes",
         "UTF-8 bytes of text in a single cell.", &Limits::cell_text_bytes},
        {"query_steps", "Query steps", "steps",
         "Steps in one query or transformation pipeline.",
         &Limits::query_steps},
    };
    return table;
}

const Limits::Field* Limits::find_field(const std::string& name) {
    for (const Field& field : fields())
        if (name == field.name) return &field;
    return nullptr;
}

void Limits::validate_bound(const Bound& bound, const std::string& name) {
    if (bound.soft > bound.hard)
        throw Error(validation_failed(
            "limits: " + name + ".soft (" + std::to_string(bound.soft) +
            ") must not exceed " + name + ".hard (" + std::to_string(bound.hard) +
            ")"));
}

void Limits::validate() const {
    for (const Field& field : fields()) validate_bound(this->bound(field), field.name);
}

std::uint64_t Limits::parse_value(const std::string& text, const std::string& what) {
    // Literally the reader's own parser, over a scalar node built from the
    // typed text: a value a dialog accepts is a value the file accepts.
    return need_uint(YamlNode::make_scalar(text), what);
}

void Limits::bound_from_yaml(Bound& bound, const YamlNode& node, const std::string& name) {
    if (!node.is_map()) {
        throw Error(validation_failed(
            "limits: '" + name + "' must be a mapping with soft/hard, e.g. " +
            name + ": {soft: 1000000, hard: 10000000}"));
    }
    for (const auto& [key, value] : node.map) {
        if (key == "soft") bound.soft = need_uint(value, name + ".soft");
        else if (key == "hard") bound.hard = need_uint(value, name + ".hard");
        else
            throw Error(validation_failed("limits: unknown key '" + key + "' in '" +
                                          name + "' (soft, hard)"));
    }
    validate_bound(bound, name);
}

Limits Limits::from_yaml(const YamlNode& node) {
    Limits limits;
    if (node.is_null()) return limits;
    if (!node.is_map())
        throw Error(validation_failed("limits: expected a mapping of bounds"));
    for (const auto& [key, value] : node.map) {
        const Field* field = find_field(key);
        if (field == nullptr) {
            std::string message =
                "limits: unknown limit '" + key + "' (" + known_limits() + ")";
            std::vector<std::string> names;
            for (const Field& known : fields()) names.emplace_back(known.name);
            const std::string suggestion = closest_match(key, names);
            if (!suggestion.empty())
                message += " — did you mean '" + suggestion + "'?";
            throw Error(validation_failed(message));
        }
        bound_from_yaml(limits.bound(*field), value, field->name);
    }
    return limits;
}

YamlNode Limits::to_yaml() const {
    YamlNode node;
    for (const Field& field : fields()) {
        YamlNode& entry = node.insert(field.name);
        entry.insert("soft") =
            YamlNode::make_scalar(std::to_string(bound(field).soft));
        entry.insert("hard") =
            YamlNode::make_scalar(std::to_string(bound(field).hard));
    }
    return node;
}

std::string LimitRemedy::entry() const {
    return "limits: {" + key + ": {" + tier_name() + ": " + std::to_string(required) + "}}";
}

LimitRemedy Limits::remedy_for(std::uint64_t value, const Bound& bound, LimitRemedy::Tier tier,
                               const DocumentLimit& limit) {
    LimitRemedy remedy;
    remedy.key = limit.key;
    remedy.tier = tier;
    remedy.requirement = limit.requirement;
    remedy.current = tier == LimitRemedy::Tier::Hard ? bound.hard : bound.soft;
    remedy.required = limit.requirement == LimitRemedy::Requirement::Unknown ? 0 : value;
    remedy.maximum = limit.maximum;
    if (bound.ceiling) {
        remedy.ceiling = bound.ceiling->value;
        remedy.memory_budget = bound.ceiling->memory_budget;
        remedy.unit_bytes = bound.ceiling->unit_bytes;
        remedy.memory_unit = std::string(bound.ceiling->memory_unit);
        if (bound.ceiling->memory_budget && bound.ceiling->beside_bytes > 0) {
            remedy.beside_bytes = bound.ceiling->beside_bytes;
            remedy.beside_part = std::string(bound.ceiling->beside_part);
        }
        // A soft tier is at or below the hard one, and that at or below the
        // ceiling: only a hard refusal can be the host's.
        if (tier == LimitRemedy::Tier::Hard && bound.past_ceiling(value)) remedy.scope = LimitRemedy::Scope::Host;
    }
    remedy.seconds = limit.seconds;
    remedy.bytes = limit.bytes;
    remedy.singular = limit.singular;
    remedy.plural = limit.plural;
    return remedy;
}

namespace {

/// "16,777,216 samples", with the remedy's own label, or the bare count.
std::string counted(std::uint64_t value, const LimitRemedy& remedy) {
    const std::string& label = remedy.label(value);
    return label.empty() ? grouped_count(value) : grouped_count(value) + " " + label;
}

/// "this host allows at most 2,048 bits of precision", with the budget a
/// ceiling from the host's memory budget comes from.
std::string host_allows(const LimitRemedy& remedy) {
    // When the rest of the render leaves no room for a single unit of the
    // named quantity, "at most 0" would say nothing a reader can act on: the
    // sentence says what the rest needs, and what most of it is for.
    if (*remedy.ceiling == 0 && remedy.memory_budget && remedy.unit_bytes && remedy.beside_bytes) {
        const std::uint64_t budget = *remedy.memory_budget, rest = *remedy.beside_bytes;
        const std::string before = " this render needs before its " + (remedy.plural.empty() ? std::string("units") : remedy.plural);
        const std::string most = remedy.beside_part.empty() ? std::string() : ", " + remedy.beside_part;
        if (rest > budget)
            return "this host's memory budget of " + grouped_count(budget) + " bytes does not cover the " +
                   grouped_count(rest) + " bytes" + before + most;
        return "this host's memory budget of " + grouped_count(budget) + " bytes leaves " +
               grouped_count(budget - rest) + " bytes beside the " + grouped_count(rest) + " bytes" + before + most +
               ", less than one " + (remedy.memory_unit.empty() ? std::string("unit") : remedy.memory_unit) +
               " at " + grouped_count(*remedy.unit_bytes) + " bytes";
    }
    std::string out = "this host allows at most " + counted(*remedy.ceiling, remedy);
    if (remedy.memory_budget && remedy.unit_bytes)
        out += ": its memory budget of " + grouped_count(*remedy.memory_budget) + " bytes at " +
               grouped_count(*remedy.unit_bytes) + (*remedy.unit_bytes == 1 ? " byte" : " bytes") + " a " +
               (remedy.memory_unit.empty() ? std::string("unit") : remedy.memory_unit) +
               (remedy.beside_bytes ? ", beside " + grouped_count(*remedy.beside_bytes) + " bytes for the rest of the render"
                                    : std::string());
    return out;
}

} // namespace

std::string Limits::passed_bound(std::uint64_t value, const Bound& bound, std::string_view noun) {
    const std::string named = noun.empty() ? std::string() : " " + std::string(noun);
    if (bound.past_ceiling(value)) return "the " + grouped_count(bound.ceiling->value) + named + " this host allows";
    return "the hard limit of " + grouped_count(bound.hard) + named;
}

std::string Limits::remedy_clause(const LimitRemedy& remedy) {
    if (remedy.scope == LimitRemedy::Scope::Host && remedy.ceiling)
        return host_allows(remedy) + "; no document setting raises it";
    const std::string written = "{" + remedy.key + ": {" + remedy.tier_name() + ": ";
    if (remedy.requirement == LimitRemedy::Requirement::Unknown)
        return "set limits: " + written + "n}} in the document if this is intended";
    const std::string required = std::to_string(remedy.required);
    if (!remedy.offered())
        return "the document would need " +
               std::string(remedy.requirement == LimitRemedy::Requirement::AtLeast ? "at least " : "") +
               grouped_count(remedy.required) + ", past this engine's maximum of " + grouped_count(*remedy.maximum);
    if (remedy.requirement == LimitRemedy::Requirement::AtLeast)
        return "it needs at least " + grouped_count(remedy.required) + ": set limits: " + written + required +
               "}} or more in the document if this is intended";
    return "set limits: " + written + required + "}} in the document if this is intended";
}

void Limits::check_document(std::uint64_t value, const Bound& bound, const DocumentLimit& limit,
                            const std::string& subject, const std::string& context, Diagnostics& out) {
    if (value > bound.hard) {
        const LimitRemedy remedy = remedy_for(value, bound, LimitRemedy::Tier::Hard, limit);
        // Past the host's ceiling the document's own hard tier is beside the
        // point: the sentence names what the host allows, and nothing to set.
        // "1 module", not "1 modules": the subject is the plural label.
        const std::string noun =
            value == 1 && subject == limit.plural && !limit.singular.empty() ? limit.singular : subject;
        const std::string clause = remedy.scope == LimitRemedy::Scope::Host
                                       ? remedy_clause(remedy)
                                       : "hard limit " + grouped_count(bound.hard) + "; " + remedy_clause(remedy);
        AppError error = validation_failed("limit exceeded: " + grouped_count(value) + " " + noun + " in " +
                                           context + " (" + clause + ")");
        error.limit_remedy = remedy;
        throw Error(std::move(error));
    }
    if (value > bound.soft) {
        const LimitRemedy remedy = remedy_for(value, bound, LimitRemedy::Tier::Soft, limit);
        Diagnostic warning{Diagnostic::Severity::Warning,
                           ErrorCode::ValidationFailed,
                           grouped_count(value) + " " + subject + " in " + context + " exceed the soft limit of " +
                               grouped_count(bound.soft) + " (" + remedy_clause(remedy) + ")",
                           remedy};
        warning.id = "limit." + remedy.key + ".soft";
        out.push_back(std::move(warning));
    }
}

void Limits::check(std::uint64_t value, const Bound& bound, const std::string& subject,
                   const std::string& context, Diagnostics& out) {
    if (value > bound.hard) {
        // The hard tier of the two-tier limits IS validation by design: the
        // input is refused against a configured bound, and the fix is the
        // input or the config — not a retry, not a bug report. cplot's limit
        // passthroughs (figure/raster) carry this code out unchanged.
        throw Error(validation_failed(
            "limit exceeded: " + std::to_string(value) + " " + subject + " in " +
            context + " (hard limit " + std::to_string(bound.hard) +
            "; raise it in the central config under limits: if this is intended)"));
    }
    if (value > bound.soft) {
        out.push_back({Diagnostic::Severity::Warning,
                       ErrorCode::ValidationFailed,
                       std::to_string(value) + " " + subject + " in " + context +
                           " exceed the soft limit of " + std::to_string(bound.soft)});
    }
}

Diagnostic refusal_diagnostic(const std::exception& error) {
    Diagnostic out{Diagnostic::Severity::Error, error.what()};
    if (const auto* refusal = dynamic_cast<const Error*>(&error); refusal != nullptr && refusal->structured() != nullptr) {
        out.code = refusal->structured()->code;
        out.remedy = refusal->structured()->limit_remedy;
    }
    return out;
}

} // namespace cworks
