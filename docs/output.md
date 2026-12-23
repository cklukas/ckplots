# Output

`figure.to_svg()` returns the picture as text and `figure.save_svg(path)` writes
it to a file. The SVG stands alone: no script, no style sheet, nothing to load.
Text stays text, so it can be searched, copied and read aloud.

## Size

`figure.size(440, 300)` is in CSS pixels. For print, give real lengths:

```cpp
using namespace cplot::units;
cplot::Figure figure;
figure.size(85_mm, 60_mm);
```

## Several pictures in one page

A picture in an `<img>` is separate from the page. When the SVG text is put
into the page itself, its ids become ids of the page, so give each picture a
prefix:

```cpp
cplot::SvgRenderer::Options options;
options.id_prefix = "chart1-";  // another one for every picture of the page
const std::string svg = cplot::SvgRenderer(options).render(figure.build_scene());
```

`compose_grid` puts several scenes into one picture.

## Fonts

A picture names a font family; the viewer's font draws the text. The library
measures text with the widths of Helvetica, whatever family is named, so the
layout does not depend on the fonts of the machine. Arial and Liberation Sans
have the same widths; a much wider font needs more room than was measured.
`embed_fonts` puts the fonts into the file. That needs a function from the
program that finds and shortens the font files, see `set_svg_font_embedder`.

## The scene

`figure.build_scene()` returns the picture as a tree of lines, rectangles,
circles and texts with their coordinates. `SvgRenderer` turns a scene into SVG.
Another format, a canvas or a test needs only the scene.

### Clickable marks

A mark can carry a number of yours. The scene tells where it was drawn:

```cpp
cplot::Figure figure;
figure.axes().bar({"a", "b"}, {1, 2}).hit_id(7);
for (const cplot::HitRegion& region : cplot::collect_hit_regions(figure.build_scene()))
    std::cout << region.id << " at " << region.bbox.x << ", " << region.bbox.y << "\n";
```

`collect_tooltips` lists the texts a chart has no room for and shows under the
pointer, with the place of each. An SVG file has them by itself, as titles.

### A series in your own frame

A program that draws its own axes can still have a series drawn as every chart
draws it:

```cpp
const cplot::RectF plot{40, 20, 300, 200};
cplot::Scale x = cplot::Scale::linear(0, 10), y = cplot::Scale::linear(-1, 1);
x.set_pixel_range(plot.x, plot.x + plot.w);
y.set_pixel_range(plot.y + plot.h, plot.y);  // up is a smaller y
std::vector<double> at, wave;
for (int i = 0; i <= 100; ++i) {
    at.push_back(i / 10.0);
    wave.push_back((i % 20 - 10) / 10.0);
}
const cplot::LineSeries series(at, wave);
cplot::Scene scene;
scene.width = 360;
scene.height = 240;
scene.root.add(cplot::draw_series(series, x, y, plot, cplot::Theme::print()));
const std::string svg = cplot::SvgRenderer().render(scene);
```

Everything is cut at the frame. The scales must have a place for every value;
`draw_series` refuses the series otherwise.

## The same bytes everywhere

The same program gives the same file on Linux, macOS and Windows, on x86 and
Arm, with every supported compiler. Pictures can therefore be committed and
compared: a difference is a change. To make this true the library brings its
own logarithms, number printing, calendar and text measures, and is compiled
without fused multiply-add. No time stamp and no random id is written.

A new version of ckplots can draw a chart differently.
