# Changes

## Unreleased

- New `QuiverSeries` (`Axes::quiver`): a vector field, with arrows whose length
  shows the size of the vector or is the same everywhere, or plain dashes for a
  slope field.
- New `ColorGridSeries` (`Axes::color_grid`): a grid of cells in given colours
  on numeric axes, for example the domain colouring of a complex function.
  Neighbouring cells show no seam in any output format.
- `draw_series()` draws series into a frame the caller has laid out, for
  programs that own their axes. `clip_polyline()` cuts a line at a rectangle.
  Both are in `cplot/draw.hpp`.

## 0.1.2 — 2026-12-22

- Point labels are placed together instead of one after the other: a label
  without a free place makes its neighbours move over, and labels then change
  places wherever that shortens connectors. Crowded scatter charts keep labels
  they used to leave out.
- More places for a label: 32 directions around the point instead of 24, more
  distances, and positions beside the point shifted a little up or down, or
  above and below it with the text's end over the point.
- Connector lines may be longer: `config.xyChart.pointLabels.maxDistance`
  (`PointLabelLayout::max_distance`) is 160 px by default, 72 before. Long ones
  are used only where nothing shorter is free.
- A connector may cross a data line when a label would be left out otherwise;
  before, such labels were dropped. Labels keep clear of a line's full width.
- `width: 7` series option (Mermaid `{width: 7}`) sets a line's width in pixels.
- `Axis::grid_dash()` and Mermaid `yAxis: gridStyle: dotted` (or `dashed`; also
  for `xAxis`) draw the gridlines of one axis dotted or dashed.
- A label keeps away from other points where it can, no connector is drawn as
  a short dash beside the text, and where two markers overlap, a connector
  leaves its point on the side away from the other one.
- Fix an MSVC warning (C4189) in the label layout.

## 0.1.1 — 2026-12-14

- Point labels now avoid data-line strokes as a hard constraint (no label sits
  on top of a data/Pareto line, and no data line separates a dot from its
  label).
- Added short non-crossing grey connector lines for diagonal and above/below
  adjacent placements, tighter horizontal-slide fallback for narrow corridors,
  and preference for connector-free left/right slots when clear.
- Added `bold: true` series option (`SeriesBase::bold()` and Mermaid `{bold: true}`),
  rendering both the series' point labels and its legend entry in bold.

## 0.1.0 — 2026-12-14

- First release as a library of its own: the diagram parsers and layout, the
  chart engine with its scene model and SVG writer, and the base they share.
- XY chart extensions: scatter series, (x, y) point lists, point labels placed
  clear of markers and each other (`!` keeps a label), automatic farther-out
  label placement with non-crossing leader lines (on by default in a subtle
  theme-aware grey, configurable via `config.xyChart.pointLabels`), series
  options (marker, colour, staircase), logarithmic axes, a legend of titled
  series, and a subtitle.
- `heatmap-beta`: a table of values coloured by value, with failed and empty
  cells, a prefix column, a summary column, row groups, a subtitle and a
  colour legend; YlGnBu by default.
- Extension points: diagram types (`cdiagram::register_diagram_type`), SVG
  font embedding and PNG encoding (`cplot::set_svg_font_embedder`,
  `cplot::set_svg_pixel_encoder`), and tables of any type as chart data
  (`cplot::table_traits`).
- A chart error is thrown after its `catch` handler has finished, never from
  inside it (`render_chart`, `heatmap`): throwing from within the handler
  crashed the Windows C++ runtime (MSVC 19.52, clang-cl AddressSanitizer).
- Input bounds: a numeric range in the source is refused as invalid input
  (ValidationFailed) before any geometry is built, instead of running for
  minutes. Packet bit positions stop at 65535, `bitsPerRow` lies between 1
  and 1024 (it was clamped to at least 1 before) and a packet has at most 1024
  rows; block `columns` and spans stop at 1024; Gantt dates lie in the years
  1 to 9999 and a chart spans at most 3650 days; the layered graph layout
  takes at most 1024 nodes, 4096 edges, 128 clusters and 16384 routing
  points. `packet-beta` with `0-2147483647` and a Gantt task of
  `100000000000d` did not finish before. A separate CTest entry with a short
  timeout (`ckplots_bounds`) covers each bound.
- Windows: number parsing uses the Microsoft C runtime's `_create_locale` and
  `_strtod_l` again; the POSIX `newlocale`/`strtod_l` path it had fallen back
  to does not compile with MSVC. `strtod_c` falls back to `strtod` when the
  "C" locale cannot be created, as it does on POSIX. The tests build under
  MSVC with warnings as errors.
- CI: an optional `windows-build-test` job builds with MSVC and Ninja,
  warnings as errors, and runs the test suite on a Windows runner.
- Tests: `MICROTEST_TRACE=1` names each test case before it runs; CTest sets it.
