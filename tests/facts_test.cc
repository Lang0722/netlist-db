// The facts of the hierarchy (elab/facts.h): copies, bindings, devices,
// problems, the values that HSPICE rejects (elab/value_checks.h), and the
// definitions that the root does not reach.
#include <gtest/gtest.h>

#include <cctype>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "elab/facts.h"
#include "elab/value_checks.h"
#include "hier/roots.h"
#include "hier/walk.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "test_kit.h"

using namespace spice;
using namespace test_kit;

namespace {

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

// The facts of the root counted one instance after the other, as
// `what:count` (`copy def`, `bind line>def`, `device letter`, `problem path`).
class Tally : public HierarchyWalk {
  public:
    using HierarchyWalk::HierarchyWalk;
    std::map<std::string, Count> counts;

  protected:
    void enter() override {
        const SubcktDef* def = path().back().def;
        if (def != nullptr) counts["copy " + qualified(def)] += 1;
    }
    void element(const ElementLine& line) override {
        counts["device " + std::string(1, static_cast<char>(std::tolower(line.name()[0])))] += 1;
    }
    void subckt_line(const ElementLine& line, const SubcktDef* def) override {
        counts["bind " + qualified(path().back().def) + "." + std::string(line.name()) + ">" +
               qualified(def)] += 1;
    }
    void problem(const ElementLine*, SelectError error) override {
        if (error.kind != SelectError::Kind::NoSubckt) counts["problem " + error.message()] += 1;
    }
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

// The values that HSPICE rejects, as `line kind name:count`
std::vector<std::string> rejected(const HierFacts& facts) {
    std::vector<std::string> out;
    for (const HierFacts::Rejected& r : facts.rejected) {
        std::string what;
        switch (r.what.kind) {
        case RejectedValue::Kind::Undefined: what = "undefined " + r.what.name; break;
        case RejectedValue::Kind::Statistical: what = "statistical " + r.what.name; break;
        case RejectedValue::Kind::OverrideSelf: what = "self " + r.what.value; break;
        case RejectedValue::Kind::NameThenModel: what = "name_model " + r.what.name; break;
        case RejectedValue::Kind::InductorLevel: what = "level " + r.what.name; break;
        case RejectedValue::Kind::MosfetNodes:
            what = "nodes " + std::to_string(r.what.nodes);
            break;
        }
        out.push_back(std::string(r.line->name()) + " " + what + ":" + std::to_string(r.count));
    }
    return out;
}

// Each model with no card: a line that names it, the name, the number of lines
std::vector<std::string> missing(const HierFacts& facts) {
    std::vector<std::string> out;
    for (const HierFacts::MissingModel& m : facts.missing_models) {
        out.push_back(std::string(m.line->name()) + " " + std::string(m.what.model) + ":" +
                      std::to_string(m.lines) + (m.reached ? "" : " unreached"));
    }
    return out;
}

} // namespace

// The facts are what a walk of every instance counts.
TEST(HierFacts, FactsAreTheTallyOfTheWalk) {
    std::size_t decks = 0;
    for (const std::string& name : golden_cases()) {
        auto built = build_golden(name);
        Tally tally(built->netlist);
        tally.run(nullptr);
        EXPECT_EQ(tally_of(hierarchy_facts(built->netlist, nullptr)), tally.counts) << name;
        decks += 1;
    }
    EXPECT_GT(decks, 200u);
}

// The instance counts of HSPICE's circuit directory (golden `hier_counts`):
// `m` is not multiplied in.
TEST(HierFacts, Copies) {
    auto built = build_golden("hier_counts");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(copies(facts),
              (std::map<std::string, Count>{{"blk", 2}, {"mid", 5}, {"leaf", 17}, {"unused", 0}}));
    EXPECT_EQ(facts.definition(def_named(built->netlist, "unused"))->copies, 0u);
    EXPECT_NE(facts.definition(def_named(built->netlist, "leaf"))->copies, 0u);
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
    auto built = build_golden("nested_def_dynamic");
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
    auto built = build_golden("hier_unused_caller_reach");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(bindings(facts, "t", "xn"), (std::set<std::string>{"outer>only:1"}));
    EXPECT_EQ(bindings(facts, "spare", "xs"), (std::set<std::string>{"t:0"}));
    EXPECT_EQ(facts.definition(def_named(built->netlist, "spare"))->copies, 0u);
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
    auto built = build_golden("hier_reentry");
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
    EXPECT_EQ(facts.definition(def_named(built->netlist, "outer"))->copies, 0u);
}

// The values of the lines on instance paths, each line once with the
// instances that read it.
TEST(HierFacts, RejectedValues) {
    auto built = build(".model lmod l\n"
                       ".model l3 l level=3\n"
                       ".model nch nmos level=54\n"
                       ".model rmod r\n"
                       ".param rval=1k\n"
                       ".subckt s a b w=1\n"
                       "rs a b 'agauss(1k,0.1k,3)'\n"
                       "ru a b nosuch\n"
                       "rw a b w\n"
                       "l1 a b 1n lmod\n"
                       "l2 a b 1n l3\n"
                       "m1 a b 0 0 a b a b nch\n"
                       "r3 a b rval rmod\n"
                       ".ends\n"
                       ".subckt unused a\n"
                       "rv a 0 nowhere\n"
                       ".ends\n"
                       "x1 1 0 s\n"
                       "x2 1 0 s w=2\n");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    // golden `stat_direct`, `ind_model_nolevel`, `res_name_model`;
    // golden/NOTES.md for the 8 nodes
    EXPECT_EQ(rejected(facts),
              (std::vector<std::string>{"rs statistical agauss:2", "l1 level lmod:2",
                                        "m1 nodes 8:2", "r3 name_model rmod:2"}));
    // golden `unquoted_space`
    EXPECT_EQ(missing(facts), (std::vector<std::string>{"ru nosuch:1", "rv nowhere:1 unreached"}));
}

// The lines are counted once, also in a definition that has several cells: here
// the two instances of `s` have other values
TEST(HierFacts, MissingModels) {
    auto built = build(".model nch.1 nmos level=54\n"
                       ".model dn d\n"
                       ".subckt s a b w=1\n"
                       "m1 a b 0 0 nch w=w l=1\n"
                       "m2 a b 0 0 pch w=w l=1\n"
                       "m3 a b 0 0 PCH w=w l=1\n"
                       "d1 a b dn\n"
                       "q1 a b 0 dn\n"
                       "r1 a b w\n"
                       ".ends\n"
                       "x1 1 0 s\n"
                       "x2 1 0 s w=2\n"
                       "m4 1 1 0 0 pch\n");
    const HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(missing(facts), (std::vector<std::string>{"m2 pch:2", "q1 dn:1", "m4 pch:1"}));
}

// An X-line value that reads the name it passes, which no level above
// defines (golden `ovr_self_global`), at the top level and in a subckt.
TEST(HierFacts, AnOverrideOfItself) {
    const std::string body = ".subckt c a b w=2\nr1 a b w\n.ends\n"
                             ".subckt p a b\nxi a b c w='w*3'\n.ends\n"
                             "x1 1 0 c w='w*3'\nx2 1 0 p\n";
    auto built = build(body);
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(rejected(facts), (std::vector<std::string>{"x1 self w:1", "xi self w:1"}));
    // a top-level `.param` defines it
    auto defined = build(".param w=1\n" + body);
    EXPECT_TRUE(hierarchy_facts(defined->netlist, nullptr).rejected.empty());
}

// A top-level `.param` is evaluated at the top level, used or not (golden
// `pe_scope_global`, `param_undef_unused`): the last of its name counts
// (golden `dup_param`), a function body is not checked, and a name that a
// later `.alter` run defines counts as defined.
TEST(HierFacts, UndefinedTopParams) {
    auto built = build(".param a='b+1' d='c*2' c=1\n"
                       ".param g='h*2'\n"
                       ".param g=1\n"
                       ".param f(x)='x*q'\n"
                       ".param k='later*2'\n"
                       ".subckt s a\n.param inner='nowhere'\n.ends\n"
                       ".alter\n"
                       ".param later=1\n");
    const HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    const std::vector<UndefinedTopParam>& found = facts.undefined_top_params;
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].problem.value, "a");
    EXPECT_EQ(found[0].problem.name, "b");
    EXPECT_EQ(found[0].problem.text, "b+1");
}

// HSPICE takes a statistical function only as the whole value of a parameter,
// with no quotes. It looks at each parameter in effect, used or not (decks
// `stat_*` of scripts/hspice_kit/choices).
TEST(HierFacts, StatisticalFunctionsInExpressions) {
    const auto found = [](const std::string& deck) {
        auto built = build(deck);
        const HierFacts facts = hierarchy_facts(built->netlist, nullptr);
        std::string out;
        for (const StatisticalCall& call : facts.statistical_calls) {
            out.append(text_of(call.origin.file->text, call.origin.key));
            out += " " + call.function + " ";
        }
        return out;
    };
    EXPECT_EQ(found(".param k=agauss(1,0.1,3) l = GAUSS( 1 , 0.1 , '3' )\n"), "");
    for (const std::string value :
         {"'agauss(1,0.1,3)'", "\"agauss(1,0.1,3)\"", "'1+agauss(1,0.1,3)'", "1+agauss(1,0.1,3)",
          "agauss(1,0.1,3)*2", "-agauss(1,0.1,3)", "(agauss(1,0.1,3))",
          "'1 ? 2 : agauss(1,0.1,3)'", "agauss('agauss(1,0.1,3)',0.1,3)"}) {
        EXPECT_EQ(found(".param k=" + value + "\n"), "k agauss ") << value;
    }
    // a value that a later line replaces, and a function that hides the name
    EXPECT_EQ(found(".param k='agauss(1,0.1,3)'\n.param k=2\n"), "");
    EXPECT_EQ(found(".param unif(a,b)='(a+b)/2' k='unif(1,3)'\n"), "");
    EXPECT_EQ(found(".param f(x)='agauss(x,0.1,3)' k='f(1)'\n"), "f agauss ");

    const std::string body = ".subckt s a k='agauss(1,0.1,3)'\n.param p='2*gauss(1,0.1,3)'\n"
                             "r1 a 0 'k*p'\n.ends\n";
    EXPECT_EQ(found(body), "");
    EXPECT_EQ(found(body + "x1 a s\nx2 b s\n"), "k agauss p gauss ");
    EXPECT_EQ(found(body + "x1 a s k=agauss(2,0.1,3)\n"), "p gauss ");
    EXPECT_EQ(found(body + "x1 a s k='limit(1,0.1)'\n"), "k limit p gauss ");
}

// A name is undefined on the instance paths that lack it only: the key of an
// instance holds what its values read.
TEST(HierFacts, AnUndefinedNameOnSomePaths) {
    auto built = build(".subckt s a b\nr1 a b k\n.ends\n"
                       ".subckt with a b k=1\nxs a b s\n.ends\n"
                       ".subckt without a b\nxs a b s\n.ends\n"
                       "x1 1 0 with\nx2 1 0 without\nx3 1 0 with k=2\nx4 1 0 without\n");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(missing(facts), (std::vector<std::string>{"r1 k:1"}));
}

// The words before the `r=` of an R line are read too (elab/rcl_line.h): a name
// or an expression there is the value, so the key of an instance holds what it
// reads.
TEST(HierFacts, AnUndefinedWordBeforeTheKeyOnSomePaths) {
    auto built = build(".subckt s a b\nr1 a b rv r=5k\nr2 a b 'rv*2' r=5k\n.ends\n"
                       "x1 1 0 s rv=1k\nx2 1 0 s\nx3 1 0 s rv=2k\n");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(missing(facts), (std::vector<std::string>{"r1 rv:1"}));
    EXPECT_EQ(rejected(facts), (std::vector<std::string>{"r2 undefined rv:1"}));
}

// `R1 a b rv 2m`: without a card `rv` the word is the value, not the model.
TEST(HierFacts, AnUndefinedWordInTheModelPlaceOnSomePaths) {
    auto built = build(".subckt s a b\nr1 a b rv 2m\n.ends\n"
                       "x1 1 0 s rv=1k\nx2 1 0 s\nx3 1 0 s rv=2k\n");
    HierFacts facts = hierarchy_facts(built->netlist, nullptr);
    EXPECT_EQ(missing(facts), (std::vector<std::string>{"r1 rv:1"}));
}
