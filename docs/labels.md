# Labels

## Titles and axis labels

`title`, `subtitle`, `x_label` and `y_label` belong to a panel. A title that is
wider than the figure is broken into up to three lines, a label into up to two;
what does not fit then ends with "…". Text is never drawn beyond the edge of the
figure.

`figure.title()` is something else: it names the document, for a browser's
tooltip and for screen readers, together with `figure.description()` and
`figure.alt_text()`.

## Legends

A series with a `label` appears in the legend. `ax.legend(...)` chooses the
place: a corner inside the plot (`TopLeft`, ...), outside it (`Top`, `Bottom`,
`Left`, `Right`), or `None`. `Auto`, the default, takes a corner inside the
plot that the data leaves free, or the right side when the legend is too large
for that and for a pie. Long names are broken into two lines; when there are more entries
than fit, the last line says how many are missing.

For a pie, `LegendPosition::Labeled` writes the names beside the slices.

## Labels on points

```cpp
ax.scatter({1, 2, 2.1}, {5, 7, 7.1}).point_labels({"first", "second", "third"});
cplot::PointLabelLayout layout;
layout.max_distance = 60.0;   // px from the point, at most
layout.leader_lines = true;   // a thin line where the label is farther off
ax.point_label_options(layout);
```

The labels of all series of a panel are placed together, by the same rules in
every kind of chart:

- A label never covers a mark, a note or another label.
- A label without a connector is closer to its own mark than to any other, by a
  clear margin. Where that is not possible, a thin line leads from the mark to
  the label.
- The connectors of all labels together are kept short. A place farther away is
  taken only when it spares more than it costs: a line of the data that the
  connector would cross counts as much as some 50 pixels of way.
- A label is not dropped silently. One that finds no place is left out of the
  picture and named in `Scene::unplaced_labels` and at the end of the
  description in the SVG file. A larger figure has room for more. The same
  holds for the entries of a legend beside the plot, whose last line says how
  many there are, for names that a legend cuts short, and for the tiles of a
  treemap.

`required_point_labels` looks for a place in the whole plot, not only near the
point. The names in a quadrant chart and names given to bubbles are always
looked for in that way.

`point_labels(true)` writes the values instead of names.

## Labels on bars and slices

`value_labels()` writes each value just beyond the end of its bar and of its
error bar, or on the bar where the plot ends there. The parts of a stack carry
their values in the middle, where the text fits. Where the bars are narrower
than their values, the text gets smaller, down to 7 pixels, and then only every
so many bars have theirs; the others are named in `Scene::unplaced_labels`. The
names on a category axis are thinned out in the same way. `slice_labels` labels a pie; a
slice too small for its label has it outside, with a line to it. A bubble has
its name on it, or beside it when it is too small. The colour of text on a
filled area is chosen by contrast; see [Themes](themes.md#text-on-coloured-areas).

## Notes in the plot

```cpp
ax.line({0, 1, 2, 3}, {1, 4, 3, 6});
ax.hline(5, "limit");
ax.span_x(1, 2, "test phase");
ax.callout(3, 6, "new record");
ax.text(0, 1, "start", 24, -6); // centred 24 px to the right, 6 px up
```

`vline` and `span_y` are the same in the other direction, `arrow` points from
one place to another, and `sig_bracket` marks a comparison between two bars.

An annotation belongs to its place on the axes. When a `range()` leaves that
place out, the annotation is not drawn; shaded bands and arrows are cut to the
plot. Its text stays inside the panel: at the edge a callout turns to the other
side of its point, and other texts move inwards.
