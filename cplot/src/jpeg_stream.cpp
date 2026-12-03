// ckplots cplot — JPEG stage one: marker segments and entropy-coded scans
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Walks the stream marker by marker (T.81 Annex B), keeps the tables in
// effect, and decodes each scan's entropy-coded data into the frame's
// coefficient buffers as the scan is met (Annex F.2 for the sequential
// processes, G.2 for the progressive one). Nothing here trusts a length, a
// count or an index from the stream before checking it against the bytes
// that are actually there.
//
// Where T.81 draws a line this decoder draws it too, and refuses a stream
// that crosses it rather than guessing what its encoder meant: a truncated
// scan, bytes left over inside one, a restart marker out of sequence, a
// progression that codes a coefficient twice or refines one that was never
// coded. Every refusal is InvalidFormat, Unsupported or — for a picture over
// the caller's pixel budget — ValidationFailed, never anything else.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>

#include "cplot/error.hpp"
#include "jpeg_internal.hpp"
#include "scene_internal.hpp"

namespace cplot::detail::jpeg {

void invalid(const std::string& message) {
    // A damaged download or a broken encoder: no decoder could read these
    // bytes, so it is the file's fault, never the engine's.
    cworks::AppError e = cworks::invalid_format({}, "the bytes are not a valid JPEG");
    e.summary = "JPEG: " + message;
    throw Error(std::move(e));
}

void unsupported(const std::string& message) {
    // A legal stream this decoder does not implement: re-saving it as a
    // baseline or progressive JPEG is the advice, not "the file is damaged".
    throw Error(cworks::unsupported("JPEG: " + message));
}

namespace {

std::uint16_t be16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}

std::string hex_marker(int marker) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string text = "0xFF";
    text.push_back(digits[(marker >> 4) & 0xF]);
    text.push_back(digits[marker & 0xF]);
    return text;
}

bool fits_int16(std::int32_t value) {
    return value >= std::numeric_limits<std::int16_t>::min() &&
           value <= std::numeric_limits<std::int16_t>::max();
}

// -- Huffman tables (T.81 Annex C, F.2.2.3) -----------------------------------

/// A decoding table built from a DHT segment's BITS and HUFFVAL lists.
///
/// Codes of up to nine bits resolve in one lookup; longer ones by the
/// MAXCODE/VALPTR procedure of F.2.2.3, whose bookkeeping is kept here as
/// one offset per length.
struct HuffmanTable {
    bool defined = false;
    /// Indexed by the next nine bits: (length << 8) | symbol, or 0 when the
    /// code is longer than nine bits.
    std::array<std::uint16_t, 512> fast{};
    /// Per length 1..16: the largest code of that length, −1 when none.
    std::array<std::int32_t, 17> max_code{};
    /// Per length: the index into `values` of that length's first code,
    /// minus that code.
    std::array<std::int32_t, 17> offset{};
    std::array<std::uint8_t, 256> values{};
};

/// Build a table, refusing an over-subscribed code — one that claims more
/// codes of some length than that length has. An incomplete code is legal
/// (T.81 reserves the all-ones codes), and a bit pattern outside it is
/// refused when a scan tries to decode it.
void build_table(HuffmanTable& table, const std::uint8_t* counts, const std::uint8_t* symbols,
                 std::size_t total, int kind, int index) {
    table = HuffmanTable{};
    std::copy_n(symbols, total, table.values.begin());
    std::int32_t code = 0;
    std::int32_t k = 0;
    for (int length = 1; length <= 16; ++length) {
        const int n = counts[length - 1];
        table.max_code[static_cast<std::size_t>(length)] = -1;
        if (n != 0) {
            table.offset[static_cast<std::size_t>(length)] = k - code;
            for (int i = 0; i < n; ++i) {
                if (code >= (std::int32_t{1} << length))
                    invalid(std::string(kind == 0 ? "DC" : "AC") + " Huffman table " +
                            std::to_string(index) + " assigns more codes than its lengths hold");
                if (length <= 9) {
                    const int spread = 1 << (9 - length);
                    const std::size_t base = static_cast<std::size_t>(code) << (9 - length);
                    const auto entry = static_cast<std::uint16_t>(
                        (length << 8) | table.values[static_cast<std::size_t>(k)]);
                    for (int j = 0; j < spread; ++j)
                        table.fast[base + static_cast<std::size_t>(j)] = entry;
                }
                ++code;
                ++k;
            }
            table.max_code[static_cast<std::size_t>(length)] = code - 1;
        }
        code <<= 1;
    }
    table.defined = true;
}

// -- the entropy-coded segment ---------------------------------------------------

/// Reads the bits of one entropy-coded segment: removes the stuffed zero
/// after each 0xFF (F.1.2.3) and stops at the first marker.
///
/// Past the marker it supplies zero bits, so a code near the end can be
/// looked up with a full 16-bit window — but *consuming* one of those bits
/// means the segment ended inside a block, and is refused.
class BitReader {
public:
    BitReader(const std::uint8_t* data, std::size_t size, std::size_t position)
        : data_(data), size_(size), position_(position) {}

    /// The next `n` bits (0..16) as an unsigned number.
    std::uint32_t bits(int n) {
        if (n == 0) return 0;
        if (count_ < n) fill();
        const auto value = static_cast<std::uint32_t>(buffer_ >> (64 - n));
        consume(n);
        return value;
    }

    int bit() { return static_cast<int>(bits(1)); }

    /// F.2.2.1 RECEIVE followed by EXTEND: `s` bits as a signed amplitude.
    std::int32_t amplitude(int s) {
        if (s == 0) return 0;
        const auto v = static_cast<std::int32_t>(bits(s));
        return v < (std::int32_t{1} << (s - 1)) ? v - (std::int32_t{1} << s) + 1 : v;
    }

    /// F.2.2.3 DECODE.
    int decode(const HuffmanTable& table) {
        if (count_ < 16) fill();
        const auto window = static_cast<std::uint32_t>(buffer_ >> 48);
        const std::uint16_t hit = table.fast[window >> 7];
        if (hit != 0) {
            consume(hit >> 8);
            return hit & 0xFF;
        }
        for (int length = 10; length <= 16; ++length) {
            const auto code = static_cast<std::int32_t>(window >> (16 - length));
            if (code <= table.max_code[static_cast<std::size_t>(length)]) {
                consume(length);
                return table.values[static_cast<std::size_t>(
                    code + table.offset[static_cast<std::size_t>(length)])];
            }
        }
        if (count_ - padding_ < 16) truncated();
        invalid("a scan holds a bit pattern that is no code of its Huffman table");
    }

    /// End an interval or a scan: the bits left must be the padding of the
    /// last byte, and a marker must follow. Returns the position of that
    /// marker's first 0xFF (or the end of the bytes, which the marker walk
    /// then refuses as a missing EOI).
    std::size_t finish() {
        if (count_ - padding_ >= 8) extraneous();
        if (!stopped_ && position_ < size_) {
            if (data_[position_] != 0xFF) extraneous();
            if (position_ + 1 < size_ && data_[position_ + 1] == 0x00) extraneous();
        }
        return position_;
    }

    /// Continue with the entropy-coded segment that begins at `position`.
    void restart(std::size_t position) {
        position_ = position;
        buffer_ = 0;
        count_ = 0;
        padding_ = 0;
        stopped_ = false;
    }

private:
    void fill() {
        while (count_ <= 56) {
            std::uint64_t byte = 0;
            if (!stopped_ && position_ < size_ && data_[position_] != 0xFF) {
                byte = data_[position_++];
            } else if (!stopped_ && position_ + 1 < size_ && data_[position_] == 0xFF &&
                       data_[position_ + 1] == 0x00) {
                byte = 0xFF;
                position_ += 2;
            } else {
                stopped_ = true;
                padding_ += 8;
            }
            buffer_ |= byte << (56 - count_);
            count_ += 8;
        }
    }

    void consume(int n) {
        if (n > count_ - padding_) truncated();
        buffer_ <<= n;
        count_ -= n;
    }

    [[noreturn]] static void truncated() {
        invalid("entropy-coded data ends inside a block (the stream is truncated or damaged)");
    }

    [[noreturn]] static void extraneous() {
        invalid("a scan holds bytes past its last block");
    }

    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t position_;
    std::uint64_t buffer_ = 0; ///< next bit in bit 63
    int count_ = 0;            ///< bits in `buffer_`
    int padding_ = 0;          ///< of which zero bits supplied past a marker
    bool stopped_ = false;     ///< a marker (or the end of the bytes) was reached
};

// -- one scan ---------------------------------------------------------------------

/// A component as one scan sees it.
struct ScanComponent {
    Component* component = nullptr;
    const HuffmanTable* dc = nullptr;
    const HuffmanTable* ac = nullptr;
    std::int32_t predictor = 0; ///< the DC prediction, reset at every restart
};

/// The parameters of one SOS and the state its blocks share.
struct Scan {
    std::vector<ScanComponent> parts;
    int start = 0;       ///< Ss
    int end = 63;        ///< Se
    int high = 0;        ///< Ah
    int low = 0;         ///< Al
    bool progressive = false;
    std::int32_t end_of_band_run = 0; ///< progressive AC: blocks still to skip
};

void sequential_block(BitReader& in, ScanComponent& part, std::int16_t* block) {
    const int category = in.decode(*part.dc);
    if (category > 11) invalid("a DC difference category above 11");
    const std::int32_t dc = part.predictor + in.amplitude(category);
    if (!fits_int16(dc)) invalid("a DC coefficient out of range");
    part.predictor = dc;
    block[0] = static_cast<std::int16_t>(dc);
    for (int k = 1; k < 64;) {
        const int rs = in.decode(*part.ac);
        const int run = rs >> 4;
        const int size = rs & 15;
        if (size == 0) {
            if (run == 15) {
                k += 16;
                if (k > 64) invalid("a run of zeros past the end of a block");
                continue;
            }
            if (run != 0) invalid("an AC code with an undefined meaning");
            break; // EOB
        }
        if (size > 10) invalid("an AC coefficient category above 10");
        k += run;
        if (k > 63) invalid("a run of zeros past the end of a block");
        block[kNaturalOrder[static_cast<std::size_t>(k)]] =
            static_cast<std::int16_t>(in.amplitude(size));
        ++k;
    }
}

void dc_first_block(BitReader& in, ScanComponent& part, int low, std::int16_t* block) {
    const int category = in.decode(*part.dc);
    if (category > 11) invalid("a DC difference category above 11");
    const std::int32_t dc = part.predictor + in.amplitude(category);
    const std::int64_t value = static_cast<std::int64_t>(dc) * (std::int64_t{1} << low);
    if (value < std::numeric_limits<std::int16_t>::min() ||
        value > std::numeric_limits<std::int16_t>::max())
        invalid("a DC coefficient out of range");
    part.predictor = dc;
    block[0] = static_cast<std::int16_t>(value);
}

void dc_refine_block(BitReader& in, int low, std::int16_t* block) {
    // The DC point transform is an arithmetic shift of the two's-complement
    // value (G.1.2.1), so the refinement bit is simply its next bit.
    if (in.bit() != 0) block[0] = static_cast<std::int16_t>(block[0] | (1 << low));
}

void ac_first_block(BitReader& in, Scan& scan, std::int16_t* block) {
    if (scan.end_of_band_run > 0) {
        --scan.end_of_band_run;
        return;
    }
    const HuffmanTable& table = *scan.parts.front().ac;
    for (int k = scan.start; k <= scan.end;) {
        const int rs = in.decode(table);
        const int run = rs >> 4;
        const int size = rs & 15;
        if (size == 0) {
            if (run == 15) {
                k += 16;
                if (k > scan.end + 1) invalid("a run of zeros past the end of a spectral band");
                continue;
            }
            // EOBn: this block and 2^n − 1 + (n extra bits) more end here.
            scan.end_of_band_run = (std::int32_t{1} << run) - 1;
            if (run != 0) scan.end_of_band_run += static_cast<std::int32_t>(in.bits(run));
            break;
        }
        if (size > 10) invalid("an AC coefficient category above 10");
        k += run;
        if (k > scan.end) invalid("a run of zeros past the end of a spectral band");
        const std::int64_t value =
            static_cast<std::int64_t>(in.amplitude(size)) * (std::int64_t{1} << scan.low);
        if (value < std::numeric_limits<std::int16_t>::min() ||
            value > std::numeric_limits<std::int16_t>::max())
            invalid("an AC coefficient out of range");
        block[kNaturalOrder[static_cast<std::size_t>(k)]] = static_cast<std::int16_t>(value);
        ++k;
    }
}

/// One correction bit for a coefficient an earlier scan made non-zero:
/// a set bit adds the next lower bit of its magnitude.
void refine(BitReader& in, std::int16_t& coefficient, std::int32_t bit_value) {
    if (in.bit() == 0) return;
    if ((coefficient & bit_value) != 0) return;
    const std::int32_t refined = coefficient >= 0 ? coefficient + bit_value
                                                  : coefficient - bit_value;
    if (!fits_int16(refined)) invalid("an AC coefficient out of range");
    coefficient = static_cast<std::int16_t>(refined);
}

/// G.1.2.3: successive-approximation refinement of an AC band. Newly
/// significant coefficients arrive as ±1 at bit Al, each after a run of
/// coefficients that are still zero; every already-significant coefficient
/// passed on the way takes one correction bit.
void ac_refine_block(BitReader& in, Scan& scan, std::int16_t* block) {
    const std::int32_t bit_value = std::int32_t{1} << scan.low;
    const HuffmanTable& table = *scan.parts.front().ac;
    int k = scan.start;
    if (scan.end_of_band_run == 0) {
        for (; k <= scan.end; ++k) {
            const int rs = in.decode(table);
            int run = rs >> 4;
            const int size = rs & 15;
            std::int32_t value = 0;
            if (size != 0) {
                if (size != 1) invalid("a refinement coefficient of more than one bit");
                value = in.bit() != 0 ? bit_value : -bit_value;
            } else if (run != 15) {
                scan.end_of_band_run = std::int32_t{1} << run;
                if (run != 0) scan.end_of_band_run += static_cast<std::int32_t>(in.bits(run));
                break;
            }
            // Pass `run` still-zero coefficients (refining the significant
            // ones among them); the next still-zero one takes `value`. A
            // ZRL passes fifteen and lands on a sixteenth with nothing to
            // place.
            bool placed = false;
            for (; k <= scan.end; ++k) {
                std::int16_t& coefficient = block[kNaturalOrder[static_cast<std::size_t>(k)]];
                if (coefficient != 0) {
                    refine(in, coefficient, bit_value);
                } else if (run == 0) {
                    if (value != 0) coefficient = static_cast<std::int16_t>(value);
                    placed = true;
                    break;
                } else {
                    --run;
                }
            }
            if (!placed) invalid("a refinement run past the end of a spectral band");
        }
    }
    if (scan.end_of_band_run > 0) {
        for (; k <= scan.end; ++k) {
            std::int16_t& coefficient = block[kNaturalOrder[static_cast<std::size_t>(k)]];
            if (coefficient != 0) refine(in, coefficient, bit_value);
        }
        --scan.end_of_band_run;
    }
}

void decode_block(BitReader& in, Scan& scan, ScanComponent& part, std::int16_t* block) {
    if (!scan.progressive) {
        sequential_block(in, part, block);
    } else if (scan.start == 0) {
        if (scan.high == 0) dc_first_block(in, part, scan.low, block);
        else dc_refine_block(in, scan.low, block);
    } else if (scan.high == 0) {
        ac_first_block(in, scan, block);
    } else {
        ac_refine_block(in, scan, block);
    }
}

// -- EXIF (CIPA DC-008, TIFF 6.0) ------------------------------------------------

struct ExifOrientation {
    OrientationField field;
    int value = 1;
};

/// The orientation entry of an `Exif\0\0` APP1 body that starts at
/// `body_offset` in the stream. Metadata is not the picture: a malformed
/// TIFF structure is ignored, never refused.
std::optional<ExifOrientation> exif_orientation(const std::uint8_t* body, std::size_t size,
                                                std::size_t body_offset) {
    static constexpr std::uint8_t kExif[6] = {'E', 'x', 'i', 'f', 0, 0};
    if (size < 6 + 8 || !std::equal(kExif, kExif + 6, body)) return std::nullopt;
    const std::uint8_t* tiff = body + 6;
    const std::size_t tiff_size = size - 6;
    bool big_endian = false;
    if (tiff[0] == 'M' && tiff[1] == 'M') big_endian = true;
    else if (!(tiff[0] == 'I' && tiff[1] == 'I')) return std::nullopt;
    const auto u16 = [&](std::size_t at) -> std::uint32_t {
        return big_endian ? (std::uint32_t{tiff[at]} << 8) | tiff[at + 1]
                          : (std::uint32_t{tiff[at + 1]} << 8) | tiff[at];
    };
    const auto u32 = [&](std::size_t at) -> std::uint32_t {
        return big_endian ? (u16(at) << 16) | u16(at + 2) : (u16(at + 2) << 16) | u16(at);
    };
    if (u16(2) != 42) return std::nullopt;
    const std::uint32_t ifd = u32(4);
    if (ifd > tiff_size || tiff_size - ifd < 2) return std::nullopt;
    const std::uint32_t entries = u16(ifd);
    if ((tiff_size - ifd - 2) / 12 < entries) return std::nullopt;
    for (std::uint32_t i = 0; i < entries; ++i) {
        const std::size_t entry = ifd + 2 + static_cast<std::size_t>(i) * 12;
        if (u16(entry) != 0x0112) continue;
        if (u16(entry + 2) != 3 || u32(entry + 4) != 1) return std::nullopt; // one SHORT
        const std::uint32_t value = u16(entry + 8);
        ExifOrientation found;
        found.field.offset = body_offset + 6 + entry + 8;
        found.field.big_endian = big_endian;
        found.value = value >= 1 && value <= 8 ? static_cast<int>(value) : 1;
        return found;
    }
    return std::nullopt;
}

// -- the marker walk ------------------------------------------------------------

class Parser {
public:
    Parser(std::string_view bytes, std::uint64_t max_pixels,
           const cworks::CancelToken* cancellation)
        : data_(reinterpret_cast<const std::uint8_t*>(bytes.data())), size_(bytes.size()),
          max_pixels_(max_pixels), cancellation_(cancellation) {}

    Coefficients run() {
        if (size_ < 2 || data_[0] != 0xFF || data_[1] != 0xD8)
            invalid("the stream does not begin with an SOI marker");
        position_ = 2;
        for (;;) {
            const int marker = next_marker();
            if (marker == 0xD9) break; // EOI
            dispatch(marker);
        }
        finish();
        return std::move(out_);
    }

private:
    /// The marker at the current position, after any fill bytes (B.1.1.2).
    int next_marker() {
        if (position_ >= size_) invalid("the stream ends before its EOI marker");
        if (data_[position_] != 0xFF)
            invalid("expected a marker at byte " + std::to_string(position_));
        while (position_ < size_ && data_[position_] == 0xFF) ++position_;
        if (position_ >= size_) invalid("the stream ends before its EOI marker");
        return data_[position_++];
    }

    /// The body of the marker segment at the current position; advances
    /// past it.
    std::pair<const std::uint8_t*, std::size_t> segment(int marker) {
        if (size_ - position_ < 2) invalid("a truncated " + hex_marker(marker) + " segment");
        const std::size_t length = be16(data_ + position_);
        if (length < 2) invalid("a " + hex_marker(marker) + " segment length below 2");
        if (length > size_ - position_) invalid("a truncated " + hex_marker(marker) + " segment");
        const std::uint8_t* body = data_ + position_ + 2;
        position_ += length;
        return {body, length - 2};
    }

    void dispatch(int marker) {
        switch (marker) {
        case 0xC0: frame(marker, JpegCoding::Baseline); return;
        case 0xC1: frame(marker, JpegCoding::ExtendedSequential); return;
        case 0xC2: frame(marker, JpegCoding::Progressive); return;
        case 0xC3: unsupported("lossless JPEG (SOF3) is not supported");
        case 0xC5:
        case 0xC6:
        case 0xC7:
        case 0xDE:
        case 0xDF: unsupported("hierarchical JPEG is not supported");
        case 0xC9:
        case 0xCA:
        case 0xCB:
        case 0xCD:
        case 0xCE:
        case 0xCF:
            unsupported("arithmetic-coded JPEG (" + hex_marker(marker) +
                        ") is not supported; re-save it with Huffman coding");
        case 0xC4: huffman_tables(); return;
        case 0xDB: quantization_tables(); return;
        case 0xDD: restart_interval(); return;
        case 0xDA: scan(); return;
        case 0xCC: // DAC: conditioning for arithmetic coding, which no Huffman frame uses
        case 0xFE: // COM
            segment(marker);
            return;
        case 0xD8: invalid("a second SOI marker");
        case 0xDC: invalid("a DNL marker in a frame that declares its height");
        default: break;
        }
        if (marker >= 0xD0 && marker <= 0xD7) invalid("a restart marker outside a scan");
        if (marker >= 0xE0 && marker <= 0xEF) {
            application(marker);
            return;
        }
        if (marker >= 0xF0 && marker <= 0xFD) { // JPGn, reserved for extensions
            segment(marker);
            return;
        }
        invalid("the reserved marker " + hex_marker(marker));
    }

    void frame(int marker, JpegCoding coding) {
        if (have_frame_) invalid("a second frame header");
        const auto [body, size] = segment(marker);
        if (size < 6) invalid("a frame header shorter than 6 bytes");
        const int precision = body[0];
        const int height = be16(body + 1);
        const int width = be16(body + 3);
        const int count = body[5];
        if (size != 6 + 3 * static_cast<std::size_t>(count))
            invalid("a frame header whose length does not match its component count");
        if (precision != 8) {
            if (precision == 12 && coding != JpegCoding::Baseline)
                unsupported("12-bit samples are not supported");
            invalid("a sample precision of " + std::to_string(precision) + " bits");
        }
        if (height == 0) unsupported("a frame height deferred to a DNL marker is not supported");
        if (width == 0) invalid("a frame width of 0");
        if (count == 0) invalid("a frame without components");
        if (count == 2 || count > 4)
            unsupported(std::to_string(count) + "-component images are not supported");
        const std::uint64_t pixels =
            static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        if (pixels > max_pixels_) {
            // A legal picture refused by the caller's budget: neither damaged
            // nor unimplemented, simply bigger than was allowed.
            throw Error(cworks::validation_failed("JPEG: pixel count " + std::to_string(pixels) +
                                                  " exceeds limit " +
                                                  std::to_string(max_pixels_)));
        }

        out_.info.width = width;
        out_.info.height = height;
        out_.info.components = count;
        out_.info.coding = coding;
        for (int i = 0; i < count; ++i) {
            const std::uint8_t* spec = body + 6 + 3 * i;
            Component c;
            c.id = spec[0];
            c.h = spec[1] >> 4;
            c.v = spec[1] & 15;
            c.table = spec[2];
            if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4)
                invalid("a sampling factor outside 1..4");
            if (c.table > 3) invalid("a quantization table index above 3");
            for (const Component& other : out_.components)
                if (other.id == c.id) invalid("two components with the identifier " +
                                              std::to_string(c.id));
            out_.max_h = std::max(out_.max_h, c.h);
            out_.max_v = std::max(out_.max_v, c.v);
            out_.components.push_back(std::move(c));
        }
        mcus_across_ = (width + 8 * out_.max_h - 1) / (8 * out_.max_h);
        mcus_down_ = (height + 8 * out_.max_v - 1) / (8 * out_.max_v);
        for (Component& c : out_.components) {
            c.width = (width * c.h + out_.max_h - 1) / out_.max_h;
            c.height = (height * c.v + out_.max_v - 1) / out_.max_v;
            c.blocks_across = (c.width + 7) / 8;
            c.blocks_down = (c.height + 7) / 8;
            c.stride = mcus_across_ * c.h;
            c.rows = mcus_down_ * c.v;
            // At most 64 Ki blocks across and down each, so the product of
            // the three factors fits comfortably in 64 bits.
            c.coefficients.assign(static_cast<std::size_t>(c.stride) *
                                      static_cast<std::size_t>(c.rows) * 64u,
                                  0);
            c.precision.fill(-1);
        }
        have_frame_ = true;
    }

    void huffman_tables() {
        const auto [body, size] = segment(0xC4);
        std::size_t at = 0;
        if (size == 0) invalid("an empty DHT segment");
        while (at < size) {
            if (size - at < 17) invalid("a truncated Huffman table");
            const int kind = body[at] >> 4;
            const int index = body[at] & 15;
            if (kind > 1) invalid("a Huffman table class other than DC or AC");
            if (index > 3) invalid("a Huffman table index above 3");
            const std::uint8_t* counts = body + at + 1;
            std::size_t total = 0;
            for (int i = 0; i < 16; ++i) total += counts[i];
            if (total > 256) invalid("a Huffman table with more than 256 codes");
            if (size - at - 17 < total) invalid("a truncated Huffman table");
            HuffmanTable& table = kind == 0 ? dc_tables_[static_cast<std::size_t>(index)]
                                            : ac_tables_[static_cast<std::size_t>(index)];
            build_table(table, counts, body + at + 17, total, kind, index);
            at += 17 + total;
        }
    }

    void quantization_tables() {
        const auto [body, size] = segment(0xDB);
        std::size_t at = 0;
        if (size == 0) invalid("an empty DQT segment");
        while (at < size) {
            const int precision = body[at] >> 4;
            const int index = body[at] & 15;
            if (precision > 1) invalid("a quantization table precision other than 8 or 16 bits");
            if (index > 3) invalid("a quantization table index above 3");
            const std::size_t bytes = precision == 0 ? 64 : 128;
            if (size - at - 1 < bytes) invalid("a truncated quantization table");
            std::array<std::uint16_t, 64>& table = quantization_[static_cast<std::size_t>(index)];
            for (std::size_t k = 0; k < 64; ++k) {
                const std::uint16_t q = precision == 0
                                            ? body[at + 1 + k]
                                            : be16(body + at + 1 + 2 * k);
                if (q == 0) invalid("a quantization table entry of 0");
                table[kNaturalOrder[k]] = q;
            }
            quantization_defined_[static_cast<std::size_t>(index)] = true;
            at += 1 + bytes;
        }
    }

    void restart_interval() {
        const auto [body, size] = segment(0xDD);
        if (size != 2) invalid("a DRI segment whose length is not 4");
        restart_interval_ = be16(body);
    }

    void application(int marker) {
        const std::size_t start = position_ + 2;
        const std::pair<const std::uint8_t*, std::size_t> found = segment(marker);
        const std::uint8_t* const body = found.first;
        const std::size_t size = found.second;
        const auto starts_with = [body, size](std::string_view tag) {
            return size >= tag.size() && std::memcmp(body, tag.data(), tag.size()) == 0;
        };
        if (marker == 0xE0 && starts_with(std::string_view("JFIF\0", 5))) {
            jfif_ = true;
        } else if (marker == 0xE1 && !exif_seen_ && starts_with(std::string_view("Exif\0\0", 6))) {
            // The first EXIF segment is the picture's own; a later one is
            // commonly a copy carried by an editor.
            exif_seen_ = true;
            if (const auto orientation = exif_orientation(body, size, start))
                out_.info.orientation = orientation->value;
        } else if (marker == 0xE2 && starts_with(std::string_view("ICC_PROFILE\0", 12))) {
            if (size < 14) invalid("an ICC_PROFILE segment shorter than its header");
            out_.info.icc_profile_bytes += size - 14;
        } else if (marker == 0xEE && starts_with("Adobe")) {
            if (size < 12) invalid("an Adobe segment shorter than 12 bytes");
            adobe_ = true;
            adobe_transform_ = body[11];
            if (adobe_transform_ > 2)
                invalid("the undefined Adobe colour transform " +
                        std::to_string(adobe_transform_));
        }
    }

    void scan() {
        if (!have_frame_) invalid("a scan before the frame header");
        const auto [body, size] = segment(0xDA);
        if (size < 1) invalid("an empty scan header");
        const int count = body[0];
        if (count < 1 || count > 4) invalid("a scan of " + std::to_string(count) + " components");
        if (size != 4 + 2 * static_cast<std::size_t>(count))
            invalid("a scan header whose length does not match its component count");

        const bool progressive = out_.info.coding == JpegCoding::Progressive;
        Scan s;
        s.progressive = progressive;
        s.start = body[1 + 2 * count];
        s.end = body[2 + 2 * count];
        s.high = body[3 + 2 * count] >> 4;
        s.low = body[3 + 2 * count] & 15;

        std::size_t previous = 0;
        int blocks_per_mcu = 0;
        for (int i = 0; i < count; ++i) {
            const int id = body[1 + 2 * i];
            const int dc = body[2 + 2 * i] >> 4;
            const int ac = body[2 + 2 * i] & 15;
            std::size_t index = 0;
            while (index < out_.components.size() && out_.components[index].id != id) ++index;
            if (index == out_.components.size())
                invalid("a scan names the undefined component " + std::to_string(id));
            if (i > 0 && index <= previous)
                invalid("a scan lists its components out of frame order");
            previous = index;
            if (dc > 3 || ac > 3) invalid("a Huffman table index above 3");
            if (out_.info.coding == JpegCoding::Baseline && (dc > 1 || ac > 1))
                invalid("a baseline scan uses a Huffman table other than 0 or 1");
            ScanComponent part;
            part.component = &out_.components[index];
            part.dc = &dc_tables_[static_cast<std::size_t>(dc)];
            part.ac = &ac_tables_[static_cast<std::size_t>(ac)];
            blocks_per_mcu += part.component->h * part.component->v;
            s.parts.push_back(part);
        }
        if (count > 1 && blocks_per_mcu > 10) invalid("an MCU of more than 10 blocks");

        check_progression(s);
        const bool needs_dc = !progressive || (s.start == 0 && s.high == 0);
        const bool needs_ac = !progressive || s.start > 0;
        for (ScanComponent& part : s.parts) {
            if ((needs_dc && !part.dc->defined) || (needs_ac && !part.ac->defined))
                invalid("a scan uses a Huffman table that is not defined");
            latch_quantization(*part.component);
        }
        entropy_decode(s);
        have_scan_ = true;
    }

    /// B.2.3 and G.1.1.1: what the scan may code, and — for a progressive
    /// frame — that it continues each coefficient's progression exactly.
    void check_progression(const Scan& s) {
        if (!s.progressive) {
            if (s.start != 0 || s.end != 63 || s.high != 0 || s.low != 0)
                invalid("a sequential scan with spectral selection or successive approximation");
            for (const ScanComponent& part : s.parts) {
                if (part.component->precision[0] != -1)
                    invalid("component " + std::to_string(part.component->id) +
                            " appears in two sequential scans");
                part.component->precision.fill(0);
            }
            return;
        }
        if (s.end > 63 || s.start > s.end) invalid("a spectral selection outside 0..63");
        if (s.start == 0 && s.end != 0) invalid("a scan that mixes DC and AC coefficients");
        if (s.start > 0 && s.parts.size() != 1) invalid("an AC scan of more than one component");
        if (s.low > 13 || s.high > 13) invalid("a successive approximation beyond bit 13");
        if (s.high != 0 && s.high != s.low + 1)
            invalid("a refinement scan that does not refine by exactly one bit");
        for (const ScanComponent& part : s.parts) {
            Component& c = *part.component;
            if (s.start > 0 && c.precision[0] == -1)
                invalid("an AC scan of component " + std::to_string(c.id) +
                        " before its DC coefficients");
            for (int k = s.start; k <= s.end; ++k) {
                std::int8_t& p = c.precision[static_cast<std::size_t>(k)];
                if (s.high == 0 ? p != -1 : p != s.high)
                    invalid("a scan out of progression for component " + std::to_string(c.id));
                p = static_cast<std::int8_t>(s.low);
            }
        }
    }

    void latch_quantization(Component& c) {
        if (c.latched) return;
        const auto index = static_cast<std::size_t>(c.table);
        if (!quantization_defined_[index])
            invalid("component " + std::to_string(c.id) +
                    " uses a quantization table that is not defined");
        c.quantization = quantization_[index];
        if (out_.info.coding == JpegCoding::Baseline)
            for (std::uint16_t q : c.quantization)
                if (q > 255) invalid("a baseline frame with a 16-bit quantization table");
        c.latched = true;
    }

    void entropy_decode(Scan& s) {
        BitReader in(data_, size_, position_);
        const bool interleaved = s.parts.size() > 1;
        const Component& only = *s.parts.front().component;
        const int across = interleaved ? mcus_across_ : only.blocks_across;
        const int down = interleaved ? mcus_down_ : only.blocks_down;
        const std::int64_t total = static_cast<std::int64_t>(across) * down;
        std::int64_t interval = 0;
        for (std::int64_t mcu = 0; mcu < total; ++mcu) {
            if (restart_interval_ != 0 && mcu > 0 && mcu % restart_interval_ == 0) {
                end_interval(s);
                const int expected = static_cast<int>(interval & 7);
                position_ = in.finish();
                const int marker = next_marker();
                if (marker != 0xD0 + expected)
                    invalid("expected restart marker RST" + std::to_string(expected) +
                            ", found " + hex_marker(marker));
                ++interval;
                in.restart(position_);
                for (ScanComponent& part : s.parts) part.predictor = 0;
                s.end_of_band_run = 0;
            }
            const int x = static_cast<int>(mcu % across);
            const int y = static_cast<int>(mcu / across);
            if (x == 0) check_cancelled(cancellation_);
            if (!interleaved) {
                Component& c = *s.parts.front().component;
                std::int16_t* block = c.coefficients.data() +
                                      (static_cast<std::size_t>(y) * c.stride + x) * 64u;
                decode_block(in, s, s.parts.front(), block);
                continue;
            }
            for (ScanComponent& part : s.parts) {
                Component& c = *part.component;
                for (int v = 0; v < c.v; ++v) {
                    for (int h = 0; h < c.h; ++h) {
                        const std::size_t row = static_cast<std::size_t>(y * c.v + v);
                        const std::size_t column = static_cast<std::size_t>(x * c.h + h);
                        decode_block(in, s, part,
                                     c.coefficients.data() + (row * c.stride + column) * 64u);
                    }
                }
            }
        }
        end_interval(s);
        position_ = in.finish();
    }

    static void end_interval(const Scan& s) {
        if (s.end_of_band_run != 0) invalid("an end-of-band run past the end of its interval");
    }

    /// After EOI: the picture is complete, and its components mean something.
    void finish() {
        if (!have_frame_) invalid("the stream has no frame header");
        if (!have_scan_) invalid("the stream has no scan");
        for (const Component& c : out_.components)
            if (c.precision[0] == -1)
                invalid("component " + std::to_string(c.id) + " has no scan");
        out_.info.stream_length = position_;

        JpegInfo& info = out_.info;
        switch (info.components) {
        case 1:
            info.color_model = JpegColorModel::Gray;
            break;
        case 3:
            if (adobe_) {
                if (adobe_transform_ == 2)
                    invalid("the Adobe YCCK transform on a three-component image");
                info.color_model =
                    adobe_transform_ == 0 ? JpegColorModel::Rgb : JpegColorModel::YCbCr;
            } else if (!jfif_ && out_.components[0].id == 'R' && out_.components[1].id == 'G' &&
                       out_.components[2].id == 'B') {
                info.color_model = JpegColorModel::Rgb;
            } else {
                info.color_model = JpegColorModel::YCbCr;
            }
            break;
        default: // 4
            if (adobe_ && adobe_transform_ == 1)
                invalid("the Adobe YCbCr transform on a four-component image");
            info.color_model =
                adobe_ && adobe_transform_ == 2 ? JpegColorModel::Ycck : JpegColorModel::Cmyk;
            info.inverted_cmyk = adobe_;
            break;
        }
    }

    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t position_ = 0;
    std::uint64_t max_pixels_;
    const cworks::CancelToken* cancellation_;

    Coefficients out_;
    bool have_frame_ = false;
    bool have_scan_ = false;
    int mcus_across_ = 0;
    int mcus_down_ = 0;
    std::array<HuffmanTable, 4> dc_tables_{};
    std::array<HuffmanTable, 4> ac_tables_{};
    std::array<std::array<std::uint16_t, 64>, 4> quantization_{};
    std::array<bool, 4> quantization_defined_{};
    int restart_interval_ = 0;
    bool jfif_ = false;
    bool adobe_ = false;
    int adobe_transform_ = 0;
    bool exif_seen_ = false;
};

} // namespace

Coefficients read_coefficients(std::string_view bytes, std::uint64_t max_pixels,
                               const cworks::CancelToken* cancellation) {
    return Parser(bytes, max_pixels, cancellation).run();
}

std::optional<OrientationField> orientation_field(std::string_view bytes) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
    const std::size_t size = bytes.size();
    if (size < 2 || data[0] != 0xFF || data[1] != 0xD8) return std::nullopt;
    std::size_t at = 2;
    while (at + 4 <= size && data[at] == 0xFF) {
        while (at < size && data[at] == 0xFF) ++at;
        if (at + 3 > size) return std::nullopt;
        const int marker = data[at++];
        if (marker == 0xDA || marker == 0xD9) return std::nullopt; // no EXIF before the image
        const std::size_t length = be16(data + at);
        if (length < 2 || length > size - at) return std::nullopt;
        if (marker == 0xE1) {
            const std::uint8_t* body = data + at + 2;
            if (length - 2 >= 6 && std::memcmp(body, "Exif\0\0", 6) == 0) {
                const auto found = exif_orientation(body, length - 2, at + 2);
                if (!found) return std::nullopt;
                return found->field;
            }
        }
        at += length;
    }
    return std::nullopt;
}

} // namespace cplot::detail::jpeg
