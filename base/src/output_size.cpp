// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cworks/output_size.hpp"

#include <cmath>

#include "cworks/app_error.hpp"
#include "cworks/error.hpp"
#include "cworks/format.hpp"

namespace cworks {

namespace {

[[noreturn]] void refuse(std::string message) { throw Error(validation_failed(std::move(message))); }

/// A positive finite decimal, all of `text`.
std::optional<double> number(std::string_view text) {
    if (text.empty()) return std::nullopt;
    std::size_t used = 0;
    double value = 0;
    try {
        value = std::stod(std::string(text), &used);
    } catch (...) {
        return std::nullopt;
    }
    if (used != text.size() || !std::isfinite(value) || !(value > 0)) return std::nullopt;
    return value;
}

/// "W x H" around the one 'x'; either side may be empty.
std::pair<std::string_view, std::string_view> sides(std::string_view text, std::string_view expected) {
    const std::size_t x = text.find('x');
    if (x == std::string_view::npos) return {text, {}};
    if (text.find('x', x + 1) != std::string_view::npos)
        refuse("expected " + std::string(expected) + ", not '" + std::string(text) + "'");
    return {text.substr(0, x), text.substr(x + 1)};
}

std::uint32_t pixels_of(double inches_or_pixels) {
    return static_cast<std::uint32_t>(std::max(1.0, std::floor(inches_or_pixels + 0.5)));
}

} // namespace

std::string_view fit_name(FitMode fit) noexcept {
    switch (fit) {
    case FitMode::Contain: return "contain";
    case FitMode::Cover: return "cover";
    case FitMode::Stretch: return "stretch";
    case FitMode::Extend: return "extend";
    }
    return "contain";
}

std::optional<FitMode> fit_from_name(std::string_view name) noexcept {
    for (FitMode fit : {FitMode::Contain, FitMode::Cover, FitMode::Stretch, FitMode::Extend})
        if (fit_name(fit) == name) return fit;
    return std::nullopt;
}

std::string_view unit_name(LengthUnit unit) noexcept {
    switch (unit) {
    case LengthUnit::Mm: return "mm";
    case LengthUnit::Cm: return "cm";
    case LengthUnit::In: return "in";
    case LengthUnit::Pt: return "pt";
    }
    return "in";
}

double inches_per(LengthUnit unit) noexcept {
    switch (unit) {
    case LengthUnit::Mm: return 1.0 / 25.4;
    case LengthUnit::Cm: return 1.0 / 2.54;
    case LengthUnit::In: return 1.0;
    case LengthUnit::Pt: return 1.0 / 72.0;
    }
    return 1.0;
}

void OutputSize::validate() const {
    if (!width && !height) refuse("an output size states a width, a height or both");
    const auto check = [&](const std::optional<double>& side, const char* name) {
        if (!side) return;
        if (!std::isfinite(*side) || !(*side > 0))
            refuse(std::string("an output size's ") + name + " must be a positive number, not " + format_double(*side));
        if (kind == Kind::Pixels && *side != std::floor(*side))
            refuse(std::string("an output size's ") + name + " in pixels must be a whole number, not " +
                   format_double(*side));
    };
    check(width, "width");
    check(height, "height");
    if (pixels_per_inch && (!std::isfinite(*pixels_per_inch) || !(*pixels_per_inch > 0)))
        refuse("a resolution must be a positive number of pixels per inch, not " + format_double(*pixels_per_inch));
    if (kind == Kind::Physical && !pixels_per_inch)
        refuse("a physical output size needs a resolution (pixels per inch or per centimeter)");
    const double per = kind == Kind::Physical ? inches_per(unit) * *pixels_per_inch : 1.0;
    for (const auto& side : {width, height})
        if (side && std::floor(*side * per + 0.5) > kMaxOutputSide)
            refuse("an output size comes to " + format_double(std::floor(*side * per + 0.5)) +
                   " pixels along one side; at most " + std::to_string(kMaxOutputSide) + " are drawn");
}

ResolvedOutput resolve_output(const OutputSize& request, double aspect) {
    request.validate();
    if (!std::isfinite(aspect) || !(aspect > 0)) refuse("the figure has no proportions to fit an output size to");
    const double per = request.kind == OutputSize::Kind::Physical ? inches_per(request.unit) * *request.pixels_per_inch
                                                                  : 1.0;
    ResolvedOutput out;
    out.fit = request.fit;
    out.pixels_per_inch = request.pixels_per_inch;
    out.both_stated = request.width && request.height;
    if (request.width) out.width = pixels_of(*request.width * per);
    if (request.height) out.height = pixels_of(*request.height * per);
    if (!request.width) out.width = pixels_of(out.height * aspect);
    if (!request.height) out.height = pixels_of(out.width / aspect);
    if (request.kind == OutputSize::Kind::Physical) {
        ResolvedOutput::Page page;
        page.unit = request.unit;
        page.width = request.width ? *request.width : *request.height * aspect;
        page.height = request.height ? *request.height : *request.width / aspect;
        out.page = page;
    }
    if (out.width > kMaxOutputSide || out.height > kMaxOutputSide)
        refuse("the output size comes to " + std::to_string(out.width) + " x " + std::to_string(out.height) +
               " pixels at the figure's proportions; at most " + std::to_string(kMaxOutputSide) +
               " are drawn along one side");
    return out;
}

OutputSize parse_pixel_size(std::string_view text) {
    const std::string expected = "expected a pixel size such as 3000x2000, 3000x or x2000, not '" + std::string(text) + "'";
    if (text.find('x') == std::string_view::npos) refuse(expected);
    const auto [w, h] = sides(text, "a pixel size such as 3000x2000, 3000x or x2000");
    OutputSize out;
    out.kind = OutputSize::Kind::Pixels;
    if (!w.empty() && !(out.width = number(w))) refuse(expected);
    if (!h.empty() && !(out.height = number(h))) refuse(expected);
    if (!out.width && !out.height) refuse(expected);
    for (const auto& side : {out.width, out.height})
        if (side && *side != std::floor(*side)) refuse(expected);
    return out;
}

OutputSize parse_physical_size(std::string_view text) {
    const std::string expected =
        "expected a physical size such as 10x5cm, 10cm or x5cm (mm, cm, in or pt), not '" + std::string(text) + "'";
    OutputSize out;
    out.kind = OutputSize::Kind::Physical;
    bool found = false;
    for (LengthUnit unit : {LengthUnit::Mm, LengthUnit::Cm, LengthUnit::In, LengthUnit::Pt}) {
        const std::string_view name = unit_name(unit);
        if (text.size() > name.size() && text.substr(text.size() - name.size()) == name) {
            out.unit = unit;
            text.remove_suffix(name.size());
            found = true;
            break;
        }
    }
    if (!found) refuse(expected);
    const auto [w, h] = sides(text, "a physical size such as 10x5cm, 10cm or x5cm");
    if (!w.empty() && !(out.width = number(w))) refuse(expected);
    if (!h.empty() && !(out.height = number(h))) refuse(expected);
    if (!out.width && !out.height) refuse(expected);
    return out;
}

double parse_resolution(std::string_view text) {
    const std::string expected =
        "expected a resolution such as 150 or 150dpi (pixels per inch) or 60/cm (pixels per centimeter), not '" +
        std::string(text) + "'";
    double per_inch = 1.0;
    for (const auto& [suffix, factor] :
         {std::pair<std::string_view, double>{"dpi", 1.0}, {"/cm", 2.54}, {"dpcm", 2.54}, {"/in", 1.0}}) {
        if (text.size() > suffix.size() && text.substr(text.size() - suffix.size()) == suffix) {
            text.remove_suffix(suffix.size());
            per_inch = factor;
            break;
        }
    }
    const std::optional<double> value = number(text);
    if (!value) refuse(expected);
    return *value * per_inch;
}

bool OutputSizeFlags::take(std::string_view flag, std::string_view value) {
    const auto once = [&](bool given) {
        if (given) refuse(std::string(flag) + " is given more than once");
    };
    try {
        if (flag == "--pixels") {
            once(pixels_.has_value());
            pixels_ = parse_pixel_size(value);
        } else if (flag == "--physical") {
            once(physical_.has_value());
            physical_ = parse_physical_size(value);
        } else if (flag == "--resolution") {
            once(resolution_.has_value());
            resolution_ = parse_resolution(value);
        } else if (flag == "--fit") {
            once(fit_.has_value());
            fit_ = fit_from_name(value);
            if (!fit_) refuse("expected contain, cover, stretch or extend, not '" + std::string(value) + "'");
        } else {
            return false;
        }
    } catch (const Error& error) {
        const std::string what = error.what();
        if (what.rfind(std::string(flag), 0) == 0) throw;
        refuse(std::string(flag) + ": " + what);
    }
    return true;
}

std::optional<OutputSize> OutputSizeFlags::request() const {
    if (pixels_ && physical_) refuse("--pixels and --physical both state the output size; give one");
    if (!pixels_ && !physical_) {
        if (fit_) refuse("--fit decides how a figure meets an output size; give --pixels or --physical with it");
        if (resolution_) refuse("--resolution goes with --physical or --pixels");
        return std::nullopt;
    }
    OutputSize out = pixels_ ? *pixels_ : *physical_;
    if (physical_ && !resolution_)
        refuse("--physical needs --resolution, the pixels per inch (150) or per centimeter (60/cm)");
    out.pixels_per_inch = resolution_;
    if (fit_) out.fit = *fit_;
    out.validate();
    return out;
}

const char* OutputSizeFlags::usage() noexcept {
    return "      --pixels WxH             render W x H pixels, whatever the document's\n"
           "                               size; either may be left out (3000x, x2000)\n"
           "      --physical WxH<unit>     render a printed size in mm, cm, in or pt\n"
           "                               (10x5cm); needs --resolution\n"
           "      --resolution R           pixels per inch (150, 150dpi) or per centimeter\n"
           "                               (60/cm) for --physical; with --pixels, what a\n"
           "                               PNG records\n"
           "      --fit MODE               contain (default), cover, stretch or extend\n";
}

std::string describe(const ResolvedOutput& output) {
    std::string out = std::to_string(output.width) + " x " + std::to_string(output.height) + " pixels";
    if (output.pixels_per_inch) out += ", " + format_double(*output.pixels_per_inch) + " pixels per inch";
    return out;
}

} // namespace cworks
