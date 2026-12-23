// The hierarchy of the engine: definitions by name (hier/roots.h), walks
// from any definition (hier/walk.h) and instance paths (hier/path.h).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "hier/path.h"
#include "hier/roots.h"
#include "hier/walk.h"
#include "models/instance_nodes.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "test_kit.h"

using namespace spice;
using namespace test_kit;

namespace {

// The definitions of the levels of `found`, past the top level, as `a/b`
std::string defs_of(const FoundPath& found) {
    std::string text;
    for (std::size_t k = 1; k < found.steps.size(); ++k) {
        if (!text.empty()) text += "/";
        text += qualified(found.steps[k].def);
    }
    return text;
}

// The X lines met by a walk, as `line>definition`
class BindingWalk : public HierarchyWalk {
  public:
    using HierarchyWalk::HierarchyWalk;
    std::vector<std::string> seen;

  protected:
    void subckt_line(const ElementLine& line, const SubcktDef* def) override {
        seen.push_back(std::string(line.name()) + ">" + qualified(def));
    }
    void element(const ElementLine&) override {}
    void problem(const ElementLine*, SelectError) override {}
};

const char* kNested = ".subckt cell a b\n"
                      "r1 a b 1\n"
                      ".ends\n"
                      ".subckt outer a b\n"
                      ".subckt cell a b\n"
                      "r1 a b 2\n"
                      ".ends\n"
                      ".subckt deep a b\n"
                      "xc a b cell\n"
                      ".ends\n"
                      ".subckt in<2> a b\n"
                      "r1 a b 3\n"
                      ".ends\n"
                      ".ends\n"
                      ".subckt p1 a b\n"
                      ".subckt leaf a b\n"
                      ".ends\n"
                      ".ends\n"
                      ".subckt p2 a b\n"
                      ".subckt leaf a b\n"
                      ".ends\n"
                      ".ends\n"
                      ".subckt bus<1> a b\n"
                      ".ends\n"
                      "x1 1 0 outer\n";

// The names of the elements where a path stopped (NoSuchName)
std::vector<std::string_view> names_there(const PathError& error) {
    std::vector<std::string_view> names;
    for (const ElementLine* line : elements_of(PathLevel{nullptr, error.level, &error.branches})) {
        names.push_back(line->name());
    }
    return names;
}

} // namespace

TEST(Roots, DefinitionsByName) {
    auto built = build(kNested);
    const Netlist& netlist = built->netlist;
    EXPECT_EQ(qualified(def_named(netlist, "cell")), "cell");
    EXPECT_EQ(qualified(def_named(netlist, " DEEP ")), "outer>deep");
    EXPECT_EQ(qualified(def_named(netlist, "outer>cell")), "outer>cell");
    EXPECT_EQ(qualified(def_named(netlist, "BUS<1>")), "bus<1>");
    EXPECT_EQ(qualified(def_named(netlist, "in<2>")), "outer>in<2>");
    EXPECT_EQ(qualified(def_named(netlist, "outer>in<2>")), "outer>in<2>");

    FoundDefinition ambiguous = find_definition(netlist, "leaf");
    EXPECT_EQ(ambiguous.result, FoundDefinition::Result::Ambiguous);
    EXPECT_EQ(ambiguous.names, (std::vector<std::string>{"p1>leaf", "p2>leaf"}));

    FoundDefinition close = find_definition(netlist, "outr");
    EXPECT_EQ(close.result, FoundDefinition::Result::NotFound);
    EXPECT_EQ(close.names, (std::vector<std::string>{"outer"}));
    // A name with `>` is compared with the qualified names.
    EXPECT_EQ(find_definition(netlist, "outer>dep").names,
              (std::vector<std::string>{"outer>deep", "outer>cell"}));
    EXPECT_EQ(find_definition(netlist, "outer>nope").result, FoundDefinition::Result::NotFound);
    // Names that hold the name asked
    EXPECT_EQ(find_definition(netlist, "lea").names,
              (std::vector<std::string>{"p1>leaf", "p2>leaf"}));

    std::vector<std::string> all;
    for (const SubcktDef* def : all_definitions(netlist)) all.push_back(qualified_name(*def));
    EXPECT_EQ(all,
              (std::vector<std::string>{"cell", "outer", "outer>cell", "outer>deep", "outer>in<2>",
                                        "p1", "p1>leaf", "p2", "p2>leaf", "bus<1>"}));
}

TEST(Roots, ANestedRootSeesItsTextParents) {
    auto built = build(kNested);
    BindingWalk walk(built->netlist);
    walk.run(def_named(built->netlist, "outer>deep"));
    EXPECT_EQ(walk.seen, (std::vector<std::string>{"xc>outer>cell"}));
    walk.seen.clear();
    EXPECT_TRUE(walk.run(std::string_view("outer")));
    EXPECT_FALSE(walk.run(std::string_view("deep"))); // not a top-level subckt
    walk.run(nullptr);
    EXPECT_EQ(walk.seen, (std::vector<std::string>{"x1>outer"}));
}

TEST(Paths, TheRootAndItsLevels) {
    auto built = build(kNested);
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    ASSERT_TRUE(finder.find(nullptr, " . ", PathWant::Element, found, error));
    EXPECT_EQ(found.pick, PathPick::Root);
    EXPECT_EQ(found.element, nullptr);
    EXPECT_EQ(found.levels.size(), 1u);

    const SubcktDef* deep = def_named(built->netlist, "outer>deep");
    ASSERT_TRUE(finder.find(deep, "", PathWant::Instance, found, error));
    EXPECT_EQ(found.root_levels, 3u);
    EXPECT_EQ(defs_of(found), "outer/outer>deep");

    ASSERT_TRUE(finder.find(deep, "XC.r1", PathWant::Element, found, error));
    EXPECT_EQ(defs_of(found), "outer/outer>deep/outer>cell");
    EXPECT_EQ(found.path, "xc.r1");
    EXPECT_EQ(found.element->name(), "r1");
    EXPECT_EQ(found.element_level(), 3u);
    EXPECT_EQ(found.steps[3].name_length, 2u);
}

TEST(Paths, AnInstanceHasItsParameters) {
    auto built = build(".subckt cell a b w=1\n"
                       ".if (w > 1)\n"
                       "rwide a b w\n"
                       ".else\n"
                       "rnarrow a b w\n"
                       ".endif\n"
                       ".ends\n"
                       "x1 1 0 cell w=2\n"
                       "x2 1 0 cell\n");
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    ASSERT_TRUE(finder.find(nullptr, "x1", PathWant::Instance, found, error));
    ASSERT_TRUE(found.makes_instance);
    EXPECT_EQ(found.binds_to, def_named(built->netlist, "cell"));
    EXPECT_EQ(found.levels.back().scope->get("w").value, 2);
    EXPECT_EQ(found.element_level(), 0u);

    // The lines of an instance are those of its active branches.
    ASSERT_TRUE(finder.find(nullptr, "x1.rwide", PathWant::Element, found, error));
    EXPECT_FALSE(finder.find(nullptr, "x2.rwide", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::NoSuchName);
    EXPECT_EQ(error.at, 3u);
    EXPECT_EQ(names_there(error), (std::vector<std::string_view>{"rnarrow"}));
}

TEST(Paths, Errors) {
    auto built = build(".subckt cell a b\n"
                       "r1 a b 1\n"
                       "xloop a b cell\n"
                       ".ends\n"
                       ".subckt two a\n"
                       ".ends\n"
                       "x1 1 0 cell\n"
                       "xnone 1 0 nosuch\n"
                       "xports 1 0 two\n"
                       "r9 1 0 1\n");
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    EXPECT_FALSE(finder.find(nullptr, "x1.", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::EndsWithDot);

    EXPECT_FALSE(finder.find(nullptr, "x1.r2", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::NoSuchName);
    EXPECT_EQ(error.at, 3u);
    EXPECT_EQ(qualified(error.def), "cell");
    EXPECT_EQ(names_there(error), (std::vector<std::string_view>{"r1", "xloop"}));

    EXPECT_FALSE(finder.find(nullptr, "r9.r1", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::NotAnInstance);
    EXPECT_EQ(error.line->name(), "r9");

    EXPECT_FALSE(finder.find(nullptr, "xnone.r1", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::NotFollowed);
    EXPECT_EQ(error.error.kind, SelectError::Kind::NoSubckt);

    EXPECT_FALSE(finder.find(nullptr, "xports.r1", PathWant::Element, found, error));
    EXPECT_EQ(error.error.kind, SelectError::Kind::NodeCount);

    EXPECT_FALSE(finder.find(nullptr, "x1.xloop.r1", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::NotFollowed);
    EXPECT_EQ(error.error.kind, SelectError::Kind::Recursive);
    EXPECT_EQ(error.line->name(), "xloop");

    // An X line at the end that makes no instance
    ASSERT_TRUE(finder.find(nullptr, "x1.xloop", PathWant::Instance, found, error));
    EXPECT_FALSE(found.makes_instance);
    EXPECT_EQ(found.not_followed.kind, SelectError::Kind::Recursive);
    EXPECT_EQ(qualified(found.binds_to), "cell");
    ASSERT_TRUE(finder.find(nullptr, "xnone", PathWant::Instance, found, error));
    EXPECT_EQ(found.binds_to, nullptr);
    EXPECT_EQ(found.not_followed.kind, SelectError::Kind::NoSubckt);
}

// HSPICE creates the instances breadth-first and gives a full name to the
// one it creates first.
TEST(Paths, TheInstanceCreatedFirstHasTheName) {
    for (const auto& [deck, cell] :
         {std::make_pair("hier_dotted_collision_order", "cellb"),
          std::make_pair("hier_dotted_collision_order_rev", "cella"),
          std::make_pair("hier_dotted_collision_deep", "leafb"),
          std::make_pair("hier_dotted_collision_xline_order", "cellb")}) {
        auto built = build_file(deck_path(deck));
        const TopLevel top = top_level(built->netlist);
        PathFinder finder(built->netlist, top);
        FoundPath found;
        PathError error;
        std::string path =
            std::string(deck) == "hier_dotted_collision_deep" ? "x0.xa.xb.xc" : "x0.xa.xb";
        ASSERT_TRUE(finder.find(nullptr, path, PathWant::Instance, found, error)) << deck;
        EXPECT_EQ(qualified(found.binds_to), cell) << deck;
        EXPECT_EQ(found.pick, PathPick::InstanceRule);
        EXPECT_EQ(found.steps.back().sharing, 2u) << deck;
        EXPECT_EQ(found.named, 2u) << deck;
        std::string element = std::string(deck) == "hier_dotted_collision_deep" ? ".rl" : ".rc";
        ASSERT_TRUE(finder.find(nullptr, path + element, PathWant::Element, found, error)) << deck;
        EXPECT_EQ(qualified(found.steps.back().def), cell) << deck;
    }
}

TEST(Paths, BelowTheLaterInstanceOfAName) {
    auto built = build_file(deck_path("hier_dotted_collision_below"));
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    ASSERT_TRUE(finder.find(nullptr, "x0.xa.xb.xk.rk", PathWant::Element, found, error));
    EXPECT_EQ(qualified(found.steps.back().def), "leafk");
    EXPECT_EQ(qualified(found.steps[found.steps.size() - 2].def), "cella");
    EXPECT_FALSE(finder.find(nullptr, "x0.xa.xb.xk.rc", PathWant::Element, found, error));
}

// (golden `elem_dotted_name_collision`)
TEST(Paths, AnElementOfTheInstanceWithTheLongestName) {
    for (const char* deck : {"elem_dotted_name_collision", "elem_dotted_name_collision_rev"}) {
        auto built = build_file(deck_path(deck));
        const TopLevel top = top_level(built->netlist);
        PathFinder finder(built->netlist, top);
        FoundPath found;
        PathError error;
        ASSERT_TRUE(finder.find(nullptr, "x0.ra.rb", PathWant::Element, found, error)) << deck;
        EXPECT_EQ(found.pick, PathPick::ElementRule);
        EXPECT_EQ(found.element->name(), "rb") << deck;
        EXPECT_EQ(qualified(found.steps.back().def), "cell") << deck;
        EXPECT_EQ(found.named, 2u);
    }
}

TEST(Paths, ADeviceOfALaterInstanceIsHidden) {
    auto built = build_file(deck_path("hier_dotted_collision_hidden"));
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    EXPECT_FALSE(finder.find(nullptr, "x0.xa.xb.rz", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::Hidden);
    EXPECT_EQ(qualified(error.def), "cella");
    EXPECT_EQ(qualified(error.owner), "cellb");
    EXPECT_EQ(error.owner_at, error.at);
    EXPECT_EQ(error.line->name(), "rz");
    ASSERT_TRUE(finder.find(nullptr, "x0.xa.xb.rc", PathWant::Element, found, error));
    EXPECT_EQ(qualified(found.steps.back().def), "cellb");
}

TEST(Paths, InstanceNamesWithADot) {
    auto built = build_file(deck_path("hier_dotted_names"));
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    ASSERT_TRUE(finder.find(nullptr, "x0.xm.n.rc", PathWant::Element, found, error));
    EXPECT_EQ(defs_of(found), "wrap/cell3");
    EXPECT_EQ(found.steps[2].name_length, 7u); // `x0.xm.n`
    ASSERT_TRUE(finder.find(nullptr, "X0.XM.RC", PathWant::Element, found, error));
    EXPECT_EQ(defs_of(found), "cell3");
    EXPECT_EQ(found.steps[1].name_length, 5u);

    // A device with a `.` in its name, where no instance has a longer name on the path
    auto dotted = build(".subckt cell a b\n"
                        "r.x a b 1\n"
                        ".ends\n"
                        "x1 1 0 cell\n"
                        "x2 1 0 cell\nx2.r 1 0 cell\n");
    const TopLevel dotted_top = top_level(dotted->netlist);
    PathFinder dotted_finder(dotted->netlist, dotted_top);
    ASSERT_TRUE(dotted_finder.find(nullptr, "x1.r.x", PathWant::Element, found, error));
    EXPECT_EQ(found.pick, PathPick::ElementRule);
    EXPECT_EQ(found.element->name(), "r.x");
    // `x2.r` is an instance, and has no `x` (deck `path_element_dot_owner`)
    EXPECT_FALSE(dotted_finder.find(nullptr, "x2.r.x", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::Hidden);
    EXPECT_EQ(error.line->name(), "r.x");
    EXPECT_EQ(error.at, 3u);
    EXPECT_EQ(error.owner_at, 5u);
}

// The lines of the branch taken are read with those around it, in line order:
// of a name that is written twice, the first line counts.
TEST(Paths, LinesOfABranch) {
    auto built = build(".subckt cell a b\nr1 a b 1\n.ends\n"
                       ".subckt other a b\nr2 a b 1\n.ends\n"
                       "xa 1 0 cell\n"
                       ".if (1)\nxa.b 1 0 other\nxa 1 0 other\n.else\nxc 1 0 cell\n.endif\n");
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    FoundPath found;
    PathError error;
    ASSERT_TRUE(finder.find(nullptr, "xa.b.r2", PathWant::Element, found, error));
    EXPECT_EQ(defs_of(found), "other");
    EXPECT_EQ(found.steps[1].name_length, 4u); // `xa.b`
    ASSERT_TRUE(finder.find(nullptr, "xa", PathWant::Instance, found, error));
    EXPECT_EQ(qualified(found.binds_to), "cell");
    EXPECT_FALSE(finder.find(nullptr, "xc", PathWant::Instance, found, error));
}

TEST(Paths, ManyReadings) {
    // Both `xa` and `xa.xa` continue `xa.xa.xa...`: the readings grow as
    // the Fibonacci numbers.
    std::string text;
    const int levels = 40;
    for (int k = 0; k < levels; ++k) {
        text += ".subckt c" + std::to_string(k) + " p\n";
        if (k + 1 < levels) text += "xa p c" + std::to_string(k + 1) + "\n";
        if (k + 2 < levels) text += "xa.xa p c" + std::to_string(k + 2) + "\n";
        text += ".ends\n";
    }
    text += "xa 1 c0\n";
    auto built = build(text);
    const TopLevel top = top_level(built->netlist);
    PathFinder finder(built->netlist, top);
    auto path = [](int count) {
        std::string path = "xa";
        for (int k = 0; k < count; ++k) path += ".xa";
        return path;
    };
    FoundPath found;
    PathError error;
    ASSERT_TRUE(finder.find(nullptr, path(10), PathWant::Instance, found, error));
    EXPECT_EQ(found.binds_to->name(), "c10");
    EXPECT_EQ(found.steps.back().sharing, 89u);
    EXPECT_FALSE(finder.find(nullptr, path(levels), PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::TooManyReadings);
}
