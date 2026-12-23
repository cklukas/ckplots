// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the drawing surface every diagram layout builds on. It
// accumulates cplot scene primitives and bakes them into a single-panel
// cplot::Scene. Coordinates are CSS pixels with the origin at the
// top-left and y growing downward — the screen/Mermaid convention, and
// the one cplot's renderers use.
//
// Curved shapes (rounded rectangles, cylinder ends) are cplot::PathItem
// Béziers, not polygons approximated here: SVG and PDF then carry the
// real curve and stay smooth at any zoom, and only the rasterizer
// flattens — at output resolution, deterministically. Shapes that are
// genuinely straight-edged (arrowheads, diamonds) stay polygons.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <cplot/scene.hpp>
#include <cplot/theme.hpp>

namespace cdiagram::detail {

using cplot::Color;
using cplot::Font;
using cplot::HAlign;
using cplot::Point;
using cplot::RectF;
using cplot::ShapeStyle;
using cplot::VAlign;

/// Width of one line of `text` in `font`, in pixels. Deterministic and
/// machine-independent (cplot's compiled-in Helvetica metrics), and the
/// exact width the SVG/PDF backends will render, so a box sized from
/// this fits its label precisely.
double text_width(std::string_view text, const Font& font);

/// A categorical colour for series/slice index `index`: the theme's
/// palette when it has one, otherwise cdiagram's calm built-in set. The
/// index wraps, so any count of items is coloured deterministically.
Color palette_color(const cplot::Theme& theme, std::size_t index);

/// The point where the ray from a box's `center` toward `toward` leaves
/// the box (width `w`, height `h`).
Point box_border(Point center, double w, double h, Point toward);

/// Outlines of the common node shapes as closed polygons, for clip_route:
/// a box, the rhombus inscribed in it, a circle, and a pill with round ends
/// (its longer side decides which ends those are). Curves are polygons fine
/// enough that a line cut at one still meets the drawn curve.
std::vector<Point> box_outline(Point center, double w, double h);
std::vector<Point> diamond_outline(Point center, double w, double h);
std::vector<Point> circle_outline(Point center, double radius);
std::vector<Point> pill_outline(Point center, double w, double h);

/// Shorten `route` from its end by arc-length `dist`, trimming whole
/// segments as needed. Used to stop a stroked edge at an arrowhead's base
/// so only the triangle forms a sharp tip (the line no longer pokes
/// through). The route's other points are unchanged.
std::vector<Point> retract_end(std::vector<Point> route, double dist);

/// The point half-way along a polyline by arc length (where an edge
/// label sits).
Point polyline_midpoint(const std::vector<Point>& points);

/// Cut an edge route from the layout at the outlines of the two nodes it
/// joins, each a closed polygon in the route's coordinates (its last point
/// need not repeat the first). A route begins inside its first node and ends
/// inside its last, wherever in them the layout wants it to meet them; what
/// remains is the part in between, so a marker aimed along its last segment
/// points at the outline from outside. Works for a route that leaves a node
/// and returns to it. An end that already lies outside is left as it is,
/// which is how an end on a cluster's frame passes: give it no outline.
std::vector<Point> clip_route(std::vector<Point> route, const std::vector<Point>& from_outline,
                              const std::vector<Point>& to_outline);

/// The same for two nodes that are plain boxes, given by centre and size.
std::vector<Point> clip_route(std::vector<Point> route, Point a, double aw, double ah,
                              Point b, double bw, double bh);

/// The pieces of `route` that lie outside all of `gaps` (each grown by
/// `pad`), in order. An edge is drawn with these around its label: the line
/// stops at the text instead of running through it, on any background.
std::vector<std::vector<Point>> split_route(const std::vector<Point>& route,
                                            const std::vector<RectF>& gaps, double pad = 3.0);

class Canvas {
public:
    double width = 0.0;
    double height = 0.0;
    Color background = cplot::colors::white;
    std::string title;       ///< SVG <title> / accessibility name
    std::string description;  ///< SVG <desc>

    void line(Point a, Point b, ShapeStyle style);
    void polyline(std::vector<Point> points, ShapeStyle style);
    /// The polyline without the parts that lie under `gaps` (split_route).
    void polyline_around(const std::vector<Point>& points, const std::vector<RectF>& gaps,
                         const ShapeStyle& style);
    /// A line of text in the middle of `rect`, which the layout measured for
    /// it. Nothing for empty text.
    void text_in(const RectF& rect, std::string text, const Font& font, Color color);
    void polygon(std::vector<Point> points, ShapeStyle style);
    void rect(RectF box, ShapeStyle style);
    /// A rounded rectangle: straight edges joined by four cubic-Bézier
    /// corners, emitted as a real path rather than a polygon.
    void rounded_rect(RectF box, double radius, ShapeStyle style);
    /// Add an arbitrary vector path. Used by notation-defined symbols whose
    /// curved outline is neither an ellipse nor a rounded rectangle.
    void path(cplot::PathItem item);
    void circle(Point center, double radius, ShapeStyle style);
    /// The axis-aligned ellipse inscribed in `box`, as four cubic
    /// Béziers (a cylinder's end cap, and anything else oval).
    void ellipse(RectF box, ShapeStyle style);
    /// A wedge/ring segment; angles are degrees clockwise from 12
    /// o'clock (cplot's SectorItem convention).
    void sector(Point center, double radius_inner, double radius_outer,
                double start_deg, double end_deg, ShapeStyle style);

    /// Text over other geometry: paints a measured, semi-transparent
    /// backdrop (the mask colour at 75% opacity) before the glyphs, so
    /// lines and fills behind the label dim instead of colliding with
    /// it — nothing underneath is erased outright.
    void masked_text(Point pos, std::string content, Font font, Color color,
                     HAlign halign, VAlign valign, Color mask);
    void text(Point pos, std::string content, Font font, Color color,
              HAlign halign = HAlign::Left, VAlign valign = VAlign::Baseline,
              double rotation = 0.0);
    /// A stack of lines starting with the first line's TOP at `top`,
    /// each aligned horizontally about `top.x` by `halign`. Returns the
    /// total block height (lines * line_height).
    double text_block(Point top, const std::vector<std::string>& lines, Font font,
                      Color color, HAlign halign, double line_height);

    /// A filled arrowhead: an isosceles triangle whose tip sits at `tip`
    /// and which points from `from` toward `tip`. `length` is tip-to-
    /// base, `spread` the full base width.
    void arrow_head(Point tip, Point from, double length, double spread, Color fill);

    /// Register `box` as a clickable hyperlink region. Diagram builders call
    /// this at an element's draw site, where its rectangle is already known;
    /// `title` is an optional tooltip and `target` an optional link target
    /// (e.g. `_blank`). The region is baked onto the scene panel and rendered
    /// as an SVG `<a>` / PDF `/Link`. Empty `href` is ignored.
    ///
    /// Every region has a copy of its address, and one statement can link
    /// thousands of elements to a long one. So the regions of a picture hold
    /// kMostLinkText bytes at most; those after that are left out, which
    /// Scene::diagnostics says.
    void add_link(RectF box, std::string href, std::string link_title = {}, std::string target = {});

    /// The picture. What was drawn goes into it, so the canvas is empty after.
    cplot::Scene bake();

    /// What has been drawn so far, in drawing order.
    const std::vector<cplot::SceneItem>& items() const { return items_; }

private:
    std::vector<cplot::SceneItem> items_;
    std::vector<cplot::LinkRegion> links_;
    std::size_t link_text_ = 0;      ///< bytes of the addresses and tooltips in links_
    std::size_t links_left_out_ = 0; ///< for want of room for their text
};

} // namespace cdiagram::detail
