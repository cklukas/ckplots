// ckplots cplot — the JPEG decoder's public entry points and JpegPicture
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cplot/jpeg.hpp"

#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "jpeg_internal.hpp"
#include "scene_internal.hpp"

namespace cplot {

JpegInfo inspect_jpeg(std::string_view bytes, std::uint64_t max_pixels,
                      const cworks::CancelToken* cancellation) {
    return detail::jpeg::read_coefficients(bytes, max_pixels, cancellation).info;
}

RasterImage decode_jpeg(std::string_view bytes, std::uint64_t max_pixels,
                        const cworks::CancelToken* cancellation) {
    return detail::jpeg::reconstruct(
        detail::jpeg::read_coefficients(bytes, max_pixels, cancellation), cancellation);
}

/// What every copy of one picture shares. The pixels are decoded under the
/// mutex on first request; a decode that throws leaves `decoded` false, so a
/// cancelled request costs the next one nothing but the work.
struct JpegPicture::State {
    std::string bytes;
    JpegInfo info;
    std::uint64_t max_pixels = 0;
    std::mutex mutex;
    bool decoded = false;
    RasterImage pixels;
};

JpegPicture JpegPicture::from_bytes(std::string bytes, std::uint64_t max_pixels,
                                    const cworks::CancelToken* cancellation) {
    auto state = std::make_shared<State>();
    state->info = inspect_jpeg(bytes, max_pixels, cancellation);
    bytes.resize(state->info.stream_length);
    state->bytes = std::move(bytes);
    state->max_pixels = max_pixels;
    return JpegPicture(std::move(state));
}

const JpegInfo& JpegPicture::info() const noexcept { return state_->info; }

std::string_view JpegPicture::bytes() const noexcept { return state_->bytes; }

const RasterImage& JpegPicture::pixels(const cworks::CancelToken* cancellation) const {
    State& state = *state_;
    const std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.decoded) {
        state.pixels = decode_jpeg(state.bytes, state.max_pixels, cancellation);
        state.decoded = true;
    }
    return state.pixels;
}

bool operator==(const JpegPicture& a, const JpegPicture& b) noexcept {
    return a.state_ == b.state_ || a.state_->bytes == b.state_->bytes;
}

namespace detail::jpeg {

UnitMap orientation_map(int orientation) noexcept {
    switch (orientation) {
    case 2: return {-1, 0, 0, 1, 1, 0};   // mirrored left to right
    case 3: return {-1, 0, 0, -1, 1, 1};  // turned half way
    case 4: return {1, 0, 0, -1, 0, 1};   // mirrored top to bottom
    case 5: return {0, 1, 1, 0, 0, 0};    // transposed
    case 6: return {0, 1, -1, 0, 1, 0};   // turned a quarter clockwise
    case 7: return {0, -1, -1, 0, 1, 1};  // transversed
    case 8: return {0, -1, 1, 0, 0, 1};   // turned a quarter anticlockwise
    default: return {};
    }
}

std::string upright_stream(const JpegPicture& picture) {
    std::string bytes(picture.bytes());
    if (picture.info().orientation == 1) return bytes;
    const std::optional<OrientationField> field = orientation_field(bytes);
    if (!field) return bytes; // unreachable: a value other than 1 was read from this field
    bytes[field->offset] = static_cast<char>(field->big_endian ? 0 : 1);
    bytes[field->offset + 1] = static_cast<char>(field->big_endian ? 1 : 0);
    return bytes;
}

} // namespace detail::jpeg

} // namespace cplot
