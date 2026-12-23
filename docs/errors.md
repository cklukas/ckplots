# Errors and limits

## Errors

What cannot be drawn is refused with a `cplot::Error`, which is a
`std::runtime_error`. Its text names the series or the setting and says what was
expected.

```cpp
try {
    cplot::Figure figure;
    figure.axes().line({1, 2}, {0, 5});
    figure.axes().y_axis().log10();
    figure.to_svg();
} catch (const cplot::Error& error) {
    std::cout << error.what() << "\n";  // zero has no place on this axis
    if (const cworks::AppError* details = error.structured())
        std::cout << cworks::code_name(details->code) << "\n";
}
```

`code` is for programs: `ValidationFailed` for data or settings that make no
sense, `IoFailed` for a file that cannot be written, `Unsupported` for a feature
the program did not supply.

Some mistakes are found when a series is added, such as an x and a y of
different length. Others can only be found when the whole figure is known; they
are reported by `build_scene`, `to_svg` or `save_svg`. In both cases nothing is
drawn in part.

## Data that is not a number

`NaN` means that a value is missing. A line has a gap there, a bar is left out,
and `missing(...)` chooses another behaviour. Infinite values count as missing
too. A line, scatter, bar chart or histogram without any value is allowed and
draws nothing. Other charts are nothing without their values: a pie, funnel,
heat map, radar chart, sankey or treemap without data is refused. A heat map may
have gaps between its values. A pie, funnel or radar chart may not, since each
part is read against the others; one missing value is an error there.

Values may be as large as 1e150 in size. Larger ones are refused, since their
squares are no longer numbers. On a linear axis and on a colour scale all values
below 1e-300 in size are zero. A logarithmic axis still tells them apart, and so
do the shares of a pie; a sankey with no larger flow is refused.

Data that is all the same leaves an axis no range, so it is opened to both sides
of the value, and so is an axis whose two stated ends are equal. Stated ends that
differ by no more than rounding error are a mistake and refused.

## Limits

A chart with a million points is hard to read and makes a very large file. Two
limits watch over the amount of data: past the first there is a warning, past
the second a refusal.

| Limit | Warning | Refusal |
|---|---|---|
| points of one series | 1,000,000 | 50,000,000 |
| points of one figure | 5,000,000 | 100,000,000 |

```cpp
cplot::RenderLimits limits;
limits.series_points = {10'000, 100'000};  // a warning, and a refusal
cplot::Figure figure;
figure.limits(limits);
```

A warning is written to standard error once for each figure, and is in
`Scene::diagnostics`. `downsample` on a line brings the number of points down,
unless the line has error bars, a band or names, which are drawn for every point.

Some settings ask for work without any data, and have fixed limits:

| Setting | Limit |
|---|---|
| bins of a histogram | 100,000 |
| levels of a contour plot | 1,000 |
| levels of a treemap | 64 |
| each side of a figure | 100,000 pixels |
| width and precision in a number format | 64 and 32 |

The names on the points of one plot are placed with a fixed amount of work. Of
more than 1,000 names, 1,000 are looked for a place, required ones first and
the others evenly from the first point to the last. The rest are in
`Scene::unplaced_labels`, like all names without room.

Diagrams from text have limits of their own on the size of a source and the
number of its parts; a source beyond them is refused in the same way.
