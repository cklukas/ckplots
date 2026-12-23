// ckplots cdiagram — the icons of architecture diagrams
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the five icons Mermaid's architecture diagrams have built in —
// cloud, database, disk, internet and server — drawn from lines and curves.
// Any other name belongs to an icon pack a web page would load; a picture
// cannot, so it shows a neutral placeholder and the builder says so.
#pragma once

#include <string_view>

#include "canvas.hpp"

namespace cdiagram::detail {

/// Whether `name` is one of the built-in icons.
bool is_architecture_icon(std::string_view name);

/// Draw the icon `name`, or the placeholder for a name that is not built in,
/// inside a square of side `size` around `center`. `ink` is the colour of its
/// lines, `body` the one its areas are filled with.
void draw_architecture_icon(Canvas& canvas, std::string_view name, Point center, double size,
                            Color ink, Color body);

} // namespace cdiagram::detail
