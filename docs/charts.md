# Charts

Every chart starts with a figure and its axes. A series is added by a function
of the axes and configured by chained calls:

```cpp
#include <cplot/cplot.hpp>
```

```cpp
cplot::Figure figure;
figure.size(440, 300);
cplot::Axes& ax = figure.axes();
ax.title("Rainfall").y_label("mm");
ax.bar({"Q1", "Q2"}, {182, 210}).label("coast");
figure.save_svg("rainfall.svg");
```

The code below is the part between the axes and `save_svg`, taken from
[examples/gallery.cpp](../examples/gallery.cpp), the program that draws every
picture on this page. All values are made up.

Several series share one set of axes: they stack, stand beside each other or
lie on top of each other, in the order they were added. What makes no sense
together, such as a pie and a line, is refused with an error.

## Lines

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/line-dark.svg">
  <img alt="Two lines with marks and a legend below" src="images/line-light.svg">
</picture>

```cpp
const std::vector<double> hour{0, 3, 6, 9, 12, 15, 18, 21, 24};
Axes& ax = figure.axes();
ax.title("Temperature over a day").x_label("hour").y_label("temperature").legend(LegendPosition::Bottom);
ax.y_axis().unit("\u00B0C");
ax.line(hour, std::vector<double>{11, 9, 10, 15, 20, 23, 21, 16, 12}).label("valley").marker(Marker::Circle);
ax.line(hour, std::vector<double>{6, 5, 5, 8, 12, 14, 12, 9, 7}).label("ridge").dash("6 4");
```

`marker` puts a mark on every value, `dash` takes an SVG dash pattern, `smooth`
draws a curve through the points. A missing value (`NaN`) breaks the line;
`missing(MissingPolicy::Interpolate)` bridges it, and the other policies drop
it, take it as zero or refuse it. `downsample(n)` thins a line with very many
points to `n`, at least 3, that keep its shape.

A line can also run over names instead of numbers: `ax.line({"a", "b"}, {1, 2})`.

### Steps

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/step-dark.svg">
  <img alt="A line in steps" src="images/step-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Machines in use").x_label("hour");
ax.step(sequence(0, 1, 10), std::vector<double>{1, 1, 3, 4, 4, 2, 5, 5, 3, 1}).marker(Marker::Circle);
```

### Error bars and bands

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/error-bars-dark.svg">
  <img alt="A line with error bars and a line with a band" src="images/error-bars-light.svg">
</picture>

```cpp
const std::vector<double> dose{1, 2, 3, 4, 5};
Axes& ax = figure.axes();
ax.title("Response").x_label("dose").y_label("signal").legend(LegendPosition::BottomRight);
ax.line(dose, std::vector<double>{1.1, 2.3, 2.9, 4.2, 4.6})
    .y_error(std::vector<double>{0.2, 0.3, 0.25, 0.4, 0.3})
    .label("measured");
ax.line(dose, std::vector<double>{1.0, 1.9, 2.8, 3.7, 4.6})
    .band(std::vector<double>{0.7, 1.5, 2.3, 3.1, 3.9}, std::vector<double>{1.3, 2.3, 3.3, 4.3, 5.3})
    .label("model");
```

`y_error` and `x_error` take one amount per point, a lower and an upper one, or
a rule such as `ErrorData::percentage(5)`. `error_display(ErrorDisplay::Band)`
shows the same amounts as a band. Whiskers have the colour of the series, on
bars that of the text, and `error_color` sets another.

### Areas

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/area-dark.svg">
  <img alt="Two stacked areas" src="images/area-light.svg">
</picture>

```cpp
const std::vector<double> week = sequence(1, 1, 8);
Axes& ax = figure.axes();
ax.title("Visitors").x_label("week").legend(LegendPosition::Bottom);
ax.area(week, std::vector<double>{3, 4, 6, 5, 7, 9, 8, 10}).stacked().label("museum");
ax.area(week, std::vector<double>{2, 2, 3, 5, 6, 6, 7, 9}).stacked().label("garden");
```

`percent_stacked` shows shares of the total instead. `fill_alpha` and
`baseline` change the filling.

## Points

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/scatter-dark.svg">
  <img alt="A cloud of points with a fitted line" src="images/scatter-light.svg">
</picture>

```cpp
const std::vector<double> length = sample(60, 40, 9, 7);
std::vector<double> weight = sample(60, 0, 3, 99);
for (std::size_t i = 0; i < length.size(); ++i) weight[i] += 0.8 * length[i] - 6;
Axes& ax = figure.axes();
ax.title("Length and weight").x_label("length in cm").y_label("weight in g");
ax.scatter(length, weight).trendline(FitKind::Linear).label("samples").trend_label();
```

`trendline` fits a line, an exponential or a polynomial; the fit can appear in
the legend with its equation. `color_by` colours each point by a value of its
own and adds a colour bar.

### Labels on points

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/point-labels-dark.svg">
  <img alt="Named points on a logarithmic axis" src="images/point-labels-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Speed and memory").x_label("memory in MB").y_label("requests per second");
ax.scatter({2, 5, 6, 30, 34, 140, 700}, {90, 320, 300, 900, 870, 1500, 1650})
    .point_labels({"tiny", "small", "small, old", "medium", "medium, old", "large", "huge"});
ax.x_axis().log10();
```

Labels are placed together, clear of the marks, of the lines and of each other;
see [Labels](labels.md).

### Bubbles

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/bubble-dark.svg">
  <img alt="Five named bubbles of different size" src="images/bubble-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Towns").x_label("distance in km").y_label("rent");
ax.bubble({4, 9, 15, 22, 31}, {14.5, 12.0, 11.2, 9.0, 7.5}, {60, 22, 35, 12, 8})
    .point_labels({"Ash", "Birch", "Cedar", "Elm", "Fir"});
```

The area of a bubble stands for its value, which is how people read it;
`size_scale(BubbleScale::Radius)` uses the radius instead.

## Bars

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/bar-dark.svg">
  <img alt="Two bars for each quarter, with their values" src="images/bar-light.svg">
</picture>

```cpp
const std::vector<std::string> quarter{"Q1", "Q2", "Q3", "Q4"};
Axes& ax = figure.axes();
ax.title("Rainfall").y_label("mm").legend(LegendPosition::Bottom);
ax.bar(quarter, std::vector<double>{182, 210, 164, 231}).label("coast").value_labels();
ax.bar(quarter, std::vector<double>{94, 121, 138, 102}).label("inland").value_labels();
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/horizontal-bar-dark.svg">
  <img alt="Horizontal bars with values and error bars" src="images/horizontal-bar-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Time per step").x_label("seconds");
ax.barh({"read", "parse", "layout", "draw"}, std::vector<double>{1.8, 3.1, 7.4, 2.2})
    .value_labels()
    .value_error(std::vector<double>{0.2, 0.3, 0.9, 0.3});
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/stacked-bar-dark.svg">
  <img alt="Stacked bars for four years" src="images/stacked-bar-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Energy by source").y_label("GWh").legend(LegendPosition::Right);
ax.bar({"2021", "2022", "2023", "2024"}, {40, 38, 33, 29}).label("gas").stacked();
ax.bar({"2021", "2022", "2023", "2024"}, {22, 27, 31, 36}).label("wind").stacked();
// Values are placed by name, in whatever order a series lists them.
ax.bar({"2024", "2023", "2022", "2021"}, {21, 16, 11, 8}).label("solar").stacked();
```

A category axis is a list of names. Each series finds its bars by name, so the
series may list the names in different orders and leave some out; new names are
added at the end. A name that appears twice in one series gets two places. To
fix the order, or to keep places for names without a value, set it:
`ax.x_axis().categories({"Q1", "Q2", "Q3", "Q4"})`.

`xbar` draws bars at numbers instead of names, and `range_bar` bars from a low
to a high value.

### Lollipops and dumbbells

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/lollipop-dark.svg">
  <img alt="Five lollipops" src="images/lollipop-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Books read");
ax.lollipop({"Ada", "Ben", "Cleo", "Dan", "Eve"}, {12, 7, 15, 4, 9});
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/dumbbell-dark.svg">
  <img alt="Three horizontal dumbbells" src="images/dumbbell-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Before and after").x_label("minutes");
ax.dumbbell({"build", "test", "deploy"}, std::vector<double>{14, 22, 9},
            std::vector<double>{6, 15, 4})
    .horizontal();
```

### Waterfall

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/waterfall-dark.svg">
  <img alt="A waterfall from a first to a last total" src="images/waterfall-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("From budget to result");
ax.waterfall({"budget", "sales", "material", "travel", "result"}, {120, 45, -38, -12, 115})
    .total(4)
    .value_labels();
```

Each value is added to the ones before it. `total(i)` draws bar `i` from zero.

### More kinds of bars

`funnel` shows the stages of a process, `population_pyramid` two groups on both
sides of a centre line, `gantt` tasks over time, and `pareto` bars in falling
order with a line of their running share.

## Distributions

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/histogram-dark.svg">
  <img alt="A histogram" src="images/histogram-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Reaction times").x_label("milliseconds").y_label("trials");
ax.histogram(sample(400, 310, 45, 3)).bin_width(20);
```

The number of bins follows from the data (`bin_rule`) unless `bins` or
`bin_width` is given; a histogram has at most 100,000 of them.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/density-dark.svg">
  <img alt="Two overlapping density curves" src="images/density-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Two groups").legend(LegendPosition::TopRight);
ax.density(sample(200, 20, 3, 5)).label("first");
ax.density(sample(200, 27, 4, 8)).label("second");
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/box-dark.svg">
  <img alt="Three box plots with outliers" src="images/box-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Yield by field");
ax.boxplot({"north", "east", "south"},
           {sample(40, 50, 6, 1), sample(40, 58, 9, 2), sample(40, 46, 4, 3)});
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/violin-dark.svg">
  <img alt="Three violin plots" src="images/violin-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Yield by field");
ax.violin({"north", "east", "south"},
          {sample(80, 50, 6, 1), sample(80, 58, 9, 2), sample(80, 46, 4, 3)});
```

`ecdf` draws the cumulative distribution, `strip` every single value, `qqplot`
compares a sample with a normal distribution, and `hexbin` counts points in the
plane.

## Tables and fields

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/heatmap-dark.svg">
  <img alt="A table of coloured cells with values and a colour bar" src="images/heatmap-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Load by day and hour");
ax.heatmap({"Mon", "Tue", "Wed", "Thu", "Fri"}, {"night", "morning", "noon", "evening"},
           {2, 3, 3, 4, 6, 21, 24, 22, 25, 19, 38, 41, 40, 44, 30, 17, 15, 18, 20, 33}, 4, 5)
    .cell_labels()
    .colorbar();
```

`correlation_matrix` and `confusion_matrix` compute such a table from the data.
For cells at numeric positions there is `spectrogram`.

### Contours

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/contour-dark.svg">
  <img alt="Contour lines of a saddle" src="images/contour-light.svg">
</picture>

```cpp
const std::vector<double> at = sequence(-2, 0.25, 17);
std::vector<double> height;
for (const double y : at)
    for (const double x : at) height.push_back(x * x - y * y + 0.5 * x * y);
Axes& ax = figure.axes();
ax.title("A saddle");
ax.contour(at, at, height, at.size(), at.size()).level_count(10).colorbar();
```

`filled()` fills the bands between the levels, and `levels` takes exact ones.

### Vector fields

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/quiver-dark.svg">
  <img alt="Arrows turning around a centre" src="images/quiver-light.svg">
</picture>

```cpp
std::vector<double> x, y, u, v;
for (double row = -3; row <= 3; ++row)
    for (double column = -4; column <= 4; ++column) {
        x.push_back(column);
        y.push_back(row);
        u.push_back(-row);
        v.push_back(column);
    }
Axes& ax = figure.axes();
ax.title("A turning flow");
ax.quiver(x, y, u, v);
```

The longest arrow fits the distance between the points; the others are shorter
in proportion. `uniform_length()` gives all the same length and
`heads(false)` leaves short dashes, for a slope field.

### Cells in given colours

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/color-grid-dark.svg">
  <img alt="A grid of cells blending from green to orange" src="images/color-grid-light.svg">
</picture>

```cpp
const std::vector<double> x = sequence(0, 1, 12), y = sequence(0, 1, 6);
std::vector<Color> cells;
for (int row = 0; row < 6; ++row)
    for (int column = 0; column < 12; ++column)
        cells.push_back(lerp(Color::rgb(0x1B7F79), Color::rgb(0xF2A541), (row * column) / 55.0));
Axes& ax = figure.axes();
ax.title("Cells in given colours");
ax.color_grid(x, y, cells, 6, 12);
```

## Parts of a whole

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/pie-dark.svg">
  <img alt="A pie with percentages" src="images/pie-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Land use").legend(LegendPosition::Right);
ax.pie({"forest", "fields", "towns", "water"}, {42, 31, 18, 9}).slice_labels(PieLabelMode::Percent);
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/doughnut-dark.svg">
  <img alt="A ring with names beside its slices" src="images/doughnut-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Land use").legend(LegendPosition::Labeled);
ax.doughnut({"forest", "fields", "towns", "water"}, {42, 31, 18, 9});
```

`explode(i)` moves one slice out and `other_threshold(0.03)` joins all slices
under 3 %.

## Round charts

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/radar-dark.svg">
  <img alt="Two shapes on a radar chart" src="images/radar-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Two bicycles").legend(LegendPosition::Bottom);
ax.radar({"speed", "comfort", "weight", "price", "range"}, {8, 4, 7, 5, 6}).label("road");
ax.radar({"speed", "comfort", "weight", "price", "range"}, {5, 8, 4, 6, 9}).label("touring");
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/polar-dark.svg">
  <img alt="A closed curve in polar coordinates" src="images/polar-light.svg">
</picture>

```cpp
std::vector<double> angle, distance;
for (int degree = 0; degree <= 360; degree += 4) {
    angle.push_back(degree);
    distance.push_back(2.0 + (degree % 120 < 60 ? degree % 60 : 60 - degree % 60) / 40.0);
}
Axes& ax = figure.axes();
ax.title("Reach by direction");
ax.polar(angle, distance).degrees().close().fill();
```

`wind_rose` counts directions, with a weight for each if wanted.

## Prices

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/candlestick-dark.svg">
  <img alt="Eight candles, rising and falling" src="images/candlestick-light.svg">
</picture>

```cpp
const std::vector<double> day = sequence(1, 1, 8);
Axes& ax = figure.axes();
ax.title("Price").x_label("day");
ax.candlestick(day, std::vector<double>{20, 22, 21, 24, 26, 25, 23, 24},
               std::vector<double>{23, 23, 25, 27, 27, 26, 25, 28},
               std::vector<double>{19, 20, 20, 23, 24, 22, 22, 23},
               std::vector<double>{22, 21, 24, 26, 25, 23, 24, 27});
```

`ohlc` draws the same values as bars with ticks.

## Scales and axes

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/log-scale-dark.svg">
  <img alt="A line on a logarithmic axis with a limit line" src="images/log-scale-light.svg">
</picture>

```cpp
Axes& ax = figure.axes();
ax.title("Growth").x_label("day").y_label("cells").legend(LegendPosition::TopLeft);
ax.line(sequence(0, 1, 9), std::vector<double>{1e2, 3e2, 1e3, 4e3, 2e4, 7e4, 3e5, 6e5, 9e5})
    .marker(Marker::Circle)
    .label("culture");
ax.y_axis().log10();
ax.hline(1e6, "capacity");
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/dates-dark.svg">
  <img alt="A line over the months of a year" src="images/dates-light.svg">
</picture>

```cpp
// Seconds since 1970, one value every 30 days.
const std::vector<double> time = sequence(1704067200, 30 * 86400.0, 12);
Axes& ax = figure.axes();
ax.title("Water level").y_label("m");
ax.line(time, std::vector<double>{3.1, 3.4, 3.9, 3.6, 3.0, 2.4, 1.9, 1.7, 2.0, 2.5, 2.9, 3.2});
ax.x_axis().datetime();
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/two-axes-dark.svg">
  <img alt="Bars with an axis on the left and a line with an axis on the right" src="images/two-axes-light.svg">
</picture>

```cpp
const std::vector<std::string> month{"Jan", "Mar", "May", "Jul", "Sep", "Nov"};
Axes& ax = figure.axes();
ax.title("Rain and temperature").legend(LegendPosition::Bottom);
ax.bar(month, std::vector<double>{58, 47, 62, 71, 55, 66}).label("rain");
ax.line(month, std::vector<double>{1, 6, 14, 19, 14, 5}).label("temperature").on_y2();
ax.y_axis().label("mm");
ax.y2_axis().label("\u00B0C");
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/subplots-dark.svg">
  <img alt="A bar chart beside a pie" src="images/subplots-light.svg">
</picture>

```cpp
figure.subplots(1, 2);
figure.axes(0, 0).title("Counts").bar({"a", "b", "c"}, {4, 7, 5});
figure.axes(0, 1).title("Shares").pie({"a", "b", "c"}, {4, 7, 5});
```

All of this is described in [Axes and scales](axes.md).

## Whole-figure charts

These charts have a layout of their own. A structure describes the chart, and
the figure draws it over its whole area.

### Sankey diagram

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/sankey-dark.svg">
  <img alt="Flows from two sources through a tank to three places" src="images/sankey-light.svg">
</picture>

```cpp
SankeyChart chart;
chart.title = "Where the water goes";
chart.node("well", "well").node("rain", "rain").node("tank", "tank");
chart.node("house", "house").node("garden", "garden").node("loss", "loss");
chart.link("well", "tank", 50).link("rain", "tank", 30);
chart.link("tank", "house", 45).link("tank", "garden", 28).link("tank", "loss", 7);
figure.sankey(chart);
```

### Treemap

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/treemap-dark.svg">
  <img alt="Rectangles sized by value, two of them in a group" src="images/treemap-light.svg">
</picture>

```cpp
TreemapChart chart;
chart.title = "Disk use";
chart.roots = {{"photos", "photos", 52.0, {}, {}},
               {"music", "music", 23.0, {}, {}},
               {"work", "work", {}, {}, {{"docs", "documents", 9.0, {}, {}}, {"code", "code", 14.0, {}, {}}}},
               {"other", "other", 6.0, {}, {}}};
figure.treemap(chart);
```

A name gets smaller, down to 8 px, to fit its tile. Where that is not enough the
tile shows it under the pointer, and it is in `Scene::unplaced_labels`. `gap`,
`margin`, `border_width`, `label_size` and `caption_size` set the distances and
the largest sizes of the texts.

### Quadrants

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/quadrant-dark.svg">
  <img alt="Three points in four named quadrants" src="images/quadrant-light.svg">
</picture>

```cpp
QuadrantChart chart;
chart.title = "What to do first";
chart.x_axis = {"little work", "much work"};
chart.y_axis = {"small gain", "large gain"};
chart.quadrants = {"plan", "do now", "maybe", "leave"};
chart.point("a", "search", 0.25, 0.8).point("b", "new layout", 0.8, 0.7).point("c", "icons", 0.3, 0.3);
figure.quadrant(chart);
```

### Calendar

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/calendar-dark.svg">
  <img alt="A year of days coloured by value" src="images/calendar-light.svg">
</picture>

```cpp
CalendarChart chart;
chart.title = "Steps per day";
for (int day = 0; day < 366; ++day) // days since 1970; 19723 is 1 January 2024
    chart.day(19723 + day, 4000 + 40 * (day % 90) + (day % 7 == 5 ? 5000 : 0));
figure.calendar(chart);
```

### Gauge

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/gauge-dark.svg">
  <img alt="A gauge with three coloured ranges" src="images/gauge-light.svg">
</picture>

```cpp
GaugeChart chart;
chart.title = "Tank";
chart.gauge("filled", 72.5);
chart.unit = " %";
chart.bands = {{0, 20, Color::rgb(0xC0392B), "low"},
               {20, 60, Color::rgb(0xF2A541), "fair"},
               {60, 100, Color::rgb(0x2E8B57), "good"}};
figure.gauge(chart);
```

### Table heatmap

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/table-heatmap-dark.svg">
  <img alt="A table of shares with a failed and an empty cell" src="images/table-heatmap-light.svg">
</picture>

```cpp
TableHeatmapChart chart;
chart.title = "Tests passed";
chart.columns = {"parser", "layout", "text", "export"};
const auto part = [](double value) { return TableHeatmapCell::measured(value); };
chart.rows.push_back({"1", "release", {part(1.0), part(0.97), part(0.92), part(0.88)}, {}});
chart.rows.push_back({"2", "candidate", {part(0.99), part(0.71), TableHeatmapCell::failed(), part(0.64)}, {}});
chart.rows.push_back({"3", "draft", {part(0.58), part(0.33), part(0.41), TableHeatmapCell::empty()}, {}});
chart.value_format.style = TableHeatmapValueStyle::Percent;
figure.table_heatmap(chart);
```

This one knows cells that were not measured and cells that failed, and sets its
own size: `table_heatmap_size` tells how large the figure should be.

## Your own tables

A table type of your program becomes chart data when `cplot::table_traits` is
specialized for it. The functions then take the table and the names of its
columns:

```cpp
ax.line(table, "time", "temperature");
ax.bar(table, "region", "total").label("2024");
```
