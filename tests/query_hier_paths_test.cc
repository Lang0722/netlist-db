// Instance paths in `element_info`: names with a `.`, the instance that
// HSPICE gives a full name to when two share it (breadth-first creation
// order), and the caveats on the path.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Columns = std::vector<std::pair<string, string>>;

namespace {

string case_file(const string& name, const string& file) {
    return repo("golden/cases/" + name + "/" + file);
}

string deck_of(const string& name) { return case_file(name, "deck.sp"); }

// The `r` text of a resistor answer, as a number; a test failure when it is
// not one
std::optional<double> r_value(const ElementInfo& e) {
    for (const NameText& p : e.params) {
        if (p.name != "r") continue;
        char* end = nullptr;
        const double value = std::strtod(p.text.c_str(), &end);
        if (p.text.empty() || *end != '\0') ADD_FAILURE() << "not a number: " << p.text;
        return value;
    }
    return std::nullopt;
}

// The expected resistor with the path `path` of `want`; null when none
const Json* resistor_at(const Json& want, const string& path) {
    for (const Json& r : want["resistors"].elements()) {
        if (string_of(r["path"]) == path) return &r;
    }
    return nullptr;
}

std::vector<string> words_of(const string& line) {
    std::istringstream in(line);
    std::vector<string> words;
    for (string w; in >> w;)
        words.push_back(w);
    return words;
}

// The `.print dc` columns of the listing of `name`: (header, value), in
// order, over every printed block
Columns printed(const string& name) {
    const std::vector<string> lines = lines_of(read_file(case_file(name, "hspice.lis")));
    Columns out;
    for (std::size_t k = 0; k + 2 < lines.size(); ++k) {
        if (!starts_with(
                lines[k].substr(std::min(lines[k].find_first_not_of(" \t"), lines[k].size())),
                "volt "))
            continue;
        const std::vector<string> heads = words_of(lines[k + 1]);
        const std::vector<string> values = words_of(lines[k + 2]);
        for (std::size_t i = 0; i < heads.size() && i + 1 < values.size(); ++i)
            out.emplace_back(heads[i], values[i + 1]);
    }
    return out;
}

// The printed value of the column `header` of `name`; a test failure when
// there is none
string printed_value(const string& name, const string& header) {
    const Columns p = printed(name);
    for (const auto& [h, v] : p) {
        if (h == header) return v;
    }
    ADD_FAILURE() << name << ": no printed column " << header;
    return "";
}

} // namespace

TEST(HierPaths, PathWithDottedInstanceName) {
    Net net = load(repo("tests/decks/top.sp"));
    const ElementInfo x = info(net, "x0.aaa");
    EXPECT_EQ(x.path, "x0.aaa");
    EXPECT_EQ(x.kind, "instance");
    EXPECT_EQ(x.def, "(top level)");
    EXPECT_EQ(x.callee, "NHVT11LL_CKT");
    EXPECT_EQ(x.binds_to, "");
    EXPECT_TRUE(ends_with(x.loc.file, "top.sp")) << x.loc.file;
    EXPECT_EQ(x.loc.line, 3u);
    std::vector<std::pair<string, string>> w;
    for (const NameText& p : x.params)
        w.emplace_back(p.name, p.text);
    EXPECT_EQ(w, (std::vector<std::pair<string, string>>{{"W", "0.135u"}, {"L", "40.00n"}}));
    // any letter case
    EXPECT_EQ(info(net, "X0.AAA").path, "x0.aaa");
    // from an included file
    EXPECT_EQ(info(net, "x0.bbb").loc.line, 1u);
    // no definition of NHVT11LL_CKT, which 3 lines call
    EXPECT_EQ(with_code(net, "unresolved_subckt").size(), 1u);
}

TEST(HierPaths, PathFirstCreatedMatch) {
    TempFolder folder;
    Net net = load_text(folder, "longest",
                        "* t\n"
                        ".subckt cell a\n"
                        "r2 a 0 1\n"
                        "r9 a 0 9\n"
                        ".ends\n"
                        ".subckt other a\n"
                        "r5 a 0 5\n"
                        ".ends\n"
                        "x1 1 cell\n"
                        "x1.r2 1 other\n");
    // `x1.r2` names the top-level instance `x1.r2` and the `r2` of `x1`:
    // HSPICE finds an element by splitting its path at the last `.` (golden
    // `elem_dotted_name_collision`), so the device `r2` of `x1` wins, with a
    // caveat
    const ElementInfo x = info(net, "x1.r2");
    EXPECT_EQ(x.def, "cell");
    EXPECT_EQ(x.kind, "resistor");
    EXPECT_TRUE(any_holds(x.caveats, "names 2 elements")) << joined(x.caveats);
    // as a scope, the path is the instance
    const Reply<Resolved> scope = net.resolve_param("x1.r2", "nosuch");
    if (scope.failed_with(QueryError::Kind::BadArgument)) {
        EXPECT_FALSE(contains(scope.error.message, "not a subckt instance")) << scope.error.message;
    }
    EXPECT_EQ(info(net, "x1.r2.r5").def, "other");
    // `x1.r9` names no top-level element: x1, then r9 in `cell`
    EXPECT_EQ(info(net, "x1.r9").def, "cell");
    // not found: the suggestions are close names in that scope
    const Reply<ElementInfo> missing = net.element_info("x1.r3");
    ASSERT_TRUE(missing.failed_with(QueryError::Kind::NotFound)) << missing.error.message;
    EXPECT_EQ(missing.error.what, "element");
    EXPECT_TRUE(std::find(missing.error.suggestions.begin(), missing.error.suggestions.end(),
                          "x1.r2") != missing.error.suggestions.end())
        << joined(missing.error.suggestions);
    // a path cannot go on below a device
    EXPECT_TRUE(net.element_info("x1.r9.foo").failed_with(QueryError::Kind::BadArgument));
    // the root is not an element
    EXPECT_TRUE(net.element_info("").failed_with(QueryError::Kind::BadArgument));
}

TEST(HierPaths, GoldenHierDottedNames) {
    // instance names with `.`: the top level has `x0.xm` (cell3) and `x0`
    // (wrap), and wrap holds `xm.n` (cell3). HSPICE lists `x0.xm.n` (cell3,
    // x0.xm.n.rc=3): the instance `x0.xm.n` is wrap's `xm.n` under `x0`, as
    // `x0.xm` (cell3) has no `n`
    Net net = load(deck_of("hier_dotted_names"));
    const Json want = expected("hier_dotted_names");
    const std::vector<Json>& resistors = want["resistors"].elements();
    EXPECT_EQ(resistors.size(), 10u);
    for (const Json& r : resistors) {
        const string path = string_of(r["path"]);
        const ElementInfo e = info(net, path);
        EXPECT_EQ(e.kind, "resistor") << path;
        EXPECT_EQ(e.path, path);
        EXPECT_EQ(r_value(e), r["value"].number()) << path;
    }
    EXPECT_EQ(info(net, "x0.xm.n.rc").def, "cell3");
    const ElementInfo xmn = info(net, "X0.XM.N");
    EXPECT_EQ(xmn.path, "x0.xm.n");
    EXPECT_EQ(xmn.def, "wrap");
    EXPECT_EQ(xmn.binds_to, "cell3");
    EXPECT_EQ(info(net, "x0.xm").def, "(top level)");
    EXPECT_EQ(info(net, "x0.xm.rc").def, "cell3");
    EXPECT_EQ(info(net, "x0.xq.rc").def, "cell");
    // no element: the error of the first instance with the longest full
    // name on the path
    const Reply<ElementInfo> missing = net.element_info("x0.xm.n.rq");
    ASSERT_TRUE(missing.failed_with(QueryError::Kind::NotFound)) << missing.error.message;
    EXPECT_EQ(missing.error.suggestions, std::vector<string>{"x0.xm.n.rc"});
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
}

TEST(HierPaths, GoldenHierDottedCollision) {
    // two instances get one full name (instance names with a `.`). HSPICE
    // creates the instances breadth-first (level by level, then by parent,
    // then by line) and gives the full name to the first one; it lists the
    // later one as circuit `.` (golden/NOTES.md)
    for (const auto& [name, first_def, shared] : std::vector<std::tuple<string, string, string>>{
             // the top-level `x0.xq` (level 1) before wrap's `xq` under `x0`
             {"hier_dotted_collision", "(top level)", "x0.xq"},
             // `x0.xa` (mid) comes first, but wrap's `xa.xb.xc` (level 2) is
             // created before mid2's `xc` (level 3)
             {"hier_dotted_collision_deep", "wrap", "x0.xa.xb.xc"},
             // level 2: the parent `x0` (wrap) comes before `x0.xa` (mid)
             {"hier_dotted_collision_order", "wrap", "x0.xa.xb"},
             // the same with the parents in the other order
             {"hier_dotted_collision_order_rev", "mid", "x0.xa.xb"},
             // level 2: the parent first, then the `X` line: wrap's second
             // line `xa.xb` comes before mid's first line `xb`
             {"hier_dotted_collision_xline_order", "wrap", "x0.xa.xb"},
         }) {
        Net net = load(deck_of(name));
        const Json want = expected(name);
        for (const Json& r : want["resistors"].elements()) {
            const string path = string_of(r["path"]);
            const ElementInfo e = info(net, path);
            EXPECT_EQ(e.path, path) << name;
            EXPECT_EQ(e.kind, "resistor") << name << ": " << path;
            EXPECT_EQ(r_value(e), r["value"].number()) << name << ": " << path;
        }
        // the resistor of the later instance (circuit `.`) has no path: its
        // path names the resistor of the first instance
        const std::vector<Json>& unnamed = want["extra"]["unnamed_circuit_resistors"].elements();
        ASSERT_EQ(unnamed.size(), 1u) << name;
        const ElementInfo e = info(net, shared + "." + string_of(unnamed[0]["element"]));
        EXPECT_NE(r_value(e), unnamed[0]["value"].number()) << name;
        EXPECT_TRUE(any_holds(e.caveats, "2 instances have the full name"))
            << name << ": " << joined(e.caveats);
        // the instance path names the first instance
        const ElementInfo x = info(net, shared);
        EXPECT_EQ(x.def, first_def) << name;
        EXPECT_TRUE(any_holds(x.caveats, "`" + shared + "`")) << name << ": " << joined(x.caveats);
        EXPECT_TRUE(problems(net).empty()) << name << ": " << shown(problems(net));
        const std::optional<std::uint64_t> instances = expanded_instances(net.summary());
        ASSERT_TRUE(instances) << name;
        EXPECT_EQ(instances, want["totals"]["subckt_instances"].natural()) << name;
    }
    Net net = load(deck_of("hier_dotted_collision_deep"));
    EXPECT_EQ(info(net, "x0.xa.xb.xc.rl").def, "leafb");
    const ElementInfo xc = info(net, "x0.xa.xb.xc");
    EXPECT_EQ(xc.def, "wrap");
    EXPECT_EQ(xc.binds_to, "leafb");
    EXPECT_EQ(info(net, "x0.xa.xb").binds_to, "mid2");

    // below the later instance, the instances still get full names from the
    // shared one: `.print i(x0.xa.xb.xk.rk)` finds the `rk` of mid's `xb`
    // (cella) -> `xk` (leafk), `i(x0.xa.xb.rc)` the `rc` of wrap's `xa.xb`
    // (cellb), and `i(x0.xa.xb.xk.rc)` nothing
    const string name = "hier_dotted_collision_below";
    const string lis = read_file(case_file(name, "hspice.lis"));
    EXPECT_TRUE(contains(lis, "Could not find branch element .rc"));
    std::vector<string> printed_lines;
    for (const string& l : lines_of(lis)) {
        if (printed_lines.empty() && !contains(l, "dc transfer curves")) continue;
        if (printed_lines.size() == 6) break;
        printed_lines.push_back(l);
    }
    EXPECT_TRUE(any_holds(printed_lines, "117.6471m  250.0000m")) << joined(printed_lines, "\n");
    net = load(deck_of(name));
    const ElementInfo rk = info(net, "x0.xa.xb.xk.rk");
    EXPECT_EQ(rk.def, "leafk");
    EXPECT_EQ(r_value(rk), 5.0);
    EXPECT_TRUE(any_holds(rk.caveats, "`x0.xa.xb`")) << joined(rk.caveats);
    const ElementInfo xk = info(net, "x0.xa.xb.xk");
    EXPECT_EQ(xk.def, "cella");
    EXPECT_EQ(xk.binds_to, "leafk");
    const ElementInfo rc = info(net, "x0.xa.xb.rc");
    EXPECT_EQ(rc.def, "cellb");
    EXPECT_EQ(r_value(rc), 3.0);
    EXPECT_TRUE(net.element_info("x0.xa.xb.xk.rc").failed_with(QueryError::Kind::NotFound));
    ASSERT_EQ(problems(net).size(), 1u) << shown(problems(net));
    EXPECT_TRUE(contains(problems(net)[0].message, "has no element `x0.xa.xb.xk.rc`"));
    // a device that only the later instance holds has no path
    TempFolder folder;
    net = load_text(folder, "dotted_hidden",
                    "* t\n.subckt cella a b\nrc a b 2\n.ends\n.subckt cellb a b\nrd a b 3\n.ends\n"
                    ".subckt mid a b\nxb a b cella\n.ends\n.subckt wrap a b\nxa.xb a b cellb\n"
                    ".ends\nx0 1 0 wrap\nx0.xa 1 0 mid\n");
    const Reply<ElementInfo> hidden = net.element_info("x0.xa.xb.rc");
    ASSERT_TRUE(hidden.failed_with(QueryError::Kind::BadArgument)) << hidden.error.message;
    EXPECT_TRUE(contains(hidden.error.message, "hier_dotted_collision_hidden"))
        << hidden.error.message;
    EXPECT_EQ(info(net, "x0.xa.xb.rd").def, "cellb");
}

TEST(HierPaths, GoldenElemDottedNameCollision) {
    // two resistors have the full path `x0.ra.rb`: the device `rb` of the
    // instance `x0.ra` (cell) and the device `ra.rb` of `x0` (wrap). In both
    // line orders, `.print i(x0.ra.rb)` gives 333.3333m, the current of
    // cell's `rb` (2 ohm, with rt1 = 1 ohm): HSPICE splits the path at its
    // last `.`, takes the first circuit with the full name `x0.ra`, then its
    // `rb`
    for (const string name : {"elem_dotted_name_collision", "elem_dotted_name_collision_rev"}) {
        EXPECT_EQ(printed_value(name, "x0.ra.rb"), "333.3333m") << name;
        const Json want = expected(name);
        const std::vector<Json>& shared = want["extra"]["shared_path_resistors"].elements();
        EXPECT_EQ(shared.size(), 2u) << name;
        const Json* rb = nullptr;
        for (const Json& r : shared) {
            if (string_of(r["element"]) == "rb") rb = &r;
        }
        ASSERT_NE(rb, nullptr) << name;
        EXPECT_EQ(string_of((*rb)["definition"]), "cell") << name;
        Net net = load(deck_of(name));
        EXPECT_TRUE(problems(net).empty()) << name << ": " << shown(problems(net));
        const ElementInfo e = info(net, "x0.ra.rb");
        EXPECT_EQ(e.def, "cell") << name;
        EXPECT_EQ(e.kind, "resistor") << name;
        EXPECT_EQ(r_value(e), (*rb)["value"].number()) << name;
        // the caveat names the rule and the other element
        bool named_rule = false;
        for (const string& c : e.caveats)
            named_rule |= contains(c, "longest") && contains(c, "elem_dotted_name_collision");
        EXPECT_TRUE(named_rule) << name << ": " << joined(e.caveats);
        const ElementParams r = net.resolve_element("x0.ra.rb").get();
        ASSERT_TRUE(has_named(r.params, "r")) << name;
        EXPECT_EQ(value_of(named(r.params, "r")), 2.0) << name;
        // the instance `x0.ra` is cell's
        EXPECT_EQ(info(net, "x0.ra").binds_to, "cell");
    }
}

// Decks of scripts/hspice_kit/choices: an element is in the instance with the longest full name
// that its path starts with, or nowhere.
TEST(HierPaths, ADeviceWithADotInItsName) {
    const auto deck = [](const string& name) {
        return load(test_kit::repo("scripts/hspice_kit/choices/" + name + "/deck.sp"));
    };
    for (const auto& [name, path, ohms] : std::vector<std::tuple<string, string, double>>{
             {"path_element_dot", "x1.r.1", 1e3},
             {"path_element_dot_three", "x0.ra.rb.rc", 1e3},
             {"path_element_dot_longest", "x0.ra.rb.rc", 2e3},
             {"path_element_dot_owner", "x1.r.r9", 4e3},
             {"path_element_dot_later", "x0.xa.xb.rc", 3e3},
         }) {
        const Net net = deck(name);
        const ElementParams r = net.resolve_element(path).get();
        ASSERT_TRUE(has_named(r.params, "r")) << name;
        EXPECT_EQ(value_of(named(r.params, "r")), ohms) << name;
        EXPECT_FALSE(any_holds(info(net, path).caveats, "may not find")) << name;
    }
    // HSPICE: `Could not find branch element`
    for (const auto& [name, path, owner] : std::vector<std::tuple<string, string, string>>{
             {"path_element_dot_owner", "x1.r.1", "`x1.r`"},
             {"path_element_dot_owner_rev", "x0.ra.rb", "`x0.ra`"},
             {"path_element_dot_two", "x0.ra.rb.rc", "`x0.ra`"},
             {"path_element_dot_later", "x0.xa.xb.r.b", "`x0.xa.xb`"},
         }) {
        const Reply<ElementInfo> hidden = deck(name).element_info(path);
        ASSERT_TRUE(hidden.failed_with(QueryError::Kind::BadArgument)) << name;
        EXPECT_TRUE(contains(hidden.error.message, owner)) << hidden.error.message;
    }
}

TEST(HierPaths, GoldenHierDottedCollisionHidden) {
    // cellb (wrap's `xa.xb` under `x0`) gets `x0.xa.xb`; cella (mid's `xb`
    // under `x0.xa`) is the later instance with that name and the only one
    // with an `rz`: HSPICE does not find `x0.xa.xb.rz`
    const string name = "hier_dotted_collision_hidden";
    EXPECT_TRUE(contains(read_file(case_file(name, "hspice.lis")),
                         "Could not find branch element x0.xa.xb.rz"));
    EXPECT_EQ(printed_value(name, "x0.xa.xb.rc"), "250.0000m");
    Net net = load(deck_of(name));
    ASSERT_EQ(problems(net).size(), 2u) << shown(problems(net));
    EXPECT_TRUE(contains(problems(net)[0].message, "has no element `x0.xa.xb.rz`"));
    EXPECT_TRUE(contains(problems(net)[1].message, "has no element `x0.xa.xb.rq`"));
    const Reply<ElementInfo> rz = net.element_info("x0.xa.xb.rz");
    ASSERT_TRUE(rz.failed_with(QueryError::Kind::BadArgument)) << rz.error.message;
    const string& msg = rz.error.message;
    EXPECT_TRUE(contains(msg, "hier_dotted_collision_hidden")) << msg;
    EXPECT_TRUE(contains(msg, "cella") && contains(msg, "cellb")) << msg;
    const ElementInfo rc = info(net, "x0.xa.xb.rc");
    EXPECT_EQ(rc.def, "cellb");
    EXPECT_EQ(r_value(rc), 3.0);
}

TEST(HierPaths, GoldenHierDottedCollisionShift) {
    // the later `x0.xa.xb` (cella, circuit 5) is not the last circuit: the
    // directory shifts the names of circuits 5 to 7, but `.print` finds the
    // elements by their own paths
    const string name = "hier_dotted_collision_shift";
    const string lis = read_file(case_file(name, "hspice.lis"));
    EXPECT_TRUE(contains(lis, "        5 x9.xp.                          cella"));
    EXPECT_TRUE(contains(lis, "        7 .                               leafk"));
    // `i(x0.xa.xb.xk.rk)` (header `.rk`) is leafk's `rk` (7:rk in the `.op`
    // listing), `i(x9.xp.rp)` (header `x0.xa.xb.xk.rp`) leafp's `rp` (6:rp)
    EXPECT_EQ(printed_value(name, ".rk"), "117.6471m");
    EXPECT_EQ(printed_value(name, "x0.xa.xb.xk.rp"), "115.7895m");
    EXPECT_EQ(printed_value(name, "x0.xa.xb.rc"), "250.0000m");
    const Json want = expected(name);
    const std::vector<Json>& collided = want["extra"]["collided_circuits"].elements();
    ASSERT_EQ(collided.size(), 1u);
    EXPECT_EQ(collided[0].natural(), 5u);
    Net net = load(deck_of(name));
    EXPECT_TRUE(problems(net).empty()) << shown(problems(net));
    for (const auto& [path, def, value] : std::vector<std::tuple<string, string, double>>{
             {"x0.xa.xb.xk.rk", "leafk", 5.0},
             {"x9.xp.rp", "leafp", 7.0},
             {"x0.xa.xb.rc", "cellb", 3.0},
             {"x9.ro", "other", 11.0},
         }) {
        const ElementInfo e = info(net, path);
        EXPECT_EQ(e.def, def) << path;
        EXPECT_EQ(r_value(e), value) << path;
        const Json* listed = resistor_at(want, path);
        ASSERT_NE(listed, nullptr) << path << " not in expected.json";
        EXPECT_EQ((*listed)["value"].number(), value) << path;
    }
    // the shifted directory files cella's `rc` under `x9.xp`, which has no
    // `rc`
    EXPECT_TRUE(net.element_info("x9.xp.rc").failed_with(QueryError::Kind::NotFound));
}

TEST(HierPaths, SharedNameCountsSkippedInstances) {
    // `x0.xa` (mid) at the top level, and wrap's `xa` (mid) under `x0`: the
    // walk keeps one of these two instances, which have one definition and
    // one context, but both have a `xb` below them, so `x0.xa.xb` is shared
    // by 2 instances too
    TempFolder folder;
    Net net = load_text(folder, "shared_skipped",
                        "* t\n.subckt cell a\nrc a 0 1\n.ends\n.subckt mid a\nxb a cell\n.ends\n"
                        ".subckt wrap a\nxa a mid\n.ends\nx0.xa 1 mid\nx0 1 wrap\n");
    const ElementInfo e = info(net, "x0.xa.xb.rc");
    std::vector<string> shared;
    for (const string& c : e.caveats) {
        if (contains(c, "instances have the full name")) shared.push_back(c);
    }
    ASSERT_EQ(shared.size(), 1u) << joined(e.caveats);
    EXPECT_TRUE(contains(shared[0], "2 instances have the full name `x0.xa`") &&
                contains(shared[0], "1 more full name"))
        << shared[0];
    const ElementInfo xb = info(net, "x0.xa.xb");
    EXPECT_TRUE(any_holds(xb.caveats, "2 instances have the full name `x0.xa`"))
        << joined(xb.caveats);
}

TEST(HierPaths, PathCaveatsAreCapped) {
    // every `X` line of a 30-level path has `m=0`: one caveat, with a count
    // (a line with one node too many makes no instance, so it ends the
    // path: HierLineChecks.GoldenPortCountMismatch)
    const int n = 30;
    string text = "* t\n";
    for (int i = 0; i < n; ++i) {
        text += ".subckt c" + std::to_string(i) + " a\nx1 a c" + std::to_string(i + 1) +
                " m=0\n.ends\n";
    }
    text += ".subckt c" + std::to_string(n) + " a\nr1 a 0 1\n.ends\nx0 1 c0 m=0\n";
    TempFolder folder;
    Net net = load_text(folder, "capped_caveats", text);
    const string path = "x0" + repeated(".x1", n) + ".r1";
    for (const std::vector<string>& caveats :
         {info(net, path).caveats, net.resolve_element(path).get().caveats}) {
        std::vector<string> of;
        for (const string& c : caveats) {
            if (contains(c, "m_not_positive")) of.push_back(c);
        }
        ASSERT_EQ(of.size(), 1u) << joined(caveats);
        EXPECT_TRUE(contains(of[0], std::to_string(n) + " more")) << of[0];
        EXPECT_LT(caveats.size(), 10u) << joined(caveats);
    }
}
