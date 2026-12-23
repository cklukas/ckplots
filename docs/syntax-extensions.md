# Syntax extensions

ckplots reads Mermaid's diagram syntax and adds a few constructs of its own.
Mermaid's own renderers, including the ones source forges use to preview
Markdown, reject a diagram that uses them, so keep such diagrams to documents
rendered with ckplots. Everything else follows Mermaid.

## XY charts: subtitle

A `subtitle "text"` line after the title adds a smaller line in the muted
text colour.

## XY charts: error bars

Repeated measurements are reported as a value and its spread, such as a mean
and its standard deviation. An `error` line directly below a `bar` or `line`
statement gives that series error amounts, drawn as whiskers with caps along
the value axis.

One list gives symmetric amounts. Two lists give the amount below each value,
then the amount above it: `error [0.5] [0.9]` on a value of 2 reaches from 1.5
to 2.9. An amount is a distance from the value, a finite number of zero or
more. An empty entry, as in `error [1.4, , 0.8]`, draws no whisker at that
point. Comments may stand between a series and its error line; no other
statement may. A line's whiskers take its colour, a bar's take the axis colour
so that the half crossing the bar stays visible.

The renderer reports the error line with its line number when it comes before any
series or after another statement, when a series already has one, when a list
has a different number of entries than the series has values, and when an
amount is negative or not a number. Bars on a numeric x axis take no error
amounts.

## XY charts: scatter series and point labels

A `scatter` statement draws a series of markers with no line between them.
Its list holds `(x, y)` points, each at its own x on a numeric axis, which
suits one measure against another: the quality of each model against its
speed. A `line` may be written with points too, `line [(1, 8), (4, 6)]`, and
is then drawn through exactly those points. Points need a numeric x axis
(`x-axis "title" 0 --> 120`, or no `x-axis` line at all); a chart with
categories or a horizontal chart refuses them, and bars always take one value
per category.

A point may carry a label as its third entry, `(12, 80, model-a)`, quoted when
it contains a comma or a parenthesis. A label stands directly beside its point
where it can, closer to it than to any other point, and covers no marker of any
series, no data line, no other label and no part of the plot edge. Where there
is no room beside the point, or another point is as close, the label moves
farther out and a thin grey leader line connects it to its point; the line never
crosses other leader lines, labels or markers, and it crosses a data line only
where that spares a long way. The labels of a chart are placed together, so that
one moves over to make room for another where that shortens the leader lines of
all of them. Write `!` before a label that matters most,
`(4, 77, !"best model")`: it is placed first, and anywhere in the plot. A label
that finds no room is left out, with a warning, and the description in the SVG
file names it.

No extra keys are needed to get leader lines, as they are on by default in a
theme-aware grey. Front matter under `config: xyChart: pointLabels:` can turn
them off or style them: `leaderLines` (`true` or `false`), `leaderColor` (a CSS
colour), `leaderWidth` (stroke width in px, default `0.8`, at most `20`), `leaderDash`
(`solid`, `dashed`, `dotted`, or an SVG dasharray such as `"3,2"`), and
`maxDistance` (maximum reach in px, default `160`, at most `10000`).

## XY charts: series options

Braces after a series title set how it is drawn:

| Option | Values | Applies to |
|---|---|---|
| `marker` | `circle` (default), `square`, `diamond`, `triangle`, `cross`, `plus`, `none` | lines and scatter series; a scatter series needs a marker |
| `color` | `#rgb`, `#rrggbb` or a CSS colour name | every series |
| `step` | `post`, `pre`, `mid` | lines on a numeric x axis of a vertical chart: a staircase through the points |
| `width` | pixels above 0, at most 20 (default 1.6) | lines and staircases |
| `bold` | `true`, `false` (default `false`) | every series: renders its point labels and legend entry in bold |

A step line through the points that no other point beats in both measures
draws a Pareto front. The renderer reports an unknown option, a value that is not
one of its choices (suggesting a near miss), an option given twice, and an
option that does not apply to the series, with the line number.

## XY charts: logarithmic axes and the legend

Front matter sets an axis to a logarithmic scale: `xAxis: scale: log` or
`yAxis: scale: log` under `config: xyChart:`, `linear` being the default. The
axis is labelled at the powers of ten. It holds positive numbers only: a
point, value or range of zero or less is reported with its line number. A
category axis cannot be logarithmic, and bars cannot stand on a logarithmic
value axis because they grow from zero.

### Dotted and dashed gridlines

`yAxis: gridStyle: dotted` draws the gridlines at the ticks of the y axis
dotted, `dashed` dashed; `solid` is the default. `xAxis: gridStyle:` does the
same for the x axis. As with `scale`, `yAxis` is the value axis whichever way
the chart faces.

### The legend

`showLegend: true` draws a legend of the series that carry a title; untitled
series stay out of it. It stands inside the plot, in the corner the data
leaves free, unless `legendPosition` places it `top`, `bottom`, `left` or
`right` of the plot.

Example:

```text
---
config:
  xyChart:
    xAxis:
      scale: log
    showLegend: true
    legendPosition: bottom
---
xychart-beta
    title "Quality against speed"
    x-axis "Tokens per second" 3 --> 300
    y-axis "Share of the best result (%)" 0 --> 100
    scatter "Other models" {color: "#9aa0b8"} [(8, 31, alpha), (15, 41, beta), (22, 54, gamma), (40, 33, delta), (55, 20, epsilon), (90, 12, zeta), (11, 48, eta), (30, 38, theta)]
    line {step: post, marker: none} [(4, 77), (9, 74), (25, 65), (150, 30), (250, 13)]
    scatter "Pareto front" {marker: diamond} [(4, 77, !"model a"), (9, 74, !"model b"), (25, 65, !"model c"), (150, 30, !"model d"), (250, 13, !"model e")]
```

## Heatmaps: `heatmap-beta`

Mermaid has no heatmap. `heatmap-beta` is named like Mermaid's other chart
types that began as `-beta` (`xychart-beta`, `sankey-beta`, `radar-beta`).

A heatmap is a table whose cells are coloured by their value: rows of things
measured against columns of what they were measured on. `columns` comes first
and fixes the order every row is read in. A row names its label, quoted when a
prefix such as a rank stands before it, then one entry per column: a number,
`failed` for a measurement that was attempted and failed (drawn hatched), or
nothing for one that was not made (drawn as an empty outlined cell).
`summary "overall"` adds a column that stands apart after a gap; each row gives
its entry there as a second, one-entry list. Values are written inside the
cells in whichever text colour contrasts better with the fill.

`subtitle "text"` after the title adds a smaller line in the muted text
colour. A `separator` line between two rows starts a new group of rows: an
8-pixel gap with a dashed rule across the labels and the cells, such as
between ranked rows and the unranked ones after them. A separator before the
first row, after the last, or twice in one place is reported with its line
number, as is any text after the keyword.

The heatmap sizes itself: rows are 17 pixels high, every column is as wide as
the widest value, and column names wider than a cell turn 45 degrees. The
colour scale defaults to ColorBrewer's YlGnBu, which is sequential and safe for
the common forms of colour blindness. A legend below the table shows the scale
with ticks and samples of the failed and empty cells. Light and dark pages use
the same colour scale with their own text colours.

The front matter sets the rest under `config: heatmap:`:

| Key | Values | Default |
|---|---|---|
| `valueFormat` | `number`, or `percent` for a fraction written as a percentage (0.42 as 42%) | `number` |
| `decimals` | digits after the decimal point, 0 to 6; the legend writes more where its ticks need them | as many as the value has; 0 for `percent` |
| `palette` | `ylgnbu`, `viridis`, `cividis`, `magma`, `plasma`, `blues`, `reds`, `greys`, `red_blue` | `ylgnbu` |
| `reversePalette` | `true` runs the scale from dark to light | `false` |
| `min`, `max` | the values at the two ends of the colour scale | the smallest and largest value |
| `showValues` | `false` leaves the cells without text | `true` |
| `showLegend` | `false` leaves the legend out | `true` |
| `legendTitle` | text before the legend's colour bar | none |
| `failedLabel`, `emptyLabel` | legend text beside the hatched and the empty sample | `failed`, `not measured` |

The renderer reports, with the line number, a row before the columns, a row with
more or fewer cells than columns, a cell that is neither a number, `failed` nor
empty, a summary entry without a summary column, an unquoted prefix before a
quoted label, columns declared twice, and a separator that does not stand
between two rows.

Example:

```text
---
config:
  heatmap:
    valueFormat: percent
    min: 0
    max: 1
    legendTitle: "Share of the best result:"
---
heatmap-beta
    title "Share of the best result per task"
    subtitle "Rows in ranking order; the last column is the overall share."
    columns [parse_numbers, sort_records, pack_circles, route_tour]
    summary "overall"
    row "1" "model-a (fast)" [0.99, 0.87, 0.97, failed] [0.77]
    row "2" "model-b" [0.99, , 0.65, 1.0] [0.74]
    separator
    row "model-c (think)" [0.12, 0.05, 0.41, 0.33] [0.21]
```
