# Changes

## Unreleased

- Every document the YAML writer produces reads back as what was written. Before,
  some did not: a text that starts or ends with a double quote in a one-line
  list, a text that starts with `{`, a list as an item of a list. A key may hold
  a line break or both kinds of quotes; that was refused.
- The YAML reader takes an apostrophe in a word for what it is. `[it's, new]` was
  refused, `title: it's new # draft` kept the comment, and `don't: 1` had no key.
- `''` inside single quotes is one apostrophe. It was read as two.
- `"a" + "b"` without quotes around it stays as written. It was read as
  `a" + "b`.
- A list may start on the line of its item (`- - a`), and the keys of an item may
  stand any number of blanks behind the dash.
- Text that goes on behind a closing quote (`'it's new'`) and a bracket that
  closes a list too early (`[a] b]`, `[a]+[b]`) are reported with their line and
  what to write instead.
- `DrawnRegion::line` is the line of the statement that drew a part of a diagram.
  An application that reads the source its own way finds the part with it, also
  where the two count differently. A part that several statements may speak of, a
  flowchart's node or a class, has its name and no line.

## 0.2.1 — 2026-12-24

- The room beside a colour bar follows the width of its numbers. Long ones were
  cut off at the edge of the picture.
- The labels of points keep off a trend line, too.
- A legend inside the plot wraps its labels only when it would take more than
  half of the panel's width.
- A legend entry cut short with "…" is named in `Scene::unplaced_labels` and in
  the description.
- The regions of a ZenUML diagram carry the kinds of a sequence diagram
  (since 0.2.0).
- Large Sankey diagrams are quick to draw: twice the flows take twice as long,
  not four times. 10,000 flows into one node took 8 seconds and take less than a
  tenth of one.
- A Sankey diagram with more nodes than there is room for names shows more of
  them. The largest nodes have their names, as before; of equal ones those that
  can stay beside their node. Diagrams with room for all names look the same.

## 0.2.0 — 2026-12-23

### Mermaid diagrams

Every diagram type follows the syntax Mermaid documents. What has no effect, or
is written differently than Mermaid allows, is reported with its line instead of
being dropped in silence. [Mermaid support](docs/mermaid-support.md) lists it
type by type.

- **Flowcharts:** `A & B --> C & D`, several statements on a line, names with
  hyphens, dots or any script, link ids and lengths, `@{ }` properties, and all
  shapes of Mermaid's table. A subgraph may have its own `direction`.
- **State diagrams:** composite states are frames of their own, nested to any
  depth; concurrent regions, forks, joins, choices and notes are drawn.
- **Class and ER diagrams:** namespaces, notes, generics, labels at both ends,
  self-relations, attribute keys and comments. Lines run straight through the
  marks at their ends.
- **Architecture diagrams** show the connections of the source and no others.
  Lines run at right angles around services, and crossings are visible. Icons
  other than the five built-in ones get a placeholder and a warning.
- **Block diagrams:** nested blocks, widths, `columns auto`, spaces, all shapes,
  block arrows, styles and classes.
- **C4 diagrams:** all five kinds, all elements, boundaries and relations,
  parameters by name, and the `Update…` statements.
- **Gantt charts:** end dates, `until`, several `after`, every duration unit and
  date format, `excludes`, `includes`, `weekend`, `tickInterval`, `vert`, links
  and compact mode. A task may refer to a later one; unknown ids and circular
  dependencies are errors. The limit of 3,650 days is gone.
- **Sequence diagrams, ZenUML, Git graphs, timelines, journeys, mind maps, kanban,
  requirement and packet diagrams** read their whole documented syntax as well.
- **Sankey:** `linkColor: gradient` is one smooth gradient, without stripes.

### Layout

- Lines meet boxes in the middle of their side and keep apart from each other.
  They no longer run through boxes, labels or the titles of frames, and no
  arrowhead covers another.
- A diagram of up to 64 KiB takes about a second and 200 MB at most, or it is
  refused with the type, the line and the limit. Some small inputs, for example
  nested subgraphs, a class given to thousands of nodes, or `maxDistance: 1e300`,
  took minutes or gigabytes. [The limits](docs/mermaid-support.md#limits).
- Pictures with many long connections take about half the memory.
- A link that could run a script (`javascript:`, `data:`) is left out and reported.

### Charts

- A name belongs to the mark it is nearest to, in quadrant, scatter, bubble and
  line charts, pies and Sankey diagrams: beside it, or with a short connector. A
  name without room is left out and reported.
- A crowd of names takes 0.7 s at most instead of 2 s, and fewer names are left
  out. Some connectors are longer for it.
- Values in bars, stacks and cells, and names on a crowded axis, no longer lie on
  each other.
- Numbers are written out for readers: 100000 instead of 1e+05.
- Radar charts end at a ring, so no value stands outside.
- **Treemaps:** names get smaller before they are left out, and a tile without
  its name shows it under the pointer. `width`, `height`, `padding`,
  `diagramPadding`, `nodeWidth`, `nodeHeight`, `borderWidth`, `labelFontSize` and
  `valueFontSize` have an effect.
- The entries a legend has no room for are reported by name.
- A table of equal values has a colour scale with readable ticks, also for very
  large values.
- A line thinned by `downsample()` counts and marks only the points it draws.
- **Changed:** a heat map in which every value is missing is refused, like other
  charts without data. It was an empty grid.
- Text is readable on every coloured area, in every theme.

### Library

- Pictures are the same, byte for byte, on macOS, Linux and Windows.
- `render()` throws `cdiagram::Error` and nothing else, and `check()` never throws.
- A scene has tooltips (`collect_tooltips()`), which the SVG writer puts out as
  titles. `TreemapChart` has `gap`, `margin`, `border_width`, `label_size` and
  `caption_size`.
- `PolygonItem::gradient` fills a polygon with a colour gradient. A backend without
  gradients paints `style.fill`.
- **Changed:** in architecture, block and C4 diagrams the key of a `DrawnRegion` is
  the id of the element, and `#n` is the nth connection. `#n` used to count the
  elements.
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
