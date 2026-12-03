// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// What a document can do about one of its own limits: the typed remedy a
// limit refusal or soft-limit warning carries, so that any frontend can offer
// it — and apply it with apply_limit_remedy (cworks/limits.hpp) — without
// reading the sentence or composing document text. The same value describes
// a refusal past the host's ceiling (cworks/resource_ceilings.hpp), which no
// document setting raises: its scope says so, and it is never offered.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace cworks {

struct LimitRemedy {
    /// The tier that was passed: a soft limit warns, a hard limit refuses.
    enum class Tier : std::uint8_t { Soft, Hard };

    /// How much is known about the value that lets the document pass.
    enum class Requirement : std::uint8_t {
        /// `required` is the smallest value that lets the document pass this
        /// limit.
        Exact,
        /// `required` is a lower bound: the engine stopped at the limit, and
        /// the exact count would need the work the limit refused.
        AtLeast,
        /// Nothing is known; `required` is 0 and the remedy is not offered.
        Unknown,
    };

    /// Who can raise the bound that was passed.
    enum class Scope : std::uint8_t {
        /// The document's own `limits:` entry: the remedy raises it.
        Document,
        /// The host's ceiling for the key: nothing the document says raises
        /// it, so the remedy is never offered and a frontend shows no action.
        Host,
    };

    /// The document's limit key, e.g. "precision_bits".
    std::string key;
    Tier tier = Tier::Hard;
    Scope scope = Scope::Document;
    Requirement requirement = Requirement::Exact;
    /// The tier's value the document was checked against.
    std::uint64_t current = 0;
    /// The value the remedy writes (see Requirement).
    std::uint64_t required = 0;
    /// The engine's absolute maximum for this key, past which no document
    /// value is accepted; empty when the key has none.
    std::optional<std::uint64_t> maximum;
    /// The host's ceiling for this key, past which neither the document's
    /// `limits:` nor a remedy goes; empty when the host sets none.
    std::optional<std::uint64_t> ceiling;
    /// When the ceiling comes from the host's memory budget: the budget in
    /// bytes, and the bytes the engine's estimate gives one counted unit.
    std::optional<std::uint64_t> memory_budget;
    std::optional<std::uint64_t> unit_bytes;
    /// What one unit of that estimate is, singular ("sample", "pixel").
    std::string memory_unit;
    /// What the render holds beside those units within the same budget: its
    /// fixed working memory and the other quantities held at the same time.
    /// The wire form carries the whole estimate in `bytes` instead.
    std::optional<std::uint64_t> beside_bytes;
    /// What the `beside_bytes` are for, as a refusal says it ("most of them
    /// for 2,187 pieces", "1,312,200 of them for 2,187 pieces", "all of them
    /// fixed working memory"); empty when it is not known.
    std::string beside_part;
    /// The estimated cost of the work the raised limit admits, where the
    /// component can estimate it honestly; empty otherwise.
    std::optional<double> seconds;
    std::optional<std::uint64_t> bytes;
    /// What the limit counts, for a sentence a frontend composes around a
    /// grouped number ("Raise Limit to 1,366 bits of precision"): the
    /// singular for a count of one, the plural for any other.
    std::string singular;
    std::string plural;

    /// `singular` for a count of one, `plural` otherwise.
    const std::string& label(std::uint64_t count) const noexcept { return count == 1 ? singular : plural; }

    /// Whether applying the remedy is possible: a document's own limit, a
    /// known value, within the engine's absolute maximum and the host's
    /// ceiling.
    bool offered() const noexcept {
        return scope == Scope::Document && requirement != Requirement::Unknown && (!maximum || required <= *maximum) &&
               (!ceiling || required <= *ceiling);
    }

    /// The tier's YAML name: "soft" or "hard".
    const char* tier_name() const noexcept { return tier == Tier::Soft ? "soft" : "hard"; }

    /// The entry the remedy writes, in the document grammar:
    /// "limits: {precision_bits: {hard: 1366}}".
    std::string entry() const;

    friend bool operator==(const LimitRemedy&, const LimitRemedy&) = default;
};

} // namespace cworks
