// ckplots cplot — the JPEG decoder's internal stages (not installed)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Decoding is two stages with one data structure between them:
//
//   jpeg_stream.cpp  walks the marker segments and entropy-decodes every
//                    scan into quantized DCT coefficients (T.81 Annexes B, C,
//                    F.2 and G.2), validating as it goes;
//   jpeg_pixels.cpp  dequantizes, inverse-transforms, upsamples, converts
//                    colour and applies the orientation (Annex A.3.3, JFIF,
//                    T.871, the Adobe convention, EXIF).
//
// inspect_jpeg() runs the first stage only, decode_jpeg() both — which is
// what makes "inspect accepts" and "decode accepts" the same statement.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <cworks/cancel_token.hpp>

#include "cplot/jpeg.hpp"

namespace cplot::detail::jpeg {

/// T.81 Figure A.6: the zig-zag sequence position → the coefficient's
/// natural (row-major) index in its 8×8 block.
inline constexpr std::array<std::uint8_t, 64> kNaturalOrder{
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

/// kIdctBasis[x][u] = round(8192 · C(u)/2 · cos((2x+1)uπ/16)), C(0) = 1/√2,
/// C(u) = 1 otherwise — the T.81 A.3.3 IDCT basis in 13-bit fixed point.
/// Written out rather than computed, so that no libm can change a digit;
/// the tests recompute it.
inline constexpr std::array<std::array<std::int32_t, 8>, 8> kIdctBasis{{
    {2896, 4017, 3784, 3406, 2896, 2276, 1567, 799},
    {2896, 3406, 1567, -799, -2896, -4017, -3784, -2276},
    {2896, 2276, -1567, -4017, -2896, 799, 3784, 3406},
    {2896, 799, -3784, -2276, 2896, 3406, -1567, -4017},
    {2896, -799, -3784, 2276, 2896, -3406, -1567, 4017},
    {2896, -2276, -1567, 4017, -2896, -799, 3784, -3406},
    {2896, -3406, 1567, 799, -2896, 4017, -3784, 2276},
    {2896, -4017, 3784, -3406, 2896, -2276, 1567, -799},
}};

/// One block as <cplot/jpeg.hpp> specifies it: dequantize with `table`
/// (natural order), transform, level-shift, clamp. `out` receives eight rows
/// of eight samples, `stride` bytes apart.
void inverse_dct(const std::int16_t* coefficients, const std::array<std::uint16_t, 64>& table,
                 std::uint8_t* out, std::size_t stride);

/// One frame component and everything decoded for it.
struct Component {
    int id = 0;    ///< Ci, the identifier scans refer to it by
    int h = 1;     ///< horizontal sampling factor, 1..4
    int v = 1;     ///< vertical sampling factor, 1..4
    int table = 0; ///< Tqi, the quantization table it names

    int width = 0;         ///< samples per line: ⌈X·h / Hmax⌉
    int height = 0;        ///< lines: ⌈Y·v / Vmax⌉
    int blocks_across = 0; ///< ⌈width / 8⌉ — a non-interleaved scan's grid
    int blocks_down = 0;   ///< ⌈height / 8⌉
    int stride = 0;        ///< blocks per stored row: MCUs across · h
    int rows = 0;          ///< stored block rows: MCUs down · v

    /// Quantized coefficients, 64 per block in natural order, `stride` blocks
    /// per row and `rows` rows — the interleaved MCU grid, which covers the
    /// non-interleaved one.
    std::vector<std::int16_t> coefficients;

    /// The quantization table in natural order, latched when the first scan
    /// of this component begins (T.81 leaves the tables free to change
    /// between scans; the first scan's is the one the encoder used).
    std::array<std::uint16_t, 64> quantization{};
    bool latched = false;

    /// Per coefficient: −1 before its first scan, else the Al its last scan
    /// left it at. Checks the progression of a progressive frame (G.1.1.1.2)
    /// and, in a sequential one, that the component is scanned exactly once.
    std::array<std::int8_t, 64> precision{};
};

/// Everything the first stage produces.
struct Coefficients {
    JpegInfo info;
    int max_h = 1; ///< Hmax
    int max_v = 1; ///< Vmax
    std::vector<Component> components;
};

/// Stage one: validate `bytes` and entropy-decode every scan. Refuses as
/// inspect_jpeg() documents.
Coefficients read_coefficients(std::string_view bytes, std::uint64_t max_pixels,
                               const cworks::CancelToken* cancellation);

/// Stage two: the oriented RGBA picture. Consumes the coefficients, releasing
/// each component's as soon as its samples exist.
RasterImage reconstruct(Coefficients&& decoded, const cworks::CancelToken* cancellation);

/// Where a stream's EXIF orientation value lives: the byte offset of the
/// SHORT in IFD0's tag-274 entry, and the byte order that SHORT is in.
struct OrientationField {
    std::size_t offset = 0;
    bool big_endian = false;
};

/// The orientation field of the first EXIF segment, when it has a
/// well-formed one. Reads marker segments only, up to the first scan.
std::optional<OrientationField> orientation_field(std::string_view bytes);

/// An EXIF orientation as a map of the unit square: a stored position
/// (u, v), v downward, is displayed at (a·u + c·v + e, b·u + d·v + f) — the
/// operand order of an SVG `matrix()`. Orientation 1 is the identity.
struct UnitMap {
    int a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
};
UnitMap orientation_map(int orientation) noexcept;

/// `picture`'s stream with its EXIF orientation rewritten to 1 (as stored)
/// and nothing else changed — for an output that expresses the orientation
/// itself and must not have a viewer apply it a second time.
std::string upright_stream(const JpegPicture& picture);

/// The InvalidFormat refusal, summary "JPEG: <message>".
[[noreturn]] void invalid(const std::string& message);

/// The Unsupported refusal, summary "JPEG: <message>".
[[noreturn]] void unsupported(const std::string& message);

} // namespace cplot::detail::jpeg
