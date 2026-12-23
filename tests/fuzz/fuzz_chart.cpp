// ckplots tests — fuzz target: any numbers in every kind of chart
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The first bytes choose the chart, its scales and its size, the rest are the
// values. A chart is drawn, with numbers a viewer can read, or refused with
// cplot::Error.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "chart_kinds.hpp"

using namespace cplot;

namespace {

/// The input, byte by byte; zeros after its end.
class Bytes {
public:
    Bytes(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}
    bool empty() const { return at_ >= size_; }
    std::uint8_t next() { return empty() ? std::uint8_t{0} : data_[at_++]; }
    /// Mostly numbers as people use them; sometimes any eight bytes, which
    /// reach the ends of the range and the values that are no numbers.
    double number() {
        const std::uint8_t how = next();
        const double small = static_cast<double>(static_cast<std::int8_t>(next()));
        switch (how % 8) {
        case 0: return small;
        case 1: return small / 8.0;
        case 2: return small * 1e6 + next();
        case 3: return small * 1e-9;
        case 4: return 1e9 + small;
        case 5: return static_cast<double>(1u << (how >> 3)) * small;
        case 6: return how & 8 ? std::numeric_limits<double>::quiet_NaN() : 0.0;
        default: {
            std::uint8_t raw[8];
            for (std::uint8_t& byte : raw) byte = next();
            double value = 0.0;
            std::memcpy(&value, raw, sizeof value);
            return value;
        }
        }
    }

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t at_ = 0;
};

void set_axis(Axis& axis, Bytes& in) {
    switch (in.next() % 16) {
    case 0: axis.log10(); break;
    case 1: axis.log2(); break;
    case 2: axis.ln(); break;
    case 3: axis.symlog(); break;
    case 4: axis.symlog().linthresh(in.number()); break;
    case 5: axis.datetime(); break;
    case 6: {
        const double lo = in.number();
        axis.range(lo, in.number());
        break;
    }
    case 7: axis.reverse(); break;
    case 8: axis.target_tick_count(static_cast<std::int8_t>(in.next())); break;
    case 9: axis.ticks({in.number(), in.number(), in.number()}); break;
    case 10: axis.minor_ticks(true); break;
    case 11: {
        std::string format;
        for (int i = in.next() % 12; i > 0; --i) format += static_cast<char>(in.next());
        axis.tick_format(format);
        break;
    }
    case 12: axis.categories({"k1", "other", "k0"}); break;
    default: break; // as it comes
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const std::vector<chart_test::Kind> kinds = chart_test::kinds();
    Bytes in(data, size);
    const chart_test::Kind& kind = kinds[in.next() % kinds.size()];
    try {
        Figure figure;
        figure.size(20.0 + 4.0 * in.next(), 20.0 + 4.0 * in.next());
        const std::uint8_t theme = in.next();
        figure.theme(theme % 3 == 0 ? Theme::dark() : theme % 3 == 1 ? Theme::paper() : Theme::print());
        std::uint8_t settings[2] = {in.next(), in.next()};
        Bytes x(settings, 1), y(settings + 1, 1);
        chart_test::Values values;
        Bytes axis_input = in;
        while (!in.empty() && values.size() < 64) values.push_back(in.number());
        kind.build(figure, values);
        if (!figure.has_structured_chart()) {
            // The kind of an axis comes from its own byte, its numbers from
            // the front of the values.
            const auto configure = [&](Axis& axis, std::uint8_t choice) {
                std::vector<std::uint8_t> bytes{choice};
                for (int i = 0; i < 32; ++i) bytes.push_back(axis_input.next());
                Bytes source(bytes.data(), bytes.size());
                set_axis(axis, source);
            };
            configure(figure.axes().x_axis(), x.next());
            configure(figure.axes().y_axis(), y.next());
        }
        const std::string svg = figure.to_svg();
        if (const std::string bad = chart_test::unreadable_number(svg); !bad.empty()) {
            std::fprintf(stderr, "%s: the picture holds the number %s\n", kind.name.c_str(),
                         bad.c_str());
            std::abort();
        }
    } catch (const cworks::Error&) { // refused, with a reason
    }
    return 0;
}
