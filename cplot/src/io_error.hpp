// ckplots cplot — one place where cplot decides what a failed file access means
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Not installed. cplot opens files from four translation units (figure, png,
// the C API, and the CLI). Without one home for this decision each would
// answer the same question its own way, which is how a library ends up with
// several vocabularies for one fact.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

#include <cworks/app_error.hpp>

#include "cplot/error.hpp"

namespace cplot::detail {

/// The refusal for a read whose file would not open. Only the site knows
/// whether the path is absent or merely unreadable, and the two want opposite
/// answers from a frontend — a chooser for the first, a retry for the second —
/// so the distinction is drawn here rather than flattened into one message.
/// `summary` keeps each caller's own wording.
[[noreturn]] inline void fail_open_for_reading(const std::string& path,
                                               std::string summary) {
    cworks::AppError e = std::filesystem::exists(path)
                             ? cworks::io_failed(path, "the file could not be opened for reading")
                             : cworks::file_not_found(path);
    e.summary = std::move(summary);
    throw Error(std::move(e));
}

/// The refusal for a file access that failed once the path was no longer in
/// question: a write that would not open or did not complete, or a read that
/// died after the open succeeded. Always Io — there is nothing left to tell
/// apart, and a retry is the whole recovery.
[[noreturn]] inline void fail_io(const std::string& path, std::string summary,
                                 std::string detail) {
    cworks::AppError e = cworks::io_failed(path, std::move(detail));
    e.summary = std::move(summary);
    throw Error(std::move(e));
}

/// The bytes of a picture file, refused unread when the file is larger than
/// any picture within `max_pixels` could be: 8 bytes a pixel and 64 MiB of
/// metadata. `what` names the file in messages ("PNG", "picture").
/// Implemented in picture.cpp; read_png() and read_picture() share it.
std::string read_picture_file(const std::string& path, std::uint64_t max_pixels,
                              const std::string& what);

} // namespace cplot::detail
