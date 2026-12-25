// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Architecture diagram (`architecture`, `architecture-beta`): services and
// junctions, in nested groups, joined by lines that name the side they leave
// and the side they arrive at.
//
//     group api(cloud)[API]
//     service db(database)[Database] in api
//     junction split in api
//     db:R -[reads]-> L:server          db{group}:B -- T:other
//     align row db server
//
// The sides are statements about the picture, so they decide where the
// services stand (architecture_place.hpp); the lines are then led around
// everything they do not belong to (ortho_layout.hpp).

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "architecture_icons.hpp"
#include "architecture_place.hpp"
#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "cursor.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "links.hpp"
#include "ortho_layout.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr std::size_t kMaxServices = 1024;
constexpr std::size_t kMaxEdges = 4096;
constexpr std::size_t kMaxGroups = 128;

/// A service, or a junction: a dot where lines meet.
struct Service {
    std::string id;
    std::string label;      ///< source text
    std::string icon;
    std::string icon_text;  ///< `("text")` in place of an icon
    int group = -1;
    bool junction = false;
    std::size_t line = 0;
};
struct Group {
    std::string id;
    std::string label;
    std::string icon;
    int parent = -1;
    std::size_t line = 0;
};
struct End {
    int service = 0;
    Side side = Side::Right;
    bool group = false;  ///< `{group}`: the border of the group around the service
    bool arrow = false;
};
struct Edge {
    End from, to;
    std::string label;
    std::size_t line = 0;
};
struct Align {
    std::vector<int> services;
    bool row = true;
    std::size_t line = 0;
};
struct Model {
    std::vector<Service> services;
    std::vector<Group> groups;
    std::vector<Edge> edges;
    std::vector<Align> aligns;
    LinkTable links;
};

const char* side_name(Side side) {
    switch (side) {
    case Side::Left: return "left of";
    case Side::Right: return "right of";
    case Side::Top: return "above";
    default: return "below";
    }
}

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options)
        : document_(document), options_(options) {}

    Model parse() {
        const std::vector<std::string> known = {"group", "service", "junction", "align", "click"};
        for_each_statement(document_, options_, known,
                           [&](const SourceLine& statement) { return read(statement); });
        resolve_parents();
        for (const auto& [ref, link] : model_.links)
            if (service_.count(ref) == 0 && group_.count(ref) == 0)
                diagnose(options_, cworks::Diagnostic::Severity::Warning,
                         at_line(document_.type_name(), link.line, "there is no service or group '" + ref + "' to link (ignored)"));
        return std::move(model_);
    }

private:
    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning,
                 at_line(document_.type_name(), line, what));
    }

    bool read(const SourceLine& statement) {
        if (read_click_statement(statement, options_, document_.type_name(), model_.links)) return true;
        Cursor cursor(statement.text);
        const std::string first(cursor.take_name());
        if (first.empty()) return false;
        if (cursor.peek() == ':' || cursor.peek() == '{') return read_edge(statement);
        cursor.skip_blanks();
        if (cursor.peek() == ':' || cursor.peek() == '{') return read_edge(statement);
        if (first == "align") return read_align(statement, cursor);
        if (first == "group" || first == "service" || first == "junction") {
            read_declaration(statement, cursor, first);
            return true;
        }
        return false;
    }

    /// `group|service id(icon)[title] in parent`, `junction id in parent`.
    void read_declaration(const SourceLine& statement, Cursor& cursor, const std::string& kind) {
        const std::string id(cursor.take_name());
        if (id.empty()) {
            warn(statement.number, kind + " needs an id (ignored)");
            return;
        }
        std::string icon, icon_text, label, parent;
        cursor.skip_blanks();
        if (const auto text = cursor.take_enclosed("(", ")")) {
            const std::string inner = cworks::trim(std::string(*text));
            if (inner.size() >= 2 && inner.front() == '"' && inner.back() == '"') icon_text = inner;
            else icon = inner;
            cursor.skip_blanks();
        }
        if (const auto text = cursor.take_enclosed("[", "]")) {
            label = std::string(*text);
            cursor.skip_blanks();
        }
        if (cursor.take_word("in")) {
            cursor.skip_blanks();
            parent = std::string(cursor.take_name());
            if (parent.empty()) warn(statement.number, "'in' needs the id of a group (ignored)");
            cursor.skip_blanks();
        }
        if (!cursor.at_end())
            warn(statement.number, "cannot read '" + excerpt(std::string(cursor.rest())) + "' (ignored)");
        if (service_.count(id) != 0 || group_.count(id) != 0) {
            warn(statement.number, "'" + id + "' is already declared (kept the first)");
            return;
        }
        if (!icon.empty() && !is_architecture_icon(icon) && kind != "junction")
            warn(statement.number, "the icon '" + icon +
                                       "' is not built in and is drawn as a placeholder (there are "
                                       "cloud, database, disk, internet and server)");
        if (label.empty() && kind != "junction") label = id;
        if (kind == "group") {
            if (!icon_text.empty())
                warn(statement.number, "a group has no text in place of its icon (ignored)");
            if (model_.groups.size() == kMaxGroups)
                throw Error(cworks::validation_failed(at_line(
                    document_.type_name(), statement.number, "more than 128 groups cannot be drawn")));
            group_[id] = static_cast<int>(model_.groups.size());
            model_.groups.push_back({id, label, icon, -1, statement.number});
            group_parents_.push_back(parent);
            return;
        }
        if (kind == "junction" && !(icon.empty() && icon_text.empty() && label.empty()))
            warn(statement.number, "a junction has neither icon nor title (ignored)");
        if (model_.services.size() == kMaxServices)
            throw Error(cworks::validation_failed(at_line(
                document_.type_name(), statement.number, "more than 1024 services cannot be drawn")));
        service_[id] = static_cast<int>(model_.services.size());
        Service service;
        service.id = id;
        service.junction = kind == "junction";
        if (!service.junction) {
            service.label = label;
            service.icon = icon;
            service.icon_text = icon_text;
        }
        service.line = statement.number;
        model_.services.push_back(std::move(service));
        service_parents_.push_back(parent);
    }

    /// Groups may be declared behind what is in them.
    void resolve_parents() {
        const auto resolve = [&](const std::string& parent, std::size_t line) {
            if (parent.empty()) return -1;
            if (const auto it = group_.find(parent); it != group_.end()) return it->second;
            warn(line, service_.count(parent) != 0 ? "'" + parent + "' is a service, not a group (ignored)"
                                                   : "there is no group '" + parent + "' (ignored)");
            return -1;
        };
        for (std::size_t i = 0; i < model_.services.size(); ++i)
            model_.services[i].group = resolve(service_parents_[i], model_.services[i].line);
        for (std::size_t g = 0; g < model_.groups.size(); ++g)
            model_.groups[g].parent = resolve(group_parents_[g], model_.groups[g].line);
        for (std::size_t g = 0; g < model_.groups.size(); ++g) {
            std::size_t steps = 0;
            int up = model_.groups[g].parent;
            while (up >= 0 && up != static_cast<int>(g) && steps++ < model_.groups.size())
                up = model_.groups[static_cast<std::size_t>(up)].parent;
            if (up != static_cast<int>(g)) continue;
            warn(model_.groups[g].line, "the group '" + model_.groups[g].id + "' cannot be inside itself (ignored)");
            model_.groups[g].parent = -1;
        }
        put_parents_first();
        check_group_ends();
    }

    void put_parents_first() {
        const std::size_t count = model_.groups.size();
        std::vector<int> order, place(count, -1);
        for (std::size_t g = 0; g < count; ++g) {
            std::vector<int> chain;
            for (int up = static_cast<int>(g); up >= 0 && place[static_cast<std::size_t>(up)] < 0;
                 up = model_.groups[static_cast<std::size_t>(up)].parent)
                chain.push_back(up);
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                place[static_cast<std::size_t>(*it)] = static_cast<int>(order.size());
                order.push_back(*it);
            }
        }
        std::vector<Group> sorted;
        for (const int g : order) {
            sorted.push_back(model_.groups[static_cast<std::size_t>(g)]);
            if (int& parent = sorted.back().parent; parent >= 0) parent = place[static_cast<std::size_t>(parent)];
        }
        model_.groups = std::move(sorted);
        for (Service& service : model_.services)
            if (service.group >= 0) service.group = place[static_cast<std::size_t>(service.group)];
    }

    /// `{group}` means the border of the group around the service, so there
    /// has to be one, and the line has to leave it.
    void check_group_ends() {
        const auto inside = [&](int service, int group) {
            for (int up = model_.services[static_cast<std::size_t>(service)].group; up >= 0;
                 up = model_.groups[static_cast<std::size_t>(up)].parent)
                if (up == group) return true;
            return false;
        };
        for (Edge& edge : model_.edges)
            for (const auto& [end, other] : {std::pair{&edge.from, &edge.to}, std::pair{&edge.to, &edge.from}}) {
                if (!end->group) continue;
                const Service& service = model_.services[static_cast<std::size_t>(end->service)];
                if (service.group < 0) {
                    warn(edge.line, "'" + service.id + "' is in no group, so {group} has no effect");
                    end->group = false;
                } else if (inside(other->service, service.group)) {
                    warn(edge.line, "both ends are in the group '" +
                                        model_.groups[static_cast<std::size_t>(service.group)].id +
                                        "', so {group} has no effect");
                    end->group = false;
                }
            }
    }

    static std::optional<Side> take_side(Cursor& cursor) {
        const char c = cursor.peek();
        const bool alone = !Cursor::name_char(cursor.peek(1));
        std::optional<Side> side;
        if (c == 'L') side = Side::Left;
        else if (c == 'R') side = Side::Right;
        else if (c == 'T') side = Side::Top;
        else if (c == 'B') side = Side::Bottom;
        if (!side || !alone) return std::nullopt;
        cursor.advance();
        return side;
    }

    /// `id{group}:S <-[label]-> S:id{group}`. Whatever begins like an edge is
    /// one; what is wrong with it is said.
    bool read_edge(const SourceLine& statement) {
        Cursor cursor(statement.text);
        const std::string shape = "a connection is written like 'a:R --> L:b'";
        const auto refuse = [&](const std::string& what) {
            warn(statement.number, what + "; " + shape + " (ignored)");
            return true;
        };
        Edge edge;
        edge.line = statement.number;
        const std::string from(cursor.take_name());
        cursor.skip_blanks();
        edge.from.group = cursor.take("{group}");
        cursor.skip_blanks();
        if (!cursor.take(":")) return refuse("no side after '" + from + "'");
        cursor.skip_blanks();
        const std::optional<Side> leaves = take_side(cursor);
        if (!leaves) return refuse("the side after '" + from + ":' has to be L, R, T or B");
        edge.from.side = *leaves;
        cursor.skip_blanks();
        edge.from.arrow = cursor.take("<");
        if (cursor.sees("-[")) {
            cursor.advance();
            const auto label = cursor.take_enclosed("[", "]");
            if (!label || !cursor.take("-")) return refuse("the label of the connection has no end");
            edge.label = std::string(*label);
        } else if (!cursor.take("--")) {
            return refuse("there is no '--'");
        }
        edge.to.arrow = cursor.take(">");
        cursor.skip_blanks();
        const std::optional<Side> arrives = take_side(cursor);
        if (!arrives) return refuse("the side before the second service has to be L, R, T or B");
        edge.to.side = *arrives;
        cursor.skip_blanks();
        if (!cursor.take(":")) return refuse("there is no ':' behind the second side");
        cursor.skip_blanks();
        const std::string to(cursor.take_name());
        cursor.skip_blanks();
        edge.to.group = cursor.take("{group}");
        cursor.skip_blanks();
        if (!cursor.at_end())
            warn(statement.number, "cannot read '" + excerpt(std::string(cursor.rest())) + "' (ignored)");
        const bool starts = find_end(from, statement.number, edge.from);
        const bool arrives_somewhere = find_end(to, statement.number, edge.to);
        if (!starts || !arrives_somewhere) return true;
        if (model_.edges.size() == kMaxEdges)
            throw Error(cworks::validation_failed(at_line(
                document_.type_name(), statement.number, "more than 4096 connections cannot be drawn")));
        model_.edges.push_back(std::move(edge));
        return true;
    }

    /// The service an end names. False, with a message, when there is none.
    bool find_end(const std::string& id, std::size_t line, End& end) const {
        if (const auto it = service_.find(id); it != service_.end()) {
            end.service = it->second;
            return true;
        }
        warn(line, group_.count(id) != 0
                       ? "'" + id + "' is a group; a connection names a service in it, as in "
                             "'service{group}:R' (not drawn)"
                       : "there is no service '" + id + "' above this line (not drawn)");
        return false;
    }

    bool read_align(const SourceLine& statement, Cursor& cursor) {
        Align align;
        align.line = statement.number;
        if (cursor.take_word("column")) align.row = false;
        else if (!cursor.take_word("row")) return false;
        cursor.skip_blanks();
        while (!cursor.at_end()) {
            const std::string id(cursor.take_name());
            if (id.empty()) {
                warn(statement.number,
                     "cannot read '" + excerpt(std::string(cursor.rest())) + "' (ignored)");
                break;
            }
            const auto it = service_.find(id);
            if (it == service_.end())
                warn(statement.number, "there is no service '" + id + "' above this line (ignored)");
            else if (std::find(align.services.begin(), align.services.end(), it->second) == align.services.end())
                align.services.push_back(it->second);
            cursor.skip_blanks();
        }
        if (align.services.size() < 2) {
            warn(statement.number, "align needs at least two services (ignored)");
            return true;
        }
        model_.aligns.push_back(std::move(align));
        return true;
    }

    const Document& document_;
    const RenderOptions& options_;
    Model model_;
    std::map<std::string, int> service_, group_;
    std::vector<std::string> service_parents_, group_parents_;
};

/// The distances of the drawing, as the author's configuration has them.
struct Metrics {
    double icon = 44.0;
    double gap = 56.0;       ///< between two columns or rows
    double group_pad = 20.0; ///< between a group's border and its services
    double border_gap = 32.0; ///< between the borders of two groups
};

Metrics read_metrics(const Document& document, const RenderOptions& options, Font& font) {
    const FrontMatter config(document, options, "architecture");
    Metrics m;
    const auto length = [&](const char* key, double lo, double hi) -> std::optional<double> {
        const std::optional<double> value = config.number(key);
        if (!value) return std::nullopt;
        if (*value >= lo && *value <= hi) return value;
        diagnose_unsupported(options, document.type_name(), 1, key, "out of range");
        return std::nullopt;
    };
    if (const auto v = length("iconSize", 16.0, 256.0)) m.icon = *v;
    if (const auto v = length("fontSize", 6.0, 64.0)) font = font.with_size(*v);
    if (const auto v = length("padding", 0.0, 400.0)) m.group_pad = std::max(16.0, *v);
    if (const auto v = length("nodeSeparation", 0.0, 1000.0)) m.gap = std::max(32.0, *v);
    // Mermaid's default is 1.5; a larger number asks for longer lines.
    if (const auto v = length("idealEdgeLengthMultiplier", 0.1, 20.0)) m.gap = std::max(32.0, m.gap * *v / 1.5);
    if (config.boolean("randomize").value_or(false))
        diagnose_unsupported(options, document.type_name(), 1, "randomize",
                             "the same source always gives the same picture");
    (void)config.number("seed");  // any seed asks for a picture that is always the same
    return m;
}

/// A service as it is drawn: its icon above its name, in one box.
struct Card {
    Label label;
    Label icon_text;
    double w = 0.0, h = 0.0;
    double icon = 0.0;  ///< the side of the icon, 0 for none
};

constexpr double kCardPad = 12.0;
constexpr double kIconGap = 6.0;
constexpr double kJunction = 4.5;       ///< radius of the dot
constexpr double kJunctionCell = 32.0;  ///< a column that has only junctions

/// The columns (or rows) of the grid with the borders of the groups between
/// them, as coordinates.
struct Ruler {
    std::vector<double> start, end;            ///< of each column
    std::vector<std::vector<double>> opening;  ///< borders before column i, the innermost first
    std::vector<std::vector<double>> closing;  ///< borders behind it, the innermost first
};

/// `opens[i]` and `closes[i]` are the number of borders nested directly before
/// and behind column i, `head[i][k]` what the k-th border before it needs
/// inside itself for a title.
Ruler lay_out_ruler(const std::vector<double>& sizes, const std::vector<int>& opens,
                    const std::vector<int>& closes, const std::vector<std::vector<double>>& head,
                    const Metrics& m) {
    Ruler ruler;
    double at = 0.0;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        std::vector<double> opening(static_cast<std::size_t>(opens[i]));
        for (std::size_t k = opening.size(); k-- > 0;) {
            opening[k] = at;
            at += m.group_pad + (i < head.size() && k < head[i].size() ? head[i][k] : 0.0);
        }
        ruler.opening.push_back(std::move(opening));
        ruler.start.push_back(at);
        at += sizes[i];
        ruler.end.push_back(at);
        std::vector<double> closing;
        for (int k = 0; k < closes[i]; ++k) {
            at += m.group_pad;
            closing.push_back(at);
        }
        ruler.closing.push_back(std::move(closing));
        const bool borders = closes[i] > 0 || (i + 1 < sizes.size() && opens[i + 1] > 0);
        at += borders ? m.border_gap : m.gap;
    }
    return ruler;
}

} // namespace

cplot::Scene build_architecture(const Document& source, const RenderOptions& options) {
    const DiagramStyle sty = style_for(options);
    const std::string& type = source.type_name();
    const Model model = Parser(source, options).parse();
    if (model.services.empty())
        throw Error(cworks::validation_failed("architecture: no services"));
    Font font = options.theme.base_font();
    const Metrics metrics = read_metrics(source, options, font);
    const Font title_font = font.with_weight(cplot::FontWeight::Bold);
    const Font small = font.with_size(font.size - 1.0);
    const auto idx = [](int i) { return static_cast<std::size_t>(i); };

    // --- Where the services stand.
    PlaceInput input;
    for (const Service& service : model.services) input.service_group.push_back(service.group);
    std::vector<char> filled(model.groups.size(), 0);
    for (const Group& group : model.groups) input.group_parent.push_back(group.parent);
    for (const Service& service : model.services)
        for (int g = service.group; g >= 0; g = model.groups[idx(g)].parent) filled[idx(g)] = 1;
    // A group without services keeps a cell to itself, so that it is seen.
    for (std::size_t g = model.groups.size(); g-- > 0;) {
        if (filled[g]) continue;
        input.service_group.push_back(static_cast<int>(g));
        for (int up = static_cast<int>(g); up >= 0; up = model.groups[idx(up)].parent) filled[idx(up)] = 1;
    }
    for (const Edge& edge : model.edges)
        input.edges.push_back({{edge.from.service, edge.from.side, edge.from.group},
                               {edge.to.service, edge.to.side, edge.to.group}});
    for (const Align& align : model.aligns) input.aligns.push_back({align.services, align.row});
    const PlaceResult grid = place_services(input);
    for (const BrokenEdge& broken : grid.broken_edges) {
        const Edge& edge = model.edges[idx(broken.edge)];
        const End& near = broken.arriving ? edge.to : edge.from;
        const End& far = broken.arriving ? edge.from : edge.to;
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 at_line(type, edge.line,
                         "'" + model.services[idx(far.service)].id + "' cannot be " + side_name(near.side) + " '" +
                             model.services[idx(near.service)].id +
                             "' as this connection says: other lines contradict it (the connection is led around)"));
    }
    for (const int k : grid.broken_aligns)
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 at_line(type, model.aligns[idx(k)].line,
                         std::string("the services cannot stand in one ") +
                             (model.aligns[idx(k)].row ? "row" : "column") +
                             " in this order: other lines contradict it"));

    // --- How large everything is.
    std::vector<int> most_ends(model.services.size(), 0);  // at one side of each service
    {
        std::vector<std::array<int, 4>> ends(model.services.size(), std::array<int, 4>{});
        for (const Edge& edge : model.edges)
            for (const End* end : {&edge.from, &edge.to})
                if (!end->group)
                    most_ends[idx(end->service)] =
                        std::max(most_ends[idx(end->service)],
                                 ++ends[idx(end->service)][static_cast<std::size_t>(end->side)]);
    }
    std::vector<Card> cards;
    std::vector<double> col_size(idx(grid.cols), kJunctionCell), row_size(idx(grid.rows), kJunctionCell);
    for (std::size_t i = 0; i < model.services.size(); ++i) {
        const Service& service = model.services[i];
        Card card;
        if (!service.junction) {
            const LabelSite site{&options, type, service.line};
            card.label = make_label(service.label, site, {font, std::max(120.0, metrics.icon * 1.8)});
            if (!service.icon.empty() || !service.icon_text.empty()) card.icon = metrics.icon;
            if (service.icon.empty() && !service.icon_text.empty())
                card.icon_text = make_label(service.icon_text, site, {small, metrics.icon * 1.5});
            const double icon_w = std::max(card.icon, card.icon_text.empty() ? 0.0 : card.icon_text.width() + 12.0);
            const double icon_h = std::max(card.icon, card.icon_text.empty() ? 0.0 : card.icon_text.height() + 8.0);
            card.w = std::max({card.label.width(), icon_w, 60.0}) + 2.0 * kCardPad;
            card.h = card.label.height() + (icon_h > 0.0 ? icon_h + kIconGap : 0.0) + 2.0 * kCardPad;
        }
        // The lines of each side of a junction need room to reach the dot
        // without meeting those of the next side: a square with place for
        // the side that has most of them.
        if (service.junction)
            card.w = card.h = kJunctionCell + 14.0 * std::max(0, most_ends[i] - 1);
        const GridSpot& spot = grid.services[i];
        col_size[idx(spot.col)] = std::max(col_size[idx(spot.col)], card.w);
        row_size[idx(spot.row)] = std::max(row_size[idx(spot.row)], card.h);
        cards.push_back(std::move(card));
    }
    for (std::size_t i = model.services.size(); i < grid.services.size(); ++i) {
        const GridSpot& spot = grid.services[i];
        col_size[idx(spot.col)] = std::max(col_size[idx(spot.col)], 72.0);
        row_size[idx(spot.row)] = std::max(row_size[idx(spot.row)], 40.0);
    }
    constexpr double kTitleIcon = 18.0, kTitlePad = 10.0;
    std::vector<Label> titles;
    for (const Group& group : model.groups)
        titles.push_back(make_label(group.label, {&options, type, group.line}, {title_font, 260.0}));
    const auto title_height = [&](std::size_t g) { return std::max(titles[g].height(), kTitleIcon) + 14.0; };

    // How many borders lie one inside the other at each side of each group.
    const std::size_t groups = model.groups.size();
    std::vector<int> left(groups, 1), right(groups, 1), top(groups, 1), bottom(groups, 1);
    std::vector<int> col_opens(idx(grid.cols), 0), col_closes = col_opens;
    std::vector<int> row_opens(idx(grid.rows), 0), row_closes = row_opens;
    for (std::size_t g = groups; g-- > 0;) {
        const GridArea& area = grid.groups[g];
        const auto note = [](std::vector<int>& most, int at, int level) {
            most[static_cast<std::size_t>(at)] = std::max(most[static_cast<std::size_t>(at)], level);
        };
        note(col_opens, area.col_lo, left[g]);
        note(col_closes, area.col_hi, right[g]);
        note(row_opens, area.row_lo, top[g]);
        note(row_closes, area.row_hi, bottom[g]);
        const int parent = model.groups[g].parent;
        if (parent < 0) continue;
        const GridArea& around = grid.groups[idx(parent)];
        if (around.col_lo == area.col_lo) left[idx(parent)] = std::max(left[idx(parent)], left[g] + 1);
        if (around.col_hi == area.col_hi) right[idx(parent)] = std::max(right[idx(parent)], right[g] + 1);
        if (around.row_lo == area.row_lo) top[idx(parent)] = std::max(top[idx(parent)], top[g] + 1);
        if (around.row_hi == area.row_hi) bottom[idx(parent)] = std::max(bottom[idx(parent)], bottom[g] + 1);
    }
    std::vector<std::vector<double>> heads(idx(grid.rows));
    for (std::size_t g = 0; g < groups; ++g) {
        std::vector<double>& head = heads[idx(grid.groups[g].row_lo)];
        head.resize(std::max(head.size(), idx(top[g])), 0.0);
        head[idx(top[g] - 1)] = std::max(head[idx(top[g] - 1)], title_height(g));
    }
    const Ruler across = lay_out_ruler(col_size, col_opens, col_closes, {}, metrics);
    const Ruler down = lay_out_ruler(row_size, row_opens, row_closes, heads, metrics);

    // --- The lines.
    OrthoGraph graph;
    for (std::size_t i = 0; i < grid.services.size(); ++i) {
        const std::size_t col = idx(grid.services[i].col), row = idx(grid.services[i].row);
        OrthoBox box;
        box.rect = {across.start[col], down.start[row], across.end[col] - across.start[col],
                    down.end[row] - down.start[row]};
        box.frame = input.service_group[i];
        box.centered = i < model.services.size() && model.services[i].junction;
        graph.boxes.push_back(box);
    }
    for (std::size_t g = 0; g < groups; ++g) {
        const GridArea& area = grid.groups[g];
        OrthoFrame frame;
        const double x = across.opening[idx(area.col_lo)][idx(left[g] - 1)];
        const double y = down.opening[idx(area.row_lo)][idx(top[g] - 1)];
        frame.rect = {x, y, across.closing[idx(area.col_hi)][idx(right[g] - 1)] - x,
                      down.closing[idx(area.row_hi)][idx(bottom[g] - 1)] - y};
        frame.parent = model.groups[g].parent;
        frame.title_band = heads[idx(area.row_lo)][idx(top[g] - 1)];
        frame.title = {titles[g].width() + 2.0 * kTitlePad +
                           (model.groups[g].icon.empty() ? 0.0 : kTitleIcon + kIconGap),
                       title_height(g)};
        graph.frames.push_back(frame);
    }
    std::vector<Label> labels;
    for (const Edge& edge : model.edges) {
        labels.push_back(edge.label.empty() ? Label()
                                            : make_label(edge.label, {&options, type, edge.line}, {small, 160.0}));
        const auto end_of = [&](const End& end) {
            OrthoEnd out;
            out.side = end.side;
            out.is_frame = end.group;
            out.index = end.group ? model.services[idx(end.service)].group : end.service;
            if (end.group) out.beside = end.service;
            return out;
        };
        graph.edges.push_back({end_of(edge.from), end_of(edge.to), {labels.back().width(), labels.back().height()}, edge.line});
    }
    graph.type = type;
    const OrthoResult layout = layout_ortho(graph);

    // --- The drawing.
    constexpr double kEdgeOfPage = 20.0;
    Canvas canvas;
    canvas.background = sty.page;
    canvas.width = layout.width + 2.0 * kEdgeOfPage;
    canvas.height = layout.height + 2.0 * kEdgeOfPage;
    const auto moved = [&](RectF r) { return RectF{r.x + kEdgeOfPage, r.y + kEdgeOfPage, r.w, r.h}; };
    const auto link_on = [&](const std::string& id, const RectF& rect) {
        if (const LinkDirective* link = find_link(model.links, {id}))
            canvas.add_link(rect, link->href, link->title, link->target);
    };
    for (std::size_t g = 0; g < groups; ++g) {
        const RectF rect = moved(layout.frames[g]);
        ShapeStyle frame;
        frame.fill = sty.entity_stroke.with_alpha(0.05);
        frame.stroke = sty.entity_stroke;
        frame.stroke_width = 1.2;
        frame.dash = cplot::DashPattern{{5.0, 3.0}};
        canvas.rounded_rect(rect, 8.0, frame);
        if (options.regions != nullptr)
            options.regions->push_back({model.groups[g].id, 2 /* HitRole::Group */, rect, {}, {}, {},
                                        model.groups[g].line});
    }
    // A junction is a dot, and the lines go on through its cell to the dot.
    const auto middle = [](const RectF& r) { return Point{r.x + r.w / 2.0, r.y + r.h / 2.0}; };
    std::vector<std::vector<Point>> routes = layout.routes;
    std::vector<ShapeEnd> dots;
    for (std::size_t k = 0; k < model.edges.size(); ++k) {
        for (Point& p : routes[k]) p = {p.x + kEdgeOfPage, p.y + kEdgeOfPage};
        for (const bool at_front : {true, false}) {
            const End& end = at_front ? model.edges[k].from : model.edges[k].to;
            if (end.group || !model.services[idx(end.service)].junction) continue;
            const Point at = middle(moved(layout.boxes[idx(end.service)]));
            dots.push_back({k, at_front, end.service, at, circle_outline(at, kJunction)});
        }
    }
    std::vector<RectF> texts;
    for (const RectF& label : layout.label_rects) texts.push_back(moved(label));
    meet_outlines(routes, dots, texts);
    std::vector<RectF> title_texts;
    for (std::size_t g = 0; g < groups; ++g) {
        const RectF place = moved(layout.titles[g]);
        title_texts.push_back({place.x + kTitlePad, place.y + 7.0, place.w - 2.0 * kTitlePad, title_height(g) - 14.0});
    }
    const std::vector<std::vector<RectF>> jumps = line_jumps(routes, options, type);
    for (std::size_t k = 0; k < model.edges.size(); ++k) {
        const Edge& edge = model.edges[k];
        const std::vector<Point>& route = routes[k];
        if (route.size() < 2) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(type, edge.line, "there is no way for this connection (not drawn)"));
            continue;
        }
        ShapeStyle line;
        line.stroke = sty.edge;
        line.stroke_width = 1.4;
        std::vector<RectF> gaps = jumps[k];
        const RectF label = moved(layout.label_rects[k]);
        if (label.w > 0.0) gaps.push_back(label);
        std::vector<Point> drawn = route;
        if (edge.to.arrow) drawn = retract_end(std::move(drawn), 8.0);
        if (edge.from.arrow) {
            std::reverse(drawn.begin(), drawn.end());
            drawn = retract_end(std::move(drawn), 8.0);
            std::reverse(drawn.begin(), drawn.end());
        }
        canvas.polyline_around(drawn, gaps, line);
        if (edge.to.arrow) canvas.arrow_head(route.back(), route[route.size() - 2], 9.0, 8.0, sty.edge);
        if (edge.from.arrow) canvas.arrow_head(route.front(), route[1], 9.0, 8.0, sty.edge);
        if (label.w > 0.0) labels[k].draw(canvas, middle(label), sty.text);
        if (options.regions != nullptr) {
            DrawnRegion region;
            region.key = "#" + std::to_string(k);
            region.role = 1;  // HitRole::Edge
            double x0 = route.front().x, y0 = route.front().y, x1 = x0, y1 = y0;
            for (const Point p : route) {
                x0 = std::min(x0, p.x);
                y0 = std::min(y0, p.y);
                x1 = std::max(x1, p.x);
                y1 = std::max(y1, p.y);
            }
            region.bounds = {x0, y0, x1 - x0, y1 - y0};
            region.path = route;
            region.line = edge.line;
            options.regions->push_back(std::move(region));
        }
    }
    for (std::size_t g = 0; g < groups; ++g) {
        const Group& group = model.groups[g];
        const RectF place = moved(layout.titles[g]);
        double x = title_texts[g].x;
        const double y = middle(title_texts[g]).y;
        if (!group.icon.empty()) {
            draw_architecture_icon(canvas, group.icon, {x + kTitleIcon / 2.0, y}, kTitleIcon, sty.text,
                                   sty.node_fill);
            x += kTitleIcon + kIconGap;
        }
        titles[g].draw(canvas, {x, y}, sty.text, HAlign::Left, VAlign::Middle);
        link_on(group.id, {place.x, place.y, place.w, title_height(g)});
    }
    for (std::size_t i = 0; i < model.services.size(); ++i) {
        const Service& service = model.services[i];
        const Card& card = cards[i];
        RectF rect = moved(layout.boxes[i]);
        const Point center = middle(rect);
        if (service.junction) {
            ShapeStyle dot;
            dot.fill = sty.edge;
            canvas.circle(center, kJunction, dot);
            rect = {center.x - kJunction, center.y - kJunction, 2.0 * kJunction, 2.0 * kJunction};
        } else {
            ShapeStyle box;
            box.fill = sty.node_fill;
            box.stroke = sty.node_stroke;
            box.stroke_width = 1.0;
            canvas.rounded_rect(rect, 6.0, box);
            const double icon_h = card.icon <= 0.0 ? 0.0
                                  : card.icon_text.empty() ? card.icon
                                                           : std::max(card.icon, card.icon_text.height() + 8.0);
            const double content = card.label.height() + (icon_h > 0.0 ? icon_h + kIconGap : 0.0);
            double y = center.y - content / 2.0;
            if (icon_h > 0.0) {
                const Point at{center.x, y + icon_h / 2.0};
                if (card.icon_text.empty()) {
                    draw_architecture_icon(canvas, service.icon, at, card.icon, sty.text, sty.label_mask);
                } else {
                    ShapeStyle plate;
                    plate.fill = sty.label_mask;
                    plate.stroke = sty.text;
                    const double w = std::max(card.icon, card.icon_text.width() + 12.0);
                    canvas.rounded_rect({at.x - w / 2.0, at.y - icon_h / 2.0, w, icon_h}, 4.0, plate);
                    card.icon_text.draw(canvas, at, sty.text);
                }
                y += icon_h + kIconGap;
            }
            card.label.draw(canvas, {center.x, y}, sty.text, HAlign::Center, VAlign::Top);
        }
        if (options.regions != nullptr)
            options.regions->push_back(
                {service.id, 0 /* HitRole::Node */, rect, {}, {}, {}, service.line});
        link_on(service.id, rect);
    }
    return canvas.bake();
}

} // namespace cdiagram::detail
