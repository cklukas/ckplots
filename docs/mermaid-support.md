# Mermaid support

What ckplots reads of Mermaid's syntax, diagram by diagram, and where it
decides differently. What has no effect is reported with its line number
through `RenderOptions::diagnostics`; what cannot be drawn correctly is refused
with an error that names the line.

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
