# Axes and scales

A panel has an x and a y axis, `ax.x_axis()` and `ax.y_axis()`. Without
settings they fit the data.

```cpp
ax.x_axis().label("time").unit("s").range(0, 60);
ax.y_axis().label("speed").unit("m/s").tick_format("%.1f");
ax.y_axis().ticks({0, 2.5, 5}).grid(false);
```

The unit is written after the label, as `speed [m/s]`. A range that is given is
kept; one that is not has a little room around the data, and starts at zero for
bars.

## Ticks

`target_tick_count` asks for about so many ticks, `ticks` for exact places (one
outside the axis' range is left out), `minor_ticks` for small ones between them.
Labels have as many digits as it takes to tell neighbouring ticks apart: `2e+06`
stands for two million where the ticks are a million apart, and `1000001`,
`1000002` are written out where they are one apart.

### Number formats

`tick_format` and `value_format` take:

| Format | 1234.5 becomes |
|---|---|
| nothing | `1234.5` |
| `%.2f` | `1234.50` |
| `$%.0f` | `$1234` |
| `%.1f%%` | `1234.5%` |
| `%.2e` | `1.23e+03` |
| `{:.1f} km` | `1234.5 km` |
| `compact` | `1.23k` |

A format holds exactly one number. The conversions are `f`, `e`, `g` and `d`
(with `E`, `F`, `G`, `i`), widths go up to 64 and precisions up to 32. Any
other text, such as `%s` or `%*d`, is refused with an error that names the
problem. Formats never reach the C library, so a format that comes from a user
is safe.

`absolute_labels()` writes `108` at -108, for charts with positive values on
both sides of zero.

## Dates

`datetime()` reads the values as seconds since 1 January 1970, UTC, as in
[this chart](charts.md#scales-and-axes). Earlier dates are negative; the axis covers the
years -9999 to 9999. The ticks stand at whole minutes, hours, days, months or
years, and `tick_format` takes a `strftime` format such as `%d %b %Y`, with
English names on every machine. Milliseconds are the usual mistake; the error
for a date outside the range says so.

## Logarithmic axes

```cpp
figure.subplots(1, 2);
figure.axes(0, 0).line(x, gain);
figure.axes(0, 0).y_axis().log10();                   // log2() and ln() too
figure.axes(0, 1).line(x, balance);
figure.axes(0, 1).y_axis().symlog().linthresh(10.0);  // linear from -10 to 10
```

`log10`, `log2` and `ln` follow one rule: zero and negative values have no
place on the axis, and a chart that has one is refused. It would otherwise show
a point where there is none. To leave such values out, pass `NaN` for them; to
show them, use `symlog`, which is linear near zero and logarithmic on both
sides of it.

Bars on a logarithmic axis start at the lower end of the axis, since there is
no zero.

## Your own scale

```cpp
cplot::register_scale("root", {[](double value) { return std::sqrt(value); },
                               [](double place) { return place * place; }});
cplot::Figure figure;
figure.axes().line({0, 1, 4, 9}, {0, 1, 2, 3});
figure.axes().x_axis().custom_scale("root");
```

The two functions must undo each other and rise, or fall, over the whole axis.
Register scales at start-up, before other threads draw.

## Categories

```cpp
ax.x_axis().categories({"low", "middle", "high"});
ax.bar({"high", "low"}, {9, 2}).label("north");  // bars at "high" and "low"
ax.bar({"low", "high"}, {3, 8}).label("south");  // the same two places
```

A category axis is a list of names, and every series finds its places by name.
Without `categories` the names are listed as the series bring them. A name that
a series repeats gets a place for each time, so the days of two weeks can be
labelled Mon to Sun twice. `reverse()` turns the order around.

A line or points at numbers can be drawn over categories: the first place is
centred at 0.5, the second at 1.5.

## A second axis

`on_y2()` moves a series to an axis on the right, `on_x2()` to one at the top.
`ax.y2_axis()` and `ax.x2_axis()` have the same settings as the others.
[An example](charts.md#scales-and-axes) is on the charts page.

## Several panels

`figure.subplots(rows, columns)` divides the figure, and `figure.axes(row,
column)` is one panel, counted from 0 at the top left. Each panel has its own
axes unless they are shared:

```cpp
cplot::Figure figure;
figure.subplots(2, 1);
figure.axes(0, 0).line({0, 1, 2}, {3, 5, 4});
figure.axes(1, 0).line({1, 2, 3}, {30, 10, 20});
figure.x_extent(cplot::ExtentPolicy::Union);  // one x axis, 0 to 3, for both
```

`ExtentPolicy::Pinned` with a range does the same with a fixed range. Shared
axes show their labels once, below or beside the panels.
