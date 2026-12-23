// ckplots tests — golden pictures of the architecture, C4 and block diagrams
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// What the pictures mean is tested in test_architecture_diagram.cpp,
// test_c4.cpp and test_block_diagram.cpp. These pin their looks, and that they
// are the same bytes on every machine.
#include <string>
#include <vector>

#include <cplot/svg.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "golden_check.hpp"
#include "scene_lines.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"

namespace {

struct GoldenCase {
    const char* name;
    bool dark;
    const char* source;
};

const std::vector<GoldenCase>& cases() {
    static const std::vector<GoldenCase> all = {
        {"architecture", false, R"mmd(architecture-beta
  group shop(cloud)[Shop]
  group data(database)[Data centre] in shop
  service orders(database)[Orders] in data
  service files(disk)[Files] in data
  service app(server)[Shop server] in shop
  service mail("SMTP")[Mail]
  service door(internet)[Gateway]
  service browser(internet)[Browser of the customer]
  junction split

  browser:R --> L:door
  door:R -[HTTPS]-> L:app
  app:R <--> L:orders
  orders:B -- T:files
  door:B -- T:split
  split:R --> L:mail
  app{group}:B --> R:mail
)mmd"},
        {"architecture-crossing-dark", true, R"mmd(architecture-beta
  service one(server)[One]
  service two(server)[Two]
  service three(server)[Three]
  service four(disk)[Four]
  service five(disk)[Five]
  service six(disk)[Six]
  align row one two three
  align row four five six
  one:B --> T:four
  one:R --> L:three
  one:B --> T:six
  three:B --> T:four
  two:B -[backup]-> T:five
)mmd"},
        {"c4-context", false, R"mmd(C4Context
  title Lending books
  Enterprise_Boundary(town, "Town library") {
    Person(reader, "Reader", "Somebody with a library card.")
    Person_Ext(visitor, "Visitor")
    System(lending, "Lending", "Finds books and lends them.")
    System_Boundary(cellar, "Cellar") {
      SystemDb(stock, "Stock", "What is on the shelves.")
      SystemQueue_Ext(orders, "Orders", "Books that are to come.")
    }
  }
  System_Ext(mail, "Mail system")
  Rel(reader, lending, "Searches and borrows", "HTTPS")
  BiRel(lending, stock, "Reads and changes")
  Rel(orders, stock, "Fills")
  Rel(lending, mail, "Sends reminders", "SMTP")
  UpdateRelStyle(lending, mail, $lineColor="#B00020", $textColor="#B00020")
)mmd"},
        {"c4-deployment-dark", true, R"mmd(C4Deployment
  Deployment_Node(phone, "Phone of a reader", "Android") {
    Container(app, "App", "Kotlin", "Shows the shelves.")
  }
  Deployment_Node(rack, "Rack", "19 inch", "In the cellar") {
    Node(vm, "Machine", "Linux") {
      Container(api, "API", "C++")
    }
    Node_R(spare, "Spare machine") {
      ContainerDb(db, "Database", "SQL")
    }
  }
  Rel(app, api, "Calls", "JSON")
  Rel_R(api, db, "Reads")
)mmd"},
        {"c4-dynamic", false, R"mmd(C4Dynamic
  Person(reader, "Reader")
  Container(page, "Page", "JavaScript")
  Component(login, "Sign-in", "C++")
  ContainerDb(db, "Users", "SQL")
  Rel(reader, page, "Types a password")
  Rel(page, login, "Sends it to", "HTTPS")
  Rel(login, db, "Looks it up")
  Rel_Back(page, login, "Is told the result")
)mmd"},
        {"block", false, R"mmd(block
  columns 3
  start(("Start")) go<["next"]>(right) ask{{"Any left?"}}
  store[("Store")]:2 down<["yes"]>(down)
  block:work["Work"]:3
    columns 2
    cut[/"Cut"/] glue(["Glue"])
    paint["Paint"]:2
  end
  done{"Done"} space end_(("End"))
  start --> store
  cut -- "then" --> glue
  glue ==> paint
  paint -.-> done
  done --> end_
  classDef hot fill:#C62828,color:#FFFFFF
  class paint hot
)mmd"},
        {"block-dark", true, R"mmd(block
  columns 3
  a b c
  d e f
  g h i
  a --> c
  a --> i
  c --> g
  d --> f
  b x--o h
)mmd"},
    };
    return all;
}

std::string picture(const GoldenCase& c) {
    cdiagram::RenderOptions options;
    options.mode = c.dark ? cdiagram::ThemeMode::Dark : cdiagram::ThemeMode::Light;
    return cplot::SvgRenderer().render(cdiagram::render(c.source, options));
}

} // namespace

TEST_CASE("golden pictures of architecture, C4 and block diagrams") {
    for (const GoldenCase& c : cases()) {
        const std::string svg = picture(c);
        CHECK_EQ(svg, picture(c));
        CHECK_GOLDEN(c.name, svg);
    }
}

TEST_CASE("the golden sources are read without a complaint") {
    for (const GoldenCase& c : cases())
        CHECK_NOTHING(probe::drawn(c.source).report(), std::string(c.name));
}

TEST_CASE("in these pictures nothing covers anything, and every line can be followed") {
    for (const GoldenCase& c : cases()) CHECK_NO_OVERLAPS(c.source);
}
