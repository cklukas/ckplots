# Mermaid support

What ckplots reads of Mermaid's syntax, diagram by diagram, and where it
decides differently. What has no effect is reported with its line number
through `RenderOptions::diagnostics`; what cannot be drawn correctly is refused
with an error that names the line.

## In every diagram

| Syntax | Support |
| --- | --- |
| Front matter | `title`, `displayMode`, and `config` with the keys named below. Any other key is reported, except those that only concern the browser (`securityLevel`, `startOnLoad`, `useMaxWidth` and the like). |
| `%%{init: …}%%`, `%%{initialize: …}%%`, `%%{config: …}%%`, `%%{wrap}%%` | Merged into `config`, later ones over earlier ones. |
| `%% comment` | Left out, wherever it stands. |
| `title` | Drawn above the diagram; the `title` of the front matter is used when the diagram has none. |
| `accTitle: …`, `accDescr: …`, `accDescr { … }` | Written into the SVG as `<title>` and `<desc>`. |
| `title`, `accTitle`, an axis, `direction` and the like, written twice | The last one counts, and the second is reported. |
| Unknown statement | Reported with its line number, never dropped in silence and never drawn as a node. |

### Text

| Syntax | Support |
| --- | --- |
| `<br>`, `<br/>`, `<br />`, `\n` | A new line. |
| `&amp;`, `&#35;`, `&#x23;`, `#quot;`, `#35;` | The character: the names of HTML 4, and those of HTML 5 for ASCII punctuation (`#semi;`, `#lpar;`). An unknown name stays as it is written, and so does a number that is no character to show (`#1;`). |
| `<b> <strong> <i> <em> <u> <ins> <s> <strike> <del> <sub> <sup> <code>`, `<span style="…">`, `<font color="…">` | Drawn in that style. |
| Any other HTML element | Its text is drawn, its tags are not, with a warning. |
| Markdown strings, `` "`**bold** _italic_`" `` | Drawn; the lines of the source are kept, long ones wrap. |
| `fa:fa-name` | Left out with a warning: a picture has no icon font. |
| Wrapping | At the width given for each type below. A longer word stays whole and widens its box, up to three times that width; in cards and columns of fixed width it is broken. Chinese, Japanese and Korean text breaks between characters. |

### Frames and lines

A subgraph, a composite state, a namespace, a boundary and a group have their
title at the top. Where lines cross that side, the title moves next to them, or
is set in one more line to fit there. If there is no such place, it interrupts
the lines, and the frame gets the height to show how they go on behind it.

In flowcharts, state, class, entity-relationship and requirement diagrams, lines
that go sideways between the same two rows run at least 7 px apart, and the rows
move apart as far as that needs. A box at which many lines end is as long as
they need to end 8 px apart. The start and the end of a state diagram, pictures,
and symbols without a text keep their size.

These diagrams have at most 1024 boxes, 4096 connections and 128 frames. A
connection may bend in every row it passes, and in a flowchart
`a & b -->|text| c & d` draws its text on each of its four edges. There are at
most 65536 such bends and repeated lines of text, both together. A larger
diagram is refused, with a message that names its type and, except for frames
that need too many bends, the line where it becomes too large.

### Links

`click id "https://…" "tooltip" _blank`, and `click id href …`, put a link over
the element. A call of a script (`click id call f()`) is reported: a picture
runs none. An address that would run a script, such as `javascript:…`, is left
out with a warning.

### Limits

A diagram of up to 64 KiB takes about a second and 200 MB at most, or it is
refused with an error that names its type, the line where there is one, and the
limit. These hold in every type, and what is beyond them is reported and left
out:

| What | At most |
| --- | --- |
| A size or a distance in `config`, such as `actorMargin` or `bitWidth` | 10000 px |
| `width` and `height` of a chart, and a width at which text wraps | 100000 px |
| `stroke-width` | 100 px |
| `stroke-dasharray` | 16 numbers |
| The addresses and tooltips of all links in the picture, each counted for every element that has it | 1 MB; the elements after that have no link |

### The SVG

The root element has `role="img"`, or `role="graphics-document document"` when
the picture contains links, which a reader must be able to reach. It has
`aria-roledescription` with the type of the diagram, and `aria-labelledby` and
`aria-describedby` pointing to its title and description. A diagram without a
title is named after its type. The ids are made from the content, so the same
source gives the same file, and two different pictures in one page do not
share an id.

## Flowchart

Header: `flowchart` or `graph`, with `TB`, `TD`, `BT`, `LR` or `RL` (also `v`,
`^`, `>`, `<`). Statements end at a line end or at `;`.

| Construct | Support |
|---|---|
| Node ids with letters of any script, digits, `-`, `.`, `_`, `/`, `:`, `#`, `&` … | yes |
| `end` as the id of a node | drawn, with a warning: Mermaid reads it as the end of a subgraph |
| `[ ]` `( )` `([ ])` `[[ ]]` `[( )]` `(( ))` `((( )))` `(- -)` `> ]` `{ }` `{{ }}` `[/ /]` `[\ \]` `[/ \]` `[\ /]` | yes |
| Texts in quotes, over several lines, with entities, HTML line breaks and styles, Markdown strings | yes |
| A text that begins with a slash and has no quotes, `[/etc/hosts]` | drawn as a rectangle, with a warning |
| `A@{ shape: …, label: … }` | every shape name and alias of Mermaid's table, plus `ellipse`; an unknown name is drawn as a rectangle, with a warning |
| `@{ icon: … }`, `@{ img: … }` with `form`, `pos`, `w`, `h` | a labelled placeholder of that size, with a warning: no icons are shipped and no files are loaded |
| A label for a shape without room for one (`sm-circ`, `fr-circ`, `f-circ`, `cross-circ`, `fork`, `hourglass`, `bolt`) | not drawn, as in Mermaid, with a note |
| Links `-->` `---` `-.->` `-.-` `==>` `===` `~~~`, with `o`, `x`, `<` and `>` at either end | yes |
| Link texts <code>-->&#124;text&#124;</code> and `-- text -->` | yes |
| Longer links (`---->`, `-...->`, `====>`) | yes, up to ten ranks |
| Chains `A --> B --> C` and lists `A & B --> C & D` | yes |
| `A---oB` | a link with a circle at `B`, as in Mermaid, with a note; `A-->output` is not affected |
| Link ids `A e1@--> B`, and `e1@{ curve: … }` | yes |
| `animate`, `animation` on a link | no effect in a still picture, with one warning |
| `subgraph id [Title]`, `subgraph Title`, nested, linked, styled | yes |
| `direction` in a subgraph | yes, by Mermaid's rule: a subgraph with a node that is linked to the outside follows the direction around it |
| An empty subgraph; `id@{ view: collapsed }` | a box with the title |
| `classDef` (several names, `default`), `class`, `:::`, `style`, `linkStyle` (numbers, `default`, `interpolate`) | yes, with `fill`, `stroke`, `stroke-width`, `stroke-dasharray`, `color`, `font-size`, `font-weight`, `font-style` |
| `click` with a link, a tooltip and a target | yes, also on a subgraph |
| `click` with a callback | warning: a picture runs no code |
| Curves `linear`, `step`, `stepBefore`, `stepAfter` | yes |
| Curves `basis`, `bumpX`, `bumpY`, `cardinal`, `catmullRom`, `monotoneX`, `monotoneY`, `natural` | all drawn with rounded corners |

`config.flowchart` has an effect with `nodeSpacing`, `rankSpacing`, `curve`,
`padding`, `diagramPadding`, `wrappingWidth`, `subGraphTitleMargin` and
`inheritDir`. `config.themeVariables` has one with `primaryColor`, `mainBkg`,
`primaryBorderColor`, `nodeBorder`, `primaryTextColor`, `nodeTextColor`,
`lineColor`, `defaultLinkColor`, `textColor`, `clusterBkg`, `clusterBorder` and
`titleColor`. Other keys, among them `defaultRenderer`, `layout` and `look`,
are reported: there is one renderer. Keys about the web page a diagram stands
in, such as `htmlLabels` and `useMaxWidth`, mean nothing here and are read
without a word.

A placeholder, a link nobody can follow or a word nobody can read never
disappears silently: `check` reports each with its line.

## Class diagram

| Syntax | Support |
| --- | --- |
| `class Name`, `Name`, `` `Any name!` ``, `my-class`, `App.Core`, `std::string`, Unicode | Yes. |
| `class Name["Label"]`, `Name~T~`, `Name~Map~K, List~V~~~` | Yes; `~…~` is drawn as `<…>`, nested as well. The type parameters are no part of the name. |
| `class Name { members }`, `Name : member` | Yes; the body may stand on one line. A member with parentheses is a method. |
| `+` `-` `#` `~` in front of a member, `$` and `*` behind it | Drawn; a static member is underlined, an abstract one is italic. |
| `method(args) Type`, `method(args) : Type`, `method()$ Type`, `method() Type$` | Drawn as `method(args) : Type`. |
| `<<annotation>>` in the body, on a line of its own, behind the class | Yes, several of them as well. |
| `namespace A { … }`, `namespace A["Label"]`, `namespace A.B.C`, nested blocks | Frames, nested up to 24 deep. `class.hierarchicalNamespaces: false` draws each by itself under its full name. |
| `<\|--` `*--` `o--` `<--` `--` and the same with `..`, in both directions, with a mark at both ends | Yes, any combination of marks. |
| `A ()-- B`, `A --() B` | A ring on the class, one for each relation. |
| `A "1" --> "0..*" B : label` | Each text at its own end. |
| `A --> A` | A loop at the side of the box. |
| `note "text"`, `note for Name "text"` | Yes; a note about a class hangs on it by a dotted line. |
| `direction TB\|BT\|LR\|RL` | For the whole diagram; in a namespace it is reported. |
| `link Name "…"`, `click Name href "…"` | See [Links](#links). `callback` and `click Name call …` are reported. |
| `style`, `classDef`, `cssClass`, `:::name`, `classDef default` | Yes, for classes; `style` and `cssClass` for namespaces as well. |
| `config.class` | `diagramPadding hideEmptyMembersBox hierarchicalNamespaces nodeSpacing padding rankSpacing` |

`A --oB` is a line to a class `oB`; write `A --o B` for an aggregation.

A class declared in two namespaces stays in the first. Of two labels or two
links of a class the last one counts, of two type parameters the first. Each is
reported with its line.

## Entity-relationship diagram

| Syntax | Support |
| --- | --- |
| `NAME`, `LINE-ITEM`, `"Any **name**"`, Unicode | Yes; a text in quotes is Markdown, as in an alias. |
| `p[Person]`, `a["Customer Account"]` | The text in brackets is drawn, the name stays the one relations use. |
| `NAME { type name PK, FK "comment" }` | A table of type, name, keys (`PK`, `FK`, `UK`) and comment. |
| Types such as `string(99)`, `decimal(10, 2)`, `int[]`, `string?`, `List~int~` | Yes. |
| `\|\|` `\|o` `}o` `}\|` in either spelling, on either side | Crow's feet: only one, zero or one, zero or more, one or more. |
| `one or zero`, `zero or one`, `one or more`, `one or many`, `many(1)`, `1+`, `zero or more`, `zero or many`, `many(0)`, `0+`, `only one`, `1`, `one`, `many` | The same in words. |
| `--`, `to` | An identifying relation, a solid line. |
| `..`, `.-`, `-.`, `optionally to` | A non-identifying one, a dashed line. |
| `A \|\|--\|\| B`, `A \|\|--\|\| B : label`, `: "label"` | The label is optional here; Mermaid asks for one, which `check` notes. |
| `A \|\|--o{ A : label` | A loop at the side of the entity. |
| `subgraph id [title] … end`, nested, with its own `direction`; relations to and from it | Yes. |
| `direction TB\|BT\|LR\|RL` | Yes. |
| `style`, `classDef`, `class`, `:::name`, `classDef default` | Yes; `fill` colours the title's band of an entity with attributes, and the whole box of one without. |
| `click NAME "https://…"` | See [Links](#links). |
| `config.er` | `diagramPadding entityPadding fontSize layoutDirection minEntityHeight minEntityWidth nodeSpacing rankSpacing` |

An entity declared in two subgraphs stays in the first, and the first of two
aliases is the one shown; of two links the last one counts. Each is reported
with its line.

## Sequence diagram

| Syntax | Support |
| --- | --- |
| `participant`, `actor`, `as` | Yes, and `participant A@{ "type": "database" }` with `boundary`, `control`, `entity`, `database`, `collections`, `queue`. |
| `create`, `destroy` | Yes. |
| `box colour name … end` | Yes, with any CSS colour or `transparent`. |
| `->` `-->` `->>` `-->>` `-x` `--x` `-)` `--)` `<<->>` `<<-->>` | Yes, and the half arrows such as `-\|\` and `--//`. |
| `()` at either end of an arrow | Yes, a circle on the lifeline. |
| `activate`, `deactivate`, `+`, `-` | Yes, nested as well. |
| `Note left of`, `right of`, `over A,B` | Yes. |
| `loop`, `alt`/`else`, `opt`, `par`/`and`, `par_over`, `critical`/`option`, `break`, `rect colour` | Yes, nested as well. |
| `autonumber`, `autonumber 10 5`, `autonumber off` | Yes. |
| `wrap:`, `nowrap:`, `%%{wrap}%%` | Yes; a wrapped text is at least `sequence.width` wide. |
| `link`, `links` | The first link of a participant; the others are reported, because a picture has no menu. |
| `properties`, `details` | Reported. |
| `config.sequence` | `actorMargin height hideUnusedParticipants messageAlign mirrorActors noteAlign showSequenceNumbers width wrap` |

Texts never lie on each other: a long message moves its lifelines apart.
Participants stand on top only; `mirrorActors: true` repeats them at the
bottom, which Mermaid does by default.

## State diagram

| Syntax | Support |
| --- | --- |
| `stateDiagram`, `stateDiagram-v2` | Yes, the same for both. |
| `id`, `id : text`, `state "text" as id` | Yes. The first text of a state is its title; every further `id : text` stands below a line under it. A text wraps at 200 px. |
| `A --> B`, `A --> B : text` | Yes, also from a state to itself. `A --> B --> C` is reported and drawn as two transitions. |
| `[*]` | A start where a transition comes from, an end where one goes to. The diagram, every composite state and every concurrent region have a pair of their own. |
| `state X { … }` | A frame with its title, nested to any depth, also on one line: `state X { a --> b }`. One without states inside is drawn as a simple state. |
| Transitions into, out of and between composite states and the states inside them | Yes, also between a composite state and a state inside it. One between states inside different composite states is reported and drawn; Mermaid refuses it. |
| `--` | Concurrent regions side by side, with a dashed line between them; on the level of the diagram as well. |
| `<<fork>>`, `<<join>>`, `<<choice>>`, `[[fork]]`, `[[join]]`, `[[choice]]` | A bar across the flow, or a diamond. They show no text; one given to them is reported. |
| `note right of A : text`, `note left of A … end note` | Beside the state, or beside the frame of a composite state; several on a side stand one below the other. In a flow to the side (`LR`, `RL`) a note stands in the column before or after its state. |
| `note "text" as N` | Reported and drawn on its own: Mermaid's documentation has no notes without a state. |
| `direction TB`, `TD`, `BT`, `LR`, `RL` | For the diagram, a composite state and a region. A second one in the same place counts and is reported. |
| A state with two blocks, or declared as two kinds (`<<fork>>`, then `<<join>>`) | Reported. Both blocks are drawn in one frame; the last kind counts. |
| `classDef`, `class A,B name`, `A:::name`, `style A …` | `fill`, `stroke`, `stroke-width`, `stroke-dasharray`, `color`, `font-size`, `font-weight` and `font-style`, for states, forks, joins, choices and composite states, whose `fill` is that of the title and tints the rest of the frame. A class called `default` is for every state that is not composite. |
| `click A "https://…"` | A link, see above. |
| `hide empty description`, `scale 350 width` | Reported; they have no effect. |
| `config.state` | `nodeSpacing rankSpacing` |
| `config.themeVariables` | `stateBkg mainBkg primaryColor`, `stateBorder nodeBorder primaryBorderColor`, `stateLabelColor primaryTextColor`, `compositeTitleBackground compositeBackground compositeBorder`, `transitionColor lineColor`, `transitionLabelColor textColor`, `specialStateColor`, `noteBkgColor noteBorderColor noteTextColor` |

What is decided differently, or left open by Mermaid:

- A composite state without a `direction` of its own flows like what is around
  it; Mermaid draws it from top to bottom. Its own `direction` is reported and
  has no effect when a transition joins a state inside it with one outside.
- A state stands where it is declared (`id`, `id : text`, `state …`). One that is
  only used in transitions and notes stands in the composite state that uses it,
  the last one if there are several, which is reported.
- Classes and styles apply to composite states and inside them. Mermaid's
  documentation rules that out, so it is reported, once per diagram. A start or
  an end takes neither.
- A `state` with another word in `<<…>>`, or `[H]` for a history state, is
  reported and drawn as an ordinary state: Mermaid has no history states.
- A name with spaces in it is reported, and drawn.

A diagram has at most 1024 states and notes, 4096 transitions, and 128
composite states, regions and states with notes beside them. A transition
between a composite state and a state inside it takes a place among the states
as well.

## ZenUML

| Syntax | Support |
| --- | --- |
| `A`, `A as Label`, `<<stereotype>> A`, `group Name { A B }` | Participants, in the order they are named or first used. |
| `@Actor A`, `@Boundary`, `@Control`, `@Entity`, `@Database`, `@Queue` | Drawn with that symbol. Any other annotation, such as `@Lambda`, is reported and drawn as a box. |
| `A.method(…)`, `A->B.method(…)`, `method(…)` | A call; with `{ … }`, everything inside is done by the callee. |
| `A->B: text` | An asynchronous message. |
| `new A(…)`, `a = new A(…)`, `"an a" = new A(…)` | Creates the participant at that point. |
| `x = A.m()`, `Type x = A.m()`, `return x`, `@return`, `@reply` | A dashed message back. |
| `if`/`else if`/`else`, `while`, `for`, `forEach`, `loop`, `opt`, `par`, `try`/`catch`/`finally`, `critical` | Frames, nested as well. |
| `// comment` | Drawn in italics over the message or frame after it. |
| `@Starter(A)` | The caller of what no participant calls; without it such a call comes in from the left edge. |

## Pie

| Syntax | Support |
| --- | --- |
| `showData`, `title` | On the first line or on lines of their own. `showData` writes the numbers as they are given. |
| `"Label" : value` | Slices clockwise from the top, in the order of the source. |
| A label used twice | Reported; both slices are drawn. Mermaid leaves out the second. |
| Negative value, no value at all | An error. |
| `config.pie` | `donutHole` (0 to 0.9), `legendPosition` (`top bottom left right`) |

## Radar

| Syntax | Support |
| --- | --- |
| `axis a, b["Label"]` | Several on a line and several lines. |
| `curve a["Label"]{1, 2, 3}`, `curve a{x: 1, y: 2}` | Yes. A curve with too few values, or a value for an axis that does not exist, is an error. |
| `min`, `max`, `ticks`, `graticule circle\|polygon`, `showLegend` | Yes. Without `max` the outermost ring stands at the next round number from the largest value on; Mermaid, whose rings have no numbers, ends at the value itself. |

## Quadrant chart

| Syntax | Support |
| --- | --- |
| `x-axis a --> b`, `y-axis a --> b`, `quadrant-1` to `quadrant-4` | Yes, quoted or not. Without points the texts stand in the middle of their quadrants. |
| `Name: [x, y]` | A coordinate outside 0 to 1 is an error. A name that cannot stand clearly at its own circle is joined to it by a line. One without any room is left out, with a warning. |
| `radius` (up to 250 px), `color`, `stroke-color`, `stroke-width`, `classDef`, `:::class` | Yes. An unknown property or class is reported. |

## XY chart

| Syntax | Support |
| --- | --- |
| `x-axis`, `y-axis` with a title, a range `a --> b`, or both; `x-axis [a, b]` | Yes. |
| `bar`, `line`, with a name and with labels `[540 "text", 65]` | Yes. On bars the labels are reported, as Mermaid has none either. |
| A range that does not begin at zero | Bars stand on the lower end of the range. |
| `horizontal` | Yes. |
| A series with another number of values than there are categories | An error. |

A legend is drawn only with `showLegend: true`. More about axes, scatter
series, error bars and the legend is in [Syntax extensions](syntax-extensions.md).

## Sankey

| Syntax | Support |
| --- | --- |
| `source,target,value` | With `"quoted, fields"`, `""` for a quote, and empty lines. |
| A flow of 0 | Reported and not drawn; a negative one is an error. |
| `config.sankey` | `height linkColor nodeAlignment nodeColors prefix showValues suffix width` |

`linkColor` is `source`, `target`, `gradient` or a colour. Without it the
ribbons are grey, not a gradient as in Mermaid, so that they stay readable
where they cross.

## Treemap

| Syntax | Support |
| --- | --- |
| `"Branch"`, `"Leaf": value`, `"Leaf", value` | Nested by indentation. |
| `:::class`, `classDef` | `fill` and `color`; other properties are reported. |
| A leaf without a value, or with 0 | Reported and not drawn; a negative or unreadable value is an error. |
| `config.treemap` | `borderWidth diagramPadding height labelFontSize nodeHeight nodeWidth padding showValues valueFontSize width`, `valueFormat` (`$ , .2f % $0,0` and combinations of them) |

`width` and `height` are those of the picture. `nodeWidth` and `nodeHeight` are
a tenth of the treemap in it, as in Mermaid. `padding` lies between two tiles and
`diagramPadding` around all of them. The font sizes are the largest: a text gets
smaller, down to 8 px, before it is left out. A tile without its name or its
value shows both under the pointer, and the names left out are reported.

## Packet

| Syntax | Support |
| --- | --- |
| `0-15: "Name"`, `16: "Name"`, `+8: "Name"` | A field that crosses the end of a row goes on in the next one. |
| Reversed or overlapping bits | Reported and not drawn. |
| A field that does not begin right behind the one above, or a first one that does not begin at 0 | Reported and drawn where it is written, with a gap. Mermaid refuses it. |
| `config.packet` | `bitOrder` (`ascending descending`), `bitWidth bitsPerRow rowHeight showBits` |

Fields grow until each name fits: the bits become wider first, then the rows
higher. A name too long for a field of a few bits stands upright. A field that
goes on in further rows has its name in each of them; a text of more than 200
bytes stands in the longest one only.

## Gantt

| Syntax | Support |
| --- | --- |
| `dateFormat` | All documented tokens: `YYYY YY Q M MM MMM MMMM D DD Do DDD DDDD X x H HH h hh a A m mm s ss S SS SSS Z ZZ`, and `[text]` for literal text. English month names. |
| Start | A date, `after id1 id2 …`, or nothing: the task follows the one before it. |
| End | A date, a duration, or `until id1 id2 …`. |
| Durations | `ms s m h d w M y`, with decimals. |
| Tags | `active`, `done`, `crit`, `milestone`, `vert`, in any combination. |
| Order | `after` and `until` may name tasks that come later. |
| `excludes`, `includes` | Dates, days of the week, `weekends`; several, separated by commas or spaces. |
| `weekend` | `friday` or `saturday`. |
| `inclusiveEndDates` | Yes. |
| `section`, `title`, `accTitle`, `accDescr`, comments | Yes. A section without tasks is not drawn and gives a warning. |
| `axisFormat` | All directives of d3-time-format, English names. |
| `tickInterval` | `millisecond second minute hour day week month`, with a count. |
| `weekday`, `topAxis` | Yes. |
| `displayMode: compact` | Yes, in the front matter or in `config.gantt`. |
| `click id href "…"` | A link over the task and its name. |
| `click id call f()` | Reported; an exported picture runs no script. |
| `todayMarker` | `off` is accepted. Any other value is reported and today is not marked, because the same source always gives the same picture. |
| `config.gantt` | `axisFormat barGap barHeight displayMode fontSize leftPadding numberSectionStyles rightPadding sectionFontSize tickInterval topAxis topPadding useWidth weekday` |
| `config.themeVariables` | `activeTaskBkgColor activeTaskBorderColor altSectionBkgColor critBkgColor critBorderColor doneTaskBkgColor doneTaskBorderColor excludeBkgColor gridColor sectionBkgColor sectionBkgColor2 taskBkgColor taskBorderColor taskTextOutsideColor vertLineColor` |

### Time

Dates are calendar dates from year 1 to year 9999 (Gregorian throughout),
without a time zone: every day has 24 hours, whatever clocks do where the
picture is made. An offset read by `Z` or `ZZ` is applied.

A `dateFormat` without a year takes the year 2000, one without a day the first
of the month, and one with only a time of day 1 January 2000. What the source
did not say is not shown: such a chart has `day 2` on its axis, not a date.

A month or a year is a calendar month or year. One month after 31 January is
the last day of February.

### Excluded days

As in Mermaid, excluded days lengthen a task that is given a duration of a day
or more. The day it starts on is not checked. A duration below one day, an end
date and `until` are taken as written; Mermaid lengthens tasks with an end date
in other formats than `YYYY-MM-DD`, ckplots does not.

A bar ends with its last working day. What follows the task begins on the next
one: with weekends excluded, a task that ends on Friday evening is drawn up to
Saturday, 0:00, and its successor starts on Monday.

### What is refused

- a date that does not exist, such as 31 February;
- a start or an end that is neither a date nor anything else in the table;
- a first task without a start, an end before the start, a negative duration;
- an `after` or `until` with an unknown id, and tasks that wait for each other;
- a task that never ends because no day is left to work on;
- a time outside the years 1 to 9999, and more than 10,000 tasks.

### What is read with a warning

- a date that does not follow the `dateFormat` but is an ISO 8601 date;
- a number without a unit, or with one that does not exist: no length, as in
  Mermaid;
- an id used twice: `after` and `until` mean the last one;
- an `id, 3d`, which has no start: the task follows the one before it;
- a tag behind the id;
- text behind a `;` or behind `gantt`: every statement needs its own line.

## Timeline

| Syntax | Support |
| --- | --- |
| `period : event : event`, `: event` on the next line | Yes. A colon separates when white space follows it, so `10:30` stays whole. |
| `section` | Yes. One without periods is reported and not drawn. |
| `timeline LR`, `timeline TD` | Yes. |
| `config.timeline` | `disableMulticolor` |

## User journey

| Syntax | Support |
| --- | --- |
| `Task: score: person, person` | A score outside 1 to 5 is reported and drawn as the nearest. A line without a score is reported. |
| `section` | Yes. One without tasks is reported and not drawn. |

## Kanban

| Syntax | Support |
| --- | --- |
| `id[Column]`, `[Column]`, `Column`, and tasks indented under it | Yes. |
| A column left of the first one | Reported and drawn as a column. Mermaid refuses it. |
| `@{ ticket: …, assigned: …, priority: … }` | Drawn on the card. `priority` is `Very High`, `High`, `Low` or `Very Low`, or `Medium`; another word is reported. Other keys are reported. |
| `config.kanban` | `sectionWidth ticketBaseUrl` (with `#TICKET#` where the ticket goes) |

## Mindmap

| Syntax | Support |
| --- | --- |
| `text`, `id[text]`, `id(text)`, `id((text))`, `id)text(`, `id))text((`, `id{{text}}` | Every shape. |
| `::icon(…)`, `:::class` | Reported: both come from the page around the diagram. |
| A second node at the root's indentation, or left of it | Reported and drawn as a tree of its own. Mermaid refuses it: a mindmap has one root. |
| `config.mindmap` | `colorBy` (`branch depth`), `maxNodeWidth` |

The tree grows from left to right, where Mermaid spreads it around its root.

## gitGraph

| Syntax | Support |
| --- | --- |
| `gitGraph`, `gitGraph LR:`, `TB:`, `BT:` | Yes. |
| `commit id: "…" tag: "…" type: NORMAL\|REVERSE\|HIGHLIGHT` | In any order, with several tags. A message (`msg:`) is reported: Mermaid does not draw it either. |
| `branch name order: n`, `checkout`, `switch`, quoted names | Yes. |
| `merge name id: … tag: … type: …` | Yes. |
| `cherry-pick id: "…" parent: "…" tag: "…"` | Yes; a picked merge needs its parent. |
| A command git would refuse | Reported and without effect: an unknown branch, a branch merged into itself, a commit picked from its own branch. |
| `config.gitGraph` | `mainBranchName mainBranchOrder parallelCommits rotateCommitLabel showBranches showCommitLabel` |

A commit without an `id` has no label; Mermaid makes one up at random.

## Requirement diagram

| Syntax | Support |
| --- | --- |
| `requirement`, `functionalRequirement`, `interfaceRequirement`, `performanceRequirement`, `physicalRequirement`, `designConstraint`, `element` | Yes, with quoted names. |
| `id`, `text`, `risk`, `verifymethod`; `type`, `docref` | Drawn. A value SysML does not have is reported, and so is an unknown field. |
| `a - satisfies -> b`, `b <- satisfies - a` | `contains copies derives satisfies verifies refines traces`. |
| `direction TB\|BT\|LR\|RL` | Yes. |
| `style`, `classDef`, `class`, `:::class` | Yes. |
| A relation to something that is not defined | Reported and drawn as an empty box. |

## Block diagram

| Syntax | Support |
| --- | --- |
| `block`, `block-beta` | Yes. |
| `columns 3`, `columns auto` | Yes, in every composite block for itself; without it all blocks stand in one row. At most 1024. |
| `a b c`, `a["Text"]`, `a:2` | Blocks in the order of the source; `:2` takes two columns. All columns of a grid are equally wide. |
| `block … end`, `block:id:2 … end`, `block:id["Title"] … end` | Grids inside of blocks, up to 64 deep. |
| `space`, `space:3` | Empty cells. |
| A block wider than what is left of its row | Stays in that row and takes what is left, with a warning; the next one begins a new row. |
| `(…)` `([…])` `[[…]]` `[(…)]` `((…))` `(((…)))` `>…]` `{…}` `{{…}}` `[/…/]` `[\…\]` `[/…\]` `[\…/]` `(-…-)` | The shapes of the flowchart. They fill their cells, except circles and diamonds. |
| `id<["Text"]>(right)` | Block arrows: `right left up down x y`, and several of them, `(x, down)`. |
| `-->` `---` `==>` `-.->` `~~~`, `--o` `--x` `<-->` `o--o` `x--x` | Yes, and chains, `a --> b --> c`. `~~~` draws nothing. |
| `-- "text" -->`, `-->\|text\|` | Yes. |
| A block that is named again | Has one place only, the first. In a connection it may get its text and shape there; a second place in the grid is reported. |
| `style`, `classDef`, `class`, `:::class` | Yes, also for composite blocks, whose colour is thinned out as far as texts and lines on it need. |

Connections run at right angles and around the blocks between their ends. Where
that needs room, the gap between the blocks grows.

This also holds for architecture and C4 diagrams, and so does the limit: for
each connection the way with the fewest bends and crossings is looked for. In a
diagram with a thousand connections or more, the later ones take the first way
there is, whatever they cross; when not even that is found in time, the diagram
is refused. Lines that cross more than 10000 times are drawn without the gaps
that show which one passes over another, with a warning.

## Architecture diagram

| Syntax | Support |
| --- | --- |
| `architecture`, `architecture-beta` | Yes. |
| `group id(icon)[Title] in parent` | Yes, nested, in any order; icon, title and parent are optional. |
| `service id(icon)[Title] in parent`, `service id("text")[Title]` | Yes. |
| `junction id in parent` | A dot at which lines end. |
| Icons | `cloud database disk internet server`. Any other name, such as `logos:aws-s3`, is drawn as a placeholder, with a warning: this library loads no icon packs. |
| `a:R -- L:b`, `-->`, `<--`, `<-->` | Yes, at the sides `L R T B`. |
| `a:R -[Text]- L:b` | Yes. |
| `a{group}:R` | The line ends at the border of the group around `a`. |
| `align row a b c`, `align column a b` | Yes, in this order. |
| `click id "https://…"` | Yes, for services and groups. |
| `config.architecture` | `fontSize iconSize idealEdgeLengthMultiplier nodeSeparation padding seed` |

The sides of a connection are statements about the places: `a:R -- L:b` puts
`b` to the right of `a`, `a:R -- T:b` to the right and below. The layout keeps
all of them, makes every group a rectangle with its own members and nobody
else in it, and chooses the shortest lines among what is left. A statement
that contradicts earlier ones is reported with its line, and its connection is
led around. Mermaid does not say so.

A line never touches a service or junction it does not belong to, and never
shares a stretch with another line. Where two lines cross, one of them is
interrupted: the level one, or the upright one where the gap would hide an end
or a bend of the level one. The same source always gives the same picture, so
`randomize` is reported.

## C4 diagram

| Syntax | Support |
| --- | --- |
| `C4Context`, `C4Container`, `C4Component`, `C4Dynamic`, `C4Deployment` | Yes. |
| `Person`, `System`, `Container`, `Component`, with `Db`, `Queue` and `_Ext` | Yes, each with its kind, name, technology and description. |
| `Boundary`, `Enterprise_Boundary`, `System_Boundary`, `Container_Boundary` | Yes, nested, with a dashed frame. |
| `Deployment_Node`, `Node`, `Node_L`, `Node_R` | Yes, nested, with a solid frame; `Node_R` has its title at the right. |
| `Rel`, `BiRel`, `Rel_Back` | An arrowhead at the end, at both, or at the start. |
| `Rel_U`, `Rel_D`, `Rel_L`, `Rel_R` and their long names | The side at which the line leaves. The places follow the order of the statements, as in Mermaid; a direction that does not agree with them is reported. |
| `RelIndex(index, …)` | Yes. The index has no effect, as in Mermaid. |
| `C4Dynamic` | Numbers the relations in the order of the source. |
| Parameters by name, `$techn="C++"` | Yes, for all of them. `$link` puts a link over the element. |
| `$sprite`, `$tags`, `$legendText`, `$legendSprite`, `$shadowing`, `$shape` | Reported. |
| `UpdateElementStyle` | `$bgColor`, `$fontColor`, `$borderColor`, `$techn`, for boundaries too. |
| `UpdateRelStyle` | `$textColor`, `$lineColor`, `$offsetX`, `$offsetY`. A label moves as far as nothing is in its way and it stays closest to its own line. Of several thousand labels that are moved in a crowd, the last ones may stay where they were, with a warning. |
| `UpdateLayoutConfig` | `$c4ShapeInRow` (4), `$c4BoundaryInRow` (2). |
| `config.c4` | `c4BoundaryInRow c4ShapeInRow wrap` |
| `AddElementTag`, `AddRelTag`, `Lay_D` and other macros of C4-PlantUML | Reported; Mermaid has none of them either. |

The lines run at right angles and around the elements, so no label or line
lies on an element, whatever the offsets say.
