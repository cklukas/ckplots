# Mermaid support

What ckplots reads of Mermaid's syntax, diagram by diagram, and where it
decides differently. What has no effect is reported with its line number
through `RenderOptions::diagnostics`; what cannot be drawn correctly is refused
with an error that names the line.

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
