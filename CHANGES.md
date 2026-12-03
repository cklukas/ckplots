# Changes

## 0.1.0 — unreleased

- First release as a library of its own: the diagram parsers and layout, the
  chart engine with its scene model and SVG writer, and the base they share.
- XY chart extensions: scatter series, (x, y) point lists, point labels placed
  clear of markers and each other (`!` keeps a label), series options
  (marker, colour, staircase), logarithmic axes, a legend of titled series,
  and a subtitle.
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
- Tests: `MICROTEST_TRACE=1` names each test case before it runs; CTest sets it.
