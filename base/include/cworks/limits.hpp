// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The library's two-tier limits: soft limits produce
// warnings, hard limits produce errors; both configurable from the
// host's configuration; defaults are generous by
// design —
// millions of rows are routine, columns have no artificial cap below
// the hard runaway protection.
#pragma once

#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app_error.hpp"
#include "limit_remedy.hpp"
#include "yaml.hpp"

namespace cworks {

/// A diagnostic emitted by an engine: soft-limit warnings, data
/// quality notes, per-step statistics. Errors are exceptions, not
/// diagnostics; Severity::Error appears only in collected reports
/// (e.g. `check` runs that continue after failures).
struct Diagnostic {
    enum class Severity { Note, Warning, Error };
    Severity severity = Severity::Warning;
    std::string message;
    /// A soft-limit warning about a document's own limit: what the document
    /// can do about it (cworks/limit_remedy.hpp).
    std::optional<LimitRemedy> remedy;
    /// A stable identity for a diagnostic a frontend may meet more than once
    /// — before a render and again with its figure — so it shows it once:
    /// "limit.<key>.<soft|hard>" for a limit's warning, a component's own
    /// dotted name for another warning it names (e.g. "ifs.view.misses-figure");
    /// empty for any other.
    std::string id;
    /// Structured error code for collected diagnostics, so frontends and
    /// check-style workflows can switch on `ErrorCode` instead of parsing text.
    /// Defaults to `ErrorCode::Unknown` for informational notes.
    ErrorCode code = ErrorCode::Unknown;

    Diagnostic() = default;
    // Separate constructors rather than a defaulted optional argument: the
    // empty temporary a default argument makes is what GCC 14's
    // -Wmaybe-uninitialized misreads in every caller.
    Diagnostic(Severity severity_, std::string message_) : severity(severity_), message(std::move(message_)) {}
    Diagnostic(Severity severity_, std::string message_, LimitRemedy remedy_)
        : severity(severity_), message(std::move(message_)), remedy(std::move(remedy_)) {}
    Diagnostic(Severity severity_, std::string message_, std::optional<LimitRemedy> remedy_)
        : severity(severity_), message(std::move(message_)), remedy(std::move(remedy_)) {}
    Diagnostic(Severity severity_, ErrorCode code_, std::string message_)
        : severity(severity_), message(std::move(message_)), code(code_) {}
    Diagnostic(Severity severity_, ErrorCode code_, std::string message_, LimitRemedy remedy_)
        : severity(severity_), message(std::move(message_)), remedy(std::move(remedy_)), code(code_) {}
};

using Diagnostics = std::vector<Diagnostic>;

struct Limits {
    struct Bound {
        /// A host's ceiling on the bound (cworks/resource_ceilings.hpp):
        /// above it neither a document's `limits:` nor a remedy goes.
        struct Ceiling {
            std::uint64_t value = 0;
            /// When the ceiling comes from the host's memory budget: the
            /// budget in bytes and the bytes one counted unit costs in the
            /// engine's estimate (value = budget / unit_bytes).
            std::optional<std::uint64_t> memory_budget;
            std::optional<std::uint64_t> unit_bytes;
            /// What one unit of the estimate is, singular ("sample",
            /// "pixel"): a pixel of an escape-time picture stands for its
            /// supersample's samples. A literal with static storage.
            std::string_view memory_unit;
            /// What the render holds beside the counted units, within the
            /// same budget: its fixed working memory and the other
            /// quantities held at the same time (value = (budget -
            /// beside_bytes) / unit_bytes).
            std::uint64_t beside_bytes = 0;
            /// What those bytes are for, as a refusal says it ("most of
            /// them for 2,187 pieces", "all of them fixed working memory");
            /// empty when it is not known. Borrowed: it outlives every check
            /// of the bound.
            std::string_view beside_part{};

            friend bool operator==(const Ceiling&, const Ceiling&) = default;
        };

        constexpr Bound() noexcept = default;
        constexpr Bound(std::uint64_t soft_, std::uint64_t hard_) noexcept : soft(soft_), hard(hard_) {}

        std::uint64_t soft = 0; ///< exceeding → warning diagnostic
        std::uint64_t hard = 0; ///< exceeding → cworks::Error
        /// The host's ceiling, when it sets one. A component stores it before
        /// a document is read and clamps once the document's own `limits:`
        /// are in (clamp_to_ceiling), so a document's partial override is
        /// validated against the tiers it states, and every check after that
        /// sees tiers at or below the ceiling.
        std::optional<Ceiling> ceiling;

        /// Make `lower` the ceiling if there is none or it is below the one
        /// there is, then clamp (clamp_to_ceiling).
        constexpr void lower_ceiling(const Ceiling& lower) noexcept {
            if (!ceiling || lower.value < ceiling->value) ceiling = lower;
            clamp_to_ceiling();
        }

        /// Lower both tiers to the ceiling, if there is one.
        constexpr void clamp_to_ceiling() noexcept {
            if (!ceiling) return;
            if (hard > ceiling->value) hard = ceiling->value;
            if (soft > hard) soft = hard;
        }

        /// Whether a count that passed the hard tier is past the host's
        /// ceiling — `value` itself, or, for a count known only to exceed
        /// the hard tier (value 0, or a lower bound), the hard tier the
        /// ceiling set.
        constexpr bool past_ceiling(std::uint64_t value) const noexcept {
            if (!ceiling) return false;
            const std::uint64_t at_least = value > hard ? value : (hard == UINT64_MAX ? hard : hard + 1);
            return at_least > ceiling->value;
        }

        friend bool operator==(const Bound&, const Bound&) = default;
    };

    Bound rows{10'000'000ULL, 100'000'000ULL};
    Bound columns{100'000ULL, 1'000'000ULL};
    Bound cell_text_bytes{1ULL << 20, 16ULL << 20};
    Bound query_steps{200ULL, 10'000ULL};

    friend bool operator==(const Limits&, const Limits&) = default;

    static Limits defaults() { return {}; }

    /// One limit of the central `limits:` section, described well enough
    /// to drive a reader, a writer, a validator and a configuration
    /// editor without any of them keeping a list of its own.
    struct Field {
        const char* name;        ///< the YAML key, e.g. "cell_text_bytes"
        const char* title;       ///< human label, e.g. "Cell text"
        const char* unit;        ///< what the numbers count, e.g. "bytes"
        const char* description; ///< one line: what the limit governs
        /// Where this limit's two tiers live inside a Limits value.
        Bound Limits::*member;
    };

    /// Every limit the library declares, in the order a config file writes
    /// them — the single source of truth. from_yaml, to_yaml, validate
    /// and any configuration editor iterate this table, so declaring a
    /// new limit is one member above plus one row here, and there is no
    /// second list anywhere that could drift out of step with it.
    static const std::vector<Field>& fields();

    /// The field called `name`, or nullptr — the reverse of Field::name.
    static const Field* find_field(const std::string& name);

    /// The two tiers `field` names in this value.
    Bound& bound(const Field& field) { return this->*field.member; }
    const Bound& bound(const Field& field) const { return this->*field.member; }

    /// Read overrides from a `limits:` mapping:
    ///   limits:
    ///     rows: {soft: 1000000, hard: 10000000}
    ///     columns: {hard: 500000}          # partial override is fine
    /// Unknown keys are errors (library convention). A Null node returns
    /// the defaults unchanged.
    static Limits from_yaml(const YamlNode& node);

    /// The canonical `limits:` mapping — every declared limit written
    /// out with both tiers, in schema order. The inverse of from_yaml,
    /// so a saved configuration is complete and self-documenting.
    YamlNode to_yaml() const;

    /// Refuses one bound whose soft tier exceeds its hard tier, naming it
    /// as `name`. This is the *same* rule, with the same wording, that
    /// bound_from_yaml applies while reading a file, so a limit typed
    /// into a configuration editor and a hand-edited file can never
    /// disagree about what is legal.
    static void validate_bound(const Bound& bound, const std::string& name);

    /// validate_bound over every limit the schema declares.
    void validate() const;

    /// Parses one tier the way a human types it, with the grammar and
    /// the refusal the YAML reader uses (non-negative integers only).
    /// `what` names the limit and tier in the message, e.g. "rows.soft".
    static std::uint64_t parse_value(const std::string& text,
                                     const std::string& what);

    /// Apply one `{soft: N, hard: N}` mapping onto `bound`. Shared by
    /// Limits::from_yaml and component-specific limit structs (e.g.
    /// cplot::RenderLimits) so every limits block in the library parses
    /// and fails identically: unknown keys are errors, values must be
    /// non-negative integers, soft must not exceed hard. `name` names
    /// the bound in error messages ("rows", "series_points").
    static void bound_from_yaml(Bound& bound, const YamlNode& node, const std::string& name);

    /// Enforce a bound: appends a Warning to `out` when `value` exceeds
    /// the soft bound, throws cworks::Error when it exceeds the hard
    /// bound. `subject` names what is being counted ("rows", "columns",
    /// "cell text bytes") and `context` names where ("CSV source
    /// 'data.csv'").
    static void check(std::uint64_t value, const Bound& bound, const std::string& subject,
                      const std::string& context, Diagnostics& out);
    /// One limit a document sets in its own `limits:` block, as a check
    /// knows it: the key, and what the counted value tells about the value
    /// that lets the document pass (cworks::LimitRemedy).
    struct DocumentLimit {
        std::string key;
        /// Exact: the counted value is the whole requirement. AtLeast: the
        /// count stopped at the limit and only bounds it from below.
        LimitRemedy::Requirement requirement = LimitRemedy::Requirement::Exact;
        /// The engine's absolute maximum for the key, if it has one.
        std::optional<std::uint64_t> maximum;
        /// The estimated cost of the work the counted value stands for.
        std::optional<double> seconds;
        std::optional<std::uint64_t> bytes;
        /// What the limit counts, singular and plural (LimitRemedy::label);
        /// a component's check fills them from its own table.
        std::string singular;
        std::string plural;

        DocumentLimit(std::string key_,
                      LimitRemedy::Requirement requirement_ = LimitRemedy::Requirement::Exact,
                      std::optional<std::uint64_t> maximum_ = std::nullopt,
                      std::optional<double> seconds_ = std::nullopt,
                      std::optional<std::uint64_t> bytes_ = std::nullopt)
            : key(std::move(key_)), requirement(requirement_), maximum(maximum_), seconds(seconds_),
              bytes(bytes_) {}
    };
    /// check() for a bound a document sets in its own `limits:` block: the
    /// refusal (and the soft warning) carries the typed remedy — the key,
    /// the tier, its current value and the value required — and its
    /// sentence names the entry that admits the document: "set limits:
    /// {precision_bits: {hard: 1366}} in the document if this is intended".
    static void check_document(std::uint64_t value, const Bound& bound, const DocumentLimit& limit,
                               const std::string& subject, const std::string& context, Diagnostics& out);
    /// The remedy for `value` passing `tier` of `bound`.
    static LimitRemedy remedy_for(std::uint64_t value, const Bound& bound, LimitRemedy::Tier tier,
                                  const DocumentLimit& limit);
    /// What the reader can do, as the refusal's closing clause: "set
    /// limits: {KEY: {hard: N}} in the document if this is intended", with
    /// the lower bound or the engine's maximum where those apply. For a
    /// refusal past the host's ceiling (LimitRemedy::Scope::Host) it names
    /// the ceiling instead: "this host allows at most 2,048 bits of
    /// precision; no document setting raises it", with the memory budget a
    /// ceiling derived from one comes from.
    static std::string remedy_clause(const LimitRemedy& remedy);
    /// The bound a count passed, for a sentence that says "past …": "the
    /// hard limit of 10,000,000 modules", or "the 1,000,000 modules this host
    /// allows" when the count is past the host's ceiling (`noun` may be
    /// empty).
    static std::string passed_bound(std::uint64_t value, const Bound& bound, std::string_view noun = {});
};

/// A refusal as an Error-severity diagnostic, for a report that goes on
/// after it (a `check` over many documents): its message, and its limit
/// remedy when it carries one.
Diagnostic refusal_diagnostic(const std::exception& error);

} // namespace cworks
