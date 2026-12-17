// The facts of the hierarchy (hier/facts.h): copies, bindings, devices,
// problems, and the definitions that the root does not reach.
#include <gtest/gtest.h>

#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "hier/facts.h"
#include "hier/roots.h"
#include "hier/walk.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;

namespace {

// A netlist. (It points into the deck.)
struct Built {
    Deck deck;
    Netlist netlist;
};

std::unique_ptr<Built> build_file(const std::string& path) {
    auto built = std::make_unique<Built>();
    built->deck = parse_deck({path});
    built->netlist = build_netlist(built->deck);
    return built;
}

// The netlist `text` (a title line is added)
std::unique_ptr<Built> build(const std::string& text) {
    TempFolder folder;
    return build_file(folder.write("deck.sp", "* test\n" + text).string());
}

std::unique_ptr<Built> golden(const std::string& name) {
    return build_file(std::string(SPICE_REPO_DIR) + "/golden/cases/" + name + "/deck.sp");
}

std::string qualified(const SubcktDef* def) { return def == nullptr ? "-" : qualified_name(*def); }

// The copies of each definition, by qualified name
std::map<std::string, Count> copies(const HierFacts& facts) {
    std::map<std::string, Count> copies;
    for (const HierFacts::Definition& def : facts.definitions) {
        copies[qualified_name(*def.def)] = def.copies;
    }
    return copies;
}

// The bindings of the X line `line` of `owner` (empty: the top level), as
// `definition:count`
std::set<std::string> bindings(const HierFacts& facts, const std::string& owner,
                               const std::string& line) {
    std::set<std::string> found;
    for (const HierFacts::XLine& x : facts.x_lines) {
        std::string at = x.owner == nullptr ? "" : qualified_name(*x.owner);
        if (at != owner || x.line->name() != line) continue;
        for (const HierFacts::Binding& b : x.bindings) {
            found.insert(qualified(b.def) + ":" + std::to_string(b.count));
        }
    }
    return found;
}

Count devices(const HierFacts& facts, char letter) {
    for (const HierFacts::Devices& d : facts.devices) {
        if (d.letter == letter) return d.count;
    }
    return 0;
}

const SubcktDef* def_named(const Netlist& netlist, const std::string& name) {
    return find_definition(netlist, name).def;
}

// The facts of the root counted one instance after the other, as
// `what:count` (`copy def`, `bind line>def`, `device letter`, `problem path`).
class Tally : public HierarchyWalk {
  public:
    using HierarchyWalk::HierarchyWalk;
    std::map<std::string, Count> counts;

  protected:
    void enter(const ElementLine*, const SubcktDef* def) override {
        if (def != nullptr) counts["copy " + qualified(def)] += 1;
        owners_.push_back(def);
    }
    void leave(const ElementLine*) override { owners_.pop_back(); }
    void element(const ElementLine& line) override {
        counts["device " + std::string(1, static_cast<char>(std::tolower(line.name()[0])))] += 1;
    }
    void subckt_line(const ElementLine& line, const SubcktDef* def) override {
        counts["bind " + qualified(owners_.back()) + "." + std::string(line.name()) + ">" +
               qualified(def)] += 1;
    }
    void problem(std::string_view, std::string_view, SelectError error) override {
        if (error.kind != SelectError::Kind::NoSubckt) counts["problem " + error.message()] += 1;
    }

  private:
    std::vector<const SubcktDef*> owners_;
};

std::map<std::string, Count> tally_of(const HierFacts& facts) {
    std::map<std::string, Count> counts;
    for (const HierFacts::Definition& def : facts.definitions) {
        if (def.copies != 0) counts["copy " + qualified(def.def)] += def.copies;
    }
    for (const HierFacts::Devices& d : facts.devices) {
        counts["device " + std::string(1, d.letter)] += d.count;
    }
    for (const HierFacts::XLine& x : facts.x_lines) {
        for (const HierFacts::Binding& b : x.bindings) {
            if (b.count == 0) continue;
            counts["bind " + qualified(x.owner) + "." + std::string(x.line->name()) + ">" +
                   qualified(b.def)] += b.count;
        }
    }
    for (const HierFacts::Problem& p : facts.problems)
        counts["problem " + p.error.message()] += p.count;
    return counts;
}

} // namespace

// The counting walk gives what a walk of every instance counts.
TEST(HierFacts, FactsAreTheTallyOfTheWalk) {
    std::filesystem::path cases = std::filesystem::path(SPICE_REPO_DIR) / "golden" / "cases";
    std::size_t decks = 0;
    for (const auto& entry : std::filesystem::directory_iterator(cases)) {
        std::filesystem::path deck = entry.path() / "deck.sp";
        if (!std::filesystem::exists(deck)) continue;
        auto built = build_file(deck.string());
        Tally tally(built->netlist);
        tally.run(nullptr);
        EXPECT_EQ(tally_of(hierarchy_facts(built->netlist, nullptr)), tally.counts) << deck;
        decks += 1;
    }
    EXPECT_GT(decks, 200u);
}

// The instance counts of HSPICE's circuit directory (golden `hier_counts`):
// `m` is not multiplied in.
TEST(HierFacts, Copies) {
    auto built = golden("hier_counts");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(copies(facts),
              (std::map<std::string, Count>{{"blk", 2}, {"mid", 5}, {"leaf", 17}, {"unused", 0}}));
    EXPECT_FALSE(facts.definition(def_named(built->netlist, "unused"))->reached);
    EXPECT_TRUE(facts.definition(def_named(built->netlist, "leaf"))->reached);
    EXPECT_EQ(facts.instances, 24u);
    EXPECT_EQ(devices(facts, 'r'), 48u);
    EXPECT_EQ(devices(facts, 'm'), 17u);
    EXPECT_EQ(devices(facts, 'c'), 5u);
    EXPECT_EQ(devices(facts, 'v'), 1u);
    EXPECT_EQ(bindings(facts, "", "x1"), (std::set<std::string>{"blk:1"}));
    EXPECT_EQ(bindings(facts, "blk", "xm2"), (std::set<std::string>{"mid:2"}));
    EXPECT_EQ(bindings(facts, "mid", "xl1"), (std::set<std::string>{"leaf:5"}));
    EXPECT_TRUE(facts.problems.empty());
}

// An X line binds along the instance path (golden `nested_def_dynamic`).
TEST(HierFacts, BindingsFollowTheInstancePath) {
    auto built = golden("nested_def_dynamic");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(bindings(facts, "deep2", "xc"), (std::set<std::string>{"cell:1", "outer>cell:2"}));
    EXPECT_EQ(copies(facts)["deep2"], 3u);
    EXPECT_EQ(copies(facts)["outer>cell"], 2u);
}

TEST(HierFacts, LinesWithNoDefinition) {
    auto built = build(".subckt cell a\n"
                       "xn a nosuch\n"
                       ".ends\n"
                       "x1 1 cell\n"
                       "x2 1 cell\n"
                       "x3 1 cell\n"
                       "x9 1 nosuch\n");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(bindings(facts, "cell", "xn"), (std::set<std::string>{"-:3"}));
    EXPECT_EQ(bindings(facts, "", "x9"), (std::set<std::string>{"-:1"}));
    EXPECT_TRUE(facts.problems.empty());
}

// Definitions that the root does not reach are walked where they are
// written, and their X lines get bindings with no count (golden
// `hier_unused_caller_reach`).
TEST(HierFacts, UnreachedDefinitions) {
    auto built = golden("hier_unused_caller_reach");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(bindings(facts, "t", "xn"), (std::set<std::string>{"outer>only:1"}));
    EXPECT_EQ(bindings(facts, "spare", "xs"), (std::set<std::string>{"t:0"}));
    EXPECT_FALSE(facts.definition(def_named(built->netlist, "spare"))->reached);
    EXPECT_EQ(copies(facts)["t"], 1u);

    // A definition that only unused ones call is walked as called from them,
    // in any order of the definitions.
    for (bool u1_first : {true, false}) {
        std::string u1 = ".subckt u1 p\n.subckt only p\n.ends\nxu p u2\n.ends\n";
        std::string u2 = ".subckt u2 p\nxq p only\n.ends\n";
        auto deck = build((u1_first ? u1 + u2 : u2 + u1) + "r1 1 0 1\n");
        HierFacts unused = hierarchy_facts(deck->netlist, nullptr);
        EXPECT_EQ(bindings(unused, "u2", "xq"), (std::set<std::string>{"u1>only:0"}));
        EXPECT_EQ(unused.instances, 0u);
        EXPECT_TRUE(unused.problems.empty());
        EXPECT_TRUE(unused.unreached_problems.empty());
    }
}

// A definition twice on one instance path (golden `hier_reentry`, which
// HSPICE rejects): the walk does not go in, and the copies there are not
// known.
TEST(HierFacts, Recursion) {
    auto built = golden("hier_reentry");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    ASSERT_EQ(facts.problems.size(), 1u);
    const HierFacts::Problem& problem = facts.problems.front();
    EXPECT_EQ(problem.error.kind, SelectError::Kind::Recursive);
    EXPECT_EQ(problem.path, "x1.xb.xa");
    EXPECT_EQ(problem.count, 1u);
    EXPECT_EQ(qualified(problem.owner), "bb");
    EXPECT_EQ(qualified(problem.binds_to), "aa");
    EXPECT_EQ(problem.line->name(), "xa");
    EXPECT_FALSE(facts.definition(def_named(built->netlist, "aa"))->copies_known);
    EXPECT_FALSE(facts.definition(def_named(built->netlist, "bb"))->copies_known);
    EXPECT_TRUE(facts.definition(def_named(built->netlist, "aa>zz"))->copies_known);

    // A cycle that no path from the root goes through
    auto unused = build(".subckt a p\nxb p b\n.ends\n.subckt b p\nxa p a\n.ends\nr1 1 0 1\n");
    HierFacts cycle = hierarchy_facts(unused->netlist, nullptr);
    EXPECT_TRUE(cycle.problems.empty());
    ASSERT_EQ(cycle.unreached_problems.size(), 1u);
    EXPECT_EQ(cycle.unreached_problems.front().error.kind, SelectError::Kind::Recursive);
    EXPECT_EQ(cycle.unreached_problems.front().path, "xb.xa");
}

TEST(HierFacts, ConditionsAndNodeCounts) {
    auto built = build(".subckt cell a\n"
                       ".if (nowhere > 1)\n"
                       "r1 a 0 1\n"
                       ".endif\n"
                       "xp a 0 two\n"
                       ".ends\n"
                       ".subckt two a\n"
                       ".ends\n"
                       "x1 1 cell\n"
                       "x2 1 cell\n");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    ASSERT_EQ(facts.problems.size(), 2u);
    EXPECT_EQ(facts.problems[0].error.kind, SelectError::Kind::Condition);
    EXPECT_EQ(facts.problems[0].line, nullptr);
    EXPECT_EQ(facts.problems[0].path, "x1.if");
    EXPECT_EQ(facts.problems[0].count, 2u);
    EXPECT_EQ(facts.problems[1].error.kind, SelectError::Kind::NodeCount);
    EXPECT_EQ(facts.problems[1].path, "x1.xp");
    EXPECT_EQ(facts.problems[1].count, 2u);
    // The line binds, and makes no instance.
    EXPECT_EQ(bindings(facts, "cell", "xp"), (std::set<std::string>{"two:2"}));
    EXPECT_EQ(copies(facts)["two"], 0u);
    EXPECT_EQ(devices(facts, 'r'), 0u);
}

// 2^64 instances or more are an overflow, not a wrapped count.
TEST(HierFacts, Overflow) {
    std::string text = ".subckt l64 a\nr1 a 0 1\n.ends\n";
    for (int k = 63; k >= 0; --k) {
        std::string below = "l" + std::to_string(k + 1);
        text +=
            ".subckt l" + std::to_string(k) + " a\nx1 a " + below + "\nx2 a " + below + "\n.ends\n";
    }
    text += "x0 1 l0\n";
    auto built = build(text);
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(copies(facts)["l63"], Count{1} << 63);
    EXPECT_EQ(copies(facts)["l64"], kCountOverflow);
    EXPECT_EQ(devices(facts, 'r'), kCountOverflow);
    EXPECT_EQ(facts.instances, kCountOverflow);
    EXPECT_EQ(bindings(facts, "l63", "x1"),
              (std::set<std::string>{"l64:" + std::to_string(Count{1} << 63)}));
}

// A nested subckt that no X line calls changes no lookup: 60 levels of two
// definitions, each with a nested `help`, count as fast as with none.
TEST(HierFacts, UncalledNestedDefinitionsAddNoLists) {
    std::string text;
    const int levels = 60;
    for (int k = 0; k < levels; ++k) {
        const std::string next = std::to_string(k + 1);
        for (const char* x : {"a", "b"}) {
            text += ".subckt " + std::string(x) + std::to_string(k) +
                    " p\n.subckt help p\n.ends\nxa p a" + next + "\nxb p b" + next + "\n.ends\n";
        }
    }
    const std::string last = std::to_string(levels);
    text += ".subckt a" + last + " p\nr1 p 0 1\n.ends\n.subckt b" + last + " p\nr1 p 0 1\n.ends\n";
    text += "x0 1 a0\n";
    auto built = build(text);
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(copies(facts)["a" + last], Count{1} << (levels - 1));
    EXPECT_EQ(copies(facts)["a0>help"], 0u);
    EXPECT_EQ(devices(facts, 'r'), Count{1} << levels);
}

// From a nested root: the top level is walked as a level the root does not
// reach.
TEST(HierFacts, FromANestedRoot) {
    auto built = build(".subckt cell a\nr1 a 0 1\n.ends\n"
                       ".subckt outer a\n"
                       ".subckt cell a\nr1 a 0 2\nr2 a 0 2\n.ends\n"
                       ".subckt deep a\nxc a cell\n.ends\n"
                       ".ends\n"
                       "x1 1 outer\n");
    const SubcktDef* deep = def_named(built->netlist, "outer>deep");
    HierFacts facts = hierarchy_facts(built->netlist, deep);
    EXPECT_EQ(facts.root, deep);
    EXPECT_EQ(copies(facts), (std::map<std::string, Count>{
                                 {"cell", 0}, {"outer", 0}, {"outer>cell", 1}, {"outer>deep", 1}}));
    EXPECT_EQ(devices(facts, 'r'), 2u);
    EXPECT_EQ(bindings(facts, "outer>deep", "xc"), (std::set<std::string>{"outer>cell:1"}));
    EXPECT_EQ(bindings(facts, "", "x1"), (std::set<std::string>{"outer:0"}));
    EXPECT_FALSE(facts.definition(def_named(built->netlist, "outer"))->reached);
}
