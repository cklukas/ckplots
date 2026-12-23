// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The whole chart library in one include.
//
//   cplot::Figure figure;
//   figure.axes().bar({"a", "b"}, {1.0, 2.0});
//   figure.save_svg("chart.svg");
//
// Errors: every refusal is a cplot::Error (a cworks::Error) that says what was
// wrong. Nothing is drawn in part, and no input is undefined behaviour.
//
// Threads. An object belongs to one thread at a time, as with the standard
// containers: build a Figure, or change it, from one thread. Its const members
// (build_scene, to_svg, save_svg) may run at the same time from any number of
// threads, on one figure or on several, and give the same bytes each time.
//
// Three things are shared by the whole process: the themes and scales added by
// name (<cplot/registry.hpp>), and the font embedder and pixel encoder of the
// SVG writer (<cplot/svg.hpp>). They are guarded by locks, so using and changing
// them from several threads is safe. But a figure looks a name up when it is
// drawn, so one that is replaced meanwhile gives some drawings the old meaning
// and some the new: register at start-up. What is registered is called from
// every thread that draws and must allow that.
//
// The library reads no environment variable and no file, except the file a
// save_svg call names, and writes to nothing else but standard error, where a
// figure that passes a soft limit says so once (see <cplot/limits.hpp>).
#pragma once

#include "axes.hpp"
#include "axis.hpp"
#include "color.hpp"
#include "colormap.hpp"
#include "compose.hpp"
#include "draw.hpp"
#include "error.hpp"
#include "extent_policy.hpp"
#include "figure.hpp"
#include "limits.hpp"
#include "preset.hpp"
#include "registry.hpp"
#include "scale.hpp"
#include "scene.hpp"
#include "series.hpp"
#include "stats.hpp"
#include "structured_charts.hpp"
#include "svg.hpp"
#include "text.hpp"
#include "theme.hpp"
#include "ticks.hpp"
#include "units.hpp"
