// ckplots tests — class diagrams: names, members, relations and their ends
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <chrono>
#include <string>
#include <vector>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "class_model.hpp"
#include "relation_probe.hpp"

using probe::beside;
using probe::Drawing;
using probe::drawn;
using probe::ends;
using probe::inside;
using probe::region;
using probe::relation;

namespace {

/// The examples of https://mermaid.js.org/syntax/classDiagram.html, every one
/// of which has to be drawn without a complaint.
const std::vector<const char*>& documented() {
    static const std::vector<const char*> all = {
        "---\ntitle: Animal example\n---\nclassDiagram\n    note \"From Duck till Zebra\"\n    Animal <|-- Duck\n"
        "    note for Duck \"can fly<br>can swim<br>can dive<br>can help in debugging\"\n    Animal <|-- Fish\n"
        "    Animal <|-- Zebra\n    Animal : +int age\n    Animal : +String gender\n    Animal: +isMammal()\n"
        "    Animal: +mate()\n    class Duck{\n        +String beakColor\n        +swim()\n        +quack()\n    }\n"
        "    class Fish{\n        -int sizeInFeet\n        -canEat()\n    }\n    class Zebra{\n"
        "        +bool is_wild\n        +run()\n    }\n",
        "---\ntitle: Bank example\n---\nclassDiagram\n    class BankAccount\n    BankAccount : +String owner\n"
        "    BankAccount : +Bigdecimal balance\n    BankAccount : +deposit(amount)\n"
        "    BankAccount : +withdrawal(amount)\n",
        "classDiagram\n    class Animal\n    Vehicle <|-- Car\n",
        "classDiagram\n    class Animal[\"Animal with a label\"]\n    class Car[\"Car with *! symbols\"]\n"
        "    Animal --> Car\n",
        "classDiagram\n    class `Animal Class!`\n    class `Car Class`\n    `Animal Class!` --> `Car Class`\n",
        "classDiagram\nclass BankAccount{\n    +String owner\n    +BigDecimal balance\n    +deposit(amount) bool\n"
        "    +withdrawal(amount) int\n}\n",
        "classDiagram\nclass Square~Shape~{\n    int id\n    List~int~ position\n    setPoints(List~int~ points)\n"
        "    getPoints() List~int~\n}\n\nSquare : -List~string~ messages\n"
        "Square : +setMessages(List~string~ messages)\nSquare : +getMessages() List~string~\n"
        "Square : +getDistanceMatrix() List~List~int~~\n",
        "classDiagram\nclassA <|-- classB\nclassC *-- classD\nclassE o-- classF\nclassG <-- classH\n"
        "classI -- classJ\nclassK <.. classL\nclassM <|.. classN\nclassO .. classP\n",
        "classDiagram\nclassA --|> classB : Inheritance\nclassC --* classD : Composition\n"
        "classE --o classF : Aggregation\nclassG --> classH : Association\nclassI -- classJ : Link(Solid)\n"
        "classK ..> classL : Dependency\nclassM ..|> classN : Realization\nclassO .. classP : Link(Dashed)\n",
        "classDiagram\nclassA <|-- classB : implements\nclassC *-- classD : composition\n"
        "classE o-- classF : aggregation\n",
        "classDiagram\n    Animal <|--|> Zebra\n",
        "classDiagram\n  bar ()-- foo\n",
        "classDiagram\n  class Class01 {\n    int amount\n    draw()\n  }\n  Class01 --() bar\n  Class02 --() bar\n\n"
        "  foo ()-- Class01\n",
        "classDiagram\nnamespace BaseShapes {\n    class Triangle\n    class Rectangle {\n      double width\n"
        "      double height\n    }\n}\n",
        "classDiagram\n    namespace Auth[\"Authentication Service\"] {\n        class UserService {\n"
        "            +login()\n            +logout()\n        }\n    }\n",
        "classDiagram\n    namespace Company.Engineering.Backend {\n        class Developer {\n"
        "            +writeCode()\n        }\n    }\n    namespace Company.Engineering.Frontend {\n"
        "        class Designer {\n            +createMockup()\n        }\n    }\n"
        "    namespace Company.Engineering {\n        class TechLead {\n            +planSprint()\n        }\n    }\n"
        "    TechLead --> Developer : leads\n    TechLead --> Designer : leads\n",
        "classDiagram\n    namespace Platform {\n        namespace Auth {\n            class UserService {\n"
        "                +login()\n                +logout()\n            }\n        }\n        namespace Data {\n"
        "            class Repository {\n                +find()\n                +save()\n            }\n        }\n"
        "        class Gateway {\n            +route()\n        }\n    }\n    Gateway --> UserService : delegates\n"
        "    Gateway --> Repository : delegates\n",
        "---\nconfig:\n  class:\n    hierarchicalNamespaces: false\n---\nclassDiagram\n"
        "    namespace Company.Engineering.Backend {\n        class Developer {\n            +writeCode()\n        }\n"
        "    }\n    namespace Company.Engineering.Frontend {\n        class Designer {\n"
        "            +createMockup()\n        }\n    }\n    namespace Company {\n        class CEO {\n"
        "            +makeDecisions()\n        }\n    }\n    CEO --> Developer : oversees\n"
        "    CEO --> Designer : oversees\n",
        "classDiagram\n    Customer \"1\" --> \"*\" Ticket\n    Student \"1\" --> \"1..*\" Course\n"
        "    Galaxy --> \"many\" Star : Contains\n",
        "classDiagram\n  class Shape <<interface>>\n",
        "classDiagram\nclass Shape\n<<interface>> Shape\nShape : noOfVertices\nShape : draw()\n",
        "classDiagram\nclass Shape{\n    <<interface>>\n    noOfVertices\n    draw()\n}\nclass Color{\n"
        "    <<enumeration>>\n    RED\n    BLUE\n    GREEN\n    WHITE\n    BLACK\n}\n",
        "classDiagram\n%% This whole line is a comment classDiagram class Shape <<interface>>\nclass Shape{\n"
        "    <<interface>>\n    noOfVertices\n    draw()\n}\n",
        "classDiagram\n  class Student {\n    -idCard : IdCard\n  }\n  class IdCard{\n    -id : int\n"
        "    -name : string\n  }\n  class Bike{\n    -id : int\n    -name : string\n  }\n"
        "  Student \"1\" --o \"1\" IdCard : carries\n  Student \"1\" --o \"1\" Bike : rides\n",
        "classDiagram\nclass Shape\nlink Shape \"https://www.github.com\" \"This is a tooltip for a link\"\n"
        "class Shape2\nclick Shape2 href \"https://www.github.com\" \"This is a tooltip for a link\"\n",
        "classDiagram\n  class Animal\n  class Mineral\n  style Animal fill:#f9f,stroke:#333,stroke-width:4px\n"
        "  style Mineral fill:#bbf,stroke:#f66,stroke-width:2px,color:#fff,stroke-dasharray: 5 5\n",
        "classDiagram\n    class Animal:::className\n    class Bird:::firstClassName\n"
        "    classDef className fill:#f9f,stroke:#333,stroke-width:4px;\n"
        "    classDef firstClassName,secondClassName font-size:12pt;\n",
        "classDiagram\n    class nodeId1\n    class nodeId2\n    cssClass \"nodeId1\" className;\n"
        "    cssClass \"nodeId1,nodeId2\" className;\n    classDef className fill:#f9f;\n",
        "classDiagram\n    class Animal:::someclass\n    classDef someclass fill:#f96\n",
        "classDiagram\n    class Animal:::someclass {\n        -int sizeInFeet\n        -canEat()\n    }\n"
        "    classDef someclass fill:#f96\n",
        "classDiagram\n  class Animal:::pink\n  class Mineral\n\n  classDef default fill:#f96,color:red\n"
        "  classDef pink color:#f9f\n",
        "---\n  config:\n    class:\n      hideEmptyMembersBox: true\n---\nclassDiagram\n  class Duck\n",
    };
    return all;
}

std::string problems(const Drawing& d) {
    std::string out = d.report();
    for (const std::string& problem : cdiagram_test::overlap_problems(d.scene, d.regions)) out += problem + "\n";
    return out;
}

} // namespace

TEST_CASE("class: every documented example is drawn, without a warning or an overlap") {
    for (const char* source : documented()) {
        CHECK_EQ(problems(drawn(source)), std::string());
        for (const char* dir : {"BT", "LR", "RL"})
            CHECK_EQ(problems(drawn(probe::turned(source, "classDiagram", dir))), std::string());
    }
}

TEST_CASE("class: every kind of relation has its mark at the end where it is written") {
    const struct {
        const char* arrow;
        const char* expected;
    } cases[] = {
        {"<|--", "A [triangle] -- [] B"},        {"--|>", "A [] -- [triangle] B"},
        {"*--", "A [diamond] -- [] B"},          {"--*", "A [] -- [diamond] B"},
        {"o--", "A [open diamond] -- [] B"},     {"--o", "A [] -- [open diamond] B"},
        {"<--", "A [arrow] -- [] B"},            {"-->", "A [] -- [arrow] B"},
        {"--", "A [] -- [] B"},                  {"..", "A [] .. [] B"},
        {"<..", "A [arrow] .. [] B"},            {"..>", "A [] .. [arrow] B"},
        {"<|..", "A [triangle] .. [] B"},        {"..|>", "A [] .. [triangle] B"},
        {"<|--|>", "A [triangle] -- [triangle] B"}, {"<|--*", "A [triangle] -- [diamond] B"},
        {"o--*", "A [open diamond] -- [diamond] B"}, {"<-->", "A [arrow] -- [arrow] B"},
        {"*..o", "A [diamond] .. [open diamond] B"}, {">--<", "A [arrow] -- [arrow] B"},
        {"|>--", "A [triangle] -- [] B"},
    };
    for (const char* dir : {"TB", "BT", "LR", "RL"})
        for (const auto& c : cases) {
            const Drawing d = drawn(std::string("classDiagram\n  direction ") + dir + "\n  A " + c.arrow + " B\n");
            CHECK_EQ(ends(relation(d, 0)), std::string(c.expected));
            CHECK_EQ(problems(d), std::string());
            // The direction is where B stands, seen from A.
            const cplot::RectF a = *region(d, "A"), b = *region(d, "B");
            const std::string where = dir;
            CHECK(where == "TB" ? b.y > a.y + a.h : where == "BT" ? a.y > b.y + b.h
                  : where == "LR" ? b.x > a.x + a.w : a.x > b.x + b.w);
        }
}

TEST_CASE("class: blanks around an arrow are optional") {
    for (const char* source : {"A<|--B", "A <|-- B", "A<|--  B", "A  <|--B"})
        CHECK_EQ(ends(relation(drawn(std::string("classDiagram\n") + source + "\n"), 0)),
                 std::string("A [triangle] -- [] B"));
    CHECK_EQ(ends(relation(drawn("classDiagram\nA\"1\"-->\"2\"B:x\n"), 0)), std::string("A [] -- [arrow] B"));
}

TEST_CASE("class: cardinalities and the label stand where they belong") {
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const Drawing d = drawn(std::string("classDiagram\n  direction ") + dir +
                                "\n  Customer \"1\" --> \"0..*\" Ticket : buys\n"
                                "  Order \"many\" *-- \"1..n\" Line\n  Order --> \"x: y\" Price\n");
        CHECK_EQ(d.report(), std::string());
        const probe::Relation buys = relation(d, 0), lines = relation(d, 1), price = relation(d, 2);
        CHECK_EQ(ends(buys), std::string("Customer [] -- [arrow] Ticket"));
        CHECK(beside(d.word("1"), buys.from, buys.to));
        CHECK(beside(d.word("0..*"), buys.to, buys.from));
        CHECK(d.shows("buys"));
        CHECK_EQ(ends(lines), std::string("Order [diamond] -- [] Line"));
        CHECK(beside(d.word("many"), lines.from, lines.to));
        CHECK(beside(d.word("1..n"), lines.to, lines.from));
        CHECK_EQ(ends(price), std::string("Order [] -- [arrow] Price"));
        CHECK(beside(d.word("x: y"), price.to, price.from));
        CHECK_EQ(problems(d), std::string());
    }
}

TEST_CASE("class: a relation of a class with itself is drawn, with all it says") {
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const Drawing d = drawn(std::string("classDiagram\n  direction ") + dir +
                                "\n  Node \"1\" o-- \"0..*\" Node : children\n  Node --> Node : next\n"
                                "  Node --> Other\n");
        CHECK_EQ(ends(relation(d, 0)), std::string("Node [open diamond] -- [] Node"));
        CHECK_EQ(ends(relation(d, 1)), std::string("Node [] -- [arrow] Node"));
        CHECK_EQ(ends(relation(d, 2)), std::string("Node [] -- [arrow] Other"));
        const probe::Relation loop = relation(d, 0);
        CHECK(d.shows("children"));
        CHECK(d.shows("next"));
        CHECK(beside(d.word("1"), loop.from, loop.to));
        CHECK(beside(d.word("0..*"), loop.to, loop.from));
        CHECK_EQ(problems(d), std::string());
    }
}

TEST_CASE("class: several relations between the same two classes stay apart") {
    const Drawing d = drawn("classDiagram\n  A <|-- B : is\n  A \"1\" --> \"*\" B : has\n  B ..> A : uses\n"
                            "  A -- B\n");
    CHECK_EQ(ends(relation(d, 0)), std::string("A [triangle] -- [] B"));
    CHECK_EQ(ends(relation(d, 1)), std::string("A [] -- [arrow] B"));
    CHECK_EQ(ends(relation(d, 2)), std::string("B [] .. [arrow] A"));
    CHECK_EQ(ends(relation(d, 3)), std::string("A [] -- [] B"));
    CHECK_EQ(problems(d), std::string());
}

TEST_CASE("class: many lines at one class leave room for each mark") {
    std::string source = "classDiagram\n";
    for (int i = 0; i < 12; ++i) source += "  Base <|-- D" + std::to_string(i) + "\n";
    for (const char* dir : {"TB", "LR"}) {
        const Drawing d = drawn(probe::turned(source, "classDiagram", dir));
        CHECK_EQ(problems(d), std::string());
        for (std::size_t i = 0; i < 12; ++i) {
            const probe::Relation one = relation(d, i);
            CHECK_EQ(ends(one), "Base [triangle] -- [] D" + std::to_string(i));
            for (std::size_t j = 0; j < i; ++j)
                CHECK(probe::distance(one.from.at, relation(d, j).from.at) > 13.0);
        }
    }
}

TEST_CASE("class: members go to their compartment, in order, with marks and types") {
    const Drawing d = drawn("classDiagram\n"
                            "  class Account {\n"
                            "    <<abstract>>\n"
                            "    +String owner\n"
                            "    -balance : Decimal = 0\n"
                            "    #List~List~int~~ matrix\n"
                            "    ~Map~String, int~ index\n"
                            "    +deposit(Money amount) bool\n"
                            "    +rate()$ float\n"
                            "    +close()*\n"
                            "    -total() int$\n"
                            "    +visit(List~T~ all)* : void\n"
                            "    String text$\n"
                            "  }\n"
                            "  Account : +int id\n"
                            "  Account : +notify()\n");
    CHECK_EQ(problems(d), std::string());
    const std::vector<std::string> expected = {
        "«abstract»", "Account",
        "+String owner", "-balance : Decimal = 0", "#List<List<int>> matrix", "~Map<String, int> index",
        "String text", "+int id",
        "+deposit(Money amount) : bool", "+rate() : float", "+close()", "-total() : int",
        "+visit(List<T> all) : void", "+notify()"};
    std::vector<std::string> found;
    for (const probe::Word& word : d.words) found.push_back(word.text);
    CHECK(found == expected);
    double below = 0.0;
    for (const std::string& text : expected) {
        CHECK(inside(d.word(text), region(d, "Account")));
        if (const probe::Word* word = d.word(text)) {
            CHECK(word->box.y > below);
            below = word->box.y;
        }
    }
    // One divider under the name, one between attributes and methods.
    const auto divider_between = [&](const char* above, const char* under) {
        const probe::Word* const a = d.word(above);
        const probe::Word* const b = d.word(under);
        for (const probe::Shape& shape : d.shapes)
            if (a != nullptr && b != nullptr && shape.kind == "line" && shape.box.h == 0.0 &&
                shape.box.w == region(d, "Account")->w && shape.box.y >= a->box.y + a->box.h &&
                shape.box.y <= b->box.y)
                return true;
        return false;
    };
    CHECK(divider_between("Account", "+String owner"));
    CHECK(divider_between("+int id", "+deposit(Money amount) : bool"));
    CHECK(!divider_between("+String owner", "+int id"));

    const auto italic = [&](const char* text) {
        const probe::Word* const word = d.word(text);
        return word != nullptr && word->font.style == cplot::FontStyle::Italic;
    };
    const auto underlined = [&](const char* text) {
        const probe::Word* const word = d.word(text);
        for (const probe::Shape& shape : d.shapes)
            if (word != nullptr && shape.kind == "line" && std::abs(shape.box.w - word->box.w) < 0.6 &&
                std::abs(shape.box.x - word->box.x) < 0.6 && shape.box.y > word->box.y + word->box.h / 2.0 &&
                shape.box.y < word->box.y + word->box.h + 3.0)
                return true;
        return false;
    };
    CHECK(italic("+close()") && !underlined("+close()"));
    CHECK(italic("+visit(List<T> all) : void"));
    CHECK(underlined("+rate() : float") && !italic("+rate() : float"));
    CHECK(underlined("-total() : int"));
    CHECK(underlined("String text"));
    CHECK(!underlined("+String owner") && !italic("+String owner"));
}

TEST_CASE("class: generic types are written with angle brackets") {
    using cdiagram::detail::uml::with_generics;
    const auto shown = [](const char* text) { return with_generics(text, "<", ">"); };
    CHECK_EQ(shown("List~int~"), std::string("List<int>"));
    CHECK_EQ(shown("List~List~int~~"), std::string("List<List<int>>"));
    CHECK_EQ(shown("Map~K, List~V~~ a, Set~T~ b"), std::string("Map<K, List<V>> a, Set<T> b"));
    CHECK_EQ(shown("List~int~x"), std::string("List<int>x"));
    CHECK_EQ(shown("List~T[]~"), std::string("List<T[]>"));
    CHECK_EQ(shown("List~? extends T~"), std::string("List<? extends T>"));
    CHECK_EQ(shown("~Destructor"), std::string("~Destructor"));
    CHECK_EQ(shown("a~b"), std::string("a~b"));
    CHECK_EQ(shown("a ~ b ~ c"), std::string("a ~ b ~ c"));
    CHECK_EQ(shown("~~~"), std::string("~~~"));

    // The type parameters are no part of the name, and HTML's `<b>` is none here.
    const Drawing d = drawn("classDiagram\n  class Box~b~ {\n    +get(i i) List~i~\n  }\n"
                            "  class Pair~K,V~\n  class Deep~Map~String, int~~\n  Box~b~ --> Pair\n"
                            "  Shape~T~ <|.. Box\n");
    CHECK_EQ(problems(d), std::string());
    for (const char* text : {"Box<b>", "+get(i i) : List<i>", "Pair<K,V>", "Deep<Map<String, int>>", "Shape<T>"})
        CHECK_EQ(d.all(text).size(), 1u);
    CHECK_EQ(ends(relation(d, 0)), std::string("Box [] -- [arrow] Pair"));
    CHECK_EQ(ends(relation(d, 1)), std::string("Shape [triangle] .. [] Box"));
}

TEST_CASE("class: labels, names in backticks and names of any script") {
    const Drawing d = drawn("classDiagram\n"
                            "  class A[\"One & <br/>two\"]\n"
                            "  class `Animal: Class!`:::x[\"Tier\"] {\n    +name\n  }\n"
                            "  class my-class\n  class App.Core\n  class std::string\n  class Größe_2\n  class 類\n"
                            "  A --> `Animal: Class!`\n  my-class--App.Core\n  std::string..Größe_2 : x\n"
                            "  classDef x fill:#fee\n");
    CHECK_EQ(problems(d), std::string());
    CHECK(d.shows("One &") && d.shows("two") && !d.shows("A"));
    CHECK(d.shows("Tier") && !d.mentions("Animal"));
    CHECK_EQ(ends(relation(d, 0)), std::string("A [] -- [arrow] Animal: Class!"));
    CHECK_EQ(ends(relation(d, 1)), std::string("my-class [] -- [] App.Core"));
    CHECK_EQ(ends(relation(d, 2)), std::string("std::string [] .. [] Größe_2"));
    CHECK(d.shows("類"));
}

TEST_CASE("class: annotations in all three places") {
    const Drawing d = drawn("classDiagram\n  class A <<interface>>\n  class B\n  <<Service>> B\n"
                            "  class C {\n    <<enumeration>>\n    RED\n  }\n  class D <<abstract>> {\n    +x()\n  }\n"
                            "  class E[\"Label\"] <<one>> <<two>>\n");
    CHECK_EQ(problems(d), std::string());
    const struct { const char* key; const char* name; const char* annotation; } cases[] = {
        {"A", "A", "«interface»"}, {"B", "B", "«Service»"}, {"C", "C", "«enumeration»"},
        {"D", "D", "«abstract»"}, {"E", "Label", "«one»"}, {"E", "Label", "«two»"}};
    for (const auto& c : cases) {
        CHECK(inside(d.word(c.annotation), region(d, c.key)));
        CHECK(d.word(c.annotation)->box.y < d.word(c.name)->box.y);
    }
    CHECK(d.shows("RED") && d.shows("+x()"));
}

TEST_CASE("class: a word of the language can name a class") {
    const Drawing d = drawn("classDiagram\n  link --> note\n  style <|-- click : x\n  order --> orders\n"
                            "  namespace : +int a\n  A --o order\n  o --> O\n");
    CHECK_EQ(problems(d), std::string());
    CHECK_EQ(ends(relation(d, 0)), std::string("link [] -- [arrow] note"));
    CHECK_EQ(ends(relation(d, 1)), std::string("style [triangle] -- [] click"));
    CHECK_EQ(ends(relation(d, 2)), std::string("order [] -- [arrow] orders"));
    CHECK_EQ(ends(relation(d, 3)), std::string("A [] -- [open diamond] order"));
    CHECK_EQ(ends(relation(d, 4)), std::string("o [] -- [arrow] O"));
    CHECK(inside(d.word("+int a"), region(d, "namespace")));
}

TEST_CASE("class: an o that touches a name belongs to it, and doubt is reported") {
    const Drawing d = drawn("classDiagram\n  A --order\n  class B\n  A --oB\n");
    CHECK_EQ(ends(relation(d, 0)), std::string("A [] -- [] order"));
    CHECK_EQ(ends(relation(d, 1)), std::string("A [] -- [] oB"));
    CHECK_EQ(d.diagnostics.size(), 1u);
    CHECK(d.reports("(line 4)") && d.reports("'o B'"));
}

TEST_CASE("class: a lollipop is a ring of its own beside each class") {
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const Drawing d = drawn(std::string("classDiagram\n  direction ") + dir +
                                "\n  class Class01 {\n    int amount\n    draw()\n  }\n"
                                "  Class01 --() bar\n  Class02 --() bar\n  foo ()-- Class01\n");
        CHECK_EQ(problems(d), std::string());
        CHECK_EQ(d.all("bar").size(), 2u);
        CHECK_EQ(d.count("circle"), 3u);
        CHECK_EQ(ends(relation(d, 0)), std::string("Class01 [] -- [ring] bar"));
        CHECK_EQ(ends(relation(d, 1)), std::string("Class02 [] -- [ring] bar"));
        CHECK_EQ(ends(relation(d, 2)), std::string("foo [ring] -- [] Class01"));
        CHECK(inside(d.word("foo"), region(d, "foo")));
    }
    // It stands in the namespace of the class it hangs on.
    const Drawing d = drawn("classDiagram\n  namespace N {\n    class A\n  }\n  A --() port\n");
    CHECK(inside(d.word("port"), region(d, "N", 2)));
    CHECK_EQ(problems(d), std::string());
}

TEST_CASE("class: namespaces are frames, named and nested") {
    const Drawing d = drawn("classDiagram\n"
                            "  namespace Shop[\"The shop\"] {\n    class Cart\n    namespace Pay {\n"
                            "      class Bill {\n        +int sum\n      }\n    }\n  }\n"
                            "  namespace Shop.Pay.Bank {\n    class Card\n  }\n"
                            "  Cart --> Bill\n  Bill --> Card\n  Card --> World\n"
                            "  style Shop fill:#eef,stroke:#00f\n");
    CHECK_EQ(problems(d), std::string());
    const cplot::RectF *shop = region(d, "Shop", 2), *pay = region(d, "Shop.Pay", 2),
                       *bank = region(d, "Shop.Pay.Bank", 2);
    const auto within = [](const cplot::RectF* in, const cplot::RectF* out) {
        return in != nullptr && out != nullptr && cdiagram_test::overlap_detail::holds(*out, *in, 0.0);
    };
    CHECK(within(pay, shop) && within(bank, pay));
    CHECK(within(region(d, "Cart"), shop) && !within(region(d, "Cart"), pay));
    CHECK(within(region(d, "Bill"), pay) && !within(region(d, "Bill"), bank));
    CHECK(within(region(d, "Card"), bank));
    CHECK(!within(region(d, "World"), shop));
    CHECK(inside(d.word("The shop"), shop));
    CHECK(d.shows("Pay") && d.shows("Bank") && !d.shows("Shop"));
    CHECK(d.word("The shop")->box.y < d.word("Cart")->box.y);

    // Without the hierarchy each is a frame of its own under its full name.
    const Drawing flat = drawn("---\nconfig:\n  class:\n    hierarchicalNamespaces: false\n---\nclassDiagram\n"
                               "  namespace A.B {\n    class X\n  }\n  namespace A {\n    class Y\n  }\n");
    CHECK_EQ(problems(flat), std::string());
    CHECK(flat.shows("A.B") && flat.shows("A") && !flat.shows("B"));
    CHECK(!within(region(flat, "A.B", 2), region(flat, "A", 2)));
}

TEST_CASE("class: notes are drawn, and hang on the class they are about") {
    const Drawing d = drawn("classDiagram\n  class Duck\n  note \"First line\\nsecond line\"\n"
                            "  note for Duck \"can fly<br/>can swim\"\n  Animal <|-- Duck\n"
                            "  class `A b`\n  note for `A b` \"over\n    two lines\"\n");
    CHECK_EQ(problems(d), std::string());
    CHECK(inside(d.word("First line"), region(d, "note0")) && inside(d.word("second line"), region(d, "note0")));
    CHECK(inside(d.word("can fly"), region(d, "note1")) && inside(d.word("can swim"), region(d, "note1")));
    CHECK(inside(d.word("over"), region(d, "note2")) && inside(d.word("two lines"), region(d, "note2")));
    const auto tied = [&](const char* note) {
        for (const cdiagram::DrawnRegion& r : d.regions)
            if (r.role == 1 && r.key == note)
                return probe::relation_end(d, r.path.front(), r.path[1]).box + " - " +
                       probe::relation_end(d, r.path.back(), r.path[r.path.size() - 2]).box;
        return std::string("not tied");
    };
    CHECK_EQ(tied("note0"), std::string("not tied"));
    CHECK_EQ(tied("note1"), std::string("note1 - Duck"));
    CHECK_EQ(tied("note2"), std::string("note2 - A b"));
}

TEST_CASE("class: styles reach the class they name, and stay readable") {
    const Drawing d = drawn("classDiagram\n  class A:::hot {\n    +x\n  }\n  class `B c`\n  class C\n  class D\n"
                            "  style `B c` fill:#003,stroke:#0f0,stroke-width:3px,stroke-dasharray:4 2\n"
                            "  cssClass \"C,D\" cold;\n  classDef hot,warm fill:#f96,color:#123456,font-size:12pt;\n"
                            "  classDef cold fill:rgb(0, 0, 80)\n");
    CHECK_EQ(problems(d), std::string());
    const auto fill = [&](const char* text) { return *d.box_of(text)->style.fill; };
    CHECK(fill("A") == cplot::Color::rgb(0xFF9966));
    CHECK(d.word("A")->color == cplot::Color::rgb(0x123456));
    CHECK(d.word("+x")->color == cplot::Color::rgb(0x123456));
    CHECK(fill("B c") == cplot::Color::rgb(0x000033));
    CHECK(d.box_of("B c")->style.stroke == cplot::Color::rgb(0x00FF00));
    CHECK_EQ(d.box_of("B c")->style.stroke_width, 3.0);
    CHECK_EQ(d.box_of("B c")->style.dash.lengths.size(), 2u);
    CHECK_EQ(d.word("+x")->font.size, 16.0);  // 12pt
    CHECK(fill("C") == cplot::Color::rgb(0x000050) && fill("D") == cplot::Color::rgb(0x000050));
    for (const char* text : {"B c", "C", "D"}) CHECK(probe::contrast(d.word(text)->color, fill(text)) >= 4.5);
}

TEST_CASE("class: text has contrast in every mode") {
    const std::string source = "classDiagram\n  namespace N {\n    namespace M {\n      class A {\n        <<x>>\n"
                               "        +int a\n        +f()\n      }\n    }\n  }\n  A \"1\" --> \"2\" B : label\n"
                               "  note for A \"a note\"\n  A --() port\n";
    for (const cdiagram::ThemeMode mode :
         {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark, cdiagram::ThemeMode::Grayscale}) {
        cdiagram::RenderOptions options;
        options.mode = mode;
        const Drawing d = drawn(source, options);
        const cplot::Color page = mode == cdiagram::ThemeMode::Dark ? cplot::Color::rgb(0x1E1E28)
                                                                    : cplot::Color::rgb(0xFFFFFF);
        for (const probe::Word& word : d.words) {
            // What is painted under it, from the page up.
            cplot::Color ground = page;
            for (const probe::Shape& shape : d.shapes)
                if (shape.style.fill && shape.kind != "polygon" && inside(&word, &shape.box))
                    ground = probe::over(*shape.style.fill, ground);
            CHECK(probe::contrast(word.color, ground) >= 4.5);
        }
    }
}

TEST_CASE("class: links cover their class") {
    const Drawing d = drawn("classDiagram\n  class A\n  class `B c`\n  class C\n"
                            "  link A \"https://a.example\" \"To A\"\n"
                            "  click `B c` href \"https://b.example\" \"To B\" _blank\n"
                            "  click C \"https://c.example\"\n");
    CHECK_EQ(problems(d), std::string());
    std::vector<cplot::LinkRegion> links;
    const auto visit = [&](const auto& self, const cplot::Group& group) -> void {
        links.insert(links.end(), group.link_regions.begin(), group.link_regions.end());
        for (const cplot::Node& child : group.children)
            if (child.is_group()) self(self, child.group());
    };
    visit(visit, d.scene.root);
    CHECK_EQ(links.size(), 3u);
    if (links.size() != 3) return;
    CHECK_EQ(links[0].href, std::string("https://a.example"));
    CHECK_EQ(links[0].title, std::string("To A"));
    CHECK_EQ(links[1].href, std::string("https://b.example"));
    CHECK_EQ(links[1].target, std::string("_blank"));
    CHECK_EQ(links[2].href, std::string("https://c.example"));
}

TEST_CASE("class: what is said twice, in two ways, is reported with its line") {
    const struct {
        const char* source;
        const char* says;
        const char* shows;
    } cases[] = {
        {"direction LR\n  direction TB\n  class A", "(line 3): 'direction' stands in line 2 already", "A"},
        {"class A[\"One\"]\n  class A[\"Two\"]", "(line 3): class 'A' is shown as 'One' already", "Two"},
        {"class A~T~\n  A~K~ : +x", "(line 3): class 'A' has the type 'T' already", "A<T>"},
        {"namespace N[\"One\"] {\n    class A\n  }\n  namespace N[\"Two\"] {\n    class B\n  }",
         "(line 5): namespace 'N' is shown as 'One' already", "Two"},
        {"namespace N {\n    class A\n  }\n  namespace M {\n    class A\n    class B\n  }",
         "(line 6): class 'A' already stands in the namespace 'N'", "N"},
        {"class A\n  link A \"https://a.example\"\n  link A \"https://b.example\"",
         "(line 4): class 'A' has another link already", "A"},
        {"title One\n  title Two\n  class A", "(line 3): 'title' stands in line 2 already", "Two"},
    };
    for (const auto& c : cases) {
        const Drawing d = drawn(std::string("classDiagram\n  ") + c.source + "\n");
        CHECK(d.reports(c.says));
        CHECK(d.shows(c.shows));
        if (std::string_view(c.source).substr(0, 5) != "title") CHECK_EQ(d.diagnostics.size(), 1u);
    }
    // What is written twice in the same way, or adds to what is there, is fine.
    const Drawing d = drawn("classDiagram\n  class A[\"One\"] {\n    +x\n  }\n  class A[\"One\"] {\n    +y\n  }\n"
                            "  A : +z\n");
    CHECK_EQ(d.report(), std::string());
    CHECK(d.shows("+x") && d.shows("+y") && d.shows("+z"));
}

TEST_CASE("class: what has no effect is reported with its line") {
    const struct {
        const char* statement;
        const char* part;
    } cases[] = {
        {"callback A \"f\" \"tip\"", "'callback'"},
        {"click A call f() \"tip\"", "'click'"},
        {"click Z href \"https://x.example\"", "Z"},
        {"link A", "no address"},
        {"link A \"javascript:alert(1)\"", "could run a script"},
        {"note for Z \"text\"", "Z"},
        {"style Z fill:#f00", "Z"},
        {"style A", "'style'"},
        {"style A fil:#f00", "fil"},
        {"cssClass \"Z\" hot", "Z"},
        {"cssClass \"A\" cold", "cold"},
        {"A:::cold", "cold"},
        {"class A extends B", "extends B"},
        {"style", "'style'"},
        {"class", "'class'"},
        {"direction up", "up"},
        {"note without quotes", "note without quotes"},
        {"A --> B --> C", "A --> B --> C"},
        {"A ---> B", "A ---> B"},
        {"A -> B", "A -> B"},
        {"}", "'}'"},
        {"clas C", "'class'"},
    };
    for (const auto& c : cases) {
        const Drawing d = drawn(std::string("classDiagram\n  class A\n  ") + c.statement +
                                "\n  classDef hot fill:#f96\n");
        CHECK_EQ(d.diagnostics.size(), 1u);
        CHECK(d.reports("class (line 3): "));
        CHECK(d.reports(c.part));
        CHECK(region(d, "A") != nullptr);
        for (const char* phantom : {"Z", "extends", "up", "C", "without", "clas"})
            CHECK(region(d, phantom) == nullptr);
    }
    CHECK(drawn("classDiagram\n  class A {\n    +x\n").reports("(line 2): the body of class 'A' is never closed"));
    CHECK(drawn("classDiagram\n  namespace N {\n    class A\n").reports("(line 2): the namespace is never closed"));
    CHECK(drawn("classDiagram\n  class A\n  namespace N {\n  }\n").reports("(line 3): 'N' is empty"));
    CHECK(drawn("---\nconfig:\n  class:\n    nodeSpacing: -4\n---\nclassDiagram\n  class A\n").reports("nodeSpacing"));
    CHECK_THROWS_AS(cdiagram::render("classDiagram\n"), cdiagram::Error);
}

TEST_CASE("class: braces may stand on one line") {
    const Drawing d = drawn("classDiagram\n  class A { +int x }\n  class B {}\n  class C{\n    +f()}\n"
                            "  namespace N { class D { +y } }\n  class E {\n    +Map m = {a: {}}\n  }\n  E --> A\n");
    CHECK_EQ(problems(d), std::string());
    CHECK(inside(d.word("+int x"), region(d, "A")));
    CHECK(inside(d.word("+f()"), region(d, "C")));
    CHECK(inside(d.word("+y"), region(d, "D")));
    CHECK(inside(d.word("D"), region(d, "N", 2)));
    CHECK(d.shows("+Map m = {a: {}}"));
    CHECK_EQ(ends(relation(d, 0)), std::string("E [] -- [arrow] A"));
}

TEST_CASE("class: the configuration changes the drawing") {
    const auto with = [](const char* config, const char* body) {
        return drawn(std::string("---\nconfig:\n  class:\n    ") + config + "\n---\nclassDiagram\n" + body);
    };
    const Drawing usual = drawn("classDiagram\n  class Duck\n  Duck --> Pond\n  Duck --> Lake\n");
    const char* const body = "  class Duck\n  Duck --> Pond\n  Duck --> Lake\n";
    CHECK_EQ(usual.count("line"), 6u);  // two dividers in each box
    const Drawing hidden = with("hideEmptyMembersBox: true", body);
    CHECK_EQ(hidden.count("line"), 0u);
    CHECK(region(hidden, "Duck")->h < region(usual, "Duck")->h);
    const auto gap = [](const Drawing& d) {
        return cplot::Point{std::abs(region(d, "Lake")->x - region(d, "Pond")->x) - region(d, "Pond")->w,
                            region(d, "Pond")->y - region(d, "Duck")->y - region(d, "Duck")->h};
    };
    CHECK(gap(with("nodeSpacing: 90", body)).x > gap(usual).x + 40.0);
    CHECK(gap(with("rankSpacing: 120", body)).y > gap(usual).y + 40.0);
    CHECK(with("diagramPadding: 60", body).scene.width > usual.scene.width + 60.0);
    CHECK(region(with("padding: 15", body), "Duck")->h > region(usual, "Duck")->h + 30.0);
}

TEST_CASE("class: long texts wrap and boxes hold them") {
    const std::string words = "a rather long text that nobody would want to read on one single line of a picture";
    const Drawing d = drawn("classDiagram\n  class A[\"" + words + "\"] {\n    +f(" + words + ", and " + words +
                            ") int\n  }\n  A \"" + words + "\" --> \"1\" B : " + words + "\n  note for A \"" + words +
                            "\"\n");
    CHECK_EQ(problems(d), std::string());
    CHECK(region(d, "A")->w < 480.0);
    CHECK_EQ(d.words_outside(), std::string());
}

TEST_CASE("class: a picture is the same every time, and hostile input is bounded") {
    for (const char* source : documented())
        CHECK_EQ(drawn(source).scene.width, drawn(source).scene.width);
    // Each of these would take minutes or the stack if a step looked at the
    // whole statement again or called itself.
    const auto repeated = [](const char* text, int times) {
        std::string out;
        for (int i = 0; i < times; ++i) out += text;
        return out;
    };
    for (const std::string& body :
         {repeated("}", 50000), repeated("class A{}", 20000), "class A~" + repeated("x~", 50000),
          repeated("namespace a{", 20000) + "class A", "class A{" + repeated("{", 50000),
          "A : " + repeated("(", 50000), "A : " + repeated("~a", 50000), repeated("A.", 50000) + "A",
          "namespace " + repeated("a.", 20000) + "a { class A }", repeated("`", 50000), repeated("A\"", 50000)})
    {
        const auto started = std::chrono::steady_clock::now();
        (void)cdiagram::check("classDiagram\n" + body + "\n");
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
        CHECK(elapsed.count() < 5.0);  // milliseconds; the margin is for a loaded machine
    }
    CHECK(drawn("classDiagram\n" + repeated("namespace a{", 60) + "class A\n").reports("24 deep"));
}
