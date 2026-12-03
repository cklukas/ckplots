// ckplots cplot — JPEG stage two: from coefficients to oriented RGBA pixels
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Dequantization, the inverse DCT, upsampling, colour conversion and the
// EXIF orientation, each exactly as <cplot/jpeg.hpp> specifies it. Every
// step is integer arithmetic with its rounding written out, so the pixels
// are the same bytes on every compiler, library and processor: no floating
// point, no platform IDCT, no table computed at run time.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "jpeg_internal.hpp"
#include "scene_internal.hpp"

namespace cplot::detail::jpeg {

namespace {

/// The dequantized-coefficient range. A conforming 8-bit stream stays
/// within ±2048; saturating a little beyond that bounds every intermediate
/// sum below 2^31 (the widest row of kIdctBasis sums to 21641 in magnitude:
/// 4096 · 21641 >> 10 < 86565, and 86565 · 21641 + 2^15 < 2^31).
constexpr std::int32_t kCoefficientMin = -4096;
constexpr std::int32_t kCoefficientMax = 4095;

std::uint8_t clamp_sample(std::int32_t value) {
    return static_cast<std::uint8_t>(std::clamp(value, std::int32_t{0}, std::int32_t{255}));
}

} // namespace

void inverse_dct(const std::int16_t* coefficients, const std::array<std::uint16_t, 64>& table,
                 std::uint8_t* out, std::size_t stride) {
    std::array<std::int32_t, 64> f{};
    std::array<bool, 8> column_used{};
    for (std::size_t k = 0; k < 64; ++k) {
        if (coefficients[k] == 0) continue;
        const std::int64_t product = static_cast<std::int64_t>(coefficients[k]) * table[k];
        f[k] = static_cast<std::int32_t>(
            std::clamp<std::int64_t>(product, kCoefficientMin, kCoefficientMax));
        column_used[k % 8] = true;
    }
    // Column pass: G[y][u] = (Σ_v T[y][v]·F[v][u] + 2^9) >> 10. A column
    // with no coefficient contributes zeros, which skipping it adds exactly.
    std::array<std::int32_t, 64> g{};
    for (std::size_t u = 0; u < 8; ++u) {
        if (!column_used[u]) continue;
        for (std::size_t y = 0; y < 8; ++y) {
            std::int32_t sum = 0;
            for (std::size_t v = 0; v < 8; ++v) sum += kIdctBasis[y][v] * f[v * 8 + u];
            g[y * 8 + u] = (sum + (1 << 9)) >> 10;
        }
    }
    // Row pass: f(x, y) = (Σ_u T[x][u]·G[y][u] + 2^15) >> 16, plus 128.
    for (std::size_t y = 0; y < 8; ++y) {
        const std::int32_t* row = g.data() + y * 8;
        std::uint8_t* target = out + y * stride;
        for (std::size_t x = 0; x < 8; ++x) {
            std::int32_t sum = 0;
            for (std::size_t u = 0; u < 8; ++u)
                if (column_used[u]) sum += kIdctBasis[x][u] * row[u];
            target[x] = clamp_sample(((sum + (1 << 15)) >> 16) + 128);
        }
    }
}

namespace {

/// One component's samples: `stride` = blocks across · 8 bytes per row.
struct Plane {
    std::vector<std::uint8_t> samples;
    std::size_t stride = 0;
    int width = 0;
    int height = 0;
    int h = 1;
    int v = 1;
};

Plane transform_component(Component& c, const cworks::CancelToken* cancellation) {
    Plane plane;
    plane.stride = static_cast<std::size_t>(c.blocks_across) * 8u;
    plane.width = c.width;
    plane.height = c.height;
    plane.h = c.h;
    plane.v = c.v;
    plane.samples.resize(plane.stride * static_cast<std::size_t>(c.blocks_down) * 8u);
    for (int by = 0; by < c.blocks_down; ++by) {
        check_cancelled(cancellation);
        for (int bx = 0; bx < c.blocks_across; ++bx) {
            const std::int16_t* block =
                c.coefficients.data() +
                (static_cast<std::size_t>(by) * static_cast<std::size_t>(c.stride) +
                 static_cast<std::size_t>(bx)) *
                    64u;
            inverse_dct(block, c.quantization,
                        plane.samples.data() + static_cast<std::size_t>(by) * 8u * plane.stride +
                            static_cast<std::size_t>(bx) * 8u,
                        plane.stride);
        }
    }
    std::vector<std::int16_t>().swap(c.coefficients); // no longer needed
    return plane;
}

/// ⌊a / b⌋ for b > 0.
int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

/// Where output position `i` reads a component sampled `factor` of `max`:
/// the two neighbouring samples and the weight of the second, out of
/// `2 · max` — the exact position is (2i+1)·factor / (2·max) − ½.
struct Tap {
    int first = 0;
    int second = 0;
    int weight = 0;
};

Tap tap(int i, int factor, int max, int extent) {
    const int denominator = 2 * max;
    const int numerator = (2 * i + 1) * factor - max;
    const int base = floor_div(numerator, denominator);
    Tap t;
    t.weight = numerator - base * denominator;
    t.first = std::clamp(base, 0, extent - 1);
    t.second = std::clamp(base + 1, 0, extent - 1);
    return t;
}

/// Produces each output row of one component at full resolution: the
/// plane's own row when the component is not subsampled, else the exact
/// bilinear interpolation <cplot/jpeg.hpp> specifies.
class RowSource {
public:
    RowSource(const Plane& plane, int max_h, int max_v, int width)
        : plane_(plane), max_h_(max_h), max_v_(max_v),
          full_(plane.h == max_h && plane.v == max_v) {
        if (full_) return;
        columns_.reserve(static_cast<std::size_t>(width));
        for (int x = 0; x < width; ++x) columns_.push_back(tap(x, plane.h, max_h, plane.width));
        row_.resize(static_cast<std::size_t>(width));
    }

    const std::uint8_t* row(int y) {
        if (full_) return plane_.samples.data() + static_cast<std::size_t>(y) * plane_.stride;
        const Tap t = tap(y, plane_.v, max_v_, plane_.height);
        const std::uint8_t* upper =
            plane_.samples.data() + static_cast<std::size_t>(t.first) * plane_.stride;
        const std::uint8_t* lower =
            plane_.samples.data() + static_cast<std::size_t>(t.second) * plane_.stride;
        const int dx = 2 * max_h_;
        const int dy = 2 * max_v_;
        const int wy1 = t.weight;
        const int wy0 = dy - wy1;
        const int denominator = dx * dy;
        for (std::size_t x = 0; x < columns_.size(); ++x) {
            const Tap& c = columns_[x];
            const int wx1 = c.weight;
            const int wx0 = dx - wx1;
            const int sum = (upper[c.first] * wx0 + upper[c.second] * wx1) * wy0 +
                            (lower[c.first] * wx0 + lower[c.second] * wx1) * wy1;
            row_[x] = static_cast<std::uint8_t>((sum + denominator / 2) / denominator);
        }
        return row_.data();
    }

private:
    const Plane& plane_;
    int max_h_;
    int max_v_;
    bool full_;
    std::vector<Tap> columns_;
    std::vector<std::uint8_t> row_;
};

struct Rgb {
    std::uint8_t r, g, b;
};

/// T.871 YCbCr → RGB in 16-bit fixed point.
Rgb from_ycbcr(int y, int cb, int cr) {
    cb -= 128;
    cr -= 128;
    return {clamp_sample(y + ((91881 * cr + (1 << 15)) >> 16)),
            clamp_sample(y + ((-22554 * cb - 46802 * cr + (1 << 15)) >> 16)),
            clamp_sample(y + ((116130 * cb + (1 << 15)) >> 16))};
}

/// One channel of CMYK in the Adobe convention (255 = no ink) as RGB:
/// ⌊(2·c·k + 255) / 510⌋, the product of the two coverages rounded half up.
std::uint8_t from_ink(int c, int k) {
    return static_cast<std::uint8_t>((2 * c * k + 255) / 510);
}

/// Where stored pixel (0, y) lands in the oriented output, and how far the
/// next stored pixel of the row lands from it (EXIF orientation 1..8).
std::pair<std::ptrdiff_t, std::ptrdiff_t> oriented_row(int orientation, int y, int w, int h) {
    const std::ptrdiff_t width = orientation >= 5 ? h : w; // output width
    const std::ptrdiff_t sy = y;
    switch (orientation) {
    case 2: return {sy * width + (w - 1), -1};
    case 3: return {(h - 1 - sy) * width + (w - 1), -1};
    case 4: return {(h - 1 - sy) * width, 1};
    case 5: return {sy, width};
    case 6: return {h - 1 - sy, width};
    case 7: return {static_cast<std::ptrdiff_t>(w - 1) * width + (h - 1 - sy), -width};
    case 8: return {static_cast<std::ptrdiff_t>(w - 1) * width + sy, -width};
    default: return {sy * width, 1};
    }
}

} // namespace

RasterImage reconstruct(Coefficients&& decoded, const cworks::CancelToken* cancellation) {
    const JpegInfo& info = decoded.info;
    std::vector<Plane> planes;
    planes.reserve(decoded.components.size());
    for (Component& c : decoded.components) planes.push_back(transform_component(c, cancellation));

    std::vector<RowSource> sources;
    sources.reserve(planes.size());
    for (const Plane& plane : planes)
        sources.emplace_back(plane, decoded.max_h, decoded.max_v, info.width);

    RasterImage image;
    image.width = info.display_width();
    image.height = info.display_height();
    image.rgba.assign(static_cast<std::size_t>(info.width) * static_cast<std::size_t>(info.height) *
                          4u,
                      255);
    std::uint8_t* const pixels = image.rgba.data();
    const bool invert = info.color_model == JpegColorModel::Cmyk && !info.inverted_cmyk;
    std::array<const std::uint8_t*, 4> rows{};
    for (int y = 0; y < info.height; ++y) {
        check_cancelled(cancellation);
        for (std::size_t i = 0; i < sources.size(); ++i) rows[i] = sources[i].row(y);
        auto [at, step] = oriented_row(info.orientation, y, info.width, info.height);
        for (int x = 0; x < info.width; ++x, at += step) {
            std::uint8_t* out = pixels + at * 4;
            const auto sx = static_cast<std::size_t>(x);
            Rgb rgb{};
            switch (info.color_model) {
            case JpegColorModel::Gray:
                rgb = {rows[0][sx], rows[0][sx], rows[0][sx]};
                break;
            case JpegColorModel::YCbCr:
                rgb = from_ycbcr(rows[0][sx], rows[1][sx], rows[2][sx]);
                break;
            case JpegColorModel::Rgb:
                rgb = {rows[0][sx], rows[1][sx], rows[2][sx]};
                break;
            case JpegColorModel::Cmyk:
            case JpegColorModel::Ycck: {
                int c = rows[0][sx];
                int m = rows[1][sx];
                int yellow = rows[2][sx];
                int k = rows[3][sx];
                if (info.color_model == JpegColorModel::Ycck) {
                    const Rgb converted = from_ycbcr(c, m, yellow);
                    c = 255 - converted.r;
                    m = 255 - converted.g;
                    yellow = 255 - converted.b;
                }
                if (invert) {
                    c = 255 - c;
                    m = 255 - m;
                    yellow = 255 - yellow;
                    k = 255 - k;
                }
                rgb = {from_ink(c, k), from_ink(m, k), from_ink(yellow, k)};
                break;
            }
            }
            out[0] = rgb.r;
            out[1] = rgb.g;
            out[2] = rgb.b;
        }
    }
    return image;
}

} // namespace cplot::detail::jpeg
