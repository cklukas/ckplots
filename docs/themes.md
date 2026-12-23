# Themes

A theme holds the colours, the fonts and the line widths of a figure.

| Theme | For |
|---|---|
| `Theme::print()` | the default: white plot area, calm colours |
| `Theme::paper()` | a serif font and a light grid, for publications |
| `Theme::dark()` | a dark page |
| `Theme::presentation()` | larger text and stronger lines |
| `Theme::monochrome()` | greys only |
| `Theme::high_contrast()` | the strongest contrast |
| `Theme::terminal()` | pictures shown in a terminal |

A theme is a value: take one and change it.

```cpp
cplot::Theme theme = cplot::Theme::print();
theme.font_family("Georgia, serif").base_font_size(13);
theme.palette = {cplot::Color::rgb(0x1B7F79), cplot::Color::rgb(0xF2A541)};
cplot::Figure figure;
figure.theme(theme);
```

`figure.preset("thesis")` sets a size and a theme together; `cplot::presets()`
lists the presets.

`register_theme("house", ...)` gives your theme a name, and
`theme_by_name("house")` finds it. Register themes at start-up, before other
threads draw.

## Light and dark

An SVG file cannot follow the colours of the page it stands on. Draw it twice
and let the page choose:

```cpp
const auto draw = [](const cplot::Theme& theme, const std::string& path) {
    cplot::Figure figure;
    figure.theme(theme);
    figure.axes().bar({"a", "b"}, {1, 2});
    figure.save_svg(path);
};
draw(cplot::Theme::print(), "chart-light.svg");
draw(cplot::Theme::dark(), "chart-dark.svg");
```

```html
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="chart-dark.svg">
  <img alt="What the chart shows" src="chart-light.svg">
</picture>
```

The background outside the plot area is transparent in most themes;
`theme.page_background` fills it.

## Text on coloured areas

Text on a bar, a slice, a cell or a tile is the theme's own light or dark
colour when that is readable there, and black or white when it is not. Readable
means a contrast of at least 4.5 to 1, as the accessibility guidelines (WCAG 2)
ask for text of this size. It holds for every theme and for colours of your
own. The same function is there for your own drawings:

```cpp
const cplot::Color fill = cplot::Color::rgb(0x1B7F79);
const cplot::Color ink = theme.text_on(fill);  // contrast 4.5:1 or better
```

## Colour maps

Heatmaps, contours and coloured points map numbers to colours. `Viridis`,
`Cividis`, `Magma`, `Plasma`, `Blues`, `Reds`, `Greys` and `YlGnBu` run from low
to high; `RedBlue` has a middle, set with `color_midpoint(0)`.
`color_range(lo, hi)` fixes the ends and `reverse_colormap()` turns the map
around. All but `RedBlue` also work in grey print.
