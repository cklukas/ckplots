# ckplots

Deterministic charts and Mermaid-compatible diagrams, rendered to SVG, in a
C++20 library that needs nothing but the standard library.

- **Diagrams**: parsers and layout for 24 diagram types written in Mermaid
  syntax: flowchart, sequence, class, state, entity-relationship, requirement,
  C4, mindmap, ZenUML, pie, XY chart, radar, quadrant, Gantt, timeline, user
  journey, kanban, Sankey, treemap, packet, block, architecture, git graph,
  and a table heatmap. [Mermaid support](docs/mermaid-support.md) lists what is
  read of each type. The XY chart and the heatmap carry extensions Mermaid's
  own renderers do not have (see [the syntax extensions](docs/syntax-extensions.md)).
- **Charts**: a figure and axes model with line, scatter, bar, area, step,
  histogram, box, violin, heatmap, contour, vector field, colour grid, pie,
  radar, polar, OHLC, waterfall, funnel and more series, structured charts
  (Sankey, treemap, quadrant, calendar, gauge, table heatmap), log and symlog
  scales, legends, colour scales and collision-free point labels.
- **Output**: a scene graph and a standalone SVG writer.
- **Deterministic**: the same input gives the same bytes on every platform.
  Text is measured with compiled-in font metrics, floating point is compiled
  without contraction, and the elementary functions come from the library's
  own kernels rather than the host's `libm`.

## Build

ckplots needs CMake 3.20 or later and a C++20 compiler (GCC, Clang or
MSVC); it has no other dependencies.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix /usr/local
```

Options: `CKPLOTS_BUILD_TESTS` (the test suite, on for a top-level build),
`CKPLOTS_WARNINGS_AS_ERRORS`, `CKPLOTS_INSTALL` (install and export rules).

Use it from another CMake project either way:

```cmake
add_subdirectory(ckplots)              # or: find_package(ckplots REQUIRED)
target_link_libraries(app PRIVATE ckplots::ckplots)
```

The targets are `ckplots::base` (errors, diagnostics, limits, text, YAML,
formatting, base64, cancellation and the deterministic maths),
`ckplots::cplot` (scene, text metrics, SVG, charts) and `ckplots::cdiagram`
(diagrams); `ckplots::ckplots` links all three.

## Use

```cpp
#include <cdiagram/render.hpp>
#include <cplot/svg.hpp>

cdiagram::RenderOptions options;
options.mode = cdiagram::ThemeMode::Dark;      // Light, Dark or Grayscale
const cplot::Scene scene = cdiagram::render(R"(pie title Pets
    "Dogs" : 5
    "Cats" : 3)", options);
const std::string svg = cplot::SvgRenderer().render(scene);
```

`cdiagram::render` throws `cdiagram::Error` for a source it cannot draw, with
a structured error that carries the line and a source span for a caret.
`cdiagram::check` reports every problem as a diagnostic without throwing, and
`RenderOptions::diagnostics` collects warnings about constructs that were
recognised but not drawn.

Charts are built directly:

```cpp
#include <cplot/figure.hpp>

cplot::Figure figure;
auto& ax = figure.axes();
ax.scatter({1.0, 2.0, 3.0}, {2.0, 4.0, 3.0})
    .point_labels(std::vector<std::string>{"a", "b", "c"});
ax.x_axis().log10();
const std::string svg = figure.to_svg();
```

A table of your own becomes chart data by specializing `cplot::table_traits`
for its type; the `Axes` overloads that take a table and column names then
accept it (`ax.line(table, "time", "value")`).

## Namespaces

The code keeps the namespaces its parts were written under: `cdiagram` for
the diagrams, `cplot` for charts and scenes, and `cworks` for the base
(errors, diagnostics, limits, text, YAML, formatting). The deterministic
elementary functions are in `ckplots::math`.

## Extension points

A host application adds to the library without changing it:

- `cdiagram::register_diagram_type` adds a diagram type of its own, which
  then classifies, appears in `cdiagram::catalogue()` and renders through
  `cdiagram::render` like a built-in type. Its options travel in
  `RenderOptions::extension_options`; a type that declares their C++ type
  (`DiagramExtension::options_type`) has `render` refuse them for every
  other diagram type, with a message that names it.
- `cplot::register_theme` and `cplot::register_scale` add themes and axis
  scales by name.
- `cplot::set_svg_font_embedder` and `cplot::set_svg_pixel_encoder` supply
  font embedding and PNG encoding for SVG output. Without them, SVG text
  names its font family and the viewer's fonts set it, and a scene holding a
  pixel picture is refused; JPEG pictures are written as they are.

## Maths

ckplots carries the small set of correctly rounded elementary functions it
needs (`exp`, `log`, `pow`, `hypot`, degree trigonometry) in `ckplots::math`.
They were copied from the author's own numerical library, whose files and
revision each source records, and they give the same results bit for bit on
every platform. An application that has a maths library of its own keeps it;
ckplots's copy is private to the charts.

## Licence

MIT, see [LICENSE](LICENSE).
