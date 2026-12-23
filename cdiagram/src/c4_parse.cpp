// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The C4 diagrams are written in the macros of C4-PlantUML:
//
//     Container_Boundary(web, "Web shop") {
//         Container(api, "API", "C++", "Answers requests")
//     }
//     Rel(user, api, "Uses", $techn="HTTPS")
//
// Every macro takes a list of parameters, by position or, with a `$`, by
// name. The table below states the lists of all of them once, and the reader
// fills them in; what a macro does with them follows afterwards.

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "c4_model.hpp"
#include "cdiagram/error.hpp"
#include "cursor.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"

namespace cdiagram::detail::c4 {

namespace {

constexpr std::size_t kMaxElements = 1024;
constexpr std::size_t kMaxRelations = 4096;
constexpr std::size_t kMaxBoundaries = 128;
constexpr int kMaxInRow = 1024;

enum class Kind {
    Element, Boundary, Relation, IndexedRelation, ElementStyle, RelationStyle, LayoutConfig,
    /// In C4-PlantUML, and named in Mermaid's documentation as not supported.
    Unsupported,
};

struct Macro {
    std::string_view name;
    Kind kind;
    /// Its parameters in order.
    std::vector<std::string_view> parameters;
};

const std::vector<std::string_view> kPerson = {"alias", "label", "descr", "sprite", "tags", "link"};
const std::vector<std::string_view> kContainer = {"alias", "label", "techn", "descr", "sprite", "tags", "link"};
const std::vector<std::string_view> kTypedBoundary = {"alias", "label", "tags", "link"};
const std::vector<std::string_view> kNode = {"alias", "label", "type", "descr", "sprite", "tags", "link"};
const std::vector<std::string_view> kRelation = {"from", "to", "label", "techn", "descr", "sprite", "tags", "link"};

const std::vector<Macro>& macros() {
    static const std::vector<Macro> all = [] {
        std::vector<Macro> list;
        for (const char* name : {"Person", "Person_Ext", "System", "System_Ext", "SystemDb",
                                 "SystemDb_Ext", "SystemQueue", "SystemQueue_Ext"})
            list.push_back({name, Kind::Element, kPerson});
        for (const char* name : {"Container", "Container_Ext", "ContainerDb", "ContainerDb_Ext",
                                 "ContainerQueue", "ContainerQueue_Ext", "Component", "Component_Ext",
                                 "ComponentDb", "ComponentDb_Ext", "ComponentQueue", "ComponentQueue_Ext"})
            list.push_back({name, Kind::Element, kContainer});
        list.push_back({"Boundary", Kind::Boundary, {"alias", "label", "type", "tags", "link"}});
        for (const char* name : {"Enterprise_Boundary", "System_Boundary", "Container_Boundary"})
            list.push_back({name, Kind::Boundary, kTypedBoundary});
        for (const char* name : {"Deployment_Node", "Node", "Node_L", "Node_R"})
            list.push_back({name, Kind::Boundary, kNode});
        for (const char* name : {"Rel", "BiRel", "Rel_U", "Rel_Up", "Rel_D", "Rel_Down", "Rel_L",
                                 "Rel_Left", "Rel_R", "Rel_Right", "Rel_Back"})
            list.push_back({name, Kind::Relation, kRelation});
        std::vector<std::string_view> indexed = {"index"};
        indexed.insert(indexed.end(), kRelation.begin(), kRelation.end());
        list.push_back({"RelIndex", Kind::IndexedRelation, indexed});
        list.push_back({"UpdateElementStyle", Kind::ElementStyle,
                        {"elementName", "bgColor", "fontColor", "borderColor", "shadowing", "shape",
                         "sprite", "techn", "legendText", "legendSprite"}});
        list.push_back({"UpdateRelStyle", Kind::RelationStyle,
                        {"from", "to", "textColor", "lineColor", "offsetX", "offsetY"}});
        list.push_back({"UpdateLayoutConfig", Kind::LayoutConfig, {"c4ShapeInRow", "c4BoundaryInRow"}});
        for (const char* name :
             {"AddElementTag", "AddRelTag", "AddBoundaryTag", "SHOW_LEGEND", "SHOW_FLOATING_LEGEND",
              "HIDE_STEREOTYPE", "LAYOUT_TOP_DOWN", "LAYOUT_LEFT_RIGHT", "LAYOUT_LANDSCAPE",
              "LAYOUT_WITH_LEGEND", "Lay_U", "Lay_Up", "Lay_D", "Lay_Down", "Lay_L", "Lay_Left",
              "Lay_R", "Lay_Right", "Lay_Distance", "UpdateBoundaryStyle", "UpdateLegendTitle",
              "SetPropertyHeader", "AddProperty", "WithoutPropertyHeader", "Rel_Neighbor",
              "Rel_Back_Neighbor", "BiRel_Neighbor", "increment", "setIndex"})
            list.push_back({name, Kind::Unsupported, {}});
        return list;
    }();
    return all;
}

/// The parameters of one use of a macro, by name.
using Values = std::map<std::string, std::string, std::less<>>;

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options)
        : document_(document), options_(options) {
        for (const Macro& macro : macros())
            if (macro.kind != Kind::Unsupported) known_.emplace_back(macro.name);
        known_.emplace_back("click");
    }

    Model run() {
        const std::vector<SourceLine>& statements = document_.statements();
        model_.numbered = !statements.empty() && starts_word(statements.front().text, "C4Dynamic");
        read_configuration();
        for_each_statement(document_, options_, known_,
                           [&](const SourceLine& statement) { return read(statement); });
        for (const int open : around_)
            warn(boundary(open).line, "'" + boundary(open).alias + "' has no closing '}'");
        for (PendingRelation& pending : relations_) resolve(pending);
        for (const auto& [line, values] : element_styles_) style_element(line, values);
        for (const auto& [line, values] : relation_styles_) style_relation(line, values);
        for (const auto& [ref, link] : model_.links)
            if (known_as_.count(ref) == 0)
                diagnose(options_, cworks::Diagnostic::Severity::Warning,
                         at_line(document_.type_name(), link.line, "there is no element '" + ref + "' to link (ignored)"));
        return std::move(model_);
    }

private:
    struct PendingRelation {
        Relation relation;
        std::string from, to;
    };

    Boundary& boundary(int i) { return model_.boundaries[static_cast<std::size_t>(i)]; }

    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(document_.type_name(), line, what));
    }

    bool read(const SourceLine& statement) {
        if (read_click_statement(statement, options_, document_.type_name(), model_.links)) return true;
        // Several macros and braces may stand on one line.
        Cursor cursor(statement.text);
        bool first = true;
        for (cursor.skip_blanks(); !cursor.at_end(); cursor.skip_blanks(), first = false) {
            if (cursor.take("{")) {
                if (opened_ < 0) {
                    warn(statement.number, "'{' without a boundary in front of it (ignored)");
                    continue;
                }
                around_.push_back(opened_);
                opened_ = -1;
                continue;
            }
            if (cursor.take("}")) {
                opened_ = -1;
                if (around_.empty()) warn(statement.number, "'}' closes nothing (ignored)");
                else around_.pop_back();
                continue;
            }
            // A boundary without braces is drawn, and empty.
            opened_ = -1;
            const std::size_t from = cursor.position();
            const std::string name(cursor.take_name());
            cursor.skip_blanks();
            if (name.empty() || cursor.peek() != '(') {
                if (name == "direction") {
                    diagnose_unsupported(options_, document_.type_name(), statement.number, "direction",
                                         "elements stand in the order of their statements");
                    return true;
                }
                if (first) return false;
                cursor.go(from);
                warn(statement.number, "cannot read '" + excerpt(std::string(cursor.rest())) + "' (ignored)");
                return true;
            }
            const auto macro = std::find_if(macros().begin(), macros().end(),
                                            [&](const Macro& m) { return m.name == name; });
            if (macro == macros().end()) {
                if (first) return false;
                warn(statement.number, "unrecognized macro '" + excerpt(name) + "' (ignored)");
                return true;
            }
            Values values;
            if (!read_arguments(cursor, *macro, statement.number, values)) {
                warn(statement.number, "the parameters of " + name + " have no closing ')' (ignored)");
                return true;
            }
            use(*macro, values, statement.number);
        }
        return true;
    }

    /// `(a, "b", $c="d")`. False when it does not end.
    bool read_arguments(Cursor& cursor, const Macro& macro, std::size_t line, Values& values) {
        cursor.advance();  // the "("
        std::size_t position = 0;
        while (true) {
            cursor.skip_blanks();
            if (cursor.at_end()) return false;
            if (cursor.take(")")) return true;
            std::string name;
            if (cursor.peek() == '$') {
                const std::size_t start = cursor.position();
                cursor.advance();
                name = std::string(cursor.take_name());
                cursor.skip_blanks();
                if (name.empty() || !cursor.take("=")) {
                    name.clear();
                    cursor.go(start);
                }
                cursor.skip_blanks();
            }
            std::string value;
            if (cursor.peek() == '"') {
                const auto text = cursor.take_quoted();
                if (!text) return false;
                value = std::string(*text);
                cursor.skip_blanks();
                if (cursor.at_end()) return false;
                if (cursor.peek() != ',' && cursor.peek() != ')') {
                    const std::string extra = take_bare(cursor);
                    warn(line, "cannot read '" + excerpt(extra) + "' behind a quoted parameter (ignored)");
                }
            } else {
                value = take_bare(cursor);
            }
            if (cursor.at_end()) return false;
            store(macro, name, position, std::move(value), line, values);
            if (name.empty()) ++position;
            cursor.take(",");
        }
    }

    /// Text without quotes, up to the comma or the bracket that ends it.
    static std::string take_bare(Cursor& cursor) {
        const std::size_t from = cursor.position();
        int depth = 0;
        for (; !cursor.at_end(); cursor.advance()) {
            const char c = cursor.peek();
            if (depth == 0 && (c == ',' || c == ')')) break;
            if (c == '(') ++depth;
            if (c == ')') --depth;
        }
        return cworks::trim(std::string(cursor.between(from, cursor.position())));
    }

    void store(const Macro& macro, const std::string& name, std::size_t position, std::string value,
               std::size_t line, Values& values) {
        const std::vector<std::string_view>& parameters = macro.parameters;
        if (macro.kind == Kind::Unsupported) return;
        const auto set = [&](const std::string& parameter) {
            const auto [at, first] = values.try_emplace(parameter);
            if (!first && at->second != value)
                warn(line, std::string(macro.name) + " has '" + parameter + "' twice; '" + excerpt(value) +
                               "' counts, not '" + excerpt(at->second) + "'");
            at->second = std::move(value);
        };
        if (!name.empty()) {
            if (std::find(parameters.begin(), parameters.end(), name) == parameters.end()) {
                diagnose_unsupported(options_, document_.type_name(), line, "$" + name,
                                     std::string(macro.name) + " has no such parameter");
                return;
            }
            set(name);
        } else if (position < parameters.size()) {
            if (!value.empty()) set(std::string(parameters[position]));
        } else {
            warn(line, std::string(macro.name) + " has no parameter for '" + excerpt(value) + "' (ignored)");
        }
    }

    static std::string value_of(const Values& values, std::string_view name) {
        const auto it = values.find(name);
        return it == values.end() ? std::string() : it->second;
    }

    void use(const Macro& macro, const Values& values, std::size_t line) {
        static constexpr std::pair<const char*, const char*> kWithoutEffect[] = {
            {"sprite", "there are no sprites"},        {"tags", "there are no tags"},
            {"legendText", "there is no legend"},      {"legendSprite", "there is no legend"},
            {"shadowing", "there are no shadows"},     {"shape", "every kind of element has its own shape"},
        };
        for (const auto& [name, why] : kWithoutEffect)
            if (!value_of(values, name).empty())
                diagnose_unsupported(options_, document_.type_name(), line, std::string("$") + name, why);
        switch (macro.kind) {
        case Kind::Element: return declare_element(macro, values, line);
        case Kind::Boundary: return declare_boundary(macro, values, line);
        case Kind::Relation:
        case Kind::IndexedRelation: return relate(macro, values, line);
        case Kind::ElementStyle: element_styles_.push_back({line, values}); return;
        case Kind::RelationStyle: relation_styles_.push_back({line, values}); return;
        case Kind::LayoutConfig: return configure(values, line);
        case Kind::Unsupported:
            diagnose_unsupported(options_, document_.type_name(), line, macro.name,
                                 "it is not in Mermaid's C4 diagrams either");
            return;
        }
    }

    /// The alias a macro declares; empty, with a message, when it cannot.
    std::string new_alias(const Macro& macro, const Values& values, std::size_t line) {
        std::string alias = value_of(values, "alias");
        if (alias.empty()) {
            warn(line, std::string(macro.name) + " needs an alias (ignored)");
        } else if (known_as_.count(alias) != 0) {
            warn(line, "'" + alias + "' is already declared (kept the first)");
            alias.clear();
        }
        return alias;
    }

    void add_link(const std::string& alias, const Values& values) {
        const std::string href = value_of(values, "link");
        if (href.empty()) return;
        LinkDirective link;
        link.href = href;
        model_.links.emplace(alias, std::move(link));
    }

    void declare_element(const Macro& macro, const Values& values, std::size_t line) {
        const std::string alias = new_alias(macro, values, line);
        if (alias.empty()) return;
        if (model_.elements.size() == kMaxElements)
            throw Error(cworks::validation_failed(
                at_line(document_.type_name(), line, "more than 1024 elements cannot be drawn")));
        Element element;
        element.alias = alias;
        element.label = value_of(values, "label");
        if (element.label.empty()) element.label = alias;
        element.technology = value_of(values, "techn");
        element.description = value_of(values, "descr");
        std::string_view name = macro.name;
        const auto cut = [&](std::string_view end) {
            if (name.size() < end.size() || name.substr(name.size() - end.size()) != end) return false;
            name.remove_suffix(end.size());
            return true;
        };
        element.external = cut("_Ext");
        if (cut("Db")) element.form = Form::Database;
        else if (cut("Queue")) element.form = Form::Queue;
        element.level = name == "Person" ? Level::Person
                        : name == "System" ? Level::System
                        : name == "Container" ? Level::Container : Level::Component;
        element.boundary = around_.empty() ? -1 : around_.back();
        element.line = line;
        known_as_[alias] = {static_cast<int>(model_.elements.size()), false};
        model_.elements.push_back(std::move(element));
        add_link(alias, values);
    }

    void declare_boundary(const Macro& macro, const Values& values, std::size_t line) {
        if (model_.boundaries.size() == kMaxBoundaries)
            throw Error(cworks::validation_failed(
                at_line(document_.type_name(), line, "more than 128 boundaries cannot be drawn")));
        std::string alias = new_alias(macro, values, line);
        Boundary made;
        made.alias = alias;
        made.label = value_of(values, "label");
        if (made.label.empty()) made.label = value_of(values, "alias");
        made.type = value_of(values, "type");
        made.description = value_of(values, "descr");
        if (macro.name == "Enterprise_Boundary") made.type = "ENTERPRISE";
        else if (macro.name == "System_Boundary") made.type = "SYSTEM";
        else if (macro.name == "Container_Boundary") made.type = "CONTAINER";
        made.deployment = macro.name.find("Boundary") == std::string_view::npos;
        if (macro.name == "Node_R") made.align = TitleAlign::Right;
        made.parent = around_.empty() ? -1 : around_.back();
        made.line = line;
        opened_ = static_cast<int>(model_.boundaries.size());
        // One without a usable alias still frames what is in it.
        if (!alias.empty()) {
            known_as_[alias] = {opened_, true};
            add_link(alias, values);
        }
        model_.boundaries.push_back(std::move(made));
    }

    void relate(const Macro& macro, const Values& values, std::size_t line) {
        PendingRelation pending;
        pending.from = value_of(values, "from");
        pending.to = value_of(values, "to");
        if (pending.from.empty() || pending.to.empty()) {
            warn(line, std::string(macro.name) + " needs two elements (ignored)");
            return;
        }
        if (relations_.size() == kMaxRelations)
            throw Error(cworks::validation_failed(
                at_line(document_.type_name(), line, "more than 4096 relations cannot be drawn")));
        Relation& relation = pending.relation;
        relation.label = value_of(values, "label");
        relation.technology = value_of(values, "techn");
        relation.description = value_of(values, "descr");
        relation.line = line;
        const std::string_view name = macro.name;
        if (name == "BiRel") relation.head_at_start = true;
        if (name == "Rel_Back") {
            relation.head_at_start = true;
            relation.head_at_end = false;
        }
        if (name == "Rel_U" || name == "Rel_Up") relation.side = Side::Top;
        if (name == "Rel_D" || name == "Rel_Down") relation.side = Side::Bottom;
        if (name == "Rel_L" || name == "Rel_Left") relation.side = Side::Left;
        if (name == "Rel_R" || name == "Rel_Right") relation.side = Side::Right;
        if (!value_of(values, "link").empty())
            diagnose_unsupported(options_, document_.type_name(), line, "$link", "a line has no link");
        relations_.push_back(std::move(pending));
    }

    /// The relations are looked up when everything is declared, because they
    /// may stand before their elements.
    void resolve(PendingRelation& pending) {
        for (const auto& [alias, end] : {std::pair{&pending.from, &pending.relation.from},
                                         std::pair{&pending.to, &pending.relation.to}}) {
            const auto it = known_as_.find(*alias);
            if (it == known_as_.end()) {
                warn(pending.relation.line, "there is no element '" + *alias + "' (relation not drawn)");
                return;
            }
            *end = it->second;
        }
        model_.relations.push_back(std::move(pending.relation));
    }

    std::optional<Color> color(const Values& values, std::string_view name, std::size_t line) const {
        const std::string value = value_of(values, name);
        if (value.empty()) return std::nullopt;
        std::optional<Color> parsed = cplot::parse_css_color(value);
        if (!parsed) warn(line, "unrecognized colour '" + excerpt(value) + "' (ignored)");
        return parsed;
    }

    void style_element(std::size_t line, const Values& values) {
        const std::string alias = value_of(values, "elementName");
        const auto it = known_as_.find(alias);
        if (it == known_as_.end()) {
            warn(line, "there is no element '" + alias + "' to style (ignored)");
            return;
        }
        const std::optional<Color> fill = color(values, "bgColor", line), ink = color(values, "fontColor", line),
                                   border = color(values, "borderColor", line);
        const auto apply = [&](auto& target) {
            if (fill) target.fill = fill;
            if (ink) target.ink = ink;
            if (border) target.border = border;
        };
        if (it->second.boundary) {
            apply(boundary(it->second.index));
        } else {
            Element& element = model_.elements[static_cast<std::size_t>(it->second.index)];
            apply(element);
            if (const std::string technology = value_of(values, "techn"); !technology.empty())
                element.technology = technology;
        }
    }

    void style_relation(std::size_t line, const Values& values) {
        const std::string from = value_of(values, "from"), to = value_of(values, "to");
        const auto a = known_as_.find(from), b = known_as_.find(to);
        const std::optional<Color> text = color(values, "textColor", line), stroke = color(values, "lineColor", line);
        const auto offset = [&](const char* name) -> std::optional<double> {
            const std::string value = value_of(values, name);
            double parsed = 0.0;
            if (value.empty()) return std::nullopt;
            if (parse_number(value, parsed) && parsed >= -10000.0 && parsed <= 10000.0) return parsed;
            warn(line, std::string(name) + " has to be a number of pixels (ignored)");
            return std::nullopt;
        };
        const std::optional<double> dx = offset("offsetX"), dy = offset("offsetY");
        bool found = false;
        if (a != known_as_.end() && b != known_as_.end())
            for (Relation& relation : model_.relations) {
                const auto is = [](const End& end, const End& other) {
                    return end.index == other.index && end.boundary == other.boundary;
                };
                if (!is(relation.from, a->second) || !is(relation.to, b->second)) continue;
                found = true;
                if (text) relation.text_color = text;
                if (stroke) relation.line_color = stroke;
                if (dx) relation.offset_x = *dx;
                if (dy) relation.offset_y = *dy;
            }
        if (!found)
            warn(line, "there is no relation from '" + from + "' to '" + to + "' to style (ignored)");
    }

    /// `config.c4`, which UpdateLayoutConfig may still change.
    void read_configuration() {
        const FrontMatter config(document_, options_, "c4");
        model_.wrap = config.boolean("wrap").value_or(config.shared_boolean("wrap").value_or(true));
        const auto read_count = [&](const char* key, int& target) {
            const std::optional<double> count = config.number(key);
            if (!count) return;
            if (*count >= 1.0 && *count <= kMaxInRow) target = static_cast<int>(*count);
            else warn(1, std::string(key) + " has to be a number from 1 to 1024 (ignored)");
        };
        read_count("c4ShapeInRow", model_.shapes_in_row);
        read_count("c4BoundaryInRow", model_.boundaries_in_row);
    }

    void configure(const Values& values, std::size_t line) {
        const auto read_count = [&](const char* name, int& target) {
            const std::string value = value_of(values, name);
            if (value.empty()) return;
            const std::optional<int> count = whole_number(value);
            if (!count || *count < 1 || *count > kMaxInRow) {
                warn(line, std::string(name) + " has to be a number from 1 to 1024 (ignored)");
                return;
            }
            once_(options_, document_.type_name(), line, name);
            target = *count;
        };
        read_count("c4ShapeInRow", model_.shapes_in_row);
        read_count("c4BoundaryInRow", model_.boundaries_in_row);
    }

    const Document& document_;
    const RenderOptions& options_;
    OncePerDiagram once_;
    std::vector<std::string> known_;
    Model model_;
    std::map<std::string, End> known_as_;
    std::vector<int> around_;  ///< the open boundaries, the innermost last
    int opened_ = -1;          ///< a boundary whose `{` is still to come
    std::vector<PendingRelation> relations_;
    std::vector<std::pair<std::size_t, Values>> element_styles_, relation_styles_;
};

} // namespace

Model parse(const Document& document, const RenderOptions& options) {
    return Parser(document, options).run();
}

} // namespace cdiagram::detail::c4
